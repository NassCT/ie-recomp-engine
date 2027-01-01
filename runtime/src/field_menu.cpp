// The field's menu (ntr/field_menu.h, docs/features/FIELD-MENU.md): the cartridge's lists by name, its drawing and the
// bag's left out of the picture, and a click played on its own menu.
//
// The two games have the same menu, at other places. Found by reading overlay 0 of the French cartridges, then checked
// on the DS's own picture, and carried to the cartridges of the other European languages (game_address.h).
#include <ntr/field_menu.h>

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <string>
#include <utility>

#include <ntr/guest.h>
#include <ntr/ie_mod_api.h>
#include <ntr/native_shirts.h>

#include "../game/state.h"
#include "game.h"
#include "game_address.h"
#include "game_text.h"
#include "mod_hooks.h"
#include "native_game.h"
#include "runtime.h"

namespace ntr {

namespace {

int g_area = -1;        // the click, for the menu's next frame
int g_unrecorded = -1;  // the same, for the recording of the session

}  // namespace

int field_menu_area(const std::vector<int>& path) {
    int area = kFieldMenuArea;
    for (size_t i = 0; i < path.size() && i < 3; i++) area |= (path[i] + 1) << (4 * i);
    return area;
}
void field_menu_press(int area) { g_area = g_unrecorded = area; }
int field_menu_clicked() { return std::exchange(g_unrecorded, -1); }

#ifdef NTR_EUROPEAN

namespace {

using Item = FieldMenuItem;

// --- The cartridge's lists ---------------------------------------------------------------------------------------

// A line: its word in the game's texts, the bit of the story's progress that gives it (0: from the start) and the list
// it opens (0: a screen).
struct Line {
    Item item;
    uint16_t word;
    uint8_t bit = 0, list = 0;
};
struct List {
    uint32_t kind;  // the game's number for it
    const Line* lines;
    int count;
};
constexpr uint32_t kMainList = 1;

#if NTR_BP_GAME == 1
constexpr Line kMain[] = {{Item::Players, 0x3D},           {Item::Inventory, 0x3E, 0, 0x16}, {Item::Formation, 0x3F, 0, 0x10},
                          {Item::Infos, 0x40, 9, 0x11},    {Item::System, 0x67, 0, 0x15},    {Item::Save, 0x41, 8}};
constexpr Line kInventory[] = {{Item::Items, 0x190}, {Item::Equipment, 0x69}, {Item::Techniques, 0x6C}};
constexpr Line kFormation[] = {{Item::Match, 0x6D}, {Item::Duel, 0x6E}, {Item::Multiplayer, 0x6F}};
constexpr Line kInfos[] = {{Item::Blog, 0x42, 0xA},           {Item::Index, 0x70, 0xB}, {Item::Recruitment, 0x4C, 0xC, 0x13},
                           {Item::Transfer, 0x2E, 0xD, 0x14}, {Item::Kits, 0x43, 0xE},  {Item::Results, 0x44, 0xF},
                           {Item::Tournament, 0x71, 0x10}};
constexpr Line kSystem[] = {{Item::Help, 0x73, 6}, {Item::Settings, 0x74, 7}};
constexpr Line kRecruitment[] = {{Item::Status, 0x72, 1}, {Item::Cancel, 0x75, 2}};
constexpr Line kTransfer[] = {{Item::Status, 0x72, 3}};
constexpr List kLists[] = {{kMainList, kMain, int(std::size(kMain))},
                           {0x16, kInventory, int(std::size(kInventory))},
                           {0x10, kFormation, int(std::size(kFormation))},
                           {0x11, kInfos, int(std::size(kInfos))},
                           {0x15, kSystem, int(std::size(kSystem))},
                           {0x13, kRecruitment, int(std::size(kRecruitment))},
                           {0x14, kTransfer, int(std::size(kTransfer))}};

constexpr uint32_t kMenuFrame = moved(0x020FFA78);              // (buttons just pressed): the line chosen
constexpr uint32_t kDrawSprites = moved(0x02091D74);            // (sprite manager, pass)
constexpr uint32_t kShowIcon = moved(0x02100898);               // (an icon of the field, shown)
constexpr uint32_t kOpenList = moved(0x020FEF04);                // (kind)
constexpr uint32_t kCloseList = moved(0x020FF9A4);               // (1)
constexpr uint32_t kChooseLine = moved(0x02110670);              // (window, line, 0, 1)
constexpr uint32_t kMenu = moved(0x02118D0C), kWindows = moved(0x02118C7C), kPointsBox = moved(0x02118C78), kWait = moved(0x02118C74);
constexpr uint32_t kRepeated = moved(0x020C4D74), kProgress = moved(0x020D48C4), kWords = NTR_MENU_WORDS, kSprites = moved(0x020C4C34);
#else
constexpr Line kMain[] = {{Item::Players, 0x3D},        {Item::Techniques, 0x68},      {Item::Inventory, 0x3E, 0, 0x14}, {Item::Formation, 0x3F, 0, 0x10},
                          {Item::Infos, 0x40, 5, 0x11}, {Item::System, 0x63, 0, 0x13}, {Item::Save, 0x41, 4}};
constexpr Line kInventory[] = {{Item::Items, 0x16B}, {Item::Equipment, 0x65}, {Item::Kits, 0x43}};
constexpr Line kFormation[] = {{Item::Match, 0x69}, {Item::Duel, 0x6A}, {Item::Multiplayer, 0x182}, {Item::Multiplayer, 0x183}, {Item::Multiplayer, 0x184}};
constexpr Line kInfos[] = {{Item::Records, 0x195, 0x12}, {Item::Index, 0x6C, 7},  {Item::TechniqueIndex, 0x18F, 0x11},
                           {Item::Blog, 0x42, 6},        {Item::Status, 0x6E, 1}, {Item::Results, 0x44, 0xB}};
constexpr Line kSystem[] = {{Item::Help, 0x6F, 2}, {Item::Settings, 0x70, 3}};
constexpr List kLists[] = {{kMainList, kMain, int(std::size(kMain))},
                           {0x14, kInventory, int(std::size(kInventory))},
                           {0x10, kFormation, int(std::size(kFormation))},
                           {0x11, kInfos, int(std::size(kInfos))},
                           {0x13, kSystem, int(std::size(kSystem))}};

constexpr uint32_t kMenuFrame = moved(0x020FFD08);
constexpr uint32_t kDrawSprites = moved(0x02094564);
constexpr uint32_t kShowIcon = moved(0x02100B40);
constexpr uint32_t kOpenList = moved(0x020FF330);
constexpr uint32_t kCloseList = moved(0x020FFC34);
constexpr uint32_t kChooseLine = moved(0x02111C20);
constexpr uint32_t kMenu = moved(0x0211A650), kWindows = moved(0x0211A5C0), kPointsBox = moved(0x0211A5B4), kWait = moved(0x0211A5B0);
constexpr uint32_t kRepeated = moved(0x020C4758), kProgress = moved(0x020D41A4), kWords = NTR_MENU_WORDS, kSprites = moved(0x020C45A0);
#endif
constexpr uint32_t kPointWords[2] = {0x3B, 0x3C};

const List* list_of(uint32_t kind) {
    for (const List& list : kLists)
        if (list.kind == kind) return &list;
    return nullptr;
}

bool given(const Line& line) { return !line.bit || (rd32(kProgress) >> line.bit & 1); }

// --- The game's menu ---------------------------------------------------------------------------------------------

// kMenu: how many lists are open, their kinds from +4, the dark veil's sprite at +0x24, then what it is about to do:
// close lists (+0x128), open one (+0x12A). kWindows: the window of each list.
constexpr uint32_t kKinds = 4, kVeil = 0x24, kClosing = 0x128, kOpening = 0x12A;
constexpr uint32_t kWindowSprites = 0xC, kWindowSpriteCount = 16, kChosen = 0xB8;
constexpr uint32_t kDeep = 8;

bool in_ram(uint32_t p) { return p >= 0x02000000u && p < 0x023F0000u && !(p & 3); }

// The field's code is the one loaded there, and its data after it.
bool field_loaded() { return overlay_at(kOpenList) == 0; }

uint32_t depth() { return field_loaded() ? std::min(rd32(kMenu), kDeep) : 0; }
uint32_t kind_at(uint32_t level) { return rd32(kMenu + kKinds + 4 * level); }
uint32_t window_at(uint32_t level) { return rd32(kWindows + 4 * level); }
int chosen_at(uint32_t level) { return int(rd32(window_at(level) + kChosen)); }

// The menu is open, with no list but those above.
bool known() {
    const uint32_t lists = depth();
    if (!lists || kind_at(0) != kMainList) return false;
    for (uint32_t i = 0; i < lists; i++)
        if (!list_of(kind_at(i)) || !in_ram(window_at(i))) return false;
    return true;
}

// The field's bag: +0 its touch area, +2 the button it gives, +6 its sprite, +8 shown, +0xA and +0xC where.
constexpr uint32_t kBagArea = 0x18, kButtonX = 0x400;
uint32_t g_bag = 0;

bool is_bag(uint32_t icon) { return in_ram(icon & ~3u) && !(icon & 1) && rd16(icon) == kBagArea && rd16(icon + 2) == kButtonX; }
bool bag_shown() {
    const game::State* state = g_bag ? game_state() : nullptr;
    return state && state->on_field() && field_loaded() && is_bag(g_bag) && rd8(g_bag + 8);
}

// --- The hooks ---------------------------------------------------------------------------------------------------

const int kOwner = 0;
bool g_on = false, g_whole = false, g_our_bag = true;

// A routine of the game, called from a hook: the registers are kept.
void call_game(Cpu& c, uint32_t address, std::initializer_list<uint32_t> args) {
    const Cpu saved = c;
    uint32_t i = 0;
    for (const uint32_t a : args) c.r[i++] = a;
    c.r[14] = 0;
    call_address(c, address);
    c = saved;
}

// The lists on the way to a line opened, the others closed, and the line the chosen one: A then does the rest, as on a
// DS. A line the story has not given yet stops there, and the game refuses it. False when there is no such line.
bool go_to(Cpu& c, const std::vector<int>& path) {
    uint32_t keep = 1;
    while (keep < depth() && keep < path.size() && chosen_at(keep - 1) == path[keep - 1]) keep++;
    uint32_t kind = kMainList;
    for (uint32_t level = 0; level < path.size(); level++) {
        const List* list = list_of(kind);
        if (!list || path[level] >= list->count) return false;
        const Line& line = list->lines[path[level]];
        if (level == 0)
            while (depth() > keep) call_game(c, kCloseList, {1});
        if (level == depth()) call_game(c, kOpenList, {kind});
        if (level >= depth()) return false;  // no room for one more
        call_game(c, kChooseLine, {window_at(level), uint32_t(path[level]), 0, 1});
        if (!given(line)) break;
        kind = line.list;
    }
    return true;
}

constexpr uint16_t kA = 1, kB = 2, kRight = 0x10, kLeft = 0x20, kUpDown = 0xC0;

// The line under the cursor of the last list.
const Line* line_now() {
    const uint32_t level = depth() - 1;
    const List* list = list_of(kind_at(level));
    const int line = chosen_at(level);
    return line >= 0 && line < list->count ? &list->lines[line] : nullptr;
}

// The team of the wireless games, as its DS screen reads it (scene 0x68).
constexpr uint32_t kTeamLevel = native::per_game(0x0206B4B8u, 0x0206C2A8u);  // (tables, side): the average
constexpr uint32_t kTeamRecord = NTR_BP_GAME == 1 ? 0x4CC : 0x4D0;             // from the save's data: matches played, won, all together
constexpr uint32_t kWalking = NTR_BP_GAME == 1 ? 0x3AC : 0x40C;  // from the tables: the uids of the four who walk with the hero
constexpr uint32_t kCrest = 0x2D;
uint32_t g_team = 0;
int g_team_level = 0;
bool g_settings = false;  // that line was chosen

// The window shows what a screen of the game would: that screen stays closed.
bool ours_instead() { return g_whole && native::pages_on(); }
bool pause_instead() { return g_whole && (native::pages_on() || native::theme_on() != PageTheme::None); }  // its settings have the game's

// The title of a record, teamtitle.dat: 20 lines of 32 bytes, a name and three conditions (a number, how to compare with
// it). The first line whose conditions are all met: the matches won as a percentage, how many were played, then the third number for each win.
std::string team_title(uint32_t played, uint32_t won, uint32_t third) {
    auto met = [](int how, uint64_t value, uint64_t limit) {
        switch (how) {
            case 1: return value == limit;
            case 2: return value < limit;
            case 3: return value <= limit;
            case 4: return value >= limit;
            case 5: return value > limit;
            default: return true;
        }
    };
    for (size_t i = 0; i < 20; i++) {
        const std::optional<native::Line> l = native::cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/teamtitle.dat", 32, i);
        if (!l) break;
        const auto limit = [&](size_t at) { return uint64_t(l->u8(at)); };
        if (met(l->u8(0x1B), uint64_t(won) * 100, played ? limit(0x1A) * played : limit(0x1A)) && met(l->u8(0x1D), played, limit(0x1C)) &&
            met(l->u8(0x1F), won ? uint64_t(third) * 100 : 0, won ? limit(0x1E) * won : limit(0x1E)))
            return l->text(0, 25);
    }
    return {};
}

}  // namespace

void native::ask_results(const Game& game) {
    const uint32_t side = game(code::kSide, {});
    g_team = game(code::kGetTeam, {tables(), side});
    g_team_level = int(game(kTeamLevel, {tables(), side}));
}
bool native::read_results(FieldMenuTeam& out) {
    if (!in_ram(g_team)) return false;
    const uint32_t record = save_data() + kTeamRecord, won = rd32(record + 4);
    const int number = rd8(g_team + kCrest);
    out = {true, letters_at(g_team, 32), team_title(rd32(record), won, rd32(record + 8)), g_team_level, int(std::min(won, 999u)), {}, number != 0, !ours_instead()};
    if (number) crest(uint32_t(number), out.crest);
    return true;
}

namespace {

// The menu's frame, with the buttons just pressed: a click becomes the line chosen and A, or B to go back. Right opens
// the list of a line and Left leaves it: on a DS they do nothing here. Whoever draws the menu: a replay, which shows the
// DS's, has to play the same.
int menu_before(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    if (!known()) {
        g_area = -1;
        return IE_HOOK_CONTINUE;
    }
    if (rd8(kMenu + kClosing)) g_area = -1;  // too late
    if (rd8(kMenu + kClosing) || rd8(kMenu + kOpening) || int32_t(rd32(kWait)) > 0) return IE_HOOK_CONTINUE;
    if (g_area >= kFieldMenuArea) {
        if ((rd16(kRepeated) | c.r[0]) & kUpDown) return IE_HOOK_CONTINUE;  // the cursor moves first, without looking at A
        const int area = std::exchange(g_area, -1);
        std::vector<int> path;
        for (int left = area - kFieldMenuArea; left & 15; left >>= 4) path.push_back((left & 15) - 1);
        c.r[0] = path.empty() ? kB : go_to(c, path) ? kA : 0;
    } else {
        const Line* line = line_now();
        if (c.r[0] & kRight && line && line->list) c.r[0] |= kA;
        if (c.r[0] & kLeft && depth() > 1) c.r[0] |= kB;
    }
    const Line* const line = line_now();
    if (line && line->item == Item::Results && given(*line)) {
        native::ask_results({c});
        if (ours_instead()) c.r[0] &= ~uint32_t(kA);  // the menu shows it all
    } else {
        g_team = 0;
    }
    if (line && line->item == Item::Settings && given(*line) && c.r[0] & kA && pause_instead()) {
        c.r[0] &= ~uint32_t(kA);
        g_settings = true;
    }
    return IE_HOOK_CONTINUE;
}

int icon_before(IeHookCall* call, void*) {
    if (is_bag(call->args[0])) g_bag = call->args[0];
    return IE_HOOK_CONTINUE;
}

// The veil, the windows, the box of points and the bag are sprites, of several parts each: a part of no opacity is not
// drawn, while the game still loads its picture, which it does here.
int draw_instead(IeHookCall* call, void*) {
    std::vector<std::pair<uint32_t, uint8_t>> hidden;  // the opacity of each part
    const uint32_t manager = call->args[0];
    const bool shirts = native_shirts_open();  // that page is over the DS screen, whose words and buttons are sprites
    if ((g_on || shirts) && in_ram(manager) && manager == rd32(kSprites)) {
        const uint32_t sprites = rd32(manager + 0x1C), last = rd32(manager + 0x20);
        const auto hide = [&](uint32_t id) {
            const uint32_t at = sprites + 0x20 * (id - 1);
            if (id < 1 || id > last || !in_ram(at) || !(rd16(at + 4) & 2)) return;
            const uint32_t parts = rd32(at);
            for (uint32_t i = 0; in_ram(parts) && i < rd8(at + 6); i++) {
                const uint32_t opacity = parts + 0x60 * i + 4;
                if (!rd8(opacity)) continue;
                hidden.emplace_back(opacity, rd8(opacity));
                wr8(opacity, 0);
            }
        };
        for (uint32_t id = 1; shirts && id <= last; id++) hide(id);
        if (g_on && g_our_bag && bag_shown()) hide(rd16(g_bag + 6));
        if (g_on && known()) {
            hide(rd32(kMenu + kVeil));
            if (const uint32_t box = rd32(kPointsBox); in_ram(box)) hide(rd32(box + 8));
            for (uint32_t level = 0; level < depth(); level++)
                for (uint32_t i = 0; i < kWindowSpriteCount; i++) hide(rd32(window_at(level) + kWindowSprites + 4 * i));
        }
    }
    modhooks::call_original(call);
    for (const auto& [at, opacity] : hidden) wr8(at, opacity);
    return IE_HOOK_CONTINUE;
}

// --- What it shows -----------------------------------------------------------------------------------------------

std::string word(uint32_t number) {
    const uint32_t words = rd32(kWords), at = in_ram(words) ? rd32(words + 4 * number) : 0;
    uint8_t letters[0x40];
    size_t size = 0;
    if (!in_ram(at & ~3u)) return {};
    while (size < sizeof letters && (letters[size] = rd8(at + uint32_t(size))) != 0) size++;
    // IE2 writes « multi 1 » among names that all have their capital.
    if (size && letters[0] >= 'a' && letters[0] <= 'z') letters[0] -= 'a' - 'A';
    std::string text = game_text(letters, size);
    if (text.starts_with("Equipement")) text.replace(0, 1, "\u00C9");  // the French cartridges leave the accent out
    return text;
}

std::vector<FieldMenuLine> read_lines(uint32_t kind) {
    std::vector<FieldMenuLine> out;
    const List* list = list_of(kind);
    for (int i = 0; list && i < list->count; i++) {
        const Line& line = list->lines[i];
        if (line.item == Item::Save && !given(line)) continue;  // the last one: the game leaves it out
        out.push_back({line.item, word(line.word), given(line), line.list ? read_lines(line.list) : std::vector<FieldMenuLine>()});
    }
    return out;
}

}  // namespace

void field_menu_frame(bool on, bool whole, bool jumped, bool bag) {
    g_on = on, g_whole = whole, g_our_bag = bag;
    if (jumped) g_bag = g_team = 0, g_area = -1, g_settings = false;
}

void field_menu_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    struct Hook {
        std::string where;
        int kind;
        IeHookFn fn;
    };
    for (const auto& [where, kind, fn] : {Hook{hook_place(0, kMenuFrame), IE_HOOK_PRE, menu_before}, Hook{hook_place(0, kShowIcon), IE_HOOK_PRE, icon_before},
                                          Hook{hook_place(-1, kDrawSprites), IE_HOOK_REPLACE, draw_instead}}) {
        modhooks::Target target;
        std::string error;
        if (!modhooks::resolve(where, target, error) || modhooks::add(&kOwner, target, kind, fn, nullptr) < 0)
            NTR_LOG("[menu] no hook on %s: %s\n", where.c_str(), error.c_str());
    }
}

