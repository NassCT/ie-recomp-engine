package io.github.nassct.ierecomp;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class PreparationOriginTest {
    private static final String VERSION = "0.1.0";
    private static final String GAME = "ie3_eur";
    private static final String ID = "ie3ogre";
    private static final String LIB = "libie3_eur.so";
    private static final byte[] ELF = {127, 'E', 'L', 'F', 1, 2, 3};
    private static final String ZERO = String.format("%064d", 0);

    private static String sha(byte[] bytes) throws Exception {
        StringBuilder out = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(bytes)) out.append(String.format("%02x", b));
        return out.toString();
    }
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }
    private static void item(ZipOutputStream zip, String name, byte[] bytes) throws Exception {
        zip.putNextEntry(new ZipEntry(name)); zip.write(bytes); zip.closeEntry();
    }
    private static PrepareKit kit(File root, int build, boolean install) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            item(zip, "kit.txt", new byte[]{(byte) build});
            item(zip, "libie_compiler.so", new byte[]{1});
            item(zip, "libie3_prepare.so", new byte[]{2});
            item(zip, "packs/" + GAME + "/pack-id", sha(new byte[]{(byte) build}).getBytes(StandardCharsets.US_ASCII));
        }
        byte[] zip = out.toByteArray();
        PrepareKit kit = new PrepareKit(root, sha(zip));
        if (install) kit.install(new ByteArrayInputStream(zip));
        return kit;
    }
    private static String manifest(byte[] lib) throws Exception {
        return "{\"format_version\":1,\"abi_version\":3,\"host_only\":true,\"engine_version\":\"" + VERSION +
                "\",\"sdl_version\":\"3.4.18\",\"abi\":\"arm64-v8a\",\"module_id\":\"" + ID +
                "\",\"game_id\":\"" + GAME + "\",\"game_code\":\"AXGP\",\"region\":\"EU\",\"languages\":[\"fr\"]," +
                "\"title\":\"Synthetic\",\"library\":\"" + LIB + "\",\"library_sha256\":\"" + sha(lib) +
                "\",\"pak\":\"\",\"pak_sha256\":\"\",\"engine\":\"3ds\",\"cartridge_sha256\":\"" + ZERO + "\"}";
    }
    private static File ready(File dir, byte[] lib) throws Exception {
        check(dir.mkdirs());
        Files.write(new File(dir, "module.json").toPath(), manifest(lib).getBytes(StandardCharsets.UTF_8));
        Files.write(new File(dir, LIB).toPath(), lib);
        return dir;
    }
    private static PhonePreparer preparer(File root, PrepareKit kit) {
        return new PhonePreparer(root, kit, VERSION, "arm64-v8a", VERSION);
    }
    private static String status(ModuleStore store, PrepareKit kit) {
        return store.preparationOriginStatus(ID, kit);
    }
    public static void main(String[] args) throws Exception {
        File root = new File(args[0], "files");
        check(root.mkdir());
        PrepareKit first = kit(root, 3, true), second = kit(root, 4, true), absent = kit(root, 5, false);
        ModuleStore store = new ModuleStore(root, ModuleManifest.HOST_APP_ID, VERSION, "arm64-v8a", VERSION);
        File old = ready(new File(root, "prepare/" + GAME + "/module-" + ID), ELF);
        check(preparer(root, first).readyModules().isEmpty());
        check(old.isDirectory());
        File stale = ready(new File(preparer(root, first).workOf(GAME), "module-" + ID), ELF);
        check(preparer(root, second).readyModules().isEmpty());
        try { store.installPrepared(stale, second); throw new AssertionError("Wrong workspace accepted"); }
        catch (IOException expected) { }
        check(stale.isDirectory());
        ModuleStore.InstalledModule installed = store.installPrepared(stale, first);
        check(installed.compatible);
        check(status(store, first).equals("current"));
        check(status(store, second).equals("different"));
        check(status(store, absent).equals("unknown"));
        check(store.listInstalled().size() == 1 && store.listInstalled().get(0).compatible);
        File data = store.getDataDirFor(ID);
        check(data.isDirectory());
        File save = new File(data, "player.save");
        Files.write(save.toPath(), new byte[]{7, 9});
        // Corrupt new module does not replace the working one or its origin.
        File newReady = ready(new File(preparer(root, second).workOf(GAME), "module-" + ID), ELF);
        Files.write(new File(newReady, LIB).toPath(), new byte[]{127, 'E', 'L', 'F', 9});
        try { store.installPrepared(newReady, second); throw new AssertionError("Corrupt module accepted"); }
        catch (IOException expected) { }
        check(status(store, second).equals("different") && installed.libraryFile.isFile());
        check(Arrays.equals(Files.readAllBytes(save.toPath()), new byte[]{7, 9}));
        // An external bundle cannot claim local provenance even if it supplies
        // a byte-for-byte copy of the marker.
        ByteArrayOutputStream external = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(external)) {
            item(zip, "module.json", manifest(ELF).getBytes(StandardCharsets.UTF_8));
            item(zip, LIB, ELF);
            item(zip, PreparationOrigin.FILE, Files.readAllBytes(new File(installed.moduleDir, PreparationOrigin.FILE).toPath()));
        }
        try { store.installFromZip(new ByteArrayInputStream(external.toByteArray()), true); throw new AssertionError("Forged origin accepted"); }
        catch (IllegalArgumentException expected) { }
        check(status(store, first).equals("current"));
        // Prepared again with the same kit: what the module is made of goes, once, then a second try
        // cut short keeps what it compiled, whatever the clock says.
        File[] compiled = new File[2];
        for (int k = 0; k < 2; k++) {
            compiled[k] = new File(preparer(root, k == 0 ? first : second).workOf(GAME), "obj/" + ID + "/a.o");
            check(compiled[k].getParentFile().isDirectory() || compiled[k].getParentFile().mkdirs());
            Files.write(compiled[k].toPath(), ELF);
        }
        store.forgetCompiledWith("AXGP", second);
        store.forgetCompiledWith("AXGZ", first);
        store.forgetCompiledWith(null, first);
        check(compiled[0].isFile() && compiled[1].isFile());
        store.forgetCompiledWith("AXGP", first);
        check(!compiled[0].exists() && compiled[1].isFile());
        check(compiled[0].getParentFile().mkdirs());
        Files.write(compiled[0].toPath(), ELF);
        check(compiled[0].setLastModified(1000000000000L));
        store.forgetCompiledWith("AXGP", first);
        check(compiled[0].isFile());
        // Installed again, asked again.
        check(new File(installed.moduleDir, PreparationOrigin.FILE).setLastModified(1000000000000L));
        store.forgetCompiledWith("AXGP", first);
        check(!compiled[0].exists());
        // Marker changed or manifest changed: unknown, never incompatible.
        File marker = new File(installed.moduleDir, PreparationOrigin.FILE);
        Files.write(marker.toPath(), new byte[]{1});
        check(status(store, first).equals("unknown"));
        check(store.listInstalled().get(0).compatible);
        check(old.isDirectory());

        // The launcher must prove both the selected edition and the exact
        // prior installed manifest under the same lease used by replacement.
        Files.write(new File(newReady, LIB).toPath(), ELF);
        String prior = ModuleStore.sha256File(new File(installed.moduleDir, ModuleStore.MANIFEST_FILE));
        try { store.installPrepared(newReady, second); throw new AssertionError("Implicit replacement accepted"); }
        catch (IOException expected) { }
        try { store.installPrepared(newReady, second, "AXGP", null); throw new AssertionError("Fresh approval replaced module"); }
        catch (IOException expected) { }
        try { store.installPrepared(newReady, second, "AXBP", prior); throw new AssertionError("Wrong edition accepted"); }
        catch (IllegalArgumentException expected) { }
        try { store.installPrepared(newReady, second, "AXGP", ZERO); throw new AssertionError("Stale approval accepted"); }
        catch (IOException expected) { }
        check(newReady.isDirectory() && installed.libraryFile.isFile());
        check(Arrays.equals(Files.readAllBytes(save.toPath()), new byte[]{7, 9}));
        ModuleStore.InstalledModule replaced = store.installPrepared(newReady, second, "AXGP", prior);
        check(replaced.compatible && status(store, second).equals("current"));
        check(!newReady.exists() && new File(root, "rollback/archive/" + ID).isDirectory());
        check(Arrays.equals(Files.readAllBytes(save.toPath()), new byte[]{7, 9}));
        System.out.println("ok");
    }
}
