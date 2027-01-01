package io.github.nassct.ierecomp;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;

/**
 * A new version of the app over the old one: the phone keeps the app's files, the engine is another. The
 * game prepared before is listed but has to be prepared again, and that touches none of the player's files.
 * Arguments: work folder, old engine version, its module, new engine version, its module.
 */
public final class AppUpdateTest {
    private static final String[] PLAYER = {
        "ie1.ini", "saves/ie1.sav", "saves/ie1.iesave", "saves/ie1.achievements.json", "saves/backups/1.sav",
        "savestates/ie1-slot1.state", "screenshots/1.png"};

    private AppUpdateTest() {}

    private static void check(boolean condition, String what) {
        if (!condition) throw new AssertionError(what);
    }

    private static ModuleStore.InstalledModule install(ModuleStore store, String bundle) throws Exception {
        try (InputStream in = new FileInputStream(bundle)) {
            return store.installFromZip(in, true);
        }
    }

    private static void checkPlayerFiles(File data, String when) throws Exception {
        for (String name : PLAYER) {
            File file = new File(data, name);
            check(file.isFile() && Arrays.equals(Files.readAllBytes(file.toPath()), name.getBytes(StandardCharsets.UTF_8)),
                    name + " changed " + when);
        }
    }

    public static void main(String[] args) throws Exception {
        File files = new File(new File(args[0]).getCanonicalFile(), "files");
        ModuleStore before = new ModuleStore(files, args[1], "arm64-v8a");
        ModuleStore.InstalledModule old = install(before, args[2]);
        check(old.compatible, "the game does not start in the app that prepared it");
        for (String name : PLAYER) {
            File file = new File(old.dataDir, name);
            check(file.getParentFile().isDirectory() || file.getParentFile().mkdirs(), "no folder for " + name);
            Files.write(file.toPath(), name.getBytes(StandardCharsets.UTF_8));
        }
        File left = new File(old.dataDir, "savestates/ie1-slot0.state");
        Files.write(left.toPath(), new byte[] {1});

        ModuleStore after = new ModuleStore(files, args[3], "arm64-v8a");
        ModuleStore.InstalledModule kept = after.listInstalled().get(0);
        check(!kept.compatible, "a game of the old engine would start in the new app");
        check(kept.dataDir.equals(old.dataDir), "the player's files are looked for elsewhere");
        checkPlayerFiles(kept.dataDir, "with the update");
        check(left.isFile(), "the game left open is gone before the game is prepared again");

        ModuleStore.InstalledModule made = install(after, args[4]);
        check(made.compatible && after.listInstalled().size() == 1, "the game prepared again does not start");
        checkPlayerFiles(made.dataDir, "when the game was prepared again");
        check(!left.exists(), "the game left open in the old engine would be loaded by the new one");
        System.out.println("ok");
    }
}
