package io.github.nassct.ierecomp;

import android.content.Context;
import android.content.Intent;
import android.content.UriPermission;
import android.net.Uri;
import android.os.Build;

import java.io.File;
import java.io.IOException;

/**
 * Android bridge between {@link LauncherActivity}, {@link GameActivity} and {@link ModuleStore}
 * (roadmap 2.7.e, decision 0010).
 */
public final class ModuleBridge {
    public static final String HOST_APP_ID = BuildConfig.HOST_APP_ID;
    public static final String ENGINE_VERSION = BuildConfig.ENGINE_VERSION;
    public static final String ENGINE_3DS_VERSION = BuildConfig.ENGINE_3DS_VERSION;
    public static final String TARGET_CPU_ABI = BuildConfig.TARGET_CPU_ABI;

    public static final String EXTRA_HOST_APP_ID = "io.github.nassct.ierecomp.extra.HOST_APP_ID";
    public static final String EXTRA_ENGINE_VERSION = "io.github.nassct.ierecomp.extra.ENGINE_VERSION";
    public static final String EXTRA_CPU_ABI = "io.github.nassct.ierecomp.extra.CPU_ABI";
    public static final String EXTRA_MODULE_ID = "io.github.nassct.ierecomp.extra.MODULE_ID";
    public static final String EXTRA_GAME_CODE = "io.github.nassct.ierecomp.extra.GAME_CODE";
    public static final String EXTRA_MODULE_DIR = "io.github.nassct.ierecomp.extra.MODULE_DIR";
    public static final String EXTRA_DATA_DIR = "io.github.nassct.ierecomp.extra.DATA_DIR";
    public static final String EXTRA_LIBRARY_PATH = "io.github.nassct.ierecomp.extra.LIBRARY_PATH";
    public static final String EXTRA_PAK_PATH = "io.github.nassct.ierecomp.extra.PAK_PATH";
    public static final String EXTRA_SUSPEND_STATE = "io.github.nassct.ierecomp.extra.SUSPEND_STATE";
    public static final String EXTRA_TOUCH_LAYOUT = "io.github.nassct.ierecomp.extra.TOUCH_LAYOUT";
    public static final String EXTRA_TOUCH_CONTROLS = "io.github.nassct.ierecomp.extra.TOUCH_CONTROLS";
    public static final String EXTRA_RESOLUTION_3D = "io.github.nassct.ierecomp.extra.RESOLUTION_3D";

    private ModuleBridge() {}

    /** The QR offer names its cartridge code, which selects the corresponding host version. */
    public static String engineVersionForGameCode(String code) {
        return ModuleManifest.is3dsGameCode(code) ? ENGINE_3DS_VERSION : ENGINE_VERSION;
    }

    public static ModuleStore openStore(Context context) {
        return new ModuleStore(context.getFilesDir(), HOST_APP_ID, ENGINE_VERSION, TARGET_CPU_ABI, ENGINE_3DS_VERSION);
    }

    /** {@code cartridge} comes from Android's file picker, whose permission must still hold. */
    public static void startPreparing(Context context, String game, Uri cartridge) {
        Intent intent = new Intent()
                .setClassName(context, "io.github.nassct.ierecomp.PrepareService")
                .setData(cartridge)
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                .putExtra("game", game);
        if (Build.VERSION.SDK_INT >= 26) {
            context.startForegroundService(intent);
        } else {
            context.startService(intent);
        }
    }

    /** Stop only the compiler process; its completed files are retained for the next run. */
    public static void stopPreparing(Context context) {
        Intent intent = new Intent("io.github.nassct.ierecomp.PREPARE_STOP")
                .setClassName(context, "io.github.nassct.ierecomp.PrepareService");
        context.startService(intent);
    }

    /** What prepares a game on the phone itself. */
    public static PhonePreparer openPreparer(Context context) {
        return new PhonePreparer(context.getFilesDir(), openKit(context), ENGINE_VERSION, TARGET_CPU_ABI, ENGINE_3DS_VERSION);
    }

    public static PrepareKit openKit(Context context) {
        return new PrepareKit(context.getFilesDir(), BuildConfig.KIT_SHA256);
    }

