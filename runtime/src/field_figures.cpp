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
#include <unordered_map>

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

// NTR_FIGURES=2: nearer to the characters of Inazuma Eleven GO's maps. They are about three heads tall, have a thin dark
// line around them, soft light on clear colours, and a round shadow at their feet.
bool g_styled = false;
constexpr float kStyledHead = 1.55f, kStyledHeight = 1.75f;
constexpr float kStyledTall = 1.16f;  // the height with that head, for one with its own
constexpr float kLookUp = 0.34f;  // towards the camera, which is high up: a face would not be seen under its hair
constexpr float kLine = 0.040f;  // the width of the line around, in the field's units
constexpr float kLineDark = 0.20f;
constexpr float kLineBack = 0.08f;  // how far behind: only what is around the character shows, not its folds
constexpr int kShade = 32;  // the side of the shadow's picture
constexpr uint32_t kShadeImage = 2u << 20 | 2u << 23 | 1u << 26;  // a format whose pixels may be half seen
constexpr float kShadeWide = 0.50f, kShadeDeep = 0.38f;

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
        const figure::Picture p = g_styled ? figure::finer(mesh.picture) : mesh.picture;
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

// The way out of the figure at each corner: the same for all those in one place, or the larger one would open there.
void smoothed(const std::vector<std::vector<figure::Corner>>& posed, std::vector<std::vector<figure::Vec3>>& out) {
    static std::unordered_map<uint64_t, figure::Vec3> sums;
    sums.clear();
    const auto key = [](const figure::Vec3& at) {
        uint64_t k = 0;
        for (const float v : at) k = k << 21 | (uint64_t(int64_t(std::lround(v * 512))) & 0x1FFFFF);
        return k;
    };
    for (const auto& mesh : posed) {
        for (const figure::Corner& c : mesh) {
            figure::Vec3& sum = sums[key(c.at)];
            for (size_t j = 0; j < 3; j++) sum[j] += c.normal[j];
        }
    }
    out.resize(posed.size());
    for (size_t m = 0; m < posed.size(); m++) {
        out[m].resize(posed[m].size());
        for (size_t i = 0; i < posed[m].size(); i++) {
            figure::Vec3 n = sums[key(posed[m][i].at)];
            const float size = std::hypot(n[0], n[1], n[2]);
            for (float& v : n) v /= std::max(size, 1e-6f);
            out[m][i] = size > 1e-3f ? n : posed[m][i].normal;
        }
    }
}

// Whether a triangle turns the other way than its normals say.
bool inside_out(const figure::Corner* t) {
    figure::Vec3 a, b, n;
    for (size_t j = 0; j < 3; j++) a[j] = t[1].at[j] - t[0].at[j], b[j] = t[2].at[j] - t[0].at[j], n[j] = t[0].normal[j] + t[1].normal[j] + t[2].normal[j];
    return (a[1] * b[2] - a[2] * b[1]) * n[0] + (a[2] * b[0] - a[0] * b[2]) * n[1] + (a[0] * b[1] - a[1] * b[0]) * n[2] < 0;
}

// From the upper left, as the scenery's: a clear side, a shaded one, and little in between.
float styled_light(const figure::Vec3& n) {
    const float t = std::clamp((-0.45f * n[0] + 0.65f * n[1] + 0.61f * n[2] + 0.25f) / 0.6f, 0.f, 1.f);
    return 0.74f + 0.26f * t * t * (3 - 2 * t);
}

