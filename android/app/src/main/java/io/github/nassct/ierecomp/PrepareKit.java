package io.github.nassct.ierecomp;

import java.io.BufferedReader;
import java.io.DataInputStream;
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
    private static final long MAX_HEADER_SCAN = 16L << 20;
    public static final String IE3_PACK = "ie3_eur";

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

    /** Optional game-free 3DS compiler front end. It calls the same LLVM
     * library as the DS packs; a DS-only pinned kit still works unchanged. */
    public File preparer3dsLibrary() { return new File(root, "libie3_prepare.so"); }

    public boolean has3ds() {
        return isInstalled() && preparer3dsLibrary().isFile() && packOf(IE3_PACK).isDirectory();
    }

    /** Worker-only read of the already verified kit's private notice index. */
    public PreparationNotices readNotices() throws IOException {
        if (!ModuleManifest.isValidSha256Hex(sha256) || !isInstalled()) return PreparationNotices.unavailable();
        // Canonicalize the app's own files directory, not a mutable kit child.
        File expected = new File(kits.getParentFile().getCanonicalFile(), "kit/" + sha256);
        if (!expected.getCanonicalFile().equals(expected)) throw new IOException("Invalid preparation kit directory");
        return PreparationNotices.fromInstalled(expected);
    }

    /**
     * Read the pack ID recorded by the already authenticated archive after
     * installation. This is not a fresh rehash of all installed pack files.
     * Return null for an absent, malformed or unrelated pack.
     */
    public String installedPackId(String game) {
        if (!ModuleManifest.isSafeModuleId(game) || !ModuleManifest.isValidSha256Hex(sha256)
                || !isInstalled()) return null;
        try {
            File base = new File(kits.getParentFile().getCanonicalFile(), "kit/" + sha256);
            File file = new File(base, "packs/" + game + "/pack-id");
            if (!file.getCanonicalFile().equals(file) || !file.isFile()) return null;
            byte[] bytes = new byte[66];
            int count = 0;
            try (FileInputStream in = new FileInputStream(file)) {
                for (int n; count < bytes.length && (n = in.read(bytes, count, bytes.length-count)) > 0; ) count += n;
            }
            if (count != 64 && count != 65) return null;
            if (count == 65 && bytes[64] != '\n') return null;
            String value = new String(bytes, 0, 64, StandardCharsets.US_ASCII);
            return value.matches("[0-9a-f]{64}") ? value : null;
        } catch (IOException e) {
            return null;
        }
    }

    public String fingerprint() { return sha256; }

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
        if (is3dsHead(head)) return Kind.CARTRIDGE;
        // The checksum of the logo that every DS cartridge carries.
        return (head[0x15C] & 0xFF) == 0x56 && (head[0x15D] & 0xFF) == 0xCF ? Kind.CARTRIDGE : Kind.OTHER;
    }

    /** Identifies a 3DS image by its container header, not a document name. */
    public static boolean is3dsHead(byte[] head) {
        return head.length >= HEAD && (magic(head, "NCSD") || magic(head, "NCCH") || le32(head, 0) == 0x2020);
    }

    /** Read just enough of a selected document to recognize its edition before
     * downloading a kit. The native compiler checks it again and hashes every
     * byte; this lightweight check never copies the cartridge. */
    public static String codeOf(InputStream in) throws IOException {
        byte[] head = readHead(in);
        if (kindOf(head) != Kind.CARTRIDGE) return null;
        if (!is3dsHead(head)) return new String(head, 0x0C, 4, StandardCharsets.ISO_8859_1);
        try {
            HeaderScan scan = new HeaderScan(in, head.length);
            if (magic(head, "NCSD")) {
                long offset = le32(head, 0x120) * 0x200L;
                if (le32(head, 0x124) == 0) return null;
                scan.seek(offset);
                head = scan.read(HEAD);
            } else if (!magic(head, "NCCH")) {
                // Decrypted CIA: the first content follows certificates, ticket
                // and TMD at 64-byte boundaries. Match ctrx's content record.
                long ticket = align64(0x2020) + align64(le32(head, 8));
                long tmd = ticket + align64(le32(head, 12));
                long content = tmd + align64(le32(head, 16));
                scan.seek(tmd);
                long signature = be32(scan.read(4), 0);
                long sigBytes = signature == 0x10003 ? 0x23CL : signature == 0x10004 ? 0x13CL
                        : signature == 0x10005 ? 0x7CL : 0;
                if (sigBytes == 0) return null;
                scan.seek(tmd + 4 + sigBytes + 0xC4 + 64 * 0x24);
                byte[] record = scan.read(16);
                if ((be32(record, 4) & 1) != 0 || (be32(record, 8) == 0 && be32(record, 12) < HEAD)) return null;
                scan.seek(content);
                head = scan.read(HEAD);
            }
            if (!magic(head, "NCCH") || (head[0x18F] & 4) == 0) return null;
            long id = le32(head, 0x118) | (le32(head, 0x11C) << 32);
            String code;
            if (id == 0x00040000000F7F00L) code = "AXGP";
            else if (id == 0x00040000000F8000L) code = "AXGZ";
            else if (id == 0x00040000000F7B00L) code = "AXBP";
            else if (id == 0x00040000000F7C00L) code = "AXBZ";
            else if (id == 0x00040000000F7D00L) code = "AXSP";
            else if (id == 0x00040000000F7E00L) code = "AXSZ";
            else return null;
            int end = 0x160;
            while (end > 0x150 && head[end - 1] == 0) end--;
            String product = new String(head, 0x150, end - 0x150, StandardCharsets.ISO_8859_1);
            return product.equals("CTR-P-" + code) ? code : null;
        } catch (java.io.EOFException | IllegalArgumentException badHeader) {
            return null;
        }
    }

    private static boolean magic(byte[] b, String value) {
        return b.length >= 0x104 && new String(b, 0x100, 4, StandardCharsets.ISO_8859_1).equals(value);
    }
    private static long le32(byte[] b, int at) {
        return (b[at] & 255L) | ((b[at+1] & 255L) << 8) | ((b[at+2] & 255L) << 16) | ((b[at+3] & 255L) << 24);
    }
    private static long be32(byte[] b, int at) {
        return (b[at+3] & 255L) | ((b[at+2] & 255L) << 8) | ((b[at+1] & 255L) << 16) | ((b[at] & 255L) << 24);
    }
    private static long align64(long n) { return (n + 63L) & ~63L; }

    private static final class HeaderScan {
        final InputStream in;
        long at;
        HeaderScan(InputStream in, long at) { this.in = in; this.at = at; }
        void seek(long to) throws IOException {
            if (to < at || to > MAX_HEADER_SCAN) throw new IllegalArgumentException("Invalid cartridge header offset");
            byte[] discard = new byte[8192];
            while (at < to) {
                long skipped = in.skip(to - at);
                if (skipped > 0) { at += skipped; continue; }
                int n = in.read(discard, 0, (int) Math.min(discard.length, to - at));
                if (n <= 0) throw new java.io.EOFException();
                at += n;
            }
        }
        byte[] read(int length) throws IOException {
            if (at + length > MAX_HEADER_SCAN) throw new IllegalArgumentException("Invalid cartridge header length");
            byte[] out = new byte[length];
            new DataInputStream(in).readFully(out);
            at += length;
            return out;
        }
    }

    /** The pack for this cartridge, or null: no kit here, or not one of its games. */
    public String gameOf(byte[] head) throws IOException {
        if (is3dsHead(head)) return has3ds() ? IE3_PACK : null;
        if (kindOf(head) != Kind.CARTRIDGE) return null;
        String code = new String(head, 0x0C, 4, StandardCharsets.ISO_8859_1);
        File[] packs = new File(root, "packs").listFiles();
        if (packs == null) return null;
        for (File pack : packs) {
            if (IE3_PACK.equals(pack.getName())) continue;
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
            File optional3ds = new File(staging, "libie3_prepare.so");
            File pack3ds = new File(staging, "packs/" + IE3_PACK);
            if (optional3ds.isFile() != pack3ds.isDirectory()) throw new IOException("Incomplete 3DS preparation extension");
            if (optional3ds.isFile()) ModuleStore.enforceReadOnly(optional3ds);
            if (isInstalled()) return;
            if (!kits.isDirectory() && !kits.mkdirs()) throw new IOException("Cannot create " + kits);
            if (!staging.renameTo(root)) throw new IOException("Cannot finalize the kit");
        } finally {
            ModuleStore.deleteTreeForceWritable(staging);
        }
    }
}
