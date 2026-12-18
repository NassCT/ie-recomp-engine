package io.github.nassct.ierecomp;

import android.os.Bundle;
import android.util.Log;
import android.view.Window;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.IOException;

/**
 * Isolated, non-exported game host activity running in {@code android:process=":game"}
 * (roadmap 2.7.e, decision 0010).
 *
 * Loads {@code libSDL3.so} and {@code libie_recomp_host.so} (from the signed host APK), which
 * validates and {@code dlopen()}s the player's read-only game module ({@code libie1.so},
 * {@code libie2.so}, ...) and calls {@code ntr_module_run()}. Preserves Android
 * {@code suspend_state} and {@code phone} touch layout defaults and keeps the screen awake
 * while a session is active (essential when playing with a Bluetooth or USB gamepad).
 */
public final class GameActivity extends SDLActivity {
    private static final String TAG = "IERecompGame";
    private static final String HOST_LIB_NAME = "ie_recomp_host";
    private static final String HOST_LIB_FILE = "libie_recomp_host.so";
    private static final String HOST_ENTRY_FUNCTION = "ntr_android_host_main";

    private GameLaunchConfig launchConfig;
    private boolean hostLoaderAvailable;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        try {
            launchConfig = ModuleBridge.fromIntent(this, getIntent());
            File hostLib = new File(getApplicationInfo().nativeLibraryDir, HOST_LIB_FILE);
            hostLoaderAvailable = hostLib.isFile();
            Log.i(TAG, "Starting module " + launchConfig.moduleId
                    + " (host loader=" + hostLoaderAvailable + ")");
        } catch (IOException | IllegalArgumentException ex) {
            Log.e(TAG, "Refused to start GameActivity: " + ex.getMessage());
            launchConfig = null;
            hostLoaderAvailable = false;
            super.onCreate(savedInstanceState);
            finish();
            return;
        }
        super.onCreate(savedInstanceState);
        Window win = getWindow();
        if (win != null) {
            win.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
    }

    @Override
    protected String[] getLibraries() {
        if (launchConfig == null) {
            return new String[0];
        }
        if (hostLoaderAvailable) {
            return new String[]{"SDL3", HOST_LIB_NAME};
        }
        return new String[]{"SDL3"};
    }

    @Override
    protected String getMainSharedObject() {
        if (launchConfig == null) {
            return "";
        }
        if (hostLoaderAvailable) {
            return new File(getApplicationInfo().nativeLibraryDir, HOST_LIB_FILE).getAbsolutePath();
        }
        return launchConfig.libraryPath;
    }

    @Override
    protected String getMainFunction() {
        if (launchConfig != null && hostLoaderAvailable) {
            return HOST_ENTRY_FUNCTION;
        }
        return super.getMainFunction();
    }

    @Override
    protected String[] getArguments() {
        if (launchConfig != null) {
            return launchConfig.toNativeArguments();
        }
        return new String[0];
    }

    // --- JNI getters queried by runtime/src/android.cpp -----------------------------------

    public String getHostAppId() {
        return launchConfig != null ? launchConfig.hostAppId : ModuleBridge.HOST_APP_ID;
    }

    public String getLaunchModuleId() {
        return launchConfig != null ? launchConfig.moduleId : "";
    }

    public String getLaunchModuleDir() {
        return launchConfig != null ? launchConfig.moduleDir : "";
    }

    public String getLaunchDataDir() {
        return launchConfig != null ? launchConfig.dataDir : "";
    }

    public String getLaunchLibraryPath() {
        return launchConfig != null ? launchConfig.libraryPath : "";
    }

    public String getLaunchPakPath() {
        return launchConfig != null ? launchConfig.pakPath : "";
    }

    public String getLaunchGameCode() {
        return launchConfig != null ? launchConfig.gameCode : "";
    }

    public boolean isSuspendStateEnabled() {
        return launchConfig == null || launchConfig.suspendState;
    }

    public String getTouchLayout() {
        return launchConfig != null ? launchConfig.touchLayout : GameLaunchConfig.DEFAULT_TOUCH_LAYOUT;
    }
}
