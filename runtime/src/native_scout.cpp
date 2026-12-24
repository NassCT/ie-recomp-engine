// The page of the players found, for the recruiting and for the transfers: who the search finds, their levels and their
// prices read from the game, its library called to have them on the other side while the page shows them and to take
// one, and what the page shows (native_scout.h). Its rules are scout_rules.h, what it shares with the other pages
// native_game.h.
//
// What the screens do was read in IE1's overlays 35 and 19 and IE2's 40 and 19, then checked on them.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/dialogue_box.h>
#include <ntr/field_menu.h>
#include <ntr/native_scout.h>

#include <algorithm>
#include <optional>

#include "native_game.h"
#include "scout_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

namespace code {
using namespace native::code;
constexpr uint32_t kRecruitsKept = per_game(0x02116FC8u, 0x02118894u);    // (tables, list written): how many
constexpr uint32_t kRecruitsFind = per_game(0x02115314u, 0x02116C1Cu);    // (tables, list written, the most): how many
constexpr uint32_t kRecruitsKeep = per_game(0x021170E4u, 0x021189B4u);    // (tables, uids, how many)
constexpr uint32_t kRecruitsDrop = per_game(0x02117138u, 0x02118A08u);    // (tables)
constexpr uint32_t kTransfersKept = per_game(0x02117150u, 0x02118A20u);
constexpr uint32_t kTransfersFind = per_game(0x02116A90u, 0x021183A0u);   // ... then the team
constexpr uint32_t kTransfersForget = per_game(0x02116F40u, 0x02118808u); // (tables): everyone may be found again
constexpr uint32_t kTransfersKeep = per_game(0x021171E4u, 0x02118AB4u);   // (tables, list, how many)
constexpr uint32_t kTransfersDrop = per_game(0x02117268u, 0x02118B38u);
constexpr uint32_t kJoinSide = per_game(0x0207B00Cu, 0x0207C5F0u);        // (tables, side, uid, 0, 0, 1, 0); 0: done
constexpr uint32_t kSetLevel = per_game(0x0207E5A4u, 0x0207FE60u);        // (tables, entry, level, 0)
constexpr uint32_t kRested = per_game(0x0207EF30u, 0x020807ECu);          // (tables, uid): all their points
constexpr uint32_t kIsMember = per_game(0x02078EA8u, 0x0207A1B4u);        // (tables, uid): in our team
constexpr uint32_t kSecondBoots = per_game(0x02082D80u, 0x02084A50u);     // (tables, uid, 1)
constexpr uint32_t kPutOn = per_game(0x020777E4u, 0x02078AB4u);           // (tables, entry, item, place, 1): from nowhere
constexpr uint32_t kSetPoints = per_game(0x02076868u, 0x02077AF8u);       // (tables, friendship)
constexpr uint32_t kFadeIn = per_game(0x02132ADCu, 0x02133978u);          // (frames): the two screens, from black
constexpr uint32_t kSearchDone = per_game(0x020526ECu, 0x020528B0u);      // (the field, which one, 1)
constexpr uint32_t kSearchPlace = moved(0x02052628u);                     // IE1: (the field, which one, 1, where, 0)
}  // namespace code

constexpr uint32_t kRecruits = 0x86, kTransfers = 0x89;              // the two scenes
constexpr uint32_t mark_of(uint32_t scene) { return kept_mark(scene, 1); }  // the version goes up when scout::Page changes
constexpr uint32_t kConditions = 0x85, kTeams = 0x88;                // where the conditions are chosen
constexpr uint32_t kFlags = per_game(0x020D4280u, 0x020D3B60u), kSaid = kFlags + 0x5C20;
constexpr uint32_t kFades = per_game(0x020C4E00u, 0x020C47C0u);      // the first screen's fade: 2 while it darkens, then its level
constexpr uint32_t kField = per_game(0x020D9ED8u, 0x020D97B8u);
constexpr uint32_t kComing = per_game(0x020C4BA2u, 0x020C4574u);     // who was recruited, for the story
constexpr uint32_t kRecruitsOpen = kIe1 ? 0x5E0 : 0x5E8, kTransfersOpen = kIe1 ? 0x5E5 : 0x5ED;  // from the save's data
constexpr uint32_t kTransfersTeam = kIe1 ? 0x5E4 : 0x5EC;
constexpr uint32_t kGone = moved(0x020CB618u), kGoneSize = 0x70, kGones = 3;  // IE2: who left the team, as they were
constexpr uint32_t kSide = 1, kUid = 0xFFF, kFoundSide = 0x8000;     // the other side has them while they are shown
constexpr uint32_t kOutsiders = 0x12C;                               // IE1: a uid past it is of a club, not of our school

