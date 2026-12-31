// The rules of the "Formation" screen, of our own (native_formation.cpp): who may change place with whom, where an arrow
// goes on the pitch, and what the buttons and the mouse do. No memory of the game here, so that they are tested alone
// (tools/tests/cpp/formation_rules_test.cpp).
//
// Who may go where is what the cartridge's screen allows; the rest is ours.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <type_traits>

#include <ntr/native_formation.h>

#include "team_rules.h"

namespace ntr::form {

using enum ntr::team::Key;

constexpr int kMostShapes = 64;
constexpr int kMovedFrames = 24;

// What a player's own flags forbid here.
constexpr uint16_t kNoEleven = 0x20, kNoBench = 0x100, kNoSpot = 0x200, kNoForm = 0x10;

struct Player {
    uint16_t uid = 0, flags = 0;
    uint16_t other = 0;  // the same in another form, 0: none
    bool stays = false;  // may not go to an empty place
};

// What the game has now: who is in each place, and the formations of the bag in the cartridge's order.
struct Facts {
    Player players[kFormPlaces];
    int pitch = kFormEleven;         // places on the pitch: four for a challenge, which has no bench
    bool free = false;               // nothing is forbidden (the game's own switch)
    bool gaps = false;               // a player can go to an empty place: the game allows it in some matches
    uint16_t shapes[kMostShapes] = {};  // the formations' numbers
    int count = 0;
    int current = -1;                // the team's, among them
    int options = kFormOptions;      // lines of the menu: IE1 has no way to "Players" from here
    bool screens_open = true;        // the menu goes to the inventory's screens: not for the wireless team
    bool bag_open = true;            // and to Items: not during a match
    bool players_open = true;        // that way is open now (IE2)
    FormSpot now[kFormEleven];       // where the page draws its places
    uint8_t role[kFormEleven] = {};  // 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
};

enum class Leave : uint8_t { No, Back, Equipment, Techniques, Items, Players };

constexpr int kGoodUnit = 20;  // the weights of team::rating are twentieths: nothing is lost

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint8_t mode = 0, place = 0, carried = 0, dragged = 0;
    uint8_t option = 0, leave = 0, refused = 0, moved = 0;
    uint8_t swapped[2] = {};
    uint8_t quiet = 0, unused[3] = {};     // team::kHurried
    int16_t line = 0, scroll = 0;
    int16_t frames = 0, leaving = 0;
    uint16_t captain = 0;                  // of the wireless team as the page opened
    uint16_t rated[kFormPlaces] = {};      // whose the numbers under are
    int16_t good[kFormPlaces][4] = {};     // how good who is there would be in each role, in kGoodUnit
};
static_assert(std::has_unique_object_representations_v<Page>);

// Whether this team has that place: the pitch's, then the bench's.
inline bool has_place(const Facts& f, int place) {
    return place >= 0 && (place < f.pitch || (f.pitch == kFormEleven && place < kFormPlaces));
}

struct Result {
    int sound = 0;  // the game's number
    Leave leave = Leave::No;
    bool swap = false;       // the places swapped[0] and swapped[1]
    uint16_t shape = 0;      // the team takes this formation
    bool key = false;        // the player of the chosen place becomes the key player
    bool form = false;       // that player takes their other form
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9 };

inline FormMode mode_of(const Page& p) { return FormMode(p.mode); }
inline void set(Page& p, FormMode mode) { p.mode = uint8_t(mode); }

// --- Who may go where --------------------------------------------------------------------------------------------

// `place` from 0; -1: only whether they may move at all.
inline bool can_stand(const Player& who, int place, bool free) {
    if (!who.uid) return false;
    if (free) return true;
    if (place >= kFormEleven && (who.flags & kNoBench)) return false;
    if (place >= 0 && place < kFormEleven && (who.flags & kNoEleven)) return false;
    return !(who.flags & kNoSpot);
}

// Two players, each allowed in the other's place; or, where the game allows it, one player and an empty place.
inline bool can_swap(const Facts& f, int a, int b) {
    if (a == b || !has_place(f, a) || !has_place(f, b)) return false;
    const Player &one = f.players[a], &two = f.players[b];
    if (f.gaps && !one.uid != !two.uid) return one.uid ? !one.stays && can_stand(one, b, f.free) : !two.stays && can_stand(two, a, f.free);
    return can_stand(one, b, f.free) && can_stand(two, a, f.free);
}

inline bool can_carry(const Facts& f, int place) { return can_stand(f.players[place], -1, f.free); }

