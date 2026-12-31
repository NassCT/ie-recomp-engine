// Explicit, private test of the existing friendly matchmaking protocol. No network
// work in this pure policy, no automatic requeue after local admission or disconnect.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ntr::online {

constexpr bool quick_match_test_requested(std::string_view mode) noexcept { return mode == "quick"; }
constexpr bool local_versus_test_requested(std::string_view mode) noexcept { return mode == "host" || mode == "join"; }

struct QuickMatchReadiness {
    bool explicit_test = false;
    bool local_dev_server = false;
    bool connected = false;
    bool welcomed = false;
    bool player_match = false;
    bool team_and_world_ready = false;
    bool idle = false;
    constexpr bool ready() const noexcept {
        return explicit_test && local_dev_server && connected && welcomed && player_match && team_and_world_ready && idle;
    }
};

class QuickMatchProbe {
public:
    static constexpr uint64_t kRetryIntervalMs = 1000;
    static constexpr unsigned kMaxLocalAttempts = 5;

    template <typename Enqueue>
    bool try_join(uint64_t now, QuickMatchReadiness ready, Enqueue&& enqueue) {
        if (!ready.ready() || settled()) return false;
        if (attempts_ != 0 && (now < last_attempt_ || now - last_attempt_ < kRetryIntervalMs)) return false;
        ++attempts_;
        last_attempt_ = now;
        // Admission to the local outbound queue is not an acknowledgement from the server.
        admitted_ = enqueue();
        return admitted_;
    }

    bool confirm_queue(bool friendly, size_t count) noexcept {
        if (!admitted_ || finished_ || !friendly || count == 0) return false;
        confirmed_ = true;
        return true;
    }

    void finish() noexcept { finished_ = true; confirmed_ = false; }
    void transport_lost() noexcept { if (admitted_) finish(); }
    bool settled() const noexcept { return admitted_ || finished_ || attempts_ >= kMaxLocalAttempts; }
    bool confirmed() const noexcept { return confirmed_; }
    unsigned attempts() const noexcept { return attempts_; }

private:
    unsigned attempts_ = 0;
    uint64_t last_attempt_ = 0;
    bool admitted_ = false;
    bool confirmed_ = false;
    bool finished_ = false;
};

}  // namespace ntr::online
