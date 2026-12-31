package io.github.nassct.ierecomp;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.StandardCharsets;
import java.security.DigestInputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Read-only, bounded snapshot of the preparation kit's indexed license texts.
 * Load on a worker; no arbitrary user-supplied filename is resolved. A legacy
 * kit without notices yields available=false, rather than fabricated notices.
 *
 * Embedded mode authenticates the complete archive against the pinned app SHA.
 * Installed mode verifies the notice set against the installed index, inside
 * the app-private directory created by PrepareKit after archive authentication.
 * The latter cannot independently authenticate an entirely replaced index and
 * its matching files; prefer embedded mode when the packaged asset is present.
 */
public final class PreparationNotices {
    private static final String PREFIX = "licenses/";
    private static final String INDEX = PREFIX + "INDEX.json";
    private static final int MAX_FILE = 4 << 20;
    private static final int MAX_TOTAL = 16 << 20;
    private static final int MAX_FILES = 256;
    private static final int MAX_ANNOTATIONS = 256;
    private static final int MAX_TEXT = 4096;
    private static final int MAX_KIT_ENTRIES = 2048;
    private static final long MAX_KIT_BYTES = 512L << 20;
    private static final long MAX_ARCHIVE_BYTES = 544L << 20;

    public static final class Entry {
        public final String id, path, sha256, component, version, license, source;
        public final int size;

        private Entry(String path, int size, String sha256, String component, String version,
                      String license, String source) {
            this.id = hex(digest().digest(path.getBytes(StandardCharsets.UTF_8)));
            this.path = path;
            this.size = size;
            this.sha256 = sha256;
            this.component = component;
            this.version = version;
            this.license = license;
            this.source = source;
        }
    }

    public final boolean available;
    public final List<Entry> files;
    public final List<String> missing, notes;
    private final Map<String, byte[]> contents;

    private PreparationNotices(boolean available, List<Entry> files, List<String> missing,
                               List<String> notes, Map<String, byte[]> contents) {
        this.available = available;
        this.files = Collections.unmodifiableList(new ArrayList<>(files));
        this.missing = Collections.unmodifiableList(new ArrayList<>(missing));
        this.notes = Collections.unmodifiableList(new ArrayList<>(notes));
        this.contents = contents;
    }

    public static PreparationNotices unavailable() {
        return new PreparationNotices(false, Collections.emptyList(), Collections.emptyList(),
                Collections.emptyList(), Collections.emptyMap());
    }

    /** Read previously authenticated snapshot text by exact opaque listed id. */
    public String read(String id) throws IOException {
        byte[] bytes = id == null ? null : contents.get(id);
        if (bytes == null) throw new IOException("Unknown preparation notice");
        return utf8(bytes);
    }

    /** Package-private: only PrepareKit supplies its own private, pinned root. */
    static PreparationNotices fromInstalled(File kitRoot) throws IOException {
        File root = kitRoot.getAbsoluteFile();
        if (!root.getCanonicalFile().equals(root)) throw new IOException("Invalid preparation kit directory");
        File dir = new File(root, "licenses");
        if (!dir.exists()) return unavailable();
        if (!dir.isDirectory() || !dir.getCanonicalFile().equals(dir)) {
            throw new IOException("Invalid preparation notice directory");
        }
        Bundle bundle = new Bundle();
        walk(dir, PREFIX, bundle, 0, new int[] {0});
        return validate(bundle);
    }

    private static void walk(File dir, String prefix, Bundle bundle, int depth, int[] count) throws IOException {
        if (depth > 16) throw new IOException("Preparation notice path too deep");
        File[] children = dir.listFiles();
        if (children == null) throw new IOException("Cannot list preparation notices");
        for (File child : children) {
            if (++count[0] > MAX_FILES * 2 || !child.getCanonicalFile().equals(child.getAbsoluteFile())) {
                throw new IOException("Invalid preparation notice path");
            }
            String name = prefix + child.getName();
            if (!safePath(name)) throw new IOException("Invalid preparation notice path");
            if (child.isDirectory()) {
                walk(child, name + "/", bundle, depth + 1, count);
            } else {
                if (!child.isFile()) throw new IOException("Invalid preparation notice file");
                try (FileInputStream in = new FileInputStream(child)) {
                    bundle.put(name, in);
                }
            }
        }
    }

