// Draws frames kept by NTR_FRAME_DUMP (runtime/src/frame_dump.h) with the processor renderer and
// with the graphics card's, and compares them pixel by pixel.
//
//   gpu3d_compare [--scale N] [--samples N] [--smooth] [--letters] [--out DIR] [--bench N] [--random N]
//                 [--processor] [--smooth-models] [--clean-textures] [--soft-corners] FILE...
//
// For each frame: the pixels of the 3D picture (colour, alpha, sprite mark) and of the finished
// screens that differ. A differing 3D pixel is explained by its cause: the triangle walk is done
// again on the processor for that pixel and the decision closest to a tie is named (which side of
// an edge, which texel, which depth, which colour step). --out writes, for each frame, the
// processor's picture, the graphics card's and their difference (differing pixels in red).
// --letters: made-up HD letters in the textures too (the 2D always has some).
// --processor: no graphics card; each frame is drawn by the processor alone, and written by --out.
// --smooth-models, --clean-textures, --soft-corners: with the effects of docs/graphics/SMOOTH-3D.md (the frame has
// to be kept with NTR_SMOOTH_MODELS=1 for the first and the last).
// --bench: time per frame of both, N times over. --random: N made-up frames that go through every
// register, polygon mode, depth mode, filter and size (no game data needed); with --soft-corners, a color step of
// difference is allowed there.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <time.h>

#include "art2d.h"
#include "frame_dump.h"
#include "gpu3d_native.h"
#include "runtime.h"

namespace ntr {

// --- What gpu3d.cpp and gpu2d.cpp need of the engine --------------------------------------------

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void raise_irq(uint32_t) {}
void log_printf(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
}
std::filesystem::path fs_path(const std::string& utf8) { return std::filesystem::path(utf8); }

Memory& memory() {
    static Memory m;
    return m;
}

VramView g_views[int(VramArea::Count)];
const VramView& vram_view(VramArea area) { return g_views[int(area)]; }
uint8_t* vram_lcdc_bank(int) { return nullptr; }

double field_zoom_shown() { return 1.0; }  // a captured frame has no live field camera
bool mods_have_hd_textures() { return false; }
bool mods_hd_texture_exists(const std::string&) { return false; }
bool mods_hd_texture(const std::string&, std::vector<uint8_t>&) { return false; }
bool g_letters = false;  // --letters
bool text_hd_drawing() { return g_letters; }
bool text_hd_window() { return false; }
bool text_hd_traces() { return false; }
bool text_hd_followed(uint32_t tag) { return text_hd_value(tag, 0.5f, 0.5f) >= 0; }
bool text_window_glyph(const TextGlyph&, WindowGlyph&) { return false; }
bool text_hd_debug() { return false; }
// Stand-in HD letters (the font is a mod's). With --letters, half of the 16-colour texels are
// pieces of one: four colours in a row are a letter's four values. Each of the 8x8 parts of a
// pixel, found from its place in the letter as the real ones are, has any value, or none.
uint32_t text_tag(const uint8_t* host, int nibble) {
    if (!host) return 0;
    const uintptr_t at = uintptr_t(host);
    const uint32_t index = (*host >> (nibble * 4)) & 15;
    if ((at >> 4) & 1) return 0;
    return ((index >> 2) + 1) << 16 | uint32_t((at >> 5) & 0xFF) << 8 | uint32_t((at * 2 + uint32_t(nibble)) & 0x3F) | (index & 3) << 6;
}
const TextGlyph* text_glyph(uint32_t tag) {
    static TextGlyph glyphs[4];
    TextGlyph& g = glyphs[((tag >> 16) - 1) & 3];
    for (uint32_t v = 0; v < 4; v++) g.colors[v] = uint8_t((((tag >> 16) - 1) & 3) * 4 + v);
    return &g;
}
int text_glyph_value(const TextGlyph&, uint32_t tag) { return int(tag >> 6 & 3); }
int text_hd_value(uint32_t tag, float fx, float fy) {
    const int col = int(tag & 0x3F), row = int((tag >> 8) & 0xFF);
    const int x = std::min(int((float(col) + fx) * 8), col * 8 + 7), y = std::min(int((float(row) + fy) * 8), row * 8 + 7);
    if (x % 8 == 4 && y % 8 == 4) return 1;  // the middle: asked for whether there is a letter
    const uint32_t mix = ((tag >> 16) * 31 ^ uint32_t(x) * 7919 ^ uint32_t(y) * 104729) * 0x9E3779B1u;
    return int(mix >> 29) - 1 > 3 ? -1 : int(mix >> 29) - 1;
}
uint32_t text_hd_names_font(int) { return 0; }
bool text_hd_name_size(size_t) { return false; }
uint64_t text_hd_name_key(const uint8_t*, size_t) { return 0; }
bool text_hd_name_picture(uint64_t, uint32_t, const uint8_t*, int, int, int, std::vector<uint8_t>&) { return false; }
bool host_fast_forward() { return false; }
bool host_fast_forward_shows() { return false; }
bool host_light_frame() { return false; }
double host_frame_load() { return 0; }

struct Shown {
    const uint32_t* pixels = nullptr;
    int scale = 1, margin = 0;
} g_shown[2];

void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                  int bottom_margin) {
    g_shown[0] = {top, top_scale, top_margin};
    g_shown[1] = {bottom, bottom_scale, bottom_margin};
}

}  // namespace ntr

