// What the native screens share (native_game.h): the cartridge's files, the portraits, a player's sheet, and the hooks
// that open a page in the place of a scene.
#include "native_game.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ntr/common.h>
#include <ntr/dialogue_box.h>
#include <ntr/ie1_sprite_sheet.h>
#include <ntr/ie_mod_api.h>
#include <ntr/native_friendly.h>
#include <ntr/native_join.h>
#include <ntr/native_name.h>
#include <ntr/native_title.h>
#include <ntr/native_gallery.h>
#include <ntr/native_extras.h>
#include <ntr/native_osaka.h>
#include <ntr/native_travel.h>
#include <ntr/native_shirts.h>

#include "art2d.h"
#include "game_files.h"
#include "game_text.h"
#include "mod_hooks.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

namespace native {

namespace {

const Page* const kPages[] = {&kTeamPage, &kSoloTeamPage, &kMultiTeamPage, &kItemsPage, &kEquipmentPage, &kFormationPage, &kTechniquesPage, &kShopPage, &kTrainPage, &kTrainedPage, &kPassPage, &kScoutPage, &kTransferPage, &kSearchPage, &kTeamsPage, &kIndexPage, &kBlogPage, &kRecordsPage, &kTallyPage, &kResultsPage, &kBinderPage, &kBracketPage, &kSavePage, &kHelpPage, &kRelationsPage, &kEmblemPage, &kEmblemQuestionPage};

// The scene manager: two stacks, one per screen (an entry per level: the scene before, now, next), the scenes' objects.
constexpr uint32_t kSet = per_game(0x0203E04Cu, 0x0203E150u), kPush = per_game(0x0203E090u, 0x0203E194u), kPop = per_game(0x0203E0CCu, 0x0203E1D0u);
constexpr uint32_t kSceneNow = per_game(0x0203E18Cu, 0x0203E290u), kSceneNext = per_game(0x0203E1BCu, 0x0203E2C0u);  // the first screen's scene: shown, to come
// Where the scene manager itself looks for a scene to load: the return address of its call to the second routine, its
// call to the first comes 12 bytes later. One copy in each overlay of a mode (0 the field, 1 the match, 2, 3 the
// multiplayer menus, 4, 5, 14), all at the same place of memory; none has another such call at another's address.
constexpr uint32_t kLoads[] = {per_game(0x020FE0B8u, 0x020FE4E4u), per_game(0x020FE79Cu, 0x020FECC0u), per_game(0x020FCE54u, 0x020FCF54u),
                               per_game(0x021023B0u, 0x021026CCu), per_game(0x020FCEA0u, 0x020FCFA0u), per_game(0x020FCEF8u, 0x020FCFF8u),
                               per_game(0x020FE310u, 0x020FE408u)};
constexpr uint32_t kKeys = per_game(0x0203DCECu, 0x0203DE0Cu);  // the buttons given to the scene (manager, pressed, held), once a frame
constexpr uint32_t kRepeated = per_game(0x020C4D74u, 0x020C4758u);
constexpr uint32_t kFades = per_game(0x020C4E00u, 0x020C47C0u);  // the first screen's fade: 2 while it darkens, then its level
constexpr uint32_t kOurs = 0x100;        // a page's scene is the cartridge's with this
// The looks of the shirts (12 bytes each) and the shirts with a cut for girls, 4 further.
constexpr uint32_t kShirts = per_game(0x020C4C04u, 0x020C45DCu), kGirlShirts = per_game(0x02164CE0u, 0x02167B64u);

const int kOwner = 0;         // the hooks' owner in the registry (the runtime)
bool g_on = false;            // [video] interface = native
PageTheme g_theme = PageTheme::None;  // [video] theme
bool g_ready = false;         // the hooks are in place: without them the DS screens stay
int g_area = -1;              // the area clicked, for the page's next frame
std::deque<int> g_areas;      // those after it
const game::State* g_state = nullptr;

uint32_t g_pictures = 0;      // how many were made: each one's number

struct Levels {  // the techniques' levels, asked of the game in the page's frame
    uint32_t entry = 0;
    uint16_t id[6] = {};
    int level[6] = {};
} g_levels;

uint32_t scenes() {
    if (!g_state) g_state = game_state();
    return g_state ? g_state->scenes() : 0;
}

uint32_t scene_entry(uint32_t screen) {  // the entry of the scene shown: +4 its number; 0 when there is none
    const uint32_t manager = scenes(), depth = manager ? rd32(manager + 0x18u + 4 * screen) : 4;
    return depth < 4 ? manager + 0x20u + depth * 0x18u + screen * 0xCu : 0;
}

// --- Files -------------------------------------------------------------------------------------------------------

const std::vector<uint8_t>& file(const char* path) {
    static std::unordered_map<std::string, std::vector<uint8_t>> files;
    auto [at, fresh] = files.try_emplace(path);
    if (fresh) {
        if (const NitroFile* f = game_file_find(path)) at->second = game_file_read(f->id);
        else NTR_LOG("[pages] no %s in the cartridge\n", path);
    }
    return at->second;
}

uint32_t le32(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// An entry of a Level-5 pack (<name>.pkh the sorted ids, <name>.pkb the data): kind 0 has offset and size, kind 3 a
// fixed size.
std::vector<uint8_t> packed(const std::string& base, uint32_t id) {
    const std::vector<uint8_t>&head = file((base + ".pkh").c_str()), &data = file((base + ".pkb").c_str());
    if (head.size() < 0x30) return {};
    const uint16_t kind = le16(&head[0x12]), count = le16(&head[0x16]);
    const size_t fixed = le32(&head[0x1C]), step = kind == 0 ? 12 : 4;
    if ((kind != 0 && kind != 3) || head.size() < 0x30 + count * step) return {};
    for (size_t lo = 0, hi = count; lo < hi;) {
        const size_t mid = (lo + hi) / 2;
        const uint8_t* e = &head[0x30 + mid * step];
        const uint32_t here = le32(e);
        if (here < id) lo = mid + 1;
        else if (here > id) hi = mid;
        else {
            const size_t offset = kind == 0 ? le32(e + 4) : mid * fixed, size = kind == 0 ? le32(e + 8) : fixed;
            if (offset > data.size() || size > data.size() - offset) return {};
            return {data.begin() + ptrdiff_t(offset), data.begin() + ptrdiff_t(offset + size)};
        }
    }
    return {};
}

// --- Portraits ---------------------------------------------------------------------------------------------------

constexpr int kSide = 64;

// A square picture of 16 colours (palette, tile map, tiles, sizes) laid over `out`, colour 0 clear.
void lay(std::vector<uint16_t>& out, const std::vector<uint8_t>& packed_picture, const std::vector<uint8_t>& other_palette, int side = kSide) {
    std::vector<uint8_t> pac;
    if (packed_picture.empty() || !online::ie1_lz10_decompress(packed_picture.data(), packed_picture.size(), pac)) return;
    if (pac.size() < 0x24 || le32(&pac[0]) < 3) return;
    const uint32_t palette = le32(&pac[4]), tiles = le32(&pac[0x14]), bytes = le32(&pac[0x18]);
    if (bytes != uint32_t(side * side / 2) || tiles > pac.size() || bytes > pac.size() - tiles || palette + 32u > pac.size()) return;
    const uint8_t* colours = other_palette.size() >= 32 ? other_palette.data() : &pac[palette];
    for (int i = 0; i < side * side; i++) {
        const uint8_t v = pac[tiles + size_t(i / 2)] >> (i & 1 ? 4 : 0) & 15;
        const int x = i / 64 % (side / 8) * 8 + i % 8, y = i / (side * 8) * 8 + i / 8 % 8;
        if (v) out[size_t(y * side + x)] = uint16_t((le16(colours + v * 2) & 0x7FFF) | art2d::kDrawn);
    }
}

// A picture `k` times larger, its outlines redrawn (art2d.h), RGBA with the edges' cover in the alpha; then each of its
// pixels `twice` times.
TeamPicture enlarged(const std::vector<uint16_t>& in, int width, int height, int k, int twice) {
    const size_t wide = size_t(width * k * twice);
    auto out = std::make_shared<std::vector<uint32_t>>(wide * size_t(height * k * twice));
    struct Colour {
        float r, g, b, a;
    };
    auto of = [](uint16_t c) {
        auto part = [&](int s) { return float(c >> s & 31) * 255.0f / 31.0f; };
        return c & art2d::kDrawn ? Colour{part(0), part(5), part(10), 1} : Colour{0, 0, 0, 0};
    };
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const uint16_t* p = &in[size_t(y * width + x)];
            const art2d::Corners cuts = art2d::find_corners(p, x, y, width, height);
            for (int i = 0; i < k * k; i++) {
                Colour c = of(*p);
                for (int q = 0; cuts && q < 4; q++) {
                    const uint32_t cut = art2d::cut_of(cuts, q);
                    if (!cut) continue;
                    const Colour n = of(art2d::from_row(cuts, q) ? p[art2d::side_y(q) * width] : p[art2d::side_x(q)]);
                    const float w = float(art2d::cover(k, cut, q)[i]) / 256.0f, a = c.a * (1 - w) + n.a * w;
                    if (a <= 0) {  // cut away whole: clear, or the outline keeps its steps
                        c.a = 0;
                        continue;
                    }
                    auto mix = [&](float u, float v) { return (u * c.a * (1 - w) + v * n.a * w) / a; };
                    c = {mix(c.r, n.r), mix(c.g, n.g), mix(c.b, n.b), a};
                }
                auto byte = [](float v) { return uint32_t(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
                const uint32_t made = byte(c.r) | byte(c.g) << 8 | byte(c.b) << 16 | byte(c.a * 255) << 24;
                for (int n = 0; n < twice * twice; n++)
                    (*out)[size_t((y * k + i / k) * twice + n / twice) * wide + size_t((x * k + i % k) * twice + n % twice)] = made;
            }
        }
    }
    return out;
}

// A portrait, or a smaller picture shown at a portrait's size.
TeamPicture enlarge(const std::vector<uint16_t>& in, int side = kSide) { return enlarged(in, side, side, kTeamPictureSize / kSide, kSide / side); }

// --- The hooks ---------------------------------------------------------------------------------------------------

// The scene manager gives the buttons to the scene: a page has no object there, it takes them here.
int keys_before(IeHookCall* call, void*) {
    const uint32_t manager = scenes();
    if (!manager || call->args[0] != manager || rd8(manager + 0x88u)) return IE_HOOK_CONTINUE;
    if (g_area >= kSettingsArea && g_area < kSettingsArea + kSettingsAreas) {
        take_settings({*reinterpret_cast<Cpu*>(call->cpu)}, take_page_area() - kSettingsArea);
        return IE_HOOK_CONTINUE;
    }
    if (shirts_here()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = shirts_frame({c}, uint16_t(call->args[1]), std::exchange(g_area, -1));
        return IE_HOOK_CONTINUE;
    }
    if (native_friendly_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = friendly_frame({c}, uint16_t(call->args[1]), std::exchange(g_area, -1));
        c.r[2] &= ~0x300u;  // L and R held turn the DS screen's two halves
        return IE_HOOK_CONTINUE;
    }
    if (native_join_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = join_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        wr16(kRepeated, 0);  // the scene reads the arrows there
        return IE_HOOK_CONTINUE;
    }
    if (native_name_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = name_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        wr16(kRepeated, 0);  // the scene reads the arrows there
        return IE_HOOK_CONTINUE;
    }
    if (native_gallery_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = gallery_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        wr16(kRepeated, 0);  // the films' scene reads the arrows there
        return IE_HOOK_CONTINUE;
    }
    if (native_extras_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = extras_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        return IE_HOOK_CONTINUE;
    }
    if (native_osaka_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = osaka_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        wr16(kRepeated, 0);  // the scene reads the arrows there
        return IE_HOOK_CONTINUE;
    }
    if (native_title_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = title_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        wr16(kRepeated, 0);
        return IE_HOOK_CONTINUE;
    }
    if (native_travel_open()) {
        Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
        c.r[1] = travel_frame({c}, {uint16_t(call->args[1]), rd16(kRepeated), std::exchange(g_area, -1)});
        return IE_HOOK_CONTINUE;
    }
    for (const Page* page : kPages) {
        if (!page_open(page->scene)) continue;
        if (rd8(manager + 4) || rd8(manager + 5)) return IE_HOOK_CONTINUE;  // on its way to another scene
        const Game game{*reinterpret_cast<Cpu*>(call->cpu)};
        const int area = take_page_area();
        if (scene_on(page->scene)) {
            page->frame(game, {uint16_t(call->args[1]), rd16(kRepeated), area});
        } else {  // a savestate of the page, with the DS screens asked for now
            page->off(game);
            wr32(kKept, 0);
            leave_page(game, page->scene, page->scene);
        }
        break;
    }
    return IE_HOOK_CONTINUE;
}

uint32_t second_scene(const Page& page) { return page.second == ~0u ? page.scene : page.second; }

// Where the manager keeps the scene asked for on a screen; 0: none.
uint32_t scene_coming(uint32_t manager, uint32_t screen) {
    const uint32_t way = rd32(manager + 8 + 4 * screen);  // 1: a level more, 2: a level less
    const uint32_t depth = rd32(manager + 0x18u + 4 * screen) + (way == 1) - (way == 2);
    return depth < 4 ? manager + 0x28u + depth * 0x18u + 12 * screen : 0;
}

// The game asks for a scene that has a page: the page instead. It asks for the first screen, then for the second, or
// the other way round. The second screen only follows its own page: some screens of the menu are also the second one of a
// scene that has no page.
int scene_before(IeHookCall* call, void*) {
    const uint32_t manager = scenes();
    if ((!pages_on() && theme_on() == PageTheme::None) || call->args[0] != manager) return IE_HOOK_CONTINUE;
    uint32_t& asked_for = reinterpret_cast<Cpu*>(call->cpu)->r[2];
    if (call->args[1] == 0) {
        for (const Page* page : kPages) {
            if (call->args[2] != page->scene || !scene_on(page->scene) || !page->wanted()) continue;
            asked_for = page->scene | kOurs;
            const uint32_t other = scene_coming(manager, 1);  // IE1's recruiting menu asks for the second screen before the first
            if (!page->alone && rd8(manager + 5) && other && rd32(other) == second_scene(*page)) wr32(other, asked_for);
        }
        return IE_HOOK_CONTINUE;
    }
    const uint32_t coming = scene_coming(manager, 0), first = coming ? rd32(coming) : 0;
    for (const Page* page : kPages)
        if (first == (page->scene | kOurs) && !page->alone && call->args[2] == second_scene(*page)) asked_for = first;
    return IE_HOOK_CONTINUE;
}

// The game asks which scene shows or comes: the cartridge's. The field looks it up as it ends in the list of the menus
// it comes back from; with a scene it does not know it would start over as on a new map, and close its menu. The scene
// manager asks with the same routines: it gets the page's own number, or it would load the cartridge's screen.
int scene_asked(IeHookCall* call, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    for (const uint32_t loads : kLoads)
        if (c.r[14] == loads || c.r[14] == loads + 12) return IE_HOOK_CONTINUE;  // neither routine changes r14
    uint32_t& scene = c.r[0];
    for (const Page* page : kPages)
        if (scene == (page->scene | kOurs)) scene = page->scene;
    return IE_HOOK_CONTINUE;
}

}  // namespace

bool hooked() {
    if (!g_ready) return false;
    if (!g_state) g_state = game_state();
    return g_state != nullptr;
}
bool pages_on() { return g_on && hooked(); }
PageTheme theme_on() { return !g_on && g_theme != PageTheme::None && hooked() ? g_theme : PageTheme::None; }
bool over_on() { return pages_on() || theme_on() != PageTheme::None; }
bool scene_on(uint32_t scene) {
    if (pages_on()) return true;
    constexpr const Page* kThemed[] = {&kTeamPage, &kSoloTeamPage, &kMultiTeamPage, &kItemsPage, &kEquipmentPage, &kTechniquesPage, &kFormationPage, &kSavePage, &kBlogPage, &kRecordsPage, &kHelpPage, &kShopPage, &kIndexPage, &kBinderPage, &kTallyPage, &kResultsPage, &kTrainPage, &kTrainedPage, &kPassPage, &kScoutPage, &kTransferPage, &kSearchPage, &kTeamsPage, &kRelationsPage, &kBracketPage};
    return theme_on() != PageTheme::None && std::any_of(std::begin(kThemed), std::end(kThemed), [&](const Page* page) { return page->scene == scene; });
}
int take_page_area() { return std::exchange(g_area, -1); }
void drop_page_areas() {
    g_areas.clear();
    g_area = -1;
}

const game::State& state() { return *g_state; }
const std::vector<uint8_t>& native_file(const char* path) { return file(path); }
std::vector<uint8_t> native_packed(const char* base, uint32_t id) { return packed(base, id); }
uint32_t at(game::Symbol symbol) { return g_state->cartridge()[symbol]; }

uint32_t scene_object_of(uint32_t screen) {
    const uint32_t manager = scenes();
    return manager ? rd32(manager + 0x80u + 4 * screen) : 0;
}

uint32_t second_scene_now() {
    const uint32_t entry = scene_entry(1);
    return entry ? rd32(entry + 4) : 0;
}
uint32_t scene_now() {
    const uint32_t entry = scene_entry(0);
    return entry ? rd32(entry + 4) & ~kOurs : 0;
}

uint32_t scene_base() { return scenes() ? rd32(scenes() + 0x10u) : 0; }

// How many of the manager's two screens a page takes.
uint32_t screens_of(uint32_t scene) {
    return std::any_of(std::begin(kPages), std::end(kPages), [&](const Page* page) { return page->scene == scene && page->alone; }) ? 1 : 2;
}

bool page_open(uint32_t scene) {
    const uint32_t manager = scenes(), top = scene_entry(0), bottom = scene_entry(1);
    return top && bottom && rd32(top + 4) == (scene | kOurs) && !rd32(manager + 0x80u) &&
           (screens_of(scene) == 1 || (rd32(bottom + 4) == (scene | kOurs) && !rd32(manager + 0x84u)));
}

bool page_shown(uint32_t scene) { return scene_on(scene) && page_open(scene); }

void leave_page(const Game& game, uint32_t scene, uint32_t to, bool first) {
    g_areas.clear();  // the mouse was on this page
    g_area = -1;
    // To the rest of the game the scene that ends is the cartridge's: the field's menu asks which was the last to know
    // where its own list was.
    const uint32_t manager = scenes(), screens = screens_of(scene);
    const auto page = std::find_if(std::begin(kPages), std::end(kPages), [&](const Page* one) { return one->scene == scene; });
    const uint32_t second = page != std::end(kPages) ? second_scene(**page) : scene;
    for (uint32_t screen = 0; screen < screens; screen++) wr32(scene_entry(screen) + 4, screen ? second : scene);
    for (uint32_t screen = 0; screen < screens; screen++) {
        if (to && !(first && screen)) game(kSet, {manager, screen, screen && to == scene ? second : to});
        else game(kPop, {manager, screen});
    }
}

void push_page(const Game& game, uint32_t screen, uint32_t scene) {
    g_areas.clear();
    g_area = -1;
    game(kPush, {scenes(), screen, scene});
}

void fade_out(const Game& game) { game(code::kFadeOut, {kFadeFrames}); }

bool story_over(const Game& game, int16_t& frames) {
    constexpr int kSilence = kFadeFrames + 60;
    if (dialogue_open()) frames = kFadeFrames;
    const bool darkened = rd32(kFades) == 2 || int16_t(rd16(kFades + 4)) <= -0x100;
    if (!darkened && frames < kSilence) return false;
    if (!darkened) fade_out(game);
    return true;
}

void sound(const Game& game, uint32_t number) {
    if (number) game(code::kPlaySound, {at(game::Symbol::sound_manager), number});
}

void refresh_team(const Game& game) { game(code::kRefreshTeam, {tables(), rd8(asked() + 0x68u), 0, 0}); }

void read_stats(const Game& game, uint32_t entry, int16_t (&stats)[8]) {
    constexpr uint32_t kinds[8] = {0x25, 0x1E, 0x1F, 0x21, 0x20, 0x22, 0x24, 0x23};
    for (int k = 0; k < 8; k++) stats[k] = int16_t(game(code::kStat, {tables(), entry, kinds[k], 0}));
}

std::string letters_at(uint32_t address, size_t size) {
    uint8_t bytes[64];
    size = std::min(size, sizeof bytes);
    for (size_t i = 0; i < size; i++) bytes[i] = rd8(address + uint32_t(i));
    return game_text(bytes, size);
}

std::string Line::text(size_t i, size_t size) const { return game_text(at + i, size); }
std::optional<Line> cartridge_line(const char* path, size_t size, size_t number) {
    const std::vector<uint8_t>& f = file(path);
    if (number >= f.size() / size) return std::nullopt;
    return Line{&f[number * size]};
}
std::optional<Line> cartridge_unit(int number) { return cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/unitbase.dat", kUnitLine, size_t(number)); }
int unit_of(int uid) {
    static const std::vector<uint16_t> by_uid = [] {
        std::vector<uint16_t> made(0x10000);
        for (int i = int(file("/data_iz/logic/" NTR_LANGUAGE "/unitbase.dat").size() / kUnitLine); i-- > 0;) made[size_t(cartridge_unit(i)->u16(0x42))] = uint16_t(i);
        return made;
    }();
    return uid > 0 && uid < 0x10000 ? by_uid[size_t(uid)] : 0;
}
bool unit_player(const Line& unit, uint32_t shirt, TeamPlayer& out, bool unpack) {
    out.uid = uint16_t(unit.u16(0x42));
    out.name = unit.text(0x20, 16);
    out.position = unit.u8(0x55) >> 5, out.element = unit.u8(0x5A);
    return native_face({uint16_t(unit.u16(0x44)), uint8_t(unit.u8(0x46)), uint8_t(unit.u8(0x54)), unit.u8(0x52) == 2}, shirt, 0, out, unpack);
}

std::string item_name(uint32_t item) {
    const uint32_t name = state().item_name_at(item);
    return name ? letters_at(name, 32) : std::string();
}

Item item_at(uint32_t item) {
    const uint32_t at = state().item_name_at(item);
    if (!at) return {};
    return {rd8(at + 0x21u), rd16(at + 0x22u), rd16(at + 0x24u), rd16(at + 0x2Eu), rd16(at + 0x2Au)};
}

std::string item_words(uint32_t item) {
    const Item it = item_at(item);
    return it.kind ? native_text("/data_iz/logic/" NTR_LANGUAGE "/item.STR", size_t(it.line) * 32, 128) : std::string();
}

ItemBonus item_bonus(const Item& item) {
    const std::vector<uint8_t>& f = file("/data_iz/logic/" NTR_LANGUAGE "/i_detail.dat");  // 16 bytes a line
    const size_t at = size_t(item.effect & 0x3FF) * 16;
    if (!item.worn() || at + 16 > f.size()) return {};
    ItemBonus out{le16(&f[at]), le16(&f[at + 2]), {}};
    constexpr int kPlace[7] = {4, 5, 7, 6, 8, 10, 9};  // kick, body, control, guard, speed, stamina, guts
    for (int i = 0; i < 7; i++) out.stats[i] = int8_t(f[at + size_t(kPlace[i])]);
    return out;
}

const std::vector<uint16_t>& items_sorted() {
    static const std::vector<uint16_t> sorted = [] {
        const std::vector<uint8_t>& f = file("/data_iz/logic/" NTR_LANGUAGE "/itemsortlist.dat");
        std::vector<uint16_t> out;
        for (size_t i = 0; i + 1 < f.size(); i += 2) out.push_back(le16(&f[i]));
        return out;
    }();
    return sorted;
}

uint16_t other_form(uint32_t uid) {
    const std::vector<uint8_t>& f = file("/data_iz/logic/unitchange.dat");  // two players a line
    for (size_t i = 0; i + 1 < f.size(); i += 2)
        if (const uint16_t who = le16(&f[i]); who && who == (uid & 0xFFF)) return uint16_t(le16(&f[i ^ 2]) | (uid & 0xF000));
    return 0;
}

FormationPlace formation_place(uint32_t number, int place) {
    const std::vector<uint8_t>& f = file("/data_iz/logic/fmtsm.dat");  // 96 bytes a formation: 16 places, then the arrows
    const size_t at = size_t(number) * 96 + size_t(place) * 2;
    return place >= 0 && place < 16 && at + 1 < f.size() ? FormationPlace{f[at], f[at + 1]} : FormationPlace{};
}

team::Formation pitch_shape(uint32_t number) {
    if (const std::optional<team::Formation> f = formation(number)) return *f;
    team::Formation f;
    for (int i = 0; i < team::kEleven; i++) {
        const FormationPlace at = formation_place(number, i);
        f.x[size_t(i)] = uint8_t(at.x), f.y[size_t(i)] = uint8_t(at.y);
        f.role[size_t(i)] = !at.x && !at.y ? 0 : !i ? 1 : at.y >= 112 ? 2 : at.y >= 80 ? 3 : 4;
    }
    return f;
}

bool whole_screen(const std::string& path, std::vector<uint16_t>& out) {
    constexpr size_t kPixels = 256 * 192;
    const std::vector<uint8_t>& f = file(path.c_str());
    std::vector<uint8_t> pac;
    if (f.empty() || !online::ie1_lz10_decompress(f.data(), f.size(), pac) || pac.size() < 0x20) return false;
    const size_t pixels = le32(&pac[4]), colours = le32(&pac[0xC]);
    if (le32(&pac[8]) != kPixels || pixels > pac.size() || kPixels > pac.size() - pixels || colours > pac.size() || 512 > pac.size() - colours) return false;
    out.resize(kPixels);
    for (size_t i = 0; i < kPixels; i++) out[i] = le16(&pac[colours + pac[pixels + i] * 2u]) & 0x7FFF;
    return true;
}

std::vector<uint16_t> archive_picture(const char* path, std::string_view name, int across, bool ground) {
    static std::string open;  // the last one, unpacked: several pictures are asked of it in a row
    static std::vector<uint8_t> all;
    if (open != path) {
        const std::vector<uint8_t>& f = file(path);
        all.clear();
        open.clear();
        if (f.empty() || !online::ie1_lz10_decompress(f.data(), f.size(), all)) return {};
        open = path;
    }
    const auto word = [&](size_t i) { return i + 4 <= all.size() ? le32(&all[i]) : 0u; };
    // The list from 0x20: where the name is, the size, the place from the second header on, in 32 bytes.
    size_t data = 0;
    for (size_t i = 0x20; !data && i + 4 <= all.size(); i += 0x20)
        if (std::memcmp(&all[i], "SFP", 4) == 0) data = i;
    const uint32_t names = word(0x20);
    for (size_t i = 0x20; data && i + 16 <= std::min<size_t>(names, data); i += 16) {
        const size_t called = word(i), size = word(i + 4), at = data + word(i + 8) * size_t(32);
        if (called + name.size() >= data || std::memcmp(&all[called], name.data(), name.size()) != 0 || all[called + name.size()]) continue;
        if (size < 0x20 || at > all.size() || size > all.size() - at) return {};
        const uint8_t* const p = &all[at];
        const size_t colours = le32(p + 4), many = le32(p + 8), map = le32(p + 0xC), cells = le32(p + 0x10) / 2, tiles = le32(p + 0x14), bytes = le32(p + 0x18);
        if (colours > size || many > size - colours || map > size || cells * 2 > size - map || tiles > size || bytes > size - tiles || many < 32) return {};
        const bool large = many >= 512;  // 256 colours, a byte a pixel; else 16
        const int down = int((cells + size_t(across) - 1) / size_t(across));
        std::vector<uint16_t> out(size_t(across * down) * 64);
        for (size_t c = 0; c < cells; c++) {
            const uint16_t cell = le16(p + map + c * 2);
            for (size_t q = 0; q < 64; q++) {
                const size_t from = (cell & 0x3FFu) * (large ? 64u : 32u) + (large ? q : q / 2);
                const uint8_t v = from >= bytes ? uint8_t(0) : large ? p[tiles + from] : uint8_t(p[tiles + from] >> (q & 1 ? 4 : 0) & 15);
                if (!v && !ground) continue;
                const size_t x = cell & 0x400 ? 7 - q % 8 : q % 8, y = cell & 0x800 ? 7 - q / 8 : q / 8;
                out[(c / size_t(across) * 8 + y) * size_t(across) * 8 + c % size_t(across) * 8 + x] = uint16_t((le16(p + colours + v * 2u) & 0x7FFF) | art2d::kDrawn);
            }
        }
        return out;
    }
    return {};
}

TeamPicture enlarge_screen(std::vector<uint16_t> screen, uint32_t& id, bool whole, int width, int height) {
    for (uint16_t& p : screen) p |= whole ? art2d::kDrawn : 0;
    id = ++g_pictures;
    return enlarged(screen, width, height, 4, 1);
}

void crest(uint32_t team, TeamPlayer& out, bool large) {
    static std::unordered_map<uint32_t, std::pair<uint32_t, TeamPicture>> made;
    if (made.size() > 64) made.clear();  // what is shown is made again
    auto [kept, fresh] = made.try_emplace(team | uint32_t(large) << 31);
    if (fresh) {
        const int side = large ? kSide : kSide / 2;
        std::vector<uint16_t> picture(size_t(side) * size_t(side));
        lay(picture, packed(large ? "/data_iz/pic2d/team/" NTR_LANGUAGE "/po_e" : "/data_iz/pic2d/team/" NTR_LANGUAGE "/mgu_tu", team), {}, side);
        kept->second = {++g_pictures, enlarge(picture, side)};
    }
    out.picture_id = kept->second.first;
    out.picture = kept->second.second;
}

namespace {

// The record of a technique (command.dat, 28 bytes), 0: none.
uint32_t technique_at(uint32_t id) {
    const uint32_t table = rd32(tables() + NTR_MATCH_COMMANDS);
    return id && id < 0x200 && valid(table) ? table + id * 28 : 0;
}

}  // namespace

bool read_technique(uint32_t id, uint32_t entry, TeamTechnique& t) {
    const std::optional<game::Technique> known = state().technique(id);
    if (!known) return false;
    const std::optional<game::Technique> named = state().technique(technique_named(id));
    t.name = native_text("/data_iz/logic/" NTR_LANGUAGE "/command.STR", size_t((named ? named : known)->line) * 32, 32);
    t.kind = known->kind, t.element = known->element;
    t.cost = known->cost;
    t.sign = known->sign;
    t.level = 0;
    if (known->growth < 1 || known->growth > 3 || !entry || g_levels.entry != entry) return true;
    for (int i = 0; i < 6; i++)
        if (g_levels.id[i] == id) t.level = g_levels.level[i];
    return true;
}

std::string technique_words(uint32_t id) {
    const uint32_t at = technique_at(id);
    return at ? native_text("/data_iz/logic/" NTR_LANGUAGE "/command.STR", size_t(rd16(at + 0x16u)) * 32, 96) : std::string();
}

Partners technique_partners(uint32_t id) {
    const uint32_t at = technique_at(id);
    return at ? Partners{rd8(at + 0xAu), rd8(at + 0xBu)} : Partners{};
}

void read_sheet(uint32_t entry, TeamView& v) {
    const std::optional<game::Person> who = state().person(entry);
    if (!who) return;
    v.full_name = letters_at(who->name_at, 32);
    v.girl = who->girl;
    v.element = who->element;
    v.number = who->number;
    v.experience = who->xp;
    v.fp_max = who->fp_max, v.tp_max = who->tp_max;
    v.fp = std::min<int>(who->fp, v.fp_max), v.tp = std::min<int>(who->tp, v.tp_max);
    v.boots = item_name(who->boots);
    for (int i = 0; i < 2; i++) v.accessories[i] = item_name(who->accessories[i]);
    v.profile = native_text("/data_iz/logic/" NTR_LANGUAGE "/unitbase.STR", size_t(who->profile) * 128, 160);
    for (int i = 0; i < 6; i++) {
        TeamTechnique t;
        if (!read_technique(who->techniques[i], entry, t)) {
            v.unknown += i < 4;
            continue;
        }
        v.techniques.push_back(std::move(t));
    }
}

void ask_levels(const Game& game, uint32_t entry) {
    const std::optional<game::Person> who = state().person(entry);
    Levels now;
    if (who) {
        now.entry = entry;
        std::copy(std::begin(who->techniques), std::end(who->techniques), now.id);
    }
    if (now.entry == g_levels.entry && std::memcmp(now.id, g_levels.id, sizeof now.id) == 0) return;
    for (int i = 0; i < 6; i++)
        if (now.id[i]) now.level[i] = int(game(code::kTechniqueLevel, {tables(), entry, now.id[i]}));
    g_levels = now;
}

}  // namespace native

using namespace native;

void native_pages_enable(bool on) { g_on = on; }
void native_pages_theme(PageTheme theme) { g_theme = theme; }
bool native_pages_exist() { return true; }
bool native_in_match() {
    if (!g_state) g_state = game_state();
    return g_state && in_match();
}
void native_page_press(int area) {
    if (g_areas.size() < 64) g_areas.push_back(area);
}
void native_pages_forget() {
    drop_page_areas();
    for (const Page* page : kPages) page->forget();
    shirts_forget();
    friendly_forget();
    join_forget();
    name_forget();
    title_forget();
    travel_forget();
    gallery_forget();
    extras_forget();
    osaka_forget();
}
int native_page_clicked() {
    if (g_area >= 0 || g_areas.empty()) return -1;  // the game has not taken the last one yet
    g_area = g_areas.front();
    g_areas.pop_front();
    return g_area;
}

void native_pages_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    g_ready = true;
    struct Hook {
        uint32_t address;
        int kind;
        IeHookFn fn;
    };
    const Hook hooks[] = {{kKeys, IE_HOOK_PRE, keys_before},        {kPush, IE_HOOK_PRE, scene_before},
                          {kSet, IE_HOOK_PRE, scene_before},        {kSceneNow, IE_HOOK_POST, scene_asked},
                          {kSceneNext, IE_HOOK_POST, scene_asked}};
    for (const auto& [address, kind, fn] : hooks) {
        char where[16];
        std::snprintf(where, sizeof where, "0x%08x", unsigned(address));
        modhooks::Target target;
        std::string error;
        if (modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, kind, fn, nullptr) >= 0) continue;
        NTR_LOG("[pages] no hook on %s %s\n", where, error.c_str());
        g_ready = false;
    }
}

