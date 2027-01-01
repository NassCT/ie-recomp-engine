// The "Sauvegarde" page (native_save.h). The game writes its save itself, with the routine of the DS screen (overlay 46 of
// IE1, 51 of IE2), and what it answers is what the page says. Its rules are save_rules.h, what it shares with the other
// pages native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_save.h>

#include <algorithm>

#include "native_game.h"
#include "save_rules.h"
#include "save_summary.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x60;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when save::Page changes
constexpr uint32_t kManager = per_game(0x020C51D0u, 0x020C4BD0u), kBeingWritten = 0x44;  // the save's, and its buffer: 0 at rest
constexpr uint32_t kSlot = kIe1 ? 0x4F4 : 0x4F8;                     // from the save's data in memory
constexpr uint32_t kWrite = per_game(0x020384E0u, 0x0203838Cu);      // (manager, slot, 1): 0 started, less an error
constexpr uint32_t kPoll = per_game(0x02038D48u, 0x02038CDCu);       // (manager): 1 not yet, 0 done, less an error
constexpr uint32_t kSummary = per_game(0x02038DACu, 0x02038D40u);    // (manager, slot, 0x80 bytes written): 0 read
constexpr uint32_t kTeamLevel = per_game(0x0206B4B8u, 0x0206C2A8u);  // (tables, side), as the summary has it
constexpr uint32_t kMembers = per_game(0x0207AA94u, 0x0207C0E4u);
// How the game asks for the scene: 0 from the field's menu, 1 when the story offers to save (the DS asks first, then shows the
// same card, and the scene leaves nothing behind it). The title's load and the wireless games are others, with the cartridge's screen.
constexpr uint32_t kUse = 0x64;
constexpr int32_t kNoSave = -127;  // of kSummary

// Outside the game's memory: a savestate does not bring back the save's file.
bool g_other_state = false;                 // one was loaded: the save is read again, nothing is being written
uint64_t g_written = 0, g_refused = 0;      // the file's writes before this one

using save::Summary;

void face(int uid, uint32_t shirt, TeamPlayer& out) {
    if (const int unit = unit_of(uid)) unit_player(*cartridge_unit(unit), shirt, out);
}

bool another(const Summary& s) { return s.player() != state().player_name(); }
bool further(const save::Page& p) {
    if (!p.any) return p.damaged != 0;
    const Summary s(p.summary);
    return s.frames() > state().play_frames() || another(s);
}

void read_summary(const Game& game, save::Page& p) {
    const int32_t read = int32_t(game(kSummary, {kManager, rd8(save_data() + kSlot), kScratch}));
    p.any = read == 0, p.damaged = read != 0 && read != kNoSave;
    for (uint32_t i = 0; i < uint32_t(save::kSummaryWords); i++) p.summary[i] = p.any ? rd32(kScratch + 4 * i) : 0;
}

bool wanted() { return rd32(asked() + kUse) <= uint32_t(theme_on() != PageTheme::None) && field_menu_asks() && !in_match(); }
void forget() { g_other_state = true; }

void write(const Game& game, save::Page& p) {
    if (!p.started) {
        if (rd32(kManager + kBeingWritten)) {  // another one is being written (the online game's own): after it
            game(kPoll, {kManager});
            return;
        }
        g_written = card_saves_complete(), g_refused = card_saves_failed();
        save::answered(p, int32_t(game(kWrite, {kManager, rd8(save_data() + kSlot), 1})), true);
    }
    if (p.started == 1) save::answered(p, int32_t(game(kPoll, {kManager})), false);
    else if (p.started) save::on_disk(p, card_saves_complete() != g_written, card_saves_failed() != g_refused);
    if (p.step == SaveStep::Writing) return;
    sound(game, uint32_t(p.step == SaveStep::Saved ? save::kSoundSaved : list::kSoundNo));
    if (p.step == SaveStep::Saved) read_summary(game, p);  // refused, the file still has the one shown
}

void frame(const Game& game, const PageInput& in) {
    save::Page p = load_kept<save::Page>();
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        p.level = int16_t(game(kTeamLevel, {tables(), 0}));
        p.members = int16_t(game(kMembers, {tables(), 0}));
        for (uint32_t i = 0; i < 2; i++) wr32(kScratch + 4 * i, 0);
        game(code::kWalkers, {tables(), 0, kScratch, uint32_t(kSaveFaces), 0});
        for (uint32_t i = 0; i < uint32_t(kSaveFaces); i++) p.walking[i] = rd16(kScratch + 2 * i);
        read_summary(game, p);
    } else if (g_other_state) {
        save::go(p, SaveStep::Ready);
        read_summary(game, p);
    }
    g_other_state = false;
    p.waited = int16_t(std::clamp(p.waited + 1, 0, 1000));
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.step == SaveStep::Writing) {
        write(game, p);
    } else if (p.frames >= (rd32(asked() + kUse) ? save::kReadFrames : kFadeFrames)) {  // a button that hurried the words does not answer
        const list::Result r = in.area >= 0 ? save::click(p, in.area, further(p)) : save::press(p, in.pressed, further(p));
        sound(game, uint32_t(r.sound));
        if (r.leave) {
            p.leaving = kFadeFrames;
            game(code::kFadeOutOne, {0, uint32_t(kFadeFrames)});  // the map on the other screen stays: IE1 would never light it again
        }
    }
    store_kept(p);
}

void off(const Game& game) {  // a save under way ends before the DS screen comes
    save::Page p = load_kept<save::Page>();
    if (p.mark == kMark && p.step == SaveStep::Writing && p.started == 1) game(kPoll, {kManager});
}

}  // namespace

void native::summary_card(const Summary& s, uint32_t shirt, SaveCard& out) {
    out.player = s.player(), out.team = s.team();
    out.chapter = s.chapter(), out.level = s.level(), out.members = s.members();
    save::time_played(out, s.frames());
    for (int i = 0; i < kSaveFaces; i++) face(s.face(i), shirt, out.faces[i]);
}

const Page native::kSavePage = {kScene, wanted, frame, forget, off, true};

bool native_save_view(SaveView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    const save::Page p = load_kept<save::Page>();
    if (p.mark != kMark) return true;
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.step = p.step;
    const uint32_t shirt = state().shirt(0).line, frames = state().play_frames();
    v.now.player = state().player_name(), v.now.team = state().team_name();
    v.now.chapter = state().chapter(), v.now.level = p.level, v.now.members = p.members;
    save::time_played(v.now, frames);
    for (int i = 0; i < kSaveFaces; i++) face(p.walking[i], shirt, v.now.faces[i]);
    v.any = p.any != 0, v.damaged = p.damaged != 0;
    if (!v.any) return true;
    const Summary s(p.summary);
    summary_card(s, shirt, v.last);
    v.other = another(s);
    v.since = s.frames() > frames ? -1 : int((frames - s.frames()) / 3600);
    return true;
}

#else

bool native_save_view(SaveView&) { return false; }

#endif

}  // namespace ntr
