package io.github.nassct.ierecomp;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.UUID;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Private game module repository for the single IE Recomp Android host app (roadmap 2.7.e,
 * decision 0010).
 *
 * Layout inside the host app's private files directory ({@code Context.getFilesDir()}):
 * <ul>
 *   <li>{@code modules/<module_id>/module.json} and unpacked read-only {@code lib<stem>.so},
 *       {@code game/<stem>.pak}, {@code game/achievements/...}</li>
 *   <li>{@code data/<module_id>/}: player saves, savestates, mods, settings (.ini) and logs
 *       (preserved across module updates and removals)</li>
 *   <li>{@code rollback/archive/<module_id>/<uuid>/}: previous compiled modules and archived
 *       automatic suspend states; retained until explicit future management</li>
 *   <li>{@code trusted_signers.txt}: player PC key fingerprints trusted on first import</li>
 * </ul>
 */
public final class ModuleStore {
    public static final String MODULES_DIR_NAME = "modules";
    public static final String DATA_DIR_NAME = "data";
    public static final String TRUSTED_SIGNERS_FILE = "trusted_signers.txt";
    public static final String MANIFEST_FILE = "module.json";
    public static final int MAX_BUNDLE_ENTRIES = 1024;
    public static final long MAX_BUNDLE_BYTES = 1024L * 1024L * 1024L; // 1 GiB uncompressed budget

    public static final class UntrustedSignerException extends IOException {
        private static final long serialVersionUID = 1L;
        public final String fingerprint;

        public UntrustedSignerException(String fingerprint) {
            super("Module signer fingerprint is not trusted yet: " + fingerprint);
            this.fingerprint = fingerprint;
        }
    }

    public static final class InstalledModule {
        public final ModuleManifest manifest;
        public final File moduleDir;
        public final File dataDir;
        public final File libraryFile;
        public final File pakFile;
        public final boolean compatible;
        public final String compatibilityMessage;

        public InstalledModule(
                ModuleManifest manifest,
                File moduleDir,
                File dataDir,
                File libraryFile,
                File pakFile,
                boolean compatible,
                String compatibilityMessage) {
            this.manifest = manifest;
            this.moduleDir = moduleDir;
            this.dataDir = dataDir;
            this.libraryFile = libraryFile;
            this.pakFile = pakFile;
            this.compatible = compatible;
            this.compatibilityMessage = compatibilityMessage == null ? "" : compatibilityMessage;
        }
    }

    private final File filesRoot;
    private final File modulesRoot;
    private final File dataRoot;
    private final File trustedSignersFile;
    private final String hostAppId;
    private final String engineVersion;
    private final String cpuAbi;
    private final String engine3dsVersion;

    public ModuleStore(File filesRoot, String engineVersion, String cpuAbi) {
        this(filesRoot, ModuleManifest.HOST_APP_ID, engineVersion, cpuAbi);
    }

    public ModuleStore(File filesRoot, String hostAppId, String engineVersion, String cpuAbi) {
        this(filesRoot, hostAppId, engineVersion, cpuAbi, "");
    }

    public ModuleStore(File filesRoot, String hostAppId, String engineVersion, String cpuAbi, String engine3dsVersion) {
        this.engine3dsVersion = engine3dsVersion;
        this.filesRoot = filesRoot;
        this.modulesRoot = new File(filesRoot, MODULES_DIR_NAME);
        this.dataRoot = new File(filesRoot, DATA_DIR_NAME);
        this.trustedSignersFile = new File(filesRoot, TRUSTED_SIGNERS_FILE);
        this.hostAppId = hostAppId == null ? ModuleManifest.HOST_APP_ID : hostAppId;
        this.engineVersion = engineVersion == null ? "" : engineVersion;
        this.cpuAbi = cpuAbi == null ? "arm64-v8a" : cpuAbi;
    }

    public File getModulesRoot() {
        return modulesRoot;
    }

    public File getDataDirFor(String moduleId) {
        if (!ModuleManifest.isSafeModuleId(moduleId)) {
            throw new IllegalArgumentException("Invalid module_id: " + moduleId);
        }
        return new File(dataRoot, moduleId);
    }

