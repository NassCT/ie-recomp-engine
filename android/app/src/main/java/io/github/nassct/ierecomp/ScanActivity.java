package io.github.nassct.ierecomp;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.hardware.Camera;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.TextView;

import com.google.zxing.BinaryBitmap;
import com.google.zxing.LuminanceSource;
import com.google.zxing.PlanarYUVLuminanceSource;
import com.google.zxing.ReaderException;
import com.google.zxing.common.HybridBinarizer;
import com.google.zxing.qrcode.QRCodeReader;

import java.io.IOException;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;

/**
 * Reads the launcher's QR code with the camera and gives its text back ({@link #EXTRA_CODE}).
 * The pictures stay in memory and are read here: no picture is kept, no service is asked.
 *
 * It uses the first camera API on purpose: it is still supported, and one still picture source
 * with a preview is all this needs on every phone since Android 7.
 */
@SuppressWarnings("deprecation")
public final class ScanActivity extends Activity implements SurfaceHolder.Callback, Camera.PreviewCallback {
    public static final String EXTRA_CODE = "io.github.nassct.ierecomp.extra.CODE";
    /** Why there is no code: {@link #NO_PERMISSION} or {@link #NO_CAMERA}. */
    public static final String EXTRA_PROBLEM = "io.github.nassct.ierecomp.extra.PROBLEM";
    public static final String NO_PERMISSION = "permission";
    public static final String NO_CAMERA = "camera";

    private static final String TAG = "IERecompScan";
    private static final int REQUEST_CAMERA = 1;
    private static final int FOCUS_MS = 2000;

