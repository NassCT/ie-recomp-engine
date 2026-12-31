#include "pool.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "android_speed.h"

namespace ntr {

BandPool::BandPool(int bands) : bands_(std::clamp(bands, 1, 16)) {
    // Band 0 belongs to the caller of run(); every other band gets a thread of its own. The
    // threads are detached and the pool is never destroyed, so they last as long as the process.
    for (int band = 1; band < bands_; ++band) {
        std::thread worker([this, band] { worker_loop(band); });
        worker.detach();
    }
}

void BandPool::ensure_bands(int bands) {
    const int target = std::clamp(bands, 1, 16);
    std::lock_guard guard(lock_);
    while (bands_ < target) {
        const int band = bands_++;
        std::thread worker([this, band] { worker_loop(band); });
        worker.detach();
    }
}

void BandPool::worker_loop(int band) {
    android_speed::join();
    uint64_t last_round = 0;
    for (;;) {
        void (*fn)(void*, int) = nullptr;
        void* ctx = nullptr;
        bool run_this = false;
        {
            std::unique_lock guard(lock_);
            wake_.wait(guard, [&] { return round_ != last_round; });
            last_round = round_;
            if (band < active_) {
                fn = fn_;
                ctx = ctx_;
                run_this = true;
            }
        }
        if (!run_this) continue;
        fn(ctx, band);
        std::lock_guard guard(lock_);
        --outstanding_;
        if (outstanding_ == 0) finished_.notify_one();
    }
}

namespace {

int configured_bands() {
    int count = std::clamp(int(std::thread::hardware_concurrency()), 1, 4);
    if (const char* forced = std::getenv("NTR_3D_THREADS"); forced && forced[0]) {
        const int parsed = std::atoi(forced);
        if (parsed > 0) count = std::clamp(parsed, 1, 16);
    }
    return count;
}

}  // namespace

BandPool& band_pool() {
    static BandPool* const shared = new BandPool(configured_bands());  // intentionally leaked
    return *shared;
}

}  // namespace ntr
