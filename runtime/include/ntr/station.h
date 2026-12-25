// The station: from Inazuma Eleven to Inazuma Eleven 2 and back, by a train agent on the station's
// square (docs/features/STATION.md). Off unless [game] station = true (or NTR_STATION=1).
//
// The pure part: what a save says of the station, and the agent written into the chapters' scripts of
// the player's own cartridge. The guest and process side is runtime/src/station.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ntr::station {

using Bytes = std::vector<uint8_t>;

inline constexpr char kSquare[] = "mr02b07";  // the station's square, the same map in both games

// What a save (the 64 KiB image) says of its station.
struct Stop {
    bool open = false;    // the travel map goes there
    bool outside = false; // the player stands on a map with a way out to the travel map: the train may bring them in
    uint8_t place = 0;    // its number on the travel map, region * 12 + entry
    uint32_t script = 0;  // the chapter's script, which the travel map starts to go there
    std::string map;      // where the player saved
};
Stop read_stop(const Bytes& image, bool ie2);

// One line of the agent, in the game's own letters.
struct Talk {
    std::vector<std::string> lines;  // said one after the other
    std::string question;            // then asked, when there is one; yes goes to the other game
    std::string yes, no;
};
// What the agent says, UTF-8: `lang` en, fr, it or es; `open`: the other game's station is.
Talk agent_talk(std::string_view lang, bool to_ie2, bool open);

// The command the agent's « yes » ends with: a line for the game's debug log, whose number says it is ours.
inline constexpr uint16_t kEventLog = 0x3070;
inline constexpr uint32_t kGoMark = 0x4E524154;  // "TARN"

// The agent on the station's square, at the end of a chapter's script (two functions: the map is set up, somebody is
// spoken to). False when this script is not a chapter's; nothing is changed then.
bool add_agent(Bytes& script, Bytes& text, const Talk& talk);

// A pack of the game (.pkh index, .pkb body) and the entries of its chapters rewritten with the agent. Returns how many.
struct Pack {
    Bytes index, body;
};
int add_agent(Pack& scripts, Pack& texts, bool ie2, const Talk& talk);

Bytes lz10_pack(const Bytes& data);

}  // namespace ntr::station
