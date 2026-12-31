#pragma once
#include <cstdint>

namespace phone {

// A snapshot of actual successful translation units. Source bytes refer to
// the complete C files whose objects have been produced or validated for
// reuse; they are not elapsed time, compiler I/O or whole-game progress.
struct CompileMeasurement {
    uint64_t completed = 0, total = 0, reused = 0;
    uint64_t source_bytes_done = 0, source_bytes_total = 0;

    // Called only for a successful compiler result or an object whose
    // complete cache record was validated. Failure/cancellation isn't work
    // completed. Guard against source inventory changes/overflow.
    bool complete(uint64_t source_bytes, bool from_cache) {
        if (completed >= total || source_bytes_done > source_bytes_total ||
            source_bytes > source_bytes_total - source_bytes_done) return false;
        ++completed;
        source_bytes_done += source_bytes;
        if (from_cache) ++reused;
        return true;
    }
};

}  // namespace phone