// The padlock: they have nobody to change places with.
inline bool locked(const Facts& f, int place) {
    if (!f.players[place].uid) return false;
    for (int i = 0; i < kFormPlaces; i++)
        if (can_swap(f, place, i)) return false;
    return true;
}

// --- Places on the page ------------------------------------------------------------------------------------------

// The cartridge's small pitch has our goal at the bottom, 160 high and the attack up to 64, and is 32 to 128 across.
inline FormSpot spot_of(int x, int y) {
    return {std::clamp(float(160 - y) / 96.0f, 0.0f, 1.0f), std::clamp(float(x - 32) / 96.0f, 0.0f, 1.0f)};
}

// Where a place is on the page, for the arrows: the pitch is twice as long as wide, the bench is beyond it.
inline FormSpot on_page(const Facts& f, int place) {
    if (place >= kFormEleven) return {2.5f, (float(place - kFormEleven) + 0.5f) / float(kFormPlaces - kFormEleven)};
    return {f.now[place].x * 2, f.now[place].y};
}

// The place an arrow goes to: the nearest that way; the same one when there is none.
inline int beside(const Facts& f, int place, int across, int down) {
    const FormSpot from = on_page(f, place);
    int best = place;
    float least = 1e9f;
    for (int i = 0; i < kFormPlaces; i++) {
        if (!has_place(f, i)) continue;
        const FormSpot to = on_page(f, i);
        const float dx = to.x - from.x, dy = to.y - from.y;
        const float along = across ? dx * float(across) : dy * float(down), aside = std::abs(across ? dy : dx);
        if (i == place || along < 0.02f || aside > along * 3 + 0.35f) continue;
        const float cost = along + aside * 1.6f;
        if (cost < least) least = cost, best = i;
    }
    return best;
}

// The formation as the page draws it, seen from the side line.
inline void lay(Facts& f, const team::Formation& shape) {
    const team::PitchBox& box = team::kArrowBox;
    const auto spots = team::lay_pitch(shape, box);
    for (size_t i = 0; i < spots.size(); i++) {
        f.now[i] = {(spots[i].x - box.left) / (box.right - box.left), (spots[i].y - box.top) / (box.bottom - box.top)};
        f.role[i] = spots[i].role;
    }
}

// --- What a change is worth: our own reckoning, that of the Players page -------------------------------------------

inline int good_at(const Page& p, const Facts& f, int place, int role) {
    return f.players[place].uid && p.rated[place] == f.players[place].uid && role ? p.good[place][role - 1] : 0;
}

// The three lines, with the players of `a` and `b` in each other's place (-1: as they are).
inline void strengths(const Page& p, const Facts& f, const uint8_t* role, int a, int b, int (&out)[3]) {
    int sum[3] = {}, count[3] = {};
    for (int i = 0; i < kFormEleven; i++) {
        const int who = a < 0 ? i : i == a ? b : i == b ? a : i;
        if (!role[i] || !f.players[who].uid) continue;
        const int line = std::max(0, role[i] - 2);  // the goalkeeper defends
        sum[line] += good_at(p, f, who, role[i]), count[line]++;
    }
    for (int i = 0; i < 3; i++) out[i] = count[i] ? int(std::lround(float(sum[i]) / float(kGoodUnit) / float(count[i]))) : 0;
}

// What the team wins or loses when the two change places; nothing to say of two on the bench.
inline std::optional<int> gain(const Page& p, const Facts& f, int from, int to) {
    const int there = to < kFormEleven ? f.role[to] : 0, here = from < kFormEleven ? f.role[from] : 0;
    if ((!there && !here) || from == to) return std::nullopt;
    return int(std::lround(float(good_at(p, f, from, there) - good_at(p, f, to, there) + good_at(p, f, to, here) - good_at(p, f, from, here)) / float(kGoodUnit)));
}

// --- The page ----------------------------------------------------------------------------------------------------

