// The 2D that does not draw again what did not change (runtime/src/kept_2d.h) against the 2D that draws all: made-up
// frames, the same for both, printed as one fingerprint per frame of all that leaves gpu2d.cpp (the pictures given to
// the host, what the graphics card gets, the lines control_words.cpp is told of, the display captures).
// tools/tests/test_kept_2d.py builds it with gpu2d.cpp, vram.cpp, memory.cpp, art2d.cpp and pool.cpp, runs it
// without and with NTR_NATIVE_2D, and compares. The 3D engine and the letters are the stubs below.
//
//   kept_2d_test SEED FRAMES
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <utility>
#include <vector>

#include <ntr/control_words.h>

#include "art2d.h"
#include "gpu3d_backend.h"
#include "kept_2d.h"
#include "pool.h"
#include "runtime.h"

namespace ntr {

std::mt19937 g_dice;
uint32_t dice(uint32_t n) { return uint32_t(g_dice() % n); }
bool one_in(uint32_t n) { return dice(n) == 0; }

uint64_t g_print = 0;  // of the frame
void print(const void* data, size_t bytes) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; i++) g_print = (g_print ^ p[i]) * 0x100000001B3ull;
}

// --- the rest of the engine -----------------------------------------------------------------

void log_printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
}
uint32_t trace_last() { return 0; }
void trace_dump_ring() {}
Cpu& cpu() {
    static Cpu c{};
    return c;
}
uint32_t io_read32(uint32_t addr) { return load32(memory().io.data() + (addr & 0xFFFFFF)); }
void io_write32(uint32_t addr, uint32_t value, uint32_t mask) {
    uint8_t* at = memory().io.data() + (addr & 0xFFFFFF);
    store32(at, (load32(at) & ~mask) | (value & mask));
    if ((addr & 0xFFFFFF) >= 0x240 && (addr & 0xFFFFFF) < 0x24C) vram_remap();
    if ((addr & ~0x1000u) < 0x04000070) gpu_io_written(addr);
}
bool host_fast_forward() { return false; }
bool g_light = false;
bool host_light_frame() { return g_light; }
void gpu_add_scaled_work(uint64_t, bool) {}

int g_scale = 1, g_margin = 0;
uint16_t g_color[kScreenHeight][kScreenWidth];
uint8_t g_alpha[kScreenHeight][kScreenWidth], g_sprite[kScreenHeight][kScreenWidth];
constexpr int kMaxWide = (kScreenWidth + 2 * 86) * 2;
uint16_t g_hi_color[kMaxWide];
uint8_t g_hi_alpha[kMaxWide];
void picture_3d() {
    const uint32_t kind = dice(4);
    for (auto& row : g_color)
        for (auto& c : row) c = uint16_t(dice(0x8000));
    for (auto& row : g_alpha)
        for (auto& a : row) a = uint8_t(kind == 0 ? 31 : kind == 1 ? dice(32) : one_in(3) ? 0 : 31);
    for (auto& row : g_sprite)
        for (auto& s : row) s = uint8_t(one_in(5));
    for (auto& c : g_hi_color) c = uint16_t(dice(0x8000));
    for (auto& a : g_hi_alpha) a = uint8_t(one_in(3) ? dice(32) : 31);
}
const uint16_t* gpu3d_line_color(uint32_t y) { return g_color[y]; }
const uint8_t* gpu3d_line_alpha(uint32_t y) { return g_alpha[y]; }
const uint8_t* gpu3d_line_sprite(uint32_t y) { return g_sprite[y]; }
const uint16_t* gpu3d_hi_row_color(uint32_t) { return g_hi_color; }
const uint8_t* gpu3d_hi_row_alpha(uint32_t) { return g_hi_alpha; }
const uint8_t* gpu3d_hi_row_sprite(uint32_t) { return nullptr; }
int gpu3d_scale() { return g_scale; }
int gpu3d_margin() { return g_margin; }
bool gpu3d_menu_only() { return false; }
bool gpu3d_menu_shown() { return false; }
bool gpu3d_page_shown() { return false; }
bool gpu3d_sides_empty() { return false; }
void gpu3d_set_redraw(bool) {}
int gpu3d_shown_slot() { return 0; }
int gpu3d_supersampling() { return 1; }
bool gpu3d_compare_due() { return false; }
Gpu3dCompare g_gpu3d_compare = nullptr;
void card_failed();
void gpu3d_backend_failed() { card_failed(); }
const std::vector<WindowGlyph>& gpu3d_window_letters() {
    static const std::vector<WindowGlyph> none;
    return none;
}