bool field_menu_settings_asked() { return std::exchange(g_settings, false); }

std::string native::results_word() { return word(0x44); }  // as in kInfos
std::string points_word(int which) { return word(kPointWords[which]); }
std::string challenge_word() { return word(kFormation[1].word); }
std::string multiplayer_word(int which) { return word(kFormation[std::clamp(which + 2, 2, int(std::size(kFormation)) - 1)].word); }

bool field_menu_open() { return known(); }

// The menu's screen on the top of a DS, the four players and the club: a scene of its own, there before the menu is back
// from a page and after it has closed. A DS screen that keeps it above its own (IE1's tournament) keeps it here too.
bool field_menu_hides_top() {
    if (!g_on || g_our_bag || native::second_scene_now() != 0x8D) return false;
    const uint32_t scene = native::scene_now();
    return scene == 0x83 || native::scene_on(scene);
}

bool field_menu_view(FieldMenuView& out) {
    out = {};
    if (!g_on) return false;
    out.light = gpu2d_light();
    if (g_our_bag && bag_shown()) {
        out.bag = true;
        out.bag_x = float(int16_t(rd16(g_bag + 0xA))), out.bag_y = float(int16_t(rd16(g_bag + 0xC)));
    }
    if (!known()) return out.bag;
    const game::State* state = game_state();
    out.open = true;
    out.lines = read_lines(kMainList);
    for (uint32_t level = 0; level < depth(); level++) out.cursor.push_back(chosen_at(level));
    for (int i = 0; i < 2; i++) out.points[i] = points_word(i);
    if (line_now() && line_now()->item == Item::Results) native::read_results(out.team);
    if (state) out.motivation = state->money(), out.friendship = state->friendship(), out.objective = state->objective();
    return true;
}