    /** Called only for an explicit, successful ACTION_OPEN_DOCUMENT result.
     * Ask for a persisted read grant, not write access or a broad storage
     * permission. If the provider cannot persist it, the one-shot read still works. */
    public static Uri persistSelectedCartridge(Context context, Intent pickerResult) {
        Uri uri = pickerResult == null ? null : pickerResult.getData();
        if (uri != null && RememberedCartridge.isContentDocument(uri.toString())
                && (pickerResult.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0) {
            try {
                context.getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (RuntimeException ignored) {
                // The provider may offer only the transient document grant.
                // Never log a private URI or refuse an otherwise playable selection.
            }
        }
        return uri;
    }

    private static RememberedCartridge cartridgeLinks(Context context) {
        return new RememberedCartridge(context.getNoBackupFilesDir());
    }

    private static boolean hasPersistentCartridgeRead(Context context, String document) {
        try {
            Uri uri = Uri.parse(document);
            for (UriPermission grant : context.getContentResolver().getPersistedUriPermissions()) {
                if (grant.isReadPermission() && uri.equals(grant.getUri())) return true;
            }
        } catch (RuntimeException ignored) {
            // A revoked/missing provider is equivalent to no persisted grant.
        }
        return false;
    }

    /** Returns an already verified 3DS document, or null to show the picker.
     * This never reads or hashes the cartridge on the launcher's UI thread. */
    public static Uri rememberedCartridge(Context context, GameLaunchConfig config) {
        if (config == null || !config.is3ds()) return null;
        try {
            String document = cartridgeLinks(context).recall(config.gameCode, config.cartridgeSha256,
                    uri -> hasPersistentCartridgeRead(context, uri));
            return document == null ? null : Uri.parse(document);
        } catch (RuntimeException ignored) {
            return null;
        }
    }

    /** Explicitly choose a replacement next time; do not delete any document. */
    public static void forgetRememberedCartridge(Context context, GameLaunchConfig config) {
        if (config != null && config.is3ds()) {
            try { cartridgeLinks(context).forget(config.gameCode, config.cartridgeSha256); }
            catch (RuntimeException ignored) { /* private association unavailable */ }
        }
    }

    // Called only by GameActivity after it has verified the full cartridge hash.
    static void verifiedCartridge(Context context, GameLaunchConfig config, Uri uri) {
        if (config != null && config.is3ds() && uri != null) {
            try {
                cartridgeLinks(context).storeVerified(config.gameCode, config.cartridgeSha256, uri.toString(),
                        document -> hasPersistentCartridgeRead(context, document));
            } catch (RuntimeException ignored) { /* optional association, still play */ }
        }
    }

    // A changed hash, revoked provider or otherwise unreadable document must
    // fall back to the picker; do not invalidate a different replacement.
    static void invalidateCartridge(Context context, GameLaunchConfig config, Uri uri) {
        if (config != null && config.is3ds() && uri != null) {
            try { cartridgeLinks(context).forgetMatching(config.gameCode, config.cartridgeSha256, uri.toString()); }
            catch (RuntimeException ignored) { /* picker fallback on a revoked grant */ }
        }
    }

    /** Builds an explicit internal Intent targeting the unexported {@link GameActivity}. */
    public static Intent buildLaunchIntent(Context context, GameLaunchConfig config) {
        return buildLaunchIntent(context, config, null);
    }

    public static Intent buildLaunchIntent(Context context, GameLaunchConfig config, Uri cartridge) {
        if (config.is3ds() && cartridge == null) throw new IllegalArgumentException("3DS cartridge required");
        Intent intent = new Intent(context, GameActivity.class);
        if (config.is3ds()) intent.setData(cartridge).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        intent.putExtra(EXTRA_HOST_APP_ID, config.hostAppId);
        intent.putExtra(EXTRA_ENGINE_VERSION, config.engineVersion);
        intent.putExtra(EXTRA_CPU_ABI, config.cpuAbi);
        intent.putExtra(EXTRA_MODULE_ID, config.moduleId);
        intent.putExtra(EXTRA_GAME_CODE, config.gameCode);
        intent.putExtra(EXTRA_MODULE_DIR, config.moduleDir);
        intent.putExtra(EXTRA_DATA_DIR, config.dataDir);
        intent.putExtra(EXTRA_LIBRARY_PATH, config.libraryPath);
        intent.putExtra(EXTRA_PAK_PATH, config.pakPath);
        intent.putExtra(EXTRA_SUSPEND_STATE, config.suspendState);
        intent.putExtra(EXTRA_TOUCH_LAYOUT, config.touchLayout);
        intent.putExtra(EXTRA_TOUCH_CONTROLS, config.touchControls);
        intent.putExtra(EXTRA_RESOLUTION_3D, config.resolution3d);
        return intent;
    }

    /**
     * Parses and validates a {@link GameLaunchConfig} inside {@link GameActivity}, verifying
     * that the host app id matches and that the shared library lives inside the app's private
     * {@code files/modules/} directory.
     */
    public static GameLaunchConfig fromIntent(Context context, Intent intent) throws IOException {
        if (intent == null) {
            throw new IOException("Launch intent is null");
        }
        String hostAppId = intent.getStringExtra(EXTRA_HOST_APP_ID);
        if (!HOST_APP_ID.equals(hostAppId)) {
            throw new IOException("Launch refused: unexpected host app id");
        }
        String moduleId = intent.getStringExtra(EXTRA_MODULE_ID);
        if (!ModuleManifest.isSafeModuleId(moduleId)) {
            throw new IOException("Launch refused: invalid module id");
        }
        String engineVersion = intent.getStringExtra(EXTRA_ENGINE_VERSION);
        // Decide from the stored, validated manifest, never from an intent flag.
        File manifestFile = new File(new File(new File(context.getFilesDir(), ModuleStore.MODULES_DIR_NAME),
                moduleId), ModuleStore.MANIFEST_FILE);
        ModuleManifest manifest = ModuleManifest.readFile(manifestFile);
        manifest.validate(ENGINE_VERSION, TARGET_CPU_ABI, ENGINE_3DS_VERSION);
        if (!manifest.engineVersion.equals(engineVersion)) {
            throw new IOException("Launch refused: engine version mismatch");
        }
        if (manifest.is3ds()) {
            if (intent.getData() == null) throw new IOException("3DS cartridge required");
            return openStore(context).prepareLaunch(moduleId);
        }
        String cpuAbi = intent.getStringExtra(EXTRA_CPU_ABI);
        if (!TARGET_CPU_ABI.equals(cpuAbi)) {
            throw new IOException("Launch refused: CPU ABI mismatch");
        }
        String moduleDir = intent.getStringExtra(EXTRA_MODULE_DIR);
        String dataDir = intent.getStringExtra(EXTRA_DATA_DIR);
        String libraryPath = intent.getStringExtra(EXTRA_LIBRARY_PATH);
        if (moduleDir == null || dataDir == null || libraryPath == null) {
            throw new IOException("Launch refused: incomplete module paths");
        }

        File expectedModuleDir = new File(new File(context.getFilesDir(), ModuleStore.MODULES_DIR_NAME), moduleId);
        File expectedDataDir = new File(new File(context.getFilesDir(), ModuleStore.DATA_DIR_NAME), moduleId);
        String expectedModuleCanon = expectedModuleDir.getCanonicalPath();
        String expectedDataCanon = expectedDataDir.getCanonicalPath();
        File givenModuleDir = new File(moduleDir);
        File givenDataDir = new File(dataDir);
        if (!givenModuleDir.isDirectory() || !expectedModuleCanon.equals(givenModuleDir.getCanonicalPath())) {
            throw new IOException("Launch refused: module_dir outside private module store");
        }
        if (!expectedDataCanon.equals(givenDataDir.getCanonicalPath())) {
            throw new IOException("Launch refused: data_dir outside private data directory");
        }

        String modulePrefix = expectedModuleCanon + File.separator;
        File libFile = new File(libraryPath);
        if (!libFile.isFile() || !libFile.getCanonicalPath().startsWith(modulePrefix)) {
            throw new IOException("Launch refused: library outside private module folder");
        }
        ModuleStore.verifyElfMagic(libFile);
        ModuleStore.enforceReadOnly(libFile);

        String pakExtra = intent.getStringExtra(EXTRA_PAK_PATH);
        String validatedPak = "";
        if (pakExtra != null && !pakExtra.isEmpty()) {
            File pakFile = new File(pakExtra);
            if (!pakFile.isFile() || !pakFile.getCanonicalPath().startsWith(modulePrefix)) {
                throw new IOException("Launch refused: data package outside private module folder");
            }
            validatedPak = pakFile.getCanonicalPath();
        }

        return new GameLaunchConfig(
                hostAppId,
                engineVersion,
                cpuAbi,
                moduleId,
                intent.getStringExtra(EXTRA_GAME_CODE),
                expectedModuleCanon,
                expectedDataCanon,
                libFile.getCanonicalPath(),
                validatedPak,
                intent.getBooleanExtra(EXTRA_SUSPEND_STATE, GameLaunchConfig.DEFAULT_SUSPEND_STATE),
                intent.getStringExtra(EXTRA_TOUCH_LAYOUT),
                intent.getStringExtra(EXTRA_TOUCH_CONTROLS),
                intent.getIntExtra(EXTRA_RESOLUTION_3D, GameLaunchConfig.DEFAULT_RESOLUTION_3D));
    }
}