    /**
     * Read the signed APK's embedded asset in a single bounded streaming pass,
     * authenticating the entire archive before returning any notice. Closes the
     * supplied stream. No extraction/copy of game or compiler files.
     */
    public static PreparationNotices fromEmbedded(InputStream archive, String pinnedSha256) throws IOException {
        if (archive == null) throw new IOException("Missing preparation kit asset");
        try (InputStream source = archive) {
            if (pinnedSha256 == null || !pinnedSha256.matches("[0-9a-f]{64}")) {
                throw new IOException("Missing pinned preparation kit checksum");
            }
            MessageDigest sum = digest();
            DigestInputStream whole = new DigestInputStream(new Bounded(source, MAX_ARCHIVE_BYTES), sum);
            try (ZipInputStream zip = new ZipInputStream(whole)) {
                Bundle bundle = new Bundle();
                Set<String> names = new HashSet<>();
                long unpacked = 0;
                byte[] block = new byte[65536];
                for (ZipEntry entry; (entry = zip.getNextEntry()) != null; ) {
                    String name = entry.getName();
                    if (names.isEmpty() && !name.equals("kit.txt")) throw new IOException("Invalid preparation archive");
                    if (names.size() >= MAX_KIT_ENTRIES || !names.add(name)) {
                        throw new IOException("Invalid preparation archive inventory");
                    }
                    if (name.startsWith(PREFIX) && !entry.isDirectory()) {
                        bundle.put(name, zip);
                        unpacked += bundle.lastSize;
                    } else {
                        if (name.startsWith(PREFIX) && entry.isDirectory()) {
                            String trimmed = name.substring(0, name.length() - 1);
                            if (!trimmed.equals("licenses") && !safePath(trimmed)) {
                                throw new IOException("Invalid preparation notice directory");
                            }
                        }
                        for (int n; (n = zip.read(block)) != -1; ) {
                            unpacked += n;
                            if (unpacked > MAX_KIT_BYTES) throw new IOException("Preparation archive exceeds size limit");
                        }
                    }
                    if (unpacked > MAX_KIT_BYTES) throw new IOException("Preparation archive exceeds size limit");
                }
                // Consume ZIP central directory and any buffered trailing bytes
                // already accounted for by DigestInputStream, then the remainder.
                while (whole.read(block) != -1) { }
                if (!hex(sum.digest()).equals(pinnedSha256)) throw new IOException("Preparation archive checksum mismatch");
                if (!names.contains("kit.txt") || !names.contains("libie_compiler.so")) throw new IOException("Incomplete preparation archive");
                return validate(bundle);
            }
        }
    }

    /** Bounds compressed bytes including ZIP metadata and trailing data. */
    private static final class Bounded extends FilterInputStream {
        private final long maximum;
        private long bytes;
        Bounded(InputStream in, long maximum) { super(in); this.maximum = maximum; }
        private void count(long n) throws IOException {
            if (n > 0 && (bytes += n) > maximum) throw new IOException("Preparation archive exceeds compressed size limit");
        }
        @Override public int read() throws IOException {
            int value = in.read();
            count(value < 0 ? 0 : 1);
            return value;
        }
        @Override public int read(byte[] b, int off, int len) throws IOException {
            int n = in.read(b, off, len);
            count(n);
            return n;
        }
    }

    private static final class Bundle {
        final Map<String, byte[]> data = new LinkedHashMap<>();
        int total, lastSize;
        void put(String name, InputStream in) throws IOException {
            if (data.size() >= MAX_FILES || data.containsKey(name) || !safePath(name)
                    || !(name.equals(INDEX) || name.endsWith(".txt") || name.endsWith(".md"))) {
                throw new IOException("Invalid preparation notice member");
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] block = new byte[16384];
            for (int n; (n = in.read(block)) != -1; ) {
                if ((long) out.size() + n > MAX_FILE || (long) total + n > MAX_TOTAL) {
                    throw new IOException("Preparation notice size limit exceeded");
                }
                out.write(block, 0, n);
                total += n;
            }
            byte[] bytes = out.toByteArray();
            lastSize = bytes.length;
            utf8(bytes);
            data.put(name, bytes);
        }
    }

