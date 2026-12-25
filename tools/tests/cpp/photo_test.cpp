// Photo mode and goal replays: the free camera's math and filters (runtime/src/photo_camera.h)
// and the photo render of the last frame (gpu3d_photo_*), compiled against runtime/src/gpu3d.cpp,
// runtime/src/wide_touch.cpp and runtime/src/pool.cpp by tools/tests/test_photo_replay.py.
// Prints "ok" on success, or one FAIL line per failed assertion and exits with 1.
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "game.h"
#include "runtime.h"
#include "photo_camera.h"
#include "widescreen.h"

namespace ntr {

// --- Minimal runtime stubs for standalone gpu3d.cpp + wide_touch.cpp testing -----------------

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void log_printf(const char*, ...) {}
void raise_irq(uint32_t) {}

std::filesystem::path fs_path(const std::string& utf8) { return std::filesystem::path(utf8); }

Memory& memory() {
    static Memory m;
    return m;
}

VramView g_test_vram[int(VramArea::Count)];

const VramView& vram_view(VramArea area) { return g_test_vram[int(area)]; }

bool mods_have_hd_textures() { return false; }
bool mods_hd_texture_exists(const std::string&) { return false; }
bool mods_hd_texture(const std::string&, std::vector<uint8_t>&) { return false; }

bool text_hd_drawing() { return false; }
bool text_hd_window() { return false; }
bool text_hd_traces() { return false; }
bool gpu2d_captures() { return false; }
bool text_hd_followed(uint32_t tag) { return text_hd_value(tag, 0.5f, 0.5f) >= 0; }
bool text_window_glyph(const TextGlyph&, WindowGlyph&) { return false; }
uint32_t text_tag(const uint8_t*, int) { return 0; }
const TextGlyph* text_glyph(uint32_t) { return nullptr; }
int text_glyph_value(const TextGlyph&, uint32_t) { return 0; }
int text_hd_value(uint32_t, float, float) { return -1; }
uint32_t text_hd_names_font(int) { return 0; }
bool text_hd_name_size(size_t) { return false; }
uint64_t text_hd_name_key(const uint8_t*, size_t) { return 0; }
bool text_hd_name_picture(uint64_t, uint32_t, const uint8_t*, int, int, int, std::vector<uint8_t>&) { return false; }

bool g_test_ff = false;
bool g_test_light = false;
double g_test_load = 0.0;
bool host_fast_forward() { return g_test_ff; }
bool host_fast_forward_shows() { return false; }
bool host_light_frame() { return g_test_light; }
double host_frame_load() { return g_test_load; }

bool g_test_touch_down = false;
int g_test_touch_x = 0, g_test_touch_y = 0;
int g_test_touch_reach = 0;
bool g_test_overlay_active = true;
std::vector<std::pair<uint32_t, uint32_t>> g_sprite_calls;
struct WorldToScrStub {
    int calls = 0;
    int32_t ret = -1;
    int32_t sx = 0, sy = 0;
    bool write_outputs = true;
    uint32_t last_wx = 0, last_wy = 0, last_wz = 0;
    uint32_t last_sp = 0;
} g_wts_stub;

bool host_touch_wide(int& x, int& y) {
    widescreen_clamp_touch_wide(g_test_touch_x, g_test_touch_y, g_test_touch_reach, x, y);
    return g_test_touch_down;
}
int host_touch_reach() { return g_test_touch_reach; }

bool overlay_active_at(uint32_t overlay_id, uint32_t) { return g_test_overlay_active && overlay_id == 0; }
void call_address(Cpu& c, uint32_t target) {
    if (target == NTR_WIDE_BAG_SET_SHOWN) g_sprite_calls.push_back({c.r[0], c.r[1]});
#ifdef NTR_WIDE_WORLD_TO_SCR
    if (target == NTR_WIDE_WORLD_TO_SCR) {
        g_wts_stub.calls++;
        g_wts_stub.last_sp = c.r[13];
        g_wts_stub.last_wx = rd32(c.r[0] + 0u);
        g_wts_stub.last_wy = rd32(c.r[0] + 4u);
        g_wts_stub.last_wz = rd32(c.r[0] + 8u);
        if (g_wts_stub.write_outputs) {
            wr32(c.r[1], uint32_t(g_wts_stub.sx));
            wr32(c.r[2], uint32_t(g_wts_stub.sy));
        }
        c.r[0] = uint32_t(g_wts_stub.ret);
        c.budget -= 7;
    }
#endif
}

// Forward declarations of the HLE hooks defined in wide_touch.cpp.
void hle_wide_touch_poll(Cpu& c, GuestFn orig);

}  // namespace ntr

namespace {

using namespace ntr;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) <= eps * std::max(1.0, std::fabs(b)); }

