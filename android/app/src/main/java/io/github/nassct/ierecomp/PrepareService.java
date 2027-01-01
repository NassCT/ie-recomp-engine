package io.github.nassct.ierecomp;

import android.app.ActivityManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.net.Uri;
import android.os.BatteryManager;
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
    static final String ACTION_STOP = "io.github.nassct.ierecomp.PREPARE_STOP";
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
    private PrepareStatus.Session status;

    /** Worth saying during minutes of full work: little is left, and the phone is not plugged in. */
    public static boolean batteryLow(Context context) {
        // The last state the system told; nothing stays registered.
        Intent battery = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (battery == null) return false;
        return PrepareStatus.batteryLow(battery.getIntExtra(BatteryManager.EXTRA_LEVEL, -1),
                battery.getIntExtra(BatteryManager.EXTRA_SCALE, -1), battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0));
    }

    static int percent(int step, int done) {
        int safeStep = Math.max(0, Math.min(STEP_AT.length - 2, step));
        int safeDone = Math.max(0, Math.min(1000, done));
        return STEP_AT[safeStep] + (STEP_AT[safeStep + 1] - STEP_AT[safeStep]) * safeDone / 1000;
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
            if (started) end(new PhonePreparer.Result(PhonePreparer.STOPPED, ""));
            else stopSelf();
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
            startForeground(NOTIFICATION, working(PrepareStatus.STAGE_UNKNOWN, null), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } else {
            startForeground(NOTIFICATION, working(PrepareStatus.STAGE_UNKNOWN, null));
        }
        if (game == null || cartridge == null) {
            stopSelf();
            return START_NOT_STICKY;
        }
        started = true;
        startedAt = SystemClock.elapsedRealtime();
        try {
            status = new PrepareStatus(getFilesDir()).begin();
        } catch (java.io.IOException | RuntimeException e) {
            Log.e(TAG, "Cannot record preparation progress", e);
            end(new PhonePreparer.Result(PhonePreparer.FAILED, ""));
            return START_NOT_STICKY;
        }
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
            boolean hot = Build.VERSION.SDK_INT >= 29 &&
                    ((PowerManager) getSystemService(POWER_SERVICE)).getCurrentThermalStatus()
                            >= PowerManager.THERMAL_STATUS_MODERATE;
            int jobs = PhonePreparer.jobsForPreparation(memory.totalMem, memory.availMem,
                    Runtime.getRuntime().availableProcessors(), memory.lowMemory, hot, PrepareKit.IE3_PACK.equals(game));
            try (java.io.InputStream head = getContentResolver().openInputStream(cartridge)) {
                if (head != null) {
                    ModuleBridge.openStore(this).forgetCompiledWith(PrepareKit.codeOf(head), ModuleBridge.openKit(this));
                }
            } catch (java.io.IOException | RuntimeException e) {
                Log.w(TAG, "Cannot tell which edition is prepared again");
            }
            return ModuleBridge.openPreparer(this).run(game, file.getFd(), jobs, new PhonePreparer.Listener() {
                private int legacyPercent;
                private int stage = PrepareStatus.STAGE_UNKNOWN;
                private long shownAt;
                private PrepareStatus.CompileMeasurement compile;

                private void publish(boolean immediately) {
                    long now = SystemClock.elapsedRealtime();
                    // Keep the actual service elapsed time fresh even during
                    // a long single C unit. Phase changes/first denominator
                    // are immediate; ordinary updates at most once a second.
                    if (immediately || now - shownAt >= 1000) {
                        shownAt = now;
                        show(legacyPercent, stage, compile);
                    }
                }

                @Override
                public boolean onProgress(int step, int done) {
                    int actual = PrepareStatus.validStage(step) ? step : PrepareStatus.STAGE_UNKNOWN;
                    boolean changed = actual != stage;
                    if (changed || actual != PrepareStatus.STAGE_COMPILE) compile = null;
                    stage = actual;
                    // Legacy percentage remains only for old status readers.
                    legacyPercent = Math.max(legacyPercent, Math.min(99, percent(step, done)));
                    publish(changed);
                    return true;
                }

                @Override
                public boolean onCompileProgress(int attempt, int completed, int total, int reused,
                                                 long sourceBytesDone, long sourceBytesTotal, boolean cacheVerified) {
                    PrepareStatus.CompileMeasurement actual = PrepareStatus.CompileMeasurement.checked(
                            attempt, completed, total, reused, sourceBytesDone, sourceBytesTotal, cacheVerified);
                    if (actual == null) return true;
                    // New native callbacks report COMPILE even for the retry
                    // attempt; never interpret an old weighted LINK estimate.
                    if (stage != PrepareStatus.STAGE_COMPILE) compile = null;
                    if (!actual.follows(compile)) return true;
                    boolean changed = stage != PrepareStatus.STAGE_COMPILE || compile == null
                            || actual.attempt != compile.attempt;
                    boolean finishedUnits = actual.completed == actual.total
                            && (compile == null || compile.completed != compile.total);
                    stage = PrepareStatus.STAGE_COMPILE;
                    compile = actual;
                    publish(changed || finishedUnits);
                    return true;
                }
            });
        } catch (Throwable t) {
            Log.e(TAG, "The preparation of " + game + " failed", t);
            return new PhonePreparer.Result(PhonePreparer.FAILED, String.valueOf(t.getMessage()));
        }
    }

    /** Never after the end: the notification would stay when the process is gone. */
    private synchronized void show(int percent, int stage, PrepareStatus.CompileMeasurement compile) {
        if (ended) return;
        try {
            if (status != null) status.progress(percent, stage, compile, SystemClock.elapsedRealtime() - startedAt);
        } catch (java.io.IOException e) {
            Log.e(TAG, "Cannot update preparation progress", e);
        }
        notifications.notify(NOTIFICATION, working(stage, compile));
    }

    private synchronized void end(PhonePreparer.Result result) {
        if (ended) return;
        ended = true;
        Log.i(TAG, "Preparation ended: " + result.code + " " + result.message);
        boolean terminalRecorded = false;
        if (status != null) {
            long amount = 0;
            if (result.code == PhonePreparer.DONE) {
                amount = Math.max(1, (SystemClock.elapsedRealtime() - startedAt + 30000) / 60000);
            } else if (result.code == PhonePreparer.NO_ROOM) {
                try { amount = Long.parseLong(result.message); } catch (NumberFormatException ignored) {}
            }
            try {
                status.finish(result.code, amount, Math.max(0, SystemClock.elapsedRealtime() - startedAt));
                terminalRecorded = true;
            } catch (java.io.IOException | RuntimeException e) {
                Log.e(TAG, "Cannot record preparation result", e);
            } finally {
                try { status.close(); } catch (java.io.IOException e) { Log.e(TAG, "Cannot close preparation status", e); }
                status = null;
            }
        }
        if (awake != null && awake.isHeld()) awake.release();
        stopForeground(true);
        notifications.cancel(NOTIFICATION);
        String said = null;
        if (result.code == PhonePreparer.DONE) {
            // Even verified native output cannot be installed by the launcher
            // until the terminal record exists. On a failed write (e.g. low
            // storage), retain the generated result and describe interruption.
            said = PrepareStatus.canAnnounceReady(result.code, terminalRecorded)
                    ? getString(R.string.prepare_complete, Math.max(1, (SystemClock.elapsedRealtime() - startedAt + 30000) / 60000))
                    : getString(R.string.prepare_interrupted);
        } else if (result.code == PhonePreparer.UNKNOWN_CARTRIDGE) {
            said = getString(R.string.prepare_unknown_cartridge);
        } else if (result.code == PhonePreparer.NO_ROOM) {
            said = getString(R.string.prepare_no_room, result.message);
        } else if (result.code == PhonePreparer.WRONG_KIT) {
            said = getString(R.string.prepare_wrong_kit);
        } else if (result.code == PhonePreparer.LOCAL_FILE_REQUIRED) {
            said = getString(R.string.prepare_local_file_required);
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

    /** The notification and legacy host show actual phase/units, never the
     * historical weighted whole-job estimate or a guessed ETA. */
    static String progressLabel(Context context, int stage, PrepareStatus.CompileMeasurement compile) {
        switch (stage) {
            case PrepareStatus.STAGE_READ: return context.getString(R.string.prepare_phase_read);
            case PrepareStatus.STAGE_TRANSLATE: return context.getString(R.string.prepare_phase_translate);
            case PrepareStatus.STAGE_COMPILE:
                if (compile == null) return context.getString(R.string.prepare_phase_compile);
                return context.getString(compile.attempt > 1 ? R.string.prepare_phase_compile_retry_units
                        : R.string.prepare_phase_compile_units, compile.completed, compile.total);
            case PrepareStatus.STAGE_LINK: return context.getString(R.string.prepare_phase_link);
            case PrepareStatus.STAGE_FINISH: return context.getString(R.string.prepare_phase_finish);
            default: return context.getString(R.string.prepare_working);
        }
    }

    private Notification working(int stage, PrepareStatus.CompileMeasurement compile) {
        Intent stop = new Intent(this, PrepareService.class).setAction(ACTION_STOP);
        PendingIntent onStop = PendingIntent.getService(this, 1, stop,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        // Only a measured unfinished compilation stage gets a determinate
        // bar. At all units ready, linking/verification still have to happen.
        String said = progressLabel(this, stage, compile);
        if (batteryLow(this)) said += "\n" + getString(R.string.prepare_battery_low);
        boolean measured = stage == PrepareStatus.STAGE_COMPILE && compile != null && compile.completed < compile.total;
        return base(said).setStyle(new Notification.BigTextStyle().bigText(said)).setOngoing(true).setOnlyAlertOnce(true)
                .setProgress(measured ? compile.total : 0, measured ? compile.completed : 0, !measured)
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
