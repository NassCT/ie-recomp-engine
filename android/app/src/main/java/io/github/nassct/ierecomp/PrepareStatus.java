package io.github.nassct.ierecomp;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.channels.FileLock;
import java.nio.channels.OverlappingFileLockException;

/**
 * The preparation screen and compiler are in different processes. Keep a
 * bounded atomic status record beside the work, without cartridge paths or
 * native error text. V2 stores the actual native phase, optional measured
 * compilation units, and service elapsed time; V1 is still readable.
 * The same record rename and process lease remain the source of truth.
 */
public final class PrepareStatus {
    public static final int IDLE = -2;
    public static final int RUNNING = -1;
    public static final int STAGE_UNKNOWN = -1;
    public static final int STAGE_READ = 0;
    public static final int STAGE_TRANSLATE = 1;
    public static final int STAGE_COMPILE = 2;
    public static final int STAGE_LINK = 3;
    public static final int STAGE_FINISH = 4;
    private static final int VERSION = 2;

    private final File record;
    private final File lock;
    private final File pending;

    public PrepareStatus(File filesRoot) {
        record = new File(filesRoot, "preparation.status");
        lock = new File(filesRoot, "preparation.lock");
        pending = new File(filesRoot, "preparation.status.part");
    }

    /** Source-unit lengths, never compiler I/O, elapsed time or overall progress. */
    public static final class CompileMeasurement {
        public final int attempt, completed, total, reused;
        public final long sourceBytesDone, sourceBytesTotal;
        /** True only when the compiler validates each reused object fully. */
        public final boolean cacheVerified;

        private CompileMeasurement(int attempt, int completed, int total, int reused,
                                   long sourceBytesDone, long sourceBytesTotal, boolean cacheVerified) {
            this.attempt = attempt;
            this.completed = completed;
            this.total = total;
            this.reused = reused;
            this.sourceBytesDone = sourceBytesDone;
            this.sourceBytesTotal = sourceBytesTotal;
            this.cacheVerified = cacheVerified;
        }

        /** Invalid/unavailable denominator must not turn into progress. */
        public static CompileMeasurement checked(int attempt, int completed, int total, int reused,
                                                 long sourceBytesDone, long sourceBytesTotal,
                                                 boolean cacheVerified) {
            if (attempt < 1 || attempt > 2 || total <= 0 || completed < 0 || completed > total
                    || reused < 0 || reused > completed || sourceBytesDone < 0
                    || sourceBytesTotal < 0 || sourceBytesDone > sourceBytesTotal
                    || (completed == 0 && sourceBytesDone != 0)
                    || (completed == total && sourceBytesDone != sourceBytesTotal)) return null;
            return new CompileMeasurement(attempt, completed, total, reused, sourceBytesDone, sourceBytesTotal, cacheVerified);
        }

        public boolean same(CompileMeasurement old) {
            return old != null && attempt == old.attempt && completed == old.completed && total == old.total
                    && reused == old.reused && sourceBytesDone == old.sourceBytesDone
                    && sourceBytesTotal == old.sourceBytesTotal && cacheVerified == old.cacheVerified;
        }

        /** A new attempt has its own denominator; within one attempt all
         * completed counters and the denominator must be consistent. */
        public boolean follows(CompileMeasurement old) {
            if (old == null) return true;
            if (attempt > old.attempt) return attempt == old.attempt + 1;
            return attempt == old.attempt && total == old.total && sourceBytesTotal == old.sourceBytesTotal
                    && cacheVerified == old.cacheVerified && completed >= old.completed
                    && reused >= old.reused && sourceBytesDone >= old.sourceBytesDone
                    && reused - old.reused <= completed - old.completed
                    && (completed != old.completed || sourceBytesDone == old.sourceBytesDone);
        }
    }

