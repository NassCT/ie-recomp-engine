package io.github.nassct.ierecomp;

import android.app.Activity;
import android.graphics.Color;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.text.NumberFormat;

/** Brief native loading state while the SDL worker verifies an IE3 document.
 * Nothing in this view contains a private URI, filename or cartridge data. */
final class CartridgeVerificationOverlay {
    private final Activity activity;
    private volatile boolean closed;
    // These are updated only by the SDL worker; the views only by the UI thread.
    private int lastPercent = -2;
    private long lastUpdate;
    private LinearLayout overlay;
    private ProgressBar bar;
    private TextView value;

    CartridgeVerificationOverlay(Activity activity) { this.activity = activity; }

    void update(long read, long total) {
        if (closed) return;
        int percent = CartridgeHash.percent(read, total);
        long now = SystemClock.elapsedRealtime();
        if (percent == lastPercent) return;
        if (lastPercent >= 0 && percent >= 0 && percent != 100 && now - lastUpdate < 150) return;
        lastPercent = percent;
        lastUpdate = now;
        activity.runOnUiThread(() -> {
            if (closed || activity.isFinishing() || activity.isDestroyed()) return;
            try {
                if (overlay == null) create();
                if (bar == null || value == null) return;
                bar.setIndeterminate(percent < 0);
                if (percent >= 0) {
                    bar.setProgress(percent);
                    value.setText(NumberFormat.getPercentInstance().format(percent / 100.0));
                } else value.setText("");
            } catch (RuntimeException ignored) {
                // This display is optional; a view/window lifecycle problem
                // must never affect the underlying SHA-256 check or play.
            }
        });
    }

    private int dp(int n) { return Math.round(n * activity.getResources().getDisplayMetrics().density); }

    private void create() {
        Window window = activity.getWindow();
        if (window == null) return;
        LinearLayout loading = new LinearLayout(activity);
        loading.setOrientation(LinearLayout.VERTICAL);
        loading.setGravity(Gravity.CENTER);
        loading.setPadding(dp(20), dp(20), dp(20), dp(20));
        loading.setBackgroundColor(Color.parseColor("#101722"));
        loading.setClickable(true);
        TextView title = new TextView(activity);
        title.setText(R.string.verify_cartridge);
        title.setTextColor(Color.WHITE);
        title.setTextSize(18);
        title.setGravity(Gravity.CENTER);
        loading.addView(title);
        ProgressBar progress = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(100);
        progress.setIndeterminate(true);
        int width = Math.min(dp(280), Math.max(dp(96), activity.getResources().getDisplayMetrics().widthPixels - dp(48)));
        LinearLayout.LayoutParams progressParams = new LinearLayout.LayoutParams(width, dp(12));
        progressParams.setMargins(0, dp(18), 0, dp(10));
        loading.addView(progress, progressParams);
        TextView percent = new TextView(activity);
        percent.setTextColor(Color.parseColor("#B7C7DA"));
        percent.setTextSize(15);
        loading.addView(percent);
        window.addContentView(loading, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        overlay = loading;
        bar = progress;
        value = percent;
    }

    void finish() {
        closed = true;
        activity.runOnUiThread(() -> {
            if (overlay != null) {
                try {
                    if (overlay.getParent() instanceof ViewGroup) ((ViewGroup) overlay.getParent()).removeView(overlay);
                } catch (RuntimeException ignored) { /* activity already disposed */ }
                overlay = null;
                bar = null;
                value = null;
            }
        });
    }
}
