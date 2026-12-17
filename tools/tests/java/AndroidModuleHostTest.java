package io.github.nassct.ierecomp;

import java.io.File;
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

    private static void check(boolean ok, String what) {
        if (!ok) {
            System.out.println("FAIL: " + what);
            failures++;
        }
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
        check(ie1.libraryFile.isFile() && !ie1.libraryFile.canWrite(), "IE1 libie1.so is read-only");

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

        ModuleStore.InstalledModule ie2;
        try (FileInputStream in = new FileInputStream(ie2Bundle)) {
            ie2 = store.installFromZip(in, true);
        }
        check("ie2firestorm".equals(ie2.manifest.moduleId), "IE2 module_id after trusting signer");
        check(store.getTrustedSigners().contains(discoveredFp), "signer fingerprint persisted");
        check(ie2.libraryFile.isFile() && !ie2.libraryFile.canWrite(), "IE2 libie2.so is read-only");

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
        check(!blizzard.libraryFile.canWrite(), "direct .so install sets read-only");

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

        if (failures > 0) {
            System.out.println(failures + " failure(s)");
            System.exit(1);
        }
        System.out.println("ok");
    }
}
