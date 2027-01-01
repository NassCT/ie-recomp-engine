// The page of a training spot, before and after: the prices and the team read from the game, its library called to pay
// and to train, and what the page shows (native_train.h). Its rules are train_rules.h, what it shares with the other
// pages native_game.h.
//
// What the screens do was read in IE1's overlays 50 and 49 and IE2's 55 and 54, then checked on them.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/field_menu.h>
#include <ntr/native_train.h>

#include <algorithm>
#include <optional>

#include "native_game.h"
#include "train_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kChoice = 0x6C, kGiven = 0x6B;                    // the two scenes: who trains, what it gave
constexpr uint32_t mark_of(uint32_t scene) { return kept_mark(scene, 1); }  // the version goes up when train::Page changes
constexpr uint32_t kFlags = per_game(0x020D4280u, 0x020D3B60u), kAsked = kFlags + 0x5C24;  // the argument of a scene: here the spot's number
constexpr uint32_t kTrainee = kIe1 ? 0x1188A : 0x11956;              // from the tables: who was chosen
constexpr uint32_t kTimesTrained = 0xBE;                             // from an entry
constexpr uint32_t kSaysChosen = 0x192, kSaysDone = 0x193;           // to the story
constexpr uint32_t kSaid = kFlags + 0x5C20;                          // whether something was

int spot_asked() { return int(rd32(kAsked) & 0xFF); }
bool wanted() { return train::is_spot(spot_asked()); }
void forget() {}

uint32_t stat_kind(int spot) {  // the game's number of a stat
    constexpr uint8_t kinds[kTrainStats] = {0x1E, 0x1F, 0x21, 0x20, 0x22, 0x24, 0x23};
    return kinds[train::stat_of(spot)];
}

int number_at(int place) {  // of the cartridge's list
    const std::vector<uint8_t>& f = native_file("/data_iz/logic/TokkunData.dat");
    const size_t at = size_t(place) * 2;
    return at + 2 <= f.size() ? f[at] | f[at + 1] << 8 : 0;
}

train::Facts look(const train::Page& p) {
    train::Facts f;
    f.money = int(state().money());
    for (int i = 0; i < kTrainPlayers; i++) {
        const uint32_t e = state().roster_place(uint32_t(i));
        if (!e) continue;
        f.players[i] = rd16(e + 0x42u);
        f.price[i] = number_at(train::price_at(p.spot, rd8(e + kTimesTrained)));
    }
    return f;
}

// What the game would let each of them gain: asked once, nothing changes it while the page is open.
void ask(const Game& game, train::Page& p) {
    const uint32_t kind = stat_kind(p.spot);
    for (int i = 0; i < kTrainPlayers; i++) {
        const uint32_t e = state().roster_place(uint32_t(i));
        if (!e) continue;
        const int room = int(game(code::kStatRoom, {tables(), e, kind}));
        const bool can = room > 0 && int(game(code::kRaiseStat, {tables(), e, kind, 1, 0})) > 0;
        p.can |= uint16_t(can << i);
        p.room[i] = uint8_t(can ? std::min(room, 0xFF) : 0);
        int16_t stats[8];
        read_stats(game, e, stats);
        p.level[i] = uint8_t(stats[0]);
        p.stat[i] = uint8_t(std::clamp<int>(stats[1 + train::stat_of(p.spot)], 0, 0xFF));
    }
}

// The DS screen lists those who play in their second form in their usual one, then turns them back: it leaves its mark on
// what the game keeps of that form.
void turn_and_back(const Game& game) {
    for (uint32_t i = 0; i < uint32_t(kTrainPlayers); i++) {
        const uint32_t e = state().roster_place(i), uid = e ? rd16(e + 0x42u) : 0;
        const uint32_t usual = uid ? game(code::kUsualForm, {tables(), uid}) : 0;
        if (!usual) continue;
        game(code::kChangeForm, {tables(), uid, 0});
        game(code::kChangeForm, {tables(), usual, 0});
    }
}

void copy_entry(uint32_t entry, uint8_t (&kept)[0xFC], bool back) {
    for (uint32_t i = 0; i < sizeof kept; i++) {
        if (back) wr8(entry + i, kept[i]);
        else kept[i] = rd8(entry + i);
    }
}

// The training itself, as the DS screen does it while it opens: one of three gains, for the player and for their other form.
void give(const Game& game, train::Page& p) {
    p.trained = rd16(tables() + kTrainee);
    uint32_t e = p.trained ? entry_by_uid(game, p.trained) : 0;
    if (!e) return;
    const uint32_t kind = stat_kind(p.spot);
    const int luck = train::luck_of(game(code::kRandom, {100}));
    const uint32_t gain = uint32_t(number_at(train::gain_at(p.spot, rd8(e + kTimesTrained), luck)));
    copy_entry(e, p.entry[0], false);
    read_stats(game, e, p.before);
    p.other = uint16_t(game(code::kOtherForm, {tables(), p.trained}));
    if (p.other) {
        game(code::kChangeForm, {tables(), p.trained, 0});
        if (const uint32_t there = entry_by_uid(game, p.other)) {
            copy_entry(there, p.entry[1], false);
            game(code::kRaiseStat, {tables(), there, kind, gain, 1});
        }
        game(code::kChangeForm, {tables(), p.other, 0});
        e = entry_by_uid(game, p.trained);
        if (!e) return;
    }
    if (game(code::kRoleOf, {tables(), e}) == 1) {  // the goalkeeper of the match's team
        wr16(e + 0xF0u, rd16(e + 0xF0u) | 0x80);
        game(code::kKeepsGoal, {tables(), e, 1, 0, 3, 0, 1});
        wr16(e + 0xF0u, rd16(e + 0xF0u) & 0xFF7F);
    }
    const uint32_t room = game(code::kStatRoom, {tables(), e, kind});
    p.full = game(code::kRaiseStat, {tables(), e, kind, gain, 1}) == room;
    wr8(e + kTimesTrained, uint8_t(std::min(int(rd8(e + kTimesTrained)) + 1, train::kTimes - 1)));
    read_stats(game, e, p.after);
}

