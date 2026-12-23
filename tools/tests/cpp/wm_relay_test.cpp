// The wireless link over a relay that drops packets (ntr/wm_relay.h). Built and run by
// tools/tests/test_wireless.py.
#include <cstdio>
#include <cstdlib>
#include <deque>

#include <ntr/wm_relay.h>

using ntr::online::WmRelay;
using Packet = std::vector<uint8_t>;

#define CHECK(x) \
    do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {

struct Side {
    WmRelay relay{"match-1"};
    uint32_t written = 0, read = 0;
    std::deque<std::pair<int, Packet>> way;  // packets to the other side, due at a frame

    void write(size_t size) {
        std::vector<uint8_t> m(size);
        for (size_t i = 0; i < size; i++) m[i] = uint8_t(written * 7 + i);
        written++;
        relay.send(std::move(m));
    }
    void check(size_t size) {
        std::vector<uint8_t> m;
        while (relay.receive(m)) {
            CHECK(m.size() == size);
            for (size_t i = 0; i < size; i++) CHECK(m[i] == uint8_t(read * 7 + i));
            read++;
        }
    }
};

// Both sides send a message a frame; `drop` says which packets the relay loses, `down` when the
// first side has no connection.
template <typename Drop, typename Down>
void run(int frames, int delay, Drop drop, Down down) {
    Side a, b;
    int packets = 0;
    for (int f = 0; f < frames + 400; f++) {
        if (f < frames) a.write(484), b.write(120);
        for (Side* s : {&a, &b}) {
            Packet p = s->relay.tick(s == &b || !down(f));
            CHECK(p.size() <= WmRelay::kMaxPacket);
            if (!p.empty() && !drop(packets++) && !down(f)) s->way.push_back({f + delay, std::move(p)});
        }
        for (auto [from, to] : {std::pair{&a, &b}, std::pair{&b, &a}}) {
            while (!from->way.empty() && from->way.front().first <= f) {
                to->relay.on_packet(from->way.front().second.data(), from->way.front().second.size());
                from->way.pop_front();
            }
        }
        a.check(120), b.check(484);
        CHECK(a.read <= b.written && b.read <= a.written);
    }
    CHECK(a.read == b.written && b.read == a.written);
    CHECK(a.relay.waiting() == 0 && b.relay.waiting() == 0);
    CHECK(!a.relay.lost() && !b.relay.lost());
}

}  // namespace

int main() {
    const auto never = [](int) { return false; };
    run(600, 0, never, never);
    run(600, 5, never, never);
    run(600, 5, [](int n) { return n % 17 == 3; }, never);           // a rate limit
    run(900, 3, never, [](int f) { return f >= 200 && f < 500; });   // five seconds without a connection

    WmRelay relay("match-1"), other("match-2");
    other.send({1, 2, 3});
    const Packet foreign = other.tick(true);
    relay.on_packet(foreign.data(), foreign.size());  // another match
    CHECK(!relay.heard());
    const Packet foreign_goodbye = other.goodbye(), goodbye = WmRelay("match-1").goodbye();
    relay.on_packet(foreign_goodbye.data(), foreign_goodbye.size());
    CHECK(!relay.closed());
    WmRelay left("match-1");
    left.on_packet(goodbye.data(), goodbye.size());
    CHECK(left.closed());
    WmRelay same("match-1");
    same.send({1, 2, 3});
    Packet cut = same.tick(true);
    cut.pop_back();
    relay.on_packet(cut.data(), cut.size());  // a message cut short is not taken
    std::vector<uint8_t> m;
    CHECK(relay.heard() && !relay.receive(m));
    relay.on_packet(nullptr, 0);
    for (size_t i = 0; i <= WmRelay::kMaxWaiting; i++) relay.send({0});
    CHECK(relay.lost());
    std::printf("ok\n");
}
