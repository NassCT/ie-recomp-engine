// Decompiles all functions of the named memory blocks, one C-like file per block.
// Called by "tools/analyze.py export <block>...". Script arguments: <output dir> <block>...
//@category NTR

import java.io.File;
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.MemoryBlock;

public class ExportC extends GhidraScript {

    /** Decompiler time limit per function, in seconds. */
    private static final int TIMEOUT_SECONDS = 60;

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        File outputDir = new File(args[0]);
        outputDir.mkdirs();
        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        for (int i = 1; i < args.length; i++) {
            String name = args[i];
            MemoryBlock block = currentProgram.getMemory().getBlock(name);
            if (block == null) {
                printerr("no block " + name);
                continue;
            }
            exportBlock(decompiler, block, new File(outputDir, name + ".c"));
        }
        decompiler.dispose();
    }

    /** Every function whose entry lies in the block, in address order, into one file. */
    private void exportBlock(DecompInterface decompiler, MemoryBlock block, File file) throws Exception {
        AddressSet range = new AddressSet(block.getStart(), block.getEnd());
        try (PrintWriter out = new PrintWriter(file, "UTF-8")) {
            for (Function function : currentProgram.getFunctionManager().getFunctions(range, true)) {
                DecompileResults results = decompiler.decompileFunction(function, TIMEOUT_SECONDS, monitor);
                out.printf("// @ %s size=%#x%n", function.getEntryPoint(), function.getBody().getNumAddresses());
                if (results.decompileCompleted()) {
                    out.println(results.getDecompiledFunction().getC());
                } else {
                    out.println("// " + function.getName() + ": " + results.getErrorMessage());
                }
            }
        }
    }
}