    public static final class Snapshot {
        public final int code;
        /** Legacy weighted estimate: kept for compatibility, not a measured UI percentage. */
        public final int percent;
        /** Minutes for DONE, MiB needed for NO_ROOM; zero for other results. */
        public final long amount;
        public final boolean active;
        /** Actual native callback phase; unknown for a V1 record. */
        public final int stage;
        /** Present only during a live measured compilation. */
        public final CompileMeasurement compile;
        /** Actual service elapsed millis at the last record; -1 if unavailable. */
        public final long elapsedMs;

        Snapshot(int code, int percent, long amount, boolean active, int stage,
                 CompileMeasurement compile, long elapsedMs) {
            this.code = code;
            this.percent = percent;
            this.amount = amount;
            this.active = active;
            this.stage = stage;
            this.compile = compile;
            this.elapsedMs = elapsedMs;
        }

        public boolean interrupted() {
            return !active && (code == RUNNING || code == PhonePreparer.STOPPED);
        }
    }

    /** Native completion alone is not actionable: the launcher commits only
     * after the terminal record was successfully written and atomically renamed. */
    public static boolean canAnnounceReady(int code, boolean terminalRecorded) {
        return code == PhonePreparer.DONE && terminalRecorded;
    }

    public static boolean validStage(int stage) {
        return stage >= STAGE_READ && stage <= STAGE_FINISH;
    }

    public Snapshot read() {
        int code = IDLE, percent = 0, stage = STAGE_UNKNOWN;
        long amount = 0, elapsedMs = -1;
        CompileMeasurement compile = null;
        if (record.isFile()) {
            try (DataInputStream in = new DataInputStream(new FileInputStream(record))) {
                int version = in.readInt();
                int savedCode = in.readInt();
                int savedPercent = in.readInt();
                long savedAmount = in.readLong();
                int savedStage = STAGE_UNKNOWN;
                long savedElapsed = -1;
                CompileMeasurement savedCompile = null;
                boolean valid = version == 1 || version == VERSION;
                if (version == VERSION) {
                    savedStage = in.readInt();
                    savedElapsed = in.readLong();
                    int hasCompile = in.readUnsignedByte();
                    valid &= (savedStage == STAGE_UNKNOWN || validStage(savedStage))
                            && savedElapsed >= -1 && (hasCompile == 0 || hasCompile == 1);
                    if (hasCompile == 1) {
                        int attempt = in.readInt(), completed = in.readInt(), total = in.readInt(), reused = in.readInt();
                        long bytesDone = in.readLong(), bytesTotal = in.readLong();
                        int verified = in.readUnsignedByte();
                        savedCompile = CompileMeasurement.checked(attempt, completed, total, reused, bytesDone, bytesTotal, verified == 1);
                        valid &= (verified == 0 || verified == 1) && savedCompile != null
                                && savedStage == STAGE_COMPILE && savedCode == RUNNING;
                    }
                    valid &= savedCode == RUNNING || savedStage == STAGE_UNKNOWN;
                }
                if (valid && savedCode >= RUNNING && savedCode <= PhonePreparer.LOCAL_FILE_REQUIRED
                        && savedPercent >= 0 && savedPercent <= 100 && savedAmount >= 0 && in.read() == -1) {
                    code = savedCode;
                    percent = savedPercent;
                    amount = savedAmount;
                    stage = savedStage;
                    compile = savedCompile;
                    elapsedMs = savedElapsed;
                }
            } catch (IOException ignored) {
                // A missing/torn record is not proof of a live job.
            }
        }
        boolean active = isLocked();
        // An interrupted process or a stale terminal record cannot advertise
        // a live phase/denominator. The lease still distinguishes real work.
        if (!active || code != RUNNING) {
            stage = STAGE_UNKNOWN;
            compile = null;
        }
        if (active && code != RUNNING) elapsedMs = -1;
        return new Snapshot(code, percent, amount, active, stage, compile, elapsedMs);
    }

