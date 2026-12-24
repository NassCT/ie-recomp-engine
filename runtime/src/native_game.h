// What the native screens share: the game's state by name (runtime/game/state.h), its own library called from the
// runtime, the pages that take the place of its scenes, and the state a page keeps in the game's memory.
//
// Only the code's addresses are here, those of IE2's French cartridges, found by reading its screens
// (docs/features/NATIVE-SCREENS.md); where the data is comes from the game layer's tables.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <string>

#include <ntr/guest.h>
#include <ntr/native_page.h>
#include <ntr/native_team.h>

#include "../game/state.h"
#include "game.h"
#include "runtime.h"

#if defined(NTR_BP_GAME) && NTR_BP_GAME == 2 && NTR_BP_SHIFT == 0 && defined(NTR_CHARSET_HIGH)
#define NTR_NATIVE_SCREENS 1

namespace ntr::native {

// --- The game ----------------------------------------------------------------------------------------------------

// Its state, and where its objects are: filled when the pages' hooks run, never null in a page.
const game::State& state();
uint32_t at(game::Symbol symbol);
inline uint32_t tables() { return at(game::Symbol::match); }        // the match object: the team and its library
inline uint32_t save_data() { return at(game::Symbol::save_data); }
inline uint32_t asked() { return at(game::Symbol::screen_asked); }  // how a screen was asked for, what it leaves behind

inline bool valid(uint32_t p) { return p >= 0x02000000u && p < 0x023F0000u; }

std::string letters_at(uint32_t address, size_t size);              // the game's letters, up to the first 0
std::string item_name(uint32_t item);

// A hook's guest state, and a call of a routine from it: up to four arguments in registers, the rest on the stack.
struct Game {
    Cpu& c;

    uint32_t operator()(uint32_t address, std::initializer_list<uint32_t> args) const {
        const Cpu saved = c;
        const uint32_t* a = args.begin();
        const uint32_t n = uint32_t(args.size());
        if (n > 4) c.r[13] -= ((n - 4) * 4 + 7) & ~7u;
        for (uint32_t i = 0; i < n; i++) {
            if (i < 4) c.r[i] = a[i];
            else wr32(c.r[13] + 4 * (i - 4), a[i]);
        }
        c.r[14] = 0;
        call_address(c, address);
        const uint32_t result = c.r[0];
        c = saved;
        return result;
    }
};

inline uint32_t entry_by_uid(const Game& game, uint32_t uid) { return game(0x02131E74u, {uid, 0}); }
void sound(const Game& game, uint32_t number);  // 0: none
void refresh_team(const Game& game);
void read_stats(const Game& game, uint32_t entry, int16_t (&stats)[8]);  // the level, then the seven stats

// Everything of a player's sheet but the stats. The techniques' levels are the game's to work out: ask_levels in the
// page's frame, for the player shown.
void read_sheet(uint32_t entry, TeamView& v);
void ask_levels(const Game& game, uint32_t entry);

// --- The pages ---------------------------------------------------------------------------------------------------

// The buttons just pressed, the arrows that repeat while held, and the area clicked (-1: none).
struct PageInput {
    uint16_t pressed = 0, repeated = 0;
    int area = -1;
};

// A page takes the place of one of the cartridge's scenes: when the game asks for that scene it gets the page's, a
// number no table of the game knows, so the scene before closes as usual, no overlay is loaded, and the two screens
// stay empty until the page leaves.
struct Page {
    uint32_t scene;                                     // the cartridge's
    bool (*wanted)();                                   // false: this time the DS screen (a use the page does not have)
    void (*frame)(const Game& game, const PageInput&);  // once a frame of the game
    void (*forget)();               // another state of the game was loaded: what the page keeps outside it is dropped
    void (*off)(const Game& game);  // the DS screens are asked for while the page is open: its state is put in order
};
extern const Page kTeamPage;  // native_team.cpp; native_game.cpp has the list

bool page_open(uint32_t scene);   // the page that replaces `scene` has the two screens, and nothing else is asked for
bool page_shown(uint32_t scene);  // the same, while the pages are asked for: what the window draws
void leave_page(const Game& game, uint32_t scene, uint32_t to);  // to another scene, 0: to the one before

constexpr int kFadeFrames = 6;
void fade_out(const Game& game);
// How dark a page is while it opens and closes.
inline float darkness(int frames, int leaving) {
    if (leaving) return 1 - float(leaving) / float(kFadeFrames);
    return frames >= kFadeFrames ? 0.0f : 1 - float(frames) / float(kFadeFrames);
}

// --- What a page keeps ------------------------------------------------------------------------------------------

// In the game's memory, so that savestates and the rewind have it: the end of the area where the screens' overlays are
// loaded, none of which is there while a page shows. Then a few bytes for the game's routines.
constexpr uint32_t kKept = 0x02172C00u, kKeptSize = 0xF00u, kScratch = kKept + kKeptSize;

// The first word: which page it is and the version of what it keeps. A savestate with another version of a page opens
// it afresh, from what the game has.
constexpr uint32_t kept_mark(uint32_t scene, uint32_t version) { return 0x50000000u | (scene & 0xFFF) << 12 | (version & 0xFFF); }

template <class Kept>
Kept load_kept() {
    static_assert(sizeof(Kept) <= kKeptSize);
    std::array<uint32_t, sizeof(Kept) / 4> words;
    static_assert(sizeof words == sizeof(Kept));
    for (size_t i = 0; i < words.size(); i++) words[i] = rd32(kKept + uint32_t(4 * i));
    return std::bit_cast<Kept>(words);
}

template <class Kept>
void store_kept(const Kept& kept) {
    const auto words = std::bit_cast<std::array<uint32_t, sizeof(Kept) / 4>>(kept);
    for (size_t i = 0; i < words.size(); i++) wr32(kKept + uint32_t(4 * i), words[i]);
}

}  // namespace ntr::native
#endif
