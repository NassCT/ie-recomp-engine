// The two 2D graphics engines (A and B), drawn one scanline at a time, as the LCD reaches
// each line.
//
// Handled: text, rotation/scaling, extended (16-bit tile map, 256-color bitmap, direct-color
// bitmap) and large-bitmap backgrounds; tiled, bitmap and rotated sprites; window 0, window 1
// and the sprite window; the color special effects; master brightness; the VRAM display mode
// and display capture. Not handled: mosaic and the main-memory display mode. On engine A,
// BG0 can show the picture of the 3D engine (gpu3d.cpp), mixed with the layer beneath it by
// the 3D alpha of each pixel.
//
// Enlarged picture. When the 3D engine renders above the DS resolution, every line is still
// drawn at 256 pixels (display capture, and so the game, see that), but the host is given a
// larger picture of the engine. While a line is drawn, the two highest layers of each pixel,
// leaving BG0 out, are written down (BigLine). At VBlank, worker threads rebuild the lines
// that show 3D one sub-row at a time, putting the large 3D frame back between those layers;
// the other lines are just enlarged. An engine without 3D on screen this frame is presented
// at native size.
//
// HD text: the pixels of letters that have a high resolution version carry tags
// (text_hd.cpp). The enlarged picture draws them from the HD glyph, in the colors the native
// pixels of the same letter have on that line.
//
// Redrawn 2D ([video] hd_textures, art2d.h): the layers of every line are kept apart, and at VBlank the
// pixels whose outline is a step are drawn again over the enlarged picture, with the line in its place, the
// layers and the color effects put together as the line did.
//
// With NTR_NATIVE_2D=1 (kept_2d.h), a line, or one of its layers, made of the same things as in the last frame is
// not drawn again.
//
// The alpha byte of every presented pixel is the 3D mask: 0xFF where the 3D frame is the top
// layer, 0 elsewhere. The host's post-processing passes only touch those pixels, so the HUD
// and the text are left as they are. In the enlarged picture, 3D polygons drawn like 2D
// sprites (characters on the field maps, menus and text boxes drawn in 3D) are left out of the
// mask too, so they keep sharp pixels.
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>
#include <unordered_map>
#include <vector>

#include <ntr/control_words.h>

#include "art2d.h"
#include "frame_dump.h"
#include "gpu3d_backend.h"
#include "kept_2d.h"
#include "page_surround.h"
#include "line_layers.h"
#include "pool.h"
#include "runtime.h"
#include "slow_fade.h"

namespace ntr {

namespace {

constexpr int kWidth = kScreenWidth;
constexpr int kHeight = kScreenHeight;

// Register offsets inside the block of an engine (engine B's block is 0x1000 further).
constexpr uint32_t kDispCnt = 0x00;
constexpr uint32_t kBgCnt = 0x08;     // + 2 * bg
constexpr uint32_t kBgHofs = 0x10;    // + 4 * bg
constexpr uint32_t kBgVofs = 0x12;    // + 4 * bg
constexpr uint32_t kAffine = 0x20;    // + 0x10 * (bg - 2): PA, PB, PC, PD, X, Y
constexpr uint32_t kWinH = 0x40;      // + 2 * window
constexpr uint32_t kWinV = 0x44;      // + 2 * window
constexpr uint32_t kWinIn = 0x48, kWinOut = 0x4A;
constexpr uint32_t kBldCnt = 0x50, kBldAlpha = 0x52, kBldY = 0x54;
constexpr uint32_t kMasterBright = 0x6C;
// In engine A's block only.
constexpr uint32_t kDispCapCnt = 0x64;
constexpr uint32_t kPowCnt1 = 0x304;

// Layer numbers of the composition: BG0-BG3 are 0-3.
constexpr int kSprites = 4, kBackdrop = 5;
static_assert(kSprites == kSideSprites && kBackdrop == kSideBackdrop);
static_assert(line_layers::kSpritesBit == 1 << kSprites && line_layers::kBackdropBit == 1 << kBackdrop);

// A drawn pixel of a layer buffer: BGR555 with this bit set. 0 means nothing there.
constexpr uint16_t kDrawn = 0x8000;
constexpr uint16_t kRgb = 0x7FFF;

// The checked tag of a letter pixel (text_hd.cpp) carries the bitmap value at the pixel in
// these bits (0: no ink).
constexpr uint32_t kInkBits = 0xC0, kInkShift = 6;
uint32_t ink_of(uint32_t tag) { return (tag & kInkBits) >> kInkShift; }

// --- what a line records for the enlarged picture --------------------------------------
// (Kept in savestates as raw bytes: the layout must not change.)

// The color special effects settings of a line.
struct Effects {
    uint32_t mode;     // BLDCNT bits 6-7
    uint32_t targets1; // first target layers
    uint32_t targets2; // second target layers
    uint32_t eva, evb, evy;
};

// BigPixel and kBackdropKey live in widescreen.h (shared with widescreen_test.cpp).

// A pixel whose top layer is a letter with an HD version: its tag, and the color each value
// of the HD glyph takes there (0: under the letter, 1: fill, 2 and 3: outline).
// The colors a name's picture was last seen in, by the value of its dots.
struct NameColors {
    uint32_t glyph = 0;
    uint16_t color[4] = {};
};

struct BigLetter {
    uint32_t tag;  // 0: none
    uint16_t color[4];
};
constexpr uint16_t kNoColor = 0x8000;  // that value is not drawn: the native pixel stays

struct BigLine {
    bool with_3d;     // rebuilt with the large 3D frame; otherwise the native line is enlarged
    bool with_text;   // some pixels are HD letters (letters[])
    BigLetter letters[kWidth];
    bool bg0_shown;
    uint8_t bg0_key;
    uint16_t bright;  // MASTER_BRIGHT
    int32_t bg0_hofs;
    Effects fx;
    BigPixel px[kWidth];
};
static_assert(sizeof(BigPixel) == 10 && sizeof(BigLetter) == 12 && sizeof(BigLine) == 5668,
              "BigLine is stored in savestates");

// --- the layers kept for the redrawn picture --------------------------------------------

struct Redraw {
    static constexpr int kLayers = 5;  // BG0-3 (BG0 empty when it shows the 3D), the sprites

    // What a line is put together with.
    struct Line {
        Effects fx;
        uint16_t bright, backdrop;
        uint8_t shown;  // backgrounds shown, a bit each
        uint8_t prio[4];
        bool layered, bg0_3d;
        int32_t bg0_hofs;
        uint8_t obj_prio[kWidth], obj_blend[kWidth], window[kWidth];
    };

    art2d::Layer layer[kLayers];
    std::vector<Line> lines{size_t(kHeight)}, before{size_t(kHeight)};
    bool dirty[kHeight] = {};
    bool whole = true;       // nothing of the last picture can be kept
    int factor = 0, margin = 0;  // of the last picture
    std::vector<uint32_t> made, places;  // find_cut_pixels: kept while the 3D alone changes
};

// --- engines ---------------------------------------------------------------------------

struct Engine {
    Engine(uint32_t io, uint32_t pal, uint32_t oam, VramArea bg, VramArea obj, VramArea bg_xpal,
           VramArea obj_xpal)
        : io_base(io), pal_base(pal), oam_base(oam), bg_area(bg), obj_area(obj), bg_xpal_area(bg_xpal),
          obj_xpal_area(obj_xpal) {}

    uint32_t io_base;   // of the register block in Memory::io
    uint32_t pal_base;  // of the BG palette in Memory::palette (the sprite palette is 0x200 on)
    uint32_t oam_base;  // in Memory::oam
    VramArea bg_area, obj_area, bg_xpal_area, obj_xpal_area;
    // The internal reference points of BG2 and BG3 (fixed point, 8 fractional bits), loaded
    // from BGxX/BGxY when written and at VBlank, moved by PB/PD after every line.
    int32_t ref_x[2] = {}, ref_y[2] = {};
    uint8_t fade_lifted = 0;  // the level of the fade this picture is drawn without (slow_fade.h)
    uint32_t screen[kWidth * kHeight] = {};  // what the host gets at native size
    std::vector<uint32_t> big;               // the enlarged picture
    std::vector<BigLine> big_lines;
    NameColors name_colors[32];          // one per line, while the 3D scale is above 1
    bool big_frame = false;                  // some line of this frame needs the enlarged picture
    // Per-line left/right widescreen window masks evaluated without s.obj_window (not saved in
    // savestates; reset on load so BigLine layout remains unchanged).
    uint8_t side_window[kHeight][2] = {};
    bool side_window_valid[kHeight] = {};
    std::unique_ptr<Redraw> redraw;  // while the 2D is redrawn
    // Another number whenever the line is drawn again, in `screen` or big_lines; never 0.
    uint32_t drawn[kHeight] = {};
    void drew(uint32_t y) {
        if (++drawn[y] == 0) drawn[y] = 1;
    }
    bool left_out[kHeight] = {};  // not in `screen` (picture_unread): draw_left_out

