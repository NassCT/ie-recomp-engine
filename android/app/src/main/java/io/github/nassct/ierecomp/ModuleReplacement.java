package io.github.nassct.ierecomp;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.Set;
import java.util.List;
import java.util.UUID;

/**
 * Non-destructive replacement transaction in the app-private filesystem.
 * Caller holds the GameSession lease, excluding both live gameplay and other
 * replacements. All renames remain on the same filesystem; no saved data or
 * previous compiled module is deleted or overwritten.
 *
 * rollback/.pending-<module-id>-<uuid> is the journal. It exists before the
 * first move. Once the new module is in place (or the old one restored), the
 * directory is renamed atomically into rollback/archive/<module-id>/<uuid>.
 * Recovery needs no untrusted names, serialized paths or timestamps:
 * - target absent, old-module present: restore old module and suspend files;
 * - target present, old-module absent: old module never moved or was restored;
 * - both present: replacement committed, preserve previous module + suspend.
 * Archived suspend conflicts are kept, never written over a current state.
 */
final class ModuleReplacement {
    private static final String ROOT = "rollback";
    private static final String PENDING = ".pending-";
    private static final String OLD = "old-module";
    private static final String SUSPEND = "suspend";
    private static final String ARCHIVE = "archive";

    private final File filesRoot, rollbackRoot;

    ModuleReplacement(File filesRoot) throws IOException {
        this.filesRoot = filesRoot.getCanonicalFile();
        this.rollbackRoot = new File(this.filesRoot, ROOT);
    }

    /** Fast path: no history traversal. */
    boolean hasPending() throws IOException {
        if (!rollbackRoot.exists()) return false;
        requireDirectory(rollbackRoot);
        File[] entries = rollbackRoot.listFiles();
        if (entries == null) throw new IOException("Cannot inspect previous module replacements");
        for (File entry : entries) if (entry.getName().startsWith(PENDING)) return true;
        return false;
    }

    /** Must be called under the GameSession lease, before a new replacement. */
    void recoverAll() throws IOException {
        if (!hasPending()) return;
        File[] entries = rollbackRoot.listFiles();
        if (entries == null) throw new IOException("Cannot inspect previous module replacements");
        File pending = null;
        for (File entry : entries) {
            if (!entry.getName().startsWith(PENDING)) continue;
            if (pending != null) throw new IOException("Multiple incomplete module replacement journals");
            pending = entry;
        }
        if (pending != null) {
            requireDirectory(pending);
            recover(parse(pending));
        }
    }

    /** Commit a previously validated staging directory and retain the prior build. */
    void replace(File staging, File target, String moduleId) throws IOException {
        if (!target.equals(target(moduleId)) || !target.isDirectory()
                || !target.getCanonicalFile().equals(target)) {
            throw new IOException("Invalid module replacement target");
        }
        ensureDirectory(rollbackRoot);
        String id = UUID.randomUUID().toString();
        File history = history(moduleId);
        ensureDirectory(history);
        // Pre-create archive parent and validate suspend paths before any moves.
        List<File> automatic = suspendFiles(suspendRoot(moduleId));
        File pending = new File(rollbackRoot, PENDING + moduleId + "-" + id);
        if (!pending.mkdir()) throw new IOException("Cannot start module replacement journal");
        Transaction journal = new Transaction(moduleId, id, pending);
        boolean committed = false;
        try {
            for (File source : automatic) moveSuspend(source, suspendRoot(moduleId), journal.suspend);
            move(target, journal.oldModule);
            move(staging, target);
            committed = true;
            // After this rename, target is the complete new module. The whole
            // previous module and its suspend files remain in private history.
            finalizeJournal(journal);
        } catch (IOException | RuntimeException error) {
            // Recover according to durable rename state. If another I/O failure
            // prevents recovery, keep the pending journal for the next launch.
            try {
                recover(journal);
                if (committed) return;
            } catch (IOException | RuntimeException recovery) {
                error.addSuppressed(recovery);
            }
            throw error;
        }
    }

    private void recover(Transaction journal) throws IOException {
        File target = target(journal.moduleId);
        boolean targetExists = target.exists();
        boolean oldExists = journal.oldModule.exists();
        if (targetExists) requireDirectory(target);
        if (oldExists) requireDirectory(journal.oldModule);
        if (!targetExists && !oldExists) throw new IOException("Module replacement needs recovery: missing both modules");
        if (!targetExists) {
            move(journal.oldModule, target);
            oldExists = false;
        }
        if (!oldExists) {
            // Replacement did not commit, or the rollback already restored
            // the old module before the app was killed a second time.
            File destination = suspendRoot(journal.moduleId);
            List<File> archived = suspendFiles(journal.suspend);
            Set<String> conflicting = new HashSet<>();
            for (File source : archived) {
                File original = relativeDestination(source, journal.suspend, destination);
                if (original.exists()) conflicting.add(suspendGroup(source));
            }
            for (File source : archived) {
                // A later game may have written a new state or sidecar. Keep
                // the entire archived group instead of mixing the two
                // versions. Untouched sidecars from an interrupted move do
                // not count as conflicts: only files present on both sides.
                if (!conflicting.contains(suspendGroup(source))) {
                    moveSuspend(source, journal.suspend, destination);
                }
            }
        }
        finalizeJournal(journal);
    }

