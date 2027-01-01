#include "host_native3d.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string_view>
#include <utility>

#include <SDL3/SDL.h>

#include "frame_dump.h"
#include "gpu3d_backend.h"
#include "gpu3d_native.h"
#include "native3d_watch.h"
#include "ntr/common.h"
#include "runtime.h"
#include "test_3d_message.h"

#ifndef NTR_ENGINE_VERSION  // given by the build; a check of one file alone has none
#define NTR_ENGINE_VERSION "0.0.0"
#endif

namespace ntr::native3d {

namespace {

// Pixels of the made-up frame (gpu3d_check_backend) that may differ from the processor's: a few
// texels fall on the other side of a boundary when a driver divides less precisely.
constexpr double kMaxCheckDifference = 0.01;

constexpr int kComparedFrames = 4;  // drawn by the processor to know which of the two is faster

struct State {
    std::unique_ptr<Gpu3dNative> renderer;
    SDL_Renderer* window = nullptr;
    SDL_GPUDevice* own_device = nullptr;  // headless
    bool forced = false;                  // NTR_RENDERER: never judged too slow
    bool tried = false;
    std::string refusal;
    struct Wrap {
        SDL_Texture* texture = nullptr;
        uint64_t generation = 0;
        int width = 0, height = 0;
    } wraps[2];
    uint64_t judged_ns = 0;
    SlowWatch slow;
    int samples = 1, most_samples = 4;  // asked for, and what the card keeps up with
    int lowered_scale = 0;              // the 3D resolution most_samples was lowered at
    std::string start_file;             // StartRecord; empty: none is kept
    bool start_open = false;            // written, this start not proved good yet
    uint64_t start_drawn = 0, start_shown = 0;
};
State g;

void forget_starts();

void refuse(const std::string& why) {
    if (g.start_open) forget_starts();  // the game noticed by itself and goes on
    g.refusal = why;
    NTR_LOG("[3d] renderer = gpu: %s; the processor draws the 3D\n", why.c_str());
}

SDL_GPUDevice* device() {
    if (g.window) return SDL_GetGPURendererDevice(g.window);
    if (!g.own_device && (SDL_WasInit(SDL_INIT_VIDEO) || SDL_InitSubSystem(SDL_INIT_VIDEO))) {
        g.own_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL,
                                           false, nullptr);
    }
    return g.own_device;
}

void compare(int engine, const std::vector<uint32_t>& right);
void finish_test();

int failed_starts() {
    if (g.start_file.empty()) return 0;
    std::ifstream in(fs_path(g.start_file), std::ios::binary);
    std::string text;
    std::getline(in, text);
    return StartRecord::failed(text, NTR_ENGINE_VERSION);
}

void forget_starts() {
    g.start_open = false;
    if (g.start_file.empty()) return;
    std::error_code ignored;
    std::filesystem::remove(fs_path(g.start_file), ignored);
}

void start() {
    g.tried = true;
    g.refusal.clear();
    std::string why;
    if (!g.forced && !g.start_file.empty() && !g.start_open) {
        const int failed = failed_starts();
        if (failed >= StartRecord::kMostFailed) return refuse("the game stopped at its last starts with it");
        std::ofstream(fs_path(g.start_file), std::ios::binary) << StartRecord::write(NTR_ENGINE_VERSION, failed + 1);
        g.start_open = true;
    }
    if (!g.renderer) g.renderer = Gpu3dNative::create(device(), why);
    if (!g.renderer) return refuse(why);
    g.start_drawn = g.renderer->stats().drawn;
    g.start_shown = 0;
    const double differ = gpu3d_check_backend(*g.renderer);
    if (differ > kMaxCheckDifference) {
        g.renderer.reset();
        return refuse("this driver does not draw the test frame right (" + std::to_string(differ * 100) + " % differs)");
    }
    if (const char* every = std::getenv("NTR_GPU_COMPARE"); every && std::atoi(every) > 0) {
        g_gpu3d_compare_every = std::atoi(every);
        g_gpu3d_compare = compare;
    }
    gpu3d_set_backend(g.renderer.get());
    if (!gpu3d_backend()) return refuse("it did not take the first frame");
    const char* name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device()), SDL_PROP_GPU_DEVICE_NAME_STRING, "");
    NTR_LOG("[3d] the graphics card draws the 3D (%s%s%s), test frame: %.3f %% differs\n", SDL_GetGPUDeviceDriver(device()),
            *name ? ", " : "", name, differ * 100);
}

