"""Audit partly-replaced subsystems: for every entry point of an area the host hooks into, is it safe?
usage (repo root): python -I tools/xbe_tools/sdk_audit.py [--all]

Inputs (HeroesRecompLib/private/, made by the Ghidra scripts in tools/ghidra_scripts and match_shadow.py):
  entry_<area>.txt                 EntryPoints.java per area: functions called from outside the area
  callstats_heroes/shadow.txt      CallStats.java: calls/refs per function
  pairs.txt                        match_shadow.py: matched Shadow -> Heroes functions
Hooks: [fixes] function_hooks in the Heroes config and in config/shadow/ (Shadow's).

Classes (worst first):
  PORT-MISSING  Shadow hooks this function, Heroes doesn't (yet). Port it, or explain why not.
  HEROES-ONLY   Matched to a Shadow function that Shadow never uses: ShadowRecomp never ran it. Check it
                doesn't touch state the host replaced (heap blocks, file handles, D3D objects...).
  UNMATCHED     No Shadow counterpart found (changed SDK code, or Heroes' own code): review the same way.
  AS-SHADOW     not hooked in either game, and Shadow uses it too: runs the same SDK code Shadow runs.
  HOOKED        replaced by the host.
Rationale: crashes 7 (RtlDestroyHeap) and the RtlSizeHeap find were both HEROES-ONLY entries of the heap.
"""
import glob, os, re, sys
from collections import Counter

P = "HeroesRecompLib/private/"


def hooks(path):
    cfg = open(path, encoding="utf-8").read()
    blk = re.search(r"function_hooks\s*=\s*\[(.*?)\]", cfg, re.S)
    return set(int(a, 16) for a in re.findall(r"^\s*0x([0-9A-Fa-f]+)", blk.group(1), re.M)) if blk else set()


def callstats(path):
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        p = line.split()
        out[int(p[0], 16)] = (int(p[1]), int(p[2]))
    return out


h_hooks = hooks("HeroesRecompLib/config/recompConfig.toml")
s_hooks = hooks("HeroesRecompLib/config/shadow/recompConfig.toml")
s_stats = callstats(P + "callstats_shadow.txt")
h2s = {}
for line in open(P + "pairs.txt"):
    s, h, m = line.split()
    h2s[int(h, 16)] = int(s, 16)

rows = []
for path in sorted(glob.glob(P + "entry_*.txt")):
    area = os.path.basename(path)[6:-4]
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"0x([0-9A-F]+)\s+(\S+)\s+outside refs\s+(\d+):\s*(.*)", line)
        if not m:
            continue
        a, name, n, callers = int(m.group(1), 16), m.group(2), int(m.group(3)), m.group(4)
        s = h2s.get(a)
        if a in h_hooks:
            cls = "HOOKED"
        elif s is not None and s in s_hooks:
            cls = "PORT-MISSING"
        elif s is not None and sum(s_stats.get(s, (0, 0))) > 0:
            cls = "AS-SHADOW"
        elif s is not None:
            cls = "HEROES-ONLY"
        else:
            cls = "UNMATCHED"
        rows.append((area, a, name, cls, "0x%X" % s if s else "-", n, callers))

order = {"PORT-MISSING": 0, "HEROES-ONLY": 1, "UNMATCHED": 2, "AS-SHADOW": 3, "HOOKED": 4}
rows.sort(key=lambda r: (order[r[3]], r[0], r[1]))
show = rows if "--all" in sys.argv else [r for r in rows if r[3] in ("PORT-MISSING", "HEROES-ONLY", "UNMATCHED")]
for area, a, name, cls, s, n, callers in show:
    print("%-12s %-7s 0x%-7X %-18s shadow %-9s callers %2d: %s" % (cls, area, a, name[:18], s, n, callers[:90]))
print("\n" + ", ".join("%s %d" % kv for kv in sorted(Counter(r[3] for r in rows).items(), key=lambda kv: order[kv[0]])), file=sys.stderr)