    bool is_a() const { return io_base == 0; }
};

Engine g_engines[2] = {
    {0x0000, 0x000, 0x000, VramArea::ABg, VramArea::AObj, VramArea::ABgExtPal, VramArea::AObjExtPal},
    {0x1000, 0x400, 0x400, VramArea::BBg, VramArea::BObj, VramArea::BBgExtPal, VramArea::BObjExtPal},
};

// Little-endian reads of the register block of an engine.
struct Regs {
    const uint8_t* p;
    const uint8_t lifted;
    explicit Regs(const Engine& e) : p(memory().io.data() + e.io_base), lifted(e.fade_lifted) {}
    uint16_t h(uint32_t off) const { return uint16_t(p[off] | p[off + 1] << 8); }
    // The fades: none when the window draws it (slow_fade.h).
    uint16_t bld_y() const { return lifted ? 0 : h(kBldY); }
    uint16_t bright() const { return lifted ? 0 : h(kMasterBright); }
    uint16_t bright_shown() const { return lifted ? uint16_t(0x8000u | lifted) : h(kMasterBright); }  // for what is drawn over the veil
    uint32_t w(uint32_t off) const { return load32(p + off); }
};

uint16_t palette_at(uint32_t off) {
    const uint8_t* p = memory().palette.data() + off;
    return uint16_t(p[0] | p[1] << 8);
}

uint16_t oam_at(uint32_t off) {
    const uint8_t* p = memory().oam.data() + off;
    return uint16_t(p[0] | p[1] << 8);
}

void load_ref_point(Engine& e, int which, bool y) {
    uint32_t raw = Regs(e).w(kAffine + 0x10 * which + (y ? 0xC : 0x8));
    int32_t value = int32_t(raw << 4) >> 4;  // 28-bit signed
    (y ? e.ref_y : e.ref_x)[which] = value;
}

// --- one line's working buffers ---------------------------------------------------------

struct Scanline {
    uint16_t bg[4][kWidth];          // kDrawn | color, or 0
    uint16_t obj[kWidth];            // the sprite pixel that wins, kDrawn | color, or 0
    uint8_t obj_prio[kWidth];
    uint8_t obj_prios;               // the priorities that sprites were drawn at, a bit each
    uint8_t obj_blend[kWidth];       // 0: normal; 1-16: bitmap sprite weight; 0xFF: semi-transparent
    bool obj_window[kWidth];         // inside the sprite window
    uint8_t window[kWidth];          // layers (bits 0-4) and effects (bit 5) enabled
    uint16_t composed[kWidth];       // before master brightness
    uint16_t plain[kWidth];          // the same, with the pixels mixed with the layer below left whole (control_words.h)
    uint8_t plain_weight[kWidth];    // their part in the mix, 16: all
    uint8_t dimmed;                  // of 16: how much darker the whole line was made by the effects, `plain` is without it
    bool mixed;                      // one of them at least
    uint8_t alpha3d[kWidth];         // BG0 in 3D mode: 0-31
    bool sprite3d[kWidth];           // BG0 in 3D mode: pixel belongs to a 2D-like 3D sprite
    bool top3d[kWidth];              // the 3D frame is the top layer (excluding 3D sprites)
    bool bg0_3d;
    // HD text: for BG0-3 and the sprites (4), the checked tag of the letter pixel under each
    // pixel, with its ink value (also where the layer itself is transparent).
    uint32_t letter[5][kWidth];
    uint8_t obj_letter_prio[kWidth];  // priority of the sprite that gave letter[4]
};

Scanline g_scan;

// Display capture is armed at line 0 of the frame following the enable.
bool g_capture_on = false;
uint32_t g_last_capture = 0;  // the picture it was last on for (g_picture_number)

// The tag of the letter pixel stored at `src`, if the engine still shows that letter there:
// where the glyph has ink the color index must be the ink's, where it has none it must not
// be the fill's. 0 otherwise.
// Whether the lines drawn now look up letters (text_hd_drawing or the debug view), set at each
// line: without an HD font no letter can be drawn again, and the lookups cost a few percent.
std::atomic<bool> g_find_letters{false};
std::atomic<uint8_t> g_hidden_layers{0};  // gpu2d_hide_layers

// A letter that a dot shows to be drawn over is not on the screen any more: its other dots, that look like it by chance,
// are not it either. By letter, the picture that showed it last; it holds for the rest of that picture and for the next.
std::atomic<uint32_t> g_drawn_over[0x10000];
std::atomic<uint32_t> g_picture_number{10};
std::atomic<bool> g_newly_drawn_over{false};
std::atomic<bool> g_over_window{false};  // text_hd_window, set with g_find_letters

bool drawn_over(uint32_t tag) {
    return g_drawn_over[tag >> 16].load(std::memory_order_relaxed) + 1 >= g_picture_number.load(std::memory_order_relaxed);
}

void forget_kept();
bool noting(bool engine_a);

void find_letters() {
    g_find_letters.store(text_hd_drawing() || text_hd_debug(), std::memory_order_relaxed);
    g_over_window.store(text_hd_window(), std::memory_order_relaxed);
}

bool g_met_letters = false;  // since draw_line cleared it: what a letter shows depends on more than the memory

uint32_t letter_tag(const uint8_t* src, int high_nibble, uint32_t index) {
    if (!g_find_letters.load(std::memory_order_relaxed)) return 0;
    uint32_t tag = text_tag(src, high_nibble);
    if (!tag) return 0;
    g_met_letters = true;
    const TextGlyph& glyph = *text_glyph(tag);
    int value = text_glyph_value(glyph, tag);
    bool same = value ? index == glyph.colors[value] : index != glyph.colors[1];
    if (!g_over_window.load(std::memory_order_relaxed)) return same ? tag | uint32_t(value) << kInkShift : 0;
    if (!same) {
        if (!drawn_over(tag)) g_newly_drawn_over.store(true, std::memory_order_relaxed);
        g_drawn_over[tag >> 16].store(g_picture_number.load(std::memory_order_relaxed), std::memory_order_relaxed);
        return 0;
    }
    return drawn_over(tag) ? 0 : tag | uint32_t(value) << kInkShift;
}

// --- color arithmetic ---------------------------------------------------------------------

uint16_t mix(uint16_t top, uint16_t below, uint32_t wt, uint32_t wb) {
    uint32_t r = 0;
    for (int s = 0; s <= 10; s += 5) {
        uint32_t v = (((top >> s) & 31) * wt + ((below >> s) & 31) * wb) >> 4;
        r |= (v < 31 ? v : 31) << s;
    }
    return uint16_t(r);
}

uint16_t lighten(uint16_t c, uint32_t k) {  // k <= 16
    uint32_t r = 0;
    for (int s = 0; s <= 10; s += 5) {
        uint32_t v = (c >> s) & 31;
        r |= (v + (((31 - v) * k) >> 4)) << s;
    }
    return uint16_t(r);
}

uint16_t dim(uint16_t c, uint32_t k) {  // k <= 16
    uint32_t r = 0;
    for (int s = 0; s <= 10; s += 5) {
        uint32_t v = (c >> s) & 31;
        r |= (v - ((v * k) >> 4)) << s;
    }
    return uint16_t(r);
}

// A translucent 3D pixel over the layer below, by its own alpha (0-30).
uint16_t mix_3d(uint16_t top, uint16_t below, uint32_t alpha) {
    uint32_t r = 0;
    for (int s = 0; s <= 10; s += 5) r |= ((((top >> s) & 31) * (alpha + 1) + ((below >> s) & 31) * (31 - alpha)) >> 5) << s;
    return uint16_t(r);
}

Effects read_effects(const Regs& r) {
    uint16_t cnt = r.h(kBldCnt), alpha = r.h(kBldAlpha);
    Effects fx;
    fx.mode = (cnt >> 6) & 3u;
    fx.targets1 = cnt & 0x3Fu;
    fx.targets2 = (cnt >> 8) & 0x3Fu;
    fx.eva = std::min<uint32_t>(alpha & 31u, 16);
    fx.evb = std::min<uint32_t>((alpha >> 8) & 31u, 16);
    fx.evy = std::min<uint32_t>(r.bld_y() & 31u, 16);
    return fx;
}

// --- backgrounds ----------------------------------------------------------------------

enum class BgType : uint8_t { Off, Text, Affine, Extended, Large };

BgType bg_type(uint32_t dispcnt, int bg) {
    using B = BgType;
    static constexpr BgType kByMode[8][4] = {
        {B::Text, B::Text, B::Text, B::Text},     {B::Text, B::Text, B::Text, B::Affine},
        {B::Text, B::Text, B::Affine, B::Affine}, {B::Text, B::Text, B::Text, B::Extended},
        {B::Text, B::Text, B::Affine, B::Extended}, {B::Text, B::Text, B::Extended, B::Extended},
        {B::Text, B::Off, B::Large, B::Off},      {B::Off, B::Off, B::Off, B::Off},
    };
    return kByMode[dispcnt & 7][bg];
}

uint16_t bg_xpal_color(const Engine& e, int slot, uint32_t entry) {
    return vram_view(e.bg_xpal_area).read16(slot * 0x2000 + entry * 2);
}

// Character and screen base of a BG; engine A adds the DISPCNT offsets.
void bg_bases(const Engine& e, uint32_t dispcnt, uint16_t cnt, uint32_t& chars, uint32_t& map) {
    chars = ((cnt >> 2) & 15u) * 0x4000;
    map = ((cnt >> 8) & 31u) * 0x800;
    if (e.is_a()) {
        chars += ((dispcnt >> 24) & 7u) * 0x10000;
        map += ((dispcnt >> 27) & 7u) * 0x10000;
    }
}

void draw_text_bg(const Engine& e, const Regs& r, int bg, uint32_t line, uint16_t* dst, uint32_t* tags) {
    const VramView& vram = vram_view(e.bg_area);
    const uint32_t dispcnt = r.w(kDispCnt);
    const uint16_t cnt = r.h(kBgCnt + 2 * bg);
    uint32_t chars, map;
    bg_bases(e, dispcnt, cnt, chars, map);
    const uint32_t wmask = (cnt & 0x4000) ? 511 : 255, hmask = (cnt & 0x8000) ? 511 : 255;
    const uint32_t hofs = r.h(kBgHofs + 4 * bg) & 0x1FFu;
    const uint32_t y = (line + (r.h(kBgVofs + 4 * bg) & 0x1FFu)) & hmask;
    const bool c256 = cnt & 0x80;
    const bool xpal = dispcnt & 0x40000000;
    const int slot = (bg < 2 && (cnt & 0x2000)) ? bg + 2 : bg;
    // The map row of this line: 32 entries per 256-pixel screen block, the blocks of a
    // 512-wide map side by side.
    const uint32_t map_row = map + (y >> 8) * ((wmask + 1) >> 8) * 0x800 + ((y & 255) >> 3) * 64;
    const uint32_t tile_bytes = c256 ? 64 : 32, row_bytes = c256 ? 8 : 4;

    // Without letters to look for: a tile's row at a time, `dst` and `tags` being 0 already.
    if (!g_find_letters.load(std::memory_order_relaxed)) {
        const uint8_t* const palette = memory().palette.data() + e.pal_base;
        for (int x = -int(hofs & 7); x < kWidth; x += 8) {
            const uint32_t u = uint32_t(x + int(hofs)) & wmask;
            const uint16_t entry = vram.read16(map_row + (u >> 8) * 0x800 + ((u & 255) >> 3) * 2);
            const uint32_t ty = (entry & 0x800) ? 7 - (y & 7) : y & 7;
            const uint8_t* row = vram.ptr(chars + (entry & 0x3FFu) * tile_bytes + ty * row_bytes);
            if (!row) continue;
            uint64_t dots = 0;  // the first dot in the lowest bits
            static_assert(std::endian::native == std::endian::little);
            if (c256) std::memcpy(&dots, row, 8);
            else std::memcpy(&dots, row, 4);
            if (!dots) continue;
            const uint32_t bits = c256 ? 8 : 4, bank = entry >> 12;
            static constexpr uint8_t kNoPalette[512] = {};
            const uint8_t* colors = !c256 ? palette + bank * 32 : xpal ? vram_view(e.bg_xpal_area).ptr(slot * 0x2000 + bank * 512) : palette;
            if (!colors) colors = kNoPalette;
            uint16_t cut[8];  // a tile over the edge of the screen
            const bool whole = x >= 0 && x + 8 <= kWidth;
            uint16_t* to = whole ? dst + x : cut;
            for (int n = 0, mirror = (entry & 0x400) ? 7 : 0; n < 8; n++, dots >>= bits) {
                const uint32_t index = uint32_t(dots) & (c256 ? 255u : 15u);
                uint16_t color;
                std::memcpy(&color, colors + index * 2, 2);
                to[n ^ mirror] = index ? uint16_t(color | kDrawn) : uint16_t(0);
            }
            for (int n = 0; !whole && n < 8; n++)
                if (x + n >= 0 && x + n < kWidth) dst[x + n] = cut[n];
        }
        return;
    }

    // Map entry state, refreshed at every tile boundary: a tile row lies within one 16 KiB
    // granule, so a pointer to it serves all 8 pixels.
    const uint8_t* row = nullptr;
    bool hflip = false;
    uint32_t bank = 0;
    for (int x = 0; x < kWidth; x++) {
        const uint32_t u = (x + hofs) & wmask;
        if (x == 0 || (u & 7) == 0) {
            const uint16_t entry = vram.read16(map_row + (u >> 8) * 0x800 + ((u & 255) >> 3) * 2);
            const uint32_t ty = (entry & 0x800) ? 7 - (y & 7) : y & 7;
            row = vram.ptr(chars + (entry & 0x3FFu) * tile_bytes + ty * row_bytes);
            hflip = entry & 0x400;
            bank = entry >> 12;
        }
        const uint32_t tx = hflip ? 7 - (u & 7) : u & 7;
        uint32_t index;
        uint16_t color;
        if (c256) {
            const uint8_t* src = row ? row + tx : nullptr;
            index = src ? *src : 0;
            tags[x] = letter_tag(src, 0, index);
            if (!index) continue;
            color = xpal ? bg_xpal_color(e, slot, bank * 256 + index) : palette_at(e.pal_base + index * 2);
        } else {
            const uint8_t* src = row ? row + (tx >> 1) : nullptr;
            const uint8_t pair = src ? *src : 0;
            const int high = tx & 1;
            index = high ? pair >> 4 : pair & 15u;
            tags[x] = letter_tag(src, high, index);
            if (!index) continue;
            color = palette_at(e.pal_base + (bank * 16 + index) * 2);
        }
        dst[x] = color | kDrawn;
    }
}

enum class AffineFormat { Map8, Map16, Bitmap8, Direct };

struct AffineBg {
    const Engine* e;
    const VramView* vram;
    int bg;
    uint32_t chars, map, bitmap;  // bitmap: base of the 8-bit or direct-color bitmap
    uint32_t w, h;
    bool xpal;
};

// Fetches the texel (u, v) of an affine BG into dst/tag; false when transparent.
template <AffineFormat F>
inline bool affine_texel(const AffineBg& a, uint32_t u, uint32_t v, uint16_t& dst, uint32_t& tag) {
    const VramView& vram = *a.vram;
    if constexpr (F == AffineFormat::Direct) {
        uint16_t c = vram.read16(a.bitmap + (v * a.w + u) * 2);
        if (!(c & 0x8000)) return false;
        dst = c | kDrawn;
        return true;
    } else {
        const uint8_t* src;
        uint32_t bank = 0;
        if constexpr (F == AffineFormat::Map8) {
            uint32_t tile = vram.read8(a.map + (v >> 3) * (a.w >> 3) + (u >> 3));
            src = vram.ptr(a.chars + tile * 64 + (v & 7) * 8 + (u & 7));
        } else if constexpr (F == AffineFormat::Map16) {
            uint16_t entry = vram.read16(a.map + ((v >> 3) * (a.w >> 3) + (u >> 3)) * 2);
            uint32_t tx = (entry & 0x400) ? 7 - (u & 7) : u & 7;
            uint32_t ty = (entry & 0x800) ? 7 - (v & 7) : v & 7;
            src = vram.ptr(a.chars + (entry & 0x3FFu) * 64 + ty * 8 + tx);
            bank = entry >> 12;
        } else {
            src = vram.ptr(a.bitmap + v * a.w + u);
        }
        uint32_t index = src ? *src : 0;
        tag = letter_tag(src, 0, index);
        if (!index) return false;
        uint16_t c;
        if (F == AffineFormat::Map16 && a.xpal) c = bg_xpal_color(*a.e, a.bg, bank * 256 + index);
        else c = palette_at(a.e->pal_base + index * 2);
        dst = c | kDrawn;
        return true;
    }
}

template <AffineFormat F>
void affine_scan(const AffineBg& a, int32_t x, int32_t y, int32_t dx, int32_t dy, bool wrap, uint16_t* dst,
                 uint32_t* tags) {
    for (int i = 0; i < kWidth; i++, x += dx, y += dy) {
        uint32_t u = uint32_t(x >> 8), v = uint32_t(y >> 8);
        if (wrap) {
            u &= a.w - 1;
            v &= a.h - 1;
        } else if (u >= a.w || v >= a.h) {  // negative coordinates wrap to large values
            continue;
        }
        affine_texel<F>(a, u, v, dst[i], tags[i]);
    }
}

void draw_affine_bg(const Engine& e, const Regs& r, int bg, BgType type, uint16_t* dst, uint32_t* tags) {
    const uint32_t dispcnt = r.w(kDispCnt);
    const uint16_t cnt = r.h(kBgCnt + 2 * bg);
    const int which = bg - 2;
    const uint32_t size = cnt >> 14;
    AffineBg a;
    a.e = &e;
    a.vram = &vram_view(e.bg_area);
    a.bg = bg;
    bg_bases(e, dispcnt, cnt, a.chars, a.map);
    a.bitmap = ((cnt >> 8) & 31u) * 0x4000;
    a.xpal = dispcnt & 0x40000000;
    AffineFormat format;
    if (type == BgType::Affine) {
        format = AffineFormat::Map8;
        a.w = a.h = 128u << size;
    } else if (type == BgType::Large) {
        format = AffineFormat::Bitmap8;
        a.bitmap = 0;
        a.w = (size & 1) ? 1024 : 512;
        a.h = (size & 1) ? 512 : 1024;
    } else if (!(cnt & 0x80)) {
        format = AffineFormat::Map16;
        a.w = a.h = 128u << size;
    } else {
        format = (cnt & 0x04) ? AffineFormat::Direct : AffineFormat::Bitmap8;
        static constexpr uint32_t kBitmapW[4] = {128, 256, 512, 512}, kBitmapH[4] = {128, 256, 256, 512};
        a.w = kBitmapW[size];
        a.h = kBitmapH[size];
    }
    const int32_t dx = int16_t(r.h(kAffine + 0x10 * which));      // PA
    const int32_t dy = int16_t(r.h(kAffine + 0x10 * which + 4));  // PC
    const bool wrap = cnt & 0x2000;
    const int32_t x = e.ref_x[which], y = e.ref_y[which];
    switch (format) {
        case AffineFormat::Map8: affine_scan<AffineFormat::Map8>(a, x, y, dx, dy, wrap, dst, tags); break;
        case AffineFormat::Map16: affine_scan<AffineFormat::Map16>(a, x, y, dx, dy, wrap, dst, tags); break;
        case AffineFormat::Bitmap8: affine_scan<AffineFormat::Bitmap8>(a, x, y, dx, dy, wrap, dst, tags); break;
        case AffineFormat::Direct: affine_scan<AffineFormat::Direct>(a, x, y, dx, dy, wrap, dst, tags); break;
    }
}

// BG0 showing the 3D frame, which BG0HOFS scrolls horizontally.
void draw_3d_bg(const Regs& r, uint32_t line, Scanline& s) {
    const uint16_t* color = gpu3d_line_color(line);
    const uint8_t* alpha = gpu3d_line_alpha(line);
    const uint8_t* sprite = gpu3d_line_sprite(line);
    const int32_t scroll = int32_t(uint32_t(r.h(kBgHofs)) << 23) >> 23;
    std::memset(s.alpha3d, 31, sizeof s.alpha3d);
    std::memset(s.sprite3d, 0, sizeof s.sprite3d);
    const int first = std::max(0, -scroll), last = std::min(kWidth, kWidth - scroll);
    for (int x = first; x < last; x++) s.bg[0][x] = alpha[x + scroll] ? uint16_t(color[x + scroll] | kDrawn) : uint16_t(0);
    for (int x = first; x < last; x++) s.alpha3d[x] = alpha[x + scroll] ? alpha[x + scroll] : uint8_t(31);
    for (int x = first; sprite && x < last; x++) s.sprite3d[x] = (alpha[x + scroll] != 0) & (sprite[x + scroll] != 0);
}

// --- sprites --------------------------------------------------------------------------

// Byte offset of texel (tx, ty) of a bitmap sprite.
uint32_t bitmap_sprite_texel(bool engine_a, uint32_t dispcnt, uint32_t tile, int32_t w, int32_t tx, int32_t ty) {
    if (dispcnt & 0x40)  // 1D: tiles of 128 or 256 bytes (engine B always uses 128: bit 22 is unused)
        return tile * (128u << (engine_a ? ((dispcnt >> 22) & 1) : 0)) + (ty * w + tx) * 2;
    if (dispcnt & 0x20)  // 2D, 256 pixels wide
        return (tile & 0x1Fu) * 0x10 + (tile & 0x3E0u) * 0x80 + ty * 512 + tx * 2;
    return (tile & 0x0Fu) * 0x10 + (tile & 0x3F0u) * 0x80 + ty * 256 + tx * 2;  // 2D, 128 wide
}

// Byte offset of texel (tx, ty) of a tiled sprite.
uint32_t tiled_sprite_texel(bool one_d, uint32_t shift, bool c256, uint32_t tile, int32_t w, int32_t tx, int32_t ty) {
    const uint32_t in_cell = c256 ? (ty & 7) * 8 + (tx & 7) : (ty & 7) * 4 + (tx & 7) / 2;
    if (one_d) return (tile << shift) + ((ty >> 3) * (w >> 3) + (tx >> 3)) * (c256 ? 64 : 32) + in_cell;
    if (c256) return (tile & ~1u) * 32 + (ty >> 3) * 1024 + (tx >> 3) * 64 + in_cell;
    return tile * 32 + (ty >> 3) * 1024 + (tx >> 3) * 32 + in_cell;
}

// The words over the field's map: in front of its people (priority 1, theirs is 2), the place in the first lines, the
// objective in the last ones.
std::atomic<bool> g_hide_map_words{false};
constexpr uint32_t kSecondOam = 0x400;
bool of_place(uint16_t attr0, uint16_t attr2) { return (attr2 >> 10 & 3) == 1 && (attr0 & 0xFF) >= 8 && (attr0 & 0xFF) <= 11; }
bool of_objective(uint16_t attr0, uint16_t attr2) { return (attr2 >> 10 & 3) == 1 && (attr0 & 0xFF) >= 160 && (attr0 & 0xFF) < 192; }

// [shape][size] = {width, height}
constexpr uint8_t kDims[3][4][2] = {
    {{8, 8}, {16, 16}, {32, 32}, {64, 64}},
    {{16, 8}, {32, 8}, {32, 16}, {64, 32}},
    {{8, 16}, {8, 32}, {16, 32}, {32, 64}},
};

void draw_sprites(const Engine& e, const Regs& r, uint32_t line, Scanline& s) {
    const uint32_t dispcnt = r.w(kDispCnt);
    const VramView& vram = vram_view(e.obj_area);
    uint32_t shift = 5 + ((dispcnt >> 20) & 3);
    if (!e.is_a() && shift > 7) shift = 7;
    const bool one_d = dispcnt & 0x10;
    const bool xpal = dispcnt & 0x80000000;
    const uint32_t obj_pal = e.pal_base + 0x200;
    const bool no_words = !e.is_a() && g_hide_map_words.load(std::memory_order_relaxed);

    for (int n = 0; n < 128; n++) {
        const uint32_t at = e.oam_base + n * 8;
        const uint16_t attr0 = oam_at(at), attr1 = oam_at(at + 2), attr2 = oam_at(at + 4);
        const bool rotated = attr0 & 0x100, flag9 = attr0 & 0x200;
        if (!rotated && flag9) continue;  // hidden
        if (no_words && (of_place(attr0, attr2) || of_objective(attr0, attr2))) continue;
        const uint32_t shape = attr0 >> 14;
        if (shape == 3) continue;
        const int32_t w = kDims[shape][attr1 >> 14][0], h = kDims[shape][attr1 >> 14][1];
        const bool doubled = rotated && flag9;
        const int32_t box_w = doubled ? w * 2 : w, box_h = doubled ? h * 2 : h;
        const int32_t row = (line - (attr0 & 0xFFu)) & 0xFF;
        if (row >= box_h) continue;

        const uint32_t kind = (attr0 >> 10) & 3;  // 0 normal, 1 semi-transparent, 2 window, 3 bitmap
        uint8_t weight = 0;
        if (kind == 1) {
            weight = 0xFF;  // BLDALPHA decides
        } else if (kind == 3) {
            const uint8_t a = uint8_t(attr2 >> 12);
            if (!a) continue;
            weight = uint8_t(a + 1);
        }
        int32_t left = attr1 & 0x1FF;
        if (left >= 256) left -= 512;
        const uint8_t prio = (attr2 >> 10) & 3;
        const uint32_t tile = attr2 & 0x3FF;
        const uint32_t bank = attr2 >> 12;
        const bool c256 = attr0 & 0x2000;

        int32_t pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        if (rotated) {
            const uint32_t m = e.oam_base + ((attr1 >> 9) & 31u) * 32;
            pa = int16_t(oam_at(m + 6));
            pb = int16_t(oam_at(m + 14));
            pc = int16_t(oam_at(m + 22));
            pd = int16_t(oam_at(m + 30));
        }
        const bool hflip = attr1 & 0x1000, vflip = attr1 & 0x2000;

        const int32_t first = std::max(0, -left), last = std::min(box_w, kWidth - left);
        for (int32_t bx = first; bx < last; bx++) {
            const int32_t x = left + bx;
            int32_t tx, ty;
            if (rotated) {
                const int32_t cx = bx - box_w / 2, cy = row - box_h / 2;
                tx = ((pa * cx + pb * cy) >> 8) + w / 2;
                ty = ((pc * cx + pd * cy) >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
            } else {
                tx = hflip ? w - 1 - bx : bx;
                ty = vflip ? h - 1 - row : row;
            }

            uint16_t color;
            if (kind == 3) {
                color = vram.read16(bitmap_sprite_texel(e.is_a(), dispcnt, tile, w, tx, ty));
                if (!(color & 0x8000)) continue;
            } else {
                const uint8_t* src = vram.ptr(tiled_sprite_texel(one_d, shift, c256, tile, w, tx, ty));
                uint32_t index = src ? *src : 0;
                const int high = c256 ? 0 : tx & 1;
                if (!c256) index = high ? index >> 4 : index & 15u;
                if (kind != 2 && (!s.letter[4][x] || s.obj_letter_prio[x] > prio)) {
                    if (const uint32_t tag = letter_tag(src, high, index)) {
                        s.letter[4][x] = tag;
                        s.obj_letter_prio[x] = prio;
                    }
                }
                if (!index) continue;
                if (kind == 2) {
                    s.obj_window[x] = true;
                    continue;
                }
                if (!c256) color = palette_at(obj_pal + (bank * 16 + index) * 2);
                else if (xpal) color = vram_view(e.obj_xpal_area).read16((bank * 256 + index) * 2);
                else color = palette_at(obj_pal + index * 2);
            }
            // Lower OAM entries win at equal priority.
            if ((s.obj[x] & kDrawn) && s.obj_prio[x] <= prio) continue;
            s.obj[x] = color | kDrawn;
            s.obj_prio[x] = prio;
            s.obj_prios |= uint8_t(1u << prio);
            s.obj_blend[x] = weight;
        }
    }
}

// --- windows --------------------------------------------------------------------------

// Window bounds: start in the high byte, end (excluded) in the low one; a start past the
// end wraps around.
bool inside(uint32_t pos, uint16_t bounds) {
    const uint32_t start = bounds >> 8, end = bounds & 0xFF;
    if (start <= end) return pos >= start && pos < end;
    return pos >= start || pos < end;
}

void compute_windows(const Regs& r, uint32_t dispcnt, uint32_t line, Scanline& s) {
    if (!(dispcnt & 0xE000)) {
        std::memset(s.window, 0x3F, sizeof s.window);
        return;
    }
    const uint16_t win_in = r.h(kWinIn), win_out = r.h(kWinOut);
    std::memset(s.window, win_out & 0x3F, sizeof s.window);
    if ((dispcnt & 0x9000) == 0x9000) {  // sprite window, with sprites on
        const uint8_t obj_set = (win_out >> 8) & 0x3F;
        for (int x = 0; x < kWidth; x++)
            if (s.obj_window[x]) s.window[x] = obj_set;
    }
    // Window 1, then window 0 over it.
    for (int w = 1; w >= 0; w--) {
        if (!(dispcnt & (0x2000u << w)) || !inside(line, r.h(kWinV + 2 * w))) continue;
        const uint16_t hb = r.h(kWinH + 2 * w);
        const uint8_t set = (win_in >> (8 * w)) & 0x3F;
        for (int x = 0; x < kWidth; x++)
            if (inside(x, hb)) s.window[x] = set;
    }
}

// Window mask for widescreen side columns next to `edge_x` (0 or 255): excludes sprite windows
// (s.obj_window) so a sprite window touching the 4:3 border never smears across the widened sides.
uint8_t edge_side_window(const Regs& r, uint32_t dispcnt, uint32_t line, int edge_x) {
    if (!(dispcnt & 0xE000)) return 0x3F;
    const uint16_t win_in = r.h(kWinIn), win_out = r.h(kWinOut);
    uint8_t win = uint8_t(win_out & 0x3F);
    for (int w = 1; w >= 0; w--) {
        if (!(dispcnt & (0x2000u << w)) || !inside(line, r.h(kWinV + 2 * w))) continue;
        if (inside(uint32_t(edge_x), r.h(kWinH + 2 * w))) win = uint8_t((win_in >> (8 * w)) & 0x3F);
    }
    return win;
}

// --- composition ----------------------------------------------------------------------

// The backgrounds shown on a line, in drawing order (by priority, then by number), worked
// out once per line.
struct DrawOrder {
    int count = 0;
    uint8_t bg[4], prio[4];

    DrawOrder(const bool* shown, const uint8_t* priority, bool without_bg0) {
        for (uint8_t p = 0; p < 4; p++) {
            for (uint8_t b = without_bg0 ? 1 : 0; b < 4; b++) {
                if (!shown[b] || priority[b] != p) continue;
                bg[count] = b;
                prio[count] = p;
                count++;
            }
        }
    }
};

void read_bg_priorities(const Regs& r, uint8_t* prio) {
    for (int bg = 0; bg < 4; bg++) prio[bg] = r.h(kBgCnt + 2 * bg) & 3;
}

// The two highest layers at x (top first), the backdrop filling in. At each priority the
// sprite pixel comes before the backgrounds.
inline void top_two(const Scanline& s, const DrawOrder& order, uint16_t backdrop, int x, uint16_t* color,
                    int* layer, uint8_t* key) {
    const uint8_t allowed = s.window[x];
    int n = 0;
    int sprite = ((s.obj[x] & kDrawn) && (allowed & 0x10)) ? s.obj_prio[x] : 4;  // 4: none
    auto take_sprite = [&] {
        color[n] = s.obj[x] & kRgb;
        layer[n] = kSprites;
        key[n] = uint8_t(sprite * 6);
        n++;
        sprite = 4;
    };
    for (int i = 0; i < order.count && n < 2; i++) {
        const int p = order.prio[i];
        if (sprite <= p) {
            take_sprite();
            if (n == 2) break;
        }
        const int bg = order.bg[i];
        const uint16_t c = s.bg[bg][x];
        if ((c & kDrawn) && (allowed >> bg & 1)) {
            color[n] = c & kRgb;
            layer[n] = bg;
            key[n] = uint8_t(p * 6 + 1 + bg);
            n++;
        }
    }
    if (n < 2 && sprite < 4) take_sprite();
    for (; n < 2; n++) {
        color[n] = backdrop;
        layer[n] = kBackdrop;
        key[n] = kBackdropKey;
    }
}

// The tag of the letter at x when its layer is on top there (drawn, or transparent but
// tagged, over every drawn layer); *layer receives that layer.
uint32_t letter_on_top(const Scanline& s, const DrawOrder& order, int x, int* layer) {
    const uint8_t allowed = s.window[x];
    const bool obj_drawn = s.obj[x] & kDrawn;
    int sprite = 4;  // the sprites' priority here, drawn or tagged; 4: none
    if (allowed & 0x10) {
        if (obj_drawn) sprite = s.obj_prio[x];
        else if (s.letter[4][x]) sprite = s.obj_letter_prio[x];
    }
    auto sprite_letter = [&]() -> uint32_t {
        *layer = kSprites;
        // A drawn sprite pixel hides the letter of a sprite at another priority.
        if (obj_drawn && s.obj_prio[x] != s.obj_letter_prio[x]) return 0;
        return s.letter[4][x];
    };
    for (int i = 0; i < order.count; i++) {
        if (sprite <= order.prio[i]) return sprite_letter();
        const int bg = order.bg[i];
        if (!(allowed >> bg & 1)) continue;
        if ((s.bg[bg][x] & kDrawn) || s.letter[bg][x]) {
            *layer = bg;
            return s.letter[bg][x];
        }
    }
    return sprite < 4 ? sprite_letter() : 0;
}

// The color special effects applied to the top two layers of a pixel.
inline uint16_t apply_effects(const Effects& fx, const uint16_t* color, const int* layer, uint8_t allowed,
                              bool bg0_3d, uint32_t alpha3d, uint8_t obj_blend) {
    const bool below_ok = fx.targets2 >> layer[1] & 1;
    if (layer[0] == 0 && bg0_3d && alpha3d < 31 && below_ok) return mix_3d(color[0], color[1], alpha3d);
    if (layer[0] == kSprites && obj_blend && below_ok) {
        if (obj_blend == 0xFF) return mix(color[0], color[1], fx.eva, fx.evb);
        return mix(color[0], color[1], obj_blend, 16 - obj_blend);
    }
    if ((allowed & 0x20) && (fx.targets1 >> layer[0] & 1)) {
        switch (fx.mode) {
            case 1:
                if (below_ok) return mix(color[0], color[1], fx.eva, fx.evb);
                break;
            case 2: return lighten(color[0], fx.evy);
            case 3: return dim(color[0], fx.evy);
        }
    }
    return color[0];
}

// The part (of 16) of the top layer in a pixel that apply_effects mixes with the one below; 16: not mixed.
inline uint32_t mix_weight(const Effects& fx, const int* layer, uint8_t allowed, uint8_t obj_blend) {
    if (!(fx.targets2 >> layer[1] & 1)) return 16;
    if (layer[0] == kSprites && obj_blend) return obj_blend == 0xFF ? fx.eva : obj_blend;
    return (allowed & 0x20) && fx.mode == 1 && (fx.targets1 >> layer[0] & 1) ? fx.eva : 16;
}

void compose_line(const Engine& e, const Regs& r, Scanline& s, const bool* shown) {
    const Effects fx = read_effects(r);
    uint8_t prio[4];
    read_bg_priorities(r, prio);
    const DrawOrder order(shown, prio, false);
    line_layers::Line line;
    for (int p = 3, i = order.count - 1; p >= 0; p--) {
        for (; i >= 0 && order.prio[i] == p; i--) line.layer[line.layers++] = {s.bg[order.bg[i]], uint16_t(1u << order.bg[i]), -1};
        if (s.obj_prios >> p & 1) line.layer[line.layers++] = {s.obj, line_layers::kSpritesBit, int8_t(p)};
    }
    line.backdrop = palette_at(e.pal_base) & kRgb;
    line.bg0_3d = s.bg0_3d;
    line.obj_prio = s.obj_prio, line.obj_blend = s.obj_blend, line.window = s.window;
    line.alpha3d = s.alpha3d, line.sprite3d = s.sprite3d;
    line.mode = fx.mode, line.targets1 = fx.targets1, line.targets2 = fx.targets2;
    line.eva = fx.eva, line.evb = fx.evb, line.evy = fx.evy;
    line_layers::Made made{s.composed, s.plain, s.plain_weight, s.top3d, false, false};
    line_layers::put_together(line, kWidth, made);
    s.mixed = made.mixed;
    s.dimmed = 0;
    if (made.dimmed && !s.mixed && fx.evy > 0 && fx.evy < 16) {  // `plain`: as it was before
        s.dimmed = uint8_t(fx.evy);
        line.mode = 0, line.targets2 = 0;
        uint16_t composed[kWidth];
        line_layers::Made before{composed, s.plain, s.plain_weight, s.top3d, false, false};
        line_layers::put_together(line, kWidth, before);
    }
    if (text_hd_debug()) {  // tagged pixels: red with ink value 1, green with 2/3, tinted without ink
        for (int x = 0; x < kWidth; x++) {
            int layer;
            const uint32_t tag = letter_on_top(s, order, x, &layer);
            if (!tag) continue;
            const uint32_t ink = ink_of(tag);
            s.composed[x] = ink == 1 ? 0x001F : ink ? 0x03E0 : uint16_t(((s.composed[x] >> 1) & 0x3DEF) | 0x5000);
        }
    }
}

// --- display capture --------------------------------------------------------------------

void capture(uint32_t line, const uint16_t* source_a) {
    uint8_t* io = memory().io.data();
    const uint32_t cnt = load32(io + kDispCapCnt);
    static constexpr uint32_t kCapW[4] = {128, 256, 256, 256}, kCapH[4] = {128, 64, 128, 192};
    const uint32_t size = (cnt >> 20) & 3;
    if (line >= kCapH[size]) return;
    uint8_t* dst = vram_lcdc_bank((cnt >> 16) & 3);
    if (!dst) return;
    const uint32_t width = kCapW[size];
    const uint32_t source = (cnt >> 29) & 3;  // 0: A, 1: B, 2/3: blended
    const uint32_t eva = std::min<uint32_t>(cnt & 31u, 16), evb = std::min<uint32_t>((cnt >> 8) & 31u, 16);
    const bool b_from_fifo = cnt & (1u << 25);
    const uint8_t* b_bank = b_from_fifo ? nullptr : vram_lcdc_bank((load32(io + kDispCnt) >> 18) & 3);
    const uint32_t read_at = ((cnt >> 26) & 3) * 0x8000 + line * 512;
    const uint32_t write_at = ((cnt >> 18) & 3) * 0x8000 + line * width * 2;

    for (uint32_t x = 0; x < width; x++) {
        const uint16_t a = source_a[x];
        uint16_t b = 0;
        if (b_bank) {
            const uint32_t o = (read_at + x * 2) & 0x1FFFF;
            b = uint16_t(b_bank[o] | b_bank[o + 1] << 8);
        }
        uint16_t value;
        if (source == 0) {
            value = a;
        } else if (source == 1) {
            value = b;
        } else {
            const uint32_t wa = (a & kDrawn) ? eva : 0, wb = (b & kDrawn) ? evb : 0;
            value = mix(a, b, wa, wb) | ((wa | wb) ? kDrawn : 0);
        }
        const uint32_t o = (write_at + x * 2) & 0x1FFFF;
        dst[o] = uint8_t(value);
        dst[o + 1] = uint8_t(value >> 8);
    }
    kept2d::changes.written(uint32_t(dst - memory().vram.data()), 0x20000);
    if (line + 1 == kCapH[size]) store32(io + kDispCapCnt, cnt & ~0x80000000u);  // done
}

// --- output ---------------------------------------------------------------------------

// Precomputed BGR555 -> 0x00RRGGBB lookup table (128 KiB in .rodata, zero startup init).
constexpr std::array<uint32_t, 32768> make_bgr555_to_argb_lut() {
    std::array<uint32_t, 32768> lut{};
    for (uint32_t c = 0; c < 32768; ++c) {
        const uint32_t r = c & 31u;
        const uint32_t g = (c >> 5) & 31u;
        const uint32_t b = (c >> 10) & 31u;
        lut[c] = ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
    }
    return lut;
}
constexpr std::array<uint32_t, 32768> kBgr555ToArgb = make_bgr555_to_argb_lut();
static_assert(kBgr555ToArgb[0x0000] == 0x000000u && kBgr555ToArgb[0x7FFF] == 0xFFFFFFu &&
              kBgr555ToArgb[0x001F] == 0xFF0000u && kBgr555ToArgb[0x03E0] == 0x00FF00u &&
              kBgr555ToArgb[0x7C00] == 0x0000FFu);

inline uint32_t expand(uint16_t c, bool top3d) {
    return (top3d ? 0xFF000000u : 0u) | kBgr555ToArgb[c & 0x7FFFu];
}

// Master brightness, then 32-bit pixels with the 3D mask in the alpha byte.
void emit(uint16_t bright, const uint16_t* colors, const bool* top3d, int count, uint32_t* dst) {
    const uint32_t k = std::min<uint32_t>(bright & 31u, 16);
    const uint32_t mode = k ? (bright >> 14) : 0u;
    const int eights = count & ~7;
    line_layers::to_screen(colors, top3d, eights, mode, k, dst);
    colors += eights, top3d += eights, dst += eights, count -= eights;
    switch (mode) {
        case 1:
            for (int i = 0; i < count; i++) dst[i] = expand(lighten(colors[i] & kRgb, k), top3d[i]);
            break;
        case 2:
            for (int i = 0; i < count; i++) dst[i] = expand(dim(colors[i] & kRgb, k), top3d[i]);
            break;
        default:
            for (int i = 0; i < count; i++) dst[i] = expand(colors[i] & kRgb, top3d[i]);
            break;
    }
}

// --- the enlarged picture -------------------------------------------------------------

// Fills line.letters for the pixels whose top layer is a letter with an HD version: the
// color of every value of the glyph. The value the native pixel has is its color as shown;
// the others come from the nearest pixel of the same letter on the line that shows them (so
// the effects, the game's palette and what is under the letter follow). A value no pixel of
// the letter shows here is left undrawn (kNoColor): a letter the game hides by its colors,
// the HD glyph overhanging the game's by a row. True when the line has any.
bool note_letters(Engine& e, const Regs& r, const Scanline& s, const bool* shown, BigLine& line) {
    uint32_t tags = 0;  // most lines have no letter at all
    for (const auto& of_layer : s.letter)
        for (const uint32_t tag : of_layer) tags |= tag;
    if (!tags) return false;
    uint8_t prio[4];
    read_bg_priorities(r, prio);
    const DrawOrder order(shown, prio, false);
    bool any = false;
    for (int x = 0; x < kWidth; x++) {
        int layer = 0;
        const uint32_t tag = letter_on_top(s, order, x, &layer);
        const bool hd = tag && text_hd_followed(tag);
        line.letters[x].tag = hd ? tag : 0;
        any |= hd;
    }
    if (!any) return false;
    for (int x = 0, name_x = -kWidth, name_glyph = 0; x < kWidth; x++) {
        BigLetter& here = line.letters[x];
        if (!here.tag) continue;
        const uint32_t own = ink_of(here.tag), id = here.tag >> 16;
        if (text_glyph(here.tag)->font == TextFont::Picture) {
            // The picture of a name is two glyphs side by side, and what is behind it can be far from the dot: its
            // colors are looked for once over all its width, then where it was last seen, as the tail of a letter drawn
            // again can be on a line where the game's picture has none of it.
            NameColors& name = e.name_colors[(id >> 1) % std::size(e.name_colors)];
            const int start = x - int(here.tag & 0x3F) - int(id & 1) * kNamePictureHalf;
            if (start != name_x || int(id | 1) != name_glyph) {
                name_x = start, name_glyph = int(id | 1);
                if (name.glyph != (id | 1)) {
                    name.glyph = id | 1;
                    std::fill(std::begin(name.color), std::end(name.color), kNoColor);
                }
                for (int nx = std::max(start, 0); nx < std::min(start + 2 * kNamePictureHalf, kWidth); nx++) {
                    const uint32_t t = line.letters[nx].tag;
                    if (t && (t >> 16 | 1) == (id | 1)) name.color[ink_of(t)] = s.composed[nx] & kRgb;
                }
            }
            std::copy(std::begin(name.color), std::end(name.color), here.color);
            here.color[own] = s.composed[x] & kRgb;
            continue;
        }
        for (uint32_t v = 0; v < 4; v++) {
            if (v == own) {
                here.color[v] = s.composed[x] & kRgb;
                continue;
            }
            here.color[v] = kNoColor;
            // Nearest first, the left neighbor before the right one.
            for (int d = 1; d <= 6; d++) {
                int hit = -1;
                for (int nx : {x - d, x + d}) {
                    if (nx < 0 || nx >= kWidth) continue;
                    const uint32_t t = line.letters[nx].tag;
                    if (t && t >> 16 == id && ink_of(t) == v) {
                        hit = nx;
                        break;
                    }
                }
                if (hit >= 0) {
                    here.color[v] = s.composed[hit] & kRgb;
                    break;
                }
            }
            // The letter goes over the window: what is under it is always needed.
            for (int d = 1; v == 0 && here.color[0] == kNoColor && d <= 12 && text_hd_window(); d++) {
                for (int nx : {x - d, x + d}) {
                    if (nx < 0 || nx >= kWidth || (line.letters[nx].tag && ink_of(line.letters[nx].tag))) continue;
                    here.color[0] = s.composed[nx] & kRgb;
                    break;
                }
            }
        }
    }
    return true;
}

// The value of the letter there; with its letter over the window (text_hd_window), what is under it.
int letter_value(uint32_t tag, float fx, float fy) {
    WindowGlyph known;
    if (text_hd_window() && text_window_glyph(*text_glyph(tag), known)) return 0;
    return text_hd_value(tag, fx, fy);
}

// Writes down what the enlarged picture needs of this line (see BigLine). `same`: all of it but the 3D is what it
// was in the last frame, and is there already.
void note_line(Engine& e, const Regs& r, uint32_t y, const Scanline& s, const bool* shown, bool layered, bool same = false) {
    if (e.big_lines.size() != size_t(kHeight)) {
        e.big_lines.resize(kHeight);
        forget_kept();
        same = false;
    }
    BigLine& line = e.big_lines[y];
    line.with_3d = layered && s.bg0_3d && shown[0];
    line.with_text = layered && g_find_letters.load(std::memory_order_relaxed) && note_letters(e, r, s, shown, line);
    line.bright = r.bright();
    if (line.with_text) e.big_frame = true;
    if (!line.with_3d) {
        e.side_window_valid[y] = false;
        return;
    }
    e.big_frame = true;
    if (same) return;
    const uint32_t dispcnt = r.w(kDispCnt);
    e.side_window[y][0] = edge_side_window(r, dispcnt, y, 0);
    e.side_window[y][1] = edge_side_window(r, dispcnt, y, kWidth - 1);
    e.side_window_valid[y] = true;
    uint8_t prio[4];
    read_bg_priorities(r, prio);
    line.bg0_shown = shown[0];
    line.bg0_key = uint8_t(prio[0] * 6 + 1);
    line.bg0_hofs = int32_t(uint32_t(r.h(kBgHofs)) << 23) >> 23;
    line.fx = read_effects(r);
    const uint16_t backdrop = palette_at(e.pal_base) & kRgb;
    const DrawOrder order(shown, prio, true);
    for (int x = 0; x < kWidth; x++) {
        BigPixel& p = line.px[x];
        int layer[2];
        top_two(s, order, backdrop, x, p.color, layer, p.key);
        p.layer[0] = uint8_t(layer[0]);
        p.layer[1] = uint8_t(layer[1]);
        p.window = s.window[x];
        p.obj_blend = s.obj_blend[x];
    }
}

// The HD letters of a line without 3D, drawn over its enlarged native rows.
void draw_big_letters(const BigLine& line, int scale, uint32_t* rows, int width) {
    for (int x = 0; x < kWidth; x++) {
        const BigLetter& l = line.letters[x];
        if (!l.tag) continue;
        for (int sy = 0; sy < scale; sy++) {
            uint32_t* dst = rows + size_t(sy) * width + x * scale;
            const float fy = (float(sy) + 0.5f) / float(scale);
            for (int sx = 0; sx < scale; sx++) {
                const int v = letter_value(l.tag, (float(sx) + 0.5f) / float(scale), fy);
                if (v < 0 || l.color[v] == kNoColor) continue;
                const bool top3d = false;
                emit(line.bright, &l.color[v], &top3d, 1, dst + sx);
            }
        }
    }
}

// A side column beside a full page is black; beside a menu it keeps what is behind the 3D engine's 2D,
// not the end of a line that goes on past the DS's screen. `black`: what is behind is a picture, black there;
// a curtain in front of it and the fades still go over the sides.
void clear_side(BigPixel& side, uint8_t bg0_key, bool black) {
    for (int i = 0; i < 2 && black; i++) {
        if (side.key[i] > bg0_key) side.color[i] = 0;
    }
    if (gpu3d_page_shown()) side = kBlackSide;
    else if (gpu3d_menu_shown()) side.window &= uint8_t(~1u);
}

// The `scale` rows of native line y in the enlarged picture. `margin` widescreen columns
// (native) come on each side of the 256 of the line (see gpu3d_set_widescreen). `keep_overlay`
// is true only for full-screen uniform 2D fades or top/bottom black letterbox bars
// (widescreen.h, compute_keep_overlay); other 2D layers in front of 3D stay 4:3.
// The 3D frame has `fine` times fewer pixels each way than the picture (1 but when the 2D is redrawn).
void build_big_line(Engine& e, uint32_t y, int scale, int fine, int margin, bool keep_overlay, bool black_sides) {
    const int width = (kWidth + 2 * margin) * scale;
    const int left = margin * scale;  // first column of the 4:3 part
    uint32_t* rows = e.big.data() + size_t(y) * scale * width;
    const BigLine& line = e.big_lines[y];

    if (!line.with_3d) {  // the native line, enlarged
        const uint32_t* src = e.screen + y * kWidth;
        if (left > 0) {
            const uint32_t side = non_3d_side_pixel(src, kWidth);
            std::fill_n(rows, left, side);
            std::fill_n(rows + left + kWidth * scale, left, side);
        }
        for (int x = 0; x < kWidth; x++) std::fill_n(rows + left + x * scale, scale, src[x]);
        for (int sy = 1; sy < scale; sy++) std::memcpy(rows + size_t(sy) * width, rows, size_t(width) * sizeof *rows);
        if (line.with_text) draw_big_letters(line, scale, rows + left, width);
        return;
    }

    const int scale3d = scale / fine, width3d = width / fine;
    const int32_t scroll = line.bg0_hofs * scale3d;
    constexpr int kMaxWidth = (kWidth + 2 * kUltrawideMargin) * kMax3dScale;
    uint16_t colors[kMaxWidth];
    bool top3d[kMaxWidth];
    BigPixel sides[2] = {};
    if (margin > 0) {
        const uint16_t backdrop = line_backdrop(line, kWidth, palette_at(e.pal_base) & kRgb);
        sides[0] = side_pixel(line.px[0], line.bg0_key, backdrop, keep_overlay);
        sides[1] = side_pixel(line.px[kWidth - 1], line.bg0_key, backdrop, keep_overlay);
        if (e.side_window_valid[y]) {
            sides[0].window = e.side_window[y][0];
            sides[1].window = e.side_window[y][1];
        }
        for (BigPixel& side : sides) clear_side(side, line.bg0_key, black_sides);
    }
    for (int sy = 0; sy < scale; sy++) {
        const uint32_t row3d = y * scale3d + sy / fine;
        const uint16_t* color3d = gpu3d_hi_row_color(row3d);
        const uint8_t* alpha3d = gpu3d_hi_row_alpha(row3d);
        const uint8_t* sprite3d = gpu3d_hi_row_sprite(row3d);
        int out = 0;
        for (int x = -margin; x < kWidth + margin; x++) {
            const BigPixel& p = x < 0 ? sides[0] : x >= kWidth ? sides[1] : line.px[x];
            const bool bg0_allowed = line.bg0_shown && (p.window & 1);
            if (!bg0_allowed || line.bg0_key >= p.key[1]) {
                const uint16_t color[2] = {p.color[0], p.color[1]};
                const int layer[2] = {p.layer[0], p.layer[1]};
                const uint16_t base = apply_effects(line.fx, color, layer, p.window, true, 31, p.obj_blend);
                std::fill_n(colors + out, scale, base);
                std::fill_n(top3d + out, scale, false);
                out += scale;
                continue;
            }
            const bool bg0_top = line.bg0_key < p.key[0];
            for (int sx = 0; sx < scale; sx++, out++) {
                uint16_t color[2] = {p.color[0], p.color[1]};
                int layer[2] = {p.layer[0], p.layer[1]};
                const int32_t src = out / fine + scroll;
                uint32_t alpha = 31;
                bool sprite = false;
                if (src >= 0 && src < width3d && alpha3d[src]) {
                    alpha = alpha3d[src];
                    sprite = sprite3d && sprite3d[src];
                    const uint16_t c = color3d[src] & kRgb;
                    if (bg0_top) {
                        color[1] = color[0];
                        layer[1] = layer[0];
                        color[0] = c;
                        layer[0] = 0;
                    } else {
                        color[1] = c;
                        layer[1] = 0;
                    }
                }
                colors[out] = apply_effects(line.fx, color, layer, p.window, true, alpha, p.obj_blend);
                // A 3D sprite (gpu3d.cpp, looks_like_sprite) counts as 2D for the host's passes.
                top3d[out] = layer[0] == 0 && !sprite;
            }
        }
        if (line.with_text) {  // the HD letters over the 3D sub-row
            const float fy = (float(sy) + 0.5f) / float(scale);
            for (int x = 0; x < kWidth; x++) {
                const BigLetter& l = line.letters[x];
                if (!l.tag) continue;
                const uint32_t own = ink_of(l.tag);
                for (int sx = 0; sx < scale; sx++) {
                    const int v = letter_value(l.tag, (float(sx) + 0.5f) / float(scale), fy);
                    if (v < 0 || uint32_t(v) == own || l.color[v] == kNoColor) continue;
                    colors[left + x * scale + sx] = l.color[v];
                    top3d[left + x * scale + sx] = false;
                }
            }
        }
        emit(line.bright, colors, top3d, width, rows + size_t(sy) * width);
    }
}

// --- the 2D redrawn (art2d.h) ---------------------------------------------------------------

bool g_redraw = false;
bool g_keep_all = false;  // gpu2d_keep_frame: every line writes down all a picture can be made from
uint32_t g_kept_lines = 0;  // of the frame being drawn, since its line 0, while g_keep_all

// How many pixels of the redrawn picture make one of the 3D frame, each way: the outlines need at least 4 for one
// of the DS to look like lines.
int redraw_fine(int scale3d) { return g_redraw ? (scale3d + 3) / scale3d : 1; }

// Keeps the layers of a line.
void keep_layers(Engine& e, const Regs& r, uint32_t y, const Scanline& s, const bool* shown, bool layered) {
    if (!e.redraw) e.redraw = std::make_unique<Redraw>();
    Redraw& d = *e.redraw;
    Redraw::Line& line = d.lines[y];
    if (g_redraw) e.big_frame = true;
    std::memset(static_cast<void*>(&line), 0, sizeof line);  // compared as bytes
    line.layered = layered;
    line.bright = r.bright();
    for (int bg = 0; bg < 4; bg++) {
        if (layered && shown[bg] && !(bg == 0 && s.bg0_3d)) std::memcpy(d.layer[bg].row(int(y)), s.bg[bg], sizeof s.bg[bg]);
        else std::memset(d.layer[bg].row(int(y)), 0, sizeof s.bg[bg]);
    }
    if (!layered) {
        std::memset(d.layer[kSprites].row(int(y)), 0, sizeof s.obj);
        return;
    }
    line.fx = read_effects(r);
    line.backdrop = palette_at(e.pal_base) & kRgb;
    line.bg0_3d = s.bg0_3d;
    line.bg0_hofs = int32_t(uint32_t(r.h(kBgHofs)) << 23) >> 23;
    for (int bg = 0; bg < 4; bg++) line.shown |= uint8_t(shown[bg] << bg);
    read_bg_priorities(r, line.prio);
    std::memcpy(d.layer[kSprites].row(int(y)), s.obj, sizeof s.obj);
    for (int x = 0; x < kWidth; x++) line.obj_prio[x] = s.obj[x] ? s.obj_prio[x] : 0;  // stale where nothing is drawn
    std::memcpy(line.obj_blend, s.obj_blend, sizeof s.obj_blend);
    std::memcpy(line.window, s.window, sizeof s.window);
}

// What a layer shows at a pixel: its own, or what comes in from a neighbour.
struct Shown {
    uint16_t color;  // kDrawn | color, or 0
    uint8_t prio, blend;
};

// A pixel some layer's outline cuts, and all it can show: made of the choices of one or two cut layers, each its own
// pixel then what comes in at its cut corners.
struct CutPixel {
    struct Side {
        int layer = 0, count = 1;
        art2d::Corners corners = 0;
        Shown shows[5];
    };
    Shown at[Redraw::kLayers];
    Side side[2];
    int picked = 0;

    // What the layers show with choice j of the second cut layer and i of the first.
    void choose(int j, int i, Shown (&now)[Redraw::kLayers]) const {
        std::copy(std::begin(at), std::end(at), now);
        if (picked == 2) now[side[1].layer] = side[1].shows[j];
        now[side[0].layer] = side[0].shows[i];
    }
};

// False where the picture is not cut.
bool find_cut_pixel(const Redraw& d, int y, int x, const DrawOrder& order, const bool* shown, CutPixel& out) {
    const Redraw::Line& line = d.lines[size_t(y)];
    const uint8_t allowed = line.window[x];
    Shown (&at)[Redraw::kLayers] = out.at;
    art2d::Corners corners[Redraw::kLayers];
    uint32_t cut = 0;
    for (int l = 0; l < Redraw::kLayers; l++) {
        const bool on = l == kSprites ? (allowed & 0x10) != 0 : shown[l] && (allowed >> l & 1);
        at[l] = {uint16_t(on ? d.layer[l].row(y)[x] : 0), 0, 0};
        corners[l] = on && d.layer[l].any(y) ? d.layer[l].corners(y)[x] : art2d::Corners(0);
        if (corners[l]) cut |= 1u << l;
    }
    if (!cut) return false;
    at[kSprites].prio = line.obj_prio[x];
    at[kSprites].blend = line.obj_blend[x];
    // What comes in at each corner of a layer.
    auto coming = [&](int l, int corner) -> Shown {
        const bool row = art2d::from_row(corners[l], corner);
        const int nx = row ? x : x + art2d::side_x(corner), ny = row ? y + art2d::side_y(corner) : y;
        const Redraw::Line& there = d.lines[size_t(ny)];
        return {d.layer[l].row(ny)[nx], l == kSprites ? there.obj_prio[nx] : uint8_t(0),
                l == kSprites ? there.obj_blend[nx] : uint8_t(0)};
    };
    // The cut layers that can show, the highest two. One under a drawn pixel of a whole layer is hidden, unless
    // the two are mixed.
    int pick[2], picked = 0;
    {
        const bool mixing = line.fx.mode == 1 || at[kSprites].blend;
        int over = 0;  // whole pixels above
        bool sprite_done = false;
        auto visit = [&](int l) {
            if (cut >> l & 1) {
                if (picked < 2 && over <= (mixing ? 1 : 0)) pick[picked++] = l;
            } else if (at[l].color) {
                over++;
            }
        };
        // The sprites' place: their priority, or the neighbour's where nothing is drawn.
        int sprite = 4;
        if (allowed & 0x10) {
            if (at[kSprites].color) sprite = at[kSprites].prio;
            else if (cut >> kSprites & 1)
                for (int q = 0; q < 4; q++)
                    if (art2d::cut_of(corners[kSprites], q)) sprite = std::min<int>(sprite, coming(kSprites, q).prio);
        }
        for (int i = 0; i < order.count; i++) {
            if (!sprite_done && sprite <= order.prio[i]) visit(kSprites), sprite_done = true;
            if (!(order.bg[i] == 0 && line.bg0_3d)) visit(order.bg[i]);
        }
        if (!sprite_done && sprite < 4) visit(kSprites);
    }
    if (!picked) return false;
    out.picked = picked;
    for (int i = 0; i < picked; i++) {
        CutPixel::Side& t = out.side[i];
        t.layer = pick[i];
        t.corners = corners[t.layer];
        t.count = 1;
        t.shows[0] = at[t.layer];
        for (int q = 0; q < 4; q++)
            if (art2d::cut_of(t.corners, q)) t.shows[t.count++] = coming(t.layer, q);
    }
    if (picked == 1) out.side[1].count = 1;
    return true;
}

// The two highest layers of `at`, the backdrop filling in. Returns how many of them are above BG0.
int pick_two(const Shown (&at)[Redraw::kLayers], uint16_t backdrop, const DrawOrder& order, uint8_t allowed, uint16_t* color, int* layer) {
    color[0] = color[1] = backdrop;
    layer[0] = layer[1] = kBackdrop;
    int n = 0, above = 2;
    int sprite = at[kSprites].color && (allowed & 0x10) ? at[kSprites].prio : 4;
    for (int i = 0; i <= order.count && n < 2; i++) {
        const int p = i < order.count ? order.prio[i] : 4;
        if (sprite <= p && sprite < 4) {
            color[n] = at[kSprites].color & kRgb;
            layer[n++] = kSprites;
            sprite = 4;
            if (n == 2) break;
        }
        if (i == order.count) break;
        const int bg = order.bg[i];
        if (bg == 0) above = n;
        if (!at[bg].color || !(allowed >> bg & 1)) continue;
        color[n] = at[bg].color & kRgb;
        layer[n++] = bg;
    }
    return above;
}

// The pixels of the picture that a cut crosses, drawn again: rows of native line y, `left` columns of margin.
void redraw_line(const Engine& e, int y, int scale, int fine, uint32_t* rows, int width) {
    const Redraw& d = *e.redraw;
    const Redraw::Line& line = d.lines[size_t(y)];
    if (!line.layered) return;
    bool some = false;
    for (const art2d::Layer& layer : d.layer) some |= layer.any(y);
    if (!some) return;
    const BigLine& big = e.big_lines[size_t(y)];

    bool shown[4];
    for (int bg = 0; bg < 4; bg++) shown[bg] = line.shown >> bg & 1;
    const DrawOrder order(shown, line.prio, false);
    const int scale3d = scale / fine, width3d = width / fine, left3d = (width - kWidth * scale) / 2 / fine;
    const uint32_t bright = std::min<uint32_t>(line.bright & 31u, 16), bright_mode = bright ? line.bright >> 14 : 0;

    // One pixel of the line put together: `at` holds what each layer shows there.
    auto put_together = [&](const Shown (&at)[Redraw::kLayers], uint8_t allowed, uint32_t alpha3d, bool sprite3d) -> uint32_t {
        uint16_t color[2];
        int layer[2];
        pick_two(at, line.backdrop, order, allowed, color, layer);
        uint16_t c = apply_effects(line.fx, color, layer, allowed, line.bg0_3d, alpha3d, at[kSprites].blend);
        if (bright_mode == 1) c = lighten(c & kRgb, bright);
        else if (bright_mode == 2) c = dim(c & kRgb, bright);
        return expand(c, line.bg0_3d && layer[0] == 0 && !sprite3d);
    };
    // `w` of 256 of b over a; the 3D mask of the larger share.
    auto blend = [](uint32_t a, uint32_t b, uint32_t w) -> uint32_t {
        const uint32_t rb = ((a & 0xFF00FF) * (256 - w) + (b & 0xFF00FF) * w + 0x800080) >> 8 & 0xFF00FF;
        const uint32_t g = ((a & 0x00FF00) * (256 - w) + (b & 0x00FF00) * w + 0x008000) >> 8 & 0x00FF00;
        return ((w >= 128 ? b : a) & 0xFF000000u) | rb | g;
    };

    for (int x = 0; x < kWidth; x++) {
        const uint8_t allowed = line.window[x];
        if (big.with_text && big.letters[x].tag) continue;  // drawn from the player's HD font
        CutPixel cut;
        if (!find_cut_pixel(d, y, x, order, shown, cut)) continue;
        const bool with_3d = line.bg0_3d && shown[0] && (allowed & 1);
        const auto& side = cut.side;
        const uint16_t* cover[2][5] = {};
        for (int i = 0; i < cut.picked; i++)
            for (int q = 0, n = 1; q < 4; q++)
                if (const uint32_t k = art2d::cut_of(side[i].corners, q)) cover[i][n++] = art2d::cover(scale, k, q);
        uint32_t made[5][5];
        auto make = [&](uint32_t alpha3d, bool sprite3d) {
            Shown now[Redraw::kLayers];
            for (int j = 0; j < side[1].count; j++) {
                for (int i = 0; i < side[0].count; i++) {
                    cut.choose(j, i, now);
                    made[j][i] = put_together(now, allowed, alpha3d, sprite3d);
                }
            }
        };
        if (!with_3d) make(31, false);
        uint32_t last3d = 0xFFFFFFFFu;
        for (int sy = 0; sy < scale; sy++) {
            uint32_t* dst = rows + size_t(sy) * size_t(width) + x * scale;
            const uint16_t* color3d = nullptr;
            const uint8_t *alpha3d = nullptr, *sprite3d = nullptr;
            if (with_3d) {
                const uint32_t row3d = uint32_t(y * scale3d + sy / fine);
                color3d = gpu3d_hi_row_color(row3d);
                alpha3d = gpu3d_hi_row_alpha(row3d);
                sprite3d = gpu3d_hi_row_sprite(row3d);
            }
            for (int sx = 0; sx < scale; sx++) {
                const int k = sy * scale + sx;
                if (with_3d) {
                    const int src = left3d + (x * scale + sx) / fine + line.bg0_hofs * scale3d;
                    const bool in = src >= 0 && src < width3d && alpha3d[src];
                    const bool is_sprite = in && sprite3d && sprite3d[src];
                    const uint32_t key = in ? uint32_t(color3d[src] & kRgb) | uint32_t(alpha3d[src]) << 16 | uint32_t(is_sprite) << 24 : 0;
                    if (key != last3d) {
                        last3d = key;
                        cut.at[0].color = in ? uint16_t(color3d[src] | kDrawn) : uint16_t(0);
                        make(in ? alpha3d[src] : 31, is_sprite);
                    }
                }
                uint32_t out = 0;
                for (int j = 0; j < side[1].count; j++) {
                    if (j && !cover[1][j][k]) continue;
                    uint32_t c = made[j][0];
                    for (int i = 1; i < side[0].count; i++)
                        if (const uint32_t w = cover[0][i][k]) c = blend(c, made[j][i], w);
                    out = j ? blend(out, c, cover[1][j][k]) : c;
                }
                dst[sx] = out;
            }
        }
    }
}

// Which lines of the redrawn picture must be built: those whose layers, effects or 3D changed.
void find_dirty(Engine& e, int scale, int margin) {
    Redraw& d = *e.redraw;
    d.whole |= d.factor != scale || d.margin != margin;
    d.factor = scale;
    d.margin = margin;
    for (int y = 0; y < kHeight; y++) {
        bool dirty = d.whole || e.big_lines[size_t(y)].with_3d || e.big_lines[size_t(y)].with_text || !d.lines[size_t(y)].layered;
        for (int n = std::max(y - 1, 0); n <= std::min(y + 1, kHeight - 1) && !dirty; n++)
            dirty = std::memcmp(&d.lines[size_t(n)], &d.before[size_t(n)], sizeof(Redraw::Line)) != 0;
        for (const art2d::Layer& layer : d.layer) dirty |= layer.changed(y);
        d.dirty[y] = dirty;
    }
}

void keep_picture(Redraw& d) {
    for (art2d::Layer& layer : d.layer) layer.keep();
    std::swap(d.lines, d.before);
    // A line that was not layered may hold anything once enlarged: it is built again next time.
    d.whole = false;
}

// --- the same picture, described for the graphics card (gpu3d_backend.h) -------------------

// The pixels an outline cuts, as redraw_line draws them: for each, the cuts of its two layers and what it is made of
// with every choice (two words each, like the pixels).
void find_cut_pixels(const Engine& e) {
    using L = Gpu3dLayers;
    Redraw& d = *e.redraw;
    std::vector<uint32_t>& made = d.made;
    made.clear(), d.places.clear();
    for (int y = 0; y < kHeight; y++) {
        const Redraw::Line& line = d.lines[size_t(y)];
        const BigLine& big = e.big_lines[size_t(y)];
        bool some = false;
        for (const art2d::Layer& layer : d.layer) some |= layer.any(y);
        if (!line.layered || !some) continue;
        bool shown[4];
        for (int bg = 0; bg < 4; bg++) shown[bg] = line.shown >> bg & 1;
        const DrawOrder order(shown, line.prio, false);
        const uint32_t k = std::min<uint32_t>(line.bright & 31u, 16), mode = k ? line.bright >> 14 : 0;
        for (int x = 0; x < kWidth; x++) {
            if (big.with_text && big.letters[x].tag) continue;  // drawn from the player's HD font
            CutPixel cut;
            if (!find_cut_pixel(d, y, x, order, shown, cut)) continue;
            if (made.size() >= L::kMaxCutWords) return;  // the rest stays as it is
            const uint8_t allowed = line.window[x];
            const bool with_3d = big.with_3d && (allowed & 1);
            d.places.push_back(uint32_t(y * L::kLinePixels + x)), d.places.push_back(uint32_t(made.size()));
            made.push_back((uint32_t(cut.side[0].corners) & 0x7777u) | (uint32_t(cut.side[1].corners) & 0x7777u) << 16);
            Shown now[Redraw::kLayers];
            for (int j = 0; j < cut.side[1].count; j++) {
                for (int i = 0; i < cut.side[0].count; i++) {
                    cut.choose(j, i, now);
                    uint16_t color[2];
                    int layer[2];
                    const int above = pick_two(now, line.backdrop, order, allowed, color, layer);
                    const uint8_t blend = now[kSprites].blend;
                    if (!big.with_3d) {  // finished
                        uint16_t c = apply_effects(line.fx, color, layer, allowed, line.bg0_3d, 31, blend);
                        if (mode == 1) c = lighten(c & kRgb, k);
                        else if (mode == 2) c = dim(c & kRgb, k);
                        made.push_back(c & kRgb);
                        made.push_back(0);
                        continue;
                    }
                    made.push_back(color[0] | uint32_t(color[1]) << 15 | uint32_t(with_3d && above < 2) << 30 | uint32_t(above == 0) << 31);
                    made.push_back(uint32_t(layer[0]) | uint32_t(layer[1]) << 3 | uint32_t((allowed & 0x20) != 0) << 6 |
                                   uint32_t(blend == 0xFF ? 31 : blend) << 7);
                }
            }
        }
    }
}

// Their words, then the cover tables.
void pack_cut_pixels(const Redraw& d, Gpu3dLayers& l) {
    if (d.made.empty()) return;
    for (size_t i = 0; i < d.places.size(); i += 2)
        l.words[l.pixels_at + size_t(d.places[i]) * 2 + 1] = Gpu3dLayers::kCutPixel | d.places[i + 1] << 12;
    l.cuts_at = uint32_t(l.words.size());
    l.words.insert(l.words.end(), d.made.begin(), d.made.end());
    l.covers_at = uint32_t(l.words.size());
    const int area = l.scale * l.scale;
    for (uint32_t k = 0; k < 5; k++)
        for (int q = 0; q < 4; q++) {
            const uint16_t* cover = art2d::cover(l.scale, k, q);
            for (int i = 0; i < area; i++) l.words.push_back(cover[i]);
        }
}

// What build_big_line works from, packed for compose.comp.hlsl.
// Line y of the layers. Its HD letters go at the end of l.words; `letters` counts them.
void pack_line(const Engine& e, int y, bool keep_overlay, bool black_sides, Gpu3dLayers& l, uint32_t& letters) {
    using L = Gpu3dLayers;
    const int scale = l.scale, margin = l.margin;
    const BigLine& line = e.big_lines[size_t(y)];
    uint32_t* head = l.words.data() + y * L::kLineWords;
    uint32_t* px = l.words.data() + l.pixels_at + size_t(y) * L::kLinePixels * 2;
    const uint32_t k = std::min<uint32_t>(line.bright & 31u, 16);
    const uint32_t bright = k ? uint32_t(line.bright >> 14) << 8 | k : 0;
    if (!line.with_3d) {  // finished pixels: one colour each
        const uint32_t* src = e.screen + y * kWidth;
        auto put = [px](int x, uint32_t argb) {
            px[x * 2] = (argb >> 19 & 31) | (argb >> 11 & 31) << 5 | (argb >> 3 & 31) << 10;
            px[x * 2 + 1] = 0;
        };
        for (int x = 0; x < kWidth; x++) put(x, src[x]);
        const uint32_t side = margin > 0 ? non_3d_side_pixel(src, kWidth) : 0;
        put(kWidth, side), put(kWidth + 1, side);
        head[0] = head[1] = 0;
    } else {
        head[0] = 1;
        head[1] = bright;
        head[2] = uint32_t(line.bg0_hofs);
        head[4] = line.fx.mode | line.fx.targets1 << 8 | line.fx.targets2 << 16;
        head[5] = line.fx.eva | line.fx.evb << 8 | line.fx.evy << 16;
        auto put = [&](int x, const BigPixel& p) {
            const bool visible = line.bg0_shown && (p.window & 1) && line.bg0_key < p.key[1];
            const uint32_t blend = p.obj_blend == 0xFF ? 31 : p.obj_blend;
            px[x * 2] = uint32_t(p.color[0] & kRgb) | uint32_t(p.color[1] & kRgb) << 15 | uint32_t(visible) << 30 |
                        uint32_t(line.bg0_key < p.key[0]) << 31;
            px[x * 2 + 1] = uint32_t(p.layer[0]) | uint32_t(p.layer[1]) << 3 | uint32_t((p.window & 0x20) != 0) << 6 | blend << 7;
        };
        for (int x = 0; x < kWidth; x++) put(x, line.px[x]);
        if (margin > 0) {
            const uint16_t backdrop = line_backdrop(line, kWidth, palette_at(e.pal_base) & kRgb);
            BigPixel sides[2] = {side_pixel(line.px[0], line.bg0_key, backdrop, keep_overlay),
                                 side_pixel(line.px[kWidth - 1], line.bg0_key, backdrop, keep_overlay)};
            for (int i = 0; i < 2; i++) {
                if (e.side_window_valid[y]) sides[i].window = e.side_window[y][i];
                clear_side(sides[i], line.bg0_key, black_sides);
                put(kWidth + i, sides[i]);
            }
        }
    }
    if (!line.with_text) return;
    // The HD letters: the colour of each of the scale x scale pixels, kNoColor where none is drawn.
    // On a line without 3D the shader adds no brightness: it is already in those pixels.
    for (int x = 0; x < kWidth; x++) {
        const BigLetter& letter = line.letters[x];
        if (!letter.tag) continue;
        const uint32_t own = ink_of(letter.tag);
        const size_t at = l.words.size();
        l.words.resize(at + l.letter_words, uint32_t(kNoColor) << 16 | kNoColor);
        bool any = false;
        for (int i = 0; i < scale * scale; i++) {
            const int v = letter_value(letter.tag, (float(i % scale) + 0.5f) / float(scale), (float(i / scale) + 0.5f) / float(scale));
            if (v < 0 || letter.color[v] == kNoColor || (line.with_3d && uint32_t(v) == own)) continue;
            uint16_t c = letter.color[v] & kRgb;
            if (!line.with_3d && bright) c = (bright >> 8) == 1 ? lighten(c, k) : (bright >> 8) == 2 ? dim(c, k) : c;
            uint32_t& word = l.words[at + size_t(i / 2)];
            word = i % 2 ? (word & 0xFFFF) | uint32_t(c) << 16 : (word & 0xFFFF0000u) | c;
            any = true;
        }
        // (Not through px: the letters made the vector grow.)
        if (any) l.words[l.pixels_at + size_t(y * L::kLinePixels + x) * 2 + 1] |= ++letters << 12;
        else l.words.resize(at);
    }
}

// The layers of an engine for the graphics card (gpu3d_backend.h).
Gpu3dLayers pack_layers(const Engine& e, int scale, int margin, const bool* keep_overlay, bool black_sides, bool cuts) {
    using L = Gpu3dLayers;
    L l;
    l.scale = scale;
    l.margin = margin;
    l.pixels_at = uint32_t(kHeight * L::kLineWords);
    l.letters_at = l.pixels_at + uint32_t(kHeight * L::kLinePixels * 2);
    l.letter_words = uint32_t(scale * scale + 1) / 2;
    l.words.resize(l.letters_at);
    uint32_t letters = 0;
    for (int y = 0; y < kHeight; y++) {
        l.with_3d |= e.big_lines[size_t(y)].with_3d;
        pack_line(e, y, keep_overlay[y], black_sides, l, letters);
    }
    if (cuts) pack_cut_pixels(*e.redraw, l);
    return l;
}

// What the lines of an engine's layers were packed from the last time (NTR_NATIVE_2D).
struct PackedFrom {
    struct Line {
        uint32_t drawn = 0;  // Engine::drawn, or 0: always packed again
        uint32_t sides = 0;  // what the widescreen columns depend on besides
        bool operator==(const Line&) const = default;
    };
    Line line[kHeight];
    std::vector<uint32_t> row, letters;  // while packing
};
PackedFrom g_packed[2];  // by engine

// Changes `l`, the layers of the last frame, into those of this one: only the lines drawn again are packed, and what
// is not as it was goes in l.changed. False when they cannot be the same but for some lines.
bool pack_changed_lines(const Engine& e, int scale, int margin, const bool* keep_overlay, bool black_sides, Gpu3dLayers& l, PackedFrom& from) {
    using L = Gpu3dLayers;
    if (l.scale != scale || l.margin != margin || l.cuts_at || l.words.size() < l.letters_at) return false;
    from.letters.assign(l.words.begin() + l.letters_at, l.words.end());
    l.words.resize(l.letters_at);
    l.with_3d = false;
    const auto changed = [&l](size_t at, size_t count) {
        if (l.whole) return;
        for (L::Range& r : l.changed) {
            if (at >= r.at && at + count <= r.at + r.count) return;
            if (at == r.at + r.count) {  // lines that follow: one piece
                r.count += uint32_t(count);
                return;
            }
        }
        if (l.changed.size() < 64) l.changed.push_back({uint32_t(at), uint32_t(count)});
        else l.whole = true;
    };
    constexpr size_t kRow = size_t(L::kLinePixels) * 2;
    const uint32_t sides = margin > 0 ? uint32_t(black_sides) | uint32_t(gpu3d_page_shown()) << 1 | uint32_t(gpu3d_menu_shown()) << 2 |
                                            uint32_t(palette_at(e.pal_base) & kRgb) << 4 : 0;
    uint32_t letters = 0;
    for (int y = 0; y < kHeight; y++) {
        const BigLine& line = e.big_lines[size_t(y)];
        l.with_3d |= line.with_3d;
        const PackedFrom::Line now = {line.with_text ? 0 : e.drawn[y], sides | uint32_t(keep_overlay[y]) << 3};
        const bool same = now.drawn && now == from.line[y];
        from.line[y] = now;
        if (same) continue;
        const size_t head_at = size_t(y) * L::kLineWords, row_at = l.pixels_at + size_t(y) * kRow;
        uint32_t head[L::kLineWords];
        std::memcpy(head, &l.words[head_at], sizeof head);
        from.row.assign(l.words.begin() + std::ptrdiff_t(row_at), l.words.begin() + std::ptrdiff_t(row_at + kRow));
        std::memset(&l.words[head_at], 0, sizeof head);
        std::memset(&l.words[row_at], 0, kRow * sizeof(uint32_t));
        pack_line(e, y, keep_overlay[y], black_sides, l, letters);
        if (std::memcmp(head, &l.words[head_at], sizeof head) != 0) changed(head_at, L::kLineWords);
        if (std::memcmp(from.row.data(), &l.words[row_at], kRow * sizeof(uint32_t)) != 0) changed(row_at, kRow);
    }
    const size_t count = l.words.size() - l.letters_at;
    if (count && (count > from.letters.size() || std::memcmp(from.letters.data(), &l.words[l.letters_at], count * sizeof(uint32_t)) != 0)) changed(l.letters_at, count);
    return true;
}

// Whether a letter of the line may show the 3D under or around it: its HD version then takes
// colours of the native 3D pixels (note_letters), and what is on top depends on them.
bool letters_need_3d(const Regs& r, const Scanline& s, const bool* shown, uint16_t backdrop) {
    uint8_t prio[4];
    read_bg_priorities(r, prio);
    const uint8_t bg0_key = uint8_t(prio[0] * 6 + 1);
    const DrawOrder order(shown, prio, true);
    const bool blending = read_effects(r).mode == 1;
    for (int x = 0; x < kWidth; x++) {
        if (!(s.letter[0][x] | s.letter[1][x] | s.letter[2][x] | s.letter[3][x] | s.letter[4][x])) continue;
        uint16_t color[2];
        int layer[2];
        uint8_t key[2];
        top_two(s, order, backdrop, x, color, layer, key);
        if (bg0_key < key[0] || ((blending || s.obj_blend[x]) && bg0_key < key[1])) return true;
    }
    return false;
}

// --- what is kept of the last frame ------------------------------------------------------
// (NTR_NATIVE_2D=1, kept_2d.h.) A line made of the same things as in the last frame is left where it is: in
// Engine::screen, in the lines of the enlarged picture, in control_words.cpp. A line that changed, or shows a new
// picture of the 3D, takes those of its layers that did not from here.

// The sprite table of an engine as it was last seen, and the moment something changed in it on each line: a sprite
// that moves changes the lines it was on and those it is on.
struct KeptTable {
    uint8_t held[kept2d::kTableBytes] = {};
    uint64_t seen = 0;
    uint32_t moment = 0, line[kHeight] = {};

    uint16_t at(const uint8_t* table, uint32_t off) const { return uint16_t(table[off] | table[off + 1] << 8); }
    void touch(const uint8_t* table, uint32_t n) {
        const uint16_t attr0 = at(table, n * 8), attr1 = at(table, n * 8 + 2);
        if ((attr0 & 0x300) == 0x200 || attr0 >> 14 == 3) return;
        const int32_t box = kDims[attr0 >> 14][attr1 >> 14][1] << ((attr0 & 0x300) == 0x300);
        for (int32_t row = 0; row < box; row++)
            if (const uint32_t y = (attr0 + uint32_t(row)) & 0xFF; y < uint32_t(kHeight)) line[y] = moment;
    }
    void look(const Engine& e) {
        const uint64_t changed = kept2d::changes.when[kept2d::kTables + (e.is_a() ? 0 : 1)];
        if (changed == seen) return;
        seen = changed;
        moment++;
        const uint8_t* now = memory().oam.data() + e.oam_base;
        bool turned[32];
        for (uint32_t m = 0; m < 32; m++) {
            turned[m] = false;
            for (uint32_t i = 6; i < 32; i += 8) turned[m] |= at(held, m * 32 + i) != at(now, m * 32 + i);
        }
        for (uint32_t n = 0; n < 128; n++) {
            const uint16_t attr0 = at(now, n * 8), attr1 = at(now, n * 8 + 2);
            if (std::memcmp(held + n * 8, now + n * 8, 6) == 0 && !((attr0 & 0x100) && turned[attr1 >> 9 & 31])) continue;
            touch(held, n);
            touch(now, n);
        }
        std::memcpy(held, now, sizeof held);
    }
};
KeptTable g_table[2];  // by engine

struct KeptLayer {
    bool valid = false;
    kept2d::Source<6> from;
    uint16_t px[kWidth];
};

struct KeptSprites {
    bool valid = false;
    kept2d::Source<3> from;
    uint8_t prios;  // Scanline::obj_prios
    uint16_t obj[kWidth];
    uint8_t prio[kWidth], blend[kWidth];
    bool window[kWidth];
};

constexpr size_t kLineWords = 30;  // line_words; the last one holds the settings of the port, noting() first
// A line whose 2D is the same but for the picture of the 3D, that BG0 shows: what is over and under it, put
// together once. The new picture then only has to be put in its place.
struct Veil {
    bool made = false;
    uint16_t composed[kWidth], plain[kWidth];  // the line without the 3D
    uint8_t weight[kWidth];
    uint16_t front[kWidth];                    // all ones where a dot of the 3D would be seen just as it is
    // For the other dots of the 3D: the two highest layers without it, where it comes (0 before them, 1 between
    // them, 2 out of sight), and what the effects need.
    uint16_t color[2][kWidth];
    uint8_t layer[2][kWidth], place[kWidth], window[kWidth], obj_blend[kWidth];
    int mixed_count = 0;
    uint8_t mixed_at[kWidth];  // where it goes through the effects
};

struct KeptLine {
    bool valid = false;  // `from` is what the layers and the line's settings were made of
    bool whole = false;  // and nothing else was: without the picture of the 3D
    bool plain = false;  // control_words_line was given one
    bool composed = true;  // the DS's own picture was made (else picture_unread)
    kept2d::Source<kLineWords> from;
    KeptLayer bg[4];
    KeptSprites sprites;
    int times = 0;  // that it was the same as in the last frame, in a row
    Veil veil;      // while valid
};
struct KeptFrame {
    KeptLine line[kHeight];
};
std::unique_ptr<KeptFrame> g_kept[2];  // by engine

// What was drawn is not where it was left. The layers, which are here, stay.
void forget_kept() {
    for (auto& kept : g_kept)
        if (kept)
            for (KeptLine& line : kept->line) line.valid = false;
    for (Engine& e : g_engines)
        for (uint32_t y = 0; y < uint32_t(kHeight); y++) e.drew(y);
}

// NTR_NATIVE_2D=2: what would be left as it is is drawn all the same, and compared.
void kept_checked(bool wrong, const char* what, uint32_t y) {
    static uint64_t right = 0, bad = 0;
    (wrong ? bad : right)++;
    if (wrong && bad <= 20) NTR_LOG("[2d] kept %s of line %u: not what is drawn\n", what, y);
    if ((right + bad) % 1000000 == 0) NTR_LOG("[2d] kept and drawn again: %llu right, %llu wrong\n", (unsigned long long)right, (unsigned long long)bad);
}

bool g_words_wanted = true;  // control_words_wanted, asked once per frame

// Everything a line reads besides the memory: its registers but those of the screen's timing, the points the
// rotated backgrounds start from, and the settings of the port.
void line_words(const Engine& e, const Regs& r, uint32_t y, uint32_t (&words)[kLineWords]) {
    int n = 0;
    words[n++] = r.w(kDispCnt);
    for (uint32_t at = kBgCnt; at < 0x60; at += 4) words[n++] = r.w(at);  // 22 of them
    words[n++] = r.bright();
    for (int i = 0; i < 2; i++) words[n++] = uint32_t(e.ref_x[i]), words[n++] = uint32_t(e.ref_y[i]);
    words[n++] = words[0] & 0x1000 ? g_table[e.is_a() ? 0 : 1].line[y] : 0;
    words[n++] = uint32_t(noting(e.is_a())) | uint32_t(g_find_letters.load(std::memory_order_relaxed)) << 1 |
                 uint32_t(g_over_window.load(std::memory_order_relaxed)) << 2 | uint32_t(gpu3d_backend() != nullptr) << 3 |
                 uint32_t(g_hide_map_words.load(std::memory_order_relaxed)) << 4 | uint32_t(g_words_wanted) << 5 | uint32_t(r.lifted != 0) << 6 |
                 uint32_t(g_hidden_layers.load(std::memory_order_relaxed)) << 8;
    static_assert(1 + (0x60 - kBgCnt) / 4 + 1 + 4 + 1 + 1 == kLineWords);
}

// The memory a background reads on a line, at least.
template <size_t N>
void background_reads(const Engine& e, const Regs& r, int bg, BgType type, kept2d::Source<N>& from) {
    const uint32_t dispcnt = r.w(kDispCnt);
    const uint16_t cnt = r.h(kBgCnt + 2 * bg);
    const VramView& area = vram_view(e.bg_area);
    from.reads(0, e.bg_area);
    from.pieces.add(kept2d::kPalettes + (e.is_a() ? 0 : 2));
    if (dispcnt & 0x40000000) {
        from.reads(1, e.bg_xpal_area);
        from.pieces.add(vram_view(e.bg_xpal_area), 0, 0x8000);
    }
    uint32_t chars, map;
    bg_bases(e, dispcnt, cnt, chars, map);
    if (type == BgType::Text) {
        from.pieces.add(area, map, 0x2000);  // at most four screens
        from.pieces.add(area, chars, 1024 * ((cnt & 0x80) ? 64 : 32));
    } else {
        from.pieces.add(area, 0, area.size);  // by its size and kind, almost any of it
    }
}

// The backgrounds and the sprites of a line, from the last frame when they are the same.
void kept_background(const Engine& e, const Regs& r, int bg, BgType type, uint32_t y, Scanline& s, KeptLine& kept) {
    KeptLayer& k = kept.bg[bg];
    kept2d::Source<6> now;
    const bool letters = g_find_letters.load(std::memory_order_relaxed);
    now.words[0] = r.w(kDispCnt) & 0x7F000007;
    now.words[1] = r.h(kBgCnt + 2 * bg) | uint32_t(letters) << 16;
    if (type == BgType::Text) {
        now.words[2] = r.w(kBgHofs + 4 * bg);
    } else {
        const uint32_t affine = kAffine + 0x10 * uint32_t(bg - 2);
        now.words[2] = r.h(affine);
        now.words[3] = r.h(affine + 4);
        now.words[4] = uint32_t(e.ref_x[bg - 2]);
        now.words[5] = uint32_t(e.ref_y[bg - 2]);
    }
    background_reads(e, r, bg, type, now);
    const bool same = k.valid && now.same(k.from);
    if (same && !kept2d::changes.check) {
        std::memcpy(s.bg[bg], k.px, sizeof k.px);
        k.from.since = kept2d::changes.now;
    } else {
        const bool met = std::exchange(g_met_letters, false);
        if (type == BgType::Text) draw_text_bg(e, r, bg, y, s.bg[bg], s.letter[bg]);
        else draw_affine_bg(e, r, bg, type, s.bg[bg], s.letter[bg]);
        if (same) kept_checked(g_met_letters || std::memcmp(k.px, s.bg[bg], sizeof k.px) != 0, "background", y);
        k.valid = !g_met_letters;
        g_met_letters |= met;
        now.since = kept2d::changes.now;
        k.from = now;
        if (k.valid) std::memcpy(k.px, s.bg[bg], sizeof k.px);
    }
    for (int i = 0; i < 2; i++) kept.from.areas[i] |= now.areas[i];
    kept.from.pieces.add(now.pieces);
}

void kept_sprites(const Engine& e, const Regs& r, uint32_t y, Scanline& s, KeptLine& kept) {
    KeptSprites& k = kept.sprites;
    kept2d::Source<3> now;
    now.words[0] = r.w(kDispCnt) & 0x80700070;
    now.words[1] = uint32_t(g_find_letters.load(std::memory_order_relaxed)) | uint32_t(g_hide_map_words.load(std::memory_order_relaxed)) << 1;
    now.words[2] = g_table[e.is_a() ? 0 : 1].line[y];
    now.reads(2, e.obj_area);
    now.pieces.add(vram_view(e.obj_area), 0, vram_view(e.obj_area).size);
    now.pieces.add(kept2d::kPalettes + (e.is_a() ? 1 : 3));
    if (r.w(kDispCnt) & 0x80000000) {
        now.reads(3, e.obj_xpal_area);
        now.pieces.add(vram_view(e.obj_xpal_area), 0, 0x2000);
    }
    const bool same = k.valid && now.same(k.from);
    if (same && !kept2d::changes.check) {
        std::memcpy(s.obj, k.obj, sizeof k.obj);
        s.obj_prios = k.prios;
        std::memcpy(s.obj_prio, k.prio, sizeof k.prio);
        std::memcpy(s.obj_blend, k.blend, sizeof k.blend);
        std::memcpy(s.obj_window, k.window, sizeof k.window);
        k.from.since = kept2d::changes.now;
    } else {
        const bool met = std::exchange(g_met_letters, false);
        draw_sprites(e, r, y, s);
        if (same) {
            bool prio = true;  // where there is a sprite: elsewhere it is an old one
            for (int x = 0; x < kWidth; x++) prio &= !s.obj[x] || s.obj_prio[x] == k.prio[x];
            kept_checked(g_met_letters || !prio || std::memcmp(k.obj, s.obj, sizeof k.obj) != 0 || std::memcmp(k.blend, s.obj_blend, sizeof k.blend) != 0 ||
                             std::memcmp(k.window, s.obj_window, sizeof k.window) != 0, "sprites", y);
        }
        k.valid = !g_met_letters;
        g_met_letters |= met;
        now.since = kept2d::changes.now;
        k.from = now;
        if (k.valid) {
            std::memcpy(k.obj, s.obj, sizeof k.obj);
            k.prios = s.obj_prios;
            std::memcpy(k.prio, s.obj_prio, sizeof k.prio);
            std::memcpy(k.blend, s.obj_blend, sizeof k.blend);
            std::memcpy(k.window, s.obj_window, sizeof k.window);
        }
    }
    for (int i = 2; i < 4; i++) kept.from.areas[i] |= now.areas[i];
    kept.from.pieces.add(now.pieces);
}

// The line in `s`, all layers drawn, taken apart. False for a fade, that looks at the whole line.
bool make_veil(const Engine& e, const Regs& r, Scanline& s, const bool* shown, Veil& v) {
    const Effects fx = read_effects(r);
    if (fx.mode == 3 && fx.evy > 0 && fx.evy < 16) return false;
    uint16_t picture[kWidth];
    std::memcpy(picture, s.bg[0], sizeof picture);
    std::memset(s.bg[0], 0, sizeof s.bg[0]);
    s.mixed = false;
    compose_line(e, r, s, shown);
    std::memcpy(v.composed, s.composed, sizeof v.composed);
    std::memcpy(v.plain, s.plain, sizeof v.plain);
    std::memcpy(v.weight, s.plain_weight, sizeof v.weight);
    std::memcpy(v.window, s.window, sizeof v.window);
    std::memcpy(v.obj_blend, s.obj_blend, sizeof v.obj_blend);
    uint8_t prio[4];
    read_bg_priorities(r, prio);
    const DrawOrder order(shown, prio, true);
    const uint16_t backdrop = palette_at(e.pal_base) & kRgb;
    const uint8_t bg0_key = uint8_t(prio[0] * 6 + 1);
    v.mixed_count = 0;
    for (int x = 0; x < kWidth; x++) {
        uint16_t color[2];
        int layer[2];
        uint8_t key[2];
        top_two(s, order, backdrop, x, color, layer, key);
        for (int i = 0; i < 2; i++) v.color[i][x] = color[i], v.layer[i][x] = uint8_t(layer[i]);
        const int place = !(s.window[x] & 1) ? 2 : bg0_key < key[0] ? 0 : bg0_key < key[1] ? 1 : 2;
        const bool target = (s.window[x] & 0x20) && fx.mode && (fx.targets1 >> (place == 0 ? 0 : layer[0]) & 1);
        const bool mixes = place == 0 ? target : place == 1 && (target || (layer[0] == kSprites && s.obj_blend[x]));
        v.place[x] = uint8_t(place);
        v.front[x] = place == 0 && !mixes ? 0xFFFF : 0;
        if (mixes) v.mixed_at[v.mixed_count++] = uint8_t(x);
    }
    std::memcpy(s.bg[0], picture, sizeof picture);
    s.mixed = false;
    return true;
}

// compose_line, for a line taken apart before and the picture of the 3D in s.bg[0].
void compose_veiled(const Regs& r, Scanline& s, const Veil& v) {
    uint32_t clear = 0;  // some dot of the 3D lets what is under it through
    for (int x = 0; x < kWidth; x++) {
        const uint16_t seen = uint16_t(v.front[x] & -(s.bg[0][x] >> 15));
        s.composed[x] = uint16_t((s.bg[0][x] & kRgb & seen) | (v.composed[x] & ~seen));
        s.plain[x] = uint16_t((s.bg[0][x] & kRgb & seen) | (v.plain[x] & ~seen));
        clear |= seen & uint32_t(s.alpha3d[x] < 31);
    }
    for (int x = 0; x < kWidth; x++) {
        const bool seen = (s.bg[0][x] >> 15) & (v.place[x] == 0);
        s.top3d[x] = seen & !s.sprite3d[x];
        s.plain_weight[x] = seen ? 16 : v.weight[x];
    }
    if (clear || v.mixed_count) {
        const Effects fx = read_effects(r);
        const auto put = [&](int x) {
            if (!(s.bg[0][x] & kDrawn)) return;
            const bool first = v.place[x] == 0;
            const uint16_t picture = s.bg[0][x] & kRgb;
            const uint16_t color[2] = {first ? picture : v.color[0][x], first ? v.color[0][x] : picture};
            const int layer[2] = {first ? 0 : v.layer[0][x], first ? v.layer[0][x] : 0};
            s.composed[x] = apply_effects(fx, color, layer, v.window[x], true, s.alpha3d[x], v.obj_blend[x]);
            const uint32_t weight = mix_weight(fx, layer, v.window[x], v.obj_blend[x]);
            const bool mixed = weight > 0 && weight < 16;
            s.plain[x] = mixed ? color[0] : s.composed[x];
            s.plain_weight[x] = uint8_t(mixed ? weight : 16);
        };
        for (int x = 0; clear && x < kWidth; x++)
            if (v.front[x] && s.alpha3d[x] < 31) put(x);
        for (int i = 0; i < v.mixed_count; i++) put(v.mixed_at[i]);
    }
    uint32_t mixed = 0;
    for (int x = 0; x < kWidth; x++) mixed |= uint32_t(s.plain_weight[x] != 16);
    s.mixed = mixed != 0;
    s.dimmed = 0;
}

// --- one line of one engine ---------------------------------------------------------------

// Whether the lines are noted for the enlarged picture: above native 3D resolution, and for
// engine A while the 3D is widescreen.
// The native 3D renderer always needs them for engine A: its picture is put together on the
// graphics card, and the native lines drawn here do not have the 3D.
bool noting(bool engine_a) {
    return g_redraw || g_keep_all || gpu3d_scale() > 1 || (engine_a && (gpu3d_margin() > 0 || gpu3d_backend() != nullptr));
}

// The widescreen columns of an engine's enlarged picture this frame: only engine A's, and only
// when some line shows the 3D.
int frame_margin(const Engine& e) {
    if (!e.is_a() || gpu3d_margin() == 0 || e.big_lines.size() != size_t(kHeight)) return 0;
    for (const BigLine& line : e.big_lines) {
        if (line.with_3d) return gpu3d_margin();
    }
    return 0;
}

// Whether an engine's picture is made of colours the processor put in memory, pixel by pixel: a movie.
std::atomic<bool> g_pixels_shown[2] = {};
bool g_pixels_seen[2] = {};  // since line 0 of the frame being drawn

// Whether a line shows such a picture: a VRAM bank, or a bitmap of direct colours.
bool pixels_line(const Regs& r, uint32_t dispcnt, uint32_t display, bool engine_a) {
    if (display == 2) return true;
    if (display != 1 || (dispcnt & 0x80)) return false;
    for (int bg = 2; bg < 4; bg++) {
        if (!(dispcnt & (0x100u << bg)) || bg_type(dispcnt, bg) != BgType::Extended) continue;
        if (engine_a && (g_hidden_layers.load(std::memory_order_relaxed) >> bg & 1) && !g_capture_on) continue;
        if ((r.h(kBgCnt + 2 * bg) & 0x84) == 0x84) return true;
    }
    return false;
}

// The BG2/BG3 reference points move by (PB, PD) after each line.
void move_ref_points(Engine& e, const Regs& r) {
    for (int i = 0; i < 2; i++) {
        e.ref_x[i] += int16_t(r.h(kAffine + 0x10 * i + 2));
        e.ref_y[i] += int16_t(r.h(kAffine + 0x10 * i + 6));
    }
}

// Whether the line is made of what it was made of in the last frame, the picture of the 3D left out.
bool line_same(const Engine& e, const KeptLine& kept, const uint32_t (&words)[kLineWords]) {
    if (!kept.valid || std::memcmp(words, kept.from.words, sizeof words) != 0) return false;
    const VramArea areas[4] = {e.bg_area, e.bg_xpal_area, e.obj_area, e.obj_xpal_area};
    for (int i = 0; i < 4; i++)
        if (kept.from.areas[i] && kept.from.areas[i] != vram_view(areas[i]).generation) return false;
    if ((kept.from.words[kLineWords - 1] & 1) && e.big_lines.size() != size_t(kHeight)) return false;
    return kept2d::changes.none(kept.from.pieces, kept.from.since);
}

// Whether nobody reads the DS's own picture of a line that shows the 3D of the graphics card: the card puts the line
// together itself, from big_lines. Its letters take their colours there, and so do the words of the controls.
bool picture_unread(const Scanline& s) {
    if (!kept2d::changes.on || g_redraw || g_keep_all || g_big_at_native || text_hd_debug() || g_words_wanted) return false;
    if (!g_find_letters.load(std::memory_order_relaxed)) return true;
    uint32_t tags = 0;
    for (const auto& of_layer : s.letter)
        for (const uint32_t tag : of_layer) tags |= tag;
    return !tags;
}

// Puts the lines left out in Engine::screen, for what reads it after all (a light frame's picture, a savestate): the
// 2D without the 3D, as when the lines are composed.
void draw_left_out(Engine& e) {
    for (uint32_t y = 0; y < uint32_t(kHeight); y++) {
        if (!std::exchange(e.left_out[y], false) || e.big_lines.size() != size_t(kHeight)) continue;
        const BigLine& line = e.big_lines[y];
        uint16_t composed[kWidth];
        const bool top3d[kWidth] = {};
        for (int x = 0; x < kWidth; x++) {
            const BigPixel& p = line.px[x];
            const int layer[2] = {p.layer[0], p.layer[1]};
            composed[x] = apply_effects(line.fx, p.color, layer, p.window, true, 31, p.obj_blend);
        }
        emit(line.bright, composed, top3d, kWidth, e.screen + y * kWidth);
    }
}

void draw_line(Engine& e, bool engine_a, uint32_t y) {
    Scanline& s = g_scan;
    const Regs r(e);
    const uint32_t dispcnt = r.w(kDispCnt);
    const uint32_t powcnt = load32(memory().io.data() + kPowCnt1);
    const bool powered = (powcnt & 1) && (powcnt & (engine_a ? 0x2u : 0x200u));
    uint32_t* out = e.screen + y * kWidth;

    bool shown[4] = {};
    bool layered = false;
    std::memset(s.top3d, 0, sizeof s.top3d);
    s.mixed = false;
    s.dimmed = 0;
    if (!powered) {
        e.drew(y);
        e.left_out[y] = false;
        std::memset(s.composed, 0, sizeof s.composed);
        control_words_line(engine_a, y, s.composed, nullptr, nullptr, 0);
        emit(r.bright(), s.composed, s.top3d, kWidth, out);
        if (noting(engine_a)) note_line(e, r, y, s, shown, false);
        if (auto& frame = g_kept[engine_a ? 0 : 1]) frame->line[y].valid = false;  // drawn over, by what is not in its key
        if (g_redraw || g_keep_all) keep_layers(e, r, y, s, shown, false);
        return;
    }

    const uint32_t display = (dispcnt >> 16) & (engine_a ? 3u : 1u);
    // before the lines kept from the last frame, which are not looked at again
    if (pixels_line(r, dispcnt, display, engine_a)) g_pixels_seen[engine_a ? 0 : 1] = true;
    const bool capturing = engine_a && g_capture_on;
    KeptLine* kept = nullptr;
    bool same = false, known = false;  // known: same, but all is drawn to compare it
    struct LineLeft {
        bool whole, plain, composed;
        uint32_t screen[kWidth];
        BigLine big;
        std::unique_ptr<Veil> veil;
    };
    std::optional<LineLeft> before;
    if (kept2d::changes.on && !text_hd_debug()) {
        kept2d::changes.look();
        g_table[engine_a ? 0 : 1].look(e);
        find_letters();
        auto& frame = g_kept[engine_a ? 0 : 1];
        if (!frame) frame = std::make_unique<KeptFrame>();
        kept = &frame->line[y];
        uint32_t words[kLineWords] = {};
        line_words(e, r, y, words);
        same = !capturing && line_same(e, *kept, words);
        if (same) kept->from.since = kept2d::changes.now;
        if (same && kept2d::changes.check) {
            before.emplace(LineLeft{kept->whole, kept->plain, kept->composed, {}, {}, kept->veil.made ? std::make_unique<Veil>(kept->veil) : nullptr});
            std::memcpy(before->screen, out, sizeof before->screen);
            if (noting(engine_a)) std::memcpy(static_cast<void*>(&before->big), &e.big_lines[y], sizeof(BigLine));
            known = true;
            same = false;
        }
        if (same && kept->whole && !g_redraw && !g_keep_all) {
            if (kept->composed) control_words_same_line(engine_a, y, kept->plain, r.bright_shown());
            else control_words_no_line(engine_a);
            if (noting(engine_a)) e.big_frame |= e.big_lines[y].with_3d;
            move_ref_points(e, r);
            return;
        }
        if (same && kept->veil.made && !g_redraw && !g_keep_all) {
            e.drew(y);
            e.left_out[y] = false;
            std::memset(s.bg[0], 0, sizeof s.bg[0]);
            draw_3d_bg(r, y, s);
            compose_veiled(r, s, kept->veil);
            control_words_line(engine_a, y, s.composed, s.mixed ? s.plain : nullptr, s.plain_weight, r.bright_shown(), 0);
            emit(r.bright(), s.composed, s.top3d, kWidth, out);
            if (noting(engine_a)) e.big_frame = true;
            move_ref_points(e, r);
            return;
        }
        if (!same) {
            kept->veil.made = false;
            if (!known) kept->times = 0;
            kept->from = {};
            std::memcpy(kept->from.words, words, sizeof words);
            kept->from.pieces.add(kept2d::kPalettes + (engine_a ? 0 : 2));  // the backdrop
        }
        kept->valid = false;
        g_met_letters = false;
    }
    if (!before || !before->whole) e.drew(y);
    bool composed = true;  // `s.composed` and the rest of compose_line's are there
    bool with_3d = false;  // the line has the 3D's own picture in it

    if (display == 0 || (dispcnt & 0x80)) {  // display off or forced blank: white
        std::fill(std::begin(s.composed), std::end(s.composed), uint16_t(0x7FFF));
    } else if (display == 2) {  // a VRAM bank as the picture
        const uint8_t* bank = vram_lcdc_bank((dispcnt >> 18) & 3);
        const uint8_t* src = bank ? bank + y * kWidth * 2 : nullptr;
        for (int x = 0; x < kWidth; x++) s.composed[x] = src ? uint16_t(src[2 * x] | src[2 * x + 1] << 8) : 0;
    } else if (display == 3) {
        static bool warned = false;
        if (!warned) NTR_LOG("[gpu] main memory display mode is not supported\n");
        warned = true;
        std::memset(s.composed, 0, sizeof s.composed);
    } else {
        layered = true;
        const bool bg0_3d = engine_a && (dispcnt & 8);
        s.bg0_3d = bg0_3d;
        // With the native 3D renderer the 3D is not in memory; it is asked for only when needed.
        const bool without_3d = bg0_3d && gpu3d_backend() != nullptr && !g_capture_on && !text_hd_debug();
        find_letters();
        if (g_find_letters.load(std::memory_order_relaxed)) std::memset(s.letter, 0, sizeof s.letter);  // not read otherwise
        for (int bg = 0; bg < 4; bg++) {
            std::memset(s.bg[bg], 0, sizeof s.bg[bg]);
            const BgType type = bg_type(dispcnt, bg);
            if (!(dispcnt & (0x100u << bg)) || type == BgType::Off) continue;
            // Left out of the picture; never of a capture, which the game can read back.
            if (engine_a && (g_hidden_layers.load(std::memory_order_relaxed) >> bg & 1) && !g_capture_on) continue;
            shown[bg] = true;
            if (bg == 0 && without_3d) std::memset(s.alpha3d, 31, sizeof s.alpha3d), std::memset(s.sprite3d, 0, sizeof s.sprite3d);
            else if (bg == 0 && bg0_3d) draw_3d_bg(r, y, s), with_3d = true;
            else if (kept) kept_background(e, r, bg, type, y, s, *kept);
            else if (type == BgType::Text) draw_text_bg(e, r, bg, y, s.bg[bg], s.letter[bg]);
            else draw_affine_bg(e, r, bg, type, s.bg[bg], s.letter[bg]);
        }
        std::memset(s.obj, 0, sizeof s.obj);
        s.obj_prios = 0;
        std::memset(s.obj_blend, 0, sizeof s.obj_blend);
        std::memset(s.obj_window, 0, sizeof s.obj_window);
        if (dispcnt & 0x1000) {
            if (kept) kept_sprites(e, r, y, s, *kept);
            else draw_sprites(e, r, y, s);
        }
        compute_windows(r, dispcnt, y, s);
        if (without_3d && shown[0] && g_find_letters.load(std::memory_order_relaxed) &&
            letters_need_3d(r, s, shown, palette_at(e.pal_base) & kRgb)) {
            draw_3d_bg(r, y, s);
        }
        // The same is under and over the 3D for the third time: it may stay so. (Much of the game moves at every
        // second frame.)
        if (kept && (same || known) && with_3d && !g_met_letters && ++kept->times > 1) kept->veil.made = make_veil(e, r, s, shown, kept->veil);
        composed = !(without_3d && shown[0] && picture_unread(s));
        if (composed) compose_line(e, r, s, shown);
        if (before && before->veil) {
            const auto drawn = std::make_unique<Scanline>(s);
            compose_veiled(r, s, *before->veil);
            const bool mixed = drawn->mixed || drawn->dimmed;
            kept_checked(std::memcmp(drawn->composed, s.composed, sizeof s.composed) != 0 || std::memcmp(drawn->top3d, s.top3d, sizeof s.top3d) != 0 ||
                             drawn->dimmed != s.dimmed || mixed != s.mixed ||
                             (mixed && (std::memcmp(drawn->plain, s.plain, sizeof s.plain) != 0 ||
                                        std::memcmp(drawn->plain_weight, s.plain_weight, sizeof s.plain_weight) != 0)), "2D around the 3D", y);
            s = *drawn;
        }
    }

    if (engine_a && g_capture_on) {
        // Source A: the composed graphics, or the 3D frame alone.
        uint16_t source_a[kWidth];
        const bool only_3d = load32(memory().io.data() + kDispCapCnt) & (1u << 24);
        if (only_3d) {
            const uint16_t* c3d = gpu3d_line_color(y);
            const uint8_t* a3d = gpu3d_line_alpha(y);
            for (int x = 0; x < kWidth; x++) source_a[x] = c3d[x] | (a3d[x] ? kDrawn : 0);
        } else {
            for (int x = 0; x < kWidth; x++) source_a[x] = s.composed[x] | kDrawn;
        }
        capture(y, source_a);
    }
    e.left_out[y] = !composed;
    if (composed) {
        control_words_line(engine_a, y, s.composed, s.mixed || s.dimmed ? s.plain : nullptr, s.plain_weight, r.bright_shown(), s.dimmed);
        emit(r.bright(), s.composed, s.top3d, kWidth, out);
    } else {
        control_words_no_line(engine_a);
    }
    if (noting(engine_a)) note_line(e, r, y, s, shown, layered, same);
    if (kept) {
        kept->valid = !g_met_letters && !capturing && display < 2;
        kept->whole = !with_3d;
        kept->plain = s.mixed || s.dimmed;
        kept->composed = composed;
        kept->from.since = kept2d::changes.now;
    }
    if (before) {
        kept_checked(g_met_letters || (before->whole && before->composed && composed && (before->plain != kept->plain || std::memcmp(before->screen, out, sizeof before->screen) != 0)) ||
                         (noting(engine_a) && std::memcmp(static_cast<void*>(&before->big), &e.big_lines[y], sizeof(BigLine)) != 0), "picture", y);
    }
    if (g_redraw || g_keep_all) keep_layers(e, r, y, s, shown, layered);

    move_ref_points(e, r);
}

void reload_ref_points() {
    for (Engine& e : g_engines) {
        for (int i = 0; i < 2; i++) {
            load_ref_point(e, i, false);
            load_ref_point(e, i, true);
        }
    }
}

}  // namespace

void gpu2d_hide_map_words(bool on) { g_hide_map_words.store(on, std::memory_order_relaxed); }

MapWords gpu2d_map_words() {
    MapWords out;
    const uint8_t* io = memory().io.data() + 0x1000;
    if (io[kDispCnt] & 0x80 || !(io[kDispCnt + 1] & 0x10)) return out;  // the screen is off, or has no sprites
    for (uint32_t n = 0; n < 128; n++) {
        const uint32_t at = kSecondOam + n * 8;
        const uint16_t attr0 = oam_at(at), attr2 = oam_at(at + 4);
        if ((attr0 & 0x300) == 0x200) continue;
        out.place |= of_place(attr0, attr2), out.objective |= of_objective(attr0, attr2);
    }
    const int master = io[kMasterBright + 1] >> 6;
    if (master == 1 || master == 2) out.light = 1 - float(std::min(io[kMasterBright] & 31, 16)) / 16;
    return out;
}

void gpu2d_hide_layers(uint8_t layers) { g_hidden_layers.store(layers, std::memory_order_relaxed); }

void (*g_frame_dump_2d)() = nullptr;
bool g_big_at_native = false;

void gpu_init() {
    forget_kept();
    for (Engine& e : g_engines) {
        e.big_frame = false;
        std::vector<uint32_t>{}.swap(e.big);
        std::vector<BigLine>{}.swap(e.big_lines);
        std::memset(e.side_window_valid, 0, sizeof e.side_window_valid);
        e.redraw.reset();
    }
    reload_ref_points();
}

void gpu2d_set_redraw(bool on) {
    g_redraw = on;
    gpu3d_set_redraw(on);
    if (on || g_keep_all) return;
    for (Engine& e : g_engines) e.redraw.reset();
}

void gpu2d_keep_frame(bool on) {
    g_keep_all = on;
    g_kept_lines = 0;
    if (!on && !g_redraw)
        for (Engine& e : g_engines) e.redraw.reset();
}

namespace {
bool g_smooth_fades = false;

struct Fade {
    SlowFade slow;
    float dark = 0;         // of the veil over this picture
    uint32_t words[4] = {};  // at the first line
    int left_alone = 0;      // frames: the registers changed between the lines, an effect of its own
};
Fade g_fades[2];  // by engine

// DISPCNT, BLDCNT, BLDY, MASTER_BRIGHT
void fade_words(const Engine& e, uint32_t (&words)[4]) {
    const uint8_t* io = memory().io.data() + e.io_base;
    words[0] = load32(io + kDispCnt);
    words[1] = load32(io + kBldCnt) & 0xFFFF;
    words[2] = io[kBldY] & 31u;
    words[3] = load32(io + kMasterBright) & 0xFFFF;
}

// How far to black the whole picture of an engine is, 0 to 16; -1 when it is not all of it, or not by one thing.
int whole_fade(const Engine& e, const uint32_t (&words)[4]) {
    const uint32_t cnt = words[0], effects = words[1];
    const int master = (words[3] & 31u) ? int(words[3] >> 14) : 0, effect = words[2] ? int(effects >> 6) & 3 : 0;
    const bool layers = ((cnt >> 16) & 3u) == 1 && !(cnt & 0x80) && effect >= 2;  // the colour effects are those of the layers
    if (master) return master == 2 && !layers ? int(std::min(words[3] & 31u, 16u)) : -1;
    if (!layers) return 0;
    const uint32_t shown = (cnt >> 8) & 0x1Fu;
    // Towards white, in windows, with a layer left out, or one mixed with another.
    if (effect != 3 || cnt & 0xE000u || (effects & shown) != shown || (effects >> 8) & 0x3Fu) return -1;
    return effects & 0x20u || (palette_at(e.pal_base) & kRgb) == 0 ? int(std::min(words[2], 16u)) : -1;
}

// Before the lines of a picture. What the game reads back (a capture) has its own fade.
void fades_begin() {
    for (int i = 0; i < 2; i++) {
        Engine& e = g_engines[i];
        Fade& f = g_fades[i];
        e.fade_lifted = 0;
        f.dark = 0;
        fade_words(e, f.words);
        if (f.left_alone) f.left_alone--;
        const int level = g_smooth_fades && !g_capture_on && !f.left_alone ? whole_fade(e, f.words) : -1;
        if (level < 0) {
            f.slow.reset();
            continue;
        }
        const float dark = f.slow.frame(level);
        if (level == 0 || level == SlowFade::kFull) continue;
        e.fade_lifted = uint8_t(level);
        f.dark = dark;
    }
}

// Before each of the others.
void fades_line() {
    for (int i = 0; i < 2; i++) {
        if (!g_engines[i].fade_lifted) continue;
        uint32_t words[4];
        fade_words(g_engines[i], words);
        if (!std::equal(words, words + 4, g_fades[i].words)) g_fades[i].left_alone = 60;
    }
}
}  // namespace

void gpu2d_set_smooth_fades(bool on) { g_smooth_fades = on; }

void gpu_render_line(uint32_t line) {
    if (g_keep_all) g_kept_lines = line == 0 ? 1 : g_kept_lines + 1;
    if (line == 0) {
        g_words_wanted = control_words_wanted();
        g_capture_on = load32(memory().io.data() + kDispCapCnt) & 0x80000000;
        if (g_capture_on) g_last_capture = g_picture_number.load(std::memory_order_relaxed);
    }
    if (line == 0) fades_begin();
    else fades_line();
    draw_line(g_engines[0], true, line);
    draw_line(g_engines[1], false, line);
    if (line != uint32_t(kHeight) - 1) return;
    for (int i = 0; i < 2; i++) g_pixels_shown[i].store(std::exchange(g_pixels_seen[i], false), std::memory_order_relaxed);
}

namespace {

// The enlarged picture of an engine, as handed to the window.
struct Picture {
    int margin = 0, factor = 1, fine = 1;
    bool big = false, on_card = false, redraw = false;
    bool cuts = false;  // redrawn too, by the graphics card
    bool keep_overlay[kHeight] = {};
    bool black_sides = false;  // picture_behind (widescreen.h), and no 3D on the sides
    bool page_sides = false;   // gpu2d_page_sides
};
Picture g_pictures[2];

// Builds the enlarged picture of engine `i` with the 3D frame on screen now. `again`: the 3D alone changed.
void build_picture(int i, int scale, bool again) {
    Engine& e = g_engines[i];
    Picture& p = g_pictures[i];
    const int margin = p.margin, factor = p.factor;
    p.on_card = false;
    BandPool& pool = band_pool();
    const int bands = pool.bands();
    const auto find_cuts = [&] {
        pool.run(bands, [&](int band) {
            for (art2d::Layer& layer : e.redraw->layer) layer.find((band * kHeight) / bands, ((band + 1) * kHeight) / bands);
        });
    };
    if (gpu3d_backend() && !p.redraw) {
        const auto since = std::chrono::steady_clock::now();
        if (p.cuts && !again) {
            find_cuts();
            find_cut_pixels(e);
        }
        const auto pack = [&] { return pack_layers(e, scale, margin, p.keep_overlay, p.black_sides, p.cuts); };
        Gpu3dLayers* there = kept2d::changes.on && !p.cuts ? gpu3d_backend()->layers_there(i) : nullptr;
        if (there && pack_changed_lines(e, scale, margin, p.keep_overlay, p.black_sides, *there, g_packed[i])) {
            if (kept2d::changes.check) kept_checked(there->words != pack().words, "layers", 0);
            p.on_card = gpu3d_backend()->layers_again(i, gpu3d_shown_slot());
        } else {
            for (PackedFrom::Line& line : g_packed[i].line) line = {};
            p.on_card = gpu3d_backend()->layers(i, gpu3d_shown_slot(), pack());
        }
        gpu_add_scaled_work(uint64_t(std::chrono::nanoseconds(std::chrono::steady_clock::now() - since).count()), false);
        if (p.on_card && !(gpu3d_compare_due() && gpu3d_supersampling() == 1 && !host_fast_forward())) return;
        // Refused: the processor draws the 3D of this frame again, and the pictures from here on.
        const int shown = gpu3d_scale();
        if (!p.on_card) gpu3d_backend_failed();
        if (gpu3d_scale() != shown || gpu3d_margin() != (margin ? margin : gpu3d_margin())) {
            if (e.redraw)
                for (art2d::Layer& layer : e.redraw->layer) layer.forget();
            draw_left_out(e);
            p = {};  // the DS's own picture, at its size
            return;
        }
    }
    const size_t pixels = size_t(kWidth + 2 * margin) * kHeight * factor * factor;
    if (e.big.size() != pixels || (e.big.capacity() > pixels && !host_fast_forward())) {
        if (e.big.capacity() > pixels && !host_fast_forward()) {
            std::vector<uint32_t>(pixels, 0).swap(e.big);
        } else {
            if (e.big.capacity() < pixels) e.big.reserve(pixels);
            e.big.resize(pixels);
        }
        again = false;
        if (e.redraw) e.redraw->whole = true;  // the kept rows were in the old one
    }
    const auto since = std::chrono::steady_clock::now();
    if (p.redraw && !again) {
        find_cuts();
        find_dirty(e, factor, margin);
    }
    pool.run(bands, [&](int band) {
        const int y_start = (band * kHeight) / bands;
        const int y_end = ((band + 1) * kHeight) / bands;
        const int width = (kWidth + 2 * margin) * factor;
        for (int y = y_start; y < y_end; y++) {
            if (again ? !e.big_lines[size_t(y)].with_3d : p.redraw && !e.redraw->dirty[y]) continue;
            build_big_line(e, y, factor, p.fine, margin, p.keep_overlay[y], p.black_sides);
            if (p.redraw || p.cuts) redraw_line(e, y, factor, p.fine, e.big.data() + size_t(y) * factor * width + margin * factor, width);
        }
    });
    if (p.on_card) g_gpu3d_compare(i, e.big);
    gpu_add_scaled_work(
        uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - since).count()),
        false);
}

const uint32_t* picture_pixels(int i) {
    if (g_pictures[i].on_card) return gpu3d_backend()->token(i);  // host.cpp asks the renderer for the picture
    return g_pictures[i].big ? g_engines[i].big.data() : g_engines[i].screen;
}

int top_engine() { return load32(memory().io.data() + kPowCnt1) & 0x8000 ? 0 : 1; }  // POWCNT1 bit 15: engine A on top

// Whether the 4:3 part of this picture is a page the host may carry on (page_surround.h). A menu is. So is a card with
// nothing in 3D (the two teams, the formation before a match), or with a picture behind (black_sides), if its edges are
// plain. (The map to travel by has sides of its own: map_sides.h.)
bool page_sides(Engine& e, bool black_sides) {
    static PageVerdict verdict;
    const bool nothing = gpu3d_sides_empty() && !gpu3d_page_shown() && !gpu3d_menu_shown();
    if (!nothing && !(black_sides && gpu3d_menu_only())) {
        verdict = {};
        return gpu3d_page_shown() || gpu3d_menu_only();
    }
    draw_left_out(e);
    static PageEdges edges;
    edges.left.resize(size_t(kHeight)), edges.right.resize(size_t(kHeight));
    for (size_t y = 0; y < size_t(kHeight); y++) {
        const uint32_t* row = e.screen + y * kWidth;
        edges.left[y] = row[0] & 0xFFFFFF, edges.right[y] = row[kWidth - 1] & 0xFFFFFF;
    }
    return verdict.plain(edges.plain());
}

// The pictures of the two engines, from the lines written down and the 3D frame.
void build_pictures(int scale, bool light) {
    for (int i = 0; i < 2; i++) {
        Engine& e = g_engines[i];
        Picture& p = g_pictures[i];
        p = {};
        const int margin = e.big_frame ? frame_margin(e) : 0;
        // The native 3D renderer puts its own pictures together (pack_cut_pixels): those without 3D are redrawn here.
        bool on_processor = gpu3d_backend() == nullptr;
        if (!on_processor && e.redraw && e.big_lines.size() == size_t(kHeight))
            on_processor = std::none_of(e.big_lines.begin(), e.big_lines.end(), [](const BigLine& l) { return l.with_3d; });
        p.redraw = g_redraw && e.redraw && on_processor;
        p.cuts = g_redraw && e.redraw && !on_processor && scale > 1 && scale <= art2d::kMaxScale;
        if ((scale == 1 && margin == 0 && !gpu3d_backend() && !g_big_at_native && !p.redraw) || !e.big_frame || e.big_lines.size() != size_t(kHeight) || light) {
            draw_left_out(e);
            e.big_frame = false;
            continue;
        }
        p.big = true;
        p.margin = margin;
        p.fine = p.redraw ? redraw_fine(scale) : 1;
        p.factor = scale * p.fine;
        if (margin > 0) {
            compute_keep_overlay(e.big_lines.data(), kHeight, kWidth, p.keep_overlay);
            p.black_sides = gpu3d_sides_empty() && picture_behind(e.big_lines.data(), kHeight, kWidth);
            p.page_sides = page_sides(e, p.black_sides);
        }
        build_picture(i, scale, false);
        e.big_frame = p.big;
    }
}

// Hands them to `show`, which gets what host_present does.
void show_pictures(HostPresent show) {
    const int top = top_engine(), bottom = 1 - top;
    show(picture_pixels(top), g_pictures[top].factor, g_pictures[top].margin, picture_pixels(bottom),
         g_pictures[bottom].factor, g_pictures[bottom].margin);
}

// A colour of the pictures, once the line's brightness is on it.
uint32_t shown_colour(uint16_t bright, uint16_t c) {
    const bool top3d = false;
    uint32_t out = 0;
    emit(bright, &c, &top3d, 1, &out);
    return out & 0xFFFFFF;
}

// The letters of an engine's own layers: each pixel of one that is on top says so.
void window_letters_2d(const Engine& e, std::vector<WindowGlyph>& out) {
    struct Seen {
        size_t at;
        uint16_t rows[WindowGlyph::kCell] = {};
    };
    std::unordered_map<uint64_t, Seen> seen;
    for (int y = 0; y < kHeight; y++) {
        const BigLine& line = e.big_lines[size_t(y)];
        if (!line.with_text) continue;
        for (int x = 0; x < kWidth; x++) {
            const BigLetter& l = line.letters[x];
            if (!l.tag) continue;
            const TextGlyph& glyph = *text_glyph(l.tag);
            const int column = int(l.tag & 0x3F), row = int(l.tag >> 8 & 0xFF);
            WindowGlyph g;
            if (column >= WindowGlyph::kCell || row >= WindowGlyph::kCell || !text_window_glyph(glyph, g)) continue;
            const uint64_t key = uint64_t(l.tag >> 16) << 32 | uint32_t((y - row + 256) << 16) | uint32_t(x - column + 256);
            const auto [it, added] = seen.try_emplace(key, Seen{out.size()});
            if (added) {
                g.x = float(x - column), g.y = float(y - row);
                g.edged = false, g.alpha = 0;
                out.push_back(g);
            }
            WindowGlyph& to = out[it->second.at];
            it->second.rows[row] |= uint16_t(1u << column);
            const uint32_t ink = ink_of(l.tag);
            const uint32_t c = shown_colour(line.bright, l.color[ink]);
            if (ink == 1) to.rgb = c, to.alpha = 1;
            if (ink >= 2) to.edge = c, to.edged = true;
        }
    }
    for (const auto& [key, s] : seen) {
        WindowGlyph& g = out[s.at];
        for (int row = 0; row < WindowGlyph::kCell; row++) {
            const int y = int(g.y) + row;
            if (y < 0 || y >= kHeight) continue;
            for (int column = 0; column < std::min<int>(g.columns, WindowGlyph::kCell); column++) {
                const int x = int(g.x) + column;
                if (x >= 0 && x < kWidth && row <= g.bottom && row >= g.top && !(s.rows[row] >> column & 1)) g.hidden[row] |= uint16_t(1u << column);
            }
        }
    }
}

// Those of the 3D picture that BG0 shows: under what is in front of it, and with the effects on it.
void window_letters_3d(const Engine& e, std::vector<WindowGlyph>& out) {
    for (WindowGlyph g : gpu3d_window_letters()) {
        const int first = int(std::floor(g.y + float(g.top) * g.zoom));
        if (first >= 0 && first < kHeight) g.x -= float(e.big_lines[size_t(first)].bg0_hofs);
        bool any = false, coloured = false;
        const auto hidden = [&](int column, int row) {
            const int y = int(std::floor(g.y + (float(row) + 0.5f) * g.zoom)), x = int(std::floor(g.x + (float(column) + 0.5f) * g.zoom));
            if (y < 0 || y >= kHeight) return false;
            const BigLine& line = e.big_lines[size_t(y)];
            if (!line.with_3d || !line.bg0_shown) return true;
            if (x < 0 || x >= kWidth) return false;
            const BigPixel& p = line.px[x];
            if (!(p.window & 1) || line.bg0_key >= p.key[0]) return true;
            if (!coloured) {
                coloured = true;
                const uint16_t behind = p.color[0];
                const int layer[2] = {0, p.layer[0]};
                const auto with = [&](uint32_t rgb) {
                    const uint16_t c = uint16_t((rgb >> 19 & 31) | (rgb >> 11 & 31) << 5 | (rgb >> 3 & 31) << 10);
                    const uint16_t both[2] = {c, behind};
                    return shown_colour(line.bright, apply_effects(line.fx, both, layer, p.window, true, 31, p.obj_blend));
                };
                g.rgb = with(g.rgb);
                if (g.edged) g.edge = with(g.edge);
            }
            return false;
        };
        for (int row = g.top; row <= g.bottom; row++) {
            for (int column = g.left; column <= g.right; column++) {
                if (hidden(column, row)) g.hidden[row] |= uint16_t(1u << column);
                else any |= !(g.hidden[row] >> column & 1);
            }
        }
        if (any) out.push_back(g);
    }
}

}  // namespace