    public Set<String> getTrustedSigners() throws IOException {
        Set<String> out = new HashSet<String>();
        if (!trustedSignersFile.isFile()) return out;
        try (BufferedReader br = new BufferedReader(
                new InputStreamReader(new FileInputStream(trustedSignersFile), StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) {
                String trimmed = line.trim().toLowerCase(Locale.ROOT);
                if (ModuleManifest.isValidSha256Hex(trimmed)) {
                    out.add(trimmed);
                }
            }
        }
        return out;
    }

    public void trustSigner(String fingerprint) throws IOException {
        String normalized = fingerprint == null ? "" : fingerprint.trim().toLowerCase(Locale.ROOT);
        if (!ModuleManifest.isValidSha256Hex(normalized)) {
            throw new IllegalArgumentException("Invalid SHA-256 signer fingerprint");
        }
        Set<String> existing = getTrustedSigners();
        if (existing.contains(normalized)) return;
        existing.add(normalized);
        if (!filesRoot.isDirectory() && !filesRoot.mkdirs()) {
            throw new IOException("Cannot create app files directory");
        }
        List<String> sorted = new ArrayList<String>(existing);
        Collections.sort(sorted);
        StringBuilder sb = new StringBuilder();
        for (String fp : sorted) {
            sb.append(fp).append('\n');
        }
        try (FileOutputStream out = new FileOutputStream(trustedSignersFile)) {
            out.write(sb.toString().getBytes(StandardCharsets.UTF_8));
        }
    }

    /**
     * Installs and validates a {@code .iemod} or {@code .zip} module bundle from {@code zipStream}.
     * Rejects Zip Slip entries, invalid manifests, ABI/engine mismatches, SHA-256 mismatches,
     * and untrusted signers; sets the extracted {@code .so} read-only before committing.
     */
    public InstalledModule installFromZip(InputStream zipStream, boolean trustNewSigner) throws IOException {
        return installFromZipMatching(zipStream, trustNewSigner, null, null, null);
    }

    /** The scanned PC announced these exact fields. Check them before replacing a module
     * or recording a new signer. A null expected field is used only for a plain file import. */
    public InstalledModule installFromZipMatching(InputStream zipStream, boolean trustNewSigner,
            String expectedGameCode, String expectedVersion, String expectedSigner) throws IOException {
        if (!modulesRoot.isDirectory() && !modulesRoot.mkdirs()) {
            throw new IOException("Cannot create modules directory");
        }
        File staging = new File(modulesRoot, ".staging-" + UUID.randomUUID().toString());
        if (!staging.mkdirs()) {
            throw new IOException("Cannot create staging directory");
        }
        boolean committed = false;
        try {
            String stagingCanon = staging.getCanonicalPath() + File.separator;
            ZipInputStream zis = new ZipInputStream(zipStream);
            ZipEntry entry;
            int fileCount = 0;
            long totalBytes = 0L;
            Set<String> seen = new HashSet<String>();
            while ((entry = zis.getNextEntry()) != null) {
                String name = entry.getName().replace('\\', '/');
                if (entry.isDirectory() || name.endsWith("/")) {
                    zis.closeEntry();
                    continue;
                }
                if (fileCount >= MAX_BUNDLE_ENTRIES) {
                    throw new IOException("Module archive exceeds entry count limit");
                }
                if (!ModuleManifest.isSafeRelativePath(name)) {
                    throw new IllegalArgumentException("Unsafe path in module bundle: " + name);
                }
                if (!seen.add(name)) {
                    throw new IllegalArgumentException("Duplicate entry in module bundle: " + name);
                }
                File dst = new File(staging, name);
                if (!dst.getCanonicalPath().startsWith(stagingCanon)) {
                    throw new IllegalArgumentException("Zip entry escapes module directory: " + name);
                }
                File parent = dst.getParentFile();
                if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
                    throw new IOException("Cannot create parent folder for " + name);
                }
                if (MANIFEST_FILE.equals(name)) {
                    byte[] bytes = readLimited(zis, ModuleManifest.MAX_MANIFEST_BYTES);
                    totalBytes += bytes.length;
                    if (totalBytes > MAX_BUNDLE_BYTES) {
                        throw new IOException("Module archive exceeds uncompressed size limit");
                    }
                    try (FileOutputStream out = new FileOutputStream(dst)) {
                        out.write(bytes);
                    }
                } else {
                    totalBytes += copyStreamLimited(zis, dst, MAX_BUNDLE_BYTES - totalBytes);
                }
                fileCount++;
                zis.closeEntry();
            }
            if (fileCount == 0) {
                throw new IllegalArgumentException("Module archive is empty or not a valid zip");
            }
            InstalledModule result = verifyAndCommitStaging(staging, trustNewSigner, expectedGameCode, expectedVersion, expectedSigner);
            committed = true;
            return result;
        } finally {
            if (!committed) {
                deleteTreeForceWritable(staging);
            }
        }
    }

