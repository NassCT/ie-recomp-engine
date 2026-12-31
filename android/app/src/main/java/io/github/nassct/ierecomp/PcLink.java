package io.github.nassct.ierecomp;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.Proxy;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.security.cert.CertificateException;
import java.security.cert.X509Certificate;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import javax.net.ssl.HostnameVerifier;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSession;
import javax.net.ssl.SSLSocketFactory;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

/**
 * Receives game modules from the player's own PC over the local network (decision 0015). The
 * launcher shows a QR code holding its addresses, the SHA-256 of a certificate made for this
 * transfer and a one-time secret (launcher: {@code src-tauri/src/phone_send.rs}):
 *
 * <pre>IERECOMP:1:port:address[+address…]:certificate SHA-256:secret</pre>
 *
 * Only that certificate is accepted, whoever else answers on the network. Pure Java 8 (no Android
 * dependencies) for direct JVM unit testing.
 */
public final class PcLink {
    private static final Pattern CODE = Pattern.compile(
            "IERECOMP:1:(\\d{1,5}):([0-9.+]{7,80}):([0-9A-F]{64}):([0-9A-F]{32})");
    private static final Pattern IPV4 = Pattern.compile("(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})");
    private static final int CONNECT_MS = 4000;
    private static final int READ_MS = 20000;
    private static final int MAX_LIST_BYTES = 64 * 1024;

    /** The QR code is another one, or of a newer launcher. */
    public static final class BadCodeException extends IOException {
        private static final long serialVersionUID = 1L;

        BadCodeException() {
            super("Not a code of the IE Recomp launcher");
        }
    }

    /** No address of the code answers: another Wi-Fi, a firewall, or the code has expired. */
    public static final class UnreachableException extends IOException {
        private static final long serialVersionUID = 1L;

        UnreachableException(Throwable cause) {
            super("The PC does not answer", cause);
        }
    }

    /** The PC refuses this code: another phone used it. */
    public static final class RefusedException extends IOException {
        private static final long serialVersionUID = 1L;

        RefusedException() {
            super("The PC refused the code");
        }
    }

    /** The PC answered, then stopped: the Wi-Fi, the PC gone to sleep, the launcher closed. */
    public static final class LostException extends IOException {
        private static final long serialVersionUID = 1L;

        LostException(String what, Throwable cause) {
            super(what, cause);
        }
    }

    public static final class Item {
        public final String file;
        public final String title;
        public final long size;
        /** The version of the app this module is for. */
        public final String engineVersion;
        /** The key of the PC that made the module, or nothing. */
        public final String signer;
        public final String gameCode;

        Item(String file, String title, long size, String engineVersion, String signer, String gameCode) {
            this.file = file;
            this.title = title;
            this.size = size;
            this.engineVersion = engineVersion;
            this.signer = signer;
            this.gameCode = gameCode;
        }
    }

    public interface Progress {
        void at(long received, long size);
    }

    private final int port;
    private final List<String> addresses;
    private final String secret;
    private final SSLSocketFactory sockets;
    private String address; // the one that answered
    private volatile boolean cancelled;
    private volatile HttpURLConnection activeConnection;

    private PcLink(int port, List<String> addresses, String fingerprint, String secret) throws IOException {
        this.port = port;
        this.addresses = addresses;
        this.secret = secret;
        try {
            SSLContext tls = SSLContext.getInstance("TLS");
            tls.init(null, new TrustManager[]{new Pinned(fingerprint)}, new SecureRandom());
            this.sockets = tls.getSocketFactory();
        } catch (GeneralSecurityException ex) {
            throw new IOException(ex);
        }
    }

    public static PcLink parse(String code) throws IOException {
        Matcher m = CODE.matcher(code == null ? "" : code.trim());
        if (!m.matches()) throw new BadCodeException();
        int port = Integer.parseInt(m.group(1));
        List<String> addresses = new ArrayList<String>();
        for (String address : m.group(2).split("\\+")) {
            if (!isLocal(address)) throw new BadCodeException();
            addresses.add(address);
        }
        if (port < 1 || port > 65535 || addresses.isEmpty()) throw new BadCodeException();
        return new PcLink(port, addresses, m.group(3), m.group(4));
    }