// What is said to the story; the transfers' numbers are a hundred further.
enum Says : uint32_t { kSaysOpen = 0x64, kSaysList, kSaysLeave, kSaysClosed, kSaysTaken = 0x6A, kSaysOthers, kSaysAgain, kSaysChange, kSaysAsk, kSaysPoor, kSaysMember };

bool wanted() { return true; }
void forget() {}

void tell(const Game& game, uint32_t scene, uint32_t what, uint32_t number = 0) {
    game(code::kTellStory, {kFlags, what + (scene == kTransfers ? 100u : 0u), number});
}

// A line of the prices: the level, then what the player asks for.
std::optional<Line> price_line(uint32_t scene, int price) {
    const char* const path = scene == kTransfers ? "/data_iz/logic/HeadhuntData.dat" : "/data_iz/logic/ScoutData.dat";
    const std::vector<uint8_t>& f = native_file(path);
    const size_t count = f.size() >= 2 ? size_t(f[0] | f[1] << 8) : 0, at = 2 + size_t(price - 1) * 4;
    if (price < 1 || size_t(price) > count || at + 4 > f.size()) return std::nullopt;
    return Line{&f[at]};
}

uint32_t entry_of(const Game& game, uint32_t uid) { return entry_by_uid(game, uid | kFoundSide); }

// IE2 keeps who left our team as they were: they come back with their level and what they know.
uint32_t gone_as(uint32_t uid) {
    for (uint32_t i = 0; !kIe1 && i < kGones; i++)
        if (uid && rd16(kGone + i * kGoneSize + 4) == uid) return kGone + i * kGoneSize;
    return 0;
}

void look_the_same(const Game& game, uint32_t scene) {  // the other side wears what ours does
    const uint32_t ours = game(code::kGetTeam, {tables(), 0}), theirs = game(code::kGetTeam, {tables(), kSide});
    wr16(theirs + 0x28u, rd16(ours + 0x28u) ? rd16(ours + 0x28u) : rd16(ours + 0x26u));
    wr16(theirs + 0x30u, rd16(ours + 0x30u));
    if (!kIe1 || scene == kRecruits) wr16(theirs + 0x32u, rd16(ours + 0x32u));
    wr8(theirs + 0x2Cu, rd8(ours + 0x2Cu));
}