    /**
     * Installs a module from a standalone {@code .so} shared library + {@code module.json}
     * manifest (and optional {@code .pak} data file), enforcing identical integrity, ABI, engine,
     * signer and read-only checks.
     */
    public InstalledModule installFromSharedLibrary(
            File soFile, File manifestFile, File optionalPakFile, boolean trustNewSigner) throws IOException {
        if (soFile == null || !soFile.isFile()) {
            throw new IllegalArgumentException("Shared library file is absent");
        }
        if (manifestFile == null || !manifestFile.isFile()) {
            throw new IllegalArgumentException("module.json manifest file is absent");
        }
        ModuleManifest manifest = ModuleManifest.readFile(manifestFile);
        manifest.validate(engineVersion, cpuAbi, engine3dsVersion);

        if (!modulesRoot.isDirectory() && !modulesRoot.mkdirs()) {
            throw new IOException("Cannot create modules directory");
        }
        File staging = new File(modulesRoot, ".staging-" + UUID.randomUUID().toString());
        if (!staging.mkdirs()) {
            throw new IOException("Cannot create staging directory");
        }
        boolean committed = false;
        try {
            copyFile(manifestFile, new File(staging, MANIFEST_FILE));
            File stagedLib = new File(staging, manifest.library);
            copyFile(soFile, stagedLib);
            if (!manifest.pak.isEmpty()) {
                if (optionalPakFile == null || !optionalPakFile.isFile()) {
                    throw new IllegalArgumentException("Manifest requires data package: " + manifest.pak);
                }
                copyFile(optionalPakFile, new File(staging, manifest.pak));
            }
            InstalledModule result = verifyAndCommitStaging(staging, trustNewSigner);
            committed = true;
            return result;
        } finally {
            if (!committed) {
                deleteTreeForceWritable(staging);
            }
        }
    }

    /**
     * Installs a module made on this phone by {@link PhonePreparer}, with the same checks. It is
     * checked where it is, then moved: if the app is ended meanwhile, it is still there.
     */
    public InstalledModule installPrepared(File module) throws IOException {
        return installPrepared(module, null);
    }

    /** Consume only the current authenticated kit's namespace. The legacy
     * overload is retained for explicit imports/tests and records no origin. */
    public InstalledModule installPrepared(File module, PrepareKit kit) throws IOException {
        if (!modulesRoot.isDirectory() && !modulesRoot.mkdirs()) {
            throw new IOException("Cannot create modules directory");
        }
        // Unconfirmed automatic consumption can only install a fresh module.
        return verifyAndCommitStaging(module, false, null, null, null, kit, kit != null, null);
    }

    /**
     * Exact edition and replacement approval captured by the launcher.
     * Null old digest means fresh install ONLY; a nonempty digest permits
     * replacing only that exact prior manifest, rechecked under GameSession
     * after crash recovery. Neither a stale activity nor another import can
     * silently change the target after confirmation.
     */
    public InstalledModule installPrepared(File module, PrepareKit kit, String expectedCode,
                                           String expectedPriorManifestSha) throws IOException {
        if (kit == null || expectedCode == null || !expectedCode.matches("[A-Z0-9]{4}")
                || (expectedPriorManifestSha != null && !expectedPriorManifestSha.matches("[0-9a-f]{64}"))) {
            throw new IllegalArgumentException("Invalid preparation approval");
        }
        if (!modulesRoot.isDirectory() && !modulesRoot.mkdirs()) throw new IOException("Cannot create modules directory");
        return verifyAndCommitStaging(module, false, expectedCode, null, null, kit, true, expectedPriorManifestSha);
    }

    /** Advisory only: never changes compatibility, launch eligibility or data. */
    public String preparationOriginStatus(String moduleId, PrepareKit current) {
        if (!ModuleManifest.isSafeModuleId(moduleId)) return PreparationOrigin.UNKNOWN;
        try {
            if (!PreparationOrigin.kitForRoot(filesRoot, current)) return PreparationOrigin.UNKNOWN;
            File base = new File(filesRoot.getCanonicalFile(), MODULES_DIR_NAME);
            File dir = new File(base, moduleId);
            if (!dir.getCanonicalFile().equals(dir)) return PreparationOrigin.UNKNOWN;
            ModuleManifest manifest = ModuleManifest.readFile(new File(dir, MANIFEST_FILE));
            if (!moduleId.equals(manifest.moduleId)) return PreparationOrigin.UNKNOWN;
            return PreparationOrigin.status(dir, manifest, current);
        } catch (IOException | RuntimeException e) {
            return PreparationOrigin.UNKNOWN;
        }
    }

