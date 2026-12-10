// Writes the disassembly of selected functions of the game program to a text file.
// Called by "tools/analyze.py asm <target>...". Script arguments:
//   <output file> <target>...   where a target is 0xADDRESS, ovNNN:0xADDRESS or a function name
//@category NTR

import java.io.PrintWriter;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;

public class Disasm extends GhidraScript {

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(args[0], "UTF-8")) {
            for (int i = 1; i < args.length; i++) {
                write(out, args[i]);
            }
        }
    }

    /** One function's header line and its instructions in address order. */
    private void write(PrintWriter out, String target) {
        Function function = findFunction(target);
        if (function == null) {
            out.printf("; %s: no function%n%n", target);
            return;
        }
        out.printf("; %s @ %s%n", function.getName(), function.getEntryPoint());
        var instructions = currentProgram.getListing().getInstructions(function.getBody(), true);
        for (Instruction instruction : instructions) {
            out.printf("  %s  %s%n", instruction.getAddress(), instruction);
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
