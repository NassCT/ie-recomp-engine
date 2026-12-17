// A fixed set of worker threads that the renderers split their work across: the 3D
// rasterizer and the host's high-resolution drawing of the 2D engines.
#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <type_traits>
#include <utility>

namespace ntr {

// The work is cut into bands numbered 0 .. active - 1 (up to bands()). run(active, f) hands
// bands 1 .. active - 1 to worker threads, does band 0 on the calling thread, and returns once
// every f(band) has returned. When active <= 1, f(0) runs directly without locking or waking
// any worker thread.
class BandPool {
public:
    explicit BandPool(int bands);
    int bands() const { return bands_; }
    void ensure_bands(int bands);

    template <class F>
    void run(int active_bands, F&& f) {
        const int active = std::clamp(active_bands, 1, bands_);
        if (active <= 1) {  // no workers needed: zero lock, zero wakeup
            f(0);
            return;
        }
        using Fn = std::remove_reference_t<F>;
        auto invoke = [](void* ctx, int band) { (*static_cast<Fn*>(ctx))(band); };
        {
            std::lock_guard guard(lock_);
            fn_ = invoke;
            ctx_ = &f;
            active_ = active;
            outstanding_ = active - 1;
            ++round_;  // wakes the workers for this task
        }
        wake_.notify_all();
        f(0);
        std::unique_lock guard(lock_);
        finished_.wait(guard, [this] { return outstanding_ == 0; });
    }

    template <class F>
    void run(F&& f) {
        run(bands_, std::forward<F>(f));
    }

private:
    void worker_loop(int band);

    int bands_;
    std::mutex lock_;
    std::condition_variable wake_;      // a new round started
    std::condition_variable finished_;  // the last worker of a round is done
    void (*fn_)(void*, int) = nullptr;
    void* ctx_ = nullptr;
    int active_ = 1;
    uint64_t round_ = 0;
    int outstanding_ = 0;  // workers still busy with the current round
};

// The pool shared by the renderers, created on first use with clamp(hardware_concurrency, 1, 4)
// bands. NTR_3D_THREADS overrides the count (0 = auto, 1 = single-thread, up to 16).
BandPool& band_pool();

}  // namespace ntr