bool gpu2d_page_sides() { return g_pictures[1 - top_engine()].page_sides; }
void gpu2d_edges(std::vector<uint32_t>& out, int columns) {
    Engine& e = g_engines[1 - top_engine()];
    draw_left_out(e);
    out.clear();
    for (size_t y = 0; y < size_t(kHeight); y++) {
        const uint32_t* row = e.screen + y * kWidth;
        out.insert(out.end(), row, row + columns);
        out.insert(out.end(), row + kWidth - columns, row + kWidth);
    }
}
bool gpu2d_movie(int screen) { return g_pixels_shown[screen == 0 ? top_engine() : 1 - top_engine()].load(std::memory_order_relaxed); }

bool gpu2d_captures() {
    return load32(memory().io.data() + kDispCapCnt) & 0x80000000 || g_last_capture + 3 >= g_picture_number.load(std::memory_order_relaxed);
}

// The letters to draw over the picture of a screen (0: the top one), for text_hd_window.
std::vector<WindowGlyph> gpu2d_window_letters(int screen) {
    std::vector<WindowGlyph> out;
    const int i = screen == 0 ? top_engine() : 1 - top_engine();
    const Engine& e = g_engines[i];
    if (!text_hd_window() || !g_pictures[i].big || e.big_lines.size() != size_t(kHeight)) return out;
    if (e.is_a()) window_letters_3d(e, out);
    window_letters_2d(e, out);
    std::erase_if(out, [](const WindowGlyph& g) { return g.right < g.left || g.alpha <= 0; });
    return out;
}

