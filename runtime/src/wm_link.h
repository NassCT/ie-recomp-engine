// The "air" between two consoles: how the emulated ARM7 wireless manager (arm7_wm.cpp) reaches
// another instance of the game. A link carries whole messages, in order and without loss; what
// they contain is arm7_wm.cpp's business. Without a link the wireless manager is a DS alone in
// a room, which is the normal game. See docs/online/VERSUS.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ntr {

class WmLink {
public:
    virtual ~WmLink() = default;
    virtual void send(const std::vector<uint8_t>& message) = 0;
    // Takes the next message received; false when there is none.
    virtual bool receive(std::vector<uint8_t>& message) = 0;
    // Distinguishes the two consoles (their MAC addresses must differ).
    virtual uint8_t side() const = 0;
};

// The link in use, or null. Game thread only.
WmLink* wm_link();
void wm_link_set(std::unique_ptr<WmLink> link);

// Hears every packet of the two games, as they leave and as they are given to the game: it only keeps the newest of
// those that came between two of its frames.
using WmTap = void (*)(bool sent, const uint8_t* data, size_t size);
void wm_tap_set(WmTap tap);
WmTap wm_tap();

// A few bytes from one engine to the other, which the games do not see: in order with their packets, without loss. An
// older engine ignores them.
void wm_note_send(const std::vector<uint8_t>& note);
using WmNote = void (*)(const std::vector<uint8_t>& note);
void wm_note_set(WmNote heard);

// Two games on this machine, for tests: "<my port>:<the other's port>" on the loopback interface.
// Null when the text is not valid or the port is taken. Not built on Windows (returns null).
std::unique_ptr<WmLink> wm_link_local(const std::string& spec);

// Holds back every message received for `frames` V-Blanks, to try a slow connection without one.
// wm_link_tick() is called once per frame.
std::unique_ptr<WmLink> wm_link_delayed(std::unique_ptr<WmLink> link, uint32_t frames);
void wm_link_tick();

}  // namespace ntr
