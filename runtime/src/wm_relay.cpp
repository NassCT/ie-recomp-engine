// See ntr/wm_relay.h.
#include <ntr/wm_relay.h>

#include <algorithm>
#include <utility>

namespace ntr::online {

namespace {

constexpr uint32_t kAckTicks = 6;     // what was received is said at most this late
constexpr uint32_t kAliveTicks = 60;  // and something always leaves this often

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; i++) v.push_back(uint8_t(x >> (8 * i)));
}

uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

}  // namespace

WmRelay::WmRelay(std::string_view match) noexcept {
    tag_ = 0x811C9DC5u;  // FNV-1a
    for (const char ch : match) tag_ = (tag_ ^ uint8_t(ch)) * 0x01000193u;
}

void WmRelay::send(std::vector<uint8_t> message) {
    if (message.size() > kMaxMessage || lost_) return;
    if (out_.size() >= kMaxWaiting) {
        lost_ = true;
        return;
    }
    out_.push_back(std::move(message));
}

bool WmRelay::receive(std::vector<uint8_t>& message) {
    if (in_.empty()) return false;
    message = std::move(in_.front());
    in_.pop_front();
    return true;
}

std::vector<uint8_t> WmRelay::goodbye() const {
    std::vector<uint8_t> packet{'X'};
    put32(packet, tag_);
    return packet;
}

void WmRelay::on_packet(const uint8_t* data, size_t size) {
    if (size == 5 && data[0] == 'X' && get32(data + 1) == tag_) closed_ = true;
    if (size < kHeader || data[0] != 'V' || get32(data + 1) != tag_) return;
    const uint32_t has = get32(data + 5) - first_;
    if (has > sent_ && has > out_.size()) return;  // more than was ever sent
    heard_ = true;
    silence_ = 0;
    if (has > 0) {
        out_.erase(out_.begin(), out_.begin() + has);
        first_ += has;
        sent_ -= std::min(sent_, has);
        stuck_ = 0;
    }
    uint32_t number = get32(data + 9);
    for (size_t at = kHeader; at + 2 <= size; number++) {
        const size_t length = data[at] | size_t(data[at + 1]) << 8;
        at += 2;
        if (length > size - at) return;
        owe_ = true;  // also for what is already here: the other side repeats it, it has no news
        if (number == awaited_ && in_.size() < kMaxWaiting) {
            in_.emplace_back(data + at, data + at + length);
            awaited_++;
        }
        at += length;
    }
}

std::vector<uint8_t> WmRelay::tick(bool connected) {
    silence_++;
    since_sent_++;
    if (!connected) {
        sent_ = 0;  // nothing says what arrived: all of it again once the connection is back
        stuck_ = 0;
        return {};
    }
    if (sent_ > 0 && ++stuck_ > kResendTicks) sent_ = 0, stuck_ = 0;
    const bool fresh = sent_ < out_.size();
    if (!fresh && !(owe_ && since_sent_ >= kAckTicks) && since_sent_ < kAliveTicks) return {};
    std::vector<uint8_t> packet;
    packet.push_back('V');
    put32(packet, tag_);
    put32(packet, awaited_);
    put32(packet, first_ + sent_);
    while (sent_ < out_.size()) {
        const std::vector<uint8_t>& m = out_[sent_];
        if (packet.size() + 2 + m.size() > kMaxPacket) break;
        packet.push_back(uint8_t(m.size()));
        packet.push_back(uint8_t(m.size() >> 8));
        packet.insert(packet.end(), m.begin(), m.end());
        sent_++;
    }
    owe_ = false;
    since_sent_ = 0;
    return packet;
}

}  // namespace ntr::online