    /** A home network's address: a code never sends the phone to the Internet. */
    static boolean isLocal(String address) {
        Matcher m = IPV4.matcher(address);
        if (!m.matches()) return false;
        int[] n = new int[4];
        for (int i = 0; i < 4; i++) {
            n[i] = Integer.parseInt(m.group(i + 1));
            if (n[i] > 255) return false;
        }
        return n[0] == 10 || n[0] == 127 || (n[0] == 172 && n[1] >= 16 && n[1] <= 31)
                || (n[0] == 192 && n[1] == 168) || (n[0] == 169 && n[1] == 254);
    }

    /** Interrupts the current TLS connect/read when the player cancels, without
     * waiting through every address or the full socket timeout. */
    public void cancel() {
        cancelled = true;
        HttpURLConnection active = activeConnection;
        if (active != null) active.disconnect();
    }

    private void checkCancelled() throws IOException {
        if (cancelled) throw new IOException("Transfer cancelled");
    }

    /** The modules the PC offers; finds which of its addresses answers. */
    public List<Item> list() throws IOException {
        IOException last = null;
        for (String candidate : addresses) {
            checkCancelled();
            HttpURLConnection answer;
            try {
                answer = open(candidate, "/modules");
            } catch (RefusedException ex) {
                throw ex;
            } catch (IOException ex) {
                checkCancelled();
                last = ex;
                continue;
            }
            address = candidate;
            try (InputStream in = answer.getInputStream()) {
                return parseList(new String(readAll(in), StandardCharsets.UTF_8));
            } catch (IOException ex) {
                throw lost(ex);
            } finally {
                answer.disconnect();
                if (activeConnection == answer) activeConnection = null;
            }
        }
        throw new UnreachableException(last);
    }

    /** One module, as the {@code .iemod} the player could have copied by hand; close it. */
    public InputStream download(Item item, final Progress progress) throws IOException {
        checkCancelled();
        if (address == null) throw new IllegalStateException("list() first");
        final HttpURLConnection answer;
        InputStream body;
        try {
            answer = open(address, "/modules/" + item.file);
            body = answer.getInputStream();
        } catch (RefusedException ex) {
            throw ex;
        } catch (IOException ex) {
            throw lost(ex);
        }
        final long size = answer.getContentLengthLong();
        return new java.io.FilterInputStream(body) {
            private long received;

            @Override
            public int read() throws IOException {
                byte[] one = new byte[1];
                return read(one, 0, 1) < 0 ? -1 : one[0] & 0xFF;
            }

            @Override
            public int read(byte[] buffer, int offset, int length) throws IOException {
                int n;
                try {
                    checkCancelled();
                    n = super.read(buffer, offset, length);
                } catch (IOException ex) {
                    throw lost(ex);
                }
                if (n > 0) count(n);
                else if (n < 0 && received < size) throw lost(null);
                return n;
            }

            private void count(int n) {
                received += n;
                if (progress != null) progress.at(received, size);
            }

            @Override
            public void close() throws IOException {
                // The end of the archive (its directory) is not needed here, but the PC is still
                // sending it. A module given up is not read to its end.
                try {
                    byte[] rest = new byte[8192];
                    while (size - received > 0 && size - received < MAX_LIST_BYTES * 16L && read(rest, 0, rest.length) > 0) {
                        // read() counts
                    }
                } catch (IOException ex) {
                    // The module itself is complete and checked, or its own error is on its way.
                } finally {
                    answer.disconnect();
                    if (activeConnection == answer) activeConnection = null;
                }
            }
        };
    }

    /** Tells the PC that a module is checked and in place; it can then stop waiting. */
    public void installed(Item item) throws IOException {
        HttpURLConnection answer = open(address, "/installed/" + item.file);
        answer.disconnect();
        if (activeConnection == answer) activeConnection = null;
    }

    private static LostException lost(IOException ex) {
        return ex instanceof LostException ? (LostException) ex : new LostException("The PC stopped answering", ex);
    }

