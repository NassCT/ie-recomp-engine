// The 3D engine with a graphics card renderer behind it (runtime/src/gpu3d_backend.h), without a
// graphics card: a stand-in backend that notes what it gets. What the game can read must be the
// same as with the processor renderer, whatever the backend does.
//
// Compiled by tools/tests/test_gpu3d_native.py against gpu3d.cpp, gpu2d.cpp and pool.cpp, after
// gpu3d_mt_test.cpp's stubs (its main is left out).
#define main gpu3d_mt_main
#include "gpu3d_mt_test.cpp"
#undef main

#include "gpu3d_backend.h"

namespace {

struct FakeBackend final : Gpu3dBackend {
    int scenes = 0, composed = 0;
    bool refuse_scene = false, refuse_layers = false;
    Gpu3dScene last;
    // The stubs' host_present copies the picture: room for one at x2.
    std::vector<uint32_t> tokens[2] = {std::vector<uint32_t>(512 * 384), std::vector<uint32_t>(512 * 384)};
    bool scene(int, Gpu3dScene&& s) override {
        if (refuse_scene) return false;
        scenes++;
        last = std::move(s);
        return true;
    }
    bool layers(int, int, Gpu3dLayers&&) override {
        if (refuse_layers) return false;
        composed++;
        return true;
    }
    const uint32_t* token(int engine) const override { return tokens[engine].data(); }
    bool draw_back(Gpu3dScene&&, std::vector<uint32_t>&) override { return false; }
};

void io32(uint32_t off, uint32_t v) {
    for (int i = 0; i < 4; i++) memory().io[off + uint32_t(i)] = uint8_t(v >> (8 * i));
}

// One triangle over the middle of the screen, `dx` to the right (4096: half the screen), through the geometry engine.
void submit(uint32_t color, int dx = 0) {
    const auto xy = [dx](int x, uint32_t y) { return y << 16 | uint16_t(x + dx); };
    auto port = [](uint32_t id, std::initializer_list<uint32_t> args) {
        for (uint32_t a : args) gpu3d_write(0x04000400 + id * 4, a);
    };
    port(0x10, {0}), port(0x15, {0}), port(0x10, {2}), port(0x15, {0});
    port(0x60, {0xBFFF0000});
    port(0x29, {0x001F00C0});
    port(0x2A, {0});
    port(0x40, {0});
    port(0x20, {color});
    port(0x23, {xy(-0x800, 0xF800), 0}), port(0x23, {xy(0x800, 0xF800), 0}), port(0x23, {xy(0, 0x0800), 0});
    port(0x41, {0});
    port(0x50, {0});
}

// A square over the middle of the screen, red at two opposite corners and black at the others.
void submit_uneven() {
    auto port = [](uint32_t id, std::initializer_list<uint32_t> args) {
        for (uint32_t a : args) gpu3d_write(0x04000400 + id * 4, a);
    };
    port(0x10, {0}), port(0x15, {0}), port(0x10, {2}), port(0x15, {0});
    port(0x60, {0xBFFF0000});
    port(0x29, {0x001F00C0});
    port(0x2A, {0});
    port(0x40, {1});
    port(0x20, {0x1F}), port(0x23, {0x0800F800, 0});
    port(0x20, {0}), port(0x23, {0xF800F800, 0});
    port(0x20, {0x1F}), port(0x23, {0xF8000800, 0});
    port(0x20, {0}), port(0x23, {0x08000800, 0});
    port(0x41, {0});
    port(0x50, {0});
}

// A white polygon folded inwards, its corners given in order.
void submit_folded(std::initializer_list<uint32_t> corners) {
    auto port = [](uint32_t id, std::initializer_list<uint32_t> args) {
        for (uint32_t a : args) gpu3d_write(0x04000400 + id * 4, a);
    };
    port(0x10, {0}), port(0x15, {0}), port(0x10, {2}), port(0x15, {0});
    port(0x60, {0xBFFF0000});
    port(0x29, {0x001F00C0});
    port(0x2A, {0});
    port(0x40, {1});
    port(0x20, {0x7FFF});
    for (uint32_t corner : corners) port(0x23, {corner, 0});
    port(0x41, {0});
    port(0x50, {0});
}

// A black square whose texture is solid on its left half and lets some light through on its right half, then a red one
// farther away, half transparent.
void submit_solid_texels() {
    auto port = [](uint32_t id, std::initializer_list<uint32_t> args) {
        for (uint32_t a : args) gpu3d_write(0x04000400 + id * 4, a);
    };
    auto& vram = memory().vram;
    for (uint32_t i = 0; i < 64; i++) vram[i] = i % 8 < 4 ? 0xE0 : 0x80;  // 8x8, A3I5
    port(0x10, {0}), port(0x15, {0}), port(0x10, {2}), port(0x15, {0});
    port(0x60, {0xBFFF0000});
    const uint32_t corners[4] = {0x0800F800, 0xF800F800, 0xF8000800, 0x08000800};
    const uint32_t texels[4] = {0, 0x00800000, 0x00800080, 0x00000080};
    port(0x2B, {0});
    port(0x29, {0x011F00C0}), port(0x2A, {1u << 26}), port(0x40, {1}), port(0x20, {0});
    for (int i = 0; i < 4; i++) port(0x22, {texels[i]}), port(0x23, {corners[i], 0});
    port(0x41, {0});
    port(0x29, {0x021000C0}), port(0x2A, {0}), port(0x40, {1}), port(0x20, {0x1F});
    for (uint32_t corner : corners) port(0x23, {corner, 0x0800});
    port(0x41, {0});
    port(0x50, {0});
}

std::vector<uint32_t> native_copy() {
    std::vector<uint32_t> out;
    for (uint32_t y = 0; y < 192; y++) {
        const uint16_t* c = gpu3d_line_color(y);
        const uint8_t* a = gpu3d_line_alpha(y);
        for (int x = 0; x < 256; x++) out.push_back(uint32_t(c[x]) | uint32_t(a[x]) << 16);
    }
    return out;
}

void frame() {
    gpu3d_frame_start();
    for (uint32_t y = 0; y < 192; y++) gpu_render_line(y);
    gpu_vblank();
}

}  // namespace