    /** A prepared module that can never be installed. */
    public void discardPrepared(File module) {
        deleteTreeForceWritable(module);
    }

    /** Worker-only recovery. No history is deleted; a pending job whose game
     * lease is held is left alone. Callers can surface the recovery failure. */
    public void recoverPendingReplacements() throws IOException {
        ModuleReplacement replacement = new ModuleReplacement(filesRoot);
        if (!replacement.hasPending()) return;
        try (GameSession lease = GameSession.acquire(filesRoot)) {
            if (lease == null) throw new IOException("Close the game before recovering its previous module");
            replacement.recoverAll();
        }
    }

    public List<InstalledModule> listInstalled() {
        try { recoverPendingReplacements(); } catch (IOException ignored) {
            // Keep exposing any installed modules; the explicit recovery and
            // launch path report failures rather than losing archived data.
        }
        List<InstalledModule> out = new ArrayList<InstalledModule>();
        File[] children = modulesRoot.listFiles();
        if (children == null) return out;
        for (File dir : children) {
            if (!dir.isDirectory()) continue;
            String id = dir.getName();
            if (!ModuleManifest.isSafeModuleId(id)) continue;
            File manifestFile = new File(dir, MANIFEST_FILE);
            if (!manifestFile.isFile()) continue;
            try {
                ModuleManifest m = ModuleManifest.readFile(manifestFile);
                if (!id.equals(m.moduleId)) continue;
                boolean compat = true;
                String msg = "";
                try {
                    m.validate(engineVersion, cpuAbi, engine3dsVersion);
                } catch (IllegalArgumentException ex) {
                    compat = false;
                    msg = ex.getMessage();
                }
                File libFile = new File(dir, m.library);
                File pakFile = m.pak.isEmpty() ? null : new File(dir, m.pak);
                if (!libFile.isFile()) {
                    compat = false;
                    msg = "Module library file is absent";
                }
                out.add(new InstalledModule(m, dir, getDataDirFor(id), libFile, pakFile, compat, msg));
            } catch (Exception ignored) {
                // Ignore incomplete/corrupted module folders during library enumeration.
            }
        }
        Collections.sort(out, new Comparator<InstalledModule>() {
            @Override
            public int compare(InstalledModule a, InstalledModule b) {
                return a.manifest.moduleId.compareTo(b.manifest.moduleId);
            }
        });
        return out;
    }

    /**
     * Re-validates an installed module right before launching {@code GameActivity}: checks
     * {@code module.json}, engine/ABI compatibility, path containment, read-only permission on the
     * {@code .so}, and SHA-256 integrity, then returns a {@link GameLaunchConfig} preserving
     * mobile defaults ({@code suspend_state = true}, {@code layout = phone}).
     */
    public GameLaunchConfig prepareLaunch(String moduleId) throws IOException {
        recoverPendingReplacements();
        if (!ModuleManifest.isSafeModuleId(moduleId)) {
            throw new IllegalArgumentException("Invalid module_id: " + moduleId);
        }
        File moduleDir = new File(modulesRoot, moduleId);
        File manifestFile = new File(moduleDir, MANIFEST_FILE);
        if (!manifestFile.isFile()) {
            throw new IOException("Module is not installed: " + moduleId);
        }
        ModuleManifest m = ModuleManifest.readFile(manifestFile);
        m.validate(engineVersion, cpuAbi, engine3dsVersion);
        if (!moduleId.equals(m.moduleId)) {
            throw new IllegalArgumentException("Manifest module_id mismatch");
        }
        File libFile = new File(moduleDir, m.library);
        String moduleCanon = moduleDir.getCanonicalPath() + File.separator;
        if (!libFile.isFile() || !libFile.getCanonicalPath().startsWith(moduleCanon)) {
            throw new IOException("Module library is absent or outside module directory");
        }
        verifyElfMagic(libFile);
        enforceReadOnly(libFile);
        String actualLibSha = sha256File(libFile);
        if (!actualLibSha.equals(m.librarySha256)) {
            throw new IOException("Module library SHA-256 verification mismatch");
        }
        String pakPath = "";
        if (!m.pak.isEmpty()) {
            File pakFile = new File(moduleDir, m.pak);
            if (!pakFile.isFile() || !pakFile.getCanonicalPath().startsWith(moduleCanon)) {
                throw new IOException("Module data package is absent or outside module directory");
            }
            pakPath = pakFile.getCanonicalPath();
        }
        File dataDir = getDataDirFor(moduleId);
        if (!dataDir.isDirectory() && !dataDir.mkdirs()) {
            throw new IOException("Cannot create player data directory");
        }
        GameLaunchConfig config = new GameLaunchConfig(
                hostAppId,
                m.engineVersion,
                cpuAbi,
                moduleId,
                m.gameCode,
                moduleDir.getCanonicalPath(),
                dataDir.getCanonicalPath(),
                libFile.getCanonicalPath(),
                pakPath,
                GameLaunchConfig.DEFAULT_SUSPEND_STATE,
                GameLaunchConfig.DEFAULT_TOUCH_LAYOUT,
                GameLaunchConfig.DEFAULT_TOUCH_CONTROLS,
                GameLaunchConfig.DEFAULT_RESOLUTION_3D,
                m.engine, m.cartridgeSha256);
        if (!m.is3ds()) config.ensureDefaultSettingsFile();
        return config;
    }