// The lines of this picture drawn before the dot that showed a letter to be drawn over.
static void forget_drawn_over() {
    if (!g_newly_drawn_over.exchange(false, std::memory_order_relaxed)) return;
    for (Engine& e : g_engines) {
        for (BigLine& line : e.big_lines) {
            if (!line.with_text) continue;
            for (BigLetter& l : line.letters)
                if (l.tag && drawn_over(l.tag)) l.tag = 0;
        }
    }
}

float gpu2d_fade_veil(int screen) { return g_fades[screen == 0 ? top_engine() : 1 - top_engine()].dark; }

void gpu_vblank() {
    g_capture_on = false;
    g_picture_number.fetch_add(1, std::memory_order_relaxed);
    if (g_frame_dump_2d) g_frame_dump_2d();
    control_words_vblank(load32(memory().io.data() + kPowCnt1) & 0x8000);
    // Built now, while the 3D frame these lines showed is still the current one.
    const int scale = gpu3d_scale();
    // A frame the window will not show (catching up) builds no enlarged picture.
    const bool light = host_light_frame();
    forget_drawn_over();
    build_pictures(scale, light);
    reload_ref_points();
    show_pictures(host_present);  // the pause menu opens in there: gpu2d_show_again may have built them again
    for (int i = 0; i < 2; i++) {
        Engine& e = g_engines[i];
        Picture& p = g_pictures[i];
        if (p.big && (p.redraw || p.cuts) && e.redraw) {
            keep_picture(*e.redraw);
            e.redraw->whole = p.cuts;  // what the graphics card drew is not in e.big
        }
        // Release enlarged buffers once native 4:3 presentation is active (not on transient light frames).
        if (scale == 1 && p.margin == 0 && !light && !p.big) {
            if (!e.big.empty()) std::vector<uint32_t>{}.swap(e.big);
            // Kept lines are left in there: not given back while they are used.
            if (!e.big_lines.empty() && !(kept2d::changes.on && noting(e.is_a()))) std::vector<BigLine>{}.swap(e.big_lines);
        }
        e.big_frame = false;
        p = {};
    }
}

