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

// One triangle over the middle of the screen, through the geometry engine.
void submit(uint32_t color) {
    auto port = [](uint32_t id, std::initializer_list<uint32_t> args) {
        for (uint32_t a : args) gpu3d_write(0x04000400 + id * 4, a);
    };
    port(0x10, {0}), port(0x15, {0}), port(0x10, {2}), port(0x15, {0});
    port(0x60, {0xBFFF0000});
    port(0x29, {0x001F00C0});
    port(0x2A, {0});
    port(0x40, {0});
    port(0x20, {color});
    port(0x23, {0xF800F800, 0}), port(0x23, {0xF8000800, 0}), port(0x23, {0x08000000, 0});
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
    submit(0x001F);
    frame();
    const std::vector<uint32_t> right = native_copy();  // drawn at the DS's size
    gpu3d_set_scale(2);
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

    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
