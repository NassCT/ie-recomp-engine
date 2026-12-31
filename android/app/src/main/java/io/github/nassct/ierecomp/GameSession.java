package io.github.nassct.ierecomp;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.channels.FileLock;
import java.nio.channels.OverlappingFileLockException;

/** A game activity owns this process-independent lease. Android releasing a
 * killed process also releases its lock, so the launcher can never remain
 * stuck in the playing state after a crash. No save or cartridge is touched. */
public final class GameSession implements AutoCloseable {
    private final RandomAccessFile file;
    private final FileLock lock;

    private GameSession(RandomAccessFile file, FileLock lock) {
        this.file = file;
        this.lock = lock;
    }

    public static GameSession acquire(File filesRoot) throws IOException {
        RandomAccessFile file = new RandomAccessFile(new File(filesRoot, "game.lock"), "rw");
        try {
            FileLock lock = file.getChannel().tryLock();
            if (lock != null) return new GameSession(file, lock);
        } catch (OverlappingFileLockException busy) {
            // Same-process activity recreation is also subject to the lease.
        } catch (IOException | RuntimeException error) {
            file.close();
            throw error;
        }
        file.close();
        return null;
    }

    public static boolean running(File filesRoot) throws IOException {
        try (GameSession lease = acquire(filesRoot)) {
            return lease == null;
        }
    }

    @Override public void close() throws IOException {
        try { lock.release(); } finally { file.close(); }
    }
}
