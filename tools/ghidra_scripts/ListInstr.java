// Headless helper: print the instructions (address, bytes, disassembly) from START to END.
// usage: ... -postScript ListInstr.java 0xSTART 0xEND
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;

public class ListInstr extends GhidraScript {
    @Override
    public void run() throws Exception {
        Address a = toAddr(getScriptArgs()[0]), end = toAddr(getScriptArgs()[1]);
        StringBuilder sb = new StringBuilder("\n");
        Instruction ins = getInstructionContaining(a);
        if (ins == null) ins = getInstructionAfter(a);
        while (ins != null && ins.getAddress().compareTo(end) <= 0) {
            byte[] b = ins.getBytes();
            StringBuilder hex = new StringBuilder();
            for (byte x : b) hex.append(String.format("%02x", x));
            sb.append(String.format("%s  %-18s %s%n", ins.getAddress(), hex, ins));
            ins = ins.getNext();
        }
        println(sb.toString());
    }
}
