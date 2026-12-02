"""Summarize a sampling profile written by F10 (HeroesRecomp/heroes/sampling_profiler.cpp): per thread, where the
time went, with addresses turned into function names by llvm-symbolizer (reads HeroesRecomp.pdb).

Each sample holds the thread's call stack frames inside HeroesRecomp.exe (innermost first). A line shows
  <percent>  run|wait  <first host function>  <-  <first game function (sub_XXXXXX)>
  run  = executing in the exe;  wait = in Windows/driver code (sleeping or waiting), called from those functions
sub_XXXXXX is recompiled game code at Xbox address 0xXXXXXX (look it up in Ghidra).

Threads with fewer than 2% of the samples, or that never touched the exe, are hidden.

usage: python -I tools/xbe_tools/profsym.py <profile_N.txt> <HeroesRecomp.exe> [--top N] [--all]
       [--symbolizer <llvm-symbolizer.exe>]
"""
import argparse
import collections
import struct
import subprocess

ap = argparse.ArgumentParser()
ap.add_argument("profile")
ap.add_argument("exe")
ap.add_argument("--top", type=int, default=12)
ap.add_argument("--all", action="store_true", help="also show threads that never touched the exe")
ap.add_argument("--symbolizer", default=r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\Llvm\x64\bin\llvm-symbolizer.exe")
a = ap.parse_args()

pe = open(a.exe, "rb").read(0x400)
pref = struct.unpack_from("<Q", pe, struct.unpack_from("<I", pe, 0x3C)[0] + 24 + 24)[0]

rows = []
rounds = 0
for line in open(a.profile):
    if line.startswith("#"):
        rounds = int(line.split()[2])
        continue
    parts = line.split()
    rows.append((int(parts[0]), parts[1], int(parts[2]), [int(x, 16) for x in parts[3:]]))

rvas = sorted({r for row in rows for r in row[3]})
names = {}
if rvas:
    inp = "\n".join("0x%X" % (x + pref) for x in rvas) + "\n"
    out = subprocess.run([a.symbolizer, "--obj=" + a.exe, "--demangle", "--inlining=false"], input=inp,
                         capture_output=True, text=True).stdout.strip().split("\n\n")
    for rva, o in zip(rvas, out):
        fn = o.strip().splitlines()[0] if o.strip() else "?"
        names[rva] = fn.split("(")[0].strip()


def is_game(name):
    return name.startswith("sub_") or name.startswith("__imp__sub_")


per_thread = collections.defaultdict(collections.Counter)
totals = collections.Counter()
touched = set()
for tid, kind, count, frames in rows:
    fns = [names.get(r, "?") for r in frames]
    host = next((f for f in fns if not is_game(f)), "-")
    game = next((f for f in fns if is_game(f)), "-")
    if frames:
        touched.add(tid)
    per_thread[tid][(kind, host, game)] += count
    totals[tid] += count

all_samples = sum(totals.values())
print(f"{rounds} sampling rounds (each samples every thread once, ~1-3 ms apart), {len(totals)} threads")
for tid, total in totals.most_common():
    if total < all_samples * 0.02 or (tid not in touched and not a.all):
        continue
    run = sum(c for (k, _, _), c in per_thread[tid].items() if k == "run")
    print(f"\nthread {tid}: {total} samples, {100 * run / total:.0f}% running")
    for (kind, host, game), c in per_thread[tid].most_common(a.top):
        print(f"  {100 * c / total:5.1f}%  {kind:4}  {host:50.50}  <-  {game}")
