package io.github.nassct.ierecomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Single entry point of the IE Recomp Android host app (roadmap 2.7.e, decision 0010).
 *
 * Presents the player's installed game modules with the glass-navy IE Recomp theme, enforces
 * the authentic cartridge title + muted translated edition subtitle + localized Region · Language
 * badge rules, lets the player import {@code .iemod} / {@code .zip} module bundles and export
 * save backups via Android's Storage Access Framework without broad storage permissions, manages
 * quick-resume suspend-state safety, adapts smoothly between portrait (1 column) and landscape
 * (2 columns), and launches games exclusively inside the unexported {@link GameActivity}.
 */
public final class LauncherActivity extends Activity {
    private static final String TAG = "IERecompLauncher";
    private static final int REQUEST_IMPORT_MODULE = 1001;
    private static final int REQUEST_BACKUP_SAVES = 1002;
    private static final int REQUEST_EXPORT_LOG = 1003;
    private static final int REQUEST_SCAN = 1004;
    private static final int REQUEST_NOTIFICATIONS = 1005;
    private static final int REQUEST_PREPARATION_KIT = 1006;
    private static final int REQUEST_CARTRIDGE = 1007;
    private static final int REQUEST_3DS_PLAY_CARTRIDGE = 1008;

    // IE Recomp "verre bleu marine" palette aligned with the desktop launcher.
    private static final int COLOR_BG_TOP = Color.parseColor("#0B1838");
    private static final int COLOR_BG_BOTTOM = Color.parseColor("#050B1E");
    private static final int COLOR_CARD_FILL = Color.parseColor("#0E1A3A");
    private static final int COLOR_CARD_BORDER = Color.parseColor("#2E4A82");
    private static final int COLOR_INK = Color.parseColor("#EAF1FF");
    private static final int COLOR_MUTE = Color.parseColor("#9FB4DC");
    private static final int COLOR_CYAN = Color.parseColor("#3AD0FF");
    private static final int COLOR_BLUE = Color.parseColor("#2A6BFF");
    private static final int COLOR_ORANGE = Color.parseColor("#FF7A14");
    private static final int COLOR_ORANGE_END = Color.parseColor("#FFAE2E");
    private static final int COLOR_YELLOW = Color.parseColor("#FFD34D");
    private static final int COLOR_AMBER_FILL = Color.parseColor("#332408");
    private static final int COLOR_GREEN = Color.parseColor("#4ADE80");
    private static final int COLOR_GREEN_FILL = Color.parseColor("#0E3228");
    private static final int COLOR_CHIP_FILL = Color.parseColor("#142552");
    private static final int COLOR_BTN_SECONDARY_FILL = Color.parseColor("#162754");
    private static final int COLOR_BTN_SECONDARY_BORDER = Color.parseColor("#4A7BD0");
    private static final int COLOR_BTN_DISABLED_FILL = Color.parseColor("#1E2842");
    private static final int COLOR_BTN_DISABLED_TEXT = Color.parseColor("#6E7D9E");
    private static final int COLOR_ERR_FILL = Color.parseColor("#3A121C");
    private static final int COLOR_ERR_BORDER = Color.parseColor("#FF8A96");
    private static final int COLOR_ERR_TEXT = Color.parseColor("#FFE0E3");
    private static final int COLOR_INFO_FILL = Color.parseColor("#11284F");

    /** What to show when a task ends, on the screen of that moment. */
    private interface Outcome {
        void show(LauncherActivity screen);
    }

    // The tasks belong to the process, not to one screen: receiving a game lasts minutes, and
    // Android may replace the screen meanwhile (Back, a new text size). One task at a time, so
    // that nobody touches the folders of an install under way. Below: main thread only.
    private static final ExecutorService ioExecutor = Executors.newSingleThreadExecutor();
    private static final Handler mainThread = new Handler(Looper.getMainLooper());
    private static LauncherActivity screen;
    private static boolean operationBusy;
    private static boolean receiving;
    private static boolean cleaned;
    private static CharSequence progressText;
    private static Outcome waitingOutcome;
    private static long preparationStartingUntil;