namespace {

using namespace ntr;

struct File {
    std::vector<uint8_t> data;
    bool mapped = false;
    std::vector<uint8_t> textures, palettes;
};

void map_view(VramArea area, std::vector<uint8_t>& bytes) {
    static uint64_t generation = 0;
    VramView& v = g_views[int(area)];
    v = {};
    v.size = uint32_t(bytes.size());
    v.generation = ++generation;
    for (uint32_t i = 0; i * 0x4000 < v.size && i < 32; i++) {
        v.granule[i] = bytes.data() + i * 0x4000;
        v.granule_gen[i] = v.generation;
    }
}

double now_ms() { return double(SDL_GetTicksNS()) / 1e6; }

// Processor time so far, of this thread or of all.
double cpu_ms(bool all) {
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec t;
    clock_gettime(all ? CLOCK_PROCESS_CPUTIME_ID : CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
#else
    return double(std::clock()) * 1e3 / CLOCKS_PER_SEC + (all ? 0 : 0);
#endif
}

struct Cost {
    double wall = 0, all = 0, thread = 0;
};

// Puts the engine where it was when the frame was drawn, then draws it (`cost`: what that took).
bool draw(File& f, Cost* cost = nullptr) {
    StateIo file(f.data, true);
    uint32_t magic = 0;
    file.value(magic);
    if (magic != kFrameFileMagic) return false;
    std::vector<uint8_t> part;
    file.vector(part);
    StateIo three_d(part, true);
    frame_memory(three_d, f.textures, f.palettes);
    if (!f.mapped) {  // once: the textures decoded stay in the cache, as in the game
        map_view(VramArea::Texture, f.textures);
        map_view(VramArea::TexPalette, f.palettes);
        gpu3d_invalidate_textures();
        f.mapped = true;
    }
    memory().io[0x67] &= 0x7F;  // no display capture: the picture alone is compared
    gpu3d_frame_inputs(three_d);
    gpu2d_frame_inputs(file);
    if (!three_d.ok() || !file.ok()) return false;
    const Cost since = {now_ms(), cpu_ms(true), cpu_ms(false)};
    gpu3d_frame_start();
    gpu_vblank();
    if (cost) {
        cost->wall += now_ms() - since.wall;
        cost->all += cpu_ms(true) - since.all;
        cost->thread += cpu_ms(false) - since.thread;
    }
    return true;
}

struct Picture {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};

Picture take(Gpu3dNative* gpu, int which) {
    const Shown& s = g_shown[which];
    Picture p;
    p.width = (kScreenWidth + 2 * s.margin) * s.scale;
    p.height = kScreenHeight * s.scale;
    for (int engine = 0; gpu && engine < 2; engine++) {
        if (s.pixels != gpu->token(engine)) continue;
        if (const auto* back = gpu->download(engine)) p.pixels = *back;
        return p;
    }
    p.pixels.assign(s.pixels, s.pixels + size_t(p.width) * p.height);
    return p;
}

void write_bmp(const std::string& path, const Picture& p, const Picture* other = nullptr) {
    SDL_Surface* s = SDL_CreateSurface(p.width, p.height, SDL_PIXELFORMAT_XRGB8888);
    if (!s) return;
    for (int y = 0; y < p.height; y++) {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels) + size_t(y) * size_t(s->pitch));
        for (int x = 0; x < p.width; x++) {
            const size_t at = size_t(y) * size_t(p.width) + size_t(x);
            row[x] = p.pixels[at];
            if (other) row[x] = p.pixels[at] == other->pixels[at] ? (p.pixels[at] >> 2) & 0x3F3F3F : 0xFF0000;
        }
    }
    SDL_SavePNG(s, path.c_str());
    SDL_DestroySurface(s);
}