// IE2's projection (as widescreen_test.cpp), as doubles.
constexpr int32_t kProj[16] = {8920, 0, 0, 0, 0, 11892, 0, 0, 0, 0, -4178, -4096, 0, 0, -820, 0};
void proj_double(double* m) {
    for (int i = 0; i < 16; i++) m[i] = kProj[i] / 4096.0;
}

// A view-space point through the projection, then the free camera: the new view-space point.
void through(const PhotoView& v, double pivot, const double* view_pt, double* out_view) {
    double p[16], inv[16], m[16], clip[4], moved[4];
    proj_double(p);
    photo_invert(p, inv);
    photo_clip_matrix(p, v, pivot, m);
    photo_apply(view_pt, p, clip);
    photo_apply(clip, m, moved);
    // Back to view space with the zoomed projection undone: only valid for zoom = 1.
    double back[4];
    photo_apply(moved, inv, back);
    for (int k = 0; k < 4; k++) out_view[k] = back[k] / back[3];
}

void test_camera_math() {
    double p[16], inv[16], id[16];
    proj_double(p);
    expect(photo_is_perspective(p), "IE2's projection is a perspective one");
    expect(photo_invert(p, inv), "the projection inverts");
    photo_mul(p, inv, id);
    bool identity = true;
    for (int i = 0; i < 16; i++) identity &= near(id[i], i % 5 == 0 ? 1.0 : 0.0, 1e-9);
    expect(identity, "P * P^-1 = I");
    const double singular[16] = {1, 2, 3, 4, 2, 4, 6, 8, 0, 0, 1, 0, 0, 0, 0, 1};
    expect(!photo_invert(singular, inv), "a singular matrix is refused");

    // The game's own view: the change is the identity.
    PhotoView none;
    double m[16];
    expect(photo_clip_matrix(p, none, 5.0, m), "clip matrix for the game's view");
    bool same = true;
    for (int i = 0; i < 16; i++) same &= near(m[i], i % 5 == 0 ? 1.0 : 0.0, 1e-9);
    expect(same, "no camera change = identity clip matrix");

    // The pivot stays where it is whatever the turn.
    const double pivot[4] = {0, 0, -5, 1};
    PhotoView turn;
    turn.yaw = 0.7f;
    turn.pitch = -0.4f;
    turn.roll = 0.3f;
    double out[4];
    through(turn, 5.0, pivot, out);
    expect(near(out[0], 0, 1e-9) && near(out[1], 0, 1e-9) && near(out[2], -5, 1e-9), "the pivot does not move");

    // Half a turn around the pivot: a point on its right goes to its left, at the same depth.
    PhotoView half;
    half.yaw = float(kPhotoPi);
    const double right[4] = {1, 0, -5, 1};
    through(half, 5.0, right, out);
    expect(near(out[0], -1, 1e-6) && near(out[2], -5, 1e-6), "half a turn mirrors around the pivot");
    // A quarter turn: the point goes in front of or behind the pivot, one unit away.
    PhotoView quarter;
    quarter.yaw = float(kPhotoPi / 2);
    through(quarter, 5.0, right, out);
    expect(near(out[0], 0, 1e-6) && near(std::fabs(out[2] + 5), 1, 1e-6), "a quarter turn keeps the distance");
    // Turns keep distances between points.
    const double a[4] = {0.5, -0.2, -4, 1}, b[4] = {-1.5, 0.8, -7, 1};
    double oa[4], ob[4];
    through(turn, 5.0, a, oa);
    through(turn, 5.0, b, ob);
    const double d0 = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    const double d1 = std::hypot(oa[0] - ob[0], oa[1] - ob[1], oa[2] - ob[2]);
    expect(near(d0, d1, 1e-9), "the free camera keeps distances (a rigid move)");

    // Dolly 0.5: the camera goes halfway to the pivot.
    PhotoView dolly;
    dolly.dolly = 0.5f;
    through(dolly, 5.0, pivot, out);
    expect(near(out[2], -2.5, 1e-9), "dolly 0.5 halves the pivot's distance");
    // Pan right: the scene goes left.
    PhotoView pan;
    pan.pan_x = 0.2f;
    pan.pan_y = -0.1f;
    through(pan, 5.0, pivot, out);
    expect(near(out[0], -1.0, 1e-6) && near(out[1], 0.5, 1e-6), "pan moves the scene the other way");

    // Zoom 2: clip x and y double, z and w do not move.
    PhotoView zoom;
    zoom.zoom = 2;
    photo_clip_matrix(p, zoom, 5.0, m);
    double clip[4], zoomed[4];
    photo_apply(a, p, clip);
    photo_apply(clip, m, zoomed);
    expect(near(zoomed[0], 2 * clip[0], 1e-9) && near(zoomed[1], 2 * clip[1], 1e-9) && near(zoomed[2], clip[2], 1e-9) &&
               near(zoomed[3], clip[3], 1e-9),
           "zoom 2 doubles x and y in clip space");
    zoom.zoom = 100;  // clamped
    photo_clip_matrix(p, zoom, 5.0, m);
    photo_apply(clip, m, zoomed);
    expect(near(zoomed[0], kPhotoMaxZoom * clip[0], 1e-6), "zoom is clamped");

    // A game camera folded into the projection (IE2's towns: projection = camera * frustum): the
    // game's view is still the identity, and the free camera moves the same eye-space points the
    // same way as with the frustum alone.
    const double ang = 0.66, ca = std::cos(ang), sa = std::sin(ang);
    const double cam[16] = {1, 0, 0, 0, 0, ca, -sa, 0, 0, sa, ca, 0, -3, 2, -25, 1};  // turned and moved
    double folded[16];
    photo_mul(cam, p, folded);
    const PhotoFrustum fr = photo_frustum(folded);
    expect(fr.ok && near(fr.a, p[0], 1e-9) && near(fr.b, p[5], 1e-9) && near(fr.s, 1, 1e-9), "the frustum is read back");
    photo_clip_matrix(folded, none, 5.0, m);
    same = true;
    for (int i = 0; i < 16; i++) same &= near(m[i], i % 5 == 0 ? 1.0 : 0.0, 1e-9);
    expect(same, "folded camera: no change = identity");
    double world[4] = {0.3, -0.7, 1.2, 1}, eye[4], c1[4], c2[4], m1[16], m2[16], r1[4], r2[4];
    photo_apply(world, cam, eye);
    photo_apply(world, folded, c1);
    photo_apply(eye, p, c2);
    photo_clip_matrix(folded, turn, 5.0, m1);
    photo_clip_matrix(p, turn, 5.0, m2);
    photo_apply(c1, m1, r1);
    photo_apply(c2, m2, r2);
    bool equal = true;
    for (int k = 0; k < 4; k++) equal &= near(r1[k], r2[k], 1e-6);
    expect(equal, "folded camera: the free camera acts in the game camera's eye space");

    // A flat (orthographic) projection is not a perspective one.
    const double ortho[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1};
    expect(!photo_is_perspective(ortho), "an orthographic projection is flat");
}

