// Headless helper: for each address, disassemble it as code, create a function there if needed, and print
// "0xADDR size 0xN instrs N ret yes|no bad yes|no" so it can go into [fixes] functions.
// "bad" = disassembly hit invalid bytes (probably not code). Needs a run without -readOnly to save new functions;
// with -readOnly the function is still analysed, just not kept.
// usage: ... -postScript FuncSize.java 0x32DF10 0x32D9F0 ...
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;

public class FuncSize extends GhidraScript {
    @Override
    public void run() throws Exception {
        StringBuilder sb = new StringBuilder("\n");
        for (String arg : getScriptArgs()) {
            Address a = toAddr(arg);
            boolean bad = false;
            if (getInstructionAt(a) == null) {
                bad = !disassemble(a);
            }
            Function f = getFunctionAt(a);
            if (f == null) f = createFunction(a, null);
            if (f == null) { sb.append(arg).append(" NOFUNC\n"); continue; }
            AddressSetView body = f.getBody();
            long size = body.getMaxAddress().subtract(a) + 1;
            int n = 0; boolean ret = false;
            InstructionIterator it = currentProgram.getListing().getInstructions(body, true);
            while (it.hasNext()) { Instruction i = it.next(); n++; if (i.getMnemonicString().startsWith("RET")) ret = true; }
            Function containing = getFunctionContaining(a.subtract(1));
            sb.append(String.format("0x%X size 0x%X instrs %d ret %s bad %s ranges %d prev-func %s%n", a.getOffset(), size, n,
                ret ? "yes" : "no", bad ? "yes" : "no", body.getNumAddressRanges(),
                containing == null ? "-" : containing.getName() + "@" + containing.getEntryPoint()));
        }
        println(sb.toString());
    }
}
