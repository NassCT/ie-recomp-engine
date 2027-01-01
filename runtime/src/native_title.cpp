// The page of the title's menu (native_title.h). The cartridge's two scenes go on under it: the menu (overlay 3) and the
// screen of the files (overlay 46 of IE1, 51 of IE2). The page puts their cursor where the player wants to go and presses
// A, also on « Chargement effectué »; what they say of a save that cannot be read is left to them.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/native_title.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <utility>

#include <ntr/savedata.h>

#include "art2d.h"
#include "native_game.h"
#include "save_summary.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

// The scenes, by their tables of functions: the menu, the picture above it, the files.
constexpr uint32_t kMenu = per_game(0x0211E4F4u, 0x0212219Cu), kAbove = per_game(0x0211EF6Cu, 0x02122D84u),
                   kFiles = per_game(0x0216B3D4u, 0x0216E344u);
// What the files are asked for: to go on or for the wireless games (2), from « Continue » (3); the others are saves.
constexpr uint32_t kFilesFor = per_game(0x020C5014u, 0x020C4A14u) + 0x64;
constexpr uint32_t kForWireless = 2, kForPlaying = 3;

// Both scenes: where they are (4: they take the buttons), what they show. The menu: the line chosen, the frames before the
// demonstration, its picture. The files: the line, and the same for the lines of a question.
constexpr uint32_t kState = 8, kShows = 0xC, kLine = 0x24, kAnswer = 0x28, kWaits = 0x30, kGround = 0x44;
constexpr uint32_t kReady = 4;
constexpr uint32_t kThreeLines = 1;  // the menu's: with a save; 0: New game alone; else what is wrong with the save
constexpr uint32_t kNewLine = 4, kContinueLine = 5, kWirelessLine = 6;                 // of the menu
constexpr uint32_t kFileLine = 2, kVideosLine = 3;                                     // of the files
constexpr uint32_t kShowsNothing = 0, kShowsFiles = 1, kShowsLoading = 7, kShowsLoaded = 8;  // the files'; the others are messages
constexpr uint32_t kFullWait = 900;
constexpr uint16_t kStart = 8;
constexpr uint32_t kSoundMove = 8;

struct State {  // of the picture and of what the player chose: nothing of the game
    TitleView view;
    int frames = 0, leaving = 0, waited = 0;
    bool going = false, left_to_game = false, back = false;  // back: from the videos
    bool returns = false;  // the screen above leaves for this one
    TitleRow to = TitleRow::Continue;
} g;

uint32_t object_of(uint32_t screen, uint32_t table) {
    const uint32_t object = scene_object_of(screen);
    return valid(object) && rd32(object) == table ? object : 0;
}
bool title_above() { return object_of(1, kAbove); }
uint32_t menu() {
    const uint32_t object = object_of(0, kMenu);
    return object && rd32(object + kShows) <= kThreeLines ? object : 0;
}
uint32_t files() {
    const uint32_t object = object_of(0, kFiles), use = rd32(kFilesFor);
    return object && title_above() && (use == kForWireless || use == kForPlaying) ? object : 0;
}

// --- The pictures ------------------------------------------------------------------------------------------------

constexpr int kWide = 256, kHigh = 192;
constexpr const char* kBelowPictures = "/data_iz/pic2d/title/" NTR_LANGUAGE "/MTSIni.SPF_";
constexpr const char* kAbovePictures = "/data_iz/pic2d/title/" NTR_LANGUAGE "/STSIni.SPF_";
int part(uint16_t c, int shift) { return c >> shift & 31; }

// `picture`, `wide` pixels wide, laid over `out` from x, y.
void lay_over(std::vector<uint16_t>& out, const std::vector<uint16_t>& picture, int wide, int x, int y) {
    for (size_t i = 0; i < picture.size(); i++) {
        const int px = x + int(i) % wide, py = y + int(i) / wide;
        if (picture[i] & art2d::kDrawn && px >= 0 && px < kWide && py >= 0 && py < kHigh) out[size_t(py * kWide + px)] = picture[i];
    }
}

// IE1's logo is in three parts: a flash on the blue ground, a ball, the name.
std::vector<uint16_t> first_logo() {
    std::vector<uint16_t> out = archive_picture(kAbovePictures, "ST_UP01.PAC", 32, true);
    if (out.size() != size_t(kWide * kHigh)) return {};
    for (uint16_t& p : out)
        if (part(p, 0) < 13) p = 0;  // the blues have no red
    lay_over(out, archive_picture(kAbovePictures, "ST_UP02.PAC", 12), 96, 80, 48);
    lay_over(out, archive_picture(kAbovePictures, "ST_UP03.PAC", 32), kWide, 0, 48);
    return out;
}