// NTR_GPU_COMPARE=<n>: the pictures of one 3D frame in n against the processor's; the log says how many pixels differ,
// and the frames that do are kept when NTR_FRAME_DUMP names a folder.
void compare(int engine, const std::vector<uint32_t>& right) {
    static uint64_t frames = 0, wrong_frames = 0, wrong_pixels = 0, all_pixels = 0;
    const std::vector<uint32_t>* drawn = g.renderer ? g.renderer->download(engine) : nullptr;
    if (!drawn) return;
    size_t wrong = drawn->size() == right.size() ? 0 : right.size(), first = 0;
    for (size_t i = 0; !wrong && i < right.size(); i++) {
        if ((*drawn)[i] == right[i]) continue;
        first = i;
        for (; i < right.size(); i++) wrong += (*drawn)[i] != right[i];
    }
    frames++;
    all_pixels += right.size();
    if (wrong) {
        wrong_pixels += wrong;
        if (wrong_frames++ < 20) {
            NTR_LOG("[3d] compare: %zu of %zu pixels differ on screen %c, picture %llu; pixel %zu is %08x, %08x by the processor\n",
                    wrong, right.size(), 'A' + engine, (unsigned long long)frames, first,
                    first < drawn->size() ? (*drawn)[first] : 0, right[first]);
            frame_dump_request("differs-");
        }
    }
    if (frames % 600 == 0 || wrong_frames == 1) {
        NTR_LOG("[3d] compare: %llu pictures, %llu with differences, %llu of %llu pixels in all; the processor drew %llu "
                "at native size for the game\n",
                (unsigned long long)frames, (unsigned long long)wrong_frames, (unsigned long long)wrong_pixels,
                (unsigned long long)all_pixels, (unsigned long long)gpu3d_native_renders());
    }
}

}  // namespace

void configure(SDL_Renderer* window, const std::string& renderer, const std::string& samples) {
    if (test_running()) finish_test();  // the settings changed: it ends here
    g.window = window;
    const char* env = std::getenv("NTR_RENDERER");
    g.forced = env && *env;
    const std::string wanted = g.forced ? env : window ? renderer : "software";
    const char* env_samples = std::getenv("NTR_SUPERSAMPLING");
    const int n = std::atoi(env_samples && *env_samples ? env_samples : samples.c_str());  // "off": 0
    if (n != g.samples || SDL_strcasecmp(wanted.c_str(), "gpu") != 0) g.most_samples = 4;  // chosen again: it is tried again
    g.samples = n;
    gpu3d_set_supersampling(std::min(n, g.most_samples));
    if (SDL_strcasecmp(wanted.c_str(), "gpu") == 0) {
        if (!g.tried) start();
    } else {
        if (active()) NTR_LOG("[3d] the processor draws the 3D\n");
        gpu3d_set_backend(nullptr);
        g.tried = false;  // chosen again, it is tried again
        g.refusal.clear();
        g.slow.reset();
        if (window) forget_starts();
    }
}

bool active() { return g.renderer && gpu3d_backend() == g.renderer.get(); }

const char* refusal() { return g.refusal.c_str(); }

uint64_t frame_ns() { return active() ? g.renderer->frame_ns() : 0; }

void measure_next() {
    if (active()) g.renderer->measure_next();
}

