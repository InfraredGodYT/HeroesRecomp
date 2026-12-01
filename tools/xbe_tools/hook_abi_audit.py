"""Check every active GUEST_FUNCTION_HOOK* in the host against the original function's `ret N`.

usage (repo root, after a build so the generated code exists):
    python -I tools/xbe_tools/hook_abi_audit.py [out/build/heroes-local/HeroesRecompLib/x86]

Why: the hook macro decides how many argument bytes the host wrapper pops from the guest stack:
    GUEST_FUNCTION_HOOK           cdecl    -> 0
    GUEST_FUNCTION_HOOK_STDCALL   stdcall  -> 4 * args
    GUEST_FUNCTION_HOOK_THISCALL  thiscall -> 4 * (args - 1)
    GUEST_FUNCTION_HOOK_FASTCALL  fastcall -> 4 * max(0, args - 2)
The original function pops N bytes with `ret N`. If they differ, every caller that doesn't restore ESP from EBP
afterwards runs with a shifted stack (crash 12: RtlCreateHeap hooked as cdecl, original `ret 0x18`).
Args are counted from the host function's C++ signature (an `X86Context&` first parameter doesn't count).
"""
import glob, os, re, sys

X86 = sys.argv[1] if len(sys.argv) > 1 else "out/build/heroes-local/HeroesRecompLib/x86"
HOST = "HeroesRecomp"
SKIP_DIRS = ("patches",)  # not built for Heroes

# 1. Generated originals: address -> set of `ret N` values (0 for plain ret).
rets = {}
func_re = re.compile(r"^X86_(?:WEAK_FUNC|PROTECTED_FUNC|FUNC_IMPL)\((?:__imp__)?sub_([0-9A-F]+)\)\s*\{(.*?)^\}", re.S | re.M)
for f in glob.glob(os.path.join(X86, "x86_recomp.*.cpp")):
    text = open(f, encoding="utf-8", errors="replace").read()
    for m in func_re.finditer(text):
        a = int(m.group(1), 16)
        vals = set()
        for r in re.findall(r"// ret(?: 0x([0-9A-Fa-f]+))?\s*$", m.group(2), re.M):
            vals.add(int(r, 16) if r else 0)
        if vals:
            rets.setdefault(a, set()).update(vals)

# 2. Host sources: strip `#if 0 ... #endif` blocks (nesting-aware), collect hooks and function signatures.
def strip_if0(text):
    out, depth0, depth = [], 0, 0
    for line in text.split("\n"):
        s = line.strip()
        if depth0:
            if s.startswith("#if"):
                depth += 1
            elif s.startswith("#endif"):
                if depth == 0:
                    depth0 = 0
                else:
                    depth -= 1
            elif s.startswith("#else") and depth == 0:
                depth0 = 0
            out.append("")
            continue
        if re.match(r"#\s*if\s+0\b", s):
            depth0, depth = 1, 0
            out.append("")
            continue
        out.append(line)
    return "\n".join(out)

files = {}
for f in glob.glob(os.path.join(HOST, "**", "*.cpp"), recursive=True) + glob.glob(os.path.join(HOST, "**", "*.h"), recursive=True):
    rel = os.path.relpath(f, HOST).replace("\\", "/")
    if rel.split("/")[0] in SKIP_DIRS:
        continue
    files[rel] = strip_if0(open(f, encoding="utf-8", errors="replace").read())

hook_re = re.compile(r"GUEST_FUNCTION_HOOK(_STDCALL|_FASTCALL|_THISCALL)?\(\s*sub_([0-9A-Fa-f]+)\s*,\s*([\w:]+)\s*\)")
hooks = []
for rel, text in files.items():
    for m in hook_re.finditer(text):
        line = text[:m.start()].count("\n") + 1
        hooks.append((rel, line, m.group(1) or "", int(m.group(2), 16), m.group(3)))

def find_param_counts(name):
    short = name.split("::")[-1]
    counts = set()
    sig = re.compile(r"(?:^|\n)[ \t]*(?:static\s+|inline\s+|extern\s+\"C\"\s+)*[\w:<>\*&\s]+?\b" + re.escape(short) + r"\s*\(([^)]*)\)\s*(?:noexcept\s*)?\{", re.S)
    for text in files.values():
        for m in sig.finditer(text):
            params = [p.strip() for p in m.group(1).split(",") if p.strip() and p.strip() != "void"]
            if params and re.match(r"(const\s+)?X86Context\s*&", params[0]):
                params = params[1:]
            counts.add(len(params))
    return counts

bad = 0
for rel, line, cc, addr, fn in sorted(hooks, key=lambda h: h[3]):
    counts = find_param_counts(fn)
    orig = rets.get(addr)
    if not counts:
        print("?    0x%06X %-28s %s:%d  host signature not found" % (addr, fn, rel, line)); continue
    if orig is None:
        print("?    0x%06X %-28s %s:%d  original not found in generated code" % (addr, fn, rel, line)); continue
    pops = set()
    for n in counts:
        pops.add({"": 0, "_STDCALL": 4 * n, "_THISCALL": 4 * max(0, n - 1), "_FASTCALL": 4 * max(0, n - 2)}[cc])
    ok = len(pops) == 1 and pops == orig
    if not ok:
        bad += 1
    print("%s 0x%06X %-28s %-10s host pops %-8s original ret %-8s %s:%d" % (
        "OK  " if ok else "BAD ", addr, fn, cc.strip("_").lower() or "cdecl",
        ",".join(hex(p) for p in sorted(pops)), ",".join(hex(r) for r in sorted(orig)), rel, line))
print("\n%d hooks, %d mismatched" % (len(hooks), bad))
