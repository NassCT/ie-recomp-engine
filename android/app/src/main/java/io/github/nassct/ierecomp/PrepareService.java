package io.github.nassct.ierecomp;

import android.app.ActivityManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;

/**
 * Prepares one game from the player's cartridge file (see {@link PhonePreparer}), in a process of
 * its own that ends with it. The player may leave the app meanwhile: a notification shows how far
 * it is and can stop it. Whatever ends it, the next start goes on from there. The library screen
 * installs the module once it is ready.
 */
public final class PrepareService extends Service {
    private static final String TAG = "IE-Recomp-Prepare";
    private static final String CHANNEL = "prepare";
    private static final int NOTIFICATION = 1;
    private static final int NOTIFICATION_END = 2;
    private static final int NOTIFICATION_BUSY = 3;
    private static final String ACTION_STOP = "io.github.nassct.ierecomp.PREPARE_STOP";
    static final String EXTRA_GAME = "game";
    // Slower than any phone seen to be useful; the processor must not be kept awake for ever.
    private static final long LONGEST_MS = 3L * 60 * 60 * 1000;
    // Where each step of prepare.h begins, out of 100.
    private static final int[] STEP_AT = {0, 4, 8, 95, 97, 100};

    private boolean started;
    private long startedAt;
    private boolean ended;
    private NotificationManager notifications;
    private PowerManager.WakeLock awake;

    static int percent(int step, int done) {
        return STEP_AT[step] + (STEP_AT[step + 1] - STEP_AT[step]) * done / 1000;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (notifications == null) notifications = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            // At once, as if Android had ended the process: what is done is kept.
            end(new PhonePreparer.Result(PhonePreparer.STOPPED, ""));
            return START_NOT_STICKY;
        }
        if (started) {  // one game at a time
            notifications.notify(NOTIFICATION_BUSY, finished(getString(R.string.prepare_busy)));
            return START_NOT_STICKY;
        }
        if (Build.VERSION.SDK_INT >= 26) {
            notifications.createNotificationChannel(new NotificationChannel(
                    CHANNEL, getString(R.string.prepare_channel), NotificationManager.IMPORTANCE_LOW));
        }
        final String game = intent == null ? null : intent.getStringExtra(EXTRA_GAME);
        final Uri cartridge = intent == null ? null : intent.getData();
        // Before anything else: Android ends an app that is late with it.
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIFICATION, working(0), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } else {
            startForeground(NOTIFICATION, working(0));
        }
        if (game == null || cartridge == null) {
            stopSelf();
            return START_NOT_STICKY;
        }
        started = true;
        startedAt = SystemClock.elapsedRealtime();
        awake = ((PowerManager) getSystemService(POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, TAG);
        awake.setReferenceCounted(false);
        awake.acquire(LONGEST_MS);
        new Thread(new Runnable() {
            @Override
            public void run() {
                final PhonePreparer.Result result = prepare(game, cartridge);
                new Handler(Looper.getMainLooper()).post(new Runnable() {
                    @Override
                    public void run() {
                        end(result);
                    }
                });
            }
        }, "prepare-service").start();
        return START_NOT_STICKY;
    }

    private PhonePreparer.Result prepare(String game, Uri cartridge) {
        try (ParcelFileDescriptor file = getContentResolver().openFileDescriptor(cartridge, "r")) {
            if (file == null) throw new java.io.FileNotFoundException("The cartridge cannot be opened");
            ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
            ((ActivityManager) getSystemService(ACTIVITY_SERVICE)).getMemoryInfo(memory);
            int jobs = PhonePreparer.jobsFor(memory.totalMem, Runtime.getRuntime().availableProcessors());
            return ModuleBridge.openPreparer(this).run(game, file.getFd(), jobs, new PhonePreparer.Listener() {
                private int shown;
                private long shownAt;

                @Override
                public boolean onProgress(int step, int done) {
                    int now = percent(step, done);
                    // Android drops the updates of an app that sends too many.
                    if (now != shown && SystemClock.elapsedRealtime() - shownAt > 1000) {
                        shown = now;
                        shownAt = SystemClock.elapsedRealtime();
                        show(now);
                    }
                    return true;
                }
            });
        } catch (Throwable t) {
            Log.e(TAG, "The preparation of " + game + " failed", t);
            return new PhonePreparer.Result(PhonePreparer.FAILED, String.valueOf(t.getMessage()));
        }
    }

    /** Never after the end: the notification would stay when the process is gone. */
    private synchronized void show(int percent) {
        if (!ended) notifications.notify(NOTIFICATION, working(percent));
    }

    private synchronized void end(PhonePreparer.Result result) {
        if (ended) return;
        ended = true;
        Log.i(TAG, "Preparation ended: " + result.code + " " + result.message);
        if (awake != null) awake.release();
        stopForeground(true);
        notifications.cancel(NOTIFICATION);
        String said = null;
        if (result.code == PhonePreparer.DONE) {
            said = getString(R.string.prepare_ready, Math.max(1, (SystemClock.elapsedRealtime() - startedAt + 30000) / 60000));
        } else if (result.code == PhonePreparer.UNKNOWN_CARTRIDGE) {
            said = getString(R.string.prepare_unknown_cartridge);
        } else if (result.code == PhonePreparer.NO_ROOM) {
            said = getString(R.string.prepare_no_room, result.message);
        } else if (result.code == PhonePreparer.WRONG_KIT) {
            said = getString(R.string.prepare_wrong_kit);
        } else if (result.code == PhonePreparer.FAILED) {
            said = getString(R.string.prepare_failed);
        }
        if (said != null) {
            notifications.notify(NOTIFICATION_END, finished(said));
        }
        sendBroadcast(new Intent(PhonePreparer.ACTION_ENDED).setPackage(getPackageName())
                .putExtra(PhonePreparer.EXTRA_CODE, result.code).putExtra(PhonePreparer.EXTRA_MESSAGE, result.message));
        stopSelf();
    }

    /** Android 15: six hours a day at most, then a few seconds to stop. The work done is kept. */
    @Override
    public void onTimeout(int startId, int fgsType) {
        end(new PhonePreparer.Result(PhonePreparer.STOPPED, ""));
    }

    /** The compiler's memory and the linker's state go with the process. */
    @Override
    public void onDestroy() {
        super.onDestroy();
        leave();
    }

    void leave() {
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    private Notification finished(String said) {
        return base(said).setAutoCancel(true)
                .setStyle(new Notification.BigTextStyle().bigText(said))
                .setSmallIcon(android.R.drawable.stat_sys_download_done).build();
    }

    private Notification working(int percent) {
        Intent stop = new Intent(this, PrepareService.class).setAction(ACTION_STOP);
        PendingIntent onStop = PendingIntent.getService(this, 1, stop,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        return base(getString(R.string.prepare_working)).setOngoing(true).setOnlyAlertOnce(true)
                .setProgress(100, percent, false)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .addAction(new Notification.Action.Builder(null, getString(R.string.prepare_stop), onStop).build())
                .build();
    }

    @SuppressWarnings("deprecation")
    private Notification.Builder base(String text) {
        Intent open = new Intent(this, LauncherActivity.class);
        PendingIntent onOpen = PendingIntent.getActivity(this, 0, open,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder made = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL) : new Notification.Builder(this);
        return made.setContentTitle(getString(R.string.app_name)).setContentText(text).setContentIntent(onOpen);
    }
}