void gpu_between_pictures(const uint32_t*& top, const uint32_t*& bottom) {
    const uint32_t* pixels[2] = {};
    for (int i = 0; i < 2; i++) {
        const Engine& e = g_engines[i];
        if (!g_pictures[i].big || std::none_of(e.big_lines.begin(), e.big_lines.end(), [](const BigLine& l) { return l.with_3d; }))
            continue;
        build_picture(i, gpu3d_scale(), true);
        if (!g_pictures[i].big) continue;  // refused, at another size: the picture on screen stays until the next frame
        pixels[i] = picture_pixels(i);
    }
    const int on_top = top_engine();
    top = pixels[on_top];
    bottom = pixels[1 - on_top];
}

bool gpu2d_frame_kept() { return g_keep_all && g_kept_lines == uint32_t(kHeight); }

bool gpu2d_show_again(HostPresent show) {
    if (!gpu2d_frame_kept()) return false;
    for (Engine& e : g_engines) {
        const auto needs_big = [](const BigLine& line) { return line.with_3d || line.with_text; };
        e.big_frame = g_redraw || std::any_of(e.big_lines.begin(), e.big_lines.end(), needs_big);
        if (!e.redraw) continue;
        Redraw& d = *e.redraw;
        d.whole = true;
        for (art2d::Layer& layer : d.layer) layer.forget();
    }
    // The kept lines may not have the 3D in their native picture (the graphics card drew it).
    const bool at_native = std::exchange(g_big_at_native, true);
    build_pictures(gpu3d_scale(), false);
    show_pictures(show);
    g_big_at_native = at_native;
    return true;
}