void act(const Game& game, train::Page& p, const train::Facts& f, train::Result r) {
    if (r.train) {
        game(code::kGiveMoney, {tables(), uint32_t(-f.price[p.player])});
        game(code::kTellStory, {kFlags, kSaysChosen, r.train});
        wr16(tables() + kTrainee, r.train);
        p.chosen = r.train;
    } else if (r.leave && mode_of(p) == TrainMode::Done) {
        game(code::kTellStory, {kFlags, kSaysDone, 0});
    }
    sound(game, uint32_t(r.sound));
}

void frame_of(uint32_t scene, const Game& game, const PageInput& in) {
    constexpr uint32_t kSoundGiven = 0x16;
    train::Page p = load_kept<train::Page>();
    if (p.mark != mark_of(scene)) {
        p = {};
        p.mark = mark_of(scene);
        p.spot = uint8_t(spot_asked());
        if (scene == kGiven) {
            set(p, TrainMode::Done);
            give(game, p);
            sound(game, kSoundGiven);
        } else {
            refresh_team(game);
            turn_and_back(game);
            ask(game, p);
        }
    }
    const train::Facts f = look(p);
    train::keep_in_range(p, f);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.quiet) --p.quiet;
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, scene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        const train::Result r = in.area >= 0 ? train::click(p, f, in.area) : train::press(p, f, in.pressed, in.repeated);
        act(game, p, f, r);
        if (r.leave) {
            p.leaving = kFadeFrames;
            fade_out(game);
        }
    }
    store_kept(p);
}
void frame_choice(const Game& game, const PageInput& in) { frame_of(kChoice, game, in); }
void frame_given(const Game& game, const PageInput& in) { frame_of(kGiven, game, in); }

// Both DS screens start over: what was paid as the page closed is given back, and the training given is taken back for
// them to give.
void off_choice(const Game& game) {
    const train::Page p = load_kept<train::Page>();
    if (p.mark != mark_of(kChoice) || !p.chosen || p.player >= kTrainPlayers) return;
    game(code::kGiveMoney, {tables(), uint32_t(look(p).price[p.player])});
    wr32(kSaid, 0);
}
void off_given(const Game& game) {
    train::Page p = load_kept<train::Page>();
    if (p.mark != mark_of(kGiven) || !p.trained) return;
    if (p.leaving) wr32(kSaid, 0);
    if (p.other) {
        game(code::kChangeForm, {tables(), p.trained, 0});
        if (const uint32_t e = entry_by_uid(game, p.other)) copy_entry(e, p.entry[1], true);
        game(code::kChangeForm, {tables(), p.other, 0});
    }
    if (const uint32_t e = entry_by_uid(game, p.trained)) copy_entry(e, p.entry[0], true);
}

bool read_player(uint32_t entry, TeamPlayer& out, bool unpack) {
    const std::optional<game::Person> who = entry ? state().person(entry) : std::nullopt;
    if (!who) return false;
    out.uid = who->uid;
    out.name = letters_at(who->nickname_at, 16);
    out.position = who->position, out.element = who->element;
    return native_portrait(entry, PageTeam::Ours, out, unpack);
}

}  // namespace

const Page native::kTrainPage = {kChoice, wanted, frame_choice, forget, off_choice, false, 0x5D};
const Page native::kTrainedPage = {kGiven, wanted, frame_given, forget, off_given, false, 0};

bool native_train_view(TrainView& v) {
    const bool given = page_shown(kGiven);
    if (!given && !page_shown(kChoice)) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    train::Page p = load_kept<train::Page>();
    if (p.mark != mark_of(given ? kGiven : kChoice) || !train::is_spot(p.spot)) return true;
    const train::Facts f = look(p);
    train::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = mode_of(p);
    v.stat = train::stat_of(p.spot), v.hard = train::hard(p.spot);
    v.money = f.money, v.money_word = points_word(0);
    v.player = p.player, v.yes = p.yes != 0;
    if (given) {
        read_player(state().roster_entry(p.trained), v.who, true);
        v.who.level = p.after[0];
        for (int k = 0; k < kTrainStats; k++) v.before[k] = p.before[k + 1], v.after[k] = p.after[k + 1];
        v.full = p.full != 0;
        return true;
    }
    int unpacked = 0;
    for (int i = 0; i < kTrainPlayers; i++) {
        if (!f.players[i]) continue;
        TrainPlayer& out = v.players[i];
        unpacked += read_player(state().roster_place(uint32_t(i)), out.who, unpacked < 3);
        out.who.level = p.level[i];
        out.stat = p.stat[i], out.room = p.room[i], out.price = f.price[i], out.why = train::why(p, f, i);
    }
    return true;
}

#else

bool native_train_view(TrainView&) { return false; }

#endif

}  // namespace ntr