void open_page(const Game& game, uint32_t scene, scout::Page& p) {
    const bool transfer = scene == kTransfers;
    constexpr uint32_t kList = kScratch, kUids = kScratch + 0x40;
    p = {};
    p.mark = mark_of(scene);
    look_the_same(game, scene);
    for (uint32_t i = 0; i < 0x40; i += 4) wr32(kList + i, 0);
    uint32_t count = game(transfer ? code::kTransfersKept : code::kRecruitsKept, {tables(), kList}) & 0xFF;
    if (!count && transfer) {
        count = game(code::kTransfersFind, {tables(), kList, kScoutPlayers, rd8(save_data() + kTransfersTeam)}) & 0xFF;
        // IE1's routine asks a variable it never set whether to forget who was shown: under the DS screen the answer is
        // always yes, from here it would be what the stack holds.
        if (kIe1 && count) game(code::kTransfersForget, {tables()});
        game(code::kTransfersKeep, {tables(), kList, count});
    } else if (!count) {
        count = game(code::kRecruitsFind, {tables(), kList, kScoutPlayers}) & 0xFF;
        for (uint32_t i = 0; i < std::min<uint32_t>(count, kScoutPlayers); i++) wr16(kUids + 2 * i, rd16(kList + 12 * i + 4));
        game(code::kRecruitsKeep, {tables(), kUids, count});
    }
    scout::Found found[kScoutPlayers];
    count = std::min<uint32_t>(count, kScoutPlayers);
    for (uint32_t i = 0; i < count; i++) {
        std::array<uint32_t, 3> words;
        for (uint32_t k = 0; k < 3; k++) words[k] = rd32(kList + 12 * i + 4 * k);
        found[i] = std::bit_cast<scout::Found>(words);
    }
    const uint32_t theirs = game(code::kGetTeam, {tables(), kSide});
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t uid = found[i].uid & kUid;
        if (game(code::kJoinSide, {tables(), kSide, uid, 0, 0, 1, 0})) continue;
        const uint32_t e = entry_of(game, uid);
        p.entry[p.count] = e;
        if (const uint32_t was = !transfer && e ? gone_as(uid) : 0) {
            for (uint32_t k = 0; k < kGoneSize; k += 4) wr32(e + 0x60u + k, rd32(was + k));
            wr8(e + 0xB6u, 1);
            game(code::kKeepsGoal, {tables(), e, 1, 0, 0, 0, 1});
            game(code::kRested, {tables(), uid | kFoundSide});
        }
        if (e) {
            const bool second = !(kIe1 && transfer) && game(code::kSecondBoots, {tables(), uid | kFoundSide, 1});
            game(code::kPutOn, {tables(), e, rd16(theirs + (second ? 0x32u : 0x30u)), 0, 1});
        }
        p.found[p.count++] = found[i];
    }
    if (!transfer) wr8(save_data() + kRecruitsOpen, 1);
    for (int i = 0; i < p.count; i++) {
        const uint32_t uid = p.found[i].uid & kUid, e = p.entry[i];
        p.members |= uint8_t((game(code::kIsMember, {tables(), uid}) != 0) << i);
        const std::optional<Line> line = price_line(scene, p.found[i].price);
        if (line) p.price[i] = uint16_t(transfer ? line->u8(2) : line->u16(2));
        if (!e) continue;
        if (line && (transfer || !gone_as(uid))) game(code::kSetLevel, {tables(), e, uint32_t(line->u8(0)), 0});
        game(code::kRested, {tables(), uid | kFoundSide});
        read_stats(game, e, p.stats[i]);
    }
    game(code::kFadeIn, {kFadeFrames});  // under the page: what is said over it is of the game's screen, and so as dark
    tell(game, scene, kSaysOpen);
}

// Nobody stays on the other side.
void close_list(const Game& game, uint32_t scene, const scout::Page& p) {
    for (int i = 0; i < std::min<int>(p.count, kScoutPlayers); i++) game(code::kLeaveClub, {tables(), kSide, p.found[i].uid & kUid, 1});
    wr8(save_data() + (scene == kTransfers ? kTransfersOpen : kRecruitsOpen), 0);
}

// The player is paid for, and is on the way.
void take(const Game& game, uint32_t scene, scout::Page& p) {
    const scout::Found who = p.found[p.line];
    const uint32_t uid = who.uid & kUid, which = scene == kTransfers ? 9 : 10;
    game(code::kSetPoints, {tables(), state().friendship() - p.price[p.line]});
    game(code::kLeaveClub, {tables(), kSide, uid, 1});
    std::copy(p.found + p.line + 1, p.found + p.count, p.found + p.line);  // the rest of the page closes with it
    p.count--;
    if (kIe1) {
        game(code::kSearchDone, {kField, which, 1});
        game(code::kSearchPlace, {kField, which, 1, who.where, 0});
    }
    if (scene == kRecruits) game(code::kSearchDone, {kField, which, 1});
    if (!kIe1 || scene == kRecruits) wr16(kComing, uint16_t(uid));
}

