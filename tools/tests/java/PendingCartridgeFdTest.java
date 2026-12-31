package io.github.nassct.ierecomp;

import java.io.IOException;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.atomic.AtomicInteger;

public final class PendingCartridgeFdTest {
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
    private static final class Handle implements PendingCartridgeFd.Descriptor {
        final int fd;
        final AtomicInteger closes = new AtomicInteger();
        final AtomicInteger detaches = new AtomicInteger();
        boolean refuseDetach;
        Handle(int fd) { this.fd = fd; }
        @Override public int number() { return fd; }
        @Override public int detach() {
            if (refuseDetach) throw new IllegalStateException("cannot detach");
            check(closes.get() == 0 && detaches.incrementAndGet() == 1, "one detach from an open object");
            return fd;
        }
        @Override public void close() {
            check(detaches.get() == 0 && closes.incrementAndGet() == 1, "never close a detached or already-closed object");
        }
    }

    public static void main(String[] args) throws Exception {
        PendingCartridgeFd pending = new PendingCartridgeFd();
        check(pending.take(7) == -1, "no offered descriptor");
        Handle seven = new Handle(7);
        check(pending.offer(seven) == 7, "argv gets only the expected number");
        check(pending.take(8) == -1 && seven.closes.get() == 0 && seven.detaches.get() == 0, "invalid argv never detaches or closes arbitrary number");
        check(pending.take(7) == 7 && seven.detaches.get() == 1, "native entry takes the exact offered object");
        check(pending.take(7) == -1, "cannot detach twice");
        pending.cancel();
        check(seven.closes.get() == 0, "Activity shutdown doesn't close the transferred fd");
        Handle reused = new Handle(7);
        boolean rejected = false;
        try { pending.offer(reused); } catch (IOException expected) { rejected = true; }
        check(rejected && reused.closes.get() == 1, "no second transfer on a reused number");

        pending = new PendingCartridgeFd();
        Handle neverStarted = new Handle(9);
        pending.offer(neverStarted); pending.cancel();
        check(neverStarted.closes.get() == 1 && pending.take(9) == -1, "SDL never started: Java closes pending object");
        pending.cancel();
        check(neverStarted.closes.get() == 1, "cancel is idempotent");

        pending = new PendingCartridgeFd();
        Handle old = new Handle(10), replacement = new Handle(11);
        pending.offer(old); pending.offer(replacement);
        check(old.closes.get() == 1 && pending.take(10) == -1 && replacement.closes.get() == 0, "stale argv cannot steal a replacement");
        pending.clear(); check(replacement.closes.get() == 1, "argv/build failure closes pending object");
        Handle refused = new Handle(12); refused.refuseDetach = true;
        pending.offer(refused);
        check(pending.take(12) == -1 && refused.closes.get() == 1, "detach failure closes the object, not its bare number");
        Handle invalid = new Handle(-1); rejected = false;
        try { pending.offer(invalid); } catch (IOException expected) { rejected = true; }
        check(rejected && invalid.closes.get() == 1, "invalid offered object released");

        // The native entry and Activity destruction can race. Whichever wins
        // owns the object exactly once; there is no delete/close by raw integer.
        for (int i = 0; i < 50; i++) {
            final PendingCartridgeFd race = new PendingCartridgeFd();
            final Handle h = new Handle(20);
            race.offer(h);
            final CountDownLatch start = new CountDownLatch(1);
            final AtomicInteger taken = new AtomicInteger(-1);
            Thread nativeEntry = new Thread(() -> { await(start); taken.set(race.take(20)); });
            Thread activityEnd = new Thread(() -> { await(start); race.cancel(); });
            nativeEntry.start(); activityEnd.start(); start.countDown(); nativeEntry.join(); activityEnd.join();
            check(h.closes.get() + h.detaches.get() == 1, "exactly one owner on race");
            check(taken.get() == 20 ? h.detaches.get() == 1 && h.closes.get() == 0 : h.closes.get() == 1 && h.detaches.get() == 0,
                    "native wins or Java closes, never both");
        }
        System.out.println("ok");
    }

    private static void await(CountDownLatch latch) {
        try { latch.await(); } catch (InterruptedException ex) { throw new AssertionError(ex); }
    }
}
