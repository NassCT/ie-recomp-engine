// The "Formation" page: the team's places and the club's formations read from the game, its library called to swap two
// players, to take a formation and to name the key player, and what the page shows (native_formation.h). Its rules are
// formation_rules.h, what it shares with the other pages native_game.h.
//
// What the screen does was read in IE1's overlay 42 and IE2's 47, then checked on the DS screen. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_formation.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "formation_rules.h"
#include "formations.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x5A;
constexpr uint32_t kMark = kept_mark(kScene, 2);  // the version goes up when form::Page changes
constexpr uint32_t kTeamShape = 0x17C + 0x22;     // from the tables: our team's formation in matches
constexpr uint32_t kFormationKind = 14;           // of the bag's items
constexpr uint32_t kScreenOpen = moved(0x020F9720u) + 0xAADu;  // IE2: set while its screen shows
constexpr uint16_t kKeyPlayer = 0x2000;           // of a player's flags (+0xBA), in matches

// The menu's "Match" only: "Défi" and "Multijoueur" are teams of their own.
bool wanted() { return field_menu_asks() && !rd8(asked() + 0x70u) && !rd8(asked() + 0x69u); }
void forget() {}

uint32_t side() { return rd8(asked() + 0x68u); }

struct Shape {
    uint16_t item = 0, number = 0;
};

// IE2: whether the menu goes to "Players".
bool players_open() { return !kIe1 && !rd8(asked() + 0x7Au); }

// The entries of the team's players by their place, 0 for an empty one, and the formations.
struct Look {
    form::Facts f;
    uint32_t entries[kFormPlaces] = {};
    Shape shapes[form::kMostShapes];
};

void places_of(uint32_t number, FormSpot (&out)[kFormEleven]) {
    for (int i = 0; i < kFormEleven; i++) {
        const FormationPlace at = formation_place(number, i);
        out[i] = form::spot_of(at.x, at.y);
    }
}

// The formation `number`, for the big pitch: one the cartridge does not name is told by where its places are.
team::Formation shape_of(uint32_t number) {
    if (const std::optional<team::Formation> f = formation(number)) return *f;
    team::Formation f;
    for (int i = 0; i < kFormEleven; i++) {
        const FormationPlace at = formation_place(number, i);
        f.x[size_t(i)] = uint8_t(at.x), f.y[size_t(i)] = uint8_t(at.y);
        f.role[size_t(i)] = !i ? 1 : at.y >= 112 ? 2 : at.y >= 80 ? 3 : 4;
    }
    return f;
}

Look look() {
    Look out;
    form::Facts& f = out.f;
    for (uint32_t i = 0; i < 16; i++) {
        const uint32_t e = state().roster_place(i);
        const uint32_t spot = e ? rd8(e + 0xB7u) : 0;
        if (!spot || spot > uint32_t(kFormPlaces) || out.entries[spot - 1]) continue;
        out.entries[spot - 1] = e;
        f.players[spot - 1] = {uint16_t(rd16(e + 0x42u)), uint16_t(rd16(e + 0xBAu)), other_form(rd16(e + 0x42u))};
    }
    f.options = kIe1 ? kFormOptions - 1 : kFormOptions;
    f.players_open = players_open();
    f.free = rd8(kNothingForbidden) || rd8(kNothingForbidden2);
    const uint32_t current = rd16(tables() + kTeamShape);
    const uint32_t bag = state().field_address("items");
    for (uint16_t id = 1; id < 0x400 && f.count < form::kMostShapes; id++) {
        if (!rd8(bag + id)) continue;
        const Item it = item_at(id);
        if (it.kind != kFormationKind) continue;
        if (it.which == current) f.current = f.count;
        out.shapes[f.count] = {id, it.which};
        f.shapes[f.count++] = it.which;
    }
    form::lay(f, shape_of(current));
    return out;
}

void load_shape(const Game& game) {  // where the eleven stand, for the game's own use
    game(code::kLoadFormation, {tables(), rd16(tables() + kTeamShape), side() != rd8(save_data() + (kIe1 ? 0x88u : 0x8Au)), 0});
    game(code::kFormationDone, {tables(), side(), 0, 0});
}