void finish(const Game& game, uint32_t scene, scout::Page& p) {
    const scout::End end = scout::End(p.end);
    if (end == scout::End::Take) take(game, scene, p);
    if (end == scout::End::Again) game(scene == kTransfers ? code::kTransfersDrop : code::kRecruitsDrop, {tables()});
    close_list(game, scene, p);
    tell(game, scene, kSaysClosed);
    if (!kIe1 && end == scout::End::Again) {  // IE2's screen starts over by itself; IE1's is opened again by the field
        open_page(game, scene, p);
        store_kept(p);
        return;
    }
    p.mark = 0;
    store_kept(p);
    if (kIe1 && end == scout::End::Change) leave_page(game, scene, scene == kTransfers ? kTeams : kConditions, true);
    else leave_page(game, scene, 0);
}

void act(const Game& game, uint32_t scene, scout::Page& p, const scout::Result& r, bool asked_now) {
    if (asked_now && mode_of(p) == ScoutMode::Sure) tell(game, scene, kSaysAsk, p.found[p.line].uid | kFoundSide);
    if (asked_now && mode_of(p) == ScoutMode::Again) tell(game, scene, kSaysOthers);
    if (r.sound == scout::kSoundNo && p.count) tell(game, scene, p.members >> p.line & 1 ? kSaysMember : kSaysPoor);
    sound(game, uint32_t(r.sound));
    if (r.end == scout::End::No) return;
    if (r.end == scout::End::Take) tell(game, scene, kSaysTaken, p.found[p.line].uid & kUid);
    else tell(game, scene, r.end == scout::End::Again ? kSaysAgain : r.end == scout::End::Change ? kSaysChange : kSaysLeave);
    p.end = uint8_t(r.end);
    p.mode = uint8_t(ScoutMode::List);
    p.frames = kFadeFrames;  // counted again from here, for `ending`
}

// Like the DS screens, the page stays until the story, which has a last word to say over it, darkens the screen. Where
// nobody says anything it closes by itself.
void ending(const Game& game, scout::Page& p) {
    constexpr int kSilence = kFadeFrames + 60;
    if (dialogue_open()) p.frames = kFadeFrames;
    const bool darkened = rd32(kFades) == 2 || int16_t(rd16(kFades + 4)) <= -0x100;
    if (!darkened && p.frames < kSilence) return;
    if (!darkened) fade_out(game);
    p.leaving = kFadeFrames;
}

void frame_of(uint32_t scene, const Game& game, const PageInput& in) {
    scout::Page p = load_kept<scout::Page>();
    if (p.mark != mark_of(scene)) open_page(game, scene, p);
    const int points = int(state().friendship());
    scout::keep_in_range(p, points);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.quiet) --p.quiet;
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            finish(game, scene, p);
            return;
        }
    } else if (p.end) {
        ending(game, p);
    } else if (p.frames == kFadeFrames) {
        tell(game, scene, kSaysList, p.count);
    } else if (p.frames > kFadeFrames) {
        const ScoutMode before = mode_of(p);
        const scout::Result r = in.area >= 0 ? scout::click(p, points, in.area) : scout::press(p, points, in.pressed, in.repeated);
        act(game, scene, p, r, before == ScoutMode::List && mode_of(p) != before);
        if (before != ScoutMode::List && mode_of(p) == ScoutMode::List && !p.end) tell(game, scene, kSaysList, p.count);
    }
    if (p.count) ask_levels(game, p.entry[p.line]);
    store_kept(p);
}
void frame_recruits(const Game& game, const PageInput& in) { frame_of(kRecruits, game, in); }
void frame_transfers(const Game& game, const PageInput& in) { frame_of(kTransfers, game, in); }