// IE2's is painted on its ground, ice in one version and fire in the other, and both are in every cartridge: the name is
// what the two pictures have in common, the largest piece of it. A white line goes around, as around the version's.
std::vector<uint16_t> second_logo(bool fire) {
    const std::vector<uint16_t> a = archive_picture(kAbovePictures, "ST_UP_BG01F.PAC", 32, true), b = archive_picture(kAbovePictures, "ST_UP_BG01B.PAC", 32, true);
    if (a.size() != size_t(kWide * kHigh) || b.size() != a.size()) return {};
    constexpr int kTop = 44, kBottom = 126, kNear = 3;
    std::vector<uint8_t> piece(a.size());  // 1: in common, 2: seen, 3: the name
    for (size_t i = size_t(kTop * kWide); i < size_t(kBottom * kWide); i++)
        piece[i] = std::abs(part(a[i], 0) - part(b[i], 0)) <= kNear && std::abs(part(a[i], 5) - part(b[i], 5)) <= kNear && std::abs(part(a[i], 10) - part(b[i], 10)) <= kNear;
    std::vector<int> best;
    const auto around = [](int at, auto&& each) {
        for (int y = std::max(at / kWide - 1, 0); y <= std::min(at / kWide + 1, kHigh - 1); y++)
            for (int x = std::max(at % kWide - 1, 0); x <= std::min(at % kWide + 1, kWide - 1); x++) each(size_t(y * kWide + x));
    };
    for (size_t i = 0; i < piece.size(); i++) {
        if (piece[i] != 1) continue;
        std::vector<int> found = {int(i)};
        piece[i] = 2;
        for (size_t n = 0; n < found.size(); n++)
            around(found[n], [&](size_t at) { if (piece[at] == 1) piece[at] = 2, found.push_back(int(at)); });
        if (found.size() > best.size()) best = std::move(found);
    }
    std::vector<uint16_t> out(a.size());
    for (const int i : best) piece[size_t(i)] = 3;
    std::vector<int> edge = best;
    for (int ring = 0; ring < 2; ring++) {
        std::vector<int> next;
        for (const int i : edge) around(i, [&](size_t at) { if (piece[at] != 3) piece[at] = 3, out[at] = 0xFFFF, next.push_back(int(at)); });
        edge = std::move(next);
    }
    for (const int i : best) out[size_t(i)] = uint16_t((fire ? a : b)[size_t(i)] | art2d::kDrawn);
    const std::vector<uint16_t> version = archive_picture(kAbovePictures, fire ? "ST_UP02A.PAC" : "ST_UP02B.PAC", 22);
    if (version.size() == size_t(22 * 5 * 64)) lay_over(out, version, 22 * 8, 81, 120);  // other shapes: left out
    return out;
}

void read_pictures(uint32_t object) {
    if (g.view.ground) return;
    std::vector<uint16_t> ground;
    bool fire = true;
    if (kIe1) {
        ground = archive_picture(kBelowPictures, "STDN_BG00.PAC", 32, true);
    } else {
        // Which version this is: the one whose colours the menu has loaded.
        const uint32_t loaded = rd32(object + kGround);
        ground = archive_picture(kBelowPictures, "STDN_BG00B.PAC", 32, true);
        if (ground.size() == size_t(kWide * kHigh) && valid(loaded)) {
            const uint32_t map = loaded + rd32(loaded + 0xC), tiles = loaded + rd32(loaded + 0x14), colours = loaded + rd32(loaded + 4);
            bool same = true;
            for (int i = 0; same && i < 32; i++) {  // a pixel of each cell of the first line
                const uint16_t cell = rd16(map + 2 * uint32_t(i));
                const uint8_t v = rd8(tiles + (cell & 0x3FFu) * 64);
                const int x = i * 8 + (cell & 0x400 ? 7 : 0), y = cell & 0x800 ? 7 : 0;
                same = (rd16(colours + 2u * v) & 0x7FFF) == (ground[size_t(y * kWide + x)] & 0x7FFF);
            }
            fire = !same;
        }
        if (fire) ground = archive_picture(kBelowPictures, "STDN_BG00F.PAC", 32, true);
    }
    if (ground.size() == size_t(kWide * kHigh)) g.view.ground = enlarge_screen(std::move(ground), g.view.ground_id);
    std::vector<uint16_t> logo = kIe1 ? first_logo() : second_logo(fire);
    if (logo.empty()) return;
    int first = kHigh, last = 0;
    for (size_t i = 0; i < logo.size(); i++)
        if (logo[i] & art2d::kDrawn) first = std::min(first, int(i) / kWide), last = std::max(last, int(i) / kWide);
    g.view.logo_top = float(first) / kHigh, g.view.logo_bottom = float(last + 1) / kHigh;
    g.view.logo = enlarge_screen(std::move(logo), g.view.logo_id, false);
}

// --- The scenes --------------------------------------------------------------------------------------------------

