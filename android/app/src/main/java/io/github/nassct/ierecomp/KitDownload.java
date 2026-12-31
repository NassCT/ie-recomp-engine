package io.github.nassct.ierecomp;

import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.URL;
import java.util.regex.Pattern;
import javax.net.ssl.HttpsURLConnection;

/**
 * Downloads only the preparation kit configured when the app was built. The app supplies no
 * player data, credentials or cartridge to the server. PrepareKit still verifies the SHA-256 of
 * the complete archive before any downloaded code can be loaded.
 */
public final class KitDownload {
    private static final Pattern RELEASE = Pattern.compile(
            "https://github\\.com/NassCT/(?:ie-recomp-engine|ie-recomp)/releases/download/[A-Za-z0-9._-]+/[A-Za-z0-9._-]+\\.iekit");
    private static final long MAX_BYTES = 512L << 20;
    private static final int TIMEOUT = 20000;
    private static final int MAX_REDIRECTS = 5;

    private KitDownload() {}

    public interface Progress {
        void received(long bytes, long total);
    }

    /** The release link is compiled into the app, never accepted from a file, QR code or text field. */
    public static boolean validRelease(String url) {
        return url != null && RELEASE.matcher(url).matches();
    }

    static boolean allowedRedirect(URL url) {
        if (!"https".equals(url.getProtocol()) || url.getUserInfo() != null
                || url.getRef() != null || (url.getPort() != -1 && url.getPort() != 443)) return false;
        String host = url.getHost();
        return validRelease(url.toExternalForm()) || "release-assets.githubusercontent.com".equals(host)
                || "objects.githubusercontent.com".equals(host) || "github-releases.githubusercontent.com".equals(host);
    }

    public static void install(String release, PrepareKit kit, Progress progress) throws IOException {
        if (!validRelease(release)) throw new IOException("No permitted preparation kit release");
        URL url = new URL(release);
        for (int redirects = 0; redirects <= MAX_REDIRECTS; redirects++) {
            HttpsURLConnection connection = (HttpsURLConnection) url.openConnection();
            connection.setInstanceFollowRedirects(false);
            connection.setConnectTimeout(TIMEOUT);
            connection.setReadTimeout(TIMEOUT);
            connection.setRequestProperty("Accept-Encoding", "identity");
            try {
                int code = connection.getResponseCode();
                if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                    String destination = connection.getHeaderField("Location");
                    if (destination == null) throw new IOException("Missing kit redirect");
                    url = new URL(url, destination);
                    if (!allowedRedirect(url)) throw new IOException("Kit redirect refused");
                    continue;
                }
                if (code != 200) throw new IOException("Kit download unavailable");
                long total = connection.getContentLengthLong();
                if (total > MAX_BYTES) throw new IOException("Kit download exceeds size limit");
                try (BoundedStream stream = new BoundedStream(connection.getInputStream(), MAX_BYTES, total, progress)) {
                    kit.install(stream);
                }
                return;
            } finally {
                connection.disconnect();
            }
        }
        throw new IOException("Too many kit redirects");
    }

    /** Bound the compressed download as well as PrepareKit's existing unpacked limit. */
    static final class BoundedStream extends FilterInputStream {
        private final long limit;
        private final long total;
        private final Progress progress;
        private long bytes;
        private int lastPercent = -1;

        BoundedStream(InputStream in, long limit, long total, Progress progress) {
            super(in);
            this.limit = limit;
            this.total = total;
            this.progress = progress;
        }

        private void count(int n) throws IOException {
            if (n <= 0) return;
            bytes += n;
            if (bytes > limit) throw new IOException("Kit download exceeds size limit");
            if (total > 0) {
                int percent = (int) Math.min(100, bytes * 100 / total);
                if (percent != lastPercent) {
                    lastPercent = percent;
                    progress.received(bytes, total);
                }
            }
        }

        @Override public int read() throws IOException {
            int value = in.read();
            if (value >= 0) count(1);
            return value;
        }

        @Override public int read(byte[] b, int off, int len) throws IOException {
            int n = in.read(b, off, len);
            count(n);
            return n;
        }

        @Override public long skip(long n) throws IOException {
            byte[] buffer = new byte[8192];
            long done = 0;
            while (done < n) {
                int read = read(buffer, 0, (int) Math.min(buffer.length, n - done));
                if (read <= 0) break;
                done += read;
            }
            return done;
        }
    }
}
