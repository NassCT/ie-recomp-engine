package io.github.nassct.ierecomp;

import java.io.File;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.RandomAccessFile;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.List;

/** A game prepared then installed through the app's own classes (tools/tests/test_phone_prepare.py). */
public final class AndroidPrepareTest {
    private AndroidPrepareTest() {}

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static byte[] head(String path) throws Exception {
        try (FileInputStream in = new FileInputStream(path)) {
            return PrepareKit.readHead(in);
        }
    }

    private static PhonePreparer.Result run(PhonePreparer preparer, String rom, PhonePreparer.Listener listener)
            throws Exception {
        try (RandomAccessFile file = new RandomAccessFile(rom, "r")) {
            Field number = FileDescriptor.class.getDeclaredField("fd");
            number.setAccessible(true);
            return preparer.run("ie1", number.getInt(file.getFD()), 2, listener);
        }
    }

    public static void main(String[] args) throws Exception {
        File files = new File(args[0]);
        PrepareKit kit = new PrepareKit(files, args[5]);
        byte[] rom = head(args[1]);
        check(PrepareKit.kindOf(head(args[4])) == PrepareKit.Kind.KIT, "a kit");
        check(PrepareKit.kindOf(rom) == PrepareKit.Kind.CARTRIDGE, "a cartridge");
        check(PrepareKit.kindOf(new byte[10]) == PrepareKit.Kind.OTHER, "neither");
        check(!kit.isInstalled() && kit.gameOf(rom) == null, "no kit yet");
        for (String sum : new String[] {"", args[5].replace(args[5].charAt(0), 'x'), args[5].substring(1) + "0"}) {
            try (FileInputStream in = new FileInputStream(args[4])) {
                new PrepareKit(files, sum).install(in);
                check(false, "only the kit of this app: " + sum);
            } catch (IllegalArgumentException | java.io.IOException expected) {
                check(!kit.isInstalled() && !new File(files, "kit.part").exists(), "nothing of it stays");
                check(!new PrepareKit(files, sum).isInstalled(), "under no name");
            }
        }
        for (int i = 0; i < 2; i++) {  // the second replaces the first
            try (FileInputStream in = new FileInputStream(args[4])) {
                kit.install(in);
            }
        }
        check(kit.isInstalled() && "ie1".equals(kit.gameOf(rom)) && kit.gameOf(head(args[2])) == null, "its games");
        check(new File(files, "kit.part").mkdirs() && new File(files, "kit/old/packs").mkdirs(), "leftovers");
        kit.removeOthers();
        check(new File(files, "kit").list().length == 1 && !new File(files, "kit.part").exists() && kit.isInstalled(),
                "only this app's kit is kept");
        PhonePreparer preparer = new PhonePreparer(files, kit, args[3], "arm64-v8a");
        check(run(new PhonePreparer(files, kit, "9.9.9", "arm64-v8a"), args[1], null).code == PhonePreparer.WRONG_KIT,
                "a kit for another version is refused at once");
        final List<Integer> steps = new ArrayList<Integer>();
        PhonePreparer.Listener all = new PhonePreparer.Listener() {
            @Override
            public boolean onProgress(int step, int done) {
                if (!steps.contains(step)) steps.add(step);
                return true;
            }
        };
        check(preparer.readyModules().isEmpty(), "nothing ready at first");
        check(run(preparer, args[2], all).code == PhonePreparer.UNKNOWN_CARTRIDGE, "another file is refused");
        check(run(preparer, args[1], new PhonePreparer.Listener() {
            @Override
            public boolean onProgress(int step, int done) {
                return step < 2;
            }
        }).code == PhonePreparer.STOPPED, "stopped by the listener");
        try {
            run(preparer, args[1], new PhonePreparer.Listener() {
                @Override
                public boolean onProgress(int step, int done) {
                    throw new IllegalStateException("from Java");
                }
            });
            check(false, "an exception of the listener comes back");
        } catch (java.io.IOException e) {
            check(e.getCause() instanceof IllegalStateException, "with its cause: " + e.getCause());
        }
        steps.clear();
        PhonePreparer.Result result = run(preparer, args[1], all);
        check(result.code == PhonePreparer.DONE, "done: " + result.code + " " + result.message);
        check(steps.size() == 5, "five steps: " + steps);

        List<File> ready = preparer.readyModules();
        check(ready.size() == 1, "one module ready");
        ModuleStore store = new ModuleStore(files, args[3], "arm64-v8a");
        try {
            new ModuleStore(files, "9.9.9", "arm64-v8a").installPrepared(ready.get(0), kit);
            check(false, "refused by another version of the app");
        } catch (IllegalArgumentException e) {
            check(ModuleError.classify(e).code == ModuleError.Code.ENGINE_MISMATCH, "with its reason: " + e);
        }
        check(preparer.readyModules().size() == 1, "still there: only the caller throws it away");
        ModuleStore.InstalledModule installed = store.installPrepared(ready.get(0), kit);
        check(installed.compatible && installed.pakFile.isFile(), "installed");
        check(!installed.libraryFile.canWrite() || "root".equals(System.getProperty("user.name")), "read-only");
        check(new File(installed.moduleDir, "game/achievements/icons/a.png").isFile(), "achievements");
        check(store.listInstalled().size() == 1, "in the library");
        check(preparer.readyModules().isEmpty(), "taken");

        check(PhonePreparer.jobsFor(3900L << 20, 8) == 1, "4 GB: one file at a time");
        check(PhonePreparer.jobsFor(5500L << 20, 8) == 2, "6 GB: two");
        check(PhonePreparer.jobsForPreparation(8000L << 20, 3000L << 20, 8, false, false, true) == 2,
                "IE3: two only on a cool phone with headroom");
        check(PhonePreparer.jobsForPreparation(8000L << 20, 3000L << 20, 8, false, true, true) == 1,
                "warm phone: one file at a time");
        check(PhonePreparer.jobsForPreparation(8000L << 20, 1500L << 20, 8, false, false, true) == 1,
                "busy phone: one file at a time");
        check(PhonePreparer.jobsForPreparation(5500L << 20, 3000L << 20, 8, false, false, true) == 1,
                "IE3 on a 6 GB phone: one file at a time");
        try {
            preparer.workOf("../x");
            check(false, "a game's name is not a path");
        } catch (IllegalArgumentException expected) {
            // as it must
        }
        new PrepareKit(files, "").removeOthers();
        check(!kit.isInstalled() && !new PrepareKit(files, "").isInstalled(), "an app without a kit keeps none");
        System.out.println("ok");
    }
}
