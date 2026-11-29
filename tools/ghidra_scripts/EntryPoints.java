// Headless helper: list the entry points of an address range ("module"): every function inside the range that
// is called or referenced from OUTSIDE the range, with its outside callers. Use it to check that the host
// replaces a whole subsystem consistently (e.g. every heap function the game reaches is hooked or harmless).
// usage: ... -postScript EntryPoints.java 0xSTART 0xEND [D:/path/out.txt]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;
import ghidra.program.model.symbol.*;
import java.io.PrintWriter;
import java.util.*;

public class EntryPoints extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        Address start = toAddr(a[0]), end = toAddr(a[1]);
        AddressSet range = new AddressSet(start, end);
        StringBuilder out = new StringBuilder();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        for (Function f : fm.getFunctions(range, true)) {
            Set<String> callers = new TreeSet<>();
            for (Reference r : rm.getReferencesTo(f.getEntryPoint())) {
                Address from = r.getFromAddress();
                if (range.contains(from)) continue;
                if (r.getReferenceType() == RefType.EXTERNAL_REF || from.isExternalAddress() || !from.isMemoryAddress()) continue; // ELF symbol export noise
                Function cf = fm.getFunctionContaining(from);
                String who = cf != null ? cf.getName() : ("data@" + from);
                callers.add(who + (r.getReferenceType().isCall() ? "" : "(" + r.getReferenceType() + ")"));
            }
            if (callers.isEmpty()) continue;
            out.append(String.format("0x%X %-14s outside refs %3d: %s%n", f.getEntryPoint().getOffset(), f.getName(),
                callers.size(), String.join(", ", new ArrayList<>(callers).subList(0, Math.min(6, callers.size())))));
        }
        if (a.length > 2) try (PrintWriter w = new PrintWriter(a[2])) { w.print(out); }
        println("\n" + out);
    }
}
