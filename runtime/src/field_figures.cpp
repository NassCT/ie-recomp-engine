// The characters of the field drawn in 3D instead of their 2D sprites (docs/features/FIGURES.md). At every SWAP_BUFFERS,
// each character of the map whose sprite is in the frame has it made clear, and its model of the cartridge (figure3d.h),
// the one of the matches, is drawn standing in the same place, turned the same way. Nothing is written to the game's
// memory: its scenes, its collisions and its saves know nothing of it. The sprite's shadow stays.
#include "field_figures.h"

#include "figure3d.h"
#include "native_game.h"
#include "runtime.h"

#include <ntr/ie1_online_hooks.h>
#include <ntr/ie1_sprite_sheet.h>
#include <ntr/ie2_online_hooks.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>

namespace ntr {

#ifdef NTR_EUROPEAN

namespace {

using figure::Figure;

constexpr float kHeight = 1.5f;  // of a character standing, in the field's units: a little over its sprite, whose head is larger
constexpr float kRunStep = 3.4f, kWalkStep = 2.3f;  // how far one goes in one round of the run, running and walking
constexpr float kWaitStep = 0.1f / float(Figure::kStandFrames);  // a frame: the game's own beat
constexpr float kWalkEffort = 0.45f;
constexpr float kRunSpeed = 0.1f;           // units a frame: above the walk (0x140 / 4096), under the run (0x1E0 / 4096)
constexpr uint32_t kSpriteTexels = 32 * 32;

struct Drawn {
    std::unique_ptr<Figure> figure;  // null: it has none, its sprite stays
    std::vector<uint16_t> slots;     // the host texture of each mesh
    std::vector<uint32_t> teximages;
};
std::map<uint32_t, Drawn> g_figures;  // by the character's number

struct Walk {
    uint32_t handle = 0;
    std::array<float, 3> at{};
    float phase = 0, effort = 0, yaw = 0;
    float wait = 0;  // each waits on its own beat
};
std::array<Walk, online::kIe1CharMgrMaxSlots> g_walks;

std::vector<uint8_t> packed(const char* pack, uint32_t number) {
    std::vector<uint8_t> d = native::native_packed((std::string("/data_iz/model/char/") + pack).c_str(), number), out;
    if (d.size() > 4 && d[0] == 0x10 && online::ie1_lz10_decompress(d.data(), d.size(), out)) return out;
    return d;
}

uint32_t log2_of(int side) {
    uint32_t n = 0;
    while (8 << n < side) n++;
    return n;
}

const Drawn& figure_of(uint32_t who) {
    const auto [it, fresh] = g_figures.try_emplace(who);
    Drawn& out = it->second;
    if (!fresh) return out;
    const auto unit = native::cartridge_unit(native::unit_of(int(who)));
    if (!unit || unit->u16(0x42) != int(who)) return out;
    const auto wear = native::cartridge_line("/data_iz/logic/wearset.dat", 12, size_t(unit->u16(0x50)));
    if (!wear) return out;
    figure::Look look;
    look.head = uint32_t(unit->u16(0x44)), look.build = uint32_t(unit->u8(0x46)), look.skin = uint32_t(unit->u8(0x47));
    look.skeleton = uint32_t(unit->u8(0x54));
    std::copy_n(wear->at, 12, look.wear.begin());
    out.figure = Figure::read(look, native::native_file("/data_iz/logic/palskin3d.dat"), packed);
    NTR_LOG("[figures] %u: head %u, clothes %d (%u %u, %u), %s\n", who, look.head, unit->u16(0x50), look.wear[8], look.wear[0],
            look.wear[9], out.figure ? "in 3D" : "no model, its sprite stays");
    if (!out.figure) return out;
    for (size_t i = 0; i < out.figure->meshes().size(); i++) {
        const figure::Mesh& mesh = *out.figure->meshes()[i];
        const figure::Picture& p = mesh.picture;
        // Any format but none: the picture is the host's, only its size and how it repeats are read.
        const uint32_t teximage = mesh.repeat | log2_of(p.width) << 20 | log2_of(p.height) << 23 | 7u << 26;
        uint64_t key = 1469598103934665603ull ^ teximage;  // by what is in it: a team shares its clothes
        for (const uint8_t v : p.rgba5) key = (key ^ v) * 1099511628211ull;
        out.teximages.push_back(teximage);
        out.slots.push_back(p.rgba5.empty() ? uint16_t(0) : gpu3d_host_texture_add(teximage, p.rgba5.data(), p.rgba5.size() / 4, key));
        if (!p.rgba5.empty() && !out.slots.back()) {  // no room left: better its sprite than a part of it
            out.figure.reset();
            return out;
        }
    }
    return out;
}

void figures_swap_hook() {
    online::Cartridge cart{};
    if (!online::is_online_cartridge(game_version().game_code, cart, true)) return;
    static const online::Ie1OverworldAddresses addrs = online::online_overworld_addresses(cart);
    const std::vector<uint8_t>& main_ram = memory().main_ram;
    online::Arm9RamView ram;
    ram.main_ram = main_ram.data(), ram.main_ram_size = main_ram.size();
    ram.active_main_overlay = addrs.presence_overlay_area ? overlay_at(addrs.presence_overlay_area) : -1;
    ram.active_movie_overlay = addrs.movie_overlay_area ? overlay_at(addrs.movie_overlay_area) : -1;
    online::Ie1OverworldSnapshot local;
    if (!online::read_ie1_overworld_from_ram(ram, addrs, local) || !local.in_overworld) return;
    uint32_t manager = 0;
    if (!online::ram_read_u32(ram, addrs.char_mgr_ptr_addr, manager)) return;

    // The camera, as four corners: the rest of the space follows.
    double corner[4][4];
    for (int i = 0; i < 4; i++) {
        if (!online::ie1_world_to_clip(ram, addrs.g3d_glb_addr, i == 1, i == 2, i == 3, corner[i])) return;
    }
    static std::vector<online::Ie1FramePolygon> polys;
    static std::vector<std::array<float, 3>> tints;
    const size_t n = gpu3d_pending_polygons();
    polys.assign(n, {}), tints.assign(n, {});
    Gpu3dPolygonView pv;
    for (size_t i = 0; i < n; i++) {
        online::Ie1FramePolygon& fp = polys[i];
        if (!gpu3d_pending_polygon(i, pv) || pv.count < 3) continue;
        fp.min_x = fp.min_y = 1e9f, fp.max_x = fp.max_y = -1e9f;
        for (int k = 0; k < pv.count; k++) {
            fp.min_x = std::min(fp.min_x, pv.x[k] - float(pv.margin)), fp.max_x = std::max(fp.max_x, pv.x[k] - float(pv.margin));
            fp.min_y = std::min(fp.min_y, pv.y[k]), fp.max_y = std::max(fp.max_y, pv.y[k]);
            fp.mean_w += pv.w[k] / float(pv.count);
        }
        fp.teximage = pv.teximage, fp.palette = pv.palette, fp.attr = pv.attr;
        std::copy(pv.rgb, pv.rgb + 3, tints[i].begin());
    }

    static std::vector<std::vector<figure::Corner>> posed;
    for (uint32_t slot = 0; slot < online::kIe1CharMgrMaxSlots; slot++) {
        const uint32_t entity = manager + addrs.char_mgr_entities_offset + slot * online::kIe1CharEntityStride;
        uint32_t handle = 0;
        int32_t place[3] = {};
        uint16_t yaw = 0;
        bool there = online::ram_read_u32(ram, entity + online::kIe1EntityHandleOffset, handle) && handle &&
                     online::ram_read_u16(ram, entity + 0x6A, yaw);
        for (uint32_t k = 0; k < 3; k++) there = there && online::ram_read_i32(ram, entity + 0x84 + 4 * k, place[k]);
        Walk& walk = g_walks[slot];
        if (!there) {
            walk = {};
            continue;
        }
        const std::array<float, 3> at = {float(place[0]) / 4096, float(place[1]) / 4096, float(place[2]) / 4096};
        const float turned = float(yaw) * 6.2831853f / 65536;
        const bool fresh = walk.handle != handle;
        const float far = fresh ? 0 : std::hypot(at[0] - walk.at[0], at[2] - walk.at[2]);
        if (fresh) walk = {handle, at, 0, 0, turned, float(slot) * 0.37f};
        walk.at = at;
        walk.wait = std::fmod(walk.wait + kWaitStep, 1.f);
        // How it goes is seen from how far it went, whoever moves it: the player, a path, a scene.
        const float want = far < 0.004f || far > 0.6f ? 0.f : far > kRunSpeed ? 1.f : kWalkEffort;
        walk.effort += (want - walk.effort) * 0.25f;
        if (want == 0 && walk.effort < 0.02f) walk.effort = 0, walk.phase = 0;
        if (want > 0) walk.phase = std::fmod(walk.phase + far / (want == 1.f ? kRunStep : kWalkStep), 1.f);
        const float turn = std::remainder(turned - walk.yaw, 6.2831853f);
        walk.yaw += turn * 0.35f;

        online::Ie1ScreenPoint foot;
        if (!online::project_ie1_world_point(ram, addrs.g3d_glb_addr, at[0], at[1], at[2], foot)) continue;
        const std::vector<size_t> group = online::select_ie1_leader_billboard(polys, foot);
        if (group.empty()) continue;  // hidden, or away from the picture
        const Drawn& drawn = figure_of(handle >> 8);
        if (!drawn.figure || !drawn.figure->pose(walk.phase, walk.wait, walk.effort, posed)) continue;

        // The sprite's own quads are made clear; its shadows, seen through, stay.
        uint32_t attr = 0;
        std::array<float, 3> tint = {31, 31, 31};
        bool cleared = false;
        for (const size_t i : group) {
            if ((polys[i].attr >> 16 & 31) < 16 || !gpu3d_pending_polygon(i, pv)) continue;
            static const std::vector<uint8_t> clear(kSpriteTexels * 4, 0);
            const uint16_t blank = gpu3d_host_texture_add(pv.teximage, clear.data(), kSpriteTexels, 0xB1A4Cull);
            if (!blank || !gpu3d_retexture_pending_polygon(i, pv.u, pv.v, pv.count, blank)) continue;
            attr = polys[i].attr, tint = tints[i], cleared = true;
        }
        if (!cleared) continue;
        attr = (attr & ~(31u << 16 | 0xF0u)) | 31u << 16;  // solid, textured and tinted

        gpu3d_begin_host_object();
        const float scale = kHeight / drawn.figure->height(), c = std::cos(walk.yaw), s = std::sin(walk.yaw);
        for (size_t m = 0; m < posed.size(); m++) {
            if (!drawn.slots[m]) continue;
            const uint32_t sides = drawn.figure->meshes()[m]->sides;
            for (size_t i = 0; i + 2 < posed[m].size(); i += 3) {
                Gpu3dHostCorner corners[3];
                for (size_t k = 0; k < 3; k++) {
                    const figure::Corner& p = posed[m][i + k];
                    // Looking along +z in the model, along (cos, sin) on the ground.
                    const double w[3] = {at[0] + scale * (p.at[2] * c - p.at[0] * s), at[1] + scale * p.at[1],
                                         at[2] + scale * (p.at[2] * s + p.at[0] * c)};
                    for (int j = 0; j < 4; j++) {
                        const double v = corner[0][j] + w[0] * (corner[1][j] - corner[0][j]) + w[1] * (corner[2][j] - corner[0][j]) +
                                         w[2] * (corner[3][j] - corner[0][j]);
                        corners[k].clip[j] = int32_t(std::lround(std::clamp(v * 4096, -2147483000.0, 2147483000.0)));
                    }
                    // A soft light from above and a little from the front of the picture.
                    const float nz = p.normal[2] * s + p.normal[0] * c;
                    const float light = std::clamp(0.90f + 0.12f * p.normal[1] + 0.14f * nz, 0.65f, 1.f);
                    for (int j = 0; j < 3; j++) corners[k].rgb[j] = tint[size_t(j)] * light;
                    corners[k].u = p.u, corners[k].v = p.v;
                }
                gpu3d_add_host_triangle(corners, attr | (sides ? sides : 0x80u), drawn.teximages[m], drawn.slots[m]);
            }
        }
        gpu3d_begin_host_object();
    }
}

}  // namespace

void field_figures_start() {
    const char* asked = std::getenv("NTR_FIGURES");
    if (asked && *asked == '1') gpu3d_set_swap_hook(figures_swap_hook);
}

#else

void field_figures_start() {}

#endif

}  // namespace ntr
