package io.github.nassct.ierecomp;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.security.DigestInputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * What {@link PhonePreparer} needs beside the app: one zip made by tools/phone.py kit, whose first
 * entry is {@code kit.txt}. It holds code, so only the very file this app was built for is taken
 * ({@code KIT_SHA256} in android/app/build.gradle; empty: none). It is unpacked in a folder of that
 * name, {@code files/kit/<sha256>/}: an app never sees the kit of another, nor a part of one.
 *
 * Pure Java 8 (no Android dependencies) for direct JVM unit testing.
 */
public final class PrepareKit {
    public enum Kind { KIT, CARTRIDGE, OTHER }

    /** The bytes {@link #kindOf} wants. */
    public static final int HEAD = 0x200;
    private static final String FIRST = "kit.txt";
    private static final int MAX_ENTRIES = 2048;
    private static final long MAX_BYTES = 512L << 20;

    private final File kits;
    private final File staging;
    private final String sha256;
    private final File root;

    public PrepareKit(File filesRoot, String sha256) {
        kits = new File(filesRoot, "kit");
        staging = new File(filesRoot, "kit.part");
        this.sha256 = sha256;
        root = new File(kits, ModuleManifest.isValidSha256Hex(sha256) ? sha256 : "none");
    }

    public File library() {
        return new File(root, "libie_compiler.so");
    }

    public File packOf(String game) {
        return new File(new File(root, "packs"), game);
    }

    /** Removes the kits of other versions of the app and what an ended import left. Not while one
     *  is imported. A preparation cannot be using another kit: updating the app ends it. */
    public void removeOthers() {
        ModuleStore.deleteTreeForceWritable(staging);
        File[] all = kits.listFiles();
        if (all == null) return;
        for (File kit : all) {
            if (!kit.equals(root)) ModuleStore.deleteTreeForceWritable(kit);
        }
    }

    /** Fewer bytes than asked when the file is shorter. */
    public static byte[] readHead(InputStream in) throws IOException {
        byte[] head = new byte[HEAD];
        int size = 0;
        for (int n; size < HEAD && (n = in.read(head, size, HEAD - size)) > 0; ) size += n;
        return java.util.Arrays.copyOf(head, size);
    }

    public static Kind kindOf(byte[] head) {
        if (head.length < HEAD) return Kind.OTHER;
        if (head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4) {
            boolean kit = (head[26] & 0xFF) == FIRST.length()
                    && new String(head, 30, FIRST.length(), StandardCharsets.US_ASCII).equals(FIRST);
            return kit ? Kind.KIT : Kind.OTHER;
        }
        // The checksum of the logo that every DS cartridge carries.
        return (head[0x15C] & 0xFF) == 0x56 && (head[0x15D] & 0xFF) == 0xCF ? Kind.CARTRIDGE : Kind.OTHER;
    }

    /** The pack for this cartridge, or null: no kit here, or not one of its games. */
    public String gameOf(byte[] head) throws IOException {
        String code = new String(head, 0x0C, 4, StandardCharsets.ISO_8859_1);
        File[] packs = new File(root, "packs").listFiles();
        if (packs == null) return null;
        for (File pack : packs) {
            try (BufferedReader in = new BufferedReader(new InputStreamReader(
                    new FileInputStream(new File(pack, "dumps.tsv")), StandardCharsets.UTF_8))) {
                for (String line; (line = in.readLine()) != null; ) {
                    String[] fields = line.split("\t");
                    if (fields.length > 1 && fields[1].equals(code)) return pack.getName();
                }
            }
        }
        return null;
    }

    public boolean isInstalled() {
        return library().isFile();
    }

    /** Whole or not at all. The one already there, perhaps in use, is the same and stays. */
    public void install(InputStream zip) throws IOException {
        if (!ModuleManifest.isValidSha256Hex(sha256)) {
            throw new IllegalArgumentException("This app takes no kit");
        }
        MessageDigest sum;
        try {
            sum = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IOException("SHA-256 unavailable", e);
        }
        ModuleStore.deleteTreeForceWritable(staging);
        try {
            DigestInputStream whole = new DigestInputStream(zip, sum);
            ZipInputStream in = new ZipInputStream(whole);
            String base = staging.getCanonicalPath() + File.separator;
            byte[] block = new byte[65536];
            long bytes = 0;
            int count = 0;
            for (ZipEntry entry; (entry = in.getNextEntry()) != null; ) {
                if (entry.isDirectory()) continue;
                File file = new File(staging, entry.getName());
                if (!ModuleManifest.isSafeRelativePath(entry.getName()) || !file.getCanonicalPath().startsWith(base)) {
                    throw new IllegalArgumentException("Unsafe path in the kit: " + entry.getName());
                }
                if (++count > MAX_ENTRIES) throw new IOException("The kit exceeds entry count limit");
                File folder = file.getParentFile();
                if (!folder.isDirectory() && !folder.mkdirs()) throw new IOException("Cannot create " + folder);
                try (FileOutputStream out = new FileOutputStream(file)) {
                    for (int n; (n = in.read(block)) > 0; ) {
                        bytes += n;
                        if (bytes > MAX_BYTES) throw new IOException("The kit exceeds uncompressed size limit");
                        out.write(block, 0, n);
                    }
                    out.getFD().sync();
                }
            }
            // The archive's own directory, which the reader above leaves.
            while (whole.read(block) > 0) { }
            StringBuilder hex = new StringBuilder();
            for (byte b : sum.digest()) hex.append(String.format(Locale.ROOT, "%02x", b));
            if (!hex.toString().equals(sha256)) {
                throw new IOException("Kit SHA-256 mismatch (got " + hex + ")");
            }
            ModuleStore.enforceReadOnly(new File(staging, "libie_compiler.so"));
            if (isInstalled()) return;
            if (!kits.isDirectory() && !kits.mkdirs()) throw new IOException("Cannot create " + kits);
            if (!staging.renameTo(root)) throw new IOException("Cannot finalize the kit");
        } finally {
            ModuleStore.deleteTreeForceWritable(staging);
        }
    }
}