// The graphics card keeps the layers of each screen, and is sent only what is said to be new in them. It misses some
// frames: what they changed goes with the next one.
struct Card : Gpu3dBackend {
    Gpu3dLayers given[2];
    std::vector<uint32_t> there[2];
    bool busy = false, refuses = false;
    bool scene(int, Gpu3dScene&&) override { return true; }
    bool layers(int engine, int slot, Gpu3dLayers&& l) override {
        given[engine] = std::move(l);
        return layers_again(engine, slot);
    }
    Gpu3dLayers* layers_there(int engine) override { return given[engine].words.empty() ? nullptr : &given[engine]; }
    bool layers_again(int engine, int) override {
        if (refuses) return false;
        if (busy) return true;
        Gpu3dLayers& l = given[engine];
        std::vector<uint32_t>& to = there[engine];
        to.resize(l.words.size());
        if (l.whole) to = l.words;
        for (const Gpu3dLayers::Range& r : l.changed)
            for (size_t i = r.at; i < std::min(size_t(r.at) + r.count, to.size()); i++) to[i] = l.words[i];
        l.whole = false, l.changed.clear();
        print(to.data(), to.size() * sizeof(uint32_t));
        print(&l.scale, sizeof l.scale), print(&l.margin, sizeof l.margin), print(&l.with_3d, sizeof l.with_3d);
        print(&l.cuts_at, sizeof l.cuts_at), print(&l.covers_at, sizeof l.covers_at);
        return true;
    }
    const uint32_t* token(int) const override { return nullptr; }
    bool draw_back(Gpu3dScene&&, std::vector<uint32_t>&) override { return false; }
} g_card;
bool g_has_card = false;
void card_failed() { g_has_card = false, g_scale = 1; }  // the processor goes on at another size
Gpu3dBackend* gpu3d_backend() { return g_has_card ? &g_card : nullptr; }

// Letters: some bytes of the video memory carry one, and it is noted with kept2d as text_hd.cpp does.
bool g_text = false;
std::vector<uint32_t> g_tags(0xA4000);
TextGlyph g_glyph{};
bool text_hd_debug() { return false; }
bool text_hd_drawing() { return g_text; }
bool text_hd_window() { return false; }
bool text_hd_followed(uint32_t tag) { return tag & 1; }
uint32_t text_tag(const uint8_t* host, int nibble) {
    const uint32_t tag = host ? g_tags[size_t(host - memory().vram.data())] : 0;
    return tag ? tag + uint32_t(nibble) : 0;
}
const TextGlyph* text_glyph(uint32_t) { return &g_glyph; }
int text_glyph_value(const TextGlyph&, uint32_t tag) { return int(tag & 3); }
int text_hd_value(uint32_t tag, float, float) { return int(tag & 3); }
bool text_window_glyph(const TextGlyph&, WindowGlyph&) { return false; }

// control_words.cpp keeps the lines it was given: a line said to be the same leaves them.
struct Words {
    uint16_t now[kScreenHeight][kScreenWidth] = {}, plain[kScreenHeight][kScreenWidth] = {};
    uint8_t weight[kScreenHeight][kScreenWidth] = {}, dimmed[kScreenHeight] = {};
    uint16_t bright = 0;
    bool mixed = false;
} g_words[2];
// While the words are not looked for, some lines may not be given.
bool g_wanted = true, g_missing = false;
bool control_words_wanted() { return g_wanted; }
void control_words_no_line(bool) { g_missing = true; }
void control_words_line(bool a, uint32_t y, const uint16_t* px, const uint16_t* plain, const uint8_t* weight, uint16_t bright, uint8_t dimmed) {
    Words& w = g_words[a ? 0 : 1];
    if (y == 0) w.mixed = false;
    w.mixed |= plain != nullptr;
    for (int x = 0; x < kScreenWidth; x++) {
        w.now[y][x] = px[x] & 0x7FFF;
        w.plain[y][x] = (plain ? plain : px)[x] & 0x7FFF;
        w.weight[y][x] = plain ? weight[x] : 16;
    }
    w.dimmed[y] = dimmed;
    w.bright = bright;
}
void control_words_same_line(bool a, uint32_t y, bool plain, uint16_t bright) {
    Words& w = g_words[a ? 0 : 1];
    if (y == 0) w.mixed = false;
    w.mixed |= plain;
    w.bright = bright;
}
void control_words_vblank(bool) {
    if (std::exchange(g_missing, false) && g_wanted) print("missing", 7);
    if (!g_wanted) return;
    for (const Words& w : g_words) {
        print(w.now, sizeof w.now), print(w.plain, sizeof w.plain), print(w.weight, sizeof w.weight), print(w.dimmed, sizeof w.dimmed);
        print(&w.bright, sizeof w.bright), print(&w.mixed, sizeof w.mixed);
    }
}

