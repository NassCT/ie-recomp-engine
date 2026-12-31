package io.github.nassct.ierecomp;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * Validated launch configuration handed from {@code LauncherActivity} to the unexported
 * {@code GameActivity} (:game process) and on to {@code ntr_android_host_main}.
 *
 * Preserves Android mobile defaults: {@code suspend_state = true}, {@code layout = phone},
 * {@code controls = auto} and {@code resolution_3d = 1}.
 */
public final class GameLaunchConfig {
    public static final boolean DEFAULT_SUSPEND_STATE = true;
    public static final String DEFAULT_TOUCH_LAYOUT = "phone";
    public static final String DEFAULT_TOUCH_CONTROLS = "auto";
    public static final int DEFAULT_RESOLUTION_3D = 1;

    public final String hostAppId;
    public final String engineVersion;
    public final String cpuAbi;
    public final String moduleId;
    public final String gameCode;
    public final String moduleDir;
    public final String dataDir;
    public final String libraryPath;
    public final String pakPath;
    public final boolean suspendState;
    public final String touchLayout;
    public final String touchControls;
    public final int resolution3d;
    public final String engine;
    public final String cartridgeSha256;

    public GameLaunchConfig(
            String hostAppId,
            String engineVersion,
            String cpuAbi,
            String moduleId,
            String gameCode,
            String moduleDir,
            String dataDir,
            String libraryPath,
            String pakPath,
            boolean suspendState,
            String touchLayout,
            String touchControls,
            int resolution3d) {
        this(hostAppId, engineVersion, cpuAbi, moduleId, gameCode, moduleDir, dataDir, libraryPath,
                pakPath, suspendState, touchLayout, touchControls, resolution3d, "ds", "");
    }

    public GameLaunchConfig(String hostAppId, String engineVersion, String cpuAbi, String moduleId,
            String gameCode, String moduleDir, String dataDir, String libraryPath, String pakPath,
            boolean suspendState, String touchLayout, String touchControls, int resolution3d,
            String engine, String cartridgeSha256) {
        this.hostAppId = hostAppId == null ? ModuleManifest.HOST_APP_ID : hostAppId;
        this.engineVersion = engineVersion == null ? "" : engineVersion;
        this.cpuAbi = cpuAbi == null ? "arm64-v8a" : cpuAbi;
        this.moduleId = moduleId == null ? "" : moduleId;
        this.gameCode = gameCode == null ? "" : gameCode;
        this.moduleDir = moduleDir == null ? "" : moduleDir;
        this.dataDir = dataDir == null ? "" : dataDir;
        this.libraryPath = libraryPath == null ? "" : libraryPath;
        this.pakPath = pakPath == null ? "" : pakPath;
        this.suspendState = suspendState;
        this.touchLayout = (touchLayout == null || touchLayout.isEmpty()) ? DEFAULT_TOUCH_LAYOUT : touchLayout;
        this.touchControls = (touchControls == null || touchControls.isEmpty()) ? DEFAULT_TOUCH_CONTROLS : touchControls;
        this.resolution3d = resolution3d > 0 ? resolution3d : DEFAULT_RESOLUTION_3D;
        this.engine = engine;
        this.cartridgeSha256 = cartridgeSha256;
    }

    public boolean is3ds() { return "3ds".equals(engine); }

    /** The Android game process offers its verified document to the native
     * entry by descriptor, never by reopening a /proc or external pathname.
     * The Activity retains ownership until the native JNI handoff takes it. */
    public String[] to3dsNativeArguments(int cartridgeFd) {
        if (!is3ds() || cartridgeFd < 0) {
            throw new IllegalArgumentException("Invalid 3DS cartridge descriptor");
        }
        return new String[]{"--play", "--module-dir", moduleDir, "--data-dir", dataDir,
                "--cartridge-fd", Integer.toString(cartridgeFd)};
    }

    /** Arguments passed to {@code ntr_android_host_main(argc, argv)} by SDLActivity.getArguments(). */
    public String[] toNativeArguments() {
        List<String> args = new ArrayList<String>();
        args.add("--host-app-id");
        args.add(hostAppId);
        if (!engineVersion.isEmpty()) {
            args.add("--engine-version");
            args.add(engineVersion);
        }
        if (!cpuAbi.isEmpty()) {
            args.add("--abi");
            args.add(cpuAbi);
        }
        args.add("--module-dir");
        args.add(moduleDir);
        args.add("--data-dir");
        args.add(dataDir);
        if (!pakPath.isEmpty()) {
            args.add("--pak");
            args.add(pakPath);
        }
        if (!gameCode.isEmpty()) {
            args.add("--game-code");
            args.add(gameCode);
        }
        args.add("--suspend-state");
        args.add(suspendState ? "true" : "false");
        args.add("--touch-layout");
        args.add(touchLayout);
        args.add("--require-readonly");
        args.add("true");
        return args.toArray(new String[0]);
    }

    /**
     * Ensures a first-run Android settings file exists in {@code dataDir} with mobile defaults
     * ({@code layout = phone}, {@code resolution_3d = 1}, {@code suspend_state = true},
     * {@code controls = auto}) without ever overwriting an existing player config.
     */
    public File ensureDefaultSettingsFile() throws IOException {
        File dir = new File(dataDir);
        if (!dir.isDirectory() && !dir.mkdirs()) {
            throw new IOException("Cannot create player data directory: " + dataDir);
        }
        File ini = new File(dir, moduleId + ".ini");
        if (ini.isFile()) {
            return ini;
        }
        String content = "[video]\n"
                + "layout = " + touchLayout + "\n"
                + "resolution_3d = " + resolution3d + "\n"
                + "\n"
                + "[touch]\n"
                + "controls = " + touchControls + "\n"
                + "\n"
                + "[game]\n"
                + "suspend_state = " + (suspendState ? "true" : "false") + "\n";
        File tmp = new File(dir, moduleId + ".ini.tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(content.getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        }
        if (!tmp.renameTo(ini)) {
            // Fallback on filesystems where rename fails while target appeared concurrently.
            if (ini.isFile()) {
                tmp.delete();
                return ini;
            }
            try (FileOutputStream out = new FileOutputStream(ini)) {
                out.write(content.getBytes(StandardCharsets.UTF_8));
            }
            tmp.delete();
        }
        return ini;
    }
}