void test_look() {
    std::vector<uint32_t> px(64 * 48, 0xFF8040C0u);
    std::vector<uint32_t> copy = px;
    PhotoLook neutral;
    photo_apply_look(px.data(), 64, 48, neutral);
    expect(px == copy, "the neutral look changes nothing");
    PhotoLook bw;
    bw.tone = 1;
    photo_apply_look(px.data(), 64, 48, bw);
    const uint32_t c = px[100];
    expect(((c >> 16) & 255) == ((c >> 8) & 255) && ((c >> 8) & 255) == (c & 255), "black and white is grey");
    expect((c >> 24) == 0xFF, "alpha is kept");
    std::vector<uint32_t> white(64 * 48, 0xFFFFFFFFu);
    PhotoLook vig;
    vig.vignette = 1;
    photo_apply_look(white.data(), 64, 48, vig);
    expect((white[0] & 255) < 100, "the vignette darkens the corners");
    expect((white[24 * 64 + 32] & 255) > 250, "the vignette leaves the centre");
    std::vector<uint32_t> grey(4, 0xFF606060u);
    PhotoLook contrast;
    contrast.contrast = 2;
    photo_apply_look(grey.data(), 2, 2, contrast);
    expect((grey[0] & 255) < 0x60, "more contrast darkens a dark grey");
}

// --- the photo render of the last frame ----------------------------------------------------

void gx_cmd(uint32_t id, uint32_t a0 = 0) { gpu3d_write(0x04000400u + id * 4u, a0); }
void gx_cmd2(uint32_t id, uint32_t a0, uint32_t a1) {
    gpu3d_write(0x04000400u + id * 4u, a0);
    gpu3d_write(0x04000400u + id * 4u, a1);
}
uint32_t pack16(int16_t lo, int16_t hi) { return uint32_t(uint16_t(lo)) | (uint32_t(uint16_t(hi)) << 16); }
int16_t fx16(double v) { return int16_t(std::llround(v * 4096.0)); }

