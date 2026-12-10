// A fixed set of worker threads that the renderers split their work across: the 3D
// rasterizer and the host's high-resolution drawing of the 2D engines.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>

namespace ntr {

// The work is cut into bands numbered 0 .. bands() - 1. run(f) hands one band to each worker
// thread, does band 0 on the calling thread, and returns once every f(band) has returned.
class BandPool {
public:
    explicit BandPool(int bands);
    int bands() const { return bands_; }

    template <class F>
    void run(F f) {
        if (bands_ == 1) {  // no workers: everything on this thread
            f(0);
            return;
        }
        {
            std::lock_guard guard(lock_);
            task_ = f;
            outstanding_ = bands_ - 1;
            ++round_;  // wakes the workers for this task
        }
        wake_.notify_all();
        f(0);
        std::unique_lock guard(lock_);
        finished_.wait(guard, [this] { return outstanding_ == 0; });
    }

private:
    void worker_loop(int band);

    int bands_;
    std::mutex lock_;
    std::condition_variable wake_;      // a new round started
    std::condition_variable finished_;  // the last worker of a round is done
    std::function<void(int)> task_;
    uint64_t round_ = 0;
    int outstanding_ = 0;  // workers still busy with the current round
};

// The pool shared by the renderers, created on first use with one band per hardware thread
// (1 to 16). NTR_3D_THREADS sets the count instead; 1 renders on the calling thread alone.
BandPool& band_pool();

}  // namespace ntr
