// Pure host front-end helpers free of SDL so unit tests can exercise them directly:
// - LcdGridSpec / lcd_grid_spec() (R-10): exact per-screen DS texel grid pitch for the LCD
//   filter in non-square layouts (hybrid) and widescreen margins without moire.
// - IniSaveDebounce (DS-M02): coalesces rapid PiP scroll-wheel resizes into a single deferred
//   atomic .ini write after inactivity, with immediate flush on pause / menu / exit.
#pragma once

#include <algorithm>
#include <cstdint>

namespace ntr {

struct LcdGridSpec {
    int ds_cols = 256;
    int ds_rows = 192;
    float pitch_x = 0.0f;  // destination units per DS pixel horizontally
    float pitch_y = 0.0f;  // destination units per DS pixel vertically
    float u_max = 0.0f;    // horizontal wrap UV coordinate (== float(ds_cols))
    float v_max = 0.0f;    // vertical wrap UV coordinate (== float(ds_rows))
    bool valid = false;
};

inline LcdGridSpec lcd_grid_spec(float dst_w, float dst_h, int margin, int base_w = 256, int base_h = 192) {
    LcdGridSpec spec;
    const int safe_margin = std::max(0, margin);
    spec.ds_cols = std::max(1, base_w + 2 * safe_margin);
    spec.ds_rows = std::max(1, base_h);
    if (!(dst_w > 0.0f) || !(dst_h > 0.0f)) return spec;
    spec.pitch_x = dst_w / float(spec.ds_cols);
    spec.pitch_y = dst_h / float(spec.ds_rows);
    spec.u_max = float(spec.ds_cols);
    spec.v_max = float(spec.ds_rows);
    spec.valid = true;
    return spec;
}

class IniSaveDebounce {
public:
    static constexpr uint64_t kDefaultDelayNs = 400000000ull;  // 400 ms

    explicit IniSaveDebounce(uint64_t delay_ns = kDefaultDelayNs) : delay_ns_(delay_ns) {}

    void mark_dirty(uint64_t now_ns) {
        dirty_ = true;
        deadline_ns_ = now_ns + delay_ns_;
    }

    bool pending() const { return dirty_; }
    uint64_t delay_ns() const { return delay_ns_; }
    uint64_t deadline_ns() const { return deadline_ns_; }

    bool ready(uint64_t now_ns) const { return dirty_ && now_ns >= deadline_ns_; }

    // Returns true once the inactivity delay has elapsed, clearing the pending flag.
    bool consume_if_due(uint64_t now_ns) {
        if (!ready(now_ns)) return false;
        dirty_ = false;
        return true;
    }

    // Immediate flush (on pause, menu open, background, restart, or exit).
    bool consume_pending() {
        if (!dirty_) return false;
        dirty_ = false;
        return true;
    }

    // Cancels any pending deferred save (e.g. after an immediate config_save).
    void clear() { dirty_ = false; }

private:
    uint64_t delay_ns_ = kDefaultDelayNs;
    uint64_t deadline_ns_ = 0;
    bool dirty_ = false;
};

}  // namespace ntr