std::string native_text(const char* path, size_t offset, size_t size) {
    const std::vector<uint8_t>& f = file(path);
    return offset < f.size() ? game_text(f.data() + offset, std::min(size, f.size() - offset)) : std::string();
}

// The shirt in its colours, the head over it, as the DS sheet (overlay 86, 79 on IE1) finds them.
bool native::native_face(const Face& face, uint32_t shirt, uint32_t variant, TeamPlayer& out, bool unpack) {
    const uint32_t shirts = rd32(kShirts);
    if (!valid(shirts)) return false;
    if (face.girl) {
        for (uint32_t i = 0; i < 8; i++) {
            if (rd32(kGirlShirts + 4 * i) != shirt) continue;
            shirt += 4;
            break;
        }
    }
    const uint32_t look = shirts + (shirt + variant) * 12;
    const uint32_t head = face.head * 100u, colours = rd16(look + 2);
    const uint32_t body = rd8(look) * 1000000u + rd8(look + 1) * 10000u + face.neck * 100u + face.build;
    static std::unordered_map<uint64_t, std::pair<uint32_t, TeamPicture>> made;  // by head, body and colours
    const uint64_t key = uint64_t(head) << 40 ^ uint64_t(body) << 12 ^ colours;
    auto kept = made.find(key);
    const bool fresh = kept == made.end();
    if (fresh) {
        if (!unpack) return false;
        if (made.size() >= 128) made.clear();  // 75 MB at most; what is shown is made again
        std::vector<uint16_t> picture(size_t(kSide) * kSide);
        lay(picture, packed("/data_iz/face2d/fab", body), packed("/data_iz/face2d/ppu", colours));
        lay(picture, packed("/data_iz/face2d/fac", head), {});
        kept = made.emplace(key, std::pair{++g_pictures, enlarge(picture)}).first;
    }
    out.picture_id = kept->second.first;
    out.picture = kept->second.second;
    return fresh;
}

bool native_portrait(uint32_t entry, PageTeam team, TeamPlayer& out, bool unpack) {
    const game::State* game = game_state();
    const std::optional<game::Person> who = game ? game->person(entry) : std::nullopt;
    const uint32_t shirts = rd32(kShirts);
    if (!who || !valid(shirts)) return false;
    const game::Shirt worn = game->shirt(team == PageTeam::Ours ? 0 : 1);
    uint32_t variant = 0;
    if (rd8(shirts + worn.line * 12 + 0xAu)) variant = (worn.home ? 0u : 2u) + (who->other_shirt ? 1u : 0u);
    return native_face({who->head, who->build, who->neck, who->girl}, worn.line, variant, out, unpack);
}

#else

void native_pages_enable(bool) {}
void native_pages_theme(PageTheme) {}
bool native_pages_exist() { return false; }
bool native_in_match() { return false; }
void native_pages_install_hooks() {}
void native_page_press(int) {}
int native_page_clicked() { return -1; }
void native_pages_forget() {}
bool native_portrait(uint32_t, PageTeam, TeamPlayer&, bool) { return false; }
std::string native_text(const char*, size_t, size_t) { return {}; }

#endif

}  // namespace ntr