bool gpu2d_shows_3d() {
    const Engine& e = g_engines[0];
    return gpu2d_frame_kept() && std::any_of(e.big_lines.begin(), e.big_lines.end(), [](const BigLine& l) { return l.with_3d; });
}

bool gpu2d_3d_on_top() { return top_engine() == 0; }

// The lines drawn so far in this frame, and what the enlarged picture needs of them.
void gpu2d_state(StateIo& io) {
    io.section("GPU2");
    if (io.loading()) {
        forget_kept();
        for (Fade& f : g_fades) f = {};
    }
    for (Engine& e : g_engines) {
        draw_left_out(e);
        io.value(e.ref_x);
        io.value(e.ref_y);
        io.value(e.screen);
        io.value(e.big_frame);
        if (e.big_frame) io.vector(e.big_lines);
        // Letter tags are not saved (text_hd.cpp): after a load these lines keep the native
        // letters until the game draws them again. Clear stale lines if the saved frame was native
        // or had an incomplete big_lines table.
        if (io.loading()) {
            if (!e.big_frame || e.big_lines.size() != size_t(kHeight)) {
                e.big_frame = false;
                e.big_lines.clear();
            }
            for (BigLine& line : e.big_lines) line.with_text = false;
            e.redraw.reset();  // the lines drawn before the savestate are not known: made again from the next one
            std::memset(e.side_window_valid, 0, sizeof e.side_window_valid);
        }
    }
    io.value(g_capture_on);
}