    /**
     * The player removed this game: what its preparation on the phone kept for the next one goes
     * too, whatever the kit (PhonePreparer). Not while a game is being prepared.
     */
    public void forgetCompiled(String moduleId) {
        if (!ModuleManifest.isSafeModuleId(moduleId)) return;
        try {
            File[] kits = new File(filesRoot.getCanonicalFile(), "prepare").listFiles();
            if (kits == null) return;
            for (File older : kits) {
                File[] works = ModuleManifest.isValidSha256Hex(older.getName()) ? older.listFiles() : null;
                if (works == null) continue;
                for (File work : works) {
                    File made = new File(work, "obj/" + moduleId);
                    if (made.isDirectory() && made.getCanonicalFile().equals(made)) deleteTreeForceWritable(made);
                }
            }
        } catch (IOException ignored) {
            // Only room is lost.
        }
    }

    /**
     * The player prepares again a game this very kit already made: something is wrong with it, so
     * nothing compiled for it is trusted. Once for each installed module: a second try cut short
     * goes on from what it compiled. After an update the kit is another one: nothing goes.
     */
    public void forgetCompiledWith(String gameCode, PrepareKit kit) {
        try {
            File[] modules = gameCode == null ? null : modulesRoot.listFiles();
            if (modules == null) return;
            for (File module : modules) {
                String id = module.getName();
                if (!PreparationOrigin.CURRENT.equals(preparationOriginStatus(id, kit))) continue;
                ModuleManifest manifest = ModuleManifest.readFile(new File(module, MANIFEST_FILE));
                if (!gameCode.equals(manifest.gameCode) || !ModuleManifest.isSafeModuleId(manifest.gameId)) continue;
                File work = new File(filesRoot.getCanonicalFile(), "prepare/" + kit.fingerprint() + "/" + manifest.gameId);
                File made = new File(work, "obj/" + id), done = new File(work, "again-" + id);
                if (!made.isDirectory() || !made.getCanonicalFile().equals(made)) continue;
                // Which installation it was done for: its date names it, and is compared to no other.
                long installed = new File(module, PreparationOrigin.FILE).lastModified();
                if (done.length() == 8) {
                    try (java.io.DataInputStream in = new java.io.DataInputStream(new FileInputStream(done))) {
                        if (in.readLong() == installed) continue;
                    }
                }
                if (!deleteTreeForceWritable(made)) continue;
                try (java.io.DataOutputStream out = new java.io.DataOutputStream(new FileOutputStream(done))) {
                    out.writeLong(installed);
                }
            }
        } catch (IOException | RuntimeException ignored) {
            // Each object is still checked before it is used.
        }
    }

    /** Removes a module's binaries/data pack; preserves player saves by default (decision 0010). */
    public boolean removeModule(String moduleId, boolean deletePlayerData) {
        if (!ModuleManifest.isSafeModuleId(moduleId)) return false;
        try { recoverPendingReplacements(); } catch (IOException ignored) { return false; }
        File moduleDir = new File(modulesRoot, moduleId);
        boolean removed = moduleDir.exists() && deleteTreeForceWritable(moduleDir);
        if (deletePlayerData) {
            File dataDir = new File(dataRoot, moduleId);
            deleteTreeForceWritable(dataDir);
        }
        return removed;
    }

    /**
     * Returns true when a suspend-state (quick-resume slot 0) exists for {@code moduleId} in
     * {@code data/<module_id>/savestates/} (including any {@code mods-*} subdirectory).
     */
    public boolean hasSuspendState(String moduleId) {
        return getSuspendStateLastModified(moduleId) > 0L;
    }

