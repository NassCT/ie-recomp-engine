// The page where a technique is passed on: the team, what they learned and the prices read from the game, its library
// called to pay and to teach, and what the page shows (native_pass.h). Its rules are pass_rules.h, what it shares with
// the other pages native_game.h.
//
// What the screens do was read in IE1's overlays 54 and 53 and IE2's 59 and 58, then checked on them.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/field_menu.h>
#include <ntr/native_pass.h>

#include <algorithm>
#include <optional>

#include "native_game.h"
#include "pass_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kSwapTimes = per_game(0x02080830u, 0x02082188u);  // (entry, place, 0, 0): what is counted for that place, from the start
constexpr uint32_t kTeach = per_game(0x020730DCu, 0x020822BCu);      // IE1: (tables, entry, technique, place, 1: weak or not); IE2: (entry, place, technique, 1)

constexpr uint32_t kScene = 0x6E;                                    // who; which one is 0x6D, which this page does too
constexpr uint32_t kMark = kept_mark(kScene, 1);                     // the version goes up when pass::Page changes
constexpr uint32_t kFlags = per_game(0x020D4280u, 0x020D3B60u);
constexpr uint32_t kSaid = kFlags + 0x5C20;                          // whether something was said to the story
constexpr uint32_t kSaysNothing = 0x1C3, kSaysPassed = 0x1C4;
constexpr uint32_t kPair = kIe1 ? 0x11886 : 0x11952;                 // from the tables: who gives, then who receives
constexpr uint8_t kManual = 15, kStatKind = 9;                       // the kinds of an item, of a technique's record
constexpr uint32_t kItems = 0x400;

bool wanted() { return true; }
void forget() {}

uint32_t record_of(uint32_t id) { return id && id < 0x200 ? rd32(tables() + NTR_MATCH_COMMANDS) + id * 28u : 0; }

// The last manual that teaches it says what it is worth; without one it is free.
int price_of(uint32_t id) {
    int price = 0;
    if (!id) return price;
    for (uint32_t i = 1; i < kItems; i++)
        if (const Item it = item_at(i); it.kind == kManual && it.number() == int(id)) price = pass::price_of(it.price);
    return price;
}

pass::Facts look(const pass::Page& p) {
    pass::Facts f;
    f.money = int(state().money());
    for (uint32_t i = 0; i < uint32_t(kPassPlayers); i++) {
        const uint32_t e = state().roster_place(i);
        if (!e) continue;
        f.players[f.count] = rd16(e + 0x42u);
        for (uint32_t k = 0; k < uint32_t(kPassSlots); k++) f.learned[f.count][k] = rd16(e + 0x98u + 2 * (pass::kLearned + k));
        f.form[f.count] = !kIe1 && other_form(f.players[f.count]);
        f.count++;
    }
    if (pass::mode_of(p) < PassMode::Technique) return f;
    if (p.giver < f.count) {
        for (int k = 0; k < kPassSlots; k++) {
            const uint16_t id = f.learned[p.giver][k];
            f.price[k] = price_of(id);
            f.never[k] = record_of(id) && rd8(record_of(id)) == kStatKind;
        }
    }
    if (const uint32_t e = p.receiver < f.count ? state().roster_entry(f.players[p.receiver]) : 0)
        for (uint32_t k = 0; k < uint32_t(pass::kKnown); k++) f.known[k] = rd16(e + 0x98u + 2 * k);
    return f;
}

// As the DS screen opens: everyone is where our formation has them, and the other side wears our shirt.
void stand(const Game& game) {
    const uint32_t ours = team_line(0), theirs = team_line(1), shirt = rd16(ours + 0x28u);
    const bool other = game(code::kSide, {}) != rd8(save_data() + (kIe1 ? 0x88u : 0x8Au));
    game(code::kLoadFormation, {tables(), rd16(ours + 0x22u), other, 0});
    wr16(theirs + 0x28u, uint16_t(shirt ? shirt : rd16(ours + 0x26u)));
    wr8(theirs + 0x2Cu, rd8(ours + 0x2Cu));
}

void tell(const Game& game, uint32_t what) { game(code::kTellStory, {kFlags, what, 0}); }

void pass_on(const Game& game, pass::Page& p, const pass::Facts& f) {
    const uint32_t e = entry_by_uid(game, f.players[p.receiver]), slot = uint32_t(pass::kLearned + p.to), id = f.learned[p.giver][p.technique];
    if (!e) return;
    p.done = f.players[p.receiver];
    p.paid = f.price[p.technique];
    for (uint32_t i = 0; i < sizeof p.entry; i++) p.entry[i] = rd8(e + i);
    game(code::kGiveMoney, {tables(), uint32_t(-p.paid)});
    if (kIe1) {
        game(kSwapTimes, {e, slot, 0, 0});
        game(kTeach, {tables(), e, id, slot, 1});
    } else {
        game(kTeach, {e, slot, id, 1});
        game(kSwapTimes, {e, slot, 0, 0});
    }
}