void gpu2d_frame_inputs(StateIo& io) {
    if (io.loading()) forget_kept();
    for (Engine& e : g_engines) {
        draw_left_out(e);
        io.value(e.screen);
        io.value(e.big_frame);
        io.vector(e.big_lines);
        // A light frame (host_light_frame) is kept too, and drawn in full here.
        if (io.loading() && std::any_of(e.big_lines.begin(), e.big_lines.end(), [](const BigLine& l) { return l.with_3d; })) e.big_frame = true;
        io.value(e.side_window);
        io.value(e.side_window_valid);
    }
    io.bytes(memory().palette.data(), memory().palette.size());
    kept2d::changes.small_written();
    io.bytes(memory().io.data() + kPowCnt1, 4);
}

void gpu_io_written(uint32_t addr) {
    // BG2X/BG2Y/BG3X/BG3Y (0x28-0x2F, 0x38-0x3F) of either engine.
    const uint32_t off = addr & 0xFFF;
    if (off < 0x28 || off >= 0x40 || (off & 0xF) < 8) return;
    load_ref_point(g_engines[(addr >> 12) & 1], int((off - 0x28) / 0x10), off & 4);
}

size_t gpu2d_big_capacity_bytes() {
    size_t total = 0;
    for (const Engine& e : g_engines) {
        total += e.big.capacity() * sizeof(uint32_t) + e.big_lines.capacity() * sizeof(BigLine);
    }
    return total;
}

namespace {
float left_by(bool fades, uint8_t step) { return fades ? 1 - float(std::min(step & 31, 16)) / 16 : 1; }
}  // namespace

float gpu2d_light() {
    const uint8_t* io = memory().io.data();
    const int master = io[kMasterBright + 1] >> 6, effect = io[kBldCnt] >> 6;
    // The colour effect fades the picture as well, when it takes the 3D, which is BG0.
    return left_by(master == 1 || master == 2, io[kMasterBright]) * left_by(effect >= 2 && io[kBldCnt] & 1, io[kBldY]);
}

float gpu2d_top_light() {
    const uint8_t* io = memory().io.data();
    if (!(io[kPowCnt1 + 1] & 0x80)) io += 0x1000;  // engine B has the top screen
    const int master = io[kMasterBright + 1] >> 6, effect = io[kBldCnt] >> 6;
    return left_by(master == 1 || master == 2, io[kMasterBright]) * left_by(effect >= 2 && io[kBldCnt] & 0x1F, io[kBldY]);
}

}  // namespace ntr
