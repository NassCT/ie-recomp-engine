package io.github.nassct.ierecomp;

import android.content.Context;
import android.content.Intent;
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

    public static ModuleStore openStore(Context context) {
        return new ModuleStore(context.getFilesDir(), HOST_APP_ID, ENGINE_VERSION, TARGET_CPU_ABI);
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

    /** What prepares a game on the phone itself. */
    public static PhonePreparer openPreparer(Context context) {
        return new PhonePreparer(context.getFilesDir(), openKit(context), ENGINE_VERSION, TARGET_CPU_ABI);
    }

    public static PrepareKit openKit(Context context) {
        return new PrepareKit(context.getFilesDir(), BuildConfig.KIT_SHA256);
    }

    /** Builds an explicit internal Intent targeting the unexported {@link GameActivity}. */
    public static Intent buildLaunchIntent(Context context, GameLaunchConfig config) {
        Intent intent = new Intent(context, GameActivity.class);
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
        if (!ENGINE_VERSION.equals(engineVersion)) {
            throw new IOException("Launch refused: engine version mismatch");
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