    /**
     * Returns the newest modification timestamp (epoch ms) among slot-0 suspend states for
     * {@code moduleId}, or {@code 0L} when no quick-resume state exists.
     */
    public long getSuspendStateLastModified(String moduleId) {
        if (!ModuleManifest.isSafeModuleId(moduleId)) return 0L;
        File statesDir = new File(getDataDirFor(moduleId), "savestates");
        if (!statesDir.isDirectory()) return 0L;
        List<File> slot0 = new ArrayList<File>();
        collectSuspendStateFiles(statesDir, slot0, false);
        long newest = 0L;
        for (File f : slot0) {
            long m = f.lastModified();
            if (m > newest) newest = m;
        }
        return newest > 0L ? newest : (slot0.isEmpty() ? 0L : 1L);
    }

    /**
     * Safely deletes only slot-0 suspend states ({@code *-slot0.state} and their {@code .png} /
     * {@code .txt} / {@code .save} sidecars) for {@code moduleId}. Never touches manual savestates (slots 1–9)
     * or in-game cartridge saves ({@code saves/}).
     */
    public int clearSuspendStates(String moduleId) {
        if (!ModuleManifest.isSafeModuleId(moduleId)) return 0;
        File statesDir = new File(getDataDirFor(moduleId), "savestates");
        if (!statesDir.isDirectory()) return 0;
        List<File> targets = new ArrayList<File>();
        collectSuspendStateFiles(statesDir, targets, true);
        int deleted = 0;
        for (File f : targets) {
            if (f.isFile() && f.delete()) {
                deleted++;
            }
        }
        return deleted;
    }

    /**
     * Removes orphaned partial-import staging folders, and puts back a legacy
     * module stopped between its two renames. Never deletes a retained legacy
     * backup or the new rollback history. Call only when no install is active.
     */
    public int cleanupOrphanedTempDirs() {
        try { recoverPendingReplacements(); } catch (IOException ignored) { return 0; }
        File[] children = modulesRoot.listFiles();
        if (children == null) return 0;
        int cleaned = 0;
        for (File child : children) {
            String name = child.getName();
            if (child.isDirectory() && name.startsWith(".backup-")) {
                if (name.matches("\\.backup-.+-[0-9a-f-]{36}")) {
                    String id = name.substring(8, name.length() - 37);
                    if (ModuleManifest.isSafeModuleId(id)) {
                        File target = new File(modulesRoot, id);
                        if (!target.exists()) child.renameTo(target);
                    }
                }
                // Failed restoration, an existing target, or an unknown
                // legacy backup name: keep the previous bytes, never prune.
                continue;
            }
            if (child.isDirectory() && name.startsWith(".staging-")) {
                if (deleteTreeForceWritable(child)) cleaned++;
            }
        }
        return cleaned;
    }

    private static void collectSuspendStateFiles(File statesDir, List<File> out, boolean includeSidecars) {
        scanSuspendDir(statesDir, out, includeSidecars);
        File[] children = statesDir.listFiles();
        if (children == null) return;
        for (File sub : children) {
            if (sub.isDirectory() && sub.getName().startsWith("mods-")) {
                scanSuspendDir(sub, out, includeSidecars);
            }
        }
    }

    private static void scanSuspendDir(File dir, List<File> out, boolean includeSidecars) {
        File[] files = dir.listFiles();
        if (files == null) return;
        for (File f : files) {
            if (!f.isFile()) continue;
            String name = f.getName();
            if (name.endsWith("-slot0.state")) {
                out.add(f);
            } else if (includeSidecars
                    && (name.endsWith("-slot0.state.png") || name.endsWith("-slot0.state.txt")
                            || name.endsWith("-slot0.state.save"))) {
                out.add(f);
            }
        }
    }

    private InstalledModule verifyAndCommitStaging(File staging, boolean trustNewSigner) throws IOException {
        return verifyAndCommitStaging(staging, trustNewSigner, null, null, null);
    }

    private InstalledModule verifyAndCommitStaging(File staging, boolean trustNewSigner,
            String expectedGameCode, String expectedVersion, String expectedSigner) throws IOException {
        return verifyAndCommitStaging(staging, trustNewSigner, expectedGameCode, expectedVersion, expectedSigner, null, false, null);
    }

