// Headless helper: find code addresses used as data, i.e. likely function pointers.
// For every reference whose TARGET is an instruction start in an executable block and whose type is not a
// plain call/jump/fallthrough (DATA, PARAM, INDIRECTION, READ, ...), print "0xTARGET 0xFROM TYPE in_function".
// Covers operands in code (push offset fn, mov [x], offset fn) and pointers in data that Ghidra marked.
// Switch tables are excluded when Ghidra recognised them (their refs are flow refs, COMPUTED_JUMP).
// usage: ... -postScript CodePointers.java D:/path/out.txt
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.mem.*;
import java.io.PrintWriter;

public class CodePointers extends GhidraScript {
    @Override
    public void run() throws Exception {
        Listing listing = currentProgram.getListing();
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        int n = 0;
        try (PrintWriter w = new PrintWriter(getScriptArgs()[0])) {
            ReferenceIterator it = rm.getReferenceIterator(currentProgram.getMinAddress());
            while (it.hasNext()) {
                Reference r = it.next();
                RefType t = r.getReferenceType();
                if (t.isFlow() || t == RefType.EXTERNAL_REF) continue;
                Address to = r.getToAddress(), from = r.getFromAddress();
                if (!to.isMemoryAddress() || !from.isMemoryAddress()) continue;
                MemoryBlock b = mem.getBlock(to);
                if (b == null || !b.isExecute()) continue;
                Instruction ins = listing.getInstructionAt(to);
                if (ins == null) continue;
                Function f = fm.getFunctionContaining(from);
                w.printf("0x%X 0x%X %s %s%n", to.getOffset(), from.getOffset(), t.getName(), f == null ? "-" : f.getName());
                n++;
            }
        }
        println("wrote " + n);
    }
}