template <class Clip>
void add_shade(const std::array<float, 3>& at, uint32_t attr, const std::array<float, 3>& tint, const Clip& clip) {
    static const std::vector<uint8_t> round = [] {
        std::vector<uint8_t> out(size_t(kShade * kShade) * 4, 0);
        for (int y = 0; y < kShade; y++) {
            for (int x = 0; x < kShade; x++) {
                const float far = std::hypot(float(x) + 0.5f - kShade / 2, float(y) + 0.5f - kShade / 2) / (kShade / 2);
                out[4 * size_t(y * kShade + x) + 3] = uint8_t(std::lround(14 * std::clamp((1 - far) / 0.55f, 0.f, 1.f)));
            }
        }
        return out;
    }();
    const uint16_t slot = gpu3d_host_texture_add(kShadeImage, round.data(), size_t(kShade * kShade), 0x5AADEull);
    Gpu3dHostCorner four[4];
    for (int i = 0; i < 4; i++) {
        const float u = i == 1 || i == 2 ? 1.f : 0.f, v = i > 1 ? 1.f : 0.f;
        clip({at[0] + (2 * u - 1) * kShadeWide, at[1] + 0.03f, at[2] + (2 * v - 1) * kShadeDeep}, four[i]);
        std::copy(tint.begin(), tint.end(), four[i].rgb);
        four[i].u = u * kShade, four[i].v = v * kShade;
    }
    const Gpu3dHostCorner halves[2][3] = {{four[0], four[1], four[2]}, {four[0], four[2], four[3]}};
    for (const auto& half : halves) gpu3d_add_host_triangle(half, attr | 0xC0u, kShadeImage, slot);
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
    static std::vector<std::vector<figure::Vec3>> outward;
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
        if (!drawn.figure || !drawn.figure->pose(walk.phase, walk.wait, walk.effort, posed, g_styled ? kStyledHead : 1.f,
                                                  g_styled ? kLookUp * std::sin(walk.yaw) : 0.f)) continue;

        // The sprite's own quads are made clear; its shadows, seen through, stay.
        uint32_t attr = 0;
        std::array<float, 3> tint = {31, 31, 31};
        bool cleared = false;
        for (const size_t i : group) {
            const bool shade = (polys[i].attr >> 16 & 31) < 16;
            if ((shade && !g_styled) || !gpu3d_pending_polygon(i, pv)) continue;
            static const std::vector<uint8_t> clear(kSpriteTexels * 4, 0);
            const uint16_t blank = gpu3d_host_texture_add(pv.teximage, clear.data(), kSpriteTexels, 0xB1A4Cull);
            if (!blank || !gpu3d_retexture_pending_polygon(i, pv.u, pv.v, pv.count, blank)) continue;
            if (!shade) attr = polys[i].attr, tint = tints[i], cleared = true;
        }
        if (!cleared) continue;
        attr = (attr & ~(31u << 16 | 0xF0u)) | 31u << 16;  // solid, textured and tinted

        gpu3d_begin_host_object();
        const float scale = g_styled ? kStyledHeight / (drawn.figure->height() * kStyledTall) : kHeight / drawn.figure->height();
        const float c = std::cos(walk.yaw), s = std::sin(walk.yaw);
        const auto clip = [&](const std::array<float, 3>& w, Gpu3dHostCorner& to) {
            for (int j = 0; j < 4; j++) {
                const double v = corner[0][j] + w[0] * (corner[1][j] - corner[0][j]) + w[1] * (corner[2][j] - corner[0][j]) +
                                 w[2] * (corner[3][j] - corner[0][j]);
                to.clip[j] = int32_t(std::lround(std::clamp(v * 4096, -2147483000.0, 2147483000.0)));
            }
        };
        // Looking along +z in the model, along (cos, sin) on the ground; its left hand, at +x, stays its left hand.
        const auto faced = [&](const figure::Vec3& v) { return figure::Vec3{v[2] * c + v[0] * s, v[1], v[2] * s - v[0] * c}; };
        std::array<float, 3> away{};  // from the camera
        if (g_styled) {
            add_shade(at, attr, tint, clip);
            gpu3d_begin_host_object();  // known from one frame to the next by its first polygon: not the shadow, all alike
            smoothed(posed, outward);
            for (size_t j = 0; j < 3; j++) away[j] = float(corner[j + 1][3] - corner[0][3]);
            const float far = std::max(std::hypot(away[0], away[1], away[2]), 1e-6f);
            for (float& v : away) v *= kLineBack / far;
        }
        for (int pass = 0; pass < (g_styled ? 2 : 1); pass++) {
            const bool line = pass == 1;  // the same a little larger, seen from inside: a line is left around
            for (size_t m = 0; m < posed.size(); m++) {
                if (!drawn.slots[m]) continue;
                const uint32_t sides = drawn.figure->meshes()[m]->sides;
                const float texel = g_styled ? 4.f : 1.f;
                for (size_t i = 0; i + 2 < posed[m].size(); i += 3) {
                    Gpu3dHostCorner corners[3];
                    const bool turned = line && inside_out(&posed[m][i]);
                    for (size_t k = 0; k < 3; k++) {
                        const size_t from = i + (turned ? 2 - k : k);
                        const figure::Corner& p = posed[m][from];
                        const figure::Vec3 v = faced(p.at), n = faced(g_styled ? outward[m][from] : p.normal);
                        std::array<float, 3> w;
                        for (size_t j = 0; j < 3; j++) w[j] = at[j] + scale * v[j] + (line ? kLine * n[j] : 0.f);
                        clip(w, corners[k]);
                        if (line && corners[k].clip[3] > 0) {  // the same place of the picture, as deep as further away
                            Gpu3dHostCorner behind;
                            clip({w[0] + away[0], w[1] + away[1], w[2] + away[2]}, behind);
                            const double more = double(behind.clip[3]) / corners[k].clip[3];
                            for (int j = 0; j < 2; j++) corners[k].clip[j] = int32_t(std::clamp(corners[k].clip[j] * more, -2147483000.0, 2147483000.0));
                            corners[k].clip[2] = behind.clip[2], corners[k].clip[3] = behind.clip[3];
                        }
                        // A soft light from above and a little from the front of the picture.
                        float light = std::clamp(0.90f + 0.12f * n[1] + 0.14f * n[2], 0.65f, 1.f);
                        if (g_styled) light = line ? kLineDark : styled_light(n);
                        for (int j = 0; j < 3; j++) corners[k].rgb[j] = tint[size_t(j)] * light;
                        corners[k].u = p.u * texel, corners[k].v = p.v * texel;
                    }
                    gpu3d_add_host_triangle(corners, attr | (line ? 0x40u : sides ? sides : 0x80u), drawn.teximages[m], drawn.slots[m]);
                }
            }
        }
        gpu3d_begin_host_object();
    }
}

}  // namespace

void field_figures_start() {
    const char* asked = std::getenv("NTR_FIGURES");
    g_styled = asked && *asked == '2';
    if (g_styled || (asked && *asked == '1')) gpu3d_set_swap_hook(figures_swap_hook);
}

#else

void field_figures_start() {}

#endif

}  // namespace ntr
