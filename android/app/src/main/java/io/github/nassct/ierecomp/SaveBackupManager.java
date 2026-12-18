package io.github.nassct.ierecomp;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.TimeZone;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * Player save inspection and safe ZIP backup export for the Android host app (roadmap 2.7.e,
 * decision 0010).
 *
 * Exports only the player's own saves ({@code data/<module_id>/saves/}) and optional settings
 * ({@code <module_id>.ini}) into a Storage Access Framework document stream — never game ROMs,
 * binaries, or data packs — with strict path containment and size budgets.
 *
 * Pure Java 8 (API 24+ compatible, no Android dependencies) for direct JVM unit testing.
 */
public final class SaveBackupManager {
    public static final int BACKUP_FORMAT_VERSION = 1;
    public static final String BACKUP_INFO_ENTRY = "backup_info.json";
    public static final String SAVES_DIR_NAME = "saves";
    public static final int MAX_BACKUP_FILES = 256;
    public static final long MAX_BACKUP_BYTES = 64L * 1024L * 1024L; // 64 MiB safety cap

    public static final class SaveStats {
        public final int fileCount;
        public final long totalBytes;
        public final long lastModifiedMillis;

        public SaveStats(int fileCount, long totalBytes, long lastModifiedMillis) {
            this.fileCount = fileCount;
            this.totalBytes = totalBytes;
            this.lastModifiedMillis = lastModifiedMillis;
        }

        public boolean isEmpty() {
            return fileCount <= 0;
        }
    }

    public static final class BackupSummary {
        public final int saveFileCount;
        public final boolean includedSettings;
        public final long totalBytes;

        public BackupSummary(int saveFileCount, boolean includedSettings, long totalBytes) {
            this.saveFileCount = saveFileCount;
            this.includedSettings = includedSettings;
            this.totalBytes = totalBytes;
        }
    }

    private SaveBackupManager() {}

    /** Inspects player save files inside {@code dataDir/saves/}. */
    public static SaveStats inspectSaves(File dataDir) {
        if (dataDir == null || !dataDir.isDirectory()) {
            return new SaveStats(0, 0L, 0L);
        }
        File savesDir = new File(dataDir, SAVES_DIR_NAME);
        if (!savesDir.isDirectory()) {
            return new SaveStats(0, 0L, 0L);
        }
        List<File> files = new ArrayList<File>();
        try {
            String baseCanon = savesDir.getCanonicalPath() + File.separator;
            collectRegularFiles(savesDir, baseCanon, files, 0);
        } catch (IOException ex) {
            return new SaveStats(0, 0L, 0L);
        }
        long bytes = 0L;
        long newest = 0L;
        for (File f : files) {
            bytes += Math.max(0L, f.length());
            long mod = f.lastModified();
            if (mod > newest) newest = mod;
        }
        return new SaveStats(files.size(), bytes, newest);
    }

    /** Suggests a clean, safe filename for Android's {@code ACTION_CREATE_DOCUMENT} picker. */
    public static String suggestedBackupFileName(String moduleId, long epochMillis) {
        String safeId = ModuleManifest.isSafeModuleId(moduleId) ? moduleId : "ie-recomp";
        SimpleDateFormat fmt = new SimpleDateFormat("yyyyMMdd-HHmm", Locale.ROOT);
        fmt.setTimeZone(TimeZone.getTimeZone("UTC"));
        return safeId + "-saves-" + fmt.format(new Date(epochMillis)) + ".zip";
    }

    /** Formats a byte count cleanly with binary KiB/MiB units. */
    public static String formatByteSize(long bytes) {
        if (bytes < 0L) bytes = 0L;
        if (bytes < 1024L) {
            return bytes + " B";
        }
        if (bytes < 1024L * 1024L) {
            long kib = Math.max(1L, (bytes + 512L) / 1024L);
            return kib + " KiB";
        }
        double mib = bytes / (1024.0 * 1024.0);
        return String.format(Locale.ROOT, "%.1f MiB", mib);
    }

