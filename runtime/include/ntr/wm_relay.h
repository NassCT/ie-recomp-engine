// The wireless link's messages carried by the online server (docs/online/VERSUS.md): a reliable,
// ordered stream over a relay that may drop a message (a rate limit, a connection lost and found
// again). Pure: the socket is the caller's.
//
// A packet: 'V', the match's tag (u32), the next message awaited (u32), the number of the first
// message carried (u32), then the messages, each a u16 length and its bytes. All little-endian.
// 'X' and the tag: this side has left the match.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string_view>
#include <vector>

namespace ntr::online {

class WmRelay {
public:
    static constexpr size_t kHeader = 13;
    static constexpr size_t kMaxPacket = 4500;    // under the server's limit once in base64
    static constexpr size_t kMaxMessage = 1024;
    static constexpr size_t kMaxWaiting = 4096;   // messages kept for the other side: then it is lost
    static constexpr uint32_t kResendTicks = 30;  // without news of what was sent, again

    // `match`: both sides give the same; packets of another match are ignored.
    explicit WmRelay(std::string_view match) noexcept;

    void send(std::vector<uint8_t> message);
    bool receive(std::vector<uint8_t>& message);

    // One packet came.
    void on_packet(const uint8_t* data, size_t size);
    // Once a frame: the packet to send now, empty for none. `connected`: whether it can leave.
    std::vector<uint8_t> tick(bool connected);

    // Says that this side has left; to send a few times, nothing confirms it.
    std::vector<uint8_t> goodbye() const;
    bool closed() const noexcept { return closed_; }  // the other side said it

    // Ticks since the last valid packet of the other side.
    uint32_t silence() const noexcept { return silence_; }
    bool heard() const noexcept { return heard_; }  // at least one came
    bool lost() const noexcept { return lost_; }    // too much is waiting
    size_t waiting() const noexcept { return out_.size(); }

private:
    uint32_t tag_ = 0;
    std::deque<std::vector<uint8_t>> out_;  // from number first_
    uint32_t first_ = 0;   // the oldest the other side has not said it has
    uint32_t sent_ = 0;    // how many of out_ left
    uint32_t stuck_ = 0;   // ticks with something sent and no progress
    std::deque<std::vector<uint8_t>> in_;
    uint32_t awaited_ = 0;
    uint32_t silence_ = 0, since_sent_ = 0;
    bool owe_ = false, heard_ = false, lost_ = false, closed_ = false;
};

}  // namespace ntr::online