// The page against what the game has now.
inline void keep_in_range(Page& p, const Facts& f) {
    auto most = [](auto& n, int max) { n = std::remove_reference_t<decltype(n)>(std::clamp<int>(n, 0, std::max(max, 0))); };
    most(p.mode, int(FormMode::Options));
    most(p.place, kFormPlaces - 1);
    most(p.carried, kFormPlaces - 1);
    most(p.option, f.options - 1);
    most(p.line, f.count - 1);
    for (uint8_t& place : p.swapped) most(place, kFormPlaces - 1);
    if (!has_place(f, p.place)) p.place = 0;
    if (!has_place(f, p.carried)) p.carried = 0;
    const int row = p.line / kFormColumns, rows = (f.count + kFormColumns - 1) / kFormColumns;
    int first = p.scroll / kFormColumns;
    first = std::clamp(std::clamp(first, row - kFormRows + 1, row), 0, std::max(0, rows - kFormRows));
    p.scroll = int16_t(first * kFormColumns);
    if (mode_of(p) == FormMode::Shapes && !f.count) set(p, FormMode::Team);
    if (mode_of(p) == FormMode::Carry && !f.players[p.carried].uid) set(p, FormMode::Team);
    if (mode_of(p) != FormMode::Carry) p.dragged = 0;
}

inline Result to_shapes(Page& p, const Facts& f) {
    if (!f.count) return {kSoundNo};
    p.line = int16_t(std::max(f.current, 0));
    set(p, FormMode::Shapes);
    return {kSoundOk};
}

inline Result carry(Page& p, const Facts& f, int place, bool dragged) {
    if (!f.players[place].uid) return {dragged ? 0 : kSoundNo};
    p.place = uint8_t(place);
    if (!can_carry(f, place) || locked(f, place)) return {kSoundNo};
    p.carried = uint8_t(place);
    p.dragged = dragged;
    set(p, FormMode::Carry);
    return {kSoundOk};
}

inline Result let_go(Page& p) {
    p.dragged = 0;
    set(p, FormMode::Team);
    return {kSoundBack};
}

inline Result put(Page& p, const Facts& f, int place) {
    if (place == p.carried) return let_go(p);
    if (!can_swap(f, p.carried, place)) {
        if (p.dragged) let_go(p);
        return {kSoundNo};
    }
    p.swapped[0] = p.carried, p.swapped[1] = uint8_t(place);
    p.moved = kMovedFrames;
    p.place = uint8_t(place);
    let_go(p);
    return {.sound = kSoundOk, .swap = true};
}

inline Result take_shape(Page& p, const Facts& f, int line) {
    if (line < 0 || line >= f.count) return {};
    p.line = int16_t(line);
    set(p, FormMode::Team);
    if (line == f.current) return {kSoundBack};
    return {.sound = kSoundOk, .shape = f.shapes[line]};
}

// The few who have two forms change between them; the story can forbid it.
inline bool can_change_form(const Facts& f, int place) { return f.players[place].other != 0; }
inline Result change_form(const Page& p, const Facts& f) {
    if (mode_of(p) != FormMode::Team || !can_change_form(f, p.place)) return {};
    if (f.players[p.place].flags & kNoForm) return {kSoundNo};
    return {.sound = kSoundOk, .form = true};
}

inline Result options(Page& p) {
    if (mode_of(p) == FormMode::Options || mode_of(p) == FormMode::Carry) return {};
    p.option = 0;
    set(p, FormMode::Options);
    return {kSoundOk};
}

inline Result confirm(Page& p, const Facts& f) {
    switch (mode_of(p)) {
        case FormMode::Team: return carry(p, f, p.place, false);
        case FormMode::Carry: return put(p, f, p.place);
        case FormMode::Shapes: return take_shape(p, f, p.line);
        case FormMode::Options:
            switch (p.option) {
                case 0: return to_shapes(p, f);
                case 1:
                    if (!f.players[p.place].uid) return {kSoundNo};
                    set(p, FormMode::Team);
                    return {.sound = kSoundOk, .key = true};
                case 2: case 3: case 4:
                    if (!f.screens_open || (p.option == 4 && !f.bag_open)) return {kSoundNo};
                    return {kSoundOk, p.option == 2 ? Leave::Equipment : p.option == 3 ? Leave::Techniques : Leave::Items};
                default: return f.players_open ? Result{kSoundOk, Leave::Players} : Result{kSoundNo};
            }
    }
    return {};
}

inline Result back(Page& p) {
    if (mode_of(p) == FormMode::Team) return {kSoundBack, Leave::Back};
    p.quiet = team::kHurried;
    switch (mode_of(p)) {
        case FormMode::Carry: p.place = p.carried; return let_go(p);
        default: set(p, FormMode::Team); return {kSoundBack};
    }
}

