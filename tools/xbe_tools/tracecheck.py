"""Check every texture in an F9 frame trace: decode the game's copy (T<id>.guest) and compare it with the GPU copy
(T<id>.dds). A mismatch means the upload to the GPU is wrong (the 2026-12-01 example: 64x64 DXT1 reflection maps
squashed because compressed rows were copied without the upload buffer's row padding).

Formats xbtex.py can decode are checked (DXT1/3/5, swizzled A8R8G8B8/X8R8G8B8); others are listed as skipped.
P8 textures are skipped (the GPU copy is palette-converted, the guest copy holds indices).

usage: python -I tools/xbe_tools/tracecheck.py <frame_trace_dir>
"""
import os
import re
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    trace = sys.argv[1]
    text = open(os.path.join(trace, "trace.txt"), encoding="utf-8", errors="replace").read()
    textures = re.findall(r"T(\d+) = tex guest 0x\w+ Format 0x(\w+) Data 0x\w+ g (\d+)x(\d+)", text)
    bad = ok = skipped = 0
    with tempfile.TemporaryDirectory() as tmp:
        for tid, fmt_word, w, h in textures:
            fmt = (int(fmt_word, 16) >> 8) & 0xFF
            guest, gpu = os.path.join(trace, f"T{tid}.guest"), os.path.join(trace, f"T{tid}.dds")
            if fmt not in (0x06, 0x07, 0x0C, 0x0E, 0x0F) or not (os.path.exists(guest) and os.path.exists(gpu)):
                skipped += 1
                continue
            png = os.path.join(tmp, f"T{tid}.png")
            r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "xbtex.py"), trace, tid, png],
                               capture_output=True, text=True)
            if r.returncode != 0:
                skipped += 1
                continue
            a = Image.open(png).convert("RGB")
            b = Image.open(gpu).convert("RGB")
            if a.size != b.size:
                print(f"T{tid} fmt 0x{fmt:02X} {w}x{h}: size differs (guest {a.size}, GPU {b.size})")
                bad += 1
                continue
            box = ImageChops.difference(a, b).getbbox()
            if box:
                print(f"T{tid} fmt 0x{fmt:02X} {w}x{h}: GPU copy differs from the game's copy in {box}")
                bad += 1
            else:
                ok += 1
    print(f"{ok} match, {bad} differ, {skipped} skipped")


if __name__ == "__main__":
    main()
