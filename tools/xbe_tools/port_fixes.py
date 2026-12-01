"""Find Heroes equivalents of Shadow's [fixes] invalid_instructions / banned_addresses (SDK and RW code both share).
usage (repo root): python -I tools/xbe_tools/port_fixes.py
For each Shadow address it takes the bytes around it, masks call/jump distances and in-image addresses,
and searches Heroes' code for that pattern. A fix is only reported as found when the pattern matches exactly once;
the context window grows until it is unique (or gives up). Results need a final look before use.
"""
import re, struct

P = "HeroesRecompLib/private/"


def load(p):
    d = open(p, "rb").read()
    u = lambda o: struct.unpack_from("<I", d, o)[0]
    base = u(0x104)
    secs = []
    for i in range(u(0x11C)):
        fl, va, vs, raw, rs, na = struct.unpack_from("<6I", d, u(0x120) - base + i * 56)
        secs.append((d[na - base:].split(b"\0")[0].decode(), va, rs, raw))
    return d, secs, base + u(0x10C)


sd, ssecs, send = load(P + "shadow_default.xbe")
hd, hsecs, hend = load(P + "default.xbe")


def sec_of(secs, va):
    return next(((n, v, rs, r) for n, v, rs, r in secs if v <= va < v + rs), None)


def pattern(va, before, after):
    n, v, rs, r = sec_of(ssecs, va)
    lo, hi = max(v, va - before), min(v + rs, va + after)
    b = sd[r + lo - v:r + hi - v]
    out, i = b"", 0
    while i < len(b):
        if b[i] in (0xE8, 0xE9) and i + 5 <= len(b):            # call/jmp rel32
            out += re.escape(b[i:i + 1]) + b"...."; i += 5; continue
        if b[i] == 0x0F and i + 6 <= len(b) and 0x80 <= b[i + 1] <= 0x8F:
            out += re.escape(b[i:i + 2]) + b"...."; i += 6; continue
        if i + 4 <= len(b) and 0x10000 <= struct.unpack_from("<I", b, i)[0] < send:  # in-image address
            out += b"...."; i += 4; continue
        out += re.escape(b[i:i + 1]); i += 1
    return out, va - lo, n


def find(va):
    for w in (16, 32, 48, 64, 96, 128):
        pat, rel, secname = pattern(va, w, w)
        hits = []
        for n, v, rs, r in hsecs:
            for m in re.finditer(pat, hd[r:r + rs], re.S):
                hits.append(v + m.start() + rel)
        if len(hits) == 1:
            return hits[0], w, secname
        if not hits:
            return None, w, secname
    return ("ambiguous", len(hits)), w, secname


cfg = open("HeroesRecompLib/config/shadow/recompConfig.toml", encoding="utf-8").read()
ii = re.findall(r"\{\s*data\s*=\s*0x([0-9A-Fa-f]+),\s*size\s*=\s*(\d+)\s*\},?\s*(#.*)?", cfg)
ba = re.findall(r"\{\s*start\s*=\s*0x([0-9A-Fa-f]+),\s*end\s*=\s*0x([0-9A-Fa-f]+)\s*\},?\s*(#.*)?", cfg)
print("invalid_instructions:")
for a, size, c in ii:
    a = int(a, 16)
    h, w, s = find(a)
    print("  Shadow 0x%X size %s (%s) -> %s  [window %d] %s" % (a, size, s, ("0x%X" % h) if isinstance(h, int) else h, w, c.strip()))
print("banned_addresses:")
for a, e, c in ba:
    a, e = int(a, 16), int(e, 16)
    hs, w, s = find(a)
    he, w2, s2 = find(e)
    fmt = lambda x: ("0x%X" % x) if isinstance(x, int) else str(x)
    print("  Shadow 0x%X-0x%X (%s) -> %s-%s  %s" % (a, e, s, fmt(hs), fmt(he), c.strip()))