void act(const Game& game, pass::Page& p, const pass::Facts& f, pass::Result r) {
    if (r.pair) {
        wr16(tables() + kPair, f.players[p.giver]);
        wr16(tables() + kPair + 2, f.players[p.receiver]);
        const uint32_t e = entry_by_uid(game, f.players[p.receiver]);
        p.weak = 0;
        for (int k = 0; k < kPassSlots; k++)
            if (const uint32_t record = record_of(f.learned[p.giver][k]); record && e && !game(code::kCanLearn, {tables(), e, record, 1})) p.weak |= uint8_t(1 << k);
    }
    if (r.form) game(code::kChangeForm, {tables(), f.players[p.player], 0});
    if (r.pass) pass_on(game, p, f);
    if (r.leave) {
        tell(game, r.pass ? kSaysPassed : kSaysNothing);
        p.told = 1;
        p.leaving = kFadeFrames;
        fade_out(game);
    }
    sound(game, uint32_t(r.sound));
}

void frame(const Game& game, const PageInput& in) {
    pass::Page p = load_kept<pass::Page>();
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        stand(game);
        game(code::kLoadLearning, {tables()});
    }
    pass::Facts f = look(p);
    pass::keep_in_range(p, f);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.quiet) --p.quiet;
    if (p.leaving) {
        p.leaving = int16_t(std::clamp<int>(p.leaving, 1, kFadeFrames) - 1);
        if (!p.leaving) {
            p.mark = 0;
            store_kept(p);
            game(code::kDropLearning, {tables()});
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        act(game, p, f, in.area >= 0 ? pass::click(p, f, in.area) : pass::press(p, f, in.pressed, in.repeated));
    }
    store_kept(p);
}

// The DS screens start over: what was given is taken back, and paid back.
void off(const Game& game) {
    const pass::Page p = load_kept<pass::Page>();
    if (p.mark == kMark && p.told) wr32(kSaid, 0);
    if (p.mark == kMark && p.done) {
        if (const uint32_t e = entry_by_uid(game, p.done))
            for (uint32_t i = 0; i < sizeof p.entry; i++) wr8(e + i, p.entry[i]);
        game(code::kGiveMoney, {tables(), uint32_t(p.paid)});
    }
    game(code::kDropLearning, {tables()});
}

}  // namespace

const Page native::kPassPage = {kScene, wanted, frame, forget, off, false, 0x5D};

bool native_pass_view(PassView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    pass::Page p = load_kept<pass::Page>();
    if (p.mark != kMark) return true;
    const pass::Facts f = look(p);
    pass::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = pass::mode_of(p);
    v.count = f.count, v.player = p.player;
    v.other_form = pass::can_form(p, f);
    v.giver = v.mode == PassMode::Giver ? p.player : p.giver;
    v.receiver = v.mode == PassMode::Giver ? -1 : v.mode > PassMode::Receiver ? p.receiver : p.player == p.giver ? -1 : p.player;
    v.technique = p.technique, v.to = p.to, v.yes = p.yes != 0, v.done = p.told != 0;
    v.weak = p.weak >> p.technique & 1;
    v.money = f.money, v.money_word = points_word(0);
    int unpacked = 0;
    for (int i = 0; i < f.count; i++) {
        v.gives[i] = pass::gives(f, i);
        const std::optional<game::Person> who = state().person(state().roster_entry(f.players[i]));
        if (!who) continue;
        TeamPlayer& out = v.players[i];
        out.uid = who->uid;
        out.name = letters_at(who->nickname_at, 16);
        out.position = who->position, out.element = who->element;
        out.level = rd8(who->entry + 0xAAu);
        unpacked += native_portrait(who->entry, PageTeam::Ours, out, unpacked < 3);
    }
    if (!f.count) return true;
    for (int k = 0; k < kPassSlots; k++) {
        v.give[k].known = read_technique(f.learned[v.giver][k], 0, v.give[k].what);
        if (v.receiver >= 0) v.place[k].known = read_technique(f.learned[v.receiver][k], 0, v.place[k].what);
        v.price[k] = v.mode > PassMode::Receiver ? f.price[k] : price_of(f.learned[v.giver][k]);
        if (v.mode > PassMode::Receiver && !p.told) v.why[k] = pass::why(p, f, k);
    }
    if (v.mode > PassMode::Receiver) v.about = technique_words(f.learned[p.giver][p.technique]);
    return true;
}

#else

bool native_pass_view(PassView&) { return false; }

#endif

}  // namespace ntr