void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale, int bottom_margin) {
    const auto screen = [](const uint32_t* px, int scale, int margin) {
        print(&scale, sizeof scale), print(&margin, sizeof margin);
        if (px) print(px, size_t(kScreenWidth + 2 * margin) * scale * kScreenHeight * scale * sizeof *px);
    };
    screen(top, top_scale, top_margin), screen(bottom, bottom_scale, bottom_margin);
}

// --- what a game does ------------------------------------------------------------------------

void set(uint32_t reg, uint32_t value) { wr16(0x04000000 + reg, uint16_t(value)); }

void registers(uint32_t engine, uint32_t what) {
    const uint32_t at = engine * 0x1000;
    switch (what) {
        case 0: {  // the layers: often the 3D on A, sometimes another display mode or none
            const uint32_t display = one_in(12) ? dice(4) & (engine ? 1 : 3) : 1;
            wr32(0x04000000 + at, dice(6) | uint32_t(!engine && !one_in(3)) << 3 | (g_dice() & 0x70) | uint32_t(one_in(30)) << 7 |
                                      (g_dice() & 0x1F00) | (one_in(3) ? 0 : 0x1100) | (one_in(3) ? g_dice() & 0xE000 : 0) | (display == 3 ? 1 : display) << 16 | dice(4) << 20 | uint32_t(one_in(2)) << 24 | uint32_t(one_in(2)) << 27 |
                                      uint32_t(one_in(4)) << 30 | uint32_t(one_in(4)) << 31);
            break;
        }
        case 1: set(at + 8 + 2 * dice(4), (dice(4)) | dice(2) << 2 | dice(2) << 7 | dice(8) << 8 | dice(2) << 13 | dice(4) << 14); break;
        case 2: set(at + 0x10 + 2 * dice(8), one_in(2) ? dice(512) : dice(4)); break;
        case 3: set(at + 0x20 + 0x10 * dice(2) + 2 * dice(4), one_in(2) ? 0x100 : g_dice() & 0x3FF); break;
        case 4: wr32(0x04000000 + at + 0x28 + 0x10 * dice(2) + 4 * dice(2), g_dice() & 0x0FFFF); break;
        case 5: set(at + 0x40 + 2 * dice(6), g_dice()); break;
        case 6: set(at + 0x50, one_in(3) ? g_dice() & 0x3FFF : 0x3F00 | (g_dice() & 0xFF)); break;
        case 7: set(at + 0x52 + 2 * dice(2), g_dice() & 0x1F1F); break;
        case 8: set(at + 0x6C, one_in(3) ? dice(3) << 14 | dice(17) : 0); break;
        case 9: {  // a bank somewhere else, or nowhere
            static constexpr uint8_t kPlaces[9][4] = {{0x81, 0x82, 0x89, 0x80}, {0x89, 0x82, 0x81, 0x80}, {0x84, 0x91, 0x80, 0x00}, {0x84, 0x91, 0x80, 0x00},
                                                      {0x81, 0x82, 0x84, 0x80}, {0x81, 0x85, 0x82, 0x80}, {0x84, 0x82, 0x81, 0x80}, {0x81, 0x82, 0x81, 0x80},
                                                      {0x82, 0x83, 0x81, 0x80}};
            const uint32_t bank = dice(9);
            wr8(0x04000240 + bank + (bank > 6), kPlaces[bank][dice(4)]);
            break;
        }
        case 11: wr32(0x04000000 + at, rd32(0x04000000 + at) ^ (one_in(2) ? 1u << 24 : 1u << 27)); break;  // the backgrounds' memory
        case 12: {  // everything fades to black
            wr32(0x04000000 + at, rd32(0x04000000 + at) & ~0xE000u);
            set(at + 0x50, 0x3FFF), set(at + 0x54, 1 + dice(15));
            break;
        }
        default: set(0x304, one_in(8) ? g_dice() | 1 : one_in(2) ? 0x820F : 0x020F); break;
    }
}

