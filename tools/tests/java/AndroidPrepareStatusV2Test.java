package io.github.nassct.ierecomp;

import java.io.BufferedReader;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.TimeUnit;

/** Exact source-only compile status, compatibility, and real process lease. */
public final class AndroidPrepareStatusV2Test {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }
    private static PrepareStatus.CompileMeasurement m(int attempt, int done, int total, int reused,
                                                        long bytes, long all, boolean verified) {
        return PrepareStatus.CompileMeasurement.checked(attempt, done, total, reused, bytes, all, verified);
    }
    private static void v1(File root, int code, int percent, long amount) throws Exception {
        try (DataOutputStream out = new DataOutputStream(new FileOutputStream(new File(root, "preparation.status")))) {
            out.writeInt(1); out.writeInt(code); out.writeInt(percent); out.writeLong(amount);
        }
    }
    private static void malformedV2(File root) throws Exception {
        try (DataOutputStream out = new DataOutputStream(new FileOutputStream(new File(root, "preparation.status")))) {
            out.writeInt(2); out.writeInt(PrepareStatus.RUNNING); out.writeInt(10); out.writeLong(0);
            out.writeInt(PrepareStatus.STAGE_COMPILE); out.writeLong(10); out.writeByte(1);
            out.writeInt(1); out.writeInt(7); out.writeInt(3); out.writeInt(0); // impossible done > total
            out.writeLong(3); out.writeLong(10); out.writeByte(1);
        }
    }
    public static void main(String[] args) throws Exception {
        File root = new File(args[0]);
        PrepareStatus state = new PrepareStatus(root);
        if (args.length == 2) {
            try (PrepareStatus.Session session = state.begin()) {
                session.progress(50, PrepareStatus.STAGE_COMPILE, m(1, 2, 4, 1, 300, 800, false), 1234);
                System.out.println("live");
                System.out.flush();
                System.in.read();
            }
            return;
        }

        PhonePreparer.Listener legacy = (step, done) -> true;
        check(legacy.onCompileProgress(1, 0, 3, 0, 0, 10, true), "old listener remains functional");
        check(m(1, 3, 2, 0, 10, 10, true) == null, "reject count exceeds total");
        check(m(1, 1, 2, 2, 10, 20, true) == null, "reject reuse exceeds complete");
        check(m(1, 2, 2, 0, 19, 20, true) == null, "reject inconsistent final bytes");
        check(m(1, 0, 2, 0, 1, 20, true) == null, "reject bytes without units");
        check(m(1, 1, 2, 0, 0, 0, false) != null, "zero-byte units still counted");

        try (PrepareStatus.Session session = state.begin()) {
            v1(root, PrepareStatus.RUNNING, 35, 0);
            PrepareStatus.Snapshot old = state.read();
            check(old.active && old.code == PrepareStatus.RUNNING && old.percent == 35, "V1 still readable");
            check(old.stage == PrepareStatus.STAGE_UNKNOWN && old.compile == null && old.elapsedMs == -1, "V1 has no invented detail");

            session.progress(3, PrepareStatus.STAGE_READ, null, 100);
            PrepareStatus.Snapshot read = state.read();
            check(read.active && read.stage == PrepareStatus.STAGE_READ && read.compile == null && read.elapsedMs == 100, "actual stage with old kit callbacks");
            session.progress(8, PrepareStatus.STAGE_COMPILE, null, 200);
            check(state.read().compile == null, "old kit has no denominator");
            session.progress(8, PrepareStatus.STAGE_COMPILE, m(1, 0, 10, 0, 0, 1000, true), 250);
            session.progress(45, PrepareStatus.STAGE_COMPILE, m(1, 3, 10, 2, 400, 1000, true), 1111);
            PrepareStatus.Snapshot compiling = state.read();
            check(compiling.compile != null && compiling.compile.completed == 3 && compiling.compile.total == 10
                    && compiling.compile.reused == 2 && compiling.compile.cacheVerified
                    && compiling.compile.sourceBytesDone == 400 && compiling.compile.sourceBytesTotal == 1000
                    && compiling.elapsedMs == 1111, "exact live counters");
            session.progress(5, PrepareStatus.STAGE_COMPILE, m(1, 2, 10, 1, 200, 1000, true), 999);
            session.progress(46, PrepareStatus.STAGE_COMPILE, m(1, 4, 11, 2, 500, 1000, true), 1200);
            check(state.read().compile.completed == 3 && state.read().compile.total == 10
                    && state.read().elapsedMs == 1200 && state.read().percent == 46, "stale/changed denominator rejected");
            session.progress(90, PrepareStatus.STAGE_COMPILE, m(1, 10, 10, 5, 1000, 1000, true), 5000);
            session.progress(95, PrepareStatus.STAGE_LINK, null, 5100);
            check(state.read().stage == PrepareStatus.STAGE_LINK && state.read().compile == null, "link never displays compile counters");
            session.progress(8, PrepareStatus.STAGE_COMPILE, m(2, 0, 10, 0, 0, 1000, true), 5200);
            check(state.read().stage == PrepareStatus.STAGE_COMPILE && state.read().compile.attempt == 2
                    && state.read().compile.completed == 0, "retry has separate denominator/start");
            session.progress(100, PrepareStatus.STAGE_COMPILE, m(2, 10, 10, 0, 1000, 1000, true), 9999);
            check(state.read().compile.completed == 10 && state.read().percent == 99
                    && state.read().code == PrepareStatus.RUNNING, "all objects is not preparation done");
            session.progress(97, PrepareStatus.STAGE_FINISH, null, 10100);
            check(state.read().stage == PrepareStatus.STAGE_FINISH && state.read().compile == null, "verification distinct");
            session.finish(PhonePreparer.DONE, 1, 10342);
        }
        PrepareStatus.Snapshot terminal = state.read();
        check(!terminal.active && terminal.code == PhonePreparer.DONE && terminal.amount == 1
                && terminal.elapsedMs == 10342 && terminal.compile == null && terminal.stage == PrepareStatus.STAGE_UNKNOWN
                && terminal.percent == 100, "terminal actual service time, no live metrics");

        // A compiler can finish while the status filesystem write fails.
        // Force FileOutputStream to fail without exhausting the host disk.
        boolean terminalRecorded = false;
        File blocked = new File(root, "preparation.status.part");
        try (PrepareStatus.Session session = state.begin()) {
            check(blocked.mkdir(), "synthetic status write obstruction");
            try {
                session.finish(PhonePreparer.DONE, 1, 2000);
                terminalRecorded = true;
            } catch (IOException expected) { /* ENOSPC has the same write-failure path */ }
            check(!PrepareStatus.canAnnounceReady(PhonePreparer.DONE, terminalRecorded), "no ready notice after failed record write");
            check(state.read().code == PrepareStatus.RUNNING, "failed terminal write cannot publish DONE");
        } finally { check(blocked.delete(), "remove only synthetic obstruction"); }
        check(state.read().interrupted(), "record remains interrupted after lease closes");
        try (PrepareStatus.Session session = state.begin()) {
            session.finish(PhonePreparer.DONE, 1, 2100);
            terminalRecorded = true;
        }
        check(PrepareStatus.canAnnounceReady(PhonePreparer.DONE, terminalRecorded), "ready notice when terminal record exists");
        check(!PrepareStatus.canAnnounceReady(PhonePreparer.FAILED, true), "failure is never announced ready");
        check(state.read().code == PhonePreparer.DONE, "successful explicit retry publishes terminal");

        v1(root, PhonePreparer.DONE, 100, 4);
        check(state.read().code == PhonePreparer.DONE && state.read().elapsedMs == -1
                && state.read().compile == null && state.read().stage == PrepareStatus.STAGE_UNKNOWN, "V1 terminal fallback");
        try (PrepareStatus.Session session = state.begin()) {
            session.progress(1);
            malformedV2(root);
            PrepareStatus.Snapshot invalid = state.read();
            check(invalid.active && invalid.code == PrepareStatus.IDLE && invalid.compile == null
                    && invalid.stage == PrepareStatus.STAGE_UNKNOWN, "malformed detail never claimed while lease stays authoritative");
        }

        Process child = new ProcessBuilder(new File(System.getProperty("java.home"), "bin/java").getPath(),
                "-Xmx64m", "-cp", System.getProperty("java.class.path"), AndroidPrepareStatusV2Test.class.getName(),
                root.getPath(), "live").start();
        try {
            BufferedReader line = new BufferedReader(new InputStreamReader(child.getInputStream(), StandardCharsets.UTF_8));
            check("live".equals(line.readLine()), "other process reports live");
            PrepareStatus.Snapshot live = state.read();
            check(live.active && live.compile != null && live.compile.completed == 2
                    && live.compile.reused == 1 && !live.compile.cacheVerified && live.elapsedMs == 1234, "reconnected reader sees actual IE3-labelled metric");
            child.destroyForcibly();
            check(child.waitFor(10, TimeUnit.SECONDS), "compiler killed");
            PrepareStatus.Snapshot stopped = state.read();
            // Windows gives back the lock of an ended process a little later.
            for (int i = 0; stopped.active && i < 100; i++) {
                Thread.sleep(50);
                stopped = state.read();
            }
            check(stopped.interrupted() && stopped.stage == PrepareStatus.STAGE_UNKNOWN && stopped.compile == null
                    && stopped.elapsedMs == 1234, "interrupted snapshot has no live measurement");
        } finally { if (child.isAlive()) child.destroyForcibly(); }
        System.out.println("ok");
    }
}