    private final ExecutorService reader = Executors.newSingleThreadExecutor();
    private FrameLayout root;
    private SurfaceView preview;
    private Camera camera;
    private int cameraId = -1;
    private int width;
    private int height;
    private boolean surfaceReady;
    private boolean done;
    /** A camera that focuses only when told: told again and again until the code is read. */
    private final Runnable refocus = new Runnable() {
        @Override
        public void run() {
            if (camera == null || done) return;
            try {
                camera.autoFocus(null);
            } catch (RuntimeException ex) {
                Log.i(TAG, "No focus this time: " + ex.getMessage());
            }
            root.postDelayed(this, FOCUS_MS);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        preview = new SurfaceView(this);
        root.addView(preview, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT, Gravity.CENTER));

        final TextView help = new TextView(this);
        help.setText(R.string.scan_help);
        help.setTextColor(Color.WHITE);
        help.setTextSize(16f);
        help.setGravity(Gravity.CENTER);
        help.setBackgroundColor(Color.parseColor("#CC0B1838"));
        final int pad = Math.round(16 * getResources().getDisplayMetrics().density);
        help.setPadding(pad, pad, pad, pad);
        root.addView(help, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM));
        root.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                help.setPadding(pad + insets.getSystemWindowInsetLeft(), pad,
                        pad + insets.getSystemWindowInsetRight(), pad + insets.getSystemWindowInsetBottom());
                return insets;
            }
        });
        root.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
            @Override
            public void onLayoutChange(View v, int l, int t, int r, int b, int ol, int ot, int or, int ob) {
                if (r - l != or - ol || b - t != ob - ot) {
                    root.post(new Runnable() {
                        @Override
                        public void run() {
                            orientPreview();
                        }
                    });
                }
            }
        });
        setContentView(root);
        preview.getHolder().addCallback(this);
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            if (savedInstanceState == null) {
                requestPermissions(new String[]{Manifest.permission.CAMERA}, REQUEST_CAMERA);
            }
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(requestCode, permissions, results);
        if (requestCode != REQUEST_CAMERA) return;
        // An empty answer is a question interrupted: back to the button, not a black screen.
        if (results.length > 0 && results[0] == PackageManager.PERMISSION_GRANTED) {
            start();
        } else {
            giveUp(NO_PERMISSION);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        start();
    }

    @Override
    protected void onPause() {
        stop();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        reader.shutdown();
        super.onDestroy();
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        surfaceReady = true;
        start();
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceReady = false;
        stop();
    }

    private void start() {
        if (camera != null || !surfaceReady || done
                || checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            return;
        }
        try {
            cameraId = backCamera();
            camera = Camera.open(cameraId);
            Camera.Parameters wanted = camera.getParameters();
            Camera.Size size = previewSize(wanted.getSupportedPreviewSizes());
            wanted.setPreviewSize(size.width, size.height);
            List<String> focus = wanted.getSupportedFocusModes();
            if (focus != null && focus.contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE)) {
                wanted.setFocusMode(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE);
            } else if (focus != null && focus.contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_VIDEO)) {
                wanted.setFocusMode(Camera.Parameters.FOCUS_MODE_CONTINUOUS_VIDEO);
            } else if (focus != null && focus.contains(Camera.Parameters.FOCUS_MODE_AUTO)) {
                wanted.setFocusMode(Camera.Parameters.FOCUS_MODE_AUTO);
                root.postDelayed(refocus, FOCUS_MS);
            }
            camera.setParameters(wanted); // the pictures come in NV21, the default
            width = size.width;
            height = size.height;
            camera.setPreviewDisplay(preview.getHolder());
            orientPreview();
            camera.startPreview();
            camera.setOneShotPreviewCallback(this);
        } catch (IOException | RuntimeException ex) {
            Log.e(TAG, "Camera not available: " + ex.getMessage());
            stop();
            giveUp(NO_CAMERA);
        }
    }

    private void stop() {
        root.removeCallbacks(refocus);
        if (camera == null) return;
        camera.setOneShotPreviewCallback(null);
        camera.stopPreview();
        camera.release();
        camera = null;
    }

    private static int backCamera() {
        Camera.CameraInfo info = new Camera.CameraInfo();
        for (int i = 0; i < Camera.getNumberOfCameras(); i++) {
            Camera.getCameraInfo(i, info);
            if (info.facing == Camera.CameraInfo.CAMERA_FACING_BACK) return i;
        }
        return 0;
    }

    /** About 1280 x 720: enough for the code's small squares, quick to read on an old phone. */
    private static Camera.Size previewSize(List<Camera.Size> sizes) {
        Camera.Size best = sizes.get(0);
        for (Camera.Size size : sizes) {
            if (Math.abs(size.width * size.height - 1280 * 720)
                    < Math.abs(best.width * best.height - 1280 * 720)) {
                best = size;
            }
        }
        return best;
    }

    /** Turns the picture as the phone is held and keeps its shape inside the screen. */
    private void orientPreview() {
        if (camera == null || width == 0 || root.getWidth() == 0) return;
        int held;
        switch (getWindowManager().getDefaultDisplay().getRotation()) {
            case Surface.ROTATION_90: held = 90; break;
            case Surface.ROTATION_180: held = 180; break;
            case Surface.ROTATION_270: held = 270; break;
            default: held = 0;
        }
        Camera.CameraInfo info = new Camera.CameraInfo();
        Camera.getCameraInfo(cameraId, info);
        int turn = info.facing == Camera.CameraInfo.CAMERA_FACING_FRONT
                ? (360 - (info.orientation + held) % 360) % 360
                : (info.orientation - held + 360) % 360;
        camera.setDisplayOrientation(turn);
        boolean upright = turn % 180 != 0;
        float w = upright ? height : width;
        float h = upright ? width : height;
        float scale = Math.min(root.getWidth() / w, root.getHeight() / h);
        preview.setLayoutParams(new FrameLayout.LayoutParams(
                Math.round(w * scale), Math.round(h * scale), Gravity.CENTER));
    }

    @Override
    public void onPreviewFrame(final byte[] data, Camera from) {
        if (done || data == null) return;
        final int w = width;
        final int h = height;
        try {
            reader.execute(new Runnable() {
                @Override
                public void run() {
                    final String text = read(data, w, h);
                    runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            found(text);
                        }
                    });
                }
            });
        } catch (RejectedExecutionException ex) {
            Log.i(TAG, "Closed while reading");
        }
    }

    /** Another QR code than the launcher's is passed over: the camera may see several. */
    private void found(String text) {
        if (done || isFinishing()) return;
        if (text != null && text.startsWith("IERECOMP:")) {
            done = true;
            setResult(RESULT_OK, new Intent().putExtra(EXTRA_CODE, text));
            finish();
        } else if (camera != null) {
            camera.setOneShotPreviewCallback(this);
        }
    }

    static String read(byte[] nv21, int width, int height) {
        LuminanceSource picture = new PlanarYUVLuminanceSource(nv21, width, height, 0, 0, width, height, false);
        String text = decode(picture);
        // Light squares on a dark ground too: a console may draw the code that way round.
        return text != null ? text : decode(picture.invert());
    }

    private static String decode(LuminanceSource picture) {
        try {
            return new QRCodeReader().decode(new BinaryBitmap(new HybridBinarizer(picture))).getText();
        } catch (ReaderException | RuntimeException ex) {
            return null; // no code in this picture
        }
    }

    private void giveUp(String problem) {
        if (done) return;
        done = true;
        setResult(RESULT_OK, new Intent().putExtra(EXTRA_PROBLEM, problem));
        finish();
    }
}