void tick() {
    if (g.renderer && !active() && g.tried && g.refusal.empty()) refuse("the graphics card stopped answering");
    if (!active() || g.forced || test_running()) return;
    if (g.start_open && (++g.start_shown >= StartRecord::kGoodShown || g.renderer->stats().drawn - g.start_drawn >= StartRecord::kGoodDrawn))
        forget_starts();
    if (g.most_samples < 4 && gpu3d_scale() < g.lowered_scale) {  // smaller now: what was asked for is tried again
        g.most_samples = 4;
        gpu3d_set_supersampling(g.samples);
    }
    const uint64_t ns = g.renderer->frame_ns();
    if (ns == g.judged_ns) return;  // no new probe
    g.judged_ns = ns;
    const int scale = gpu3d_scale(), samples = gpu3d_supersampling_drawn();
    const uint64_t size = uint64_t(256 + 2 * gpu3d_margin()) * 192 * scale * scale * samples * samples;
    const SlowWatch::Advice advice = g.slow.probe(ns, samples, size);
    if (advice == SlowWatch::Advice::Nothing) return;
    if (advice == SlowWatch::Advice::LessSmoothing) {
        g.most_samples = samples - 1;
        g.lowered_scale = scale;
        gpu3d_set_supersampling(g.most_samples);
        NTR_LOG("[3d] a frame takes the graphics card %d ms: supersampling x%d instead of x%d\n", int(ns / 1'000'000), samples - 1, samples);
        return;
    }
    Gpu3dMeasure processor;
    if (!gpu3d_measure(nullptr, scale, 1, processor, kComparedFrames, true)) return;  // no 3D on the screen any more
    if (g.slow.card_stays(processor.processor_ms, ns, size)) {
        NTR_LOG("[3d] a frame takes the graphics card %d ms, and the processor %d: the graphics card keeps the 3D\n", int(ns / 1'000'000),
                int(processor.processor_ms));
        return;
    }
    gpu3d_set_backend(nullptr);
    refuse("a frame takes the graphics card " + std::to_string(ns / 1'000'000) + " ms, the processor " +
           std::to_string(int(processor.processor_ms)));
}

// --- the 3D test ---

namespace {

// The part of the test done while the game goes on: the graphics card draws, the processor
// draws the same pictures, for this many frames.
constexpr int kPlayedFrames = 600;

struct Test {
    std::string path, text;
    int frames_left = 0;
    bool was_active = false;  // the graphics card already drew the 3D
    int samples = 1;
    Gpu3dCompare compare = nullptr;
    int compare_every = 1;
    uint64_t pictures = 0, wrong_pictures = 0, wrong_pixels = 0, pixels = 0, card_ns = 0;
    size_t start = 0;       // of this test in `text`
    bool done = false;      // test_tick has not said so yet
    uint32_t made_up_wrong = 0, sizes_wrong = 0;  // made-up frames, sizes
    std::string times, summary;  // the times at x1 and x4, in the line to read first
};
Test g_test;

constexpr uint64_t kFewestPlayed = 120;  // pictures, of the 600 or so of a whole test

// The line to read first in a message.
std::string test_summary(bool card, bool stopped) {
    if (!card) return "In short: the graphics card cannot draw the 3D here." + g_test.times;
    std::string out = "In short: ";
    if (stopped) out += "the graphics card STOPPED.";
    else if (g_test.wrong_pixels || g_test.made_up_wrong || g_test.sizes_wrong) out += "DIFFERENT pictures.";
    else if (g_test.pictures < kFewestPlayed) out += "same pictures so far, but NOT ENOUGH were compared while playing (menu opened, or no 3D).";
    else out += "same pictures.";
    return out + g_test.times;
}

bool save_test() {
    std::ofstream out(fs_path(g_test.path), std::ios::binary);
    out << g_test.text;
    out.flush();
    return bool(out);
}

template <class... Args>
void add_line(const char* format, Args... args) {
    char line[256];
    std::snprintf(line, sizeof line, format, args...);
    NTR_LOG("[3d] test: %s\n", line);
    g_test.text += line;
    g_test.text += "\n";
}

void compare_played(int engine, const std::vector<uint32_t>& right) {
    const std::vector<uint32_t>* drawn = g.renderer ? g.renderer->download(engine) : nullptr;
    if (!drawn || drawn->size() != right.size()) return;
    size_t wrong = 0, first = 0;
    int worst = 0;
    for (size_t i = 0; i < right.size(); i++) {
        const uint32_t a = (*drawn)[i], b = right[i];
        if (a == b) continue;
        if (!wrong++) first = i;
        for (int s = 0; s < 32; s += 8) worst = std::max(worst, std::abs(int(a >> s & 255) - int(b >> s & 255)));
    }
    g_test.pictures++;
    g_test.pixels += right.size();
    g_test.wrong_pixels += wrong;
    if (wrong && g_test.wrong_pictures++ < 10) {
        add_line("  screen %c, picture %llu: %zu of %zu pixels differ, the first is number %zu, by %d of 255 at most", 'A' + engine,
                 (unsigned long long)g_test.pictures, wrong, right.size(), first, worst);
    }
    g_test.card_ns = std::max(g_test.card_ns, g.renderer->frame_ns());
}

// The time the made-up frames that go through every register, polygon kind and size may take.
constexpr uint64_t kMadeUpNs = 3'000'000'000;
constexpr uint32_t kMostMadeUp = 200;
// A size is left out when the one before took the graphics card longer than this: a driver may
// give up on a frame it thinks is stuck.
constexpr double kLongestCardMs = 150;

}  // namespace

