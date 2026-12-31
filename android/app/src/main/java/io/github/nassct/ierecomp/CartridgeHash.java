package io.github.nassct.ierecomp;

import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** A bounded streaming SHA-256 check of the actual open cartridge. */
public final class CartridgeHash {
    private static final char[] HEX = "0123456789abcdef".toCharArray();
    private static final int BUFFER = 512 * 1024;
    private CartridgeHash() {}

    public interface Progress {
        /** The byte count actually read; total is -1 if the provider has no size. */
        boolean update(long read, long total);
    }

    private static void tell(Progress progress, long read, long total) throws InterruptedIOException {
        if (progress != null && !progress.update(read, total)) throw new InterruptedIOException("Cartridge verification cancelled");
    }

    /** Does not close the caller's stream. If the provider knows the size, also
     * reject a truncated or growing document rather than hashing a prefix. */
    public static String sha256(InputStream input, long total, Progress progress) throws IOException {
        if (total < 0) total = -1;
        MessageDigest digest;
        try { digest = MessageDigest.getInstance("SHA-256"); }
        catch (NoSuchAlgorithmException e) { throw new IOException("SHA-256 unavailable", e); }
        byte[] buffer = new byte[BUFFER];
        long read = 0;
        tell(progress, read, total);
        while (true) {
            int n = input.read(buffer);
            if (n < 0) break;
            if (n == 0) {
                // Some document providers give a short/zero bulk read. Make
                // progress without treating it as EOF or spinning indefinitely.
                int next = input.read();
                if (next < 0) break;
                buffer[0] = (byte) next;
                n = 1;
            }
            if (read > Long.MAX_VALUE - n || (total >= 0 && n > total - read)) throw new IOException("Cartridge size changed during verification");
            digest.update(buffer, 0, n);
            read += n;
            tell(progress, read, total);
        }
        if (total >= 0 && read != total) throw new IOException("Cartridge size changed during verification");
        byte[] hash = digest.digest();
        char[] result = new char[hash.length * 2];
        for (int i = 0; i < hash.length; i++) {
            int b = hash[i] & 255;
            result[i * 2] = HEX[b >>> 4];
            result[i * 2 + 1] = HEX[b & 15];
        }
        return new String(result);
    }

    /** -1 means the present byte count cannot be expressed as a percentage. */
    public static int percent(long read, long total) {
        if (total <= 0) return -1;
        if (read <= 0) return 0;
        if (read >= total) return 100;
        return (int) (100.0 * read / total);
    }
}