    private final BroadcastReceiver prepareEnded = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            updatePreparationCard();
            takePreparedGames();
        }
    };

    private ModuleStore store;
    private LinearLayout rootLayout;
    private LinearLayout headerBar;
    private LinearLayout brandBlock;
    private TextView countBadgeView;
    private LinearLayout actionsBlock;
    private Button receiveButton;
    private Button importButton;
    private LinearLayout statusBanner;
    private TextView statusView;
    private Button statusDismissButton;
    private LinearLayout libraryContainer;
    private TextView preparationHint;
    private TextView preparationStatus;
    private Button preparationAction;
    private Button preparationStop;
    private Button preparationImport;

    private final Runnable preparationPoll = new Runnable() {
        @Override
        public void run() {
            updatePreparationCard();
            mainThread.postDelayed(this, 1000);
        }
    };

    private int insetLeft;
    private int insetTop;
    private int insetRight;
    private int insetBottom;
    private String pendingBackupModuleId;
    private String pending3dsModuleId;
    private String pendingLogModuleId;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (savedInstanceState != null) {
            pendingBackupModuleId = savedInstanceState.getString("pendingBackup");
            pending3dsModuleId = savedInstanceState.getString("pending3ds");
            pendingLogModuleId = savedInstanceState.getString("pendingLog");
        }
        store = ModuleBridge.openStore(this);
        applySystemBarColors();
        setContentView(buildContentView());
        screen = this;
        setBusy(operationBusy);
        if (operationBusy && progressText != null) showStatusBanner(progressText, false, false);
        keepScreenOn(receiving);
        if (waitingOutcome != null) {
            final Outcome outcome = waitingOutcome;
            waitingOutcome = null;
            mainThread.post(new Runnable() {
                @Override
                public void run() {
                    end(outcome);
                }
            });
        }
        if (cleaned) return;
        cleaned = true;
        ioExecutor.execute(new Runnable() {
            @Override
            public void run() {
                int cleaned = store.cleanupOrphanedTempDirs();
                ModuleBridge.openKit(LauncherActivity.this).removeOthers();
                if (cleaned > 0) {
                    Log.i(TAG, "Cleaned up " + cleaned + " stale temporary module directories");
                }
            }
        });
    }

    /** The document picker may outlive this activity (little memory, a new text size). */
    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putString("pendingBackup", pendingBackupModuleId);
        outState.putString("pending3ds", pending3dsModuleId);
        outState.putString("pendingLog", pendingLogModuleId);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshLibrary();
        IntentFilter ended = new IntentFilter(PhonePreparer.ACTION_ENDED);
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(prepareEnded, ended, Context.RECEIVER_NOT_EXPORTED);
        } else {
            registerReceiver(prepareEnded, ended);
        }
        takePreparedGames();
        if (preparationAvailable()) mainThread.post(preparationPoll);
    }

    @Override
    protected void onPause() {
        super.onPause();
        unregisterReceiver(prepareEnded);
        mainThread.removeCallbacks(preparationPoll);
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        updateHeaderOrientation(newConfig);
        refreshLibrary();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (screen == this) screen = null;
    }

    private void applySystemBarColors() {
        Window win = getWindow();
        if (win != null) {
            win.setStatusBarColor(COLOR_BG_BOTTOM);
            win.setNavigationBarColor(COLOR_BG_BOTTOM);
        }
    }

    private boolean isWideLandscape(Configuration cfg) {
        if (cfg == null) {
            cfg = getResources().getConfiguration();
        }
        return cfg.orientation == Configuration.ORIENTATION_LANDSCAPE || cfg.screenWidthDp >= 600;
    }

    private View buildContentView() {
        rootLayout = new LinearLayout(this);
        rootLayout.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable bg = new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{COLOR_BG_TOP, COLOR_BG_BOTTOM});
        rootLayout.setBackground(bg);
        applyRootPadding();
        rootLayout.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            @SuppressWarnings("deprecation")
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                insetLeft = insets.getSystemWindowInsetLeft();
                insetTop = insets.getSystemWindowInsetTop();
                insetRight = insets.getSystemWindowInsetRight();
                insetBottom = insets.getSystemWindowInsetBottom();
                applyRootPadding();
                return insets;
            }
        });

        headerBar = new LinearLayout(this);
        headerBar.setGravity(Gravity.CENTER_VERTICAL);

        brandBlock = new LinearLayout(this);
        brandBlock.setOrientation(LinearLayout.VERTICAL);

        LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);

        TextView header = new TextView(this);
        header.setText(R.string.app_name);
        header.setTextColor(COLOR_INK);
        header.setTextSize(23f);
        header.setTypeface(Typeface.DEFAULT_BOLD);
        titleRow.addView(header);

        TextView versionPill = buildChip("v" + ModuleBridge.ENGINE_VERSION, COLOR_CHIP_FILL, COLOR_CYAN, COLOR_CYAN);
        LinearLayout.LayoutParams verLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        verLp.setMargins(dp(10), 0, 0, 0);
        versionPill.setLayoutParams(verLp);
        titleRow.addView(versionPill);

        brandBlock.addView(titleRow);

        LinearLayout subRow = new LinearLayout(this);
        subRow.setOrientation(LinearLayout.HORIZONTAL);
        subRow.setGravity(Gravity.CENTER_VERTICAL);
        subRow.setPadding(0, dp(3), 0, 0);

        TextView subtitle = new TextView(this);
        subtitle.setText(R.string.launcher_subtitle);
        subtitle.setTextColor(COLOR_MUTE);
        subtitle.setTextSize(14f);
        subRow.addView(subtitle);

        countBadgeView = new TextView(this);
        countBadgeView.setTextColor(COLOR_CYAN);
        countBadgeView.setTextSize(13f);
        countBadgeView.setPadding(dp(10), 0, 0, 0);
        countBadgeView.setVisibility(View.GONE);
        subRow.addView(countBadgeView);

        brandBlock.addView(subRow);
        headerBar.addView(brandBlock);

        actionsBlock = new LinearLayout(this);
        receiveButton = buildDialogActionButton(
                getString(R.string.receive_from_pc),
                COLOR_INFO_FILL,
                COLOR_CYAN,
                COLOR_INK,
                new Runnable() {
                    @Override
                    public void run() {
                        openScanner();
                    }
                });
        actionsBlock.addView(receiveButton);
        importButton = buildDialogActionButton(
                getString(R.string.import_module),
                COLOR_BTN_SECONDARY_FILL,
                COLOR_BTN_SECONDARY_BORDER,
                COLOR_INK,
                new Runnable() {
                    @Override
                    public void run() {
                        openModulePicker();
                    }
                });
        importButton.setContentDescription(getString(R.string.import_module_cd));
        actionsBlock.addView(importButton);
        headerBar.addView(actionsBlock);
        rootLayout.addView(headerBar);
        updateHeaderOrientation(getResources().getConfiguration());

        statusBanner = new LinearLayout(this);
        statusBanner.setOrientation(LinearLayout.HORIZONTAL);
        statusBanner.setGravity(Gravity.CENTER_VERTICAL);
        statusBanner.setPadding(dp(14), dp(10), dp(10), dp(10));
        LinearLayout.LayoutParams statusLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        statusLp.setMargins(0, dp(10), 0, dp(4));
        statusBanner.setLayoutParams(statusLp);
        statusBanner.setVisibility(View.GONE);

        statusView = new TextView(this);
        statusView.setTextSize(13.5f);
        statusView.setLineSpacing(dp(2), 1f);
        LinearLayout.LayoutParams statusTextLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        statusView.setLayoutParams(statusTextLp);
        statusBanner.addView(statusView);

        statusDismissButton = new Button(this);
        statusDismissButton.setText("\u00d7");
        statusDismissButton.setContentDescription(getString(R.string.dismiss_message_cd));
        statusDismissButton.setTextColor(COLOR_INK);
        statusDismissButton.setTextSize(18f);
        statusDismissButton.setAllCaps(false);
        statusDismissButton.setMinimumHeight(dp(48));
        statusDismissButton.setMinimumWidth(dp(48));
        statusDismissButton.setFocusable(true);
        statusDismissButton.setBackgroundColor(Color.parseColor("#00000000"));
        statusDismissButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                hideStatusBanner();
            }
        });
        statusBanner.addView(statusDismissButton);
        rootLayout.addView(statusBanner);

        ScrollView scroll = new ScrollView(this);
        LinearLayout.LayoutParams scrollLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        scrollLp.setMargins(0, dp(8), 0, 0);
        scroll.setLayoutParams(scrollLp);

        libraryContainer = new LinearLayout(this);
        libraryContainer.setOrientation(LinearLayout.VERTICAL);
        libraryContainer.setPadding(0, dp(2), 0, dp(16));
        scroll.addView(libraryContainer);
        rootLayout.addView(scroll);
        return rootLayout;
    }

    private void applyRootPadding() {
        if (rootLayout == null) return;
        int baseH = dp(18);
        int baseTop = dp(18);
        int baseBottom = dp(14);
        rootLayout.setPadding(
                baseH + insetLeft,
                baseTop + insetTop,
                baseH + insetRight,
                baseBottom + insetBottom);
    }

    private void updateHeaderOrientation(Configuration cfg) {
        if (headerBar == null || brandBlock == null || actionsBlock == null) return;
        boolean landscape = isWideLandscape(cfg);
        headerBar.setOrientation(landscape ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        LinearLayout.LayoutParams brandLp = landscape
                ? new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                : new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        brandBlock.setLayoutParams(brandLp);

        LinearLayout.LayoutParams btnLp = new LinearLayout.LayoutParams(
                landscape ? LinearLayout.LayoutParams.WRAP_CONTENT : LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        if (landscape) {
            btnLp.setMargins(dp(16), 0, 0, 0);
        } else {
            btnLp.setMargins(0, dp(14), 0, 0);
        }
        actionsBlock.setLayoutParams(btnLp);
        // Side by side would cut the longer languages: one above the other, held either way.
        actionsBlock.setOrientation(LinearLayout.VERTICAL);
    }

    private void showStatusBanner(CharSequence message, boolean isError, boolean dismissible) {
        statusView.setText(message);
        if (isError) {
            statusBanner.setBackground(makeRoundedDrawable(COLOR_ERR_FILL, COLOR_ERR_BORDER, dp(10), dp(1)));
            statusView.setTextColor(COLOR_ERR_TEXT);
        } else {
            statusBanner.setBackground(makeRoundedDrawable(COLOR_INFO_FILL, COLOR_CYAN, dp(10), dp(1)));
            statusView.setTextColor(COLOR_YELLOW);
        }
        statusDismissButton.setVisibility(dismissible ? View.VISIBLE : View.GONE);
        statusBanner.setVisibility(View.VISIBLE);
    }

    private void hideStatusBanner() {
        statusBanner.setVisibility(View.GONE);
    }

    private void setBusy(boolean busy) {
        operationBusy = busy;
        if (importButton != null) {
            importButton.setEnabled(!busy);
            receiveButton.setEnabled(!busy);
        }
        updatePreparationCard();
    }

    /** Ends the task, from any thread: shown now, or by the next screen when there is none. */
    private static void finishTask(final Outcome outcome) {
        mainThread.post(new Runnable() {
            @Override
            public void run() {
                operationBusy = false;
                receiving = false;
                progressText = null;
                end(outcome);
            }
        });
    }

    private static void end(Outcome outcome) {
        if (screen == null || screen.isFinishing()) {
            waitingOutcome = outcome;
            return;
        }
        screen.setBusy(false);
        screen.keepScreenOn(false);
        outcome.show(screen);
    }

    /** The task's progress, from any thread. */
    private static void tellProgress(final CharSequence text) {
        mainThread.post(new Runnable() {
            @Override
            public void run() {
                if (!operationBusy) return;
                progressText = text;
                if (screen != null) screen.showStatusBanner(text, false, false);
            }
        });
    }

    private void startTask(CharSequence progress, Runnable task) {
        waitingOutcome = null;
        setBusy(true);
        progressText = progress;
        if (progress != null) showStatusBanner(progress, false, false);
        ioExecutor.execute(task);
    }

    private boolean preparationAvailable() {
        return ModuleManifest.isValidSha256Hex(BuildConfig.KIT_SHA256);
    }

    private void openDocument(int request) {
        if (operationBusy) return;
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        // File providers disagree on the MIME type of a cartridge or kit. Check its
        // actual format before starting a preparation, not the extension or MIME type.
        pick.setType("*/*");
        if (request == REQUEST_3DS_PLAY_CARTRIDGE) {
            pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        }
        startActivityForResult(pick, request);
    }

    private void openModulePicker() {
        openDocument(REQUEST_IMPORT_MODULE);
    }

    private void openPreparationPicker() {
        if (!preparationAvailable() || operationBusy || new PrepareStatus(getFilesDir()).read().active
                || preparationStartingUntil > System.nanoTime()) return;
        if (ModuleBridge.openKit(this).isInstalled() || KitDownload.validRelease(BuildConfig.KIT_URL)) {
            // Like on PC, select the game first. An official, pinned kit is
            // downloaded only when that cartridge actually needs it.
            openDocument(REQUEST_CARTRIDGE);
        } else {
            openDocument(REQUEST_PREPARATION_KIT);
        }
    }

    private void installKitFromRelease(PrepareKit kit) throws IOException {
        tellProgress(getString(R.string.prepare_downloading));
        KitDownload.install(BuildConfig.KIT_URL, kit, new KitDownload.Progress() {
            @Override public void received(long bytes, long total) {
                tellProgress(getString(R.string.prepare_download_progress, Math.min(100, bytes * 100 / total)));
            }
        });
    }

    private void openScanner() {
        if (operationBusy) return;
        hideStatusBanner();
        startActivityForResult(new Intent(this, ScanActivity.class), REQUEST_SCAN);
    }

    /**
     * Every module the PC offers, checked and installed as an imported file would be. The first PC
     * is trusted, since the player scanned the code on its screen; a second one is asked about.
     */
    private void receiveFromPc(final String code, final boolean trustNewPc) {
        receiving = true;
        keepScreenOn(true); // a sleeping phone may cut its Wi-Fi
        startTask(getString(R.string.pc_connecting), new Runnable() {
            @Override
            public void run() {
                String problem = null;
                int installed = 0;
                try {
                    PcLink pc = PcLink.parse(code);
                    List<PcLink.Item> items = pc.list();
                    Set<String> known = store.getTrustedSigners();
                    for (PcLink.Item item : items) {
                        if (!trustNewPc && !known.isEmpty() && !known.contains(item.signer)) {
                            askAboutPc(code, item.signer);
                            return;
                        }
                    }
                    for (PcLink.Item item : items) {
                        // Refused before a long download, not after.
                        String expected = ModuleBridge.engineVersionForGameCode(item.gameCode);
                        if (expected.isEmpty() || !expected.equals(item.engineVersion)) {
                            problem = getString(R.string.err_pc_version, titleOf(item), item.engineVersion,
                                    expected.isEmpty() ? "3DS" : expected);
                            continue;
                        }
                        try {
                            receive(pc, item);
                            installed++;
                        } catch (PcLink.LostException | PcLink.RefusedException ex) {
                            throw ex; // no use asking for the next one
                        } catch (Exception ex) {
                            Log.e(TAG, "Module " + item.file + " not installed: " + ex);
                            problem = localizeTransferError(ex);
                        }
                    }
                } catch (Exception ex) {
                    Log.e(TAG, "Transfer from the PC stopped: " + ex);
                    problem = localizeTransferError(ex);
                }
                final String shown = problem;
                final int count = installed;
                finishTask(new Outcome() {
                    @Override
                    public void show(LauncherActivity at) {
                        if (shown != null) {
                            at.showStatusBanner(shown, true, true);
                        } else {
                            at.hideStatusBanner();
                            Toast.makeText(at, at.getString(count == 0
                                    ? R.string.err_pc_no_module : R.string.pc_received), Toast.LENGTH_LONG).show();
                        }
                        at.refreshLibrary();
                    }
                });
            }
        });
    }

    private static String titleOf(PcLink.Item item) {
        GameCatalog.Entry known = GameCatalog.lookup(item.gameCode);
        return known != null ? known.originalTitle : item.title;
    }

    private void receive(PcLink pc, PcLink.Item item) throws IOException {
        // Agreed to, or the first PC. Verify that exact offer and only persist
        // its signer after the downloaded module has passed all integrity checks.
        try (InputStream in = pc.download(item, new PercentBanner(titleOf(item)))) {
            store.installFromZipMatching(in, true, item.gameCode, item.engineVersion, item.signer);
        }
        Log.i(TAG, "Received module " + item.file);
        try {
            pc.installed(item);
        } catch (IOException ex) {
            Log.i(TAG, "The PC was not told: " + ex.getMessage()); // the game is here all the same
        }
    }

    private static void askAboutPc(final String code, final String signer) {
        finishTask(new Outcome() {
            @Override
            public void show(final LauncherActivity at) {
                at.hideStatusBanner();
                at.promptTrustSigner(signer, new Runnable() {
                    @Override
                    public void run() {
                        at.receiveFromPc(code, true);
                    }
                });
            }
        });
    }

    private void keepScreenOn(boolean on) {
        Window window = getWindow();
        if (window == null) return;
        if (on) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    /** "Inazuma Eleven: 42 %" while a module arrives, one change per percent. */
    private final class PercentBanner implements PcLink.Progress {
        private final String title;
        private int shown = -1;

        PercentBanner(String title) {
            this.title = title;
        }

        @Override
        public void at(long received, long size) {
            // The archive's own directory comes last and is not read: the check starts before it.
            int percent = size - received < 64 * 1024 ? 100 : (int) (received * 100 / size);
            if (percent == shown) return;
            shown = percent;
            tellProgress(percent < 100
                    ? getString(R.string.pc_receiving, title, percent)
                    : getString(R.string.installing_module));
        }
    }

    private String localizeTransferError(Exception ex) {
        if (ex instanceof PcLink.BadCodeException) return getString(R.string.err_pc_bad_code);
        if (ex instanceof PcLink.RefusedException) return getString(R.string.err_pc_refused);
        if (ex instanceof PcLink.UnreachableException) return getString(R.string.err_pc_unreachable);
        if (ex instanceof PcLink.LostException) return getString(R.string.err_pc_lost);
        return localizeModuleError(ex);
    }

    private void openBackupSavePicker(ModuleStore.InstalledModule mod) {
        if (operationBusy) return;
        SaveBackupManager.SaveStats stats = SaveBackupManager.inspectSaves(mod.dataDir);
        String title = GameCatalog.originalTitle(mod.manifest);
        if (stats.isEmpty()) {
            Toast.makeText(this, getString(R.string.backup_saves_empty, title), Toast.LENGTH_SHORT).show();
            return;
        }
        pendingBackupModuleId = mod.manifest.moduleId;
        Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        create.addCategory(Intent.CATEGORY_OPENABLE);
        create.setType("application/zip");
        create.putExtra(Intent.EXTRA_TITLE,
                SaveBackupManager.suggestedBackupFileName(mod.manifest.moduleId, System.currentTimeMillis()));
        startActivityForResult(create, REQUEST_BACKUP_SAVES);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null) {
            if (requestCode == REQUEST_BACKUP_SAVES) {
                pendingBackupModuleId = null;
            } else if (requestCode == REQUEST_EXPORT_LOG) {
                pendingLogModuleId = null;
            } else if (requestCode == REQUEST_3DS_PLAY_CARTRIDGE) {
                pending3dsModuleId = null;
            }
            return;
        }
        if (requestCode == REQUEST_SCAN) {
            String problem = data.getStringExtra(ScanActivity.EXTRA_PROBLEM);
            if (problem == null) {
                receiveFromPc(data.getStringExtra(ScanActivity.EXTRA_CODE), false);
            } else {
                showStatusBanner(getString(ScanActivity.NO_PERMISSION.equals(problem)
                        ? R.string.err_camera_refused : R.string.err_no_camera), true, true);
            }
            return;
        }
        Uri uri = data.getData();
        if (uri == null) return;
        if (requestCode == REQUEST_3DS_PLAY_CARTRIDGE) {
            String id = pending3dsModuleId;
            pending3dsModuleId = null;
            if (id != null) {
                try {
                    GameLaunchConfig config = store.prepareLaunch(id);
                    if (config.is3ds()) {
                        Uri selected = ModuleBridge.persistSelectedCartridge(this, data);
                        if (selected != null) startActivity(ModuleBridge.buildLaunchIntent(this, config, selected));
                    }
                } catch (Exception ex) {
                    showStatusBanner(getString(R.string.err_launch_failed), true, true);
                }
            }
        } else if (requestCode == REQUEST_IMPORT_MODULE) {
            importModuleFromUri(uri, false);
        } else if (requestCode == REQUEST_PREPARATION_KIT || requestCode == REQUEST_CARTRIDGE) {
            final PrepareKit.Kind expected = requestCode == REQUEST_PREPARATION_KIT
                    ? PrepareKit.Kind.KIT : PrepareKit.Kind.CARTRIDGE;
            startTask(getString(R.string.installing_module), new Runnable() {
                @Override
                public void run() {
                    if (!importForPreparing(uri, expected)) {
                        finishTask(preparationError(R.string.prepare_wrong_file));
                    }
                }
            });
        } else if (requestCode == REQUEST_BACKUP_SAVES) {
            String targetModuleId = pendingBackupModuleId;
            pendingBackupModuleId = null;
            if (targetModuleId != null) {
                exportBackupToUri(targetModuleId, uri);
            }
        } else if (requestCode == REQUEST_EXPORT_LOG) {
            String targetModuleId = pendingLogModuleId;
            pendingLogModuleId = null;
            if (targetModuleId != null) {
                exportLogToUri(targetModuleId, uri);
            }
        }
    }

    private void openLogPicker(ModuleStore.InstalledModule mod) {
        if (operationBusy) return;
        pendingLogModuleId = mod.manifest.moduleId;
        Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        create.addCategory(Intent.CATEGORY_OPENABLE);
        create.setType("text/plain");
        create.putExtra(Intent.EXTRA_TITLE, DiagnosticReport.fileName(mod.manifest.moduleId));
        startActivityForResult(create, REQUEST_EXPORT_LOG);
    }

    private void exportLogToUri(String moduleId, final Uri destination) {
        final ModuleStore.InstalledModule mod = findInstalled(moduleId);
        if (mod == null) return;
        startTask(null, new Runnable() {
            @Override
            public void run() {
                boolean written = false;
                try (OutputStream out = getContentResolver().openOutputStream(destination)) {
                    if (out == null) {
                        throw new IOException("Cannot open the log's destination");
                    }
                    DiagnosticReport.write(LauncherActivity.this, mod.manifest, mod.dataDir, out);
                    written = true;
                } catch (Exception ex) {
                    Log.e(TAG, "Log export failed: " + ex.getMessage());
                }
                final int message = written ? R.string.export_log_done : R.string.err_export_log;
                finishTask(new Outcome() {
                    @Override
                    public void show(LauncherActivity at) {
                        Toast.makeText(at, at.getString(message), Toast.LENGTH_LONG).show();
                    }
                });
            }
        });
    }

    /**
     * The same button takes a cartridge, to prepare here, and the kit it needs (PrepareKit), in an
     * app built for one. False: neither, so a module. Not on the main thread.
     */
    private static Outcome preparationError(final int message) {
        return new Outcome() {
            @Override
            public void show(LauncherActivity at) {
                at.showStatusBanner(at.getString(message), true, true);
            }
        };
    }

    private boolean importForPreparing(final Uri uri, PrepareKit.Kind expected) {
        if (!preparationAvailable()) return false;
        PrepareKit kit = ModuleBridge.openKit(this);
        try {
            byte[] head;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                if (in == null) return false;
                head = PrepareKit.readHead(in);
            }
            PrepareKit.Kind kind = PrepareKit.kindOf(head);
            if (expected != null && kind != expected) {
                finishTask(preparationError(R.string.prepare_wrong_file));
                return true;
            }
            if (kind == PrepareKit.Kind.OTHER) return false;
            if (new PrepareStatus(getFilesDir()).read().active) {
                finishTask(preparationError(R.string.prepare_busy));
                return true;
            }
            if (kind == PrepareKit.Kind.KIT) {
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) throw new IOException("Cannot open selected document");
                    kit.install(in);
                }
                finishTask(new Outcome() {
                    @Override
                    public void show(LauncherActivity at) {
                        at.showStatusBanner(at.getString(R.string.kit_installed), false, true);
                        at.updatePreparationCard();
                    }
                });
                return true;
            }
            final String code;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                code = in == null ? null : PrepareKit.codeOf(in);
            }
            if (GameCatalog.lookup(code) == null && !(ModuleManifest.is3dsGameCode(code) && !ModuleBridge.ENGINE_3DS_VERSION.isEmpty())) {
                finishTask(preparationError(R.string.prepare_unknown_cartridge));
                return true;
            }
            if (!kit.isInstalled() && KitDownload.validRelease(BuildConfig.KIT_URL)) {
                try {
                    installKitFromRelease(kit);
                } catch (IOException | RuntimeException ex) {
                    // A release redirect can contain a signed URL: never log it.
                    Log.e(TAG, "Preparation kit download failed");
                    finishTask(preparationError(R.string.prepare_download_failed));
                    return true;
                }
            }
            final String game = kit.gameOf(head);
            final int problem = game != null ? 0
                    : kit.isInstalled() ? R.string.prepare_unknown_cartridge : R.string.prepare_no_kit;
            finishTask(new Outcome() {
                @Override
                public void show(LauncherActivity at) {
                    if (problem != 0) {
                        at.showStatusBanner(at.getString(problem), true, true);
                        return;
                    }
                    if (preparationStartingUntil > System.nanoTime()
                            || new PrepareStatus(at.getFilesDir()).read().active) {
                        at.showStatusBanner(at.getString(R.string.prepare_busy), true, true);
                        return;
                    }
                    try {
                        preparationStartingUntil = System.nanoTime() + 10_000_000_000L;
                        ModuleBridge.startPreparing(at, game, uri);
                        at.updatePreparationCard();
                    } catch (RuntimeException ex) {
                        preparationStartingUntil = 0;
                        at.updatePreparationCard();
                        // The player left meanwhile, or the picker's permission is gone.
                        Log.e(TAG, "Cannot start the preparation", ex);
                        at.showStatusBanner(at.getString(R.string.prepare_failed), true, true);
                        return;
                    }
                    // Start while the activity is in the foreground, before opening Android's
                    // permission dialog. Without notifications the preparation card still works.
                    if (Build.VERSION.SDK_INT >= 33) {
                        at.requestPermissions(new String[]{"android.permission.POST_NOTIFICATIONS"}, REQUEST_NOTIFICATIONS);
                    }
                    at.showStatusBanner(at.getString(R.string.prepare_started), false, true);
                }
            });
        } catch (IOException | RuntimeException ex) {
            Log.e(TAG, "Kit or cartridge refused", ex);
            final String friendly = localizeModuleError(ex);
            finishTask(new Outcome() {
                @Override
                public void show(LauncherActivity at) {
                    at.showStatusBanner(friendly, true, true);
                }
            });
        }
        return true;
    }

    private void importModuleFromUri(final Uri uri, final boolean trustNewSigner) {
        startTask(getString(R.string.installing_module), new Runnable() {
            @Override
            public void run() {
                if (importForPreparing(uri, null)) return;
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) {
                        throw new IOException("Cannot open selected document");
                    }
                    final ModuleStore.InstalledModule installed = store.installFromZip(in, trustNewSigner);
                    final String title = GameCatalog.originalTitle(installed.manifest);
                    Log.i(TAG, "Installed module " + installed.manifest.moduleId);
                    finishTask(new Outcome() {
                        @Override
                        public void show(LauncherActivity at) {
                            at.hideStatusBanner();
                            Toast.makeText(
                                    at,
                                    at.getString(R.string.module_installed, title),
                                    Toast.LENGTH_LONG).show();
                            at.refreshLibrary();
                        }
                    });
                } catch (final ModuleStore.UntrustedSignerException untrusted) {
                    finishTask(new Outcome() {
                        @Override
                        public void show(final LauncherActivity at) {
                            at.hideStatusBanner();
                            at.promptTrustSigner(untrusted.fingerprint, new Runnable() {
                                @Override
                                public void run() {
                                    at.importModuleFromUri(uri, true);
                                }
                            });
                        }
                    });
                } catch (final Exception ex) {
                    Log.e(TAG, "Module import rejected: " + ex.getMessage());
                    final String friendly = localizeModuleError(ex);
                    finishTask(new Outcome() {
                        @Override
                        public void show(LauncherActivity at) {
                            at.showStatusBanner(friendly, true, true);
                        }
                    });
                }
            }
        });
    }

    private void exportBackupToUri(final String moduleId, final Uri destination) {
        ModuleStore.InstalledModule target = findInstalled(moduleId);
        if (target == null) return;
        final ModuleStore.InstalledModule mod = target;
        final String title = GameCatalog.originalTitle(mod.manifest);
        startTask(getString(R.string.backup_saves_progress), new Runnable() {
            @Override
            public void run() {
                try (OutputStream out = getContentResolver().openOutputStream(destination)) {
                    if (out == null) {
                        throw new IOException("Cannot open backup destination");
                    }
                    SaveBackupManager.BackupSummary summary =
                            SaveBackupManager.exportBackupZip(mod.dataDir, mod.manifest, out);
                    Log.i(TAG, "Exported save backup for " + moduleId
                            + " (" + summary.saveFileCount + " files)");
                    finishTask(new Outcome() {
                        @Override
                        public void show(LauncherActivity at) {
                            at.hideStatusBanner();
                            Toast.makeText(
                                    at,
                                    at.getString(R.string.backup_saves_done, title),
                                    Toast.LENGTH_LONG).show();
                        }
                    });
                } catch (final Exception ex) {
                    Log.e(TAG, "Save backup export rejected for " + moduleId + ": " + ex.getMessage());
                    finishTask(new Outcome() {
                        @Override
                        public void show(LauncherActivity at) {
                            at.showStatusBanner(at.getString(R.string.err_backup_failed), true, true);
                        }
                    });
                }
            }
        });
    }

    private ModuleStore.InstalledModule findInstalled(String moduleId) {
        for (ModuleStore.InstalledModule mod : store.listInstalled()) {
            if (moduleId.equals(mod.manifest.moduleId)) {
                return mod;
            }
        }
        return null;
    }

    private void promptTrustSigner(String fingerprint, final Runnable agreed) {
        String readable = fingerprint.isEmpty() ? "?" : GameCatalog.formatFingerprintReadable(fingerprint);
        new AlertDialog.Builder(this)
                .setTitle(R.string.trust_signer_title)
                .setMessage(getString(R.string.trust_signer_message, readable))
                .setPositiveButton(R.string.trust_action, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        agreed.run();
                    }
                })
                .setNegativeButton(R.string.cancel_action, null)
                .show();
    }

    /** Installs the games that PrepareService has made, since the app was last on the screen or now. */
    private void takePreparedGames() {
        ioExecutor.execute(new Runnable() {
            @Override
            public void run() {
                boolean taken = false;
                Exception problem = null;
                for (File module : ModuleBridge.openPreparer(LauncherActivity.this).readyModules()) {
                    try {
                        store.installPrepared(module, ModuleBridge.openKit(LauncherActivity.this));
                        taken = true;
                    } catch (IOException | RuntimeException e) {
                        Log.e(TAG, "Cannot install the prepared game " + module, e);
                        problem = e;
                        // A full disk may pass; anything else would fail again each time.
                        if (ModuleError.classify(e).code != ModuleError.Code.STORAGE_IO) store.discardPrepared(module);
                    }
                }
                if (!taken && problem == null) return;
                final Exception shown = problem;
                mainThread.post(new Runnable() {
                    @Override
                    public void run() {
                        if (screen == null) return;
                        screen.refreshLibrary();
                        if (shown == null && !operationBusy) screen.hideStatusBanner();  // "started"
                        if (shown != null) screen.showStatusBanner(screen.localizeModuleError(shown), true, true);
                    }
                });
            }
        });
    }

    private void refreshLibrary() {
        libraryContainer.removeAllViews();
        if (preparationAvailable()) libraryContainer.addView(buildPreparationCard());
        List<ModuleStore.InstalledModule> modules = store.listInstalled();
        if (modules.isEmpty()) {
            countBadgeView.setVisibility(View.GONE);
            libraryContainer.addView(buildEmptyStateCard());
            return;
        }
        countBadgeView.setText(modules.size() == 1
                ? getString(R.string.library_count_one)
                : getString(R.string.library_count_other, modules.size()));
        countBadgeView.setVisibility(View.VISIBLE);

        boolean twoColumns = isWideLandscape(getResources().getConfiguration());
        if (!twoColumns) {
            for (ModuleStore.InstalledModule mod : modules) {
                libraryContainer.addView(buildModuleCard(mod, false));
            }
            return;
        }

        for (int i = 0; i < modules.size(); i += 2) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            rowLp.setMargins(0, dp(10), 0, 0);
            row.setLayoutParams(rowLp);

            View left = buildModuleCard(modules.get(i), true);
            LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(
                    0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
            leftLp.setMargins(0, 0, dp(6), 0);
            left.setLayoutParams(leftLp);
            row.addView(left);

            if (i + 1 < modules.size()) {
                View right = buildModuleCard(modules.get(i + 1), true);
                LinearLayout.LayoutParams rightLp = new LinearLayout.LayoutParams(
                        0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
                rightLp.setMargins(dp(6), 0, 0, 0);
                right.setLayoutParams(rightLp);
                row.addView(right);
            } else {
                View spacer = new View(this);
                LinearLayout.LayoutParams spLp = new LinearLayout.LayoutParams(0, 1, 1f);
                spLp.setMargins(dp(6), 0, 0, 0);
                spacer.setLayoutParams(spLp);
                row.addView(spacer);
            }
            libraryContainer.addView(row);
        }
    }

    /** A dedicated on-device path with visible progress even if notifications are disabled. */
    private View buildPreparationCard() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(makeRoundedDrawable(COLOR_CARD_FILL, COLOR_CARD_BORDER, dp(14), dp(1)));
        card.setPadding(dp(16), dp(14), dp(16), dp(14));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, dp(10), 0, 0);
        card.setLayoutParams(lp);

        TextView title = new TextView(this);
        title.setText(R.string.prepare_phone_title);
        title.setTextSize(16f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(COLOR_INK);
        card.addView(title);

        preparationHint = new TextView(this);
        preparationHint.setTextColor(COLOR_MUTE);
        preparationHint.setTextSize(14f);
        preparationHint.setLineSpacing(dp(2), 1f);
        preparationHint.setPadding(0, dp(6), 0, dp(4));
        card.addView(preparationHint);

        preparationStatus = new TextView(this);
        preparationStatus.setTextColor(COLOR_CYAN);
        preparationStatus.setTextSize(14f);
        preparationStatus.setPadding(0, dp(6), 0, dp(4));
        card.addView(preparationStatus);

        preparationAction = buildDialogActionButton(getString(R.string.prepare_choose_cartridge),
                COLOR_BTN_SECONDARY_FILL, COLOR_CYAN, COLOR_INK, new Runnable() {
                    @Override public void run() { openPreparationPicker(); }
                });
        card.addView(preparationAction);
        preparationImport = buildDialogActionButton(getString(R.string.prepare_import_kit),
                COLOR_BTN_SECONDARY_FILL, COLOR_BTN_SECONDARY_BORDER, COLOR_INK, new Runnable() {
                    @Override public void run() { openDocument(REQUEST_PREPARATION_KIT); }
                });
        card.addView(preparationImport);
        preparationStop = buildDialogActionButton(getString(R.string.prepare_stop),
                COLOR_ERR_FILL, COLOR_ERR_BORDER, COLOR_ERR_TEXT, new Runnable() {
                    @Override public void run() {
                        if (new PrepareStatus(getFilesDir()).read().active) {
                            try {
                                ModuleBridge.stopPreparing(LauncherActivity.this);
                            } catch (RuntimeException e) {
                                showStatusBanner(getString(R.string.prepare_failed), true, true);
                            }
                        }
                    }
                });
        card.addView(preparationStop);
        updatePreparationCard();
        return card;
    }

    private void updatePreparationCard() {
        if (preparationAction == null) return;
        boolean kit = ModuleBridge.openKit(this).isInstalled();
        PrepareStatus.Snapshot current = new PrepareStatus(getFilesDir()).read();
        if (current.active) preparationStartingUntil = 0;
        boolean starting = preparationStartingUntil > System.nanoTime();
        boolean online = KitDownload.validRelease(BuildConfig.KIT_URL);
        preparationHint.setText(kit ? R.string.prepare_cartridge_hint
                : online ? R.string.prepare_download_hint : R.string.prepare_kit_hint);
        preparationAction.setText(!kit && !online ? R.string.prepare_import_kit
                : current.interrupted() ? R.string.prepare_resume : R.string.prepare_choose_cartridge);
        preparationAction.setEnabled(!operationBusy && !current.active && !starting);
        preparationImport.setVisibility(!kit && online ? View.VISIBLE : View.GONE);
        preparationImport.setEnabled(!operationBusy && !current.active && !starting);
        preparationStop.setVisibility(current.active ? View.VISIBLE : View.GONE);
        String message = null;
        if (current.active) {
            message = PrepareService.progressLabel(this, current.stage, current.compile);
        } else if (starting) {
            message = getString(R.string.prepare_started);
        } else if (current.interrupted()) {
            message = getString(R.string.prepare_interrupted);
        } else if (current.code == PhonePreparer.DONE) {
            message = getString(R.string.prepare_complete, current.amount);
        } else if (current.code == PhonePreparer.UNKNOWN_CARTRIDGE) {
            message = getString(R.string.prepare_unknown_cartridge);
        } else if (current.code == PhonePreparer.NO_ROOM) {
            message = getString(R.string.prepare_no_room, String.valueOf(current.amount));
        } else if (current.code == PhonePreparer.WRONG_KIT) {
            message = getString(R.string.prepare_wrong_kit);
        } else if (current.code == PhonePreparer.LOCAL_FILE_REQUIRED) {
            message = getString(R.string.prepare_local_file_required);
        } else if (current.code == PhonePreparer.FAILED) {
            message = getString(R.string.prepare_failed);
        }
        preparationStatus.setText(message == null ? "" : message);
        preparationStatus.setVisibility(message == null ? View.GONE : View.VISIBLE);
    }

    private View buildEmptyStateCard() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(makeRoundedDrawable(COLOR_CARD_FILL, COLOR_CARD_BORDER, dp(14), dp(1)));
        int pad = dp(20);
        card.setPadding(pad, pad, pad, pad);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, dp(10), 0, 0);
        card.setLayoutParams(lp);

        TextView headline = new TextView(this);
        headline.setText(preparationAvailable() ? R.string.no_modules_phone : R.string.no_modules_installed);
        headline.setTextColor(COLOR_INK);
        headline.setTextSize(16f);
        headline.setTypeface(Typeface.DEFAULT_BOLD);
        headline.setLineSpacing(dp(3), 1f);
        card.addView(headline);

        TextView steps = new TextView(this);
        steps.setText(preparationAvailable() ? R.string.empty_guide_phone : R.string.empty_guide_steps);
        steps.setTextColor(COLOR_MUTE);
        steps.setTextSize(14f);
        steps.setLineSpacing(dp(4), 1f);
        steps.setPadding(0, dp(12), 0, 0);
        card.addView(steps);
        return card;
    }

    private View buildModuleCard(final ModuleStore.InstalledModule mod, boolean inGrid) {
        final String originalTitle = GameCatalog.originalTitle(mod.manifest);
        final String localizedRegion = localizeRegion(mod.manifest.region);
        final String regionLangLabel = localizeRegionAndLanguages(mod.manifest);
        final String editionSubtitle = resolveLocalizedEditionSubtitle(mod.manifest, originalTitle, localizedRegion);
        final boolean isPreview = GameCatalog.isPreview(mod.manifest.gameCode);
        final boolean hasSuspend = store.hasSuspendState(mod.manifest.moduleId);
        final SaveBackupManager.SaveStats saveStats = SaveBackupManager.inspectSaves(mod.dataDir);
        final String saveLabel = formatSaveSummary(saveStats);

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setBackground(makeRoundedDrawable(COLOR_CARD_FILL, COLOR_CARD_BORDER, dp(14), dp(1)));
        if (!inGrid) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, dp(10), 0, 0);
            card.setLayoutParams(lp);
        }

        // Subtle left accent stripe distinguishing Fire, Ice, and IE1 (original geometric art).
        View accent = new View(this);
        LinearLayout.LayoutParams accentLp = new LinearLayout.LayoutParams(
                dp(5), LinearLayout.LayoutParams.MATCH_PARENT);
        accent.setLayoutParams(accentLp);
        accent.setBackground(makeRoundedDrawable(accentColorFor(mod.manifest.gameCode), 0, dp(4), 0));
        card.addView(accent);

        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(dp(14), dp(14), dp(14), dp(14));
        body.setLayoutParams(new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        // 1. Authentic original cartridge title (always shown as primary title).
        TextView titleView = new TextView(this);
        titleView.setText(originalTitle);
        titleView.setTextColor(COLOR_INK);
        titleView.setTextSize(17.5f);
        titleView.setTypeface(Typeface.DEFAULT_BOLD);
        body.addView(titleView);

        // 2. Translated edition subtitle in UI language (hidden when identical to original title).
        if (!editionSubtitle.isEmpty()) {
            TextView subView = new TextView(this);
            subView.setText(editionSubtitle);
            subView.setTextColor(COLOR_MUTE);
            subView.setTextSize(13f);
            subView.setPadding(0, dp(2), 0, 0);
            body.addView(subView);
        }

        // 3. Badges row: Region · Language + Preview (YEEJ only) + Quick resume (wraps cleanly).
        LinearLayout badgesRow = new LinearLayout(this);
        badgesRow.setOrientation(LinearLayout.HORIZONTAL);
        badgesRow.setGravity(Gravity.CENTER_VERTICAL);
        badgesRow.setPadding(0, dp(8), 0, dp(4));

        badgesRow.addView(buildChip(regionLangLabel, COLOR_CHIP_FILL, COLOR_CYAN, COLOR_INK));

        if (isPreview) {
            TextView previewChip = buildChip(
                    getString(R.string.badge_preview).toUpperCase(Locale.getDefault()),
                    COLOR_AMBER_FILL, COLOR_YELLOW, COLOR_YELLOW);
            LinearLayout.LayoutParams pLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            pLp.setMargins(dp(6), 0, 0, 0);
            previewChip.setLayoutParams(pLp);
            badgesRow.addView(previewChip);
        }
        body.addView(badgesRow);

        if (hasSuspend) {
            TextView resumeChip = buildChip(
                    getString(R.string.badge_quick_resume),
                    COLOR_GREEN_FILL, COLOR_GREEN, COLOR_GREEN);
            if (!isPreview) {
                LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                rLp.setMargins(dp(6), 0, 0, 0);
                resumeChip.setLayoutParams(rLp);
                badgesRow.addView(resumeChip);
            } else {
                LinearLayout resumeRow = new LinearLayout(this);
                resumeRow.setOrientation(LinearLayout.HORIZONTAL);
                resumeRow.setPadding(0, dp(2), 0, dp(4));
                resumeRow.addView(resumeChip);
                body.addView(resumeRow);
            }
        }

        // 4. Meta & save status line.
        TextView meta = new TextView(this);
        meta.setText(mod.manifest.gameCode + "  \u00b7  v" + mod.manifest.engineVersion + "  \u00b7  " + saveLabel);
        meta.setTextColor(COLOR_MUTE);
        meta.setTextSize(12.5f);
        meta.setPadding(0, dp(2), 0, dp(10));
        body.addView(meta);

        // 5. Compatibility warning when host engine version changed.
        if (!mod.compatible) {
            TextView warn = new TextView(this);
            warn.setText(getString(R.string.incompatible_module, ModuleBridge.engineVersionForGameCode(mod.manifest.gameCode)));
            warn.setTextColor(COLOR_YELLOW);
            warn.setTextSize(13f);
            warn.setPadding(dp(10), dp(8), dp(10), dp(8));
            warn.setBackground(makeRoundedDrawable(COLOR_AMBER_FILL, COLOR_YELLOW, dp(8), dp(1)));
            LinearLayout.LayoutParams warnLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            warnLp.setMargins(0, 0, 0, dp(10));
            warn.setLayoutParams(warnLp);
            body.addView(warn);
        }

        // 6. Action buttons row (>= 48dp touch targets, gamepad-focusable).
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.START);

        Button playButton = new Button(this);
        playButton.setText(R.string.play_game);
        playButton.setContentDescription(getString(R.string.play_game_cd, originalTitle));
        playButton.setTextSize(14.5f);
        playButton.setTypeface(Typeface.DEFAULT_BOLD);
        playButton.setAllCaps(false);
        playButton.setMinimumHeight(dp(48));
        playButton.setFocusable(true);
        playButton.setEnabled(mod.compatible);
        playButton.setPadding(dp(20), dp(8), dp(20), dp(8));
        if (mod.compatible) {
            GradientDrawable playBg = new GradientDrawable(
                    GradientDrawable.Orientation.LEFT_RIGHT,
                    new int[]{COLOR_ORANGE, COLOR_ORANGE_END});
            playBg.setCornerRadius(dp(10));
            playButton.setBackground(playBg);
            playButton.setTextColor(Color.WHITE);
        } else {
            playButton.setBackground(makeRoundedDrawable(COLOR_BTN_DISABLED_FILL, COLOR_CARD_BORDER, dp(10), dp(1)));
            playButton.setTextColor(COLOR_BTN_DISABLED_TEXT);
        }
        LinearLayout.LayoutParams playLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.3f);
        playLp.setMargins(0, 0, dp(8), 0);
        playButton.setLayoutParams(playLp);
        playButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                launchModule(mod.manifest.moduleId);
            }
        });
        actions.addView(playButton);

        Button manageButton = new Button(this);
        manageButton.setText(R.string.manage_module);
        manageButton.setContentDescription(getString(R.string.manage_module_cd, originalTitle));
        manageButton.setTextColor(COLOR_INK);
        manageButton.setTextSize(14f);
        manageButton.setAllCaps(false);
        manageButton.setMinimumHeight(dp(48));
        manageButton.setFocusable(true);
        manageButton.setPadding(dp(14), dp(8), dp(14), dp(8));
        manageButton.setBackground(makeRoundedDrawable(
                COLOR_BTN_SECONDARY_FILL, COLOR_BTN_SECONDARY_BORDER, dp(10), dp(1)));
        LinearLayout.LayoutParams manageLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        manageButton.setLayoutParams(manageLp);
        manageButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openManageDialog(mod, originalTitle, regionLangLabel, saveLabel, hasSuspend);
            }
        });
        actions.addView(manageButton);

        body.addView(actions);
        card.addView(body);
        return card;
    }

    private void openManageDialog(
            final ModuleStore.InstalledModule mod,
            final String originalTitle,
            final String regionLangLabel,
            final String saveLabel,
            final boolean hasSuspend) {
        String details = getString(
                R.string.manage_dialog_details,
                regionLangLabel,
                mod.manifest.gameCode,
                mod.manifest.engineVersion,
                saveLabel);

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(20), dp(12), dp(20), dp(8));

        TextView detailsView = new TextView(this);
        detailsView.setText(details);
        detailsView.setTextColor(COLOR_MUTE);
        detailsView.setTextSize(13.5f);
        detailsView.setLineSpacing(dp(3), 1f);
        detailsView.setPadding(0, 0, 0, dp(14));
        content.addView(detailsView);

        final AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle(originalTitle)
                .setView(content)
                .setNegativeButton(R.string.close_action, null)
                .create();

        content.addView(buildDialogActionButton(
                getString(R.string.backup_saves_action),
                COLOR_INFO_FILL,
                COLOR_CYAN,
                COLOR_INK,
                new Runnable() {
                    @Override
                    public void run() {
                        dialog.dismiss();
                        openBackupSavePicker(mod);
                    }
                }));

        content.addView(buildDialogActionButton(
                getString(R.string.export_log_action),
                COLOR_BTN_SECONDARY_FILL,
                COLOR_BTN_SECONDARY_BORDER,
                COLOR_INK,
                new Runnable() {
                    @Override
                    public void run() {
                        dialog.dismiss();
                        openLogPicker(mod);
                    }
                }));

        if (hasSuspend) {
            content.addView(buildDialogActionButton(
                    getString(R.string.clear_resume_action),
                    COLOR_AMBER_FILL,
                    COLOR_YELLOW,
                    COLOR_YELLOW,
                    new Runnable() {
                        @Override
                        public void run() {
                            dialog.dismiss();
                            confirmClearSuspendState(mod, originalTitle);
                        }
                    }));
        }

        content.addView(buildDialogActionButton(
                getString(R.string.remove_module),
                COLOR_ERR_FILL,
                COLOR_ERR_BORDER,
                COLOR_ERR_TEXT,
                new Runnable() {
                    @Override
                    public void run() {
                        dialog.dismiss();
                        confirmRemoveModule(mod, originalTitle);
                    }
                }));

        dialog.show();
    }

    private Button buildDialogActionButton(
            String label, int fillColor, int borderColor, int textColor, final Runnable onClick) {
        Button btn = new Button(this);
        btn.setText(label);
        btn.setTextColor(textColor);
        btn.setTextSize(14f);
        btn.setTypeface(Typeface.DEFAULT_BOLD);
        btn.setAllCaps(false);
        btn.setMinimumHeight(dp(48));
        btn.setFocusable(true);
        btn.setPadding(dp(14), dp(10), dp(14), dp(10));
        btn.setBackground(makeRoundedDrawable(fillColor, borderColor, dp(10), dp(1)));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, 0, 0, dp(8));
        btn.setLayoutParams(lp);
        btn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                onClick.run();
            }
        });
        return btn;
    }

    private void confirmClearSuspendState(final ModuleStore.InstalledModule mod, final String originalTitle) {
        new AlertDialog.Builder(this)
                .setTitle(R.string.clear_resume_confirm_title)
                .setMessage(getString(R.string.clear_resume_confirm_message))
                .setPositiveButton(R.string.clear_resume_action, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        store.clearSuspendStates(mod.manifest.moduleId);
                        Toast.makeText(
                                LauncherActivity.this,
                                getString(R.string.clear_resume_done, originalTitle),
                                Toast.LENGTH_SHORT).show();
                        refreshLibrary();
                    }
                })
                .setNegativeButton(R.string.cancel_action, null)
                .show();
    }

    private void confirmRemoveModule(final ModuleStore.InstalledModule mod, final String originalTitle) {
        new AlertDialog.Builder(this)
                .setTitle(getString(R.string.remove_confirm_title, originalTitle))
                .setMessage(getString(R.string.remove_confirm_message))
                .setPositiveButton(R.string.remove_module, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        store.removeModule(mod.manifest.moduleId, false);
                        if (!new PrepareStatus(getFilesDir()).read().active) store.forgetCompiled(mod.manifest.moduleId);
                        Toast.makeText(
                                LauncherActivity.this,
                                getString(R.string.module_removed, originalTitle),
                                Toast.LENGTH_SHORT).show();
                        refreshLibrary();
                    }
                })
                .setNegativeButton(R.string.cancel_action, null)
                .show();
    }

    private void launchModule(String moduleId) {
        try {
            GameLaunchConfig config = store.prepareLaunch(moduleId);
            if (config.is3ds()) {
                Uri remembered = ModuleBridge.rememberedCartridge(this, config);
                if (remembered != null) {
                    startActivity(ModuleBridge.buildLaunchIntent(this, config, remembered));
                } else {
                    pending3dsModuleId = moduleId;
                    showStatusBanner(getString(R.string.choose_3ds_cartridge), false, false);
                    openDocument(REQUEST_3DS_PLAY_CARTRIDGE);
                }
            } else {
                startActivity(ModuleBridge.buildLaunchIntent(this, config));
            }
        } catch (Exception ex) {
            Log.e(TAG, "Cannot launch module " + moduleId + ": " + ex.getMessage());
            ModuleError.Detail detail = ModuleError.classify(ex);
            String msg = detail.code == ModuleError.Code.STORAGE_IO
                    ? getString(R.string.err_launch_failed)
                    : localizeModuleError(ex);
            showStatusBanner(msg, true, true);
        }
    }

    private String resolveLocalizedEditionSubtitle(
            ModuleManifest manifest, String originalTitle, String localizedRegion) {
        GameCatalog.Edition edition = GameCatalog.editionOf(manifest.gameCode);
        String translatedName;
        switch (edition) {
            case IE1:
                translatedName = getString(R.string.edition_ie1);
                break;
            case IE2_FIRE:
                translatedName = getString(R.string.edition_ie2_fire);
                break;
            case IE2_ICE:
                translatedName = getString(R.string.edition_ie2_ice);
                break;
            default:
                return "";
        }
        String formatted = getString(R.string.edition_subtitle_format, translatedName, localizedRegion);
        return GameCatalog.resolveEditionSubtitle(originalTitle, translatedName, localizedRegion, formatted);
    }

    private String localizeRegion(String regionCode) {
        String key = GameCatalog.normalizeRegionKey(regionCode);
        if ("FRA".equals(key)) return getString(R.string.region_fra);
        if ("EUR".equals(key)) return getString(R.string.region_eur);
        if ("ITA".equals(key)) return getString(R.string.region_ita);
        if ("ESP".equals(key)) return getString(R.string.region_esp);
        if ("JPN".equals(key)) return getString(R.string.region_jpn);
        if ("DEU".equals(key)) return getString(R.string.region_deu);
        return key;
    }

    private String localizeLanguage(String langCode) {
        String key = GameCatalog.normalizeLanguageKey(langCode);
        if ("fr".equals(key)) return getString(R.string.lang_fr);
        if ("en".equals(key)) return getString(R.string.lang_en);
        if ("it".equals(key)) return getString(R.string.lang_it);
        if ("ja".equals(key)) return getString(R.string.lang_ja);
        if ("es".equals(key)) return getString(R.string.lang_es);
        if ("de".equals(key)) return getString(R.string.lang_de);
        return key.toUpperCase(Locale.ROOT);
    }

    private String localizeRegionAndLanguages(ModuleManifest manifest) {
        String reg = localizeRegion(manifest.region);
        List<String> langs = new ArrayList<String>(manifest.languages.size());
        for (String lang : manifest.languages) {
            langs.add(localizeLanguage(lang));
        }
        return GameCatalog.formatLocalizedRegionAndLanguages(reg, langs);
    }

    private String formatSaveSummary(SaveBackupManager.SaveStats stats) {
        if (stats.isEmpty()) {
            return getString(R.string.save_summary_none);
        }
        String size = SaveBackupManager.formatByteSize(stats.totalBytes);
        if (stats.fileCount == 1) {
            return getString(R.string.save_summary_one, size);
        }
        return getString(R.string.save_summary_other, stats.fileCount, size);
    }

    private String localizeModuleError(Throwable ex) {
        ModuleError.Detail detail = ModuleError.classify(ex);
        switch (detail.code) {
            case CANNOT_OPEN_FILE:
                return getString(R.string.err_cannot_open_file);
            case INVALID_ARCHIVE:
                return getString(R.string.err_invalid_archive);
            case MISSING_MANIFEST:
                return getString(R.string.err_missing_manifest);
            case INVALID_MANIFEST:
                return getString(R.string.err_invalid_manifest);
            case UNSUPPORTED_FORMAT:
                return getString(R.string.err_unsupported_format);
            case NOT_HOST_ONLY:
                return getString(R.string.err_not_host_only);
            case ENGINE_MISMATCH:
                return getString(R.string.err_engine_mismatch, detail.arg1, detail.arg2);
            case ABI_MISMATCH:
                return getString(R.string.err_abi_mismatch, detail.arg1, detail.arg2);
            case UNSAFE_ARCHIVE:
                return getString(R.string.err_unsafe_archive);
            case ARCHIVE_TOO_LARGE:
                return getString(R.string.err_archive_too_large);
            case INTEGRITY_MISMATCH:
                return getString(R.string.err_integrity_mismatch);
            case INVALID_BINARY:
                return getString(R.string.err_invalid_binary);
            case STORAGE_IO:
            default:
                return getString(R.string.err_storage_io);
        }
    }

    private int accentColorFor(String gameCode) {
        GameCatalog.Accent accent = GameCatalog.accentOf(gameCode);
        if (accent == GameCatalog.Accent.FIRE) return COLOR_ORANGE;
        if (accent == GameCatalog.Accent.ICE) return COLOR_CYAN;
        return COLOR_BLUE;
    }

    private TextView buildChip(String text, int fillColor, int borderColor, int textColor) {
        TextView chip = new TextView(this);
        chip.setText(text);
        chip.setTextColor(textColor);
        chip.setTextSize(11.5f);
        chip.setTypeface(Typeface.DEFAULT_BOLD);
        chip.setPadding(dp(8), dp(3), dp(8), dp(3));
        chip.setBackground(makeRoundedDrawable(fillColor, borderColor, dp(6), dp(1)));
        return chip;
    }

    private GradientDrawable makeRoundedDrawable(int fillColor, int strokeColor, int radiusPx, int strokeWidthPx) {
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.RECTANGLE);
        d.setColor(fillColor);
        d.setCornerRadius(radiusPx);
        if (strokeWidthPx > 0) {
            d.setStroke(strokeWidthPx, strokeColor);
        }
        return d;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