bool test(const std::string& path, const std::string& title) {
    if (!gpu3d_shown_polygons() || g_test.frames_left) return false;
    std::string why;
    std::unique_ptr<Gpu3dNative> own;  // the renderer is not in use: one for the test
    const bool was_active = active();
    Gpu3dNative* card = g.renderer.get();  // also when just turned off: its pictures may still be shown
    if (!card) {
        own = Gpu3dNative::create(device(), why);
        card = own.get();
    }
    std::string earlier = std::move(g_test.text);  // a town, then a match: one result to send
    g_test = {};
    g_test.path = path;
    if (!earlier.empty()) g_test.text = earlier + "\n";
    g_test.start = g_test.text.size();
    g_test.was_active = was_active;
    // Saved at each step: what is known stays if the driver takes the game down.
    add_line("3D test, %s, engine %s, %s", title.c_str(), NTR_ENGINE_VERSION, SDL_GetPlatform());
    if (card) {
        const SDL_PropertiesID props = SDL_GetGPUDeviceProperties(device());
        add_line("Graphics card: %s, %s, driver %s", SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown"),
                 SDL_GetGPUDeviceDriver(device()), SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "unknown"));
    } else {
        add_line("Graphics card: not usable (%s)", why.c_str());
    }
    add_line("Processor: %d logical cores", SDL_GetNumLogicalCPUCores());
    add_line("Scene: %d polygons, %d x 192 at x1", int(gpu3d_shown_polygons()), 256 + 2 * gpu3d_margin());
    bool saved = save_test();
    if (card) {
        const uint64_t since = SDL_GetTicksNS();
        double sum = 0, worst = 0;
        uint32_t frames = 0, wrong = 0;
        while (frames < kMostMadeUp && SDL_GetTicksNS() - since < kMadeUpNs) {
            const double differ = gpu3d_check_backend(*card, frames++);
            wrong += differ > 0;
            sum += differ;
            worst = std::max(worst, differ);
        }
        g_test.made_up_wrong = wrong;
        add_line("Made-up frames: %u drawn, %u with differences, %.1f pixels per million, %.1f in the worst", frames, wrong,
                 sum * 1e6 / frames, worst * 1e6);
    }
    add_line("%s", "Times in milliseconds per 3D frame. The game needs one every 16.7 ms at most.");
    add_line("%s", "size | processor renderer | graphics card: processor part | graphics card part | different pixels per million");
    double last_ms = 0;
    for (const int scale : {1, 2, 3, 4, 6, 8, 10}) {
        saved = save_test();
        Gpu3dMeasure soft, hard;
        gpu3d_measure(nullptr, scale, 1, soft);
        const bool drawn = card && last_ms < kLongestCardMs && gpu3d_measure(card, scale, 1, hard);
        if (scale == 1 || scale == 4) {
            char part[96];
            if (drawn) std::snprintf(part, sizeof part, " x%d: processor %.1f ms, graphics card %.1f ms.", scale, soft.processor_ms, hard.processor_ms + hard.card_ms);
            else std::snprintf(part, sizeof part, " x%d: processor %.1f ms.", scale, soft.processor_ms);
            g_test.times += part;
        }
        if (!drawn) {
            add_line("x%-3d | %8.2f |        - |        - |        -", scale, soft.processor_ms);
            continue;
        }
        add_line("x%-3d | %8.2f | %8.2f | %8.2f | %8.1f", scale, soft.processor_ms, hard.processor_ms, hard.card_ms, hard.differ_ppm);
        g_test.sizes_wrong += hard.differ_ppm > 0;
        last_ms = hard.card_ms;
    }
    last_ms = 0;
    for (const int samples : {2, 3, 4}) {
        Gpu3dMeasure hard;
        if (!card || last_ms > kLongestCardMs || !gpu3d_measure(card, 2, samples, hard)) break;
        add_line("x2 with supersampling x%d |        - | %8.2f | %8.2f |        -", samples, hard.processor_ms, hard.card_ms);
        last_ms = hard.card_ms;
    }
    saved = save_test();
    if (!card) {
        g_test.summary = test_summary(false, false);
        g_test.done = true;
        return saved;
    }
    // From here on the game goes on, test_tick ends it.
    if (own) g.renderer = std::move(own);
    g_test.samples = gpu3d_supersampling();
    g_test.compare = g_gpu3d_compare;
    g_test.compare_every = g_gpu3d_compare_every;
    gpu3d_set_supersampling(1);
    g_gpu3d_compare = compare_played;
    g_gpu3d_compare_every = 1;
    gpu3d_set_backend(g.renderer.get());
    g_test.frames_left = kPlayedFrames;
    return saved;
}

