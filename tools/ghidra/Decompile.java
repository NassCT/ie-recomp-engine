// Writes the decompiled C of selected functions of the game program to a text file.
// Called by "tools/analyze.py decompile <addr|name>...". Script arguments:
//   <output file> <target>...   where a target is 0xADDRESS, ovNNN:0xADDRESS or a function name
//@category NTR

import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class Decompile extends GhidraScript {

    /** Decompiler time limit per function, in seconds. */
    private static final int TIMEOUT_SECONDS = 60;

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(args[0], "UTF-8")) {
            for (int i = 1; i < args.length; i++) {
                write(decompiler, out, args[i]);
            }
        }
        decompiler.dispose();
    }

    /** One function's header comment and C code, or a note when the target has no function. */
    private void write(DecompInterface decompiler, PrintWriter out, String target) {
        Function function = findFunction(target);
        if (function == null) {
            out.printf("// %s: no function%n%n", target);
            return;
        }
        DecompileResults results = decompiler.decompileFunction(function, TIMEOUT_SECONDS, monitor);
        out.printf("// %s @ %s (%d bytes)%n", function.getName(), function.getEntryPoint(),
            function.getBody().getNumAddresses());
        if (results.decompileCompleted()) {
            out.println(results.getDecompiledFunction().getC());
        } else {
            out.println("// " + results.getErrorMessage());
        }
        out.println();
    }

    /**
     * The function a target names: the first global function of that name, or, for a target
     * containing "0x", the function starting at or containing the address. "space:0xADDRESS"
     * selects an address space (an overlay); otherwise the default space is used.
     */
    private Function findFunction(String target) {
        if (!target.contains("0x")) {
            var named = getGlobalFunctions(target);
            return named.isEmpty() ? null : named.get(0);
        }
        String[] fields = target.split(":");
        Address address;
        if (fields.length == 2) {
            address = currentProgram.getAddressFactory().getAddressSpace(fields[0])
                .getAddress(Long.decode(fields[1]));
        } else {
            address = toAddr(Long.decode(fields[0]));
        }
        Function function = getFunctionAt(address);
        return function != null ? function : getFunctionContaining(address);
    }
}