    /**
     * Exports all regular save files from {@code dataDir/saves/} (plus optional settings INI)
     * into a ZIP stream with a {@code backup_info.json} header.
     */
    public static BackupSummary exportBackupZip(
            File dataDir,
            ModuleManifest manifest,
            OutputStream outputStream) throws IOException {
        if (dataDir == null || !dataDir.isDirectory()) {
            throw new IOException("Player data directory does not exist");
        }
        if (manifest == null) {
            throw new IllegalArgumentException("Module manifest is required");
        }
        if (outputStream == null) {
            throw new IllegalArgumentException("Output stream is required");
        }
        File savesDir = new File(dataDir, SAVES_DIR_NAME);
        if (!savesDir.isDirectory()) {
            throw new IOException("No saves directory to back up");
        }
        String savesCanon = savesDir.getCanonicalPath() + File.separator;
        List<File> saveFiles = new ArrayList<File>();
        collectRegularFiles(savesDir, savesCanon, saveFiles, 0);
        if (saveFiles.isEmpty()) {
            throw new IOException("No save files to back up");
        }
        Collections.sort(saveFiles, new Comparator<File>() {
            @Override
            public int compare(File a, File b) {
                return a.getAbsolutePath().compareTo(b.getAbsolutePath());
            }
        });

        File iniFile = new File(dataDir, manifest.moduleId + ".ini");
        boolean includeIni = false;
        if (iniFile.isFile()) {
            String dataCanon = dataDir.getCanonicalPath() + File.separator;
            if (iniFile.getCanonicalPath().startsWith(dataCanon) && iniFile.length() <= 256 * 1024) {
                includeIni = true;
            }
        }

        long totalBytes = 0L;
        for (File f : saveFiles) {
            totalBytes += Math.max(0L, f.length());
            if (totalBytes > MAX_BACKUP_BYTES) {
                throw new IOException("Save backup exceeds size safety limit");
            }
        }
        if (includeIni) {
            totalBytes += Math.max(0L, iniFile.length());
        }

        SimpleDateFormat isoUtc = new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss'Z'", Locale.ROOT);
        isoUtc.setTimeZone(TimeZone.getTimeZone("UTC"));
        String infoJson = buildBackupInfoJson(manifest, saveFiles.size(), includeIni, isoUtc.format(new Date()));

        try (ZipOutputStream zos = new ZipOutputStream(outputStream)) {
            writeBytesEntry(zos, BACKUP_INFO_ENTRY, infoJson.getBytes(StandardCharsets.UTF_8));
            for (File f : saveFiles) {
                String rel = f.getCanonicalPath().substring(savesCanon.length()).replace('\\', '/');
                String entryName = SAVES_DIR_NAME + "/" + rel;
                if (!ModuleManifest.isSafeRelativePath(entryName)) {
                    throw new IOException("Unsafe save path skipped: " + entryName);
                }
                writeFileEntry(zos, entryName, f);
            }
            if (includeIni) {
                writeFileEntry(zos, "config/" + manifest.moduleId + ".ini", iniFile);
            }
            zos.finish();
        }
        return new BackupSummary(saveFiles.size(), includeIni, totalBytes);
    }

