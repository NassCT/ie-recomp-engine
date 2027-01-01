// The page of the map to travel by (native_travel.h). The cartridge's scene (overlay 43 of IE1, 48 of IE2, the same code)
// goes on under it: it has the list of the open places, moves its cursor along them and leaves for the one chosen; the
// page gives it the buttons. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_travel.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>

#include "map_sides.h"
#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kTable = per_game(0x02167BB0u, 0x0216B448u);  // the scene's functions
constexpr uint32_t kUse = per_game(0x020C5014u, 0x020C4A14u);    // 1: a game started from the title's menu, the map is only looked at

// The scene: where it is (5: it takes the buttons, 6: it leaves), its cursor, the place the team is at (IE2), the region, the
// question over it (0: none), the open places by their number, where each one is on the picture.
constexpr uint32_t kState = 4, kCursor = 0x20, kHere = 0x28, kRegion = 0x2C, kQuestion = 0x38, kOpen = 0x54, kWhere = 0x158;
constexpr uint32_t kReady = 5, kLeaves = 6, kWhereLine = 0x18;
constexpr uint32_t kRegions = kIe1 ? 1 : 10;

struct State {  // of the picture: nothing of the game
    TravelView view;
    int frames = 0, leaving = 0;
} g;
struct Ground {  // by region: the cartridge's, kept with its number so that the window keeps its texture
    bool read = false;
    TravelGround own;
    uint32_t id = 0;
    bool framed = false;
    TeamPicture picture;  // ours: larger, with its sides
} g_grounds[kRegions];

uint32_t scene() {
    const uint32_t object = scene_object_of(0);
    return valid(object) && rd32(object) == kTable && rd32(kUse) != 1 && !rd32(object + kQuestion) && rd8(object + kRegion) < kRegions ? object : 0;
}

const TravelGround& read_ground(int region) {
    Ground& kept = g_grounds[region];
    if (std::exchange(kept.read, true)) return kept.own;
    char path[64] = "/data_iz/pic2d/menu/" NTR_LANGUAGE "/MGMap.SPF_", name[16] = "MADN_BG.PAC";
    if (!kIe1) {
        std::snprintf(path, sizeof path, "/data_iz/pic2d/menu/" NTR_LANGUAGE "/MGMap_%02d.SPF_", region + 1);
        std::snprintf(name, sizeof name, "MADNG%02d.PAC", region + 1);
    }
    std::vector<uint16_t> ground = archive_picture(path, name, 32, true);
    if (ground.size() == size_t(256 * 192)) kept.own = {uint32_t(region) + 1, !kIe1 && !region, kIe1 ? 192 : 164, std::move(ground)};
    return kept.own;
}

void read_picture(int region) {
    const TravelGround& own = read_ground(region);
    Ground& kept = g_grounds[region];
    const bool framed = theme_on() != PageTheme::None;  // a theme shows the map alone, in a frame
    if ((kept.id && kept.framed == framed) || own.pixels.empty()) return;
    kept.framed = framed;
    const MapCanvas wide = map_canvas(own.pixels, own.sea, kTravelSide, 0);
    const TeamPicture middle = enlarge_screen(own.pixels, kept.id);
    constexpr int k = kTravelHeight / 192, kAcross = 256 * k, kLeft = kTravelSide * k;
    const int soft_from = framed ? 0 : MapCanvas::kOver * k;
    auto all = std::make_shared<std::vector<uint32_t>>(size_t(kTravelWidth) * size_t(kTravelHeight));
    for (int y = 0; y < kTravelHeight; y++)
        for (int x = 0; x < kTravelWidth; x++) {
            const int inside = std::min(x - kLeft, kLeft + kAcross - 1 - x);  // the map enlarged, then what is out of focus
            const uint32_t own_pixel = inside >= 0 ? (*middle)[size_t(y) * size_t(kAcross) + size_t(x - kLeft)] : 0;
            uint32_t& out = (*all)[size_t(y) * size_t(kTravelWidth) + size_t(x)];
            if (inside >= soft_from) {
                out = own_pixel;
                continue;
            }
            const uint32_t soft = map_between(wide, (float(x) + 0.5f) / k, (float(y) + 0.5f) / k);
            out = inside < 0 ? soft : map_mixed(soft, own_pixel, float(inside) / float(soft_from));
        }
    kept.picture = std::move(all);
}

