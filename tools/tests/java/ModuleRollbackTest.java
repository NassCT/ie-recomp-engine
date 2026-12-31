package io.github.nassct.ierecomp;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.UUID;
import java.util.concurrent.TimeUnit;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class ModuleRollbackTest {
    private static final String VERSION = "0.1.0", ID = "ie3ogre", LIB = "libie3_eur.so";
    private static final String STATE = "ie3ogre-slot0.state";
    private static final String ZERO = String.format("%064d", 0);
    private static final byte[] OLD = {127, 'E', 'L', 'F', 1};
    private static final byte[] NEW = {127, 'E', 'L', 'F', 2};
    private static final byte[] SLOT = {4, 5, 6}, SIDE = {7, 8}, SAVE = {9, 1};

    private static void check(boolean value, String message) {
        if (!value) throw new AssertionError(message);
    }
    private static String sha(byte[] bytes) throws Exception {
        StringBuilder out = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(bytes)) out.append(String.format("%02x", b));
        return out.toString();
    }
    private static String manifest(byte[] lib) throws Exception {
        return "{\"format_version\":1,\"abi_version\":3,\"host_only\":true,\"engine_version\":\"" + VERSION +
                "\",\"sdl_version\":\"3.4.18\",\"abi\":\"arm64-v8a\",\"module_id\":\"" + ID +
                "\",\"game_id\":\"ie3_eur\",\"game_code\":\"AXGP\",\"region\":\"EU\",\"languages\":[\"fr\"]," +
                "\"title\":\"Synthetic\",\"library\":\"" + LIB + "\",\"library_sha256\":\"" + sha(lib) +
                "\",\"pak\":\"\",\"pak_sha256\":\"\",\"engine\":\"3ds\",\"cartridge_sha256\":\"" + ZERO + "\"}";
    }
    private static void item(ZipOutputStream zip, String name, byte[] bytes) throws Exception {
        zip.putNextEntry(new ZipEntry(name)); zip.write(bytes); zip.closeEntry();
    }
    private static byte[] bundle(byte[] lib) throws Exception {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            item(zip, "module.json", manifest(lib).getBytes(StandardCharsets.UTF_8));
            item(zip, LIB, lib);
        }
        return bytes.toByteArray();
    }
    private static ModuleStore store(File root) {
        return new ModuleStore(root, ModuleManifest.HOST_APP_ID, VERSION, "arm64-v8a", VERSION);
    }
    private static File target(File root) { return new File(root, "modules/" + ID); }
    private static File states(File root) { return new File(root, "data/" + ID + "/savestates"); }
    private static File history(File root) { return new File(root, "rollback/archive/" + ID); }
    private static void write(File root, String rel, byte[] bytes) throws Exception {
        File file = new File(root, rel);
        check(file.getParentFile().isDirectory() || file.getParentFile().mkdirs(), "create " + rel);
        Files.write(file.toPath(), bytes);
    }
    private static void bytes(File file, byte[] expected) throws Exception {
        check(Arrays.equals(Files.readAllBytes(file.toPath()), expected), "unchanged bytes: " + file.getName());
    }
    private static void fixture(File root) throws Exception {
        check(root.mkdir(), "fixture directory");
        store(root).installFromZip(new ByteArrayInputStream(bundle(OLD)), false);
        write(states(root), STATE, SLOT);
        write(states(root), STATE + ".png", SIDE);
        write(states(root), STATE + ".txt", SIDE);
        write(states(root), "mods-test/" + STATE, SLOT);
        write(states(root), "ie3ogre-slot1.state", SIDE);
        write(root, "data/" + ID + "/saves/player.dat", SAVE);
    }
    private static void playerBytes(File root) throws Exception {
        bytes(new File(states(root), "ie3ogre-slot1.state"), SIDE);
        bytes(new File(root, "data/" + ID + "/saves/player.dat"), SAVE);
    }
    private static File archive(File root, boolean oldBuild) {
        File[] entries = history(root).listFiles();
        check(entries != null && entries.length == 1, "one private history entry");
        File entry = entries[0];
        check(new File(entry, "old-module").exists() == oldBuild, "previous module status");
        return entry;
    }
    private static void crashChild(File root, String phase) throws Exception {
        // Simulate process death at actual rename boundaries, retaining the
        // operating-system lease until halt() releases it.
        GameSession lease = GameSession.acquire(root);
        check(lease != null, "child lease");
        File history = history(root);
        check(history.mkdirs(), "history parent");
        File pending = new File(root, "rollback/.pending-" + ID + "-" + UUID.randomUUID());
        check(pending.mkdir(), "pending journal");
        File suspend = new File(pending, "suspend");
        check(suspend.mkdir(), "suspend archive parent");
        check(new File(states(root), STATE).renameTo(new File(suspend, STATE)), "move automatic slot");
        check(new File(states(root), STATE + ".png").renameTo(new File(suspend, STATE + ".png")), "move sidecar");
        if (!phase.equals("states") && !phase.equals("conflict")) {
            // Complete the remaining automatic-state moves before moving the old module.
            check(new File(states(root), STATE + ".txt").renameTo(new File(suspend, STATE + ".txt")), "move text sidecar");
            check(new File(suspend, "mods-test").mkdir(), "archive modified-game directory");
            check(new File(states(root), "mods-test/" + STATE).renameTo(new File(suspend, "mods-test/" + STATE)), "move modded slot");
            check(target(root).renameTo(new File(pending, "old-module")), "move old module");
            if (phase.equals("new")) {
                check(new File(root, "new-staging").renameTo(target(root)), "move new module");
            } else if (phase.equals("restored")) {
                check(new File(pending, "old-module").renameTo(target(root)), "restore old module before second crash");
            }
        }
        Runtime.getRuntime().halt(0);
    }
    private static void simulateCrash(File root, String phase) throws Exception {
        fixture(root);
        if (phase.equals("new")) {
            write(root, "new-staging/module.json", manifest(NEW).getBytes(StandardCharsets.UTF_8));
            write(root, "new-staging/" + LIB, NEW);
        }
        Process process = new ProcessBuilder(new File(System.getProperty("java.home"), "bin/java").getPath(),
                "-Xmx64m", "-cp", System.getProperty("java.class.path"), ModuleRollbackTest.class.getName(),
                root.getPath(), phase).inheritIO().start();
        check(process.waitFor(15, TimeUnit.SECONDS) && process.exitValue() == 0, "child exits at " + phase);
        if (phase.equals("conflict")) write(states(root), STATE, NEW);
        ModuleStore store = store(root);
        store.recoverPendingReplacements();
        store.recoverPendingReplacements(); // idempotent
        check(store.listInstalled().size() == 1, "module visible after recovery");
        bytes(new File(target(root), LIB), phase.equals("new") ? NEW : OLD);
        File archived = archive(root, phase.equals("new"));
        if (phase.equals("new")) {
            bytes(new File(archived, "old-module/" + LIB), OLD);
            bytes(new File(archived, "suspend/" + STATE), SLOT);
            bytes(new File(archived, "suspend/" + STATE + ".png"), SIDE);
            bytes(new File(archived, "suspend/" + STATE + ".txt"), SIDE);
            bytes(new File(archived, "suspend/mods-test/" + STATE), SLOT);
            check(!store.hasSuspendState(ID), "new module cannot resume old slot");
        } else {
            bytes(new File(states(root), STATE), phase.equals("conflict") ? NEW : SLOT);
            if (phase.equals("conflict")) {
                bytes(new File(archived, "suspend/" + STATE), SLOT);
                bytes(new File(archived, "suspend/" + STATE + ".png"), SIDE);
                check(!new File(states(root), STATE + ".png").exists(), "no mismatched archived sidecar restored");
            } else {
                bytes(new File(states(root), STATE + ".png"), SIDE);
            }
            bytes(new File(states(root), STATE + ".txt"), SIDE);
            bytes(new File(states(root), "mods-test/" + STATE), SLOT);
            check(store.hasSuspendState(ID), "old module retains quick resume");
        }
        playerBytes(root);
    }

    public static void main(String[] args) throws Exception {
        if (args.length == 2) { crashChild(new File(args[0]), args[1]); return; }
        File base = new File(args[0]);
        File success = new File(base, "success");
        fixture(success);
        ModuleStore store = store(success);
        // Installing while the actual game lease is held cannot move files.
        try (GameSession lease = GameSession.acquire(success)) {
            check(lease != null, "game lease");
            try { store.installFromZip(new ByteArrayInputStream(bundle(NEW)), false); throw new AssertionError("Live game replacement"); }
            catch (IOException expected) { }
        }
        bytes(new File(target(success), LIB), OLD);
        bytes(new File(states(success), STATE), SLOT);
        store.installFromZip(new ByteArrayInputStream(bundle(NEW)), false);
        File archive = archive(success, true);
        bytes(new File(target(success), LIB), NEW);
        bytes(new File(archive, "old-module/" + LIB), OLD);
        bytes(new File(archive, "suspend/" + STATE), SLOT);
        bytes(new File(archive, "suspend/" + STATE + ".png"), SIDE);
        bytes(new File(archive, "suspend/" + STATE + ".txt"), SIDE);
        bytes(new File(archive, "suspend/mods-test/" + STATE), SLOT);
        check(!store.hasSuspendState(ID), "automatic state archived");
        playerBytes(success);
        store.cleanupOrphanedTempDirs();
        check(archive.isDirectory(), "history is not automatically deleted");

        // A real failed rename runs the same rollback code, before returning an
        // error, rather than leaving the former playable module stranded.
        File failed = new File(base, "failed");
        fixture(failed);
        try (GameSession lease = GameSession.acquire(failed)) {
            check(lease != null, "rollback lease");
            try { new ModuleReplacement(failed).replace(new File(failed, "missing"), target(failed), ID); throw new AssertionError("Missing staging accepted"); }
            catch (IOException expected) { }
        }
        bytes(new File(target(failed), LIB), OLD);
        bytes(new File(states(failed), STATE), SLOT);
        bytes(new File(states(failed), STATE + ".png"), SIDE);
        bytes(new File(states(failed), STATE + ".txt"), SIDE);
        bytes(new File(states(failed), "mods-test/" + STATE), SLOT);
        playerBytes(failed);

        for (String phase : new String[]{"states", "old", "new", "restored", "conflict"}) {
            simulateCrash(new File(base, phase), phase);
        }
        System.out.println("ok");
    }
}
