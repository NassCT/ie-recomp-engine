package io.github.nassct.ierecomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.io.InputStream;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Single entry point of the IE Recomp Android host app (roadmap 2.7.e, decision 0010).
 *
 * Presents the player's installed game modules (showing title, region and languages), lets the
 * player import {@code .iemod} / {@code .zip} module bundles via Android's Storage Access
 * Framework without broad storage permissions, and launches games exclusively inside the
 * unexported {@link GameActivity}. Never creates standalone per-game launcher intents.
 */
public final class LauncherActivity extends Activity {
    private static final String TAG = "IERecompLauncher";
    private static final int REQUEST_IMPORT_MODULE = 1001;

    private final ExecutorService ioExecutor = Executors.newSingleThreadExecutor();
    private ModuleStore store;
    private LinearLayout libraryContainer;
    private TextView statusView;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        store = ModuleBridge.openStore(this);
        setContentView(buildContentView());
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshLibrary();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        ioExecutor.shutdownNow();
    }

    private View buildContentView() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.parseColor("#10131C"));
        int pad = dp(18);
        root.setPadding(pad, dp(28), pad, pad);

        TextView header = new TextView(this);
        header.setText(getString(R.string.app_name) + "  v" + ModuleBridge.ENGINE_VERSION);
        header.setTextColor(Color.WHITE);
        header.setTextSize(22f);
        root.addView(header);

        TextView subtitle = new TextView(this);
        subtitle.setText(R.string.launcher_subtitle);
        subtitle.setTextColor(Color.parseColor("#9BA6C0"));
        subtitle.setTextSize(14f);
        subtitle.setPadding(0, dp(4), 0, dp(16));
        root.addView(subtitle);

        Button importButton = new Button(this);
        importButton.setText(R.string.import_module);
        importButton.setMinimumHeight(dp(48));
        importButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openModulePicker();
            }
        });
        root.addView(importButton);

        statusView = new TextView(this);
        statusView.setTextColor(Color.parseColor("#F5C451"));
        statusView.setTextSize(13f);
        statusView.setPadding(0, dp(10), 0, dp(10));
        statusView.setVisibility(View.GONE);
        root.addView(statusView);

        ScrollView scroll = new ScrollView(this);
        LinearLayout.LayoutParams scrollLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        scroll.setLayoutParams(scrollLp);

        libraryContainer = new LinearLayout(this);
        libraryContainer.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(libraryContainer);
        root.addView(scroll);
        return root;
    }

    private void openModulePicker() {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        pick.setType("*/*");
        startActivityForResult(pick, REQUEST_IMPORT_MODULE);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_IMPORT_MODULE && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                importModuleFromUri(uri, false);
            }
        }
    }

    private void importModuleFromUri(final Uri uri, final boolean trustNewSigner) {
        statusView.setText(R.string.installing_module);
        statusView.setVisibility(View.VISIBLE);
        ioExecutor.execute(new Runnable() {
            @Override
            public void run() {
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) {
                        throw new IOException("Cannot open selected document");
                    }
                    final ModuleStore.InstalledModule installed = store.installFromZip(in, trustNewSigner);
                    Log.i(TAG, "Installed module " + installed.manifest.moduleId);
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            statusView.setVisibility(View.GONE);
                            Toast.makeText(
                                    LauncherActivity.this,
                                    getString(R.string.module_installed, installed.manifest.displayName()),
                                    Toast.LENGTH_LONG).show();
                            refreshLibrary();
                        }
                    });
                } catch (final ModuleStore.UntrustedSignerException untrusted) {
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            statusView.setVisibility(View.GONE);
                            promptTrustSigner(uri, untrusted.fingerprint);
                        }
                    });
                } catch (final Exception ex) {
                    Log.e(TAG, "Module import rejected: " + ex.getMessage());
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            statusView.setText(ex.getMessage());
                            statusView.setVisibility(View.VISIBLE);
                        }
                    });
                }
            }
        });
    }

    private void promptTrustSigner(final Uri uri, final String fingerprint) {
        new AlertDialog.Builder(this)
                .setTitle(R.string.trust_signer_title)
                .setMessage(getString(R.string.trust_signer_message, fingerprint))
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
            TextView empty = new TextView(this);
            empty.setText(R.string.no_modules_installed);
            empty.setTextColor(Color.parseColor("#B4BDD4"));
            empty.setTextSize(15f);
            empty.setPadding(0, dp(24), 0, dp(12));
            libraryContainer.addView(empty);
            return;
        }
        for (ModuleStore.InstalledModule mod : modules) {
            libraryContainer.addView(buildModuleCard(mod));
        }
    }

    private View buildModuleCard(final ModuleStore.InstalledModule mod) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackgroundColor(Color.parseColor("#1B2132"));
        int pad = dp(14);
        card.setPadding(pad, pad, pad, pad);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, dp(10), 0, 0);
        card.setLayoutParams(lp);

        TextView title = new TextView(this);
        title.setText(mod.manifest.displayName());
        title.setTextColor(Color.WHITE);
        title.setTextSize(17f);
        card.addView(title);

        TextView meta = new TextView(this);
        meta.setText(mod.manifest.formatRegionAndLanguages()
                + "  ·  " + mod.manifest.gameCode
                + "  ·  v" + mod.manifest.engineVersion);
        meta.setTextColor(Color.parseColor("#9BA6C0"));
        meta.setTextSize(13f);
        meta.setPadding(0, dp(4), 0, dp(10));
        card.addView(meta);

        if (!mod.compatible) {
            TextView warn = new TextView(this);
            warn.setText(getString(R.string.incompatible_module, ModuleBridge.ENGINE_VERSION));
            warn.setTextColor(Color.parseColor("#F5C451"));
            warn.setTextSize(13f);
            warn.setPadding(0, 0, 0, dp(8));
            card.addView(warn);
        }

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.START);

        Button playButton = new Button(this);
        playButton.setText(R.string.play_game);
        playButton.setMinimumHeight(dp(48));
        playButton.setEnabled(mod.compatible);
        playButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                launchModule(mod.manifest.moduleId);
            }
        });
        actions.addView(playButton);

        Button removeButton = new Button(this);
        removeButton.setText(R.string.remove_module);
        removeButton.setMinimumHeight(dp(48));
        removeButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                store.removeModule(mod.manifest.moduleId, false);
                Toast.makeText(
                        LauncherActivity.this,
                        getString(R.string.module_removed, mod.manifest.displayName()),
                        Toast.LENGTH_SHORT).show();
                refreshLibrary();
            }
        });
        actions.addView(removeButton);

        card.addView(actions);
        return card;
    }

    private void launchModule(String moduleId) {
        try {
            GameLaunchConfig config = store.prepareLaunch(moduleId);
            startActivity(ModuleBridge.buildLaunchIntent(this, config));
        } catch (Exception ex) {
            Log.e(TAG, "Cannot launch module " + moduleId + ": " + ex.getMessage());
            statusView.setText(ex.getMessage());
            statusView.setVisibility(View.VISIBLE);
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