inline Result arrow(Page& p, const Facts& f, int across, int down, bool fresh) {  // `fresh`: just pressed, not held
    switch (mode_of(p)) {
        case FormMode::Team: case FormMode::Carry: {
            const int to = beside(f, p.place, across, down);
            if (to == p.place) return down > 0 && fresh && mode_of(p) == FormMode::Team ? to_shapes(p, f) : Result{};
            p.place = uint8_t(to);
            return {kSoundMove};
        }
        case FormMode::Shapes: {
            if (down < 0 && p.line < kFormColumns) {
                if (!fresh) return {};
                set(p, FormMode::Team);
                return {kSoundMove};
            }
            int to = p.line + across + down * kFormColumns;
            if (down > 0 && to >= f.count && p.line / kFormColumns < (f.count - 1) / kFormColumns) to = f.count - 1;
            if (to < 0 || to >= f.count) return {};
            p.line = int16_t(to);
            return {kSoundMove};
        }
        case FormMode::Options:
            if (!down) return {};
            p.option = uint8_t((p.option + f.options + down) % f.options);
            return {kSoundMove};
    }
    return {};
}

inline Result press(Page& p, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    if (pressed & kX) return mode_of(p) == FormMode::Team ? to_shapes(p, f) : Result{};
    if (pressed & kY) return options(p);
    if (pressed & (kL | kR)) return change_form(p, f);
    const uint16_t keys = pressed | repeated;
    if (keys & (kUp | kDown)) return arrow(p, f, 0, keys & kDown ? 1 : -1, (pressed & (kUp | kDown)) != 0);
    if (keys & (kLeft | kRight)) return arrow(p, f, keys & kRight ? 1 : -1, 0, (pressed & (kLeft | kRight)) != 0);
    return {};
}

// The mouse has moved over a formation or a place, nothing more: the buttons still count.
inline bool only_over(int area) { return (area >= kFormLook && area < kFormLook + kMostShapes) || (area >= kFormOver && area < kFormOver + kFormPlaces); }

// The mouse on one of the page's areas (FormationArea).
inline Result click(Page& p, const Facts& f, int area) {
    const FormMode mode = mode_of(p);
    const bool free = mode == FormMode::Team || mode == FormMode::Shapes;
    if (area >= kFormPick && area < kFormMenu + kFormPlaces) {
        const int what = kFormPick + (area - kFormPick) / 0x20 * 0x20, place = area - what;
        if (!has_place(f, place)) return {};
        switch (what) {
            case kFormPick:
                if (mode == FormMode::Carry) {
                    p.place = uint8_t(place);
                    return put(p, f, place);
                }
                if (!free) return {};
                set(p, FormMode::Team);
                if (p.place == place) return carry(p, f, place, false);
                p.place = uint8_t(place);
                return {kSoundMove};
            case kFormDrag:
                if (!free) return {};
                set(p, FormMode::Team);
                return carry(p, f, place, true);
            case kFormOver:
                if (mode == FormMode::Carry) p.place = uint8_t(place);
                return {};
            case kFormDrop: return mode == FormMode::Carry && p.dragged ? put(p, f, place) : Result{};
            default:
                if (!free || !f.players[place].uid) return {};
                p.place = uint8_t(place);
                return options(p);
        }
    }
    if (area >= kFormSet && area < kFormSet + kMostShapes) return free ? take_shape(p, f, area - kFormSet) : Result{};
    if (area >= kFormLook && area < kFormLook + kMostShapes) {
        if (!free || area - kFormLook >= f.count) return {};
        p.line = int16_t(area - kFormLook);
        set(p, FormMode::Shapes);
        return {};
    }
    if (area >= kFormOption && area < kFormOption + f.options) {
        if (mode != FormMode::Options) return {};
        p.option = uint8_t(area - kFormOption);
        return confirm(p, f);
    }
    switch (area) {
        case kFormPrevious: case kFormNext: {
            if (!free || f.count <= kFormShown) return {};
            if (mode == FormMode::Team) to_shapes(p, f);
            p.line = int16_t(std::clamp(p.line + (area == kFormNext ? kFormColumns : -kFormColumns), 0, f.count - 1));
            return {kSoundMove};
        }
        case kFormOk: return mode != FormMode::Options ? confirm(p, f) : Result{};
        case kFormBack: return mode == FormMode::Team && p.quiet ? Result{} : back(p);
        case kFormLetGo: return mode == FormMode::Carry ? back(p) : Result{};
        case kFormOptionsOpen: return options(p);
        case kFormChange: return change_form(p, f);
        case kFormShapes: return free ? to_shapes(p, f) : Result{};
        default: return {};
    }
}

}  // namespace ntr::form