    /**
     * Validates a backup ZIP stream: confirms safe relative paths, no duplicates, size/entry caps,
     * valid {@code backup_info.json}, and at least one save file under {@code saves/}.
     */
    public static int verifyBackupZip(InputStream zipStream) throws IOException {
        if (zipStream == null) {
            throw new IllegalArgumentException("Backup stream is null");
        }
        ZipInputStream zis = new ZipInputStream(zipStream);
        ZipEntry entry;
        Set<String> seen = new HashSet<String>();
        boolean hasInfo = false;
        int saveCount = 0;
        int entryCount = 0;
        long totalBytes = 0L;
        byte[] buf = new byte[16384];
        while ((entry = zis.getNextEntry()) != null) {
            String name = entry.getName().replace('\\', '/');
            if (entry.isDirectory() || name.endsWith("/")) {
                zis.closeEntry();
                continue;
            }
            entryCount++;
            if (entryCount > MAX_BACKUP_FILES + 4) {
                throw new IOException("Backup archive exceeds entry limit");
            }
            if (!ModuleManifest.isSafeRelativePath(name)) {
                throw new IllegalArgumentException("Unsafe path in backup archive: " + name);
            }
            if (!seen.add(name)) {
                throw new IllegalArgumentException("Duplicate entry in backup archive: " + name);
            }
            if (BACKUP_INFO_ENTRY.equals(name)) {
                ByteArrayOutputStream infoBuf = new ByteArrayOutputStream();
                int n;
                while ((n = zis.read(buf)) > 0) {
                    if (infoBuf.size() + n > 65536) {
                        throw new IOException("backup_info.json exceeds size limit");
                    }
                    infoBuf.write(buf, 0, n);
                    totalBytes += n;
                }
                String text = new String(infoBuf.toByteArray(), StandardCharsets.UTF_8);
                if (!text.contains("\"format_version\"") || !text.contains("\"module_id\"")) {
                    throw new IllegalArgumentException("Invalid backup_info.json");
                }
                hasInfo = true;
            } else {
                if (name.startsWith(SAVES_DIR_NAME + "/")) {
                    saveCount++;
                }
                int n;
                while ((n = zis.read(buf)) > 0) {
                    totalBytes += n;
                    if (totalBytes > MAX_BACKUP_BYTES) {
                        throw new IOException("Backup archive exceeds size limit");
                    }
                }
            }
            zis.closeEntry();
        }
        if (!hasInfo || saveCount == 0) {
            throw new IllegalArgumentException("Backup archive is missing metadata or save files");
        }
        return saveCount;
    }

    private static void collectRegularFiles(File dir, String baseCanon, List<File> out, int depth) throws IOException {
        if (depth > 4) return;
        File[] children = dir.listFiles();
        if (children == null) return;
        for (File child : children) {
            if (out.size() >= MAX_BACKUP_FILES) return;
            String name = child.getName();
            if (name.startsWith(".") || name.endsWith(".tmp")) continue;
            String canon = child.getCanonicalPath();
            if (!canon.startsWith(baseCanon)) continue;
            // Reject symlinks whose canonical path differs from parent's canonical path + name.
            String expectedChildCanon = child.getParentFile().getCanonicalPath() + File.separator + name;
            if (!canon.equals(expectedChildCanon)) continue;
            if (child.isDirectory()) {
                collectRegularFiles(child, baseCanon, out, depth + 1);
            } else if (child.isFile()) {
                out.add(child);
            }
        }
    }

    private static void writeBytesEntry(ZipOutputStream zos, String name, byte[] data) throws IOException {
        ZipEntry entry = new ZipEntry(name);
        zos.putNextEntry(entry);
        zos.write(data);
        zos.closeEntry();
    }

    private static void writeFileEntry(ZipOutputStream zos, String name, File file) throws IOException {
        ZipEntry entry = new ZipEntry(name);
        long mod = file.lastModified();
        if (mod > 0L) {
            entry.setTime(mod);
        }
        zos.putNextEntry(entry);
        byte[] buf = new byte[32768];
        try (FileInputStream in = new FileInputStream(file)) {
            int n;
            while ((n = in.read(buf)) > 0) {
                zos.write(buf, 0, n);
            }
        }
        zos.closeEntry();
    }

    private static String buildBackupInfoJson(
            ModuleManifest manifest,
            int saveFileCount,
            boolean includedSettings,
            String exportedUtc) {
        return "{\n"
                + "  \"format_version\": " + BACKUP_FORMAT_VERSION + ",\n"
                + "  \"host_app_id\": \"" + escape(ModuleManifest.HOST_APP_ID) + "\",\n"
                + "  \"module_id\": \"" + escape(manifest.moduleId) + "\",\n"
                + "  \"game_code\": \"" + escape(manifest.gameCode) + "\",\n"
                + "  \"region\": \"" + escape(manifest.region) + "\",\n"
                + "  \"engine_version\": \"" + escape(manifest.engineVersion) + "\",\n"
                + "  \"save_file_count\": " + saveFileCount + ",\n"
                + "  \"included_settings\": " + includedSettings + ",\n"
                + "  \"exported_utc\": \"" + escape(exportedUtc) + "\"\n"
                + "}\n";
    }

    private static String escape(String s) {
        if (s == null) return "";
        StringBuilder sb = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"' || c == '\\') sb.append('\\');
            sb.append(c);
        }
        return sb.toString();
    }
}