// A red square of side 2 at z = -4, facing the camera, under IE2's projection.
void submit_scene() {
    gx_cmd(0x60, 0xBFFF0000u);  // VIEWPORT 0,0 - 255,191
    gx_cmd(0x10, 0);
    for (int i = 0; i < 16; i++) gpu3d_write(0x04000400u + 0x16u * 4u, uint32_t(kProj[i]));
    gx_cmd(0x10, 1);
    gx_cmd(0x15);
    gx_cmd(0x29, 0x001F00C0u);  // opaque, both faces
    gx_cmd(0x2A, 0);
    gx_cmd(0x20, 0x001Fu);  // red
    gx_cmd(0x40, 1);        // quads
    gx_cmd2(0x23, pack16(fx16(-1), fx16(-1)), pack16(fx16(-4), 0));
    gx_cmd2(0x23, pack16(fx16(1), fx16(-1)), pack16(fx16(-4), 0));
    gx_cmd2(0x23, pack16(fx16(1), fx16(1)), pack16(fx16(-4), 0));
    gx_cmd2(0x23, pack16(fx16(-1), fx16(1)), pack16(fx16(-4), 0));
    gx_cmd(0x41);
    gx_cmd(0x50, 0);  // SWAP_BUFFERS
    gpu3d_frame_start();
}

uint64_t frame_sum(int scale) {
    uint64_t sum = 0;
    for (int y = 0; y < 192 * scale; y++) {
        const uint16_t* row = gpu3d_hi_row_color(uint32_t(y));
        for (int x = 0; x < 256 * scale; x++) sum = sum * 31 + row[x];
    }
    return sum;
}

bool red(uint32_t argb) { return ((argb >> 16) & 255) > 200 && ((argb >> 8) & 255) < 40 && (argb & 255) < 40; }

void test_photo_render() {
    gpu3d_init();
    gpu3d_set_widescreen(0);
    gpu3d_set_scale(2);
    std::memset(memory().io.data(), 0, memory().io.size());
    memory().io[0x354] = 0xFF;
    memory().io[0x355] = 0x7F;

    std::vector<uint32_t> out;
    int w = 0, h = 0;
    PhotoView view;
    submit_scene();
    expect(gpu3d_photo_polygons() == 0, "nothing kept while not armed");
    expect(!gpu3d_photo_render(view, 2, out, w, h), "no photo while not armed");

    gpu3d_photo_arm(true);
    const uint64_t gen = gpu3d_photo_generation();
    submit_scene();
    expect(gpu3d_photo_generation() == gen + 1, "one frame kept");
    expect(gpu3d_photo_polygons() == 1, "the square is kept");
    const uint64_t before = frame_sum(2);

    // 4x the current 3D resolution (x2): x8.
    expect(gpu3d_photo_render(view, 8, out, w, h), "the photo renders");
    expect(w == 256 * 8 && h == 192 * 8 && out.size() == size_t(w) * size_t(h), "the photo is 4x the 3D resolution");
    expect(red(out[size_t(h / 2) * size_t(w) + size_t(w / 2)]), "the square is in the middle of the photo");
    expect(!red(out[5]), "the corner is the clear color");
    expect(frame_sum(2) == before, "the game's frame is untouched");
    expect(gpu3d_scale() == 2, "the 3D scale is unchanged");

    // Same as the game at the same size: the middle row matches the game's render at x2.
    std::vector<uint32_t> same;
    int sw = 0, sh = 0;
    gpu3d_photo_render(view, 2, same, sw, sh);
    const uint16_t* row = gpu3d_hi_row_color(192);
    bool match = sw == 512;
    for (int x = 0; x < 512 && match; x++) {
        const uint16_t c = row[x];
        const uint32_t r = c & 31;
        match = ((same[size_t(192) * 512 + size_t(x)] >> 16) & 255) == (r << 3 | r >> 2);
    }
    expect(match, "the game's view at the same scale draws the same picture");

    // A quarter turn: the square is seen edge on, the middle is empty.
    PhotoView side;
    side.yaw = float(kPhotoPi / 2);
    gpu3d_photo_render(side, 2, out, w, h);
    expect(!red(out[size_t(h / 2) * size_t(w) + size_t(w / 2) + 40]), "a quarter turn shows the square edge on");
    // Panned far to the right: the square leaves the picture.
    PhotoView away;
    away.pan_x = 5;
    gpu3d_photo_render(away, 2, out, w, h);
    bool any = false;
    for (uint32_t p : out) any |= red(p);
    expect(!any, "panned away, the square is out of the picture");
    // Zoomed in: the square fills the picture.
    PhotoView close;
    close.zoom = 4;
    gpu3d_photo_render(close, 2, out, w, h);
    expect(red(out[size_t(h / 4) * size_t(w) + size_t(w / 4)]), "zoomed in, the square fills more of the picture");
    expect(frame_sum(2) == before, "the game's frame is still untouched");

    gpu3d_photo_arm(false);
    expect(gpu3d_photo_polygons() == 0, "disarmed, the kept frame is freed");
}

}  // namespace

int main() {
    test_camera_math();
    test_look();
    test_photo_render();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
