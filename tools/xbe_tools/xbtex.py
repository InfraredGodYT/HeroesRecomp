"""Decode a texture saved by the F9 frame trace from guest (Xbox) memory, T<id>.guest, to a PNG.

The frame trace (HeroesRecomp/gpu/frame_trace.inl) writes, per texture, both the GPU copy (T<id>.dds) and the game's
own copy of mip 0 (T<id>.guest, raw Xbox layout). Comparing them tells a wrong upload (guest copy fine, GPU copy
wrong) from wrong data in memory. This reads the Format/size from the trace's "T<id> = ..." line.

Handles DXT1/DXT3/DXT5 (stored linearly in 4x4 blocks; wrapped in a DDS header for PIL), and swizzled 32-bit
A8R8G8B8/X8R8G8B8 (Morton order). P8 needs the palette and is written as a grey index image.

usage: python -I tools/xbe_tools/xbtex.py <frame_trace_dir> <id> <out.png>
"""
import re
import struct
import sys
from io import BytesIO

from PIL import Image


def morton(x, y):
    r = 0
    for b in range(12):
        r |= ((x >> b) & 1) << (2 * b) | ((y >> b) & 1) << (2 * b + 1)
    return r


def unswizzle(data, w, h, bpp):
    """Xbox swizzle for power-of-two textures: x and y bits interleaved (x in the low bit), clamped to the smaller side."""
    out = bytearray(w * h * bpp)
    # Interleave only up to the smaller dimension; the remaining bits of the larger one follow linearly.
    m = min(w, h)
    for y in range(h):
        for x in range(w):
            if w >= h:
                idx = (x // m) * m * m + morton(x % m, y)
            else:
                idx = (y // m) * m * m + morton(x, y % m)
            out[(y * w + x) * bpp:(y * w + x + 1) * bpp] = data[idx * bpp:(idx + 1) * bpp]
    return bytes(out)


def dds(data, w, h, fourcc):
    hdr = [0] * 31
    hdr[0], hdr[1], hdr[2], hdr[3] = 124, 0x1007, h, w
    hdr[18], hdr[19] = 32, 0x4
    hdr[26] = 0x1000
    raw = b"DDS " + struct.pack("<31I", *hdr)
    raw = raw[:84] + fourcc + raw[88:]
    return Image.open(BytesIO(raw + data))


def main():
    trace_dir, tex_id, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    text = open(f"{trace_dir}/trace.txt", encoding="utf-8", errors="replace").read()
    m = re.search(rf"T{tex_id} = tex guest 0x\w+ Format 0x(\w+) Data 0x\w+ g (\d+)x(\d+)", text)
    if not m:
        sys.exit(f"T{tex_id} not described in trace.txt")
    fmt_word, w, h = int(m.group(1), 16), int(m.group(2)), int(m.group(3))
    fmt = (fmt_word >> 8) & 0xFF
    data = open(f"{trace_dir}/T{tex_id}.guest", "rb").read()
    if fmt == 0x0C:
        im = dds(data, w, h, b"DXT1")
    elif fmt in (0x0E, 0x0F):
        im = dds(data, w, h, b"DXT5" if fmt == 0x0F else b"DXT3")
    elif fmt in (0x06, 0x07):  # A8R8G8B8 / X8R8G8B8, swizzled, bytes B G R A
        im = Image.frombytes("RGBA", (w, h), unswizzle(data, w, h, 4), "raw", "BGRA")
    elif fmt == 0x0B:  # P8 swizzled: palette indices as grey
        im = Image.frombytes("L", (w, h), unswizzle(data, w, h, 1))
    else:
        sys.exit(f"Xbox format 0x{fmt:02X} not handled")
    im.save(out)
    print(f"T{tex_id}: Xbox format 0x{fmt:02X} {w}x{h} -> {out}")


if __name__ == "__main__":
    main()