void field_menu_walkers(FieldMenuView& out) {
    const game::State* state = game_state();
    if (!state) return;
    const std::vector<game::Player> players = state->players();
    bool unpacked = false;  // one new face in each picture
    for (uint32_t i = 0; i < std::size(out.walkers); i++) {
        // Those the game itself lists (0x02078844 on IE1), whatever the order of the roster.
        const uint32_t uid = rd16(native::tables() + kWalking + 2 * i) & 0xFFFu, entry = uid ? state->roster_entry(uid) : 0;
        const std::optional<game::Person> who = entry ? state->person(entry) : std::nullopt;
        if (!who) continue;
        TeamPlayer& p = out.walkers[i];
        p.uid = who->uid, p.position = who->position, p.element = who->element;
        p.name = native::letters_at(who->nickname_at, 16);
        out.fp[i][1] = who->fp_max, out.tp[i][1] = who->tp_max;
        out.fp[i][0] = std::min<int>(who->fp, who->fp_max), out.tp[i][0] = std::min<int>(who->tp, who->tp_max);
        for (const game::Player& known : players)
            if (known.uid == who->uid) p.level = known.level;
        unpacked |= native_portrait(entry, PageTeam::Ours, p, !unpacked);
    }
}

#else

void field_menu_install_hooks() {}
void field_menu_walkers(FieldMenuView&) {}
void field_menu_frame(bool, bool, bool, bool) {}
bool field_menu_open() { return false; }
bool field_menu_hides_top() { return false; }
bool field_menu_settings_asked() { return false; }
bool field_menu_view(FieldMenuView&) { return false; }
std::string points_word(int) { return {}; }
std::string challenge_word() { return {}; }
std::string multiplayer_word(int) { return {}; }

#endif

}  // namespace ntr