// IE2 names a captain as its screen opens when the team has lost its own: Mark if he is there, else the goalkeeper.
void name_captain(const Game& game) {
    const uint32_t list = game(code::kMemberList, {tables(), 0});
    const uint32_t captain = rd16(game(code::kGetTeam, {tables(), 0}) + 0x2Eu);
    const bool mark = game(code::kHasMember, {list, 1});
    if (mark && captain != 1) game(code::kLeadBack, {tables(), entry_by_uid(game, 1)});
    if (mark) return;
    if (const uint32_t keeper = look().entries[0]) game(code::kLeadBack, {tables(), keeper});
}

// The game's own checks when it is not the field's menu that opened the screen: a goalkeeper, enough players.
bool can_leave(const Game& game) { return rd8(asked() + 0x6Au) || !game(code::kFormationCheck, {tables(), side()}); }

void close_page(const Game& game, form::Page& p) {
    uint32_t scene = 0;
    switch (form::Leave(p.leave)) {
        case form::Leave::Equipment: scene = 0x5D; break;
        case form::Leave::Techniques: scene = 0x5C; break;
        case form::Leave::Items: scene = 0x5B; break;
        case form::Leave::Players: scene = 0x71; break;
        default:
            scene = rd8(asked() + 0x75u) ? 0x71u : 0u;  // back to "Players" if it all began there
            if (kIe1 || !rd8(asked() + 0x74u)) break;
            scene = 0;  // IE2 can go from here to "Players": what that one left is dropped
            for (uint32_t i = 0x75; i < 0x7A; i++) wr8(asked() + i, 0);
    }
    wr16(asked() + 0x6Cu, look().f.players[p.place].uid);
    game(code::kMembersBySpot, {tables(), side(), 0});
    game(code::kFormationDone, {tables(), side(), 0, 0});
    if (!kIe1) wr8(kScreenOpen, 0);
    p.mark = 0;
    store_kept(p);
    leave_page(game, kScene, scene);
}

void apply(const Game& game, const form::Page& p, const form::Result& r, const Look& now) {
    if (r.swap) game(code::kSwapSpots, {tables(), side(), p.swapped[0] + 1u, p.swapped[1] + 1u});
    if (r.shape) game(code::kSetFormation, {tables(), side(), r.shape, 0, 0, 1});
    if (r.form) game(code::kChangeForm, {tables(), now.f.players[p.place].uid, 0});
    if (!r.key) return;
    for (int i = 0; i < kFormPlaces; i++) {
        const uint32_t e = now.entries[i];
        if (!e) continue;
        const uint32_t flags = rd16(e + 0xBAu);
        wr16(e + 0xBAu, uint16_t(i == p.place ? flags | kKeyPlayer : flags & ~uint32_t(kKeyPlayer)));
    }
}

// How good each player is in each role: worked out by the game's stats when a player comes to a place.
void rate(const Game& game, form::Page& p, const Look& now) {
    for (int i = 0; i < kFormPlaces; i++) {
        const uint16_t uid = now.f.players[i].uid;
        if (p.rated[i] == uid) continue;
        p.rated[i] = uid;
        const std::optional<game::Person> who = uid ? state().person(now.entries[i]) : std::nullopt;
        team::Player rated;
        rated.uid = uid;
        if (who) read_stats(game, now.entries[i], rated.stats);
        for (int role = 1; role <= 4; role++)
            p.good[i][role - 1] = int16_t(who ? std::lround(team::fitness(rated, who->position, role, kTeamBalanced) * form::kGoodUnit) : 0);
    }
}

