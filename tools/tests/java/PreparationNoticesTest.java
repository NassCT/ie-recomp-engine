package io.github.nassct.ierecomp;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class PreparationNoticesTest {
    private static final String NOTICE = "licenses/pkg/upstream.txt";
    private static final String INDEX = "licenses/INDEX.json";
    private static final byte[] TEXT = "Test notice é\n".getBytes(StandardCharsets.UTF_8);

    private static String sha(byte[] bytes) throws Exception {
        StringBuilder out = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-256").digest(bytes)) out.append(String.format("%02x", b));
        return out.toString();
    }

    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    private interface Checked { void run() throws Exception; }
    private static void fails(Checked action) throws Exception {
        try { action.run(); throw new AssertionError("Expected IOException"); }
        catch (IOException expected) { }
    }

    private static String index(byte[] content) throws Exception {
        return "{\"format_version\":1,\"files\":[{\"path\":\"" + NOTICE + "\",\"size\":" +
                content.length + ",\"sha256\":\"" + sha(content) + "\",\"component\":\"Pack\",\"version\":\"1.0\"," +
                "\"license\":\"MIT\",\"source\":\"Fixture\"}],\"missing\":[\"Audit gap\"],\"notes\":[\"Not compliance\"]}";
    }

    private static Map<String, byte[]> archiveEntries() throws Exception {
        Map<String, byte[]> result = new LinkedHashMap<>();
        result.put("kit.txt", new byte[] {1});
        result.put("libie_compiler.so", new byte[] {2});
        result.put(INDEX, index(TEXT).getBytes(StandardCharsets.UTF_8));
        result.put(NOTICE, TEXT);
        return result;
    }

    private static byte[] zip(Map<String, byte[]> entries) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            for (Map.Entry<String, byte[]> entry : entries.entrySet()) {
                zip.putNextEntry(new ZipEntry(entry.getKey()));
                zip.write(entry.getValue());
                zip.closeEntry();
            }
        }
        return out.toByteArray();
    }

    private static PreparationNotices embedded(Map<String, byte[]> entries) throws Exception {
        byte[] zip = zip(entries);
        return PreparationNotices.fromEmbedded(new ByteArrayInputStream(zip), sha(zip));
    }

    private static void verify(PreparationNotices notices) throws Exception {
        check(notices.available && notices.files.size() == 1 && notices.missing.size() == 1 && notices.notes.size() == 1);
        PreparationNotices.Entry entry = notices.files.get(0);
        check(entry.path.equals(NOTICE) && entry.size == TEXT.length && entry.sha256.equals(sha(TEXT)));
        check(entry.id.matches("[0-9a-f]{64}") && entry.component.equals("Pack") && entry.license.equals("MIT"));
        check(notices.read(entry.id).equals(new String(TEXT, StandardCharsets.UTF_8)));
        fails(() -> notices.read(NOTICE));
        fails(() -> notices.read("../secret"));
        fails(() -> notices.read(null));
    }

    public static void main(String[] args) throws Exception {
        Map<String, byte[]> entries = archiveEntries();
        verify(embedded(entries));
        byte[] zip = zip(entries);
        fails(() -> PreparationNotices.fromEmbedded(new ByteArrayInputStream(zip), sha(new byte[]{1})));

        Map<String, byte[]> changed = archiveEntries();
        changed.put(NOTICE, "Altered".getBytes(StandardCharsets.UTF_8));
        fails(() -> embedded(changed));
        changed.put(NOTICE, TEXT);
        changed.remove(INDEX);
        fails(() -> embedded(changed));
        changed.remove(NOTICE);
        check(!embedded(changed).available);

        Map<String, byte[]> extra = archiveEntries();
        extra.put("licenses/unlisted.md", new byte[]{1});
        fails(() -> embedded(extra));

        Map<String, byte[]> unsafe = archiveEntries();
        unsafe.put("licenses/../secret.txt", TEXT);
        fails(() -> embedded(unsafe));

        Map<String, byte[]> malformed = archiveEntries();
        byte[] binary = {(byte) 0xc3, 0x28};
        malformed.put(NOTICE, binary);
        malformed.put(INDEX, index(binary).getBytes(StandardCharsets.UTF_8));
        fails(() -> embedded(malformed));

        Map<String, byte[]> oversized = archiveEntries();
        oversized.put(NOTICE, new byte[(4 << 20) + 1]);
        fails(() -> embedded(oversized));

        Map<String, byte[]> duplicate = archiveEntries();
        duplicate.put(INDEX, index(TEXT).replace("\"format_version\":1", "\"format_version\":1,\"format_version\":1").getBytes(StandardCharsets.UTF_8));
        fails(() -> embedded(duplicate));

        Map<String, byte[]> fractional = archiveEntries();
        fractional.put(INDEX, index(TEXT).replace("\"format_version\":1", "\"format_version\":1.0").getBytes(StandardCharsets.UTF_8));
        fails(() -> embedded(fractional));

        // Actual PrepareKit entry point: verified extraction, installed reader,
        // no duplicate files, then detects changes to an indexed text.
        File filesRoot = new File(args[0], "files");
        check(filesRoot.mkdir());
        PrepareKit kit = new PrepareKit(filesRoot, sha(zip));
        check(!kit.readNotices().available);
        kit.install(new ByteArrayInputStream(zip));
        verify(kit.readNotices());
        File root = new File(filesRoot, "kit/" + sha(zip));
        Files.write(new File(root, NOTICE).toPath(), new byte[]{1});
        fails(kit::readNotices);
        Files.write(new File(root, NOTICE).toPath(), TEXT);
        verify(kit.readNotices());
        File secret = new File(args[0], "secret.txt");
        Files.write(secret.toPath(), TEXT);
        Files.delete(new File(root, NOTICE).toPath());
        try {
            Files.createSymbolicLink(new File(root, NOTICE).toPath(), secret.toPath());
            // Java before 24 does not follow a link on Windows: only Android and Linux can tell it here.
            if (!new File(root, NOTICE).getCanonicalFile().equals(new File(root, NOTICE).getAbsoluteFile())) fails(kit::readNotices);
        } catch (UnsupportedOperationException | java.nio.file.FileSystemException ignored) {
            // Some test hosts prohibit symlink creation.
        }
        System.out.println("ok");
    }
}
