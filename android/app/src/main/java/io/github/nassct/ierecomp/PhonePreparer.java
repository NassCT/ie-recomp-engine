package io.github.nassct.ierecomp;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * A game prepared on the phone itself, from the player's cartridge file (roadmap 2.7.e, decision
 * 0015). The work is done by the compiler's library (android/compiler/prepare.h), which is not in
 * the app but in a kit:
 * <ul>
 *   <li>the kit ({@link PrepareKit}): the library, and a folder of tools/phone.py pack for each game</li>
 *   <li>{@code files/prepare/<game>/}: the work under way, then {@code module-<id>/}, ready for
 *       {@link ModuleStore#installPrepared}</li>
 * </ul>
 * {@link #run} goes on from where it was interrupted. It belongs in a process of its own
 * ({@link PrepareService}), which must end afterwards: the linker works only once, and a fault of
 * the compiler must not take the app with it.
 *
 * Pure Java 8 (no Android dependencies) for direct JVM unit testing.
 */
public final class PhonePreparer {
    // prepare.h
    public static final int DONE = 0;
    public static final int FAILED = 1;
    public static final int STOPPED = 2;
    public static final int UNKNOWN_CARTRIDGE = 3;
    public static final int NO_ROOM = 4;
    /** Said here, before minutes of work for nothing: the kit is for another version of the app. */
    public static final int WRONG_KIT = 5;
    public static final int LOCAL_FILE_REQUIRED = 6;

    /** Sent within the app when a preparation has ended, with its code and message. */
    public static final String ACTION_ENDED = "io.github.nassct.ierecomp.PREPARE_ENDED";
    public static final String EXTRA_CODE = "code";
    public static final String EXTRA_MESSAGE = "message";

    private static final long STACK_BYTES = 8L << 20;
    private static final long GIB = 1L << 30;

    public interface Listener {
        /** The step (0 to 4: reading, translation, compilation, link, end) and how much of it is
         *  done, out of 1000. False stops soon after. */
        boolean onProgress(int step, int done);

        /**
         * Optional exact compile-stage detail from a newer compiler kit.
         * Counts are completed translation units (including accepted cache
         * objects) and their source lengths, not whole-job progress. Older kit
         * JNI only calls onProgress; older listener implementations continue
         * to work without implementing this method. False requests cancellation.
         */
        default boolean onCompileProgress(int attempt, int completed, int total, int reused,
                                          long sourceBytesDone, long sourceBytesTotal,
                                          boolean cacheVerified) {
            return true;
        }
    }

    public static final class Result {
        public final int code;
        /** Why it failed, or the number of MiB to free. */
        public final String message;

        Result(int code, String message) {
            this.code = code;
            this.message = message;
        }
    }

    private final PrepareKit kit;
    private final File prepareRoot;

    private final String engineVersion;
    private final String cpuAbi;
    private final String engine3dsVersion;

    public PhonePreparer(File filesRoot, PrepareKit kit, String engineVersion, String cpuAbi) {
        this(filesRoot, kit, engineVersion, cpuAbi, "");
    }

    public PhonePreparer(File filesRoot, PrepareKit kit, String engineVersion, String cpuAbi, String engine3dsVersion) {
        this.engineVersion = engineVersion;
        this.engine3dsVersion = engine3dsVersion;
        this.cpuAbi = cpuAbi;
        this.kit = kit;
        // Each authenticated archive has an independent workspace. In
        // particular orphan output from an earlier app/kit must not silently
        // replace a working module after an update. Only what was compiled is
        // taken from an older one (takeCompiledBefore).
        String fingerprint = kit.fingerprint();
        prepareRoot = new File(new File(filesRoot, "prepare"),
                ModuleManifest.isValidSha256Hex(fingerprint) ? fingerprint : "none");
    }

    public File workOf(String game) {
        return new File(prepareRoot, safe(game));
    }

    /** The modules waiting for the app to take them. A game may have two: IE2 has two versions. */
    public List<File> readyModules() {
        List<File> out = new ArrayList<File>();
        if (!kit.isInstalled() || !ModuleManifest.isValidSha256Hex(kit.fingerprint())) return out;
        try {
            File base = prepareRoot.getParentFile().getParentFile().getCanonicalFile();
            File expected = new File(base, "prepare/" + kit.fingerprint());
            if (!expected.getCanonicalFile().equals(expected)) return out;
            File[] works = expected.listFiles();
            if (works == null) return out;
            for (File work : works) {
                if (!ModuleManifest.isSafeModuleId(work.getName()) || !work.getCanonicalFile().equals(work)) continue;
                File[] modules = work.listFiles();
                if (modules == null) continue;
                for (File module : modules) {
                    String name = module.getName();
                    if (name.startsWith("module-") && ModuleManifest.isSafeModuleId(name.substring(7))
                            && module.isDirectory() && module.getCanonicalFile().equals(module)) out.add(module);
                }
            }
        } catch (IOException ignored) {
            // An inaccessible workspace cannot contain a safe ready output.
        }
        return out;
    }

    /** The workspaces of this game left by the kits of other versions of the app. */
    private List<File> olderWorks(String game) throws IOException {
        List<File> out = new ArrayList<File>();
        File root = prepareRoot.getParentFile().getCanonicalFile();
        File[] kits = root.listFiles();
        if (kits == null) return out;
        for (File older : kits) {
            if (older.getName().equals(prepareRoot.getName()) || !ModuleManifest.isValidSha256Hex(older.getName())) continue;
            File work = new File(older, safe(game));
            if (work.isDirectory() && work.getCanonicalFile().equals(work)) out.add(work);
        }
        return out;
    }

    /**
     * Most of a game's code comes out the same with the next kit. Each object says what it was made
     * from, and the compiler takes only those it would make again. They are moved: the kit that made
     * them is gone. Nothing to take, or no way to: everything is compiled.
     */
    private void takeCompiledBefore(String game) {
        try {
            File mine = new File(workOf(game), "obj");
            if (mine.exists()) return;
            File newest = null;
            for (File work : olderWorks(game)) {
                File made = new File(work, "obj");
                if (made.isDirectory() && made.getCanonicalFile().equals(made)
                        && (newest == null || made.lastModified() > newest.lastModified())) newest = made;
            }
            if (newest != null && (workOf(game).isDirectory() || workOf(game).mkdirs())) newest.renameTo(mine);
        } catch (IOException ignored) {
            // Only time is lost.
        }
    }

    /** What the other kits left of this game. */
    private void removeOlderWorks(String game) {
        try {
            for (File work : olderWorks(game)) {
                ModuleStore.deleteTreeForceWritable(work);
                work.getParentFile().delete();  // when it was its last game
            }
        } catch (IOException ignored) {
            // Only room is lost.
        }
    }

    /** Null when the pack is for this app, else what is wrong. */
    private String problemOf(File pack, String game) throws IOException {
        File[] files = pack.listFiles();
        if (files == null) return "no pack";
        boolean described = false;
        String none = String.format(Locale.ROOT, "%064d", 0);
        for (File file : files) {
            if (!file.getName().startsWith("module-")) continue;
            described = true;
            byte[] text = new byte[(int) Math.min(file.length(), ModuleManifest.MAX_MANIFEST_BYTES)];
            try (DataInputStream in = new DataInputStream(new FileInputStream(file))) {
                in.readFully(text);
            }
            try {
                ModuleManifest manifest = ModuleManifest.parse(new String(text, StandardCharsets.UTF_8)
                        .replace("{library_sha256}", none).replace("{pak_sha256}", none).replace("{cartridge_sha256}", none));
                manifest.validate(engineVersion, cpuAbi, engine3dsVersion);
                if (!game.equals(manifest.gameId) || manifest.is3ds() != PrepareKit.IE3_PACK.equals(game)) {
                    return "the module describes another game";
                }
            } catch (IllegalArgumentException e) {
                return file.getName() + ": " + e.getMessage();
            }
        }
        return described ? null : "the pack describes no game";
    }

    /** Files compiled at once: each needs some 200 MiB. */
    public static int jobsFor(long memoryBytes, int processors) {
        // A "4 GB" phone says a little less than 4 GiB, a "6 GB" one 5.5 or so.
        return memoryBytes > 9 * GIB / 2 && processors > 2 ? 2 : 1;
    }

    /** Avoid a second LLVM worker on a busy/hot phone. IE3 uses more memory
     * for the translated sources and function index, so require headroom even
     * on a phone advertised as having plenty of RAM. */
    public static int jobsForPreparation(long totalMemory, long availableMemory, int processors,
            boolean lowMemory, boolean thermallyConstrained, boolean is3ds) {
        if (lowMemory || thermallyConstrained || availableMemory < 2 * GIB) return 1;
        if (is3ds && totalMemory < 6 * GIB) return 1;
        return jobsFor(totalMemory, processors);
    }

    /** Blocks until the game is ready, or not. {@code cartridge} is an open file descriptor, which
     *  stays the caller's. */
    public Result run(final String game, final int cartridge, final int jobs, final Listener listener)
            throws IOException, InterruptedException {
        final File library = kit.library();
        final File pack = kit.packOf(safe(game));
        final File work = workOf(game);
        final boolean is3ds = PrepareKit.IE3_PACK.equals(game);
        if (is3ds && (!kit.has3ds() || engine3dsVersion.isEmpty())) {
            return new Result(WRONG_KIT, "This app or kit has no 3DS phone compiler");
        }
        if (!library.isFile() || !pack.isDirectory()) {
            throw new IOException("The kit is absent");
        }
        String problem = problemOf(pack, game);
        if (problem != null) return new Result(WRONG_KIT, problem);
        // Android 14+: only a read-only file may be loaded.
        ModuleStore.enforceReadOnly(library);
        if (is3ds) ModuleStore.enforceReadOnly(kit.preparer3dsLibrary());
        takeCompiledBefore(game);
        // This kit can use nothing else of the others' work, and may need its room.
        removeOlderWorks(game);
        final Result[] result = new Result[1];
        final Throwable[] wrong = new Throwable[1];
        // The translator goes deeper than Java's usual stack allows.
        Thread thread = new Thread(null, new Runnable() {
            @Override
            @SuppressWarnings("UnsafeDynamicallyLoadedCode")
            public void run() {
                try {
                    byte[] said = new byte[4096];
                    int code;
                    if (is3ds) {
                        System.load(kit.preparer3dsLibrary().getAbsolutePath());
                        // The Rust front end loads the existing compiler by its
                        // explicit pinned path and calls its C ABI in-process.
                        code = prepare3ds(library.getAbsolutePath(), pack.getAbsolutePath(), cartridge,
                                work.getAbsolutePath(), kit.fingerprint(), jobs, listener, said);
                    } else {
                        System.load(library.getAbsolutePath());
                        code = prepare(pack.getAbsolutePath(), cartridge, work.getAbsolutePath(), jobs, listener, said);
                    }
                    int size = 0;
                    while (size < said.length && said[size] != 0) size++;
                    result[0] = new Result(code, new String(said, 0, size, StandardCharsets.UTF_8));
                } catch (Throwable t) {
                    wrong[0] = t;
                }
            }
        }, "prepare", STACK_BYTES);
        thread.start();
        thread.join();
        if (wrong[0] != null) throw new IOException("The preparation failed", wrong[0]);
        return result[0];
    }

    private static String safe(String game) {
        if (!ModuleManifest.isSafeModuleId(game)) {
            throw new IllegalArgumentException("Invalid game: " + game);
        }
        return game;
    }

    private static native int prepare(
            String pack, int cartridge, String work, int jobs, Listener listener, byte[] message);

    private static native int prepare3ds(String compiler, String pack, int cartridge, String work,
            String kitFingerprint, int jobs, Listener listener, byte[] message);
}