    private boolean isLocked() {
        try (RandomAccessFile file = new RandomAccessFile(lock, "rw")) {
            try (FileLock held = file.getChannel().tryLock()) {
                return held == null;
            } catch (OverlappingFileLockException e) {
                return true; // also works in a single-process test
            }
        } catch (IOException e) {
            return false;
        }
    }

    public Session begin() throws IOException {
        RandomAccessFile file = new RandomAccessFile(lock, "rw");
        try {
            FileLock held = file.getChannel().lock();
            Session out = new Session(file, held);
            out.progress(0);
            return out;
        } catch (IOException | RuntimeException e) {
            file.close();
            throw e;
        }
    }

    private void write(int code, int percent, long amount, int stage, CompileMeasurement compile,
                       long elapsedMs) throws IOException {
        try (FileOutputStream out = new FileOutputStream(pending);
             DataOutputStream data = new DataOutputStream(out)) {
            data.writeInt(VERSION);
            data.writeInt(code);
            data.writeInt(percent);
            data.writeLong(amount);
            data.writeInt(stage);
            data.writeLong(elapsedMs);
            data.writeByte(compile == null ? 0 : 1);
            if (compile != null) {
                data.writeInt(compile.attempt);
                data.writeInt(compile.completed);
                data.writeInt(compile.total);
                data.writeInt(compile.reused);
                data.writeLong(compile.sourceBytesDone);
                data.writeLong(compile.sourceBytesTotal);
                data.writeByte(compile.cacheVerified ? 1 : 0);
            }
            data.flush();
            out.getFD().sync();
        }
        // Keep the exact same atomic record path/rename for the launcher's
        // replacement approval inode check. No second status file.
        if (!ModuleManifest.replaceFile(pending, record)) throw new IOException("Cannot update the preparation status");
    }

    public final class Session implements AutoCloseable {
        private final RandomAccessFile file;
        private final FileLock held;
        private int percent;
        private int stage = STAGE_UNKNOWN;
        private CompileMeasurement compile;
        private long elapsedMs = -1;
        private boolean finished;

        Session(RandomAccessFile file, FileLock held) {
            this.file = file;
            this.held = held;
        }

        /** Compatibility path for callers without an exact native phase. */
        public synchronized void progress(int value) throws IOException {
            progress(value, STAGE_UNKNOWN, null, -1);
        }

        public synchronized void progress(int value, int phase, CompileMeasurement measured,
                                          long elapsed) throws IOException {
            if (finished) return;
            // Keep the legacy estimate monotone and below terminal 100.
            percent = Math.max(percent, Math.min(99, Math.max(0, value)));
            int actual = validStage(phase) ? phase : STAGE_UNKNOWN;
            if (actual != STAGE_COMPILE || stage != STAGE_COMPILE) compile = null;
            if (actual == STAGE_COMPILE && measured != null && measured.follows(compile)) compile = measured;
            stage = actual;
            if (elapsed >= 0) elapsedMs = Math.max(elapsedMs, elapsed);
            write(RUNNING, percent, 0, stage, compile, elapsedMs);
        }

        public synchronized void finish(int code, long amount) throws IOException {
            finish(code, amount, -1);
        }

        public synchronized void finish(int code, long amount, long elapsed) throws IOException {
            if (finished) return;
            if (elapsed >= 0) elapsedMs = Math.max(elapsedMs, elapsed);
            write(code, code == PhonePreparer.DONE ? 100 : percent, Math.max(0, amount),
                    STAGE_UNKNOWN, null, elapsedMs);
            finished = true;
        }

        @Override
        public void close() throws IOException {
            try {
                held.release();
            } finally {
                file.close();
            }
        }
    }

    private static final int LOW_BATTERY = 20;

    /** Unknown is not low. */
    static boolean batteryLow(int level, int scale, int plugged) {
        return level >= 0 && scale > 0 && plugged == 0 && level * 100L <= (long) LOW_BATTERY * scale;
    }
}
