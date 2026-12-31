package io.github.nassct.ierecomp;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Local, advisory provenance for a module verified by ModuleStore following
 * preparation on this device. Never accepted from PC/external module bundles.
 * Absence, a legacy module or an unverified current kit means unknown, not
 * incompatible. No player data or source URI is accessed.
 */
final class PreparationOrigin {
    static final String FILE = ".preparation-origin";
    static final String PART = FILE + ".part";
    static final String CURRENT = "current";
    static final String DIFFERENT = "different";
    static final String UNKNOWN = "unknown";
    private static final String VERSION = "1";

    private final String kitSha, packId, manifestSha;

    private PreparationOrigin(String kitSha, String packId, String manifestSha) {
        this.kitSha = kitSha;
        this.packId = packId;
        this.manifestSha = manifestSha;
    }

    /** Verify the exact private ready directory and installed kit, not a supplied manifest claim. */
    static PreparationOrigin capture(File filesRoot, File staging, ModuleManifest manifest,
                                     File manifestFile, PrepareKit kit) throws IOException {
        if (kit == null) return null;
        File base = filesRoot.getCanonicalFile();
        if (!kitForRoot(base, kit)) throw new IOException("Preparation kit is not installed");
        File expected = new File(base, "prepare/" + kit.fingerprint() + "/" + manifest.gameId + "/module-" + manifest.moduleId);
        if (!expected.equals(expected.getCanonicalFile()) || !expected.equals(staging.getCanonicalFile())) {
            throw new IOException("Prepared output is not from the current kit workspace");
        }
        String pack = kit.installedPackId(manifest.gameId);
        if (!validHash(pack)) return null;
        return new PreparationOrigin(kit.fingerprint(), pack, ModuleStore.sha256File(manifestFile));
    }

    /** Metadata is written only after ModuleStore has finalized the verified module. */
    void record(File moduleDir) throws IOException {
        File root = moduleDir.getCanonicalFile();
        File out = new File(root, FILE), part = new File(root, PART);
        if (out.exists() || part.exists()) throw new IOException("Unexpected preparation metadata");
        try (FileOutputStream stream = new FileOutputStream(part)) {
            stream.write((VERSION + "\n" + kitSha + "\n" + packId + "\n" + manifestSha + "\n").getBytes(StandardCharsets.US_ASCII));
            stream.getFD().sync();
        }
        if (!part.renameTo(out)) throw new IOException("Cannot finalize preparation metadata");
    }

    static String status(File moduleDir, ModuleManifest manifest, PrepareKit current) {
        if (current == null || !current.isInstalled() || !validHash(current.fingerprint())) return UNKNOWN;
        String currentPack = current.installedPackId(manifest.gameId);
        if (!validHash(currentPack)) return UNKNOWN;
        try {
            File root = moduleDir.getCanonicalFile();
            File origin = new File(root, FILE), moduleJson = new File(root, ModuleStore.MANIFEST_FILE);
            if (!origin.getCanonicalFile().equals(origin) || !origin.isFile()
                    || !moduleJson.getCanonicalFile().equals(moduleJson) || !moduleJson.isFile()) return UNKNOWN;
            // Exactly four LF-terminated ASCII fields, bounded before allocating.
            byte[] bytes = new byte[200];
            int count = 0;
            try (FileInputStream in = new FileInputStream(origin)) {
                for (int n; count < bytes.length && (n = in.read(bytes, count, bytes.length-count)) > 0; ) count += n;
            }
            if (count != 197) return UNKNOWN; // 2 + 3 * 65
            String[] lines = new String(bytes, 0, count, StandardCharsets.US_ASCII).split("\n", -1);
            if (lines.length != 5 || !VERSION.equals(lines[0]) || !lines[4].isEmpty()
                    || !validHash(lines[1]) || !validHash(lines[2]) || !validHash(lines[3])
                    || !ModuleStore.sha256File(moduleJson).equals(lines[3])) return UNKNOWN;
            if (current.fingerprint().equals(lines[1])) {
                // A differing pack ID under the same archive pin indicates
                // inconsistency, not evidence of another authentic kit.
                return currentPack.equals(lines[2]) ? CURRENT : UNKNOWN;
            }
            return DIFFERENT;
        } catch (IOException | RuntimeException e) {
            return UNKNOWN;
        }
    }

    static boolean kitForRoot(File filesRoot, PrepareKit kit) throws IOException {
        if (kit == null || !kit.isInstalled() || !validHash(kit.fingerprint())) return false;
        File expected = new File(filesRoot.getCanonicalFile(), "kit/" + kit.fingerprint() + "/libie_compiler.so");
        return expected.equals(expected.getCanonicalFile()) && expected.equals(kit.library().getCanonicalFile());
    }

    private static boolean validHash(String text) {
        return text != null && text.matches("[0-9a-f]{64}");
    }
}
