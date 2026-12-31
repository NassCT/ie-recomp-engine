// The state of the running game, by name: money, bag, team, story, place, match score.
//
//   if (game::State* game = game_state()) game->set_money(game->money() + 100);
//
// One class for Inazuma Eleven 1 and 2 and all their European cartridges. The addresses come from
// the cartridge's table (layout.h), which attach() compares with the code in memory first: with a
// wrong table there is no State at all, and a message says which address does not match.
//
// Writes keep the limits the game itself keeps. A change is only in memory: it is in the player's
// save at the game's next save, like anything done in the game.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "layout.h"

namespace ntr::game {

// The game's memory: rd8/wr8 and the like in the runtime, a plain array in the tests.
class Memory {
public:
    virtual ~Memory() = default;
    virtual uint32_t read(uint32_t at, int bytes) const = 0;  // 1, 2 or 4 bytes
    virtual void write(uint32_t at, int bytes, uint32_t value) = 0;
};

inline constexpr uint32_t kMaxPoints = 999999;  // money and friendship, the game's own limit
inline constexpr uint32_t kMaxItems = 99;
inline constexpr uint32_t kItemCount = 1024;

// A player of ours, from his entry in the live roster.
struct Player {
    uint32_t entry = 0;  // the entry's address, for the match
    uint16_t uid = 0;
    uint32_t xp = 0;
    uint8_t level = 0;
    uint16_t fp = 0, tp = 0;
    std::vector<uint16_t> techniques;
};

// The same entry as a player's sheet shows it, ours or a rival's. Read and compared with the sheet on both games.
struct Person {
    uint32_t entry = 0;
    uint32_t name_at = 0, nickname_at = 0;  // where the letters are: 32 and 16 bytes, in the game's own
    uint16_t uid = 0;
    uint8_t position = 0;  // 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
    uint8_t element = 0;   // 1 wind, 2 wood, 3 fire, 4 earth
    uint8_t number = 0, spot = 0;  // on the shirt; the place in the match's formation, 1 the goalkeeper's
    bool girl = false, ours = false, captain = false;
    uint32_t xp = 0;
    uint16_t fp = 0, fp_max = 0, tp = 0, tp_max = 0;
    uint16_t boots = 0, accessories[2] = {}, outfit = 0;  // items; what they wear on the field
    uint16_t profile = 0;                                 // the line of unitbase.STR
    uint16_t techniques[6] = {};
    uint16_t head = 0;                // the pictures of the portrait (face2d)
    uint8_t build = 0, neck = 0;
    bool other_shirt = false;         // the second of the two pictures a shirt has
};

// DS command.dat byte 0x0F has different meanings for shots and blocks.
// These are the cartridge's capability markers, not permission to use a move at a given moment.
// A long shot is displayed as T/S according to language; its neutral marker here is L.
constexpr char technique_sign(int kind, uint8_t effect) {
    return kind == 2 && effect == 2 ? 'B'
         : kind == 3 && effect == 1 ? 'L'
         : kind == 3 && effect == 4 ? 'C' : '\0';
}

// A technique, or a plain command, of the cartridge's table.
struct Technique {
    uint8_t kind = 0;     // 1 dribble, 2 block, 3 shot, 4 save, 5 skill; 0 a plain command
    uint8_t element = 0;
    uint8_t growth = 0;   // 1 to 3: the kinds a level is shown for
    bool blocks = false;  // "B": it can stop a shot on its way
    char sign = '\0';     // native marker (L, C, B), separate from current command availability
    uint16_t cost = 0;    // TP
    uint16_t line = 0;    // the line of command.STR
};

// The shirt a team wears: its line in the cartridge's list, and which of its looks.
struct Shirt {
    uint16_t line = 0;
    bool home = false;
};

struct Position {
    std::string map;           // "mr01b04"
    float x = 0, y = 0, z = 0;  // y is the height
};

class State {
public:
    // The game `code` in this memory. Empty, and `problem` says why, when there is no table for it
    // or when the table is not this build's.
    static std::optional<State> attach(std::string_view code, Memory& memory, std::string& problem);

    const Cartridge& cartridge() const { return *cartridge_; }
    bool is_ie1() const { return ie1_; }

