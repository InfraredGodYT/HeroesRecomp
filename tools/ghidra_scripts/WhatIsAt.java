// Headless helper: classify candidate code addresses (e.g. from a raw pointer scan) before adding them to
// [fixes] functions. For each address prints one line:
//   0xADDR <state> func=<containing function or -> | first instructions
// state: "insn" (an instruction starts here), "mid-insn@0xX" (inside the instruction starting at X: not a code
// pointer), "data" (Ghidra marked it as data), "undefined" (never disassembled; the instructions shown are
// disassembled on the fly).
// usage: ... -readOnly -postScript WhatIsAt.java 0x2637B0 0x14EA0 ...
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;

public class WhatIsAt extends GhidraScript {
    @Override
    public void run() throws Exception {
        StringBuilder sb = new StringBuilder("\n");
        Listing listing = currentProgram.getListing();
        for (String arg : getScriptArgs()) {
            Address a = toAddr(arg);
            String state;
            Instruction at = getInstructionAt(a);
            Instruction containing = getInstructionContaining(a);
            Data data = getDataContaining(a);
            if (at != null) state = "insn";
            else if (containing != null) state = String.format("mid-insn@0x%X", containing.getAddress().getOffset());
            else if (data != null && data.isDefined()) state = "data(" + data.getDataType().getName() + ")";
            else { state = "undefined"; disassemble(a); }
            Function f = getFunctionContaining(a);
            StringBuilder ins = new StringBuilder();
            Instruction i = getInstructionAt(a);
            for (int k = 0; k < 4 && i != null; k++, i = i.getNext()) ins.append(i.toString()).append("; ");
            sb.append(String.format("0x%X %s func=%s | %s%n", a.getOffset(), state,
                f == null ? "-" : f.getName() + "@" + f.getEntryPoint(), ins));
        }
        println(sb.toString());
    }
}
