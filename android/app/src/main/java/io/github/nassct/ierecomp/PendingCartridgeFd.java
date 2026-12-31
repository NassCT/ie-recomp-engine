package io.github.nassct.ierecomp;

import java.io.IOException;
import java.io.InterruptedIOException;

/**
 * Ownership of the dedicated descriptor offered to SDL's real native entry.
 * Merely returning argv does not transfer it. Java keeps the ParcelFileDescriptor
 * until the JNI handoff takes the expected number from this actual object.
 * If SDL never starts, cancellation closes the object, never a bare FD number.
 * After a successful detach only native code owns the returned descriptor.
 *
 * Pure Java to test the lifecycle without an Android device.
 */
public final class PendingCartridgeFd {
    interface Descriptor {
        int number();
        int detach();
        void close() throws IOException;
    }

    private Descriptor pending;
    private boolean cancelled;
    private boolean transferred;

    private static void closeQuietly(Descriptor handle) {
        if (handle == null) return;
        try { handle.close(); }
        catch (IOException | RuntimeException ignored) { /* object already closed */ }
    }

    /** Takes ownership of the supplied descriptor, including on failure. */
    synchronized int offer(Descriptor handle) throws IOException {
        if (handle == null) throw new IOException("No cartridge descriptor");
        if (cancelled || transferred) {
            closeQuietly(handle);
            throw new InterruptedIOException("Cartridge handoff no longer available");
        }
        final int fd;
        try { fd = handle.number(); }
        catch (RuntimeException ex) {
            closeQuietly(handle);
            throw new IOException("Cartridge descriptor unavailable");
        }
        if (fd < 0) {
            closeQuietly(handle);
            throw new IOException("Cartridge descriptor unavailable");
        }
        closeQuietly(pending);
        pending = handle;
        return fd;
    }

    /** The native SDL entry is the only consumer. A stale/invalid argv must
     * never close a different current descriptor or detach it by number. */
    synchronized int take(int expected) {
        if (cancelled || transferred || pending == null || expected < 0) return -1;
        final int fd;
        try { fd = pending.number(); }
        catch (RuntimeException ex) { clear(); return -1; }
        if (fd != expected) return -1;
        Descriptor handle = pending;
        pending = null;
        final int detached;
        try { detached = handle.detach(); }
        catch (RuntimeException ex) { closeQuietly(handle); return -1; }
        if (detached < 0) { closeQuietly(handle); return -1; }
        transferred = true;
        // No operations that can throw after detach. Native owns this actual
        // returned number, even if it unexpectedly differs from the announced one.
        return detached;
    }

    /** A failed launch attempt, before transfer. */
    synchronized void clear() {
        closeQuietly(pending);
        pending = null;
    }

    /** The Activity is ending; no later worker may offer a descriptor. */
    synchronized void cancel() {
        cancelled = true;
        clear();
    }
}