    // Points, time and story.
    uint32_t money() const { return number("profile.money"); }
    void set_money(uint32_t value);
    uint32_t friendship() const { return number("profile.friendship"); }
    void set_friendship(uint32_t value);
    uint32_t play_frames() const { return number("profile.play_frames"); }
    int chapter() const { return int(number("profile.chapter")); }
    int area() const { return int(number("profile.area")); }
    uint32_t story_step() const;                 // chapter x 1000 (IE1) or x 10000 (IE2) + step
    uint32_t event_variable(uint32_t n) const;   // 0 to 255

    // The bag.
    int item_count(uint32_t item) const;
    bool set_item_count(uint32_t item, int count);

    // The team.
    std::string player_name() const { return text("profile.name"); }
    std::string team_name(int team = 0) const;   // 1: the rivals, in a match
    std::vector<uint16_t> lineup() const;        // uids, without the empty places
    std::vector<Player> players() const;         // all of ours, as the save keeps them
    // The live roster, by its entries' addresses; 0 for nobody.
    static constexpr uint32_t kRosterEntries = 0x84;
    uint32_t roster_entry(uint32_t uid) const;    // of the player who has this number
    uint32_t roster_place(uint32_t place) const;  // at one of its places: the team's 16, then from 0x20 the reserve
    std::optional<Person> person(uint32_t entry) const;
    std::optional<Technique> technique(uint32_t id) const;
    uint32_t item_name_at(uint32_t item) const;   // the letters of an item's name, 32 bytes; 0 when there is none
    Shirt shirt(int team = 0) const;
    bool has_met(uint32_t unit) const { return flag("players_met", unit); }
    bool has_joined(uint32_t unit) const { return flag("players_joined", unit); }

    // The place.
    std::string map() const;
    std::string place_label() const { return text("place.label"); }
    std::string place_name() const { return text("place.name"); }  // of the last banner shown
    std::string objective() const { return text("place.objective"); }
    std::optional<Position> position() const;    // of the player on the map

    // The match in progress.
    struct Score { unsigned ours = 0, theirs = 0; };
    Score score() const;          // counted when the goal is scored
    Score score_shown() const;    // on the top screen, a little later

    // What the game shows on the lower screen (pixels of its 256x192).
    struct Box { int x0 = 0, y0 = 0, x1 = 0, y1 = 0; };  // x1 and y1 past the end
    struct Dialogue {
        bool open = false;      // the story's window of text
        Box text;               // with the speaker's name over it
        bool choosing = false;  // its list of answers, above the right of the window
        Box answers;
    };
    Dialogue dialogue() const;
    // The same from the window's own address, for a cartridge without a table (IE1 Japan): where its place
    // and its answers are in it.
    static Dialogue dialogue_at(const Memory& memory, uint32_t window, uint32_t place, uint32_t answers);
    bool event_running() const;    // a scene or a dialogue: the script has the controls
    bool field_menu_open() const;  // the menu of X, and what is opened from it
    bool on_field() const;         // no screen over the field, even one opened from that menu

    // The scene manager, the stacks of what each screen shows; 0 before the game has made it.
    uint32_t scenes() const;

    // Any field copied from one place in memory, by its path in layout/<game>.tsv: 0, "" or false
    // for a field the game gathers from live objects, or that does not exist.
    uint32_t field_address(std::string_view path) const;
    uint32_t number(std::string_view path) const;
    std::string text(std::string_view path) const;
    bool flag(std::string_view path, uint32_t bit) const;

private:
    State(const Cartridge& cartridge, Memory& memory);
    std::string read_text(uint32_t at, uint32_t size) const;
    uint32_t match() const { return (*cartridge_)[Symbol::match]; }

    const Cartridge* cartridge_;
    Memory* memory_;
    bool ie1_;
};

// What is shown on the lower screen that must stay readable (host.cpp, the small screen of the wide layout).
struct Shown {
    State::Dialogue talk;
    bool menu = false;   // State::field_menu_open()
    bool scene = false;  // State::event_running()
};

// The letters of the game up to the first 0, in UTF-8; "" when a byte is not one of them.
std::string game_text(const uint8_t* bytes, size_t size);

}  // namespace ntr::game
