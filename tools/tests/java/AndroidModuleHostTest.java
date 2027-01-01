package io.github.nassct.ierecomp;

import java.io.File;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.List;

/**
 * Pure JVM unit tests for the Decision 0010 Android host app core classes
 * ({@link ModuleManifest}, {@link GameLaunchConfig}, {@link ModuleStore}), run on Linux JDK by
 * {@code tools/tests/test_android.py} against real {@code .iemod} bundles packaged by
 * {@code tools/android.py}.
 */
public final class AndroidModuleHostTest {
    private static int failures = 0;

    /** An administrator can write anywhere: the flag says nothing then. */
    private static boolean readOnly(File file) {
        return !file.canWrite() || "root".equals(System.getProperty("user.name"));
    }

    private static void check(boolean ok, String what) {
        if (!ok) {
            System.out.println("FAIL: " + what);
            failures++;
        }
    }

    private static byte[] threeDsBundle(String manifest, byte[] elf, boolean unwanted) throws Exception {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            zip.putNextEntry(new ZipEntry("module.json"));
            zip.write(manifest.getBytes(StandardCharsets.UTF_8));
            zip.closeEntry();
            zip.putNextEntry(new ZipEntry("libie3_eur.so"));
            zip.write(elf);
            zip.closeEntry();
            if (unwanted) {
                zip.putNextEntry(new ZipEntry("game.3ds"));
                zip.write(new byte[]{1, 2, 3});
                zip.closeEntry();
            }
        }
        return bytes.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 10) {
            System.out.println("usage: AndroidModuleHostTest <workDir> <engineVer> <ie1.iemod> <ie2.iemod> "
                    + "<traversal.iemod> <badSha.iemod> <dup.iemod> <nonElf.iemod> <tooMany.iemod> <standaloneSoDir>");
            System.exit(2);
        }
        File work = new File(args[0]);
        String engineVer = args[1];
        File ie1Bundle = new File(args[2]);
        File ie2Bundle = new File(args[3]);
        File traversalBundle = new File(args[4]);
        File badShaBundle = new File(args[5]);
        File dupBundle = new File(args[6]);
        File nonElfBundle = new File(args[7]);
        File tooManyBundle = new File(args[8]);
        File standaloneSoDir = new File(args[9]);

        ModuleStore store = new ModuleStore(new File(work, "files"), engineVer, "arm64-v8a");

        // 1. Reject Zip Slip traversal, corrupted SHA-256, duplicate entries, non-ELF .so and zip entry bombs.
        boolean rejectedTraversal = false;
        try (FileInputStream in = new FileInputStream(traversalBundle)) {
            store.installFromZip(in, true);
        } catch (IllegalArgumentException ex) {
            rejectedTraversal = true;
        }
        check(rejectedTraversal, "reject Zip Slip traversal bundle");

        boolean rejectedBadSha = false;
        try (FileInputStream in = new FileInputStream(badShaBundle)) {
            store.installFromZip(in, true);
        } catch (Exception ex) {
            rejectedBadSha = true;
        }
        check(rejectedBadSha, "reject corrupted SHA-256 bundle");

        boolean rejectedDup = false;
        try (FileInputStream in = new FileInputStream(dupBundle)) {
            store.installFromZip(in, true);
        } catch (IllegalArgumentException ex) {
            rejectedDup = true;
        }
        check(rejectedDup, "reject duplicate-entry bundle");

        boolean rejectedNonElf = false;
        try (FileInputStream in = new FileInputStream(nonElfBundle)) {
            store.installFromZip(in, true);
        } catch (IllegalArgumentException ex) {
            rejectedNonElf = true;
        }
        check(rejectedNonElf, "reject non-ELF .so bundle");

        boolean rejectedTooMany = false;
        try (FileInputStream in = new FileInputStream(tooManyBundle)) {
            store.installFromZip(in, true);
        } catch (Exception ex) {
            rejectedTooMany = true;
        }
        check(rejectedTooMany, "reject bundle exceeding entry-count limit");

        // 2. Install IE1 (unsigned) from .iemod archive.
        ModuleStore.InstalledModule ie1;
        try (FileInputStream in = new FileInputStream(ie1Bundle)) {
            ie1 = store.installFromZip(in, false);
        }
        check("ie1".equals(ie1.manifest.moduleId), "IE1 module_id");
        check("YEEF".equals(ie1.manifest.gameCode), "IE1 game_code");
        check("FRA · FR".equals(ie1.manifest.formatRegionAndLanguages()), "IE1 region and language display");
        check(ie1.libraryFile.isFile() && readOnly(ie1.libraryFile), "IE1 libie1.so is read-only");

        // 3. Install IE2 (signed): trust-on-first-use rejects first, then accepts when trusted.
        boolean caughtUntrusted = false;
        String discoveredFp = "";
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            store.installFromZip(in, false);
        } catch (ModuleStore.UntrustedSignerException ex) {
            caughtUntrusted = true;
            discoveredFp = ex.fingerprint;
        }
        check(caughtUntrusted && ModuleManifest.isValidSha256Hex(discoveredFp),
                "IE2 TOFU prompts on first unseen signer fingerprint");

        // A PC cannot name one edition/signer and then install another. Neither
        // rejected offer should persist a signer or replace a stored module.
        boolean mismatch = false;
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            store.installFromZipMatching(in, true, "BEBF", engineVer, discoveredFp);
        } catch (IllegalArgumentException ex) { mismatch = true; }
        check(mismatch && !store.getTrustedSigners().contains(discoveredFp), "wrong game offer does not install or persist signer");
        mismatch = false;
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            store.installFromZipMatching(in, true, "BEEF", engineVer, "");
        } catch (IllegalArgumentException ex) { mismatch = true; }
        check(mismatch && !store.getTrustedSigners().contains(discoveredFp), "wrong signer offer rejected");
        ModuleStore.InstalledModule ie2;
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            ie2 = store.installFromZipMatching(in, true, "BEEF", engineVer, discoveredFp);
        }
        check("ie2firestorm".equals(ie2.manifest.moduleId), "IE2 module_id after trusting signer");
        check(store.getTrustedSigners().contains(discoveredFp), "signer fingerprint persisted");
        check(ie2.libraryFile.isFile() && readOnly(ie2.libraryFile), "IE2 libie2.so is read-only");

        // Subsequent install from the same trusted signer succeeds without prompting.
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            store.installFromZip(in, false);
        }

        // 4. Direct .so + module.json (+ optional .pak) installation path.
        File directSo = new File(standaloneSoDir, "libie2.so");
        File directManifest = new File(standaloneSoDir, "module.json");
        File directPak = new File(standaloneSoDir, "ie2blizzard.pak");
        ModuleStore.InstalledModule blizzard =
                store.installFromSharedLibrary(directSo, directManifest, directPak, false);
        check("ie2blizzard".equals(blizzard.manifest.moduleId), "direct .so install for ie2blizzard");
        check(readOnly(blizzard.libraryFile), "direct .so install sets read-only");

        // 5. Game library picker lists all 3 installed modules cleanly sorted.
        List<ModuleStore.InstalledModule> library = store.listInstalled();
        check(library.size() == 3, "library contains 3 modules (got " + library.size() + ")");
        if (library.size() == 3) {
            check("ie1".equals(library.get(0).manifest.moduleId)
                    && "ie2blizzard".equals(library.get(1).manifest.moduleId)
                    && "ie2firestorm".equals(library.get(2).manifest.moduleId),
                    "library sorted by module_id");
            check(library.get(0).compatible && library.get(1).compatible && library.get(2).compatible,
                    "all installed modules compatible with host engine");
        }

        // 6. Prepare launch and verify suspend_state & phone touch layout defaults preserved.
        GameLaunchConfig launch = store.prepareLaunch("ie2firestorm");
        check(ModuleManifest.HOST_APP_ID.equals(launch.hostAppId), "launch enforces hostAppId");
        check(launch.suspendState, "launch preserves suspend_state=true");
        check("phone".equals(launch.touchLayout), "launch preserves layout=phone");
        check("auto".equals(launch.touchControls), "launch preserves touch controls=auto");
        check(launch.resolution3d == 1, "launch preserves resolution_3d=1");

        List<String> nativeArgs = Arrays.asList(launch.toNativeArguments());
        check(nativeArgs.contains("--host-app-id") && nativeArgs.contains(ModuleManifest.HOST_APP_ID),
                "native args include host-app-id");
        check(nativeArgs.contains("--suspend-state") && nativeArgs.contains("true"),
                "native args include suspend-state true");
        check(nativeArgs.contains("--touch-layout") && nativeArgs.contains("phone"),
                "native args include touch-layout phone");
        check(nativeArgs.contains("--require-readonly"), "native args enforce read-only .so");

        File defaultIni = new File(launch.dataDir, "ie2firestorm.ini");
        check(defaultIni.isFile(), "default mobile settings file created");
        // Customize the INI and confirm a second prepareLaunch never overwrites player settings.
        String customIni = "[video]\nlayout = phone\nresolution_3d = 2\n[game]\nsuspend_state = true\n";
        try (FileOutputStream out = new FileOutputStream(defaultIni)) {
            out.write(customIni.getBytes(StandardCharsets.UTF_8));
        }
        store.prepareLaunch("ie2firestorm");
        byte[] afterBytes = new byte[(int) defaultIni.length()];
        try (FileInputStream in = new FileInputStream(defaultIni)) {
            int n = in.read(afterBytes);
            String afterText = new String(afterBytes, 0, Math.max(n, 0), StandardCharsets.UTF_8);
            check(afterText.contains("resolution_3d = 2"), "prepareLaunch preserves existing player settings");
        }

        // 7. Removing a module keeps player saves intact (Decision 0010).
        File ie1Saves = new File(store.getDataDirFor("ie1"), "saves");
        check(ie1Saves.mkdirs(), "create IE1 saves dir");
        File ie1SaveFile = new File(ie1Saves, "ie1.sav");
        try (FileOutputStream out = new FileOutputStream(ie1SaveFile)) {
            out.write("SAVE".getBytes(StandardCharsets.UTF_8));
        }
        check(store.removeModule("ie1", false), "remove IE1 module");
        check(ie1SaveFile.isFile(), "player save preserved after module removal");
        check(store.listInstalled().size() == 2, "library updated to 2 modules after removal");

        // 8. An older engine host detects incompatible modules cleanly.
        ModuleStore newerHost = new ModuleStore(new File(work, "files"), "9.9.9", "arm64-v8a");
        List<ModuleStore.InstalledModule> upgradedView = newerHost.listInstalled();
        check(upgradedView.size() == 2 && !upgradedView.get(0).compatible,
                "upgraded host flags older modules as requiring PC rebuild");

        // 9. Reject host_only=false manifest explicitly.
        boolean rejectedStandalone = false;
        try {
            ModuleManifest m = ModuleManifest.parse(ie2.manifest.toJson().replace("\"host_only\": true", "\"host_only\": false"));
            m.validate(engineVer, "arm64-v8a");
        } catch (IllegalArgumentException ex) {
            rejectedStandalone = true;
        }
        check(rejectedStandalone, "manifest validator rejects host_only=false");

        // The 3DS module uses the separate Clockwork ABI and a locally selected cartridge.
        String hash = new String(new char[64]).replace('\0', 'a');
        String threeDs = "{\"format_version\":1,\"abi_version\":3,\"host_only\":true,"
                + "\"engine\":\"3ds\",\"engine_version\":\"0.1.0\",\"abi\":\"arm64-v8a\","
                + "\"module_id\":\"ie3ogre\",\"game_id\":\"ie3_eur\",\"game_code\":\"AXGP\","
                + "\"region\":\"EUR\",\"languages\":[\"en\",\"fr\",\"de\"],\"title\":\"IE3\","
                + "\"library\":\"libie3_eur.so\",\"library_sha256\":\"" + hash
                + "\",\"cartridge_sha256\":\"" + hash + "\"}";
        ModuleManifest ie3 = ModuleManifest.parse(threeDs);
        ie3.validate(engineVer, "arm64-v8a", "0.1.0");
        check(ie3.is3ds() && hash.equals(ie3.cartridgeSha256)
                && ModuleManifest.parse(ie3.toJson()).is3ds(), "3DS manifest roundtrip");
        boolean dsOnlyRejected = false;
        try { ie3.validate(engineVer, "arm64-v8a"); }
        catch (IllegalArgumentException ex) { dsOnlyRejected = true; }
        check(dsOnlyRejected, "DS-only host rejects 3DS");
        for (String invalid : new String[]{
                threeDs.replace("\"abi_version\":3", "\"abi_version\":1"),
                threeDs.replace("\"engine_version\":\"0.1.0\"", "\"engine_version\":\"0.2.0\""),
                threeDs.replace("\"cartridge_sha256\":\"" + hash + "\"", "\"cartridge_sha256\":\"bad\""),
                threeDs.replace("\"module_id\":\"ie3ogre\"", "\"module_id\":\"ie2firestorm\""),
                threeDs.replace("\"library\":\"libie3_eur.so\"", "\"library\":\"libie1.so\""),
                threeDs.replace("\"engine\":\"3ds\"", "\"engine\":\"unknown\""),
                threeDs.substring(0, threeDs.length() - 1) + ",\"pak\":\"game.pak\",\"pak_sha256\":\"" + hash + "\"}"}) {
            boolean rejected = false;
            try { ModuleManifest.parse(invalid).validate(engineVer, "arm64-v8a", "0.1.0"); }
            catch (IllegalArgumentException ex) { rejected = true; }
            check(rejected, "reject malformed 3DS manifest");
        }

        byte[] fake3dsElf = new byte[]{127, 'E', 'L', 'F', 2, 1, 0, 0};
        File fake3ds = new File(work, "threeDsTest.so");
        try (FileOutputStream stream = new FileOutputStream(fake3ds)) { stream.write(fake3dsElf); }
        String bundleManifest = threeDs.replace("\"library_sha256\":\"" + hash,
                "\"library_sha256\":\"" + ModuleStore.sha256File(fake3ds));
        ModuleStore combined = new ModuleStore(new File(work, "combined"), ModuleManifest.HOST_APP_ID,
                engineVer, "arm64-v8a", "0.1.0");
        byte[] bundle = threeDsBundle(bundleManifest, fake3dsElf, false);
        combined.installFromZip(new ByteArrayInputStream(bundle), true);
        GameLaunchConfig launch3ds = combined.prepareLaunch("ie3ogre");
        check(launch3ds.is3ds() && "0.1.0".equals(launch3ds.engineVersion), "3DS install and isolated launch");
        List<String> fdArgs = Arrays.asList(launch3ds.to3dsNativeArguments(7));
        int fdOption = fdArgs.indexOf("--cartridge-fd");
        check(fdOption >= 0 && fdArgs.get(fdOption + 1).equals("7") && fdOption + 2 == fdArgs.size(),
                "3DS native handoff contains only the descriptor option, no path");
        boolean negativeFdRejected = false;
        try { launch3ds.to3dsNativeArguments(-1); }
        catch (IllegalArgumentException ex) { negativeFdRejected = true; }
        check(negativeFdRejected, "3DS handoff rejects invalid descriptors");
        boolean unwantedRejected = false;
        try { combined.installFromZip(new ByteArrayInputStream(threeDsBundle(bundleManifest, fake3dsElf, true)), true); }
        catch (Exception ex) { unwantedRejected = true; }
        check(unwantedRejected, "3DS import refuses extra cartridge payload");
        ModuleStore oldHost = new ModuleStore(new File(work, "combined"), engineVer, "arm64-v8a");
        check(!oldHost.listInstalled().get(0).compatible, "DS-only host marks 3DS incompatible");

        // 10. GameCatalog cartridge title rules, Fire/Ice separation, Preview badge (Q2=B) & subtitles.
        check(GameCatalog.knownEntries().size() == 13, "GameCatalog knows all 13 DS cartridge codes");
        check("Inazuma Eleven 2 : Temp\u00eate de Feu".equals(GameCatalog.originalTitle(ie2.manifest)),
                "BEEF keeps authentic accented French cartridge title");
        check("Inazuma Eleven 2 : Temp\u00eate de Glace".equals(GameCatalog.originalTitle(blizzard.manifest)),
                "BEBF keeps authentic accented French Blizzard title");
        check(GameCatalog.editionOf("BEEF") == GameCatalog.Edition.IE2_FIRE
                && GameCatalog.editionOf("BEBF") == GameCatalog.Edition.IE2_ICE
                && GameCatalog.editionOf("BEEP") == GameCatalog.Edition.IE2_FIRE
                && GameCatalog.editionOf("BEBP") == GameCatalog.Edition.IE2_ICE
                && GameCatalog.editionOf("YEEJ") == GameCatalog.Edition.IE1,
                "GameCatalog strictly separates IE1, Firestorm, and Blizzard editions");
        check(GameCatalog.isPreview("YEEJ"), "YEEJ stays marked Preview (Q2=B)");
        for (String nonPreview : new String[]{"YEEF", "YEEP", "YEEI", "YEES",
                "BEEF", "BEBF", "BEEP", "BEBP", "BEEI", "BEBI", "BEES", "BEBS"}) {
            check(!GameCatalog.isPreview(nonPreview), nonPreview + " is not marked Preview");
        }
        // Subtitle is hidden when identical to the cartridge title, and shown when translated.
        check("".equals(GameCatalog.resolveEditionSubtitle(
                "Inazuma Eleven 2 : Temp\u00eate de Feu",
                "Inazuma Eleven 2 : Temp\u00eate de Feu",
                "France",
                "Inazuma Eleven 2 : Temp\u00eate de Feu (France)")),
                "identical edition subtitle is hidden");
        check("Inazuma Eleven 2: Firestorm (France)".equals(GameCatalog.resolveEditionSubtitle(
                "Inazuma Eleven 2 : Temp\u00eate de Feu",
                "Inazuma Eleven 2: Firestorm",
                "France",
                "Inazuma Eleven 2: Firestorm (France)")),
                "translated EN subtitle shown for FR cartridge");
        check("\u30a4\u30ca\u30ba\u30de\u30a4\u30ec\u30d6\u30f3\uff08\u30d5\u30e9\u30f3\u30b9\u7248\uff09".equals(
                GameCatalog.resolveEditionSubtitle(
                        "Inazuma Eleven",
                        "\u30a4\u30ca\u30ba\u30de\u30a4\u30ec\u30d6\u30f3",
                        "\u30d5\u30e9\u30f3\u30b9",
                        "\u30a4\u30ca\u30ba\u30de\u30a4\u30ec\u30d6\u30f3\uff08\u30d5\u30e9\u30f3\u30b9\u7248\uff09")),
                "Japanese edition subtitle uses full-width format");
        check("France \u00b7 French".equals(GameCatalog.formatLocalizedRegionAndLanguages(
                "France", Arrays.asList("French"))),
                "localized Region · Language badge includes both region and language");
        String formattedFp = GameCatalog.formatFingerprintReadable(discoveredFp);
        check(formattedFp.contains("\n") && formattedFp.length() > 64,
                "readable fingerprint formats into grouped blocks");

        // 11. ModuleError classification maps technical exceptions to localized error codes.
        ModuleError.Detail engMismatch = ModuleError.classify(new IllegalArgumentException(
                "Module built for engine 0.1.50, host requires 0.1.62 (rebuild module on PC)"));
        check(engMismatch.code == ModuleError.Code.ENGINE_MISMATCH
                && "0.1.50".equals(engMismatch.arg1) && "0.1.62".equals(engMismatch.arg2),
                "ModuleError extracts engine mismatch versions");
        ModuleError.Detail abiMismatch = ModuleError.classify(new IllegalArgumentException(
                "Module CPU ABI x86_64 does not match arm64-v8a"));
        check(abiMismatch.code == ModuleError.Code.ABI_MISMATCH
                && "x86_64".equals(abiMismatch.arg1) && "arm64-v8a".equals(abiMismatch.arg2),
                "ModuleError extracts ABI mismatch values");
        check(ModuleError.classify(new IllegalArgumentException("Unsafe path in module bundle: ../x")).code
                == ModuleError.Code.UNSAFE_ARCHIVE, "ModuleError classifies Zip Slip");
        check(ModuleError.classify(new java.io.IOException("Library SHA-256 mismatch")).code
                == ModuleError.Code.INTEGRITY_MISMATCH, "ModuleError classifies SHA-256 mismatch");
        check(ModuleError.classify(new IllegalArgumentException("Module library is not a valid ELF shared object")).code
                == ModuleError.Code.INVALID_BINARY, "ModuleError classifies non-ELF binary");
        check(ModuleError.classify(new IllegalArgumentException("Module must declare host_only=true (decision 0010)")).code
                == ModuleError.Code.NOT_HOST_ONLY, "ModuleError classifies standalone module rejection");

        // 12. Quick-resume suspend-state safety: manual clear + automatic archival on upgrade.
        File ie2DataDir = store.getDataDirFor("ie2firestorm");
        File ie2SavesDir = new File(ie2DataDir, "saves");
        File ie2StatesDir = new File(ie2DataDir, "savestates");
        File ie2ModStatesDir = new File(ie2StatesDir, "mods-0123456789abcdef");
        check(ie2SavesDir.mkdirs() && ie2ModStatesDir.mkdirs(), "create IE2 saves and savestates dirs");
        File ie2Sav = new File(ie2SavesDir, "ie2firestorm.sav");
        File ie2Slot0 = new File(ie2StatesDir, "ie2firestorm-slot0.state");
        File ie2Slot0Png = new File(ie2StatesDir, "ie2firestorm-slot0.state.png");
        File ie2Slot0Save = new File(ie2StatesDir, "ie2firestorm-slot0.state.save");
        File ie2Slot0Mod = new File(ie2ModStatesDir, "ie2firestorm-slot0.state");
        File ie2Slot1 = new File(ie2StatesDir, "ie2firestorm-slot1.state");
        for (File f : new File[]{ie2Sav, ie2Slot0, ie2Slot0Png, ie2Slot0Save, ie2Slot0Mod, ie2Slot1}) {
            try (FileOutputStream out = new FileOutputStream(f)) {
                out.write("DATA-PAYLOAD-1234".getBytes(StandardCharsets.UTF_8));
            }
        }
        check(store.hasSuspendState("ie2firestorm"), "detects slot-0 quick-resume state");
        int cleared = store.clearSuspendStates("ie2firestorm");
        check(cleared == 4, "clearSuspendStates deletes slot-0 files and sidecars (got " + cleared + ")");
        check(!store.hasSuspendState("ie2firestorm"), "slot-0 cleared completely");
        check(ie2Slot1.isFile() && ie2Sav.isFile(), "manual slot 1 and in-game .sav untouched after clear");

        // Re-create slot 0 and confirm upgrading archives stale slot 0 automatically.
        try (FileOutputStream out = new FileOutputStream(ie2Slot0)) {
            out.write("STALE-STATE".getBytes(StandardCharsets.UTF_8));
        }
        try (FileOutputStream out = new FileOutputStream(ie2Slot0Save)) {
            out.write("0123456789abcdef".getBytes(StandardCharsets.UTF_8));
        }
        check(store.hasSuspendState("ie2firestorm"), "stale slot-0 present before upgrade");
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            store.installFromZip(in, false);
        }
        check(!store.hasSuspendState("ie2firestorm"), "module upgrade archives stale slot-0 automatically");
        check(ie2Slot1.isFile() && ie2Sav.isFile(), "module upgrade preserves manual slot 1 and .sav");
        File rollback = new File(work, "files/rollback/archive/ie2firestorm");
        boolean archived = false;
        File[] previous = rollback.listFiles();
        if (previous != null) for (File entry : previous) {
            File oldState = new File(entry, "suspend/ie2firestorm-slot0.state");
            if (oldState.isFile() && new File(entry, "suspend/ie2firestorm-slot0.state.save").isFile()
                    && !ie2Slot0Save.exists() && new File(entry, "old-module/module.json").isFile()
                    && new String(java.nio.file.Files.readAllBytes(oldState.toPath()), StandardCharsets.UTF_8).equals("STALE-STATE")) {
                archived = true;
            }
        }
        check(archived, "previous module and automatic state retained in private rollback archive");

        // 13. Orphaned .staging-* / .backup-* temp dir cleanup leaves installed modules intact.
        File staleStaging = new File(store.getModulesRoot(), ".staging-interrupted");
        File staleBackup = new File(store.getModulesRoot(), ".backup-ie2firestorm-old");
        check(staleStaging.mkdirs() && staleBackup.mkdirs(), "create stale temp folders");
        int cleanedDirs = store.cleanupOrphanedTempDirs();
        check(cleanedDirs == 1, "cleanupOrphanedTempDirs removes only staging, retaining previous backups (got " + cleanedDirs + ")");
        check(!staleStaging.exists() && staleBackup.exists() && store.listInstalled().size() == 2,
                "installed modules remain intact after temp cleanup");

        // Stopped between the two renames of an upgrade: the module that was there comes back.
        File stopped = new File(store.getModulesRoot(), ".backup-ie2firestorm-" + java.util.UUID.randomUUID());
        check(new File(store.getModulesRoot(), "ie2firestorm").renameTo(stopped), "stop an upgrade half way");
        check(store.listInstalled().size() == 1, "the module is missing");
        store.cleanupOrphanedTempDirs();
        check(!stopped.exists() && store.listInstalled().size() == 2, "the module is back");

        // 14. SaveBackupManager inspection, ZIP export & archive validation.
        File hiddenTmp = new File(ie2SavesDir, "ie2firestorm.sav.tmp");
        try (FileOutputStream out = new FileOutputStream(hiddenTmp)) {
            out.write("TMP".getBytes(StandardCharsets.UTF_8));
        }
        SaveBackupManager.SaveStats stats = SaveBackupManager.inspectSaves(ie2DataDir);
        check(stats.fileCount == 1 && stats.totalBytes == 17L, "inspectSaves counts only real save files");
        check("512 B".equals(SaveBackupManager.formatByteSize(512L))
                && "2 KiB".equals(SaveBackupManager.formatByteSize(2048L))
                && "1.5 MiB".equals(SaveBackupManager.formatByteSize(1572864L)),
                "formatByteSize formats B/KiB/MiB cleanly");
        String suggestedName = SaveBackupManager.suggestedBackupFileName("ie2firestorm", 1766016000000L);
        check(suggestedName.startsWith("ie2firestorm-saves-") && suggestedName.endsWith(".zip"),
                "suggestedBackupFileName formats safely");

        java.io.ByteArrayOutputStream backupBytes = new java.io.ByteArrayOutputStream();
        SaveBackupManager.BackupSummary backupSummary =
                SaveBackupManager.exportBackupZip(ie2DataDir, ie2.manifest, backupBytes);
        check(backupSummary.saveFileCount == 1 && backupSummary.includedSettings,
                "exportBackupZip exports save file and settings INI");
        int verifiedSaves = SaveBackupManager.verifyBackupZip(
                new java.io.ByteArrayInputStream(backupBytes.toByteArray()));
        check(verifiedSaves == 1, "verifyBackupZip validates exported save archive");

        boolean rejectedEmptyBackup = false;
        try {
            SaveBackupManager.exportBackupZip(
                    store.getDataDirFor("ie2blizzard"), blizzard.manifest, new java.io.ByteArrayOutputStream());
        } catch (java.io.IOException ex) {
            rejectedEmptyBackup = true;
        }
        check(rejectedEmptyBackup, "exportBackupZip rejects module without saves");

        if (failures > 0) {
            System.out.println(failures + " failure(s)");
            System.exit(1);
        }
        System.out.println("ok");
    }
}