    private InstalledModule verifyAndCommitStaging(File staging, boolean trustNewSigner,
            String expectedGameCode, String expectedVersion, String expectedSigner, PrepareKit originKit,
            boolean exactReplacement, String expectedPriorManifestSha) throws IOException {
        if (new File(staging, PreparationOrigin.FILE).exists() || new File(staging, PreparationOrigin.PART).exists()) {
            throw new IllegalArgumentException("Reserved private preparation metadata in module bundle");
        }
        File manifestFile = new File(staging, MANIFEST_FILE);
        if (!manifestFile.isFile()) {
            throw new IllegalArgumentException("module.json is absent from module bundle");
        }
        ModuleManifest manifest = ModuleManifest.readFile(manifestFile);
        manifest.validate(engineVersion, cpuAbi, engine3dsVersion);
        if ((expectedGameCode != null && !manifest.gameCode.equals(expectedGameCode))
                || (expectedVersion != null && !manifest.engineVersion.equals(expectedVersion))
                || (expectedSigner != null && !manifest.signerFingerprint.equalsIgnoreCase(expectedSigner))) {
            throw new IllegalArgumentException("Module manifest does not match the confirmed offer");
        }

        if (manifest.is3ds()) {
            // No cartridge or assets in the module bundle. The only payloads
            // allowed here are its own executable code and optional achievements.
            validate3dsBundleFiles(staging, staging, manifest);
        }

        // Verify library and pak integrity BEFORE checking or persisting any TOFU signer key.
        String stagingCanon = staging.getCanonicalPath() + File.separator;
        File stagedLib = new File(staging, manifest.library);
        if (!stagedLib.isFile() || !stagedLib.getCanonicalPath().startsWith(stagingCanon)) {
            throw new IllegalArgumentException("Declared module library is absent: " + manifest.library);
        }
        verifyElfMagic(stagedLib);
        String actualLibSha = sha256File(stagedLib);
        if (!actualLibSha.equals(manifest.librarySha256)) {
            throw new IOException("Library SHA-256 mismatch (expected " + manifest.librarySha256
                    + ", got " + actualLibSha + ")");
        }
        if (!manifest.pak.isEmpty()) {
            File stagedPak = new File(staging, manifest.pak);
            if (!stagedPak.isFile() || !stagedPak.getCanonicalPath().startsWith(stagingCanon)) {
                throw new IllegalArgumentException("Declared data package is absent: " + manifest.pak);
            }
            String actualPakSha = sha256File(stagedPak);
            if (!actualPakSha.equals(manifest.pakSha256)) {
                throw new IOException("Data package SHA-256 mismatch");
            }
        }
        if (!manifest.achievements.isEmpty()) {
            File stagedAch = new File(staging, manifest.achievements);
            if (!stagedAch.isFile() || !stagedAch.getCanonicalPath().startsWith(stagingCanon)) {
                throw new IllegalArgumentException("Declared achievements file is absent: " + manifest.achievements);
            }
        }

        // Trust-on-first-use signer check: only persist after all integrity checks have passed.
        boolean recordSigner = false;
        if (!manifest.signerFingerprint.isEmpty()) {
            Set<String> trusted = getTrustedSigners();
            if (!trusted.contains(manifest.signerFingerprint)) {
                if (!trustNewSigner) {
                    throw new UntrustedSignerException(manifest.signerFingerprint);
                }
                recordSigner = true;
            }
        }

        // Capture only after all declared payload hashes and signer checks.
        PreparationOrigin preparedOrigin = PreparationOrigin.capture(filesRoot, staging, manifest, manifestFile, originKit);
        // Android 14+ safer dynamic code loading: shared library MUST be read-only before loading.
        enforceReadOnly(stagedLib);

        // The same process-independent lease used by GameActivity prevents
        // moving any automatic state while a game could be writing it, and
        // serializes the final commit across launcher/host processes.
        try (GameSession lease = GameSession.acquire(filesRoot)) {
            if (lease == null) throw new IOException("Close the game before replacing a module");
            ModuleReplacement replacement = new ModuleReplacement(filesRoot);
            replacement.recoverAll();
            File target = new File(modulesRoot.getCanonicalFile(), manifest.moduleId);
            if (!target.getCanonicalFile().equals(target)) throw new IOException("Invalid module target");
            if (exactReplacement) {
                if (expectedPriorManifestSha == null) {
                    if (target.exists()) throw new IOException("prepare.reprepareRequired");
                } else {
                    File previous = new File(target, MANIFEST_FILE);
                    if (!previous.getCanonicalFile().equals(previous) || !previous.isFile()
                            || previous.length() > ModuleManifest.MAX_MANIFEST_BYTES
                            || !sha256File(previous).equals(expectedPriorManifestSha)) {
                        throw new IOException("prepare.reprepareConfirmAgain");
                    }
                    ModuleManifest old = ModuleManifest.readFile(previous);
                    if (!old.moduleId.equals(manifest.moduleId) || !old.gameCode.equals(manifest.gameCode)) {
                        throw new IOException("prepare.reprepareConfirmAgain");
                    }
                }
            }
            if (target.exists()) {
                replacement.replace(staging.getCanonicalFile(), target, manifest.moduleId);
            } else if (!staging.renameTo(target)) {
                throw new IOException("Cannot finalize module install");
            }
            if (preparedOrigin != null) {
                try { preparedOrigin.record(target); }
                catch (IOException ignored) {
                    // Metadata is advisory. A verified installed module still works;
                    // a crash/write failure is reported as unknown, never guessed.
                }
            }
            if (recordSigner) trustSigner(manifest.signerFingerprint);
            File dataDir = getDataDirFor(manifest.moduleId);
            if (!dataDir.isDirectory()) dataDir.mkdirs();
            File finalLib = new File(target, manifest.library);
            enforceReadOnly(finalLib);
            File finalPak = manifest.pak.isEmpty() ? null : new File(target, manifest.pak);
            return new InstalledModule(manifest, target, dataDir, finalLib, finalPak, true, "");
        }
    }