int main() {
    memory().io.assign(std::max<size_t>(memory().io.size(), 0x2000), 0);
    io32(0x60, 0x18);                 // DISP3DCNT: blending, anti-aliasing
    io32(0x350, 0x3F000000);          // clear: transparent
    io32(0x354, 0x7FFF);
    io32(0x304, 0x8003 | 0x200);      // POWCNT1: both engines, A on top
    io32(0x000, 0x00010108);          // DISPCNT A: BG0, 3D
    gpu_init();
    gpu3d_init();
    // At the DS's own size a corner goes to the whole pixel before it (32 units each), as on the DS.
    submit(0x001F);
    frame();
    const std::vector<uint32_t> ds = native_copy();
    submit(0x001F, 24);
    frame();
    expect(native_copy() == ds, "three quarters of a pixel to the right: drawn at the same place");
    submit(0x001F, 32);
    frame();
    expect(native_copy() != ds, "a whole pixel: one further");
    const auto drawn = [&ds](int x, int y) { return ds[size_t(y) * 256 + size_t(x)] >> 16 != 0; };
    expect(drawn(128, 143) && !drawn(128, 144) && drawn(191, 143) && !drawn(192, 143), "the last row and column stay out");

    // Each row goes from the left side to the right one: a fan of triangles would be all red along its diagonal.
    submit_uneven();
    frame();
    const std::vector<uint32_t> square = native_copy();
    int left_out = 0, off = 0;
    for (int y = 48; y < 144; y++) {
        for (int x = 64; x < 192; x++) {
            const uint32_t v = square[size_t(y) * 256 + size_t(x)];
            const double down = (y - 48) / 96.0, right = (x - 64) / 128.0;
            const double red = 31 * ((1 - right) * (1 - down) + right * down);
            left_out += v >> 16 == 0;
            off += std::abs(int(v & 31) - int(red + 0.5)) > 1;
        }
    }
    expect(left_out == 0 && off == 0, "a square lit unevenly is filled row by row, without a gap");

    // A polygon folded inwards keeps its notch: a fan of triangles would fill it.
    submit_folded({0x0800F800, 0x0000FC00, 0xF800F800, 0x00000800});  // an arrowhead pointing right
    frame();
    const std::vector<uint32_t> folded = native_copy();
    auto in_folded = [&](int x, int y) { return folded[size_t(y) * 256 + size_t(x)] >> 16 != 0; };
    expect(!in_folded(70, 95) && !in_folded(90, 95), "the notch stays empty");
    expect(in_folded(100, 95) && in_folded(180, 95) && in_folded(70, 54) && in_folded(70, 136), "the rest is drawn");
    // Its level side halfway down has an outline (edge marking) like the others.
    io32(0x60, 0x38);
    io32(0x330, 0x03E0);
    submit_folded({0x0800F800, 0x00000800, 0x00000000, 0xF800F800});
    frame();
    const std::vector<uint32_t> step = native_copy();
    auto color = [&](int x, int y) { return step[size_t(y) * 256 + size_t(x)] & 0x7FFF; };
    expect(color(160, 95) == 0x03E0 && color(100, 95) == 0x7FFF, "a level side in the middle is outlined");
    io32(0x60, 0x18);

    // Solid texels hide what lies behind, even when the texture has others that do not.
    setup_test_vram();
    io32(0x60, 0x19);
    submit_solid_texels();
    frame();
    const std::vector<uint32_t> texels = native_copy();
    auto red = [&](int x, int y) { return texels[size_t(y) * 256 + size_t(x)] & 31; };
    expect(texels[96 * 256 + 80] >> 16 == 31 && red(80, 96) == 0, "nothing shows over a solid texel from behind");
    expect(red(176, 96) > 8, "it does over a texel that is not solid");
    io32(0x60, 0x18);

    gpu3d_set_scale(2);
    g_test_ff = true;  // drawn at the DS's size, where the picture at x2 has it
    submit(0x001F);
    frame();
    const std::vector<uint32_t> right = native_copy();
    g_test_ff = false;
    submit(0x001F);
    frame();
    const std::vector<uint32_t> right_x2 = native_copy();  // sampled from the picture at x2
    expect(std::count_if(right.begin(), right.end(), [](uint32_t v) { return v >> 16; }) > 1000, "the triangle is drawn");

    FakeBackend backend;
    gpu3d_set_backend(&backend);
    expect(backend.scenes == 1 && !backend.last.pixels.empty(), "a backend chosen while playing gets the frame on screen");
    submit(0x001F);
    const uint64_t drawn_before = gpu3d_native_renders();
    frame();
    expect(backend.scenes == 2 && backend.last.tris == 1 && backend.last.width == 512, "the frame goes to the backend");
    expect(backend.composed == 1 && g_presented.top_scale == 2, "so does the picture");
    expect(gpu3d_native_renders() == drawn_before, "nothing is drawn by the processor when the game does not read the 3D");
    expect(native_copy() == right, "the 3D the game can read is the processor's");
    expect(gpu3d_native_renders() == drawn_before + 1, "it is drawn once");

    // A display capture armed for the frame gets it at its start.
    submit(0x001F);
    io32(0x64, 0x80000000u | 3u << 20);
    gpu3d_frame_start();
    expect(gpu3d_native_renders() == drawn_before + 2, "a display capture has the 3D drawn at the frame's start");
    io32(0x64, 0);

    // Savestates: the same bytes of the native copy, and a frame that loads without the backend.
    std::vector<uint8_t> file;
    StateIo save(file, false);
    gpu3d_state(save);
    gpu3d_set_backend(nullptr);
    StateIo load(file, true);
    gpu3d_state(load);
    expect(load.ok() && gpu3d_scale() == 1 && native_copy() == right, "a savestate made with the backend loads without it");

    // The pause menu goes from the processor to the backend and draws the frame again (the Display page's preview); a
    // savestate made from there has its picture all the same, and what the game can read does not change.
    gpu3d_set_scale(2);
    for (int i = 0; i < 2; i++) {  // both of the processor's pictures at x2: nothing older to find
        submit(0x001F);
        frame();
    }
    const std::vector<uint32_t> before_menu = native_copy();
    gpu3d_set_backend(&backend);
    expect(gpu3d_draw_again(), "the frame on screen is drawn again by the backend");
    std::vector<uint8_t> from_menu;
    StateIo save_menu(from_menu, false);
    gpu3d_state(save_menu);
    expect(native_copy() == before_menu, "drawn again, the 3D the game can read stays");
    gpu3d_set_backend(nullptr);
    StateIo load_menu(from_menu, true);
    gpu3d_state(load_menu);
    expect(load_menu.ok() && gpu3d_hi_row_alpha(100)[128] == 31, "a savestate made then has the picture");

    // The backend stops: the processor draws the frame on screen, then the next ones.
    gpu3d_set_backend(&backend);
    submit(0x001F);
    backend.refuse_layers = true;
    frame();
    expect(gpu3d_backend() == nullptr, "a refused picture brings the processor back");
    expect(native_copy() == right_x2 && gpu3d_scale() == 2 && gpu3d_hi_row_alpha(200)[256] == 31, "with the frame on screen");
    gpu3d_set_backend(&backend);
    backend.refuse_scene = true;
    submit(0x001F);
    frame();
    expect(gpu3d_backend() == nullptr && native_copy() == right_x2, "a refused 3D frame too");

    // Pictures in between (smooth 3D). The backend stops at one of them while the 3D changes size (the
    // automatic resolution): the DS's own small picture must not go out as one at x2.
    gpu3d_set_interpolate(true);
    backend.refuse_layers = backend.refuse_scene = false;
    gpu3d_set_backend(&backend);
    submit(0x001F);
    frame();
    static FakeBackend* card = &backend;
    static const uint32_t *with[2] = {}, *without[2] = {};
    g_while_presenting = [] {
        gpu_between_pictures(with[0], with[1]);
        gpu3d_set_scale(3);
        card->refuse_layers = true;
        gpu_between_pictures(without[0], without[1]);
    };
    submit(0x001F);
    frame();
    g_while_presenting = nullptr;
    expect(with[0] == backend.token(0) && !with[1], "a picture in between comes from the backend");
    expect(gpu3d_backend() == nullptr && !without[0] && !without[1], "refused at another size, the one on screen stays");

    // The same refusal at the frame's own picture, smooth 3D or not: it goes out at the DS's size.
    gpu3d_set_interpolate(false);
    gpu3d_set_scale(2);
    backend.refuse_layers = false;
    submit(0x001F);
    frame();
    gpu3d_set_backend(&backend);
    submit(0x001F);
    gpu3d_frame_start();
    for (uint32_t y = 0; y < 192; y++) gpu_render_line(y);
    gpu3d_set_scale(3);
    backend.refuse_layers = true;
    gpu_vblank();
    expect(gpu3d_backend() == nullptr && g_presented.top_scale == 1 && g_presented.top_margin == 0,
           "a frame's picture refused at another size goes out at the DS's");

    // The backend refuses the 3D of a picture in between: the frame on screen was its own, at x2, and the
    // processor's last one is smaller. It draws the frame again before anything reads it.
    gpu3d_set_scale(1);
    submit(0x001F);
    frame();
    backend.refuse_layers = backend.refuse_scene = false;
    gpu3d_set_backend(&backend);
    gpu3d_set_scale(2);
    gpu3d_set_interpolate(true);
    gpu3d_set_between_step(0.5, 0, 0);
    for (int dx : {0, 128}) {
        submit(0x001F, dx);
        frame(), frame();  // shown for two DS frames, as the games do
    }
    static bool between = true;
    static int solid = 0;
    static uint32_t middle = 0;
    submit(0x001F, 256);
    static bool before = false;
    g_while_presenting = [] {
        before = gpu3d_between_shown() == 0.25 && gpu3d_backend() == card;
        card->refuse_scene = true;
        between = gpu3d_show_between(0.5);
        const uint8_t* row = gpu3d_hi_row_alpha(200);
        solid = int(std::count(row + 220, row + 300, uint8_t(31)));
        const uint32_t *top = nullptr, *bottom = nullptr;
        gpu_between_pictures(top, bottom);
        middle = top ? top[200 * 512 + 256] & 0xFFFFFF : 0;
    };
    frame();
    g_while_presenting = nullptr;
    gpu3d_set_between_step(1, 0, 0);
    expect(before, "a picture in between is on screen, the backend's");
    expect(gpu3d_backend() == nullptr && !between && solid == 80, "a refused 3D in between: the frame on screen is drawn again");
    expect(middle != 0, "and its picture has the 3D");

    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