void memory_write() {
    static constexpr uint32_t kSpaces[] = {0x06000000, 0x06200000, 0x06400000, 0x06600000, 0x06800000};
    switch (dice(6)) {
        case 5: wr16(0x07000000 + dice(256) * 8 + 6, uint16_t(0x60 + dice(0x120))); break;
        case 0: wr16(0x05000000 + dice(0x400) * 2, uint16_t(g_dice())); break;
        case 1: {  // a sprite, seen or not
            const uint32_t at = 0x07000000 + dice(256) * 8;
            wr16(at, uint16_t(one_in(3) ? 0x200 : g_dice()));
            wr16(at + 2, uint16_t(g_dice())), wr16(at + 4, uint16_t(g_dice() & 0xFFF));
            if (one_in(2)) wr16(at + 6, uint16_t(0x80 + dice(0x100)));
            break;
        }
        case 2: {  // the same again
            const uint32_t at = kSpaces[dice(5)] + (dice(0x20000) & ~3u);
            wr32(at, rd32(at));
            break;
        }
        default: {
            const uint32_t at = kSpaces[dice(5)] + (dice(0x20000) & ~3u), bytes = 4 << dice(9);
            const uint32_t value = one_in(3) ? 0 : g_dice();
            for (uint32_t i = 0; i < bytes; i += 4) {
                if (one_in(8)) wr8(at + i + 1, uint8_t(value));
                else if (one_in(8)) wr16(at + i + 2, uint16_t(value));
                else wr32(at + i, value * (i + 1));
            }
        }
    }
}

void letters() {
    const uint32_t at = dice(0xA4000 - 64), n = 1 + dice(64);
    const uint32_t tag = one_in(2) ? 0 : (1 + dice(1000)) << 16 | dice(16) << 8 | dice(8) << 1;
    for (uint32_t i = 0; i < n; i++) g_tags[at + i] = tag;
    kept2d::changes.written(at, n);
}

// A screen of its own to start from, with something of every layer in it.
void scene() {
    static constexpr uint8_t kBanks[] = {0x81, 0x82, 0x84, 0x84, 0x80, 0x80, 0x80};  // A's and B's backgrounds and sprites
    for (uint32_t i = 0; i < 7; i++) wr8(0x04000240 + i, kBanks[i]);
    wr8(0x04000248, 0x82), wr8(0x04000249, 0x83);  // B's extended palettes
    for (uint32_t i = 0; i < 0x800; i += 2) wr16(0x05000000 + i, uint16_t(g_dice()));
    for (const uint32_t at : {0x06000000u, 0x06200000u, 0x06400000u, 0x06600000u})
        for (uint32_t i = 0; i < 0x20000; i += 4) wr32(at + i, one_in(3) ? g_dice() : g_dice() & 0x0F0F000F);
    for (uint32_t n = 0; n < 256; n++) {
        const uint32_t at = 0x07000000 + n * 8;
        wr16(at, uint16_t(one_in(6) ? g_dice() & 0xFFFF : 0x200));
        wr16(at + 2, uint16_t(g_dice())), wr16(at + 4, uint16_t(g_dice()));
        wr16(at + 6, uint16_t(0x80 + dice(0x100)));
    }
    set(0x304, 0x820F);
    gpu2d_hide_layers(0), gpu2d_hide_map_words(false);
    gpu2d_set_redraw(one_in(6));
    g_has_card = one_in(3);
    g_text = one_in(4);
    for (uint32_t engine = 0; engine < 2; engine++) {
        const uint32_t at = engine * 0x1000;
        wr32(0x04000000 + at, dice(6) | uint32_t(!engine && !one_in(4)) << 3 | (g_dice() & 0x70) | (0x1000 | (g_dice() & 0xF00)) | uint32_t(!engine) << 8 |
                                  (one_in(3) ? g_dice() & 0xE000 : 0) | 1 << 16 | dice(3) << 20 | uint32_t(one_in(3)) << 24 | uint32_t(engine && one_in(3)) << 30);
        for (uint32_t bg = 0; bg < 4; bg++) set(at + 8 + 2 * bg, dice(4) | dice(2) << 2 | dice(2) << 7 | dice(16) << 8 | dice(2) << 13 | dice(4) << 14);
        for (uint32_t i = 0x10; i < 0x20; i += 2) set(at + i, one_in(2) ? 0 : dice(512));
        for (uint32_t bg = 0; bg < 2; bg++) {
            const uint32_t to = at + 0x20 + bg * 0x10;
            set(to, 0x100), set(to + 2, dice(0x40)), set(to + 4, dice(0x40)), set(to + 6, 0x100);
            wr32(0x04000000 + to + 8, dice(0x4000)), wr32(0x04000000 + to + 12, dice(0x4000));
        }
        for (uint32_t i = 0x40; i < 0x4C; i += 2) set(at + i, g_dice());
        set(at + 0x50, one_in(3) ? 0 : 0x2000 | (g_dice() & 0x1FFF)), set(at + 0x52, g_dice() & 0x1F1F), set(at + 0x54, dice(17));
        set(at + 0x6C, 0);
    }
}

