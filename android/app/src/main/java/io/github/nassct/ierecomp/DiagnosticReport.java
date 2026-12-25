package io.github.nassct.ierecomp;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.os.Build;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;

/**
 * The text file a player exports when a game does not start or closes by itself: the phone and the
 * app, how the last game processes ended, what the app wrote to Android's log and the game's own
 * last sessions. Nothing is sent: the player chooses where the file goes and may read it first.
 */
final class DiagnosticReport {
    private static final int MAX_LOG_BYTES = 256 * 1024;
    private static final int MAX_TRACE_BYTES = 4 * 1024 * 1024;
    private static final int MAX_SESSIONS = 2;
    private static final int MAX_EXITS = 3;

    private DiagnosticReport() {}

    static String fileName(String moduleId) {
        return "ie-recomp-" + moduleId + "-log.txt";
    }

    static void write(Context context, ModuleManifest manifest, File dataDir, OutputStream out) throws IOException {
        StringBuilder head = new StringBuilder();
        head.append("IE Recomp ").append(BuildConfig.ENGINE_VERSION).append('\n');
        head.append("Module ").append(manifest.moduleId).append(' ').append(manifest.gameCode)
                .append(", engine ").append(manifest.engineVersion).append('\n');
        head.append("Phone: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL).append('\n');
        head.append("Android ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT)
                .append("), ").append(Arrays.toString(Build.SUPPORTED_ABIS)).append('\n');
        text(out, head.toString());
        if (Build.VERSION.SDK_INT >= 30) writeExits(context, out);
        text(out, "\n=== Android log of the app ===\n");
        writeLogcat(out);
        writeSessions(dataDir, out);
        out.flush();
    }

    /** Android's own account of how the app's last processes ended, with the crash trace it kept. */
    private static void writeExits(Context context, OutputStream out) throws IOException {
        ActivityManager manager = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        if (manager == null) return;
        List<ApplicationExitInfo> exits = manager.getHistoricalProcessExitReasons(null, 0, MAX_EXITS);
        for (ApplicationExitInfo exit : exits) {
            text(out, "\n=== End of a process ===\n" + exit + "\n");
            // A native crash is kept as a binary tombstone (Android 12+): its readable strings
            // (the signal, the libraries and functions of the stack) are what is wanted here.
            try (InputStream trace = exit.getTraceInputStream()) {
                if (trace != null) text(out, printable(readEnd(trace, MAX_TRACE_BYTES)));
            } catch (IOException ex) {
                text(out, "(trace not readable: " + ex.getMessage() + ")\n");
            }
        }
    }

    private static void writeLogcat(OutputStream out) throws IOException {
        // Android only gives an app its own lines, the ":game" process included.
        Process process = null;
        try {
            process = new ProcessBuilder("logcat", "-d", "-v", "threadtime", "-t", "2000")
                    .redirectErrorStream(true).start();
            out.write(readEnd(process.getInputStream(), MAX_LOG_BYTES));
        } catch (IOException ex) {
            text(out, "(not readable: " + ex.getMessage() + ")\n");
        } finally {
            if (process != null) process.destroy();
        }
    }

    private static void writeSessions(File dataDir, OutputStream out) throws IOException {
        File[] sessions = new File(dataDir, "logs/sessions").listFiles();
        if (sessions == null) return;
        List<File> newest = Arrays.asList(sessions);
        Collections.sort(newest, new Comparator<File>() {
            @Override
            public int compare(File a, File b) {
                return b.getName().compareTo(a.getName()); // named by date and time
            }
        });
        for (File session : newest.subList(0, Math.min(MAX_SESSIONS, newest.size()))) {
            text(out, "\n=== " + session.getName() + " ===\n");
            out.write(tail(session));
        }
    }

    private static byte[] tail(File file) throws IOException {
        try (RandomAccessFile in = new RandomAccessFile(file, "r")) {
            byte[] bytes = new byte[(int) Math.min(MAX_LOG_BYTES, in.length())];
            in.seek(in.length() - bytes.length);
            in.readFully(bytes);
            return bytes;
        }
    }

    /** Reads to the end and keeps the last {@code limit} bytes: the newest lines are the wanted ones. */
    static byte[] readEnd(InputStream in, int limit) throws IOException {
        byte[] ring = new byte[limit];
        byte[] buffer = new byte[8192];
        long total = 0;
        int n;
        while ((n = in.read(buffer)) > 0) {
            for (int i = 0; i < n; i++) ring[(int) (total++ % limit)] = buffer[i];
        }
        if (total <= limit) return Arrays.copyOf(ring, (int) total);
        int start = (int) (total % limit);
        byte[] out = new byte[limit];
        System.arraycopy(ring, start, out, 0, limit - start);
        System.arraycopy(ring, 0, out, limit - start, start);
        return out;
    }

    /** The runs of at least four printable characters, one per line (what "strings" shows). */
    static String printable(byte[] bytes) {
        StringBuilder all = new StringBuilder();
        StringBuilder run = new StringBuilder();
        for (byte b : bytes) {
            if (b >= 0x20 && b < 0x7F || b == '\t') {
                run.append((char) b);
                continue;
            }
            if (run.length() >= 4) all.append(run).append('\n');
            run.setLength(0);
        }
        if (run.length() >= 4) all.append(run).append('\n');
        return all.toString();
    }

    private static void text(OutputStream out, String s) throws IOException {
        out.write(s.getBytes(StandardCharsets.UTF_8));
    }
}
