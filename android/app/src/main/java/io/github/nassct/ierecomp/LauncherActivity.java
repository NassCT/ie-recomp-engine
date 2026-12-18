package io.github.nassct.ierecomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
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

    private final ExecutorService ioExecutor = Executors.newSingleThreadExecutor();
    private ModuleStore store;
    private LinearLayout rootLayout;
    private LinearLayout headerBar;
    private LinearLayout brandBlock;
    private TextView countBadgeView;
    private Button importButton;
    private LinearLayout statusBanner;
    private TextView statusView;
    private Button statusDismissButton;
    private LinearLayout libraryContainer;

    private int insetLeft;
    private int insetTop;
    private int insetRight;
    private int insetBottom;
    private boolean operationBusy;
    private String pendingBackupModuleId;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        store = ModuleBridge.openStore(this);
        applySystemBarColors();
        setContentView(buildContentView());
        ioExecutor.execute(new Runnable() {
            @Override
            public void run() {
                int cleaned = store.cleanupOrphanedTempDirs();
                if (cleaned > 0) {
                    Log.i(TAG, "Cleaned up " + cleaned + " stale temporary module directories");
                }
            }
        });
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshLibrary();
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
        ioExecutor.shutdownNow();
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

        importButton = new Button(this);
        importButton.setText(R.string.import_module);
        importButton.setContentDescription(getString(R.string.import_module_cd));
        importButton.setTextColor(COLOR_INK);
        importButton.setTextSize(14f);
        importButton.setTypeface(Typeface.DEFAULT_BOLD);
        importButton.setAllCaps(false);
        importButton.setMinimumHeight(dp(48));
        importButton.setFocusable(true);
        importButton.setPadding(dp(18), dp(10), dp(18), dp(10));
        importButton.setBackground(makeRoundedDrawable(COLOR_INFO_FILL, COLOR_CYAN, dp(10), dp(1)));
        importButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openModulePicker();
            }
        });
        headerBar.addView(importButton);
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
        if (headerBar == null || brandBlock == null || importButton == null) return;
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
        importButton.setLayoutParams(btnLp);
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
        }
    }

    private boolean isActivityAlive() {
        return !isFinishing() && !isDestroyed();
    }

    private void openModulePicker() {
        if (operationBusy) return;
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        pick.setType("*/*");
        startActivityForResult(pick, REQUEST_IMPORT_MODULE);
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
            }
            return;
        }
        Uri uri = data.getData();
        if (uri == null) return;
        if (requestCode == REQUEST_IMPORT_MODULE) {
            importModuleFromUri(uri, false);
        } else if (requestCode == REQUEST_BACKUP_SAVES) {
            String targetModuleId = pendingBackupModuleId;
            pendingBackupModuleId = null;
            if (targetModuleId != null) {
                exportBackupToUri(targetModuleId, uri);
            }
        }
    }

    private void importModuleFromUri(final Uri uri, final boolean trustNewSigner) {
        setBusy(true);
        showStatusBanner(getString(R.string.installing_module), false, false);
        ioExecutor.execute(new Runnable() {
            @Override
            public void run() {
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) {
                        throw new IOException("Cannot open selected document");
                    }
                    final ModuleStore.InstalledModule installed = store.installFromZip(in, trustNewSigner);
                    final String title = GameCatalog.originalTitle(installed.manifest);
                    Log.i(TAG, "Installed module " + installed.manifest.moduleId);
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            if (!isActivityAlive()) return;
                            setBusy(false);
                            hideStatusBanner();
                            Toast.makeText(
                                    LauncherActivity.this,
                                    getString(R.string.module_installed, title),
                                    Toast.LENGTH_LONG).show();
                            refreshLibrary();
                        }
                    });
                } catch (final ModuleStore.UntrustedSignerException untrusted) {
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            if (!isActivityAlive()) return;
                            setBusy(false);
                            hideStatusBanner();
                            promptTrustSigner(uri, untrusted.fingerprint);
                        }
                    });
                } catch (final Exception ex) {
                    Log.e(TAG, "Module import rejected: " + ex.getMessage());
                    final String friendly = localizeModuleError(ex);
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            if (!isActivityAlive()) return;
                            setBusy(false);
                            showStatusBanner(friendly, true, true);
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
        setBusy(true);
        showStatusBanner(getString(R.string.backup_saves_progress), false, false);
        ioExecutor.execute(new Runnable() {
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
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            if (!isActivityAlive()) return;
                            setBusy(false);
                            hideStatusBanner();
                            Toast.makeText(
                                    LauncherActivity.this,
                                    getString(R.string.backup_saves_done, title),
                                    Toast.LENGTH_LONG).show();
                        }
                    });
                } catch (final Exception ex) {
                    Log.e(TAG, "Save backup export rejected for " + moduleId + ": " + ex.getMessage());
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            if (!isActivityAlive()) return;
                            setBusy(false);
                            showStatusBanner(getString(R.string.err_backup_failed), true, true);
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

    private void promptTrustSigner(final Uri uri, final String fingerprint) {
        String readable = GameCatalog.formatFingerprintReadable(fingerprint);
        new AlertDialog.Builder(this)
                .setTitle(R.string.trust_signer_title)
                .setMessage(getString(R.string.trust_signer_message, readable))
                .setPositiveButton(R.string.trust_action, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        importModuleFromUri(uri, true);
                    }
                })
                .setNegativeButton(R.string.cancel_action, null)
                .show();
    }

    private void refreshLibrary() {
        libraryContainer.removeAllViews();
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
        headline.setText(R.string.no_modules_installed);
        headline.setTextColor(COLOR_INK);
        headline.setTextSize(16f);
        headline.setTypeface(Typeface.DEFAULT_BOLD);
        headline.setLineSpacing(dp(3), 1f);
        card.addView(headline);

        TextView steps = new TextView(this);
        steps.setText(R.string.empty_guide_steps);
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
            warn.setText(getString(R.string.incompatible_module, ModuleBridge.ENGINE_VERSION));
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
            startActivity(ModuleBridge.buildLaunchIntent(this, config));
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
