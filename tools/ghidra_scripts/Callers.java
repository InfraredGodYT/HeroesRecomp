// Headless helper: list every reference to the given addresses (calls, jumps, data pointers), with the function
// each reference is in. usage: ... -postScript Callers.java 0x37D60 [0x...]
// Output: "0xTARGET <- 0xFROM <ref type> in <function name>@<function entry>"
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class Callers extends GhidraScript {
    @Override
    public void run() throws Exception {
        for (String arg : getScriptArgs()) {
            Address target = toAddr(arg);
            for (Reference ref : getReferencesTo(target)) {
                Address from = ref.getFromAddress();
                Function f = getFunctionContaining(from);
                String in = f == null ? "-" : f.getName() + "@0x" + f.getEntryPoint();
                println("0x" + target + " <- 0x" + from + " " + ref.getReferenceType() + " in " + in);
            }
        }
    }
}