// The DS screens find the list again: it is the game's. Nothing was paid yet, even in the closing fade.
void off_of(uint32_t scene, const Game& game) {
    const scout::Page p = load_kept<scout::Page>();
    if (p.mark != mark_of(scene)) return;
    close_list(game, scene, p);
    if (p.end) wr32(kSaid, 0);
}
void off_recruits(const Game& game) { off_of(kRecruits, game); }
void off_transfers(const Game& game) { off_of(kTransfers, game); }

// Their school, or their club: the lines of two lists of the cartridge.
std::string from_where(uint32_t entry, const scout::Found& who, bool transfer) {
    const auto name = [](const char* path, size_t size, int number) {
        const std::optional<Line> line = number ? cartridge_line(path, size, size_t(number)) : std::nullopt;
        return line ? line->text(0, 32) : std::string();
    };
    const std::string club = name("/data_iz/logic/" NTR_LANGUAGE "/clubinfo.dat", 0x20, who.club);
    const std::string school = name("/data_iz/logic/" NTR_LANGUAGE "/schinfo.dat", 0x30, rd8(entry + 0x41u));
    if (kIe1 && !transfer) return (who.uid & kUid) > kOutsiders ? club : school;
    if (club.empty()) return school;
    return school.empty() || !transfer ? club : school + "  ·  " + club;
}

bool read_player(uint32_t entry, bool transfer, TeamPlayer& out, bool unpack) {
    const std::optional<game::Person> who = entry ? state().person(entry) : std::nullopt;
    if (!who) return false;
    out.uid = who->uid;
    out.name = letters_at(who->nickname_at, 16);
    out.position = who->position, out.element = who->element;
    if (!transfer) return native_portrait(entry, PageTeam::Ours, out, unpack);
    const std::vector<uint8_t> team = native_packed("/data_iz/logic/" NTR_LANGUAGE "/team", rd8(entry + 0x41u));  // in their team's
    if (team.size() < 0x2A) return native_portrait(entry, PageTeam::Ours, out, unpack);
    const Line of{team.data()};
    uint32_t variant = 0;  // the goalkeeper's
    for (size_t at = 0x40; at + 8 <= team.size(); at += 8)
        if ((of.u16(at) & kUid) == (out.uid & kUid)) variant = of.u8(at + 2) == 1;
    return native_face({who->head, who->build, who->neck, who->girl}, uint32_t(of.u16(0x28) ? of.u16(0x28) : of.u16(0x26)), variant, out, unpack);
}

}  // namespace

const Page native::kScoutPage = {kRecruits, wanted, frame_recruits, forget, off_recruits};
const Page native::kTransferPage = {kTransfers, wanted, frame_transfers, forget, off_transfers};

bool native_scout_view(ScoutView& v) {
    const bool transfer = page_shown(kTransfers);
    if (!transfer && !page_shown(kRecruits)) return false;
    v = {};
    v.dark = 1;
    v.transfer = transfer;
    scout::Page p = load_kept<scout::Page>();
    if (p.mark != mark_of(transfer ? kTransfers : kRecruits)) return true;
    v.points = int(state().friendship()), v.points_word = points_word(1);
    scout::keep_in_range(p, v.points);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = mode_of(p);
    v.ending = p.end != 0;
    v.count = p.count, v.line = p.line, v.yes = p.yes != 0;
    int unpacked = 0;
    for (int i = 0; i < p.count; i++) {
        ScoutPlayer& out = v.players[i];
        const uint32_t e = valid(p.entry[i]) ? p.entry[i] : 0;
        unpacked += read_player(e, transfer, out.who, unpacked < 3);
        out.who.level = p.stats[i][0];
        out.price = p.price[i], out.why = scout::why(p, v.points, i);
        if (i != p.line || !e) continue;
        read_sheet(e, v.sheet);
        for (int k = 0; k < 7; k++) v.sheet.stats[k] = p.stats[i][k + 1];
        v.from = from_where(e, p.found[i], transfer);
    }
    if (p.count) v.sheet.chosen = v.players[p.line].who;
    return true;
}

#else

bool native_scout_view(ScoutView&) { return false; }

#endif

}  // namespace ntr