void run(int frames) {
    memory_init();
    gpu_init();
    int calm = 0;  // frames left without a change
    for (int f = 0; f < frames; f++) {
        g_print = 0xCBF29CE484222325ull;
        if (f % 20 == 0) scene();
        const bool still = calm-- > 0;
        if (!still && one_in(3)) calm = int(1 + dice(12));
        if (!one_in(3)) picture_3d();
        if (!still) {
            for (uint32_t n = dice(5); n; n--) one_in(2) ? registers(dice(2), dice(13)) : memory_write();
            if (one_in(4)) letters();
            if (one_in(30)) gpu2d_hide_layers(uint8_t(dice(16)));
            if (one_in(30)) gpu2d_hide_map_words(one_in(2));
            if (one_in(60)) gpu2d_set_redraw(one_in(2));
            if (one_in(60)) memory_init();  // as after a savestate
        }
        if (one_in(15)) g_wanted = !g_wanted;
        g_card.busy = one_in(8), g_card.refuses = one_in(60);
        g_light = one_in(8);
        if (one_in(20)) g_scale = 1 + int(dice(2));
        if (one_in(20)) g_margin = one_in(2) ? 0 : 86;
        wr32(0x04000064, 0);  // one that found no bank would go on
        if (one_in(12)) {     // a display capture
            const uint32_t bank = dice(4);
            if (one_in(2)) wr8(0x04000240 + bank, 0x80);
            wr32(0x04000064, 0x80000000u | (g_dice() & 0x7F3C1F1F) | bank << 16);
        }
        const bool busy = !still && one_in(3);  // changes while the screen is drawn too
        for (uint32_t y = 0; y < uint32_t(kScreenHeight); y++) {
            if (busy && one_in(16)) one_in(2) ? registers(dice(2), dice(13)) : memory_write();
            gpu_render_line(y);
        }
        gpu_vblank();
        if (one_in(10)) {  // the screens off for a frame, then on again with all the rest as it was
            const uint32_t power = rd32(0x04000304);
            wr32(0x04000304, power & ~(one_in(2) ? 0x203u : 0x002u));
            for (uint32_t y = 0; y < uint32_t(kScreenHeight); y++) gpu_render_line(y);
            gpu_vblank();
            wr32(0x04000304, power);
        }
        if (f % 8 == 0) print(memory().vram.data(), memory().vram.size());
        std::printf("%d %016llx\n", f, static_cast<unsigned long long>(g_print));
    }
}

}  // namespace ntr

int main(int argc, char** argv) {
    ntr::g_dice.seed(uint32_t(argc > 1 ? std::atoi(argv[1]) : 1));
    ntr::run(argc > 2 ? std::atoi(argv[2]) : 200);
}
