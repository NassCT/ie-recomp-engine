package io.github.nassct.ierecomp;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.URI;
import java.net.URISyntaxException;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/**
 * A small private association between a verified 3DS cartridge and the Android
 * document the player picked. The caller supplies Context.getNoBackupFilesDir()
 * and checks the actual persisted SAF read grant. The association is never a
 * substitute for checking the cartridge's SHA-256 on every launch.
 *
 * Pure Java 8 so storage, version isolation and revoked grants can be tested on
 * a JVM. No cartridge contents, display names or public paths are stored here.
 */
public final class RememberedCartridge {
    private static final int MAX_URI_BYTES = 8192;
    private final File directory;

    public interface PermissionCheck {
        boolean hasPersistedRead(String document);
    }

    public RememberedCartridge(File noBackupRoot) {
        directory = new File(noBackupRoot, "cartridge-links");
    }

    /** Only content documents selected through SAF can be remembered. */
    public static boolean isContentDocument(String document) {
        if (document == null || document.isEmpty() || document.getBytes(StandardCharsets.UTF_8).length > MAX_URI_BYTES) return false;
        try {
            URI uri = new URI(document);
            return "content".equals(uri.getScheme()) && uri.getRawAuthority() != null && !uri.getRawAuthority().isEmpty();
        } catch (URISyntaxException ex) {
            return false;
        }
    }

    private File marker(String gameCode, String cartridgeSha) {
        if (!ModuleManifest.is3dsGameCode(gameCode) || !ModuleManifest.isValidSha256Hex(cartridgeSha)) return null;
        return new File(directory, gameCode + "-" + cartridgeSha.toLowerCase(Locale.ROOT) + ".uri");
    }

    private static String read(File marker) {
        if (marker == null || !marker.isFile()) return null;
        long length = marker.length();
        if (length <= 0 || length > MAX_URI_BYTES) return null;
        byte[] raw = new byte[(int) length];
        try (FileInputStream in = new FileInputStream(marker)) {
            int at = 0;
            while (at < raw.length) {
                int n = in.read(raw, at, raw.length - at);
                if (n <= 0) return null;
                at += n;
            }
            if (in.read() != -1) return null;
            String document = new String(raw, StandardCharsets.UTF_8);
            return isContentDocument(document) ? document : null;
        } catch (IOException | SecurityException ex) {
            return null;
        }
    }

    /** Null means the launcher must ask the player to choose a document. */
    public String recall(String gameCode, String cartridgeSha, PermissionCheck permission) {
        File marker = marker(gameCode, cartridgeSha);
        if (marker == null || !marker.isFile()) return null;
        String document = read(marker);
        if (document != null && permission.hasPersistedRead(document)) return document;
        // A grant can be revoked while the application is closed. Do not retain
        // stale associations. If another selection updated it, leave that alone.
        if (document == null) {
            if (read(marker) == null) marker.delete();
        } else {
            forgetMatching(gameCode, cartridgeSha, document);
        }
        return null;
    }

    /** Only the caller which has just verified the complete cartridge may call
     * this. A one-shot document read remains playable but is not remembered. */
    public boolean storeVerified(String gameCode, String cartridgeSha, String document, PermissionCheck permission) {
        File marker = marker(gameCode, cartridgeSha);
        if (marker == null || !isContentDocument(document) || !permission.hasPersistedRead(document)) return false;
        File staging = null;
        try {
            if (!directory.isDirectory() && !directory.mkdirs()) return false;
            staging = File.createTempFile("cartridge-", ".part", directory);
            try (FileOutputStream out = new FileOutputStream(staging)) {
                out.write(document.getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            // Same directory: rename publishes a complete marker, also across the
            // launcher and isolated game processes. Nothing in a backup is touched.
            return ModuleManifest.replaceFile(staging, marker);
        } catch (IOException | SecurityException ex) {
            return false;
        } finally {
            if (staging != null && staging.exists()) staging.delete();
        }
    }

    /** Invalidate only the document that failed to open or match the hash. */
    public void forgetMatching(String gameCode, String cartridgeSha, String failedDocument) {
        if (failedDocument == null) return;
        File marker = marker(gameCode, cartridgeSha);
        if (marker != null && failedDocument.equals(read(marker))) marker.delete();
    }

    /** The player's explicit "change cartridge" action. The grant may also be
     * used for another preparation, so never revoke unrelated SAF permissions. */
    public void forget(String gameCode, String cartridgeSha) {
        File marker = marker(gameCode, cartridgeSha);
        if (marker != null && marker.isFile()) marker.delete();
    }
}
