// Friends, blocks and reports from the game (docs/online/IE1-SOCIAL.md).
//
// The account lives in the launcher. The game only knows a loopback address and this launch's key:
// the lists are read there now and then, and an action (add, accept, block, report...) is asked
// there. One request at a time, on its own thread: the game never waits for the network.
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ntr/online_bridge.h"

namespace ntr::online {

struct SocialDone {
    SocialAsk ask;
    bool ok = false;
    std::string code;  // the refusal's code when !ok ("" when the launcher did not answer)
};

class SocialLink {
public:
    static constexpr uint64_t kPollMs = 30000;

    // Without an address or a key (an older launcher) the link stays off.
    void configure(std::string url, std::string key);
    bool on() const noexcept { return !url_.empty(); }
    // The lists were read at least once.
    bool known() const noexcept { return known_; }
    const SocialState& state() const noexcept { return state_; }

    void refresh() noexcept { next_read_ms_ = 0; }
    void ask(SocialAsk what);
    // Finishes the request in progress and starts the next one; called every frame.
    void tick(uint64_t now_ms);
    std::vector<SocialDone> take_done();

private:
    struct Job;
    void start(std::string body);

    std::string url_, key_;
    SocialState state_;
    bool known_ = false;
    uint64_t next_read_ms_ = 0;
    std::shared_ptr<Job> job_;
    std::optional<SocialAsk> asking_;  // the action in progress; none: a read
    std::deque<SocialAsk> queue_;
    std::vector<SocialDone> done_;
};

// The refusal's code of a launcher answer: {"error":{"code":"..."}} or {"code":"..."}.
std::string social_error_code(std::string_view json);

}  // namespace ntr::online
