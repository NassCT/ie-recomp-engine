#include "pool.h"

#include <algorithm>
#include <cstdlib>
#include <thread>

namespace ntr {

BandPool::BandPool(int bands) : bands_(bands) {
    // Band 0 belongs to the caller of run(); every other band gets a thread of its own. The
    // threads are detached and the pool is never destroyed, so they last as long as the process.
    for (int band = 1; band < bands_; ++band) {
        std::thread worker([this, band] { worker_loop(band); });
        worker.detach();
    }
}

void BandPool::worker_loop(int band) {
    uint64_t last_round = 0;
    for (;;) {
        std::function<void(int)> task;
        {
            std::unique_lock guard(lock_);
            wake_.wait(guard, [&] { return round_ != last_round; });
            last_round = round_;
            task = task_;
        }
        task(band);
        std::lock_guard guard(lock_);
        --outstanding_;
        if (outstanding_ == 0) finished_.notify_one();
    }
}

namespace {

int configured_bands() {
    int count = int(std::thread::hardware_concurrency());
    if (const char* forced = std::getenv("NTR_3D_THREADS")) count = std::atoi(forced);
    return std::clamp(count, 1, 16);
}

}  // namespace

BandPool& band_pool() {
    static BandPool* const shared = new BandPool(configured_bands());  // intentionally leaked
    return *shared;
}

}  // namespace ntr