    public static void enforceReadOnly(File file) throws IOException {
        file.setReadable(true, false);
        if (!file.setWritable(false, false) && file.canWrite()) {
            throw new IOException("Cannot set read-only permissions on " + file.getAbsolutePath());
        }
    }

    private static void validate3dsBundleFiles(File root, File dir, ModuleManifest manifest) throws IOException {
        File[] entries = dir.listFiles();
        if (entries == null) throw new IOException("Cannot read module bundle");
        for (File entry : entries) {
            String rel = root.toURI().relativize(entry.toURI()).getPath();
            if (entry.isDirectory()) {
                validate3dsBundleFiles(root, entry, manifest);
            } else if (!MANIFEST_FILE.equals(rel) && !manifest.library.equals(rel)
                    && !manifest.achievements.equals(rel)) {
                throw new IllegalArgumentException("Unexpected file in 3DS module bundle: " + rel);
            }
        }
    }

    public static String sha256File(File file) throws IOException {
        MessageDigest md;
        try {
            md = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IOException("SHA-256 unavailable", e);
        }
        byte[] buf = new byte[65536];
        try (FileInputStream in = new FileInputStream(file)) {
            int n;
            while ((n = in.read(buf)) > 0) {
                md.update(buf, 0, n);
            }
        }
        byte[] digest = md.digest();
        char[] hex = new char[digest.length * 2];
        final char[] digits = "0123456789abcdef".toCharArray();
        for (int i = 0; i < digest.length; i++) {
            int b = digest[i] & 0xFF;
            hex[i * 2] = digits[b >>> 4];
            hex[i * 2 + 1] = digits[b & 0x0F];
        }
        return new String(hex);
    }

    private static byte[] readLimited(InputStream in, int limit) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int n;
        while ((n = in.read(buf)) > 0) {
            if (out.size() + n > limit) {
                throw new IOException("File exceeds maximum allowed size");
            }
            out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    public static void verifyElfMagic(File soFile) throws IOException {
        byte[] magic = new byte[4];
        int got = 0;
        try (FileInputStream in = new FileInputStream(soFile)) {
            while (got < 4) {
                int n = in.read(magic, got, 4 - got);
                if (n < 0) break;
                got += n;
            }
        }
        if (got != 4 || magic[0] != 0x7F || magic[1] != 'E' || magic[2] != 'L' || magic[3] != 'F') {
            throw new IllegalArgumentException("Module library is not a valid ELF shared object");
        }
    }

    private static long copyStreamLimited(InputStream in, File dst, long remaining) throws IOException {
        byte[] buf = new byte[65536];
        long written = 0L;
        try (FileOutputStream out = new FileOutputStream(dst)) {
            int n;
            while ((n = in.read(buf)) > 0) {
                if (n > remaining - written) {
                    throw new IOException("Module archive exceeds uncompressed size limit");
                }
                out.write(buf, 0, n);
                written += n;
            }
        }
        return written;
    }

    private static void copyFile(File src, File dst) throws IOException {
        File parent = dst.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            throw new IOException("Cannot create parent folder for " + dst.getAbsolutePath());
        }
        try (FileInputStream in = new FileInputStream(src)) {
            copyStreamLimited(in, dst, MAX_BUNDLE_BYTES);
        }
    }

    static boolean deleteTreeForceWritable(File node) {
        if (node == null || !node.exists()) return true;
        node.setWritable(true, true);
        if (node.isDirectory()) {
            File[] children = node.listFiles();
            if (children != null) {
                for (File child : children) {
                    deleteTreeForceWritable(child);
                }
            }
        }
        return node.delete();
    }
}
