// Lays out the game's memory map over an imported ARM9 static image and applies dsd symbols.
// Run as a headless preScript by "tools/analyze.py ghidra", which also writes the manifest.
//
// Single argument: a manifest, one tab-separated entry per line:
//   main     <symbols.txt>                                  symbols of the imported "ram" block
//   block    <name> <base hex> <data file> <symbols.txt|->  ordinary block (ITCM, DTCM)
//   overlay  <name> <base hex> <data file> <symbols.txt|->  overlay block in its own address space
//
// Every block is created and every function's ARM/Thumb mode is recorded before any code is
// disassembled, so flowing out of one function can never decide the mode of another.
//@category NTR

import java.io.File;
import java.io.FileInputStream;
import java.math.BigInteger;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import ghidra.app.cmd.disassemble.ArmDisassembleCommand;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.address.AddressSpace;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;

public class ImportGame extends GhidraScript {

    /** A dsd symbols.txt line: name, kind, optional "(params)" and address. */
    private static final Pattern SYMBOL_LINE = Pattern.compile(
        "^(\\S+) kind:(function|data|bss|label)(?:\\(([^)]*)\\))? addr:(0x[0-9a-fA-F]+)");
    /** The size of a function, inside its params. */
    private static final Pattern SIZE_PARAM = Pattern.compile("size=(0x[0-9a-fA-F]+)");
    private static final long MAIN_RAM = 0x02000000L;

    /** One symbol; params is the text between the parentheses after the kind, or "". */
    private record DsdSymbol(String name, String kind, String params, Address address) {
        boolean isFunction() {
            return kind.equals("function");
        }

        boolean isThumb() {
            return params.startsWith("thumb");
        }
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length != 1) {
            throw new IllegalArgumentException("usage: ImportGame <manifest>");
        }
        MemoryBlock ram = currentProgram.getMemory().getBlock(toAddr(MAIN_RAM));
        ram.setName("ram");
        ram.setWrite(true);
        ram.setExecute(true);

        List<DsdSymbol> symbols = readManifest(new File(args[0]));
        setThumbModes(symbols);
        applySymbols(symbols);
    }

    /** Creates the blocks the manifest lists and returns the symbols of every symbols file. */
    private List<DsdSymbol> readManifest(File manifest) throws Exception {
        List<DsdSymbol> symbols = new ArrayList<>();
        for (String line : Files.readAllLines(manifest.toPath())) {
            if (line.isBlank()) {
                continue;
            }
            String[] field = line.split("\t");
            switch (field[0]) {
                case "main" -> readSymbols(new File(field[1]), null, symbols);
                case "block", "overlay" -> {
                    boolean overlay = field[0].equals("overlay");
                    MemoryBlock block = createBlock(field[1], Long.decode(field[2]), new File(field[3]), overlay);
                    if (!field[4].equals("-")) {
                        readSymbols(new File(field[4]), block.getStart().getAddressSpace(), symbols);
                    }
                }
                default -> throw new IllegalArgumentException("bad manifest line: " + line);
            }
        }
        return symbols;
    }

    /** Records the ARM or Thumb mode (TMode register) at every function entry. */
    private void setThumbModes(List<DsdSymbol> symbols) throws Exception {
        Register thumbMode = currentProgram.getRegister("TMode");
        for (DsdSymbol symbol : symbols) {
            if (symbol.isFunction()) {
                BigInteger mode = symbol.isThumb() ? BigInteger.ONE : BigInteger.ZERO;
                currentProgram.getProgramContext().setValue(thumbMode, symbol.address, symbol.address, mode);
            }
        }
    }

    /** Labels data symbols, disassembles and creates functions, then prints a summary. */
    private void applySymbols(List<DsdSymbol> symbols) throws Exception {
        int functions = 0;
        int labels = 0;
        int failed = 0;
        for (DsdSymbol symbol : symbols) {
            if (!symbol.isFunction()) {
                createLabel(symbol.address, symbol.name, true, SourceType.IMPORTED);
                labels++;
                continue;
            }
            if (getInstructionAt(symbol.address) == null) {
                new ArmDisassembleCommand(symbol.address, null, symbol.isThumb()).applyTo(currentProgram, monitor);
            }
            Function function = getFunctionAt(symbol.address);
            if (function == null) {
                function = defineFunction(symbol);
            }
            if (function == null) {
                failed++;
                continue;
            }
            function.setName(symbol.name, SourceType.IMPORTED);
            functions++;
        }
        println(String.format("ImportGame: %d functions, %d labels, %d failed", functions, labels, failed));
    }

    /**
     * Creates the function of a symbol: over exactly its size when the symbol gives one,
     * else with Ghidra's own body analysis. Returns null (after logging) on failure.
     */
    private Function defineFunction(DsdSymbol symbol) {
        Matcher size = SIZE_PARAM.matcher(symbol.params);
        try {
            if (!size.find()) {
                return createFunction(symbol.address, symbol.name);
            }
            Address last = symbol.address.add(Long.decode(size.group(1)) - 1);
            return currentProgram.getFunctionManager().createFunction(symbol.name, symbol.address,
                new AddressSet(symbol.address, last), SourceType.IMPORTED);
        } catch (Exception e) {
            printerr("could not create function " + symbol.name + ": " + e.getMessage());
            return null;
        }
    }

    /** A read/write/execute initialized block filled from a data file. */
    private MemoryBlock createBlock(String name, long base, File data, boolean overlay) throws Exception {
        try (FileInputStream in = new FileInputStream(data)) {
            MemoryBlock block = currentProgram.getMemory().createInitializedBlock(
                name, toAddr(base), in, data.length(), monitor, overlay);
            block.setRead(true);
            block.setWrite(true);
            block.setExecute(true);
            return block;
        }
    }

    /** Appends the symbols of a dsd symbols file; space null means the default address space. */
    private void readSymbols(File file, AddressSpace space, List<DsdSymbol> out) throws Exception {
        for (String line : Files.readAllLines(file.toPath())) {
            Matcher match = SYMBOL_LINE.matcher(line);
            if (!match.find()) {
                continue;
            }
            long offset = Long.decode(match.group(4));
            Address address = space == null ? toAddr(offset) : space.getAddress(offset);
            String params = match.group(3) == null ? "" : match.group(3);
            out.add(new DsdSymbol(match.group(1), match.group(2), params, address));
        }
    }
}