bool test_running() { return g_test.frames_left > 0; }

namespace {
void finish_test() {
    const bool stopped = !active();
    g_test.frames_left = 0;
    add_line("While playing: %llu pictures at x%d, %llu with differences, %.2f pixels per million", (unsigned long long)g_test.pictures,
             gpu3d_scale(), (unsigned long long)g_test.wrong_pictures,
             double(g_test.wrong_pixels) * 1e6 / double(std::max<uint64_t>(g_test.pixels, 1)));
    if (g_test.card_ns) add_line("  the longest frame measured took the graphics card %.2f ms", double(g_test.card_ns) / 1e6);
    if (stopped) add_line("%s", "  the graphics card stopped answering");
    g_gpu3d_compare = g_test.compare;
    g_gpu3d_compare_every = g_test.compare_every;
    gpu3d_set_supersampling(g_test.samples);
    if (!g_test.was_active) gpu3d_set_backend(nullptr);
    g_test.summary = test_summary(true, stopped);
    g_test.done = true;
    save_test();
}
}  // namespace

bool test_tick(std::string& text) {
    if (g_test.frames_left && (!--g_test.frames_left || !active())) finish_test();
    if (!std::exchange(g_test.done, false)) return false;
    text = test_3d_message(g_test.summary, std::string_view(g_test.text).substr(g_test.start));
    return true;
}

namespace {
int engine_of(const uint32_t* pixels) {
    for (int i = 0; g.renderer && i < 2; i++) {
        if (pixels == g.renderer->token(i)) return i;
    }
    return -1;
}
}  // namespace

bool on_card(const uint32_t* pixels) { return engine_of(pixels) >= 0; }

const uint32_t* pixels(const uint32_t* pixels) {
    const int engine = engine_of(pixels);
    if (engine < 0) return pixels;
    const std::vector<uint32_t>* back = g.renderer->download(engine);
    return back ? back->data() : nullptr;
}

SDL_Texture* texture(const uint32_t* token, int& width, int& height) {
    const int engine = engine_of(token);
    if (engine < 0 || !g.window) return nullptr;
    SDL_GPUTexture* picture = g.renderer->picture(engine, width, height);
    if (!picture) return nullptr;
    State::Wrap& wrap = g.wraps[engine];
    if (wrap.texture && wrap.generation == g.renderer->generation(engine)) return wrap.texture;
    if (wrap.texture) SDL_DestroyTexture(wrap.texture);  // leaves the picture alone: it is not its own
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, picture);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height);
    wrap.texture = SDL_CreateTextureWithProperties(g.window, props);
    SDL_DestroyProperties(props);
    wrap.generation = g.renderer->generation(engine);
    if (wrap.texture) SDL_SetTextureBlendMode(wrap.texture, SDL_BLENDMODE_NONE);
    return wrap.texture;
}

void release() {
    if (active() || !g.renderer) return;
    for (State::Wrap& wrap : g.wraps) {
        if (wrap.texture) SDL_DestroyTexture(wrap.texture);
        wrap = {};
    }
    g.renderer.reset();
}

void keep_starts(const std::string& path) { g.start_file = path; }

void stop() {
    if (g.start_open && active()) forget_starts();  // closed by the player, not by the driver
    if (gpu3d_backend()) gpu3d_drop_backend();
    release();
    if (g.own_device) SDL_DestroyGPUDevice(g.own_device);
    g.own_device = nullptr;
    g.window = nullptr;
    g.tried = false;
}

}  // namespace ntr::native3d