void frame(const Game& game, const PageInput& in) {
    form::Page p = load_kept<form::Page>();
    if (p.mark != kMark) {
        load_shape(game);
        if (!kIe1) wr8(kScreenOpen, 1), name_captain(game);
        p = {};
        p.mark = kMark;
        const Look now = look();
        const uint16_t uid = rd16(asked() + 0x6Cu);  // back from another screen, on the same player
        for (int i = 0; i < kFormPlaces && uid; i++)
            if (now.f.players[i].uid == uid) p.place = uint8_t(i);
    }
    const Look now = look();
    form::keep_in_range(p, now.f);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.moved) --p.moved;
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            close_page(game, p);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        form::Result r;
        if (in.area >= 0) r = form::click(p, now.f, in.area);
        if (in.area < 0 || (in.pressed && form::only_over(in.area))) r = form::press(p, now.f, in.pressed, in.repeated);
        if (r.sound) p.refused = 0;
        if (r.leave != form::Leave::No && !can_leave(game)) r = {form::kSoundNo}, p.refused = 1;
        sound(game, uint32_t(r.sound));
        apply(game, p, r, now);
        if (r.leave != form::Leave::No) {
            p.leave = uint8_t(r.leave);
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        form::keep_in_range(p, look().f);
    }
    rate(game, p, look());
    store_kept(p);
}

void off(const Game& game) {
    if (load_kept<form::Page>().mark == kMark) game(code::kMembersBySpot, {tables(), side(), 0});
}

}  // namespace

const Page native::kFormationPage = {kScene, wanted, frame, forget, off};

bool native_formation_view(FormationView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    form::Page p = load_kept<form::Page>();
    if (p.mark != kMark) return true;
    const Look now = look();
    const form::Facts& f = now.f;
    form::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = FormMode(p.mode);
    v.place = p.place;
    if (v.mode == FormMode::Carry) v.carried = p.carried;
    v.dragged = p.dragged != 0;
    v.option = p.option, v.options = f.options, v.can_players = f.players_open;
    v.other_form = v.mode == FormMode::Team && form::can_change_form(f, p.place);
    v.refused = p.refused != 0;
    v.moved = float(p.moved) / form::kMovedFrames;
    if (p.moved) std::copy(std::begin(p.swapped), std::end(p.swapped), v.swapped);
    v.count = f.count, v.scroll = p.scroll, v.current = f.current;
    v.line = v.mode == FormMode::Shapes ? p.line : f.current;
    v.now = v.next = shape_of(rd16(tables() + kTeamShape));
    if (v.line >= 0 && v.line < f.count) {
        const Shape& shape = now.shapes[v.line];
        v.next = shape_of(shape.number);
        v.changes = v.line != f.current;
        v.name = item_name(shape.item);
        v.about = item_words(shape.item);
    }
    for (int i = 0; i < kFormShown && p.scroll + i < f.count; i++) {
        const Shape& shape = now.shapes[p.scroll + i];
        v.shown[i].item = shape.item;
        v.shown[i].name = item_name(shape.item);
        places_of(shape.number, v.shown[i].at);
    }
    form::strengths(p, f, f.role, -1, -1, v.strength);
    const bool over = v.carried >= 0 && form::can_swap(f, v.carried, p.place);
    form::strengths(p, f, v.next.role.data(), over ? v.carried : -1, over ? p.place : -1, v.strength_after);
    int unpacked = 0;
    for (int i = 0; i < kFormPlaces; i++) {
        const std::optional<game::Person> who = now.entries[i] ? state().person(now.entries[i]) : std::nullopt;
        v.refuses[i] = v.carried >= 0 && i != v.carried && !form::can_swap(f, v.carried, i);
        TeamPlayer& out = v.players[i];
        out.refuses = v.refuses[i];
        if (!who) continue;
        out.uid = who->uid;
        out.name = letters_at(who->nickname_at, 16);
        out.position = who->position, out.element = who->element, out.captain = who->captain;
        if (v.carried >= 0 && i != v.carried && !out.refuses)
            if (const std::optional<int> gain = form::gain(p, f, v.carried, i)) out.rated = true, out.gain = *gain;
        out.level = rd8(who->entry + 0xAAu);
        v.fp[i] = std::min<int>(who->fp, who->fp_max), v.fp_max[i] = who->fp_max;
        v.locked[i] = out.locked = form::locked(f, i);
        if (f.players[i].flags & kKeyPlayer) v.key = i;
        unpacked += native_portrait(who->entry, PageTeam::Ours, out, unpacked < 3);
    }
    return true;
}

#else

bool native_formation_view(FormationView&) { return false; }

#endif

}  // namespace ntr
