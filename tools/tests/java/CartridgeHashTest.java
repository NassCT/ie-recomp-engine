package io.github.nassct.ierecomp;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;

public final class CartridgeHashTest {
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
    private static String reference(byte[] bytes) throws Exception {
        StringBuilder text = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(bytes)) text.append(String.format("%02x", b & 255));
        return text.toString();
    }

    public static void main(String[] args) throws Exception {
        byte[] bytes = new byte[1234567];
        for (int i = 0; i < bytes.length; i++) bytes[i] = (byte) (i * 13 + 19);
        List<Long> observed = new ArrayList<Long>();
        String sha = CartridgeHash.sha256(new ByteArrayInputStream(bytes), bytes.length, (read, total) -> {
            check(total == bytes.length, "known size is real provider length");
            check(observed.isEmpty() || read > observed.get(observed.size() - 1), "progress monotonic");
            observed.add(read); return true;
        });
        check(sha.equals(reference(bytes)), "same SHA as complete stream");
        check(observed.get(0) == 0 && observed.get(observed.size() - 1) == bytes.length, "starts at zero and ends at exact byte count");
        check(CartridgeHash.percent(0, bytes.length) == 0 && CartridgeHash.percent(bytes.length, bytes.length) == 100, "actual 0/100% endpoints");
        check(CartridgeHash.percent(50, 200) == 25 && CartridgeHash.percent(1, -1) == -1, "actual byte percentage or indeterminate");
        check(CartridgeHash.percent(Long.MAX_VALUE / 2, Long.MAX_VALUE) == 50, "no integer overflow");
        check(sha.equals(CartridgeHash.sha256(new ByteArrayInputStream(bytes), -1, (read, total) -> {
            check(total == -1, "unknown provider size stays unknown"); return true;
        })), "unknown size still hashes the entire stream");
        for (long wrong : new long[]{bytes.length - 1, bytes.length + 1}) {
            boolean refused = false;
            try { CartridgeHash.sha256(new ByteArrayInputStream(bytes), wrong, null); }
            catch (IOException expected) { refused = true; }
            check(refused, "changed document length refused");
        }
        boolean cancelled = false;
        try { CartridgeHash.sha256(new ByteArrayInputStream(bytes), bytes.length, (read, total) -> read == 0); }
        catch (InterruptedIOException expected) { cancelled = true; }
        check(cancelled, "cooperative interruption after first read");
        InputStream shortRead = new InputStream() {
            final ByteArrayInputStream source = new ByteArrayInputStream(bytes);
            boolean first = true;
            @Override public int read(byte[] b, int off, int len) {
                if (first) { first = false; return 0; }
                return source.read(b, off, Math.min(len, 7));
            }
            @Override public int read() { return source.read(); }
        };
        check(sha.equals(CartridgeHash.sha256(shortRead, bytes.length, null)), "zero/short bulk reads never omit bytes");
        check(CartridgeHash.sha256(new ByteArrayInputStream(new byte[0]), 0, null).equals(reference(new byte[0])), "empty stream hashed, not accepted as a real cart");
        System.out.println("ok");
    }
}