    private void finalizeJournal(Transaction journal) throws IOException {
        File history = history(journal.moduleId);
        ensureDirectory(history);
        move(journal.pending, new File(history, journal.id));
    }

    private File target(String moduleId) throws IOException {
        checkId(moduleId);
        File base = new File(filesRoot, ModuleStore.MODULES_DIR_NAME);
        requireDirectory(base);
        return new File(base, moduleId);
    }

    private File suspendRoot(String moduleId) throws IOException {
        checkId(moduleId);
        File result = new File(filesRoot, ModuleStore.DATA_DIR_NAME + "/" + moduleId + "/savestates");
        if (!result.getCanonicalFile().equals(result)) throw new IOException("Invalid suspend directory");
        return result;
    }

    private File history(String moduleId) throws IOException {
        checkId(moduleId);
        File archive = new File(rollbackRoot, ARCHIVE);
        ensureDirectory(archive);
        return new File(archive, moduleId);
    }

    private static Transaction parse(File pending) throws IOException {
        String name = pending.getName();
        int split = name.length() - 37;
        if (split <= PENDING.length() || name.charAt(split) != '-') throw new IOException("Invalid module replacement journal");
        String moduleId = name.substring(PENDING.length(), split);
        String id = name.substring(split + 1);
        checkId(moduleId);
        if (!id.matches("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}")) {
            throw new IOException("Invalid module replacement journal");
        }
        return new Transaction(moduleId, id, pending);
    }

    private static void checkId(String moduleId) throws IOException {
        if (!ModuleManifest.isSafeModuleId(moduleId)) throw new IOException("Invalid module replacement identifier");
    }

    private static final class Transaction {
        final String moduleId, id;
        final File pending, oldModule, suspend;
        Transaction(String moduleId, String id, File pending) {
            this.moduleId = moduleId;
            this.id = id;
            this.pending = pending;
            this.oldModule = new File(pending, OLD);
            this.suspend = new File(pending, SUSPEND);
        }
    }

    private static void requireDirectory(File directory) throws IOException {
        if (!directory.getCanonicalFile().equals(directory) || !directory.isDirectory()) {
            throw new IOException("Invalid private replacement directory");
        }
    }

    private static void ensureDirectory(File directory) throws IOException {
        if (!directory.getCanonicalFile().equals(directory)
                || (!directory.isDirectory() && !directory.mkdirs())) {
            throw new IOException("Cannot create private replacement directory");
        }
        requireDirectory(directory);
    }

    private static void move(File from, File to) throws IOException {
        if (!from.getCanonicalFile().equals(from) || !to.getCanonicalFile().equals(to)
                || !from.exists() || to.exists() || !from.renameTo(to)) {
            throw new IOException("Cannot complete private module replacement rename");
        }
    }

    private static List<File> suspendFiles(File root) throws IOException {
        List<File> files = new ArrayList<>();
        if (!root.exists()) return files;
        requireDirectory(root);
        File[] entries = root.listFiles();
        if (entries == null) throw new IOException("Cannot inspect suspend states");
        for (File file : entries) {
            if (file.getName().startsWith("mods-") && file.isDirectory()) {
                requireDirectory(file);
                File[] children = file.listFiles();
                if (children == null) throw new IOException("Cannot inspect modified-game suspend states");
                for (File child : children) addSuspend(child, files);
            } else {
                addSuspend(file, files);
            }
        }
        return files;
    }

    private static void addSuspend(File file, List<File> files) throws IOException {
        String name = file.getName();
        if (name.endsWith("-slot0.state") || name.endsWith("-slot0.state.png") || name.endsWith("-slot0.state.txt")
                || name.endsWith("-slot0.state.save")) {
            if (!file.getCanonicalFile().equals(file) || !file.isFile()) throw new IOException("Invalid automatic suspend file");
            files.add(file);
        }
    }

    private static String suspendGroup(File file) {
        String name = file.getPath();
        if (name.endsWith(".state.png") || name.endsWith(".state.txt") || name.endsWith(".state.save")) {
            return name.substring(0, name.lastIndexOf('.'));
        }
        return name;
    }

    private static File relativeDestination(File source, File from, File to) throws IOException {
        String prefix = from.getPath() + File.separator;
        if (!source.getCanonicalFile().equals(source) || !source.getPath().startsWith(prefix)) {
            throw new IOException("Invalid archived suspend path");
        }
        File destination = new File(to, source.getPath().substring(prefix.length()));
        if (!destination.getCanonicalFile().equals(destination)) throw new IOException("Invalid archived suspend destination");
        return destination;
    }

    private static void moveSuspend(File source, File from, File to) throws IOException {
        File destination = relativeDestination(source, from, to);
        ensureDirectory(destination.getParentFile());
        move(source, destination);
    }
}
