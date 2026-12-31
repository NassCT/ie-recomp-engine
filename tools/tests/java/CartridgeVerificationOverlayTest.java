package io.github.nassct.ierecomp;

import android.app.Activity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import java.util.ArrayDeque;

/** Tests lifecycle/queued UI updates with the controllable Android stubs. */
public final class CartridgeVerificationOverlayTest {
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }

    private static final class RecordingWindow extends Window {
        final ViewGroup parent = new ViewGroup(null);
        View added;
        int count;
        @Override public void addContentView(View view, ViewGroup.LayoutParams params) {
            added = view;
            parent.addView(view);
            count++;
        }
    }

    private static final class TestActivity extends Activity {
        final RecordingWindow window = new RecordingWindow();
        final ArrayDeque<Runnable> queued = new ArrayDeque<Runnable>();
        @Override public Window getWindow() { return window; }
        @Override public void runOnUiThread(Runnable action) { queued.add(action); }
        void flush() { while (!queued.isEmpty()) queued.remove().run(); }
    }

    public static void main(String[] args) {
        TestActivity activity = new TestActivity();
        CartridgeVerificationOverlay overlay = new CartridgeVerificationOverlay(activity);
        overlay.update(0, -1);
        check(activity.window.count == 0, "worker never directly adds the view");
        activity.flush();
        check(activity.window.count == 1 && activity.window.added.getParent() == activity.window.parent, "indeterminate state attached on UI");
        overlay.update(0, 100);
        overlay.update(100, 100);
        activity.flush();
        check(activity.window.count == 1, "determinate progress updates the existing overlay");
        overlay.finish(); activity.flush();
        check(activity.window.added.getParent() == null, "success/error cleanup removes overlay");
        overlay.update(80, 100); activity.flush();
        check(activity.window.count == 1, "closed overlay ignores late progress");
        CartridgeVerificationOverlay racing = new CartridgeVerificationOverlay(activity);
        racing.update(0, -1);
        racing.finish();
        activity.flush();
        check(activity.window.count == 1, "finish before posted update does not leave a stale overlay");
        System.out.println("ok");
    }
}
