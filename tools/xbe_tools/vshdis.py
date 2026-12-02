"""Disassemble an Xbox (NV2A) vertex shader program saved by the F9 frame trace (frame_trace_<n>/vs_<hash>.bin).

Each instruction is 4 dwords (the first is unused); the program ends at the instruction with the FINAL bit.
Field layout as in xemu's hw/xbox/nv2a/vsh.c (word, first bit, bit count). Constants are printed with the
Xbox numbering c[-96..95]: register field n -> c[n - 96]. c[-38]/c[-37] are the viewport scale/offset.

The MAC and ILU units run in parallel; each line shows both halves when both are used:
  MAC op dst, a, b, c   (mov mul add mad dp3 dph dp4 dst min max slt sge arl)
  ILU op dst, c         (mov rcp rcc rsq exp log lit; the ILU reads only operand C)

usage: python -I tools/xbe_tools/vshdis.py <vs_xxx.bin>
"""
import struct
import sys

F = {  # name: (word, bit, size)
    "ILU": (1, 25, 3), "MAC": (1, 21, 4), "CONST": (1, 13, 8), "V": (1, 9, 4),
    "A_NEG": (1, 8, 1), "A_SWZ_X": (1, 6, 2), "A_SWZ_Y": (1, 4, 2), "A_SWZ_Z": (1, 2, 2), "A_SWZ_W": (1, 0, 2),
    "A_R": (2, 28, 4), "A_MUX": (2, 26, 2),
    "B_NEG": (2, 25, 1), "B_SWZ_X": (2, 23, 2), "B_SWZ_Y": (2, 21, 2), "B_SWZ_Z": (2, 19, 2), "B_SWZ_W": (2, 17, 2),
    "B_R": (2, 13, 4), "B_MUX": (2, 11, 2),
    "C_NEG": (2, 10, 1), "C_SWZ_X": (2, 8, 2), "C_SWZ_Y": (2, 6, 2), "C_SWZ_Z": (2, 4, 2), "C_SWZ_W": (2, 2, 2),
    "C_R_HIGH": (2, 0, 2), "C_R_LOW": (3, 30, 2), "C_MUX": (3, 28, 2),
    "OUT_MAC_MASK": (3, 24, 4), "OUT_R": (3, 20, 4), "OUT_ILU_MASK": (3, 16, 4), "OUT_O_MASK": (3, 12, 4),
    "OUT_ORB": (3, 11, 1), "OUT_ADDRESS": (3, 3, 8), "OUT_MUX": (3, 2, 1), "A0X": (3, 1, 1), "FINAL": (3, 0, 1),
}
MAC = ["nop", "mov", "mul", "add", "mad", "dp3", "dph", "dp4", "dst", "min", "max", "slt", "sge", "arl"]
ILU = ["nop", "mov", "rcp", "rcc", "rsq", "exp", "log", "lit"]
OUTREG = {0: "oPos", 3: "oD0", 4: "oD1", 5: "oFog", 6: "oPts", 7: "oB0", 8: "oB1", 9: "oT0", 10: "oT1", 11: "oT2", 12: "oT3"}
XYZW = "xyzw"


def field(words, name):
    w, b, s = F[name]
    return (words[w] >> b) & ((1 << s) - 1)


def mask(m):
    # bit 3 = x ... bit 0 = w
    return "".join(c for i, c in enumerate(XYZW) if m & (8 >> i))


def operand(words, p):
    mux = field(words, p + "_MUX")
    if p == "C":
        reg = (field(words, "C_R_HIGH") << 2) | field(words, "C_R_LOW")
    else:
        reg = field(words, p + "_R")
    if mux == 1:
        name = f"r{reg}"
    elif mux == 2:
        name = f"v{field(words, 'V')}"
    elif mux == 3:
        idx = field(words, "CONST") - 96
        name = f"c[a0.x{idx:+d}]" if field(words, "A0X") else f"c[{idx}]"
    else:
        name = "?"
    swz = "".join(XYZW[field(words, f"{p}_SWZ_{c}")] for c in "XYZW")
    if swz != "xyzw":
        name += "." + (swz[0] if len(set(swz)) == 1 else swz)
    return ("-" if field(words, p + "_NEG") else "") + name


def dests(words, unit):
    out = []
    rmask = field(words, "OUT_MAC_MASK" if unit == "mac" else "OUT_ILU_MASK")
    # ILU results to temp registers always go to r1 when the MAC also writes a temp (hardware rule)
    if rmask:
        r = field(words, "OUT_R")
        if unit == "ilu" and field(words, "MAC") != 0:
            r = 1
        out.append(f"r{r}.{mask(rmask)}")
    omask = field(words, "OUT_O_MASK")
    if omask and field(words, "OUT_MUX") == (0 if unit == "mac" else 1):
        addr = field(words, "OUT_ADDRESS")
        reg = OUTREG.get(addr, f"o{addr}") if field(words, "OUT_ORB") else f"c[{addr - 96}]"
        out.append(f"{reg}.{mask(omask)}")
    return out


def main():
    data = open(sys.argv[1], "rb").read()
    for i in range(len(data) // 16):
        words = struct.unpack_from("<4I", data, i * 16)
        parts = []
        mac, ilu = field(words, "MAC"), field(words, "ILU")
        if mac:
            name = MAC[mac] if mac < len(MAC) else f"mac{mac}"
            if mac == 13:  # arl a0.x, A
                parts.append(f"arl a0.x, {operand(words, 'A')}")
            else:
                n = {1: 1, 2: 2, 3: 2, 4: 3}.get(mac, 2)
                srcs = [operand(words, p) for p in ("A", "B", "C")]
                if mac == 3:  # add uses A and C
                    srcs = [srcs[0], srcs[2]]
                else:
                    srcs = srcs[:n]
                for d in dests(words, "mac") or ["(none)"]:
                    parts.append(f"{name} {d}, {', '.join(srcs)}")
        if ilu:
            for d in dests(words, "ilu") or ["(none)"]:
                parts.append(f"{ILU[ilu]} {d}, {operand(words, 'C')}")
        print(f"{i:3}: " + ("  +  ".join(parts) if parts else "nop"))
        if field(words, "FINAL"):
            break


if __name__ == "__main__":
    main()