void read_menu(uint32_t object) {
    TitleView& v = g.view;
    const bool saved = rd32(object + kShows) == kThreeLines;
    v.count = 0;
    if (saved) v.rows[v.count++] = TitleRow::Continue;
    v.rows[v.count++] = TitleRow::New;
    if (saved) v.rows[v.count++] = TitleRow::Multiplayer, v.rows[v.count++] = TitleRow::Videos;
    v.cursor = 0;
    for (int i = 0; i < v.count; i++)
        if (v.rows[i] == g.to) v.cursor = i;  // where the player comes back from
    v.gallery = !kIe1;
    // From the save's file: the game's own routine empties a save it finds damaged, and nobody has asked for it yet.
    constexpr size_t kSummaryAt = 0x40, kShirtAt = (kIe1 ? 0x3E0C : 0x3FB8) + 0x26;  // the summary, the shirt of the player's team
    const std::vector<uint8_t>& file = card_save_data();
    const SaveSummary found = saved ? read_save_data(file.data(), file.size()) : SaveSummary{};
    v.any = found.valid && !found.empty && !found.unknown;
    v.save = {};
    if (v.any) summary_card(save::Summary(file.data() + kSummaryAt), uint32_t(file[kShirtAt] | file[kShirtAt + 1] << 8), v.save);
    read_pictures(object);
    v.ready = true;
    g.back = false;
}

uint16_t menu_frame(const Game& game, uint32_t object, const PageInput& in) {
    using enum team::Key;
    if (!g.view.ready) read_menu(object);
    wr32(object + kWaits, kFullWait);  // no demonstration film over the page
    if (!g.going) {
        const int move = in.repeated & kDown ? 1 : in.repeated & kUp ? -1 : 0;
        if (move && g.view.count > 1) {
            g.view.cursor = (g.view.cursor + move + g.view.count) % g.view.count;
            sound(game, kSoundMove);
        }
        const int clicked = in.area - kTitleRow;
        if (clicked >= 0 && clicked < g.view.count) g.view.cursor = clicked;
        else if (!(in.pressed & (kA | kStart))) return 0;
        g.going = true, g.waited = 0;
        g.to = g.view.rows[g.view.cursor];
    }
    wr32(object + kLine, g.to == TitleRow::New ? kNewLine : g.to == TitleRow::Multiplayer ? kWirelessLine : kContinueLine);
    return g.waited++ % 4 ? uint16_t(0) : uint16_t(kA);
}

uint16_t files_frame(uint32_t object, const PageInput& in) {
    using enum team::Key;
    const uint32_t shows = rd32(object + kShows);
    const uint16_t press = g.waited++ % 4 ? uint16_t(0) : uint16_t(kA);
    if (shows == kShowsNothing || shows == kShowsLoading) return 0;
    if (shows == kShowsLoaded) return press;
    if (shows != kShowsFiles || g.waited > 180 || !(g.going || g.back)) {  // a save that cannot be read, or not what the page knows: the DS screen says it
        g.left_to_game = true, g.going = g.view.ready = false;  // the menu is read again after it
        return in.pressed;
    }
    if (!g.going) return press ? uint16_t(kB) : uint16_t(0);  // back from the videos: to the menu
    const uint32_t line = g.to == TitleRow::Videos ? kVideosLine : kFileLine;
    wr32(object + kLine, line);
    wr32(object + kAnswer, line);
    return press;
}

}  // namespace

bool native_title_open() {
    if (!pages_on()) {
        g.going = false;
        return false;
    }
    const bool of_files = files();
    if (!of_files) g.left_to_game = false;
    if (menu() || of_files) return !g.left_to_game;
    return g.view.ready && title_above() && !scene_object_of(0);  // on its way from one to the other
}

void native::title_forget() {  // but the pictures, the cartridge's
    State kept;
    kept.view.ground_id = g.view.ground_id, kept.view.ground = std::move(g.view.ground);
    kept.view.logo_id = g.view.logo_id, kept.view.logo = std::move(g.view.logo);
    kept.view.logo_top = g.view.logo_top, kept.view.logo_bottom = g.view.logo_bottom;
    g = std::move(kept);
}

void native::title_returns() { g.returns = pages_on(); }  // else nobody waits for it

uint16_t native::title_frame(const Game& game, PageInput in) {
    const uint32_t on_menu = menu(), object = on_menu ? on_menu : files();
    if (!object) return 0;
    const uint32_t now = rd32(object + kState);
    if (now < kReady && (g.leaving || g.returns)) {  // it had left, and comes back
        State back;
        back.to = g.to;
        back.back = true;
        back.view = std::move(g.view);
        back.view.ready = false;
        g = std::move(back);
    }
    if (now != kReady) {
        // The menu leaves for a new game, the files for the game, the wireless games or the videos.
        if (now > kReady && g.going && (on_menu ? g.to == TitleRow::New : rd32(object + kShows) == kShowsLoaded || g.to == TitleRow::Videos))
            g.leaving = g.leaving ? std::max(g.leaving - 1, 1) : kFadeFrames;
        if (now < kReady) g.waited = 0;
        return 0;
    }
    if (g.view.ready) g.frames = std::min(g.frames + 1, int(kFadeFrames));
    return on_menu ? menu_frame(game, object, in) : files_frame(object, in);
}

bool native_title_view(TitleView& v) {
    if (!native_title_open()) return false;
    v = g.view;
    v.going = g.going;
    v.dark = !v.ready || (g.leaving && !scene_object_of(0)) ? 1.0f : darkness(g.frames, g.leaving);
    return true;
}

#else

bool native_title_view(TitleView&) { return false; }
bool native_title_open() { return false; }

#endif

}  // namespace ntr