    private HttpURLConnection open(String host, String path) throws IOException {
        checkCancelled();
        HttpsURLConnection connection =
                (HttpsURLConnection) new URL("https", host, port, path).openConnection(Proxy.NO_PROXY);
        connection.setSSLSocketFactory(sockets);
        // The certificate itself is checked (Pinned): it names no host.
        connection.setHostnameVerifier(new HostnameVerifier() {
            @Override
            public boolean verify(String hostname, SSLSession session) {
                return true;
            }
        });
        connection.setConnectTimeout(CONNECT_MS);
        connection.setReadTimeout(READ_MS);
        connection.setInstanceFollowRedirects(false);
        connection.setUseCaches(false);
        connection.setRequestProperty("X-IE-Recomp-Code", secret);
        // Counted as it leaves the network, not after a silent unpacking.
        connection.setRequestProperty("Accept-Encoding", "identity");
        activeConnection = connection;
        try {
            checkCancelled();
            int status = connection.getResponseCode();
            checkCancelled();
            if (status == HttpURLConnection.HTTP_OK) return connection;
            if (status == HttpURLConnection.HTTP_FORBIDDEN) throw new RefusedException();
            throw new IOException("The PC answered " + status);
        } catch (IOException | RuntimeException ex) {
            connection.disconnect();
            if (activeConnection == connection) activeConnection = null;
            throw ex;
        }
    }

    private static byte[] readAll(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        int n;
        while ((n = in.read(buffer)) > 0) {
            if (out.size() + n > MAX_LIST_BYTES) throw new IOException("The PC's list is too long");
            out.write(buffer, 0, n);
        }
        return out.toByteArray();
    }

    static List<Item> parseList(String json) throws IOException {
        List<Item> out = new ArrayList<Item>();
        try {
            Object modules = ModuleManifest.parseJsonObject(json).get("modules");
            if (!(modules instanceof List)) throw new IOException("The PC's list is not readable");
            for (Object entry : (List<?>) modules) {
                if (!(entry instanceof java.util.Map)) continue;
                java.util.Map<?, ?> map = (java.util.Map<?, ?>) entry;
                String file = String.valueOf(map.get("file"));
                if (!file.endsWith(".iemod")
                        || !ModuleManifest.isSafeModuleId(file.substring(0, file.length() - 6))) {
                    throw new IOException("The PC's list is not readable");
                }
                Object size = map.get("size");
                out.add(new Item(file, String.valueOf(map.get("title")),
                        size instanceof Number ? ((Number) size).longValue() : 0L,
                        text(map, "engine_version"), text(map, "signer").toLowerCase(java.util.Locale.ROOT),
                        text(map, "game_code")));
            }
        } catch (IllegalArgumentException ex) {
            throw new IOException("The PC's list is not readable", ex);
        }
        return out;
    }

    private static String text(java.util.Map<?, ?> map, String key) {
        Object value = map.get(key);
        return value instanceof String ? (String) value : "";
    }

    private static final class Pinned implements X509TrustManager {
        private final String fingerprint;

        Pinned(String fingerprint) {
            this.fingerprint = fingerprint;
        }

        @Override
        public void checkServerTrusted(X509Certificate[] chain, String authType) throws CertificateException {
            if (chain == null || chain.length == 0) throw new CertificateException("No certificate");
            StringBuilder hex = new StringBuilder();
            try {
                for (byte b : MessageDigest.getInstance("SHA-256").digest(chain[0].getEncoded())) {
                    hex.append(String.format(java.util.Locale.ROOT, "%02X", b & 0xFF));
                }
            } catch (java.security.NoSuchAlgorithmException ex) {
                throw new CertificateException(ex);
            }
            if (!hex.toString().equals(fingerprint)) throw new CertificateException("Another PC answered");
        }

        @Override
        public void checkClientTrusted(X509Certificate[] chain, String authType) throws CertificateException {
            throw new CertificateException("Not used");
        }

        @Override
        public X509Certificate[] getAcceptedIssuers() {
            return new X509Certificate[0];
        }
    }
}
