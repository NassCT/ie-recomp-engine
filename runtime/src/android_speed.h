// Android places a thread on a core, and sets that core's clock, by how busy the thread has been.
// The game works a few milliseconds and then waits for its next frame: it looks idle, stays on a
// slow core at a low clock, and the first heavy frame comes late (a dropped frame, a gap in the
// sound). From Android 13 on, the system can be told after each frame how long it took and how long
// it may take (its "performance hints"), and places and clocks the threads that made it by that.
// Nothing here does anything on another system.
#pragma once

#include <cstdint>

#ifdef __ANDROID__
#include <dlfcn.h>
#include <unistd.h>

#include <cstddef>
#include <mutex>
#endif

namespace ntr::android_speed {

#ifdef __ANDROID__

struct Threads {
    std::mutex lock;
    int32_t ids[32];
    size_t count = 0;
};
inline Threads& threads() {
    static Threads all;
    return all;
}

// The calling thread makes part of each frame.
inline void join() {
    Threads& all = threads();
    std::lock_guard guard(all.lock);
    if (all.count < sizeof all.ids / sizeof all.ids[0]) all.ids[all.count++] = gettid();
}

// The game's thread, once a picture shown: the work it took and the time between two of them.
inline void frame(uint64_t work_ns, uint64_t period_ns) {
    static bool joined = false;
    if (!joined) join(), joined = true;
    // Android 13 and later only, so looked up by name.
    struct Hints {
        void* (*manager)();
        void* (*open)(void*, const int32_t*, size_t, int64_t);
        int (*aim)(void*, int64_t);
        int (*report)(void*, int64_t);
        void (*close)(void*);
        void* managed = nullptr;
        Hints() {
            void* lib = dlopen("libandroid.so", RTLD_NOW);
            if (!lib) return;
            manager = reinterpret_cast<decltype(manager)>(dlsym(lib, "APerformanceHint_getManager"));
            open = reinterpret_cast<decltype(open)>(dlsym(lib, "APerformanceHint_createSession"));
            aim = reinterpret_cast<decltype(aim)>(dlsym(lib, "APerformanceHint_updateTargetWorkDuration"));
            report = reinterpret_cast<decltype(report)>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
            close = reinterpret_cast<decltype(close)>(dlsym(lib, "APerformanceHint_closeSession"));
            if (manager && open && aim && report && close) managed = manager();
        }
    };
    static Hints hints;
    if (!hints.managed || !work_ns || !period_ns) return;
    // Aimed below the whole frame, so that a heavier one still fits.
    const int64_t target = int64_t(period_ns * 7 / 10);
    static void* session = nullptr;
    static size_t known = 0;
    static int64_t aimed = 0;
    {
        Threads& all = threads();
        std::lock_guard guard(all.lock);
        if (known != all.count) {  // the 3D's threads start with its first picture
            if (session) hints.close(session);
            session = hints.open(hints.managed, all.ids, all.count, target);
            known = all.count;
            aimed = target;
        }
    }
    if (!session) return;
    if (aimed != target) hints.aim(session, target), aimed = target;
    hints.report(session, int64_t(work_ns));
}

#else

inline void join() {}
inline void frame(uint64_t, uint64_t) {}

#endif

}  // namespace ntr::android_speed
