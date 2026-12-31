package io.github.nassct.ierecomp;

import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.widget.Toast;
import android.util.Log;
import android.view.Window;
import android.view.View;
import android.view.HapticFeedbackConstants;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.IOException;
import java.io.InterruptedIOException;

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
    public static final String EXTRA_DIAGNOSTIC = "io.github.nassct.ierecomp.extra.DIAGNOSTIC";
    private static final String HOST_LIB_NAME = "ie_recomp_host";
    private static final String HOST_ENTRY_FUNCTION = "ntr_android_host_main";
    private static final String HOST_3DS_LIB_NAME = "ie_recomp_3ds_host";
    private static final String HOST_3DS_ENTRY = "ie3_android_main";

    private GameLaunchConfig launchConfig;
    private ParcelFileDescriptor cartridge;
    private GameSession session;
    private final PendingCartridgeFd nativeCartridge = new PendingCartridgeFd();
    private volatile boolean verificationCancelled;
    private volatile CartridgeVerificationOverlay verificationOverlay;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        try {
            session = GameSession.acquire(getFilesDir());
            if (session == null) throw new IOException("Another game session is active");
            launchConfig = ModuleBridge.fromIntent(this, getIntent());
            // Exactly the desktop diagnostic switches, in the isolated game
            // process before SDL loads its native runtime. No effect on gameplay.
            boolean diagnostic = getIntent().getBooleanExtra(EXTRA_DIAGNOSTIC, false);
            String[] vars = launchConfig.is3ds() ? new String[]{"NTR_DIAGNOSTIC"}
                    : new String[]{"NTR_PACING_LOG", "NTR_LOG_3D", "NTR_LOG_WM"};
            for (String var : vars) {
                try {
                    if (diagnostic) Os.setenv(var, "1", true);
                    else Os.unsetenv(var);
                } catch (ErrnoException ex) { Log.w(TAG, "Could not set diagnostic option"); }
            }
            Log.i(TAG, "Starting module " + launchConfig.moduleId);
        } catch (IOException | IllegalArgumentException ex) {
            Log.e(TAG, "Refused to start GameActivity: " + ex.getMessage());
            launchConfig = null;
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

    // Called by both game engines via SDL's JNI activity. The system decides
    // whether haptics are enabled; no vibrator permission or raw vibration.
    private long lastTouchHaptic;
    public void touchControlHaptic() {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            final long now = SystemClock.uptimeMillis();
            if (lastTouchHaptic != 0 && now - lastTouchHaptic < 50) return;
            final Window window = getWindow();
            final View view = window == null ? null : window.getDecorView();
            if (view != null && view.isAttachedToWindow() && view.hasWindowFocus()) {
                lastTouchHaptic = now;
                view.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
            }
        });
    }

    @Override
    protected String[] getLibraries() {
        if (launchConfig == null) {
            return new String[0];
        }
        return new String[]{"SDL3", launchConfig.is3ds() ? HOST_3DS_LIB_NAME : HOST_LIB_NAME};
    }

    @Override
    protected String getMainSharedObject() {
        if (launchConfig == null) {
            return "";
        }
        // By name, never through nativeLibraryDir: Android loads the libraries from inside the APK
        // (extractNativeLibs is false), so that folder is empty on the phone. A game module is
        // never started directly either: it has no SDL_main, only the host loader can run it.
        return System.mapLibraryName(launchConfig.is3ds() ? HOST_3DS_LIB_NAME : HOST_LIB_NAME);
    }

    @Override
    protected String getMainFunction() {
        if (launchConfig != null) {
            return launchConfig.is3ds() ? HOST_3DS_ENTRY : HOST_ENTRY_FUNCTION;
        }
        return super.getMainFunction();
    }

    @Override
    protected String[] getArguments() {
        if (launchConfig != null) {
            if (!launchConfig.is3ds()) return launchConfig.toNativeArguments();
            // SDLActivity calls getArguments on its SDL worker. The UI only
            // shows bytes read; neither hashing nor SAF I/O runs on that thread.
            Uri document = getIntent().getData();
            CartridgeVerificationOverlay overlay = new CartridgeVerificationOverlay(this);
            verificationOverlay = overlay;
            overlay.update(0, -1);
            try {
                if (verificationCancelled || isFinishing()) throw new InterruptedIOException("Cartridge verification cancelled");
                ParcelFileDescriptor opened = getContentResolver().openFileDescriptor(document, "r");
                if (opened == null) throw new IOException("Cannot open cartridge");
                synchronized (this) {
                    if (verificationCancelled) {
                        opened.close();
                        throw new InterruptedIOException("Cartridge verification cancelled");
                    }
                    closeCartridge();
                    cartridge = opened;
                }
                long size = opened.getStatSize();
                if (size < 0) {
                    try { size = Os.lseek(opened.getFileDescriptor(), 0, OsConstants.SEEK_END); }
                    catch (ErrnoException ignored) { size = -1; }
                }
                Os.lseek(opened.getFileDescriptor(), 0, OsConstants.SEEK_SET);
                String hash;
                // Duplicate the actual SAF descriptor, not its /proc pathname.
                // Dup shares the offset; reset the original descriptor before
                // giving that same verified document to the native runtime.
                try (ParcelFileDescriptor.AutoCloseInputStream in = new ParcelFileDescriptor.AutoCloseInputStream(
                        ParcelFileDescriptor.dup(opened.getFileDescriptor()))) {
                    hash = CartridgeHash.sha256(in, size, (read, total) -> {
                        if (verificationCancelled || isFinishing()) return false;
                        overlay.update(read, total);
                        return true;
                    });
                }
                if (verificationCancelled || isFinishing()) throw new InterruptedIOException("Cartridge verification cancelled");
                if (!launchConfig.cartridgeSha256.equals(hash)) throw new IOException("Cartridge hash mismatch");
                Os.lseek(opened.getFileDescriptor(), 0, OsConstants.SEEK_SET);
                ModuleBridge.verifiedCartridge(this, launchConfig, document);
                // Offer a dedicated duplicate of the verified open document.
                // Keep it Java-owned until the actual native main takes it;
                // closing this Activity before SDL starts cannot leak a raw FD.
                int fd = nativeCartridge.offer(new DescriptorHandle(ParcelFileDescriptor.dup(opened.getFileDescriptor())));
                return launchConfig.to3dsNativeArguments(fd);
            } catch (IOException | ErrnoException | SecurityException | IllegalArgumentException ex) {
                nativeCartridge.clear();
                if (!verificationCancelled && !isFinishing()) {
                    ModuleBridge.invalidateCartridge(this, launchConfig, document);
                    // Provider errors can contain the document URI. Keep that private.
                    Log.e(TAG, "Cannot use the selected 3DS cartridge");
                    runOnUiThread(() -> Toast.makeText(this, getString(R.string.err_3ds_cartridge), Toast.LENGTH_LONG).show());
                }
                closeCartridge();
                // The native entry refuses missing play arguments without loading a game.
                return new String[0];
            } finally {
                overlay.finish();
                verificationOverlay = null;
            }
        }
        return new String[0];
    }

    private static final class DescriptorHandle implements PendingCartridgeFd.Descriptor {
        private final ParcelFileDescriptor descriptor;
        DescriptorHandle(ParcelFileDescriptor descriptor) { this.descriptor = descriptor; }
        @Override public int number() { return descriptor.getFd(); }
        @Override public int detach() { return descriptor.detachFd(); }
        @Override public void close() throws IOException { descriptor.close(); }
    }

    /** JNI: called by the actual SDL native entry, before parsing game data.
     * Java still owns the dedicated PFD until this one matching handoff. */
    public int takeVerifiedCartridgeFd(int expected) {
        return verificationCancelled ? -1 : nativeCartridge.take(expected);
    }

    private synchronized void closeCartridge() {
        if (cartridge == null) return;
        try { cartridge.close(); } catch (IOException ex) { Log.w(TAG, "Could not close cartridge"); }
        cartridge = null;
    }

    @Override
    protected void onDestroy() {
        verificationCancelled = true;
        nativeCartridge.cancel();
        CartridgeVerificationOverlay overlay = verificationOverlay;
        if (overlay != null) overlay.finish();
        super.onDestroy();
        closeCartridge();
        if (session != null) {
            try { session.close(); } catch (IOException ex) { Log.w(TAG, "Could not release game session"); }
            session = null;
        }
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