void start_engine(int scale, bool smooth) {
    memory().io.resize(std::max<size_t>(memory().io.size(), 0x2000));
    memory().palette.resize(std::max<size_t>(memory().palette.size(), 0x800));
    gpu3d_set_scale(scale);
    g_big_at_native = true;
    gpu3d_set_smooth_textures(smooth);
    gpu_init();
    gpu3d_init();
}

File read_file(const std::string& path) {
    File f;
    std::ifstream in(path, std::ios::binary);
    f.data.assign(std::istreambuf_iterator<char>(in), {});
    return f;
}

int draw_on_processor(const std::vector<std::string>& files, int scale, int samples, int bench, bool smooth, const std::string& out) {
    start_engine(scale, smooth);
    gpu3d_set_supersampling(samples);
    if (!out.empty()) std::filesystem::create_directories(out);
    for (const std::string& path : files) {
        File f = read_file(path);
        Cost first, cost;
        if (!draw(f, &first)) return std::fprintf(stderr, "%s: not a frame file\n", path.c_str()), 2;
        const std::string name = std::filesystem::path(path).stem().string();
        for (int which = 0; which < 2 && !out.empty(); which++) write_bmp(out + "/" + name + (which ? "-bottom.png" : "-top.png"), take(nullptr, which));
        for (int i = 0; i < bench; i++) draw(f, &cost);
        std::printf("%-28s first %7.2f ms", name.c_str(), first.wall);
        if (bench) std::printf(", then %7.2f ms, %7.2f ms of processor time", cost.wall / bench, cost.all / bench);
        std::printf("\n");
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    int scale = 1, samples = 1, bench = 0, random_frames = 0;
    double random_worst = 0, random_sum = 0;
    bool smooth = false, processor = false;
    std::string out;
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto number = [&] { return i + 1 < argc ? std::atoi(argv[++i]) : 1; };
        if (a == "--scale") scale = number();
        else if (a == "--samples") samples = number();
        else if (a == "--bench") bench = number();
        else if (a == "--random") random_frames = number();
        else if (a == "--smooth") smooth = true;
        else if (a == "--processor") processor = true;
        else if (a == "--smooth-models") gpu3d_set_smooth_models(true);
        else if (a == "--soft-corners") gpu3d_set_soft_corners(true);
        else if (a == "--clean-textures") gpu3d_set_clean_textures(true, true);
        else if (a == "--letters") g_letters = true;
        else if (a == "--out" && i + 1 < argc) out = argv[++i];
        else files.push_back(a);
    }
    if (processor) return draw_on_processor(files, scale, samples, bench, smooth, out);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) return std::fprintf(stderr, "SDL: %s\n", SDL_GetError()), 2;
    SDL_GPUDevice* device = SDL_CreateGPUDevice(
        SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL, std::getenv("GPU_DEBUG") != nullptr, nullptr);
    if (!device) return std::fprintf(stderr, "no GPU device: %s\n", SDL_GetError()), 2;
    const SDL_PropertiesID props = SDL_GetGPUDeviceProperties(device);
    std::printf("device: %s, %s\n", SDL_GetGPUDeviceDriver(device),
                SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown"));
    start_engine(scale, smooth);
    std::string why;
    std::unique_ptr<Gpu3dNative> gpu = Gpu3dNative::create(device, why);
    if (!gpu) return std::fprintf(stderr, "renderer: %s\n", why.c_str()), 2;
    std::printf("made-up frame: %.4f %% of the pixels differ\n", gpu3d_check_backend(*gpu) * 100);

    for (int i = 1; i <= random_frames; i++) {
        const double differ = gpu3d_check_backend(*gpu, uint32_t(i));
        if (differ > 0) std::printf("random frame %d: %.4f %% differ\n", i, differ * 100);
        random_worst = std::max(random_worst, differ);
        random_sum += differ;
    }
    if (random_frames) std::printf("%d random frames: worst %.4f %%, mean %.5f %%\n", random_frames, random_worst * 100, random_sum * 100 / random_frames);
    size_t total = 0, total_wrong = 0;
    for (const std::string& path : files) {
        File f = read_file(path);
        gpu3d_set_supersampling(samples);
        auto run = [&](bool on_card) { gpu3d_set_backend(on_card ? gpu.get() : nullptr); return draw(f); };
        if (!run(false)) return std::fprintf(stderr, "%s: not a frame file\n", path.c_str()), 2;
        const Picture cpu[2] = {take(nullptr, 0), take(nullptr, 1)};
        if (bench) {
            // The game's thread pays `thread` with the graphics card; without it, all the threads
            // of the rasterizer (`all`) work, and the game's waits for them (`wall`).
            Cost soft, card;
            for (int i = 0; i < bench; i++) draw(f, &soft);
            run(true);
            gpu->set_timing(true);
            uint64_t card_ns = 0;
            for (int i = 0; i < bench; i++) {
                draw(f, &card);
                const double since = cpu_ms(false);
                const uint64_t before = gpu->stats().gpu_ns;
                for (int which = 0; which < 2; which++) {
                    int w, h;
                    for (int e = 0; e < 2; e++) {
                        if (g_shown[which].pixels == gpu->token(e)) gpu->picture(e, w, h);
                    }
                }
                card.thread += cpu_ms(false) - since;
                card_ns += gpu->stats().gpu_ns - before;
            }
            gpu->set_timing(false);
            std::printf("%-28s x%d%s: processor renderer %7.2f ms, %7.2f ms of processor time | graphics card: %6.2f ms of processor time, %7.2f ms of its own\n",
                        std::filesystem::path(path).stem().string().c_str(), scale, samples > 1 ? (" ss" + std::to_string(samples)).c_str() : "",
                        soft.wall / bench, soft.all / bench, card.thread / bench, double(card_ns) / 1e6 / bench);
            continue;
        }
        if (!run(true)) return 2;
        if (!gpu3d_backend()) return std::fprintf(stderr, "%s: the renderer stopped\n", path.c_str()), 2;
        const Picture card[2] = {take(gpu.get(), 0), take(gpu.get(), 1)};
        const std::string name = std::filesystem::path(path).stem().string();
        std::printf("%-28s", name.c_str());
        for (int which = 0; which < 2; which++) {
            const Picture &a = cpu[which], &b = card[which];
            size_t wrong = 0;
            int worst = 0;
            if (a.width == b.width && a.pixels.size() == b.pixels.size()) {
                for (size_t i = 0; i < a.pixels.size(); i++) {
                    if (a.pixels[i] == b.pixels[i]) continue;
                    wrong++;
                    for (int s = 0; s < 32; s += 8) worst = std::max(worst, std::abs(int(a.pixels[i] >> s & 255) - int(b.pixels[i] >> s & 255)));
                }
                total += a.pixels.size(), total_wrong += wrong;
                std::printf(" %s %dx%d: %zu differ (worst %d)", which ? "bottom" : "top", a.width, a.height, wrong, worst);
                if (!out.empty()) {
                    std::filesystem::create_directories(out);
                    const std::string base = out + "/" + name + (which ? "-bottom" : "-top");
                    write_bmp(base + "-cpu.png", a);
                    write_bmp(base + "-gpu.png", b);
                    if (wrong) write_bmp(base + "-diff.png", a, &b);
                }
            } else {
                std::printf(" %s: %dx%d against %dx%d", which ? "bottom" : "top", a.width, a.height, b.width, b.height);
                total_wrong++;
            }
        }
        std::printf("\n");
    }
    if (!bench && total) std::printf("all: %zu of %zu pixels differ (%.6f %%)\n", total_wrong, total, 100.0 * double(total_wrong) / double(total));
    gpu3d_set_backend(nullptr);
    gpu.reset();
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    return total_wrong || random_worst > 0 ? 1 : 0;
}