    private static boolean safePath(String name) {
        if (!name.startsWith(PREFIX) || name.length() > MAX_TEXT || !name.matches("licenses/[A-Za-z0-9._/-]+")) {
            return false;
        }
        for (String part : name.split("/", -1)) if (part.isEmpty() || part.equals(".") || part.equals("..")) return false;
        return true;
    }

    private static String utf8(byte[] bytes) throws IOException {
        try {
            String result = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
            if (result.indexOf('\0') >= 0) throw new IOException("Binary preparation notice");
            return result;
        } catch (CharacterCodingException e) {
            throw new IOException("Invalid UTF-8 preparation notice", e);
        }
    }

    private static PreparationNotices validate(Bundle bundle) throws IOException {
        if (bundle.data.isEmpty()) return unavailable();
        byte[] index = bundle.data.get(INDEX);
        if (index == null) throw new IOException("Missing preparation notice index");
        Object parsed;
        try { parsed = ModuleManifest.parseStrictJson(utf8(index)); }
        catch (IllegalArgumentException e) { throw new IOException("Invalid preparation notice index", e); }
        Map<?, ?> document = object(parsed, "format_version", "files", "missing", "notes");
        if (!Long.valueOf(1).equals(document.get("format_version"))) throw new IOException("Unsupported preparation notice index");
        List<String> missing = annotations(document.get("missing"));
        List<String> notes = annotations(document.get("notes"));
        Object listed = document.get("files");
        if (!(listed instanceof List) || ((List<?>) listed).size() >= MAX_FILES) {
            throw new IOException("Invalid preparation notice list");
        }
        List<Entry> entries = new ArrayList<>();
        Map<String, byte[]> contents = new LinkedHashMap<>();
        Set<String> seen = new HashSet<>();
        seen.add(INDEX);
        for (Object value : (List<?>) listed) {
            Map<?, ?> item = object(value, "path", "size", "sha256", "component", "version", "license", "source");
            String path = text(item.get("path"));
            String hash = text(item.get("sha256"));
            byte[] data = bundle.data.get(path);
            if (!seen.add(path) || data == null || !safePath(path) || !hash.matches("[0-9a-f]{64}")
                    || !Long.valueOf(data.length).equals(item.get("size")) || !hash.equals(hex(digest().digest(data)))) {
                throw new IOException("Preparation notice checksum, path or size mismatch");
            }
            Entry entry = new Entry(path, data.length, hash, text(item.get("component")),
                    text(item.get("version")), text(item.get("license")), text(item.get("source")));
            entries.add(entry);
            if (contents.put(entry.id, data) != null) throw new IOException("Duplicate preparation notice id");
        }
        if (!seen.equals(bundle.data.keySet())) throw new IOException("Unindexed preparation notice");
        return new PreparationNotices(true, entries, missing, notes, contents);
    }

    private static Map<?, ?> object(Object value, String... keys) throws IOException {
        if (!(value instanceof Map) || !((Map<?, ?>) value).keySet().equals(new HashSet<>(Arrays.asList(keys)))) {
            throw new IOException("Invalid preparation notice metadata");
        }
        return (Map<?, ?>) value;
    }

    private static List<String> annotations(Object value) throws IOException {
        if (!(value instanceof List) || ((List<?>) value).size() > MAX_ANNOTATIONS) throw new IOException("Invalid preparation notice annotations");
        List<String> result = new ArrayList<>();
        for (Object item : (List<?>) value) result.add(text(item));
        return result;
    }

    private static String text(Object value) throws IOException {
        if (!(value instanceof String) || ((String) value).length() > MAX_TEXT || ((String) value).indexOf('\0') >= 0) {
            throw new IOException("Invalid preparation notice metadata");
        }
        return (String) value;
    }

    private static MessageDigest digest() {
        try { return MessageDigest.getInstance("SHA-256"); }
        catch (NoSuchAlgorithmException e) { throw new IllegalStateException(e); }
    }

    private static String hex(byte[] bytes) {
        final char[] chars = "0123456789abcdef".toCharArray();
        char[] result = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            result[i * 2] = chars[(bytes[i] & 255) >>> 4];
            result[i * 2 + 1] = chars[bytes[i] & 15];
        }
        return new String(result);
    }
}
