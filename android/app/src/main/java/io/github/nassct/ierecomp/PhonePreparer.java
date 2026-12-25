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

    public PhonePreparer(File filesRoot, PrepareKit kit, String engineVersion, String cpuAbi) {
        this.engineVersion = engineVersion;
        this.cpuAbi = cpuAbi;
        this.kit = kit;
        prepareRoot = new File(filesRoot, "prepare");
    }

    public File workOf(String game) {
        return new File(prepareRoot, safe(game));
    }

    /** The modules waiting for the app to take them. A game may have two: IE2 has two versions. */
    public List<File> readyModules() {
        List<File> out = new ArrayList<File>();
        File[] works = prepareRoot.listFiles();
        if (works == null) return out;
        for (File work : works) {
            File[] modules = work.listFiles();
            if (modules == null) continue;
            for (File module : modules) {
                if (module.getName().startsWith("module-") && module.isDirectory()) out.add(module);
            }
        }
        return out;
    }

    /** Null when the pack is for this app, else what is wrong. */
    private String problemOf(File pack) throws IOException {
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
                ModuleManifest.parse(new String(text, StandardCharsets.UTF_8)
                        .replace("{library_sha256}", none).replace("{pak_sha256}", none))
                        .validate(engineVersion, cpuAbi);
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

    /** Blocks until the game is ready, or not. {@code cartridge} is an open file descriptor, which
     *  stays the caller's. */
    public Result run(final String game, final int cartridge, final int jobs, final Listener listener)
            throws IOException, InterruptedException {
        final File library = kit.library();
        final File pack = kit.packOf(safe(game));
        final File work = workOf(game);
        if (!library.isFile() || !pack.isDirectory()) {
            throw new IOException("The kit is absent");
        }
        String problem = problemOf(pack);
        if (problem != null) return new Result(WRONG_KIT, problem);
        // Android 14+: only a read-only file may be loaded.
        ModuleStore.enforceReadOnly(library);
        final Result[] result = new Result[1];
        final Throwable[] wrong = new Throwable[1];
        // The translator goes deeper than Java's usual stack allows.
        Thread thread = new Thread(null, new Runnable() {
            @Override
            @SuppressWarnings("UnsafeDynamicallyLoadedCode")
            public void run() {
                try {
                    System.load(library.getAbsolutePath());
                    byte[] said = new byte[4096];
                    int code = prepare(pack.getAbsolutePath(), cartridge, work.getAbsolutePath(), jobs, listener, said);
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
}
