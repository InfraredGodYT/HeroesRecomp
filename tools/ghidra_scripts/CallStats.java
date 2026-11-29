// Headless helper: for every function, how many places call it (code) and how many refer to it otherwise
// (data pointers, operands). Output "0xENTRY calls refs name", one per line, to the file given as argument.
// Used by tools/xbe_tools/sdk_audit.py to find SDK functions Heroes uses that Shadow never does.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.PrintWriter;

public class CallStats extends GhidraScript {
    @Override
    public void run() throws Exception {
        ReferenceManager rm = currentProgram.getReferenceManager();
        int n = 0;
        try (PrintWriter w = new PrintWriter(getScriptArgs()[0])) {
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                int calls = 0, refs = 0;
                for (Reference r : rm.getReferencesTo(f.getEntryPoint())) {
                    if (r.getReferenceType() == RefType.EXTERNAL_REF || !r.getFromAddress().isMemoryAddress()) continue;
                    if (r.getReferenceType().isCall() || r.getReferenceType().isJump()) calls++; else refs++;
                }
                w.printf("0x%X %d %d %s%n", f.getEntryPoint().getOffset(), calls, refs, f.getName());
                n++;
            }
        }
        println("wrote " + n);
    }
}
