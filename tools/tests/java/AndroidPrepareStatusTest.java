package io.github.nassct.ierecomp;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.TimeUnit;

/** An actual second JVM stands in for Android's separate compiler process. */
public final class AndroidPrepareStatusTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static Process start(File root, int done) throws Exception {
        return new ProcessBuilder(new File(System.getProperty("java.home"), "bin/java").getPath(),
                "-cp", System.getProperty("java.class.path"),
                AndroidPrepareStatusTest.class.getName(), root.getPath(), Integer.toString(done))
                .redirectErrorStream(true).start();
    }

    public static void main(String[] args) throws Exception {
        File root = new File(args[0]);
        PrepareStatus state = new PrepareStatus(root);
        if (args.length == 2 && args[1].equals("-1")) {
            try (GameSession playing = GameSession.acquire(root)) {
                check(playing != null, "game starts");
                System.out.println("playing");
                System.out.flush();
                System.in.read();
            }
            return;
        }
        if (args.length == 2) {
            try (PrepareStatus.Session running = state.begin()) {
                running.progress(Integer.parseInt(args[1]));
                running.progress(1); // a late progress record must not jump backwards
                System.out.println("running");
                System.out.flush();
                if (System.in.read() == 'd') running.finish(PhonePreparer.DONE, 4);
                else running.finish(PhonePreparer.STOPPED, 0);
            }
            return;
        }

        String release = "https://github.com/NassCT/ie-recomp-engine/releases/download/android-v1/preparation.iekit";
        check(KitDownload.validRelease(release), "official release");
        check(!KitDownload.validRelease(release + "?other=1"), "no arbitrary query");
        check(!KitDownload.validRelease(release.replace("NassCT", "other")), "only project releases");
        check(!KitDownload.allowedRedirect(new java.net.URL("http://release-assets.githubusercontent.com/file")), "HTTPS only");
        check(!KitDownload.allowedRedirect(new java.net.URL("https://release-assets.githubusercontent.com.example.org/file")), "exact redirect host");
        check(KitDownload.allowedRedirect(new java.net.URL("https://release-assets.githubusercontent.com/file?temporary=1")), "official CDN");
        try (KitDownload.BoundedStream stream = new KitDownload.BoundedStream(
                new java.io.ByteArrayInputStream(new byte[8]), 4, 8, (received, total) -> {})) {
            byte[] b = new byte[4];
            check(stream.read(b) == 4, "bounded read");
            try {
                stream.read();
                throw new AssertionError("size limit not enforced");
            } catch (java.io.IOException expected) {}
        }

        check(PrepareStatus.batteryLow(20, 100, 0) && PrepareStatus.batteryLow(40, 200, 0), "low battery");
        check(!PrepareStatus.batteryLow(21, 100, 0), "enough battery");
        check(!PrepareStatus.batteryLow(5, 100, 1), "low but plugged in");
        check(!PrepareStatus.batteryLow(-1, -1, 0) && !PrepareStatus.batteryLow(5, 0, 0), "unknown battery");
        check(state.read().code == PrepareStatus.IDLE && !state.read().active, "initial idle");
        Process first = start(root, 35);
        try {
            BufferedReader line = new BufferedReader(new InputStreamReader(first.getInputStream(), StandardCharsets.UTF_8));
            check("running".equals(line.readLine()), "compiler starts");
            PrepareStatus.Snapshot s = state.read();
            check(s.active && s.percent == 35 && s.code == PrepareStatus.RUNNING, "live progress");
            first.destroyForcibly();
            check(first.waitFor(10, TimeUnit.SECONDS), "compiler killed");
            s = state.read();
            // Windows gives back the lock of an ended process a little later.
            for (int i = 0; s.active && i < 100; i++) {
                Thread.sleep(50);
                s = state.read();
            }
            check(s.interrupted() && s.percent == 35, "interruption retained after process death");
        } finally {
            if (first.isAlive()) first.destroyForcibly();
        }

        Process second = start(root, 72);
        try {
            BufferedReader line = new BufferedReader(new InputStreamReader(second.getInputStream(), StandardCharsets.UTF_8));
            check("running".equals(line.readLine()), "compiler resumes");
            PrepareStatus.Snapshot s = state.read();
            check(s.active && s.percent == 72, "live resumed progress");
            second.getOutputStream().write('d');
            second.getOutputStream().flush();
            check(second.waitFor(10, TimeUnit.SECONDS) && second.exitValue() == 0, "compiler finishes");
            s = state.read();
            check(!s.active && s.code == PhonePreparer.DONE && s.percent == 100 && s.amount == 4, "persisted result");
        } finally {
            if (second.isAlive()) second.destroyForcibly();
        }

        Process third = start(root, 12);
        try {
            BufferedReader line = new BufferedReader(new InputStreamReader(third.getInputStream(), StandardCharsets.UTF_8));
            check("running".equals(line.readLine()), "second game starts");
            third.getOutputStream().write('s');
            third.getOutputStream().flush();
            check(third.waitFor(10, TimeUnit.SECONDS) && third.exitValue() == 0, "stop");
            check(state.read().interrupted() && state.read().code == PhonePreparer.STOPPED, "stop is persisted");
        } finally {
            if (third.isAlive()) third.destroyForcibly();
        }
        try (PrepareStatus.Session session = state.begin()) {
            session.finish(PhonePreparer.LOCAL_FILE_REQUIRED, 0);
        }
        check(state.read().code == PhonePreparer.LOCAL_FILE_REQUIRED && !state.read().active,
                "local cartridge result survives the compiler process ending");
        check(!GameSession.running(root), "initial game idle");
        Process game = start(root, -1);
        try {
            BufferedReader line = new BufferedReader(new InputStreamReader(game.getInputStream(), StandardCharsets.UTF_8));
            check("playing".equals(line.readLine()), "game activity starts");
            check(GameSession.running(root), "game process owns lease");
            check(GameSession.acquire(root) == null, "second game refused");
            game.destroyForcibly();
            check(game.waitFor(10, TimeUnit.SECONDS), "game process killed");
            for (int i = 0; GameSession.running(root) && i < 100; i++) Thread.sleep(50);  // Windows, as above
            check(!GameSession.running(root), "game lease released after process death");
        } finally {
            if (game.isAlive()) game.destroyForcibly();
        }
        System.out.println("ok");
    }
}