// IE1's scene does not know where the team is: the map it comes from, of the school (mr01), the town (mr02) or the other one.
int here_in_town() {
    const std::string map = state().text("place.previous_map");  // the map is "globalmap" here
    if (map.starts_with("mr01")) return 1;
    if (map.starts_with("mr03")) return 7;
    constexpr std::pair<const char*, int> kPlaces[] = {{"mr02b02", 3}, {"mr02b04", 4}, {"mr02b05", 5}, {"mr02b07", 6}, {"mr02b08", 2}};
    for (const auto& [name, place] : kPlaces)
        if (map == name) return place;
    return 0;
}

void read_scene(uint32_t object) {
    TravelView& v = g.view;
    v.region = rd8(object + kRegion);
    v.town = kIe1;
    read_picture(v.region);
    v.ground_id = g_grounds[v.region].id, v.ground = g_grounds[v.region].picture;
    const uint32_t where = rd32(object + kWhere);
    for (int i = 1; i < kTravelEntries; i++) {
        TravelView::Place& p = v.places[i];
        p.open = valid(where) && rd8(object + kOpen + uint32_t(i));
        if (!p.open) continue;
        const uint32_t line = where + uint32_t(i - 1) * kWhereLine;  // in tiles: left, top, width, height
        p.x = (float(rd8(line)) + float(rd8(line + 2)) / 2) / 32, p.y = (float(rd8(line + 1)) + float(rd8(line + 3)) / 2) / 24;
        p.w = float(rd8(line + 2)) / 32, p.h = float(rd8(line + 3)) / 24;
    }
    v.cursor = int(std::min<uint32_t>(rd32(object + kCursor), kTravelEntries - 1));
    const uint32_t here = kIe1 ? uint32_t(here_in_town()) : rd32(object + kHere);
    v.here = here && here < uint32_t(kTravelEntries) && here != kTravelJapan && v.places[here].open ? int(here) : 0;  // Japan: another region
    // On the map of Japan the team's region is one more map: only the caravan is a place to stay at.
    const bool japan = !kIe1 && !v.region;
    v.stay = japan && v.here != kTravelCaravan ? 0 : v.here;
    v.back = v.places[kTravelJapan].open ? kTravelJapan : v.stay;
    v.ready = true;
}

}  // namespace

bool native_travel_open() { return over_on() && scene(); }

const TravelGround* native_travel_ground() {
    const uint32_t object = scene_object_of(0);
    if (!valid(object) || rd32(object) != kTable || rd8(object + kRegion) >= kRegions) return nullptr;
    const TravelGround& ground = read_ground(rd8(object + kRegion));
    return ground.pixels.empty() ? nullptr : &ground;
}

void native::travel_forget() { g = {}; }

uint16_t native::travel_frame(const Game&, PageInput in) {
    using enum team::Key;
    const uint32_t object = scene();
    if (!object) return 0;
    const uint32_t now = rd32(object + kState);
    if (now == kLeaves) {
        g.leaving = g.leaving ? std::max(g.leaving - 1, 1) : kFadeFrames;
        return 0;
    }
    g.leaving = 0;
    if (now != kReady) {  // it opens, or goes from one region to another
        g.frames = 0;
        return 0;
    }
    read_scene(object);
    g.frames = std::min(g.frames + 1, int(kFadeFrames));
    const auto go = [&](int entry) {
        if (entry < 1 || entry >= kTravelEntries || !g.view.places[entry].open) return uint16_t(0);
        wr32(object + kCursor, uint32_t(entry));
        return uint16_t(kA);
    };
    if (in.area > kTravelEntry && in.area < kTravelBack) return go(in.area - kTravelEntry);
    if (in.pressed & kB || in.area == kTravelBack) return go(g.view.back);
    if (in.pressed & kA) return kA;
    return uint16_t((in.pressed | in.repeated) & (kUp | kDown | kLeft | kRight));
}

bool native_travel_view(TravelView& v) {
    if (!native_travel_open()) {
        if (g.view.ready) travel_forget();
        return false;
    }
    v = g.view;
    v.theme = theme_on();
    if (v.theme != PageTheme::None) v.objective = state().objective();
    v.dark = !v.ready ? 1.0f : darkness(g.frames, g.leaving);
    return true;
}

#else

bool native_travel_view(TravelView&) { return false; }
bool native_travel_open() { return false; }
const TravelGround* native_travel_ground() { return nullptr; }

#endif

}  // namespace ntr
