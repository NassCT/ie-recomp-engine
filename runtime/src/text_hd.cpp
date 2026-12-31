// HD text: the game's letters redrawn at the window's resolution
// (docs/modding/MODS.md, "HD text").
//
// How a letter is followed from the game's font to the screen:
// - The game draws FONT8, RUBI8 and FONT12 letters through four methods of its font class
//   (IE3: vtable 0x0208FFEC +0x10..+0x1C, for 4 bpp tiled, 4 bpp linear, 8 bpp tiled and 8 bpp
//   linear targets) from 1 bpp bitmaps in one color, into a RAM buffer or directly into VRAM.
//   FONT12T uses the four methods of a subclass (vtable 0x02091290) with 2 bpp bitmaps:
//   value 1 is the text color, values 2 and 3 take the outline colors stored at +0x1C/+0x1D
//   of the font object. Menus also use NitroSystem's NNS_G2dCharCanvasDrawChar
//   (func_02019170), which draws into a canvas of BG characters or of 1D OBJs with value v
//   mapped to color cl + v - 1.
// - Those functions are hooked here. Every pixel in the drawn letter's box (the drawn columns,
//   all rows of the cell) receives a tag naming the drawn letter and the pixel inside it.
// - Tags follow the bytes they label: block copies (DMA, MIi_CpuCopy*, memcpy...) carry them
//   along, clears and fills erase them.
// - The 2D engine (gpu2d.cpp) looks up the tag of each displayed pixel and checks it against
//   the letter's bitmap (ink where the bitmap has a bit, another color elsewhere), so stale
//   tags on memory overwritten by other means are ignored.
//
// Tag storage: 4 KiB pages of guest bytes allocated on first use, two tags per byte (low and
// high nibble for 4 bpp; 8 bpp uses the first slot). The tag space is main RAM followed by the
// VRAM banks (Memory::vram), so a tag stays with its byte whatever the bank mapping.
//
// HD letters come from a mod's TrueType font (hd/fonts.json, docs/modding/MODS.md). Each
// letter is rasterized once, at kSuper samples per native pixel, and fitted to the game's
// letter: same ink height and centered on the game's ink (squeezed when wider, so the text
// layout stays the game's), at a scale near the one matching the cap height of the game's "H"
// (within kFitRange of it, so stroke weights stay consistent). Letters missing from the
// mod's font keep the game's rendering.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include <ntr/nitro.h>
#include <ntr/game_font.h>
#include <ntr/package.h>

#include "game.h"
#include "game_files.h"
#include "game_text.h"
#include "kept_2d.h"
#include "runtime.h"
#include "traced_letter.h"
#include "../ui/fonts_embedded.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "imstb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace ntr {

namespace {

// --- tag storage -------------------------------------------------------------------------

constexpr uint32_t kPageBytes = 0x1000;
constexpr uint32_t kSpaceBytes = kMainRamSize + 0x00A4000;  // main RAM, then the VRAM banks
constexpr uint32_t kPageCount = kSpaceBytes / kPageBytes;
constexpr uint32_t kGlyphSlots = 0x10000;  // drawn letters remembered at once (ids 1..0xFFFF)

std::unique_ptr<uint32_t[]> g_tag_pages[kPageCount];  // two tags per guest byte
TextGlyph g_drawn[kGlyphSlots];
uint32_t g_next_id = 1;
constexpr uint32_t kPictureIds = kGlyphSlots - 0x1000;  // from here on: the pictures of names, two ids each
bool g_have_tags = false;  // any page allocated yet

void prepare(TextGlyph& g, uint32_t cglp);  // builds the HD letter, see below

// Next drawn-letter id, wrapping around and skipping 0.
uint32_t take_glyph_id() {
    const uint32_t id = g_next_id;
    g_next_id = g_next_id + 1 < kPictureIds ? g_next_id + 1 : 1;
    return id;
}

uint32_t make_tag(uint32_t id, int row, int column) { return id << 16 | uint32_t(row) << 8 | uint32_t(column); }

// Position of a guest address in the tag space, or -1 outside main RAM and VRAM.
int64_t tag_index(uint32_t addr) {
    const uint8_t* host = g_read_pages[addr >> 12];  // the one of the writes can be missing (kept_2d.h)
    if (!host) return -1;
    return text_space_of(host + (addr & 0xFFF));
}

uint32_t* tag_page(uint32_t index, bool create) {
    std::unique_ptr<uint32_t[]>& slot = g_tag_pages[index / kPageBytes];
    if (!slot && create) {
        slot.reset(new uint32_t[kPageBytes * 2]());
        g_have_tags = true;
    }
    return slot.get();
}

// The letters changed there: what the 2D keeps of that memory is not right any more.
void tags_changed(int64_t index, uint32_t bytes) {
    if (index >= kMainRamSize) kept2d::changes.written(uint32_t(index - kMainRamSize), bytes);
}

uint32_t* tag_slot(uint32_t* page, int64_t index) { return page + (index % kPageBytes) * 2; }

void set_tag(uint32_t addr, int nibble, uint32_t tag) {
    const int64_t index = tag_index(addr);
    if (index < 0) return;
    tag_slot(tag_page(uint32_t(index), true), index)[nibble] = tag;
    tags_changed(index, 1);
}

// Which game font a font object is, by its entry in the game's font table (NTR_FONT_TABLE).
// With NTR_FONT_BY_CELL, fonts outside the table (IE2's menus use their own copies, overlay
// 16) are recognised by their glyph cell size and depth: all IE2 fonts share one glyph order.
TextFont font_of(uint32_t font, uint32_t cglp) {
    static constexpr uint32_t kTableOffsets[] = NTR_FONT_OFFSETS;
    static constexpr TextFont kTableFonts[] = {TextFont::Font8, TextFont::Rubi8, TextFont::Font12, TextFont::Font12T};
    for (int i = 0; i < 4; ++i) {
        if (rd32(NTR_FONT_TABLE + kTableOffsets[i]) == font) return kTableFonts[i];
    }
#if NTR_FONT_BY_CELL
    const uint32_t cell_w = rd8(cglp), cell_h = rd8(cglp + 1), depth = rd8(cglp + 6);
    if (cell_w == 7 && cell_h == 8 && depth == 1) return TextFont::Font8;
    if (cell_w == 11 && cell_h == 12 && depth == 1) return TextFont::Font12;
    if (cell_w == 12 && cell_h == 12 && depth == 2) return TextFont::Font12T;
#else
    (void)cglp;
#endif
    return TextFont::Other;
}

enum class Layout { Tiled4, Linear4, Tiled8, Linear8 };

// Byte offset of pixel (px, py) in a buffer `width` pixels wide.
uint32_t pixel_offset(Layout layout, uint32_t width, int px, int py) {
    switch (layout) {
        case Layout::Tiled4:
            return (width >> 3) * 0x20 * (py >> 3) + (py & 7) * 4 + (px >> 3) * 0x20 + ((px & 7) >> 1);
        case Layout::Linear4: return (width * py + px) / 2;
        case Layout::Tiled8: return (py >> 3) * (width >> 3) * 0x40 + (py & 7) * 8 + (px >> 3) * 0x40 + (px & 7);
        default: return width * py + px;
    }
}

// Registers of a font blit call: (font, bitmap, buffer, buffer width), the rest on the
// stack (color, CWDH entry, rows, x, y).
struct BlitCall {
    uint32_t font, bitmap, buffer, width, sp;
};

void tag_blit(const BlitCall& call, Layout layout, int bpp) {
    const uint8_t color = rd8(call.sp);
    const uint32_t cwdh = rd32(call.sp + 4);
    const int rows = int32_t(rd32(call.sp + 8));
    const int x = int32_t(rd32(call.sp + 12));
    const int y = int32_t(rd32(call.sp + 16));
    const int left = int8_t(rd8(cwdh));
    const int columns = int8_t(rd8(cwdh + 2)) - left;
    // Where column 0 lands: some fonts ignore the left bearing (NTR_FONT_NO_LEFT flag).
    const int shift = NTR_FONT_NO_LEFT && rd8(call.font + NTR_FONT_NO_LEFT) ? 0 : left;
    const uint32_t cglp = rd32(rd32(call.font + 4) + 8);
    const uint32_t glyph_bytes = rd16(cglp + 2);
    if (columns <= 0 || rows <= 0 || columns > 0x3F || rows > 0xFF || glyph_bytes == 0 || call.bitmap < cglp + 8) return;

    const uint32_t id = take_glyph_id();
    TextGlyph& g = g_drawn[id];
    g.font = font_of(call.font, cglp);
    g.bitmap = call.bitmap;
    g.index = uint16_t((call.bitmap - cglp - 8) / glyph_bytes);
    g.cell_w = rd8(cglp);
    g.cell_h = rd8(cglp + 1);
    g.columns = uint8_t(columns);
    g.bpp = uint8_t(bpp);
    g.depth8 = layout == Layout::Tiled8 || layout == Layout::Linear8;
    const uint8_t color_mask = g.depth8 ? 0xFF : 0x0F;
    g.colors[0] = 0;
    g.colors[1] = color & color_mask;
    g.colors[2] = rd8(call.font + 0x1C) & color_mask;
    g.colors[3] = rd8(call.font + 0x1D) & color_mask;
    g.cglp = cglp;
    prepare(g, cglp);

    for (int row = 0; row < rows; ++row) {
        const int py = y + row;
        for (int col = 0; col < columns; ++col) {
            const int px = x + shift + col;
            if (px < 0 || py < 0) continue;
            const uint32_t at = call.buffer + pixel_offset(layout, call.width, px, py);
            set_tag(at, g.depth8 ? 0 : (px & 1), make_tag(id, row, col));
        }
    }
}

// Records `g` under a new id and tags its pixels; `locate(col, row, &addr, &nibble)` maps a
// bitmap pixel to the buffer (false: outside it).
template <typename Locate>
uint32_t tag_glyph_pixels(TextGlyph g, int columns, int rows, Locate locate) {
    const uint32_t id = take_glyph_id();
    g.columns = uint8_t(columns);
    g_drawn[id] = g;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < columns; ++col) {
            uint32_t addr;
            int nibble;
            if (locate(col, row, &addr, &nibble)) set_tag(addr, nibble, make_tag(id, row, col));
        }
    }
    return id;
}

// NitroSystem's character number for character (x, y) of a canvas made of 1D OBJs
// (func_020184f0): the canvas is split into the largest OBJs that fit, with the shapes of
// the table at NTR_OBJ_SHAPES; sw/sh are log2 of the first OBJ's size in characters.
uint32_t obj1d_char(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t sw, uint32_t sh) {
    uint32_t base = 0;
    for (int step = 0; step < 64; ++step) {
        const uint32_t mask_w = ~0u << sw, mask_h = ~0u << sh;
        uint32_t ow = w & mask_w, oh = h & mask_h;  // the area covered by full-size OBJs
        if (y < oh) {
            if (x < ow) {
                return ow * (y & mask_h) + base + ((x & mask_w) << sh) + ((y & ~mask_h) << sw) + (x & ~mask_w);
            }
            // Right strip.
            base += ow * oh;
            x -= ow;
            ow = w - ow;
        } else {
            base += w * oh;
            if (x < ow) {
                // Bottom strip.
                y -= oh;
                oh = h - oh;
            } else {
                // Bottom-right corner.
                base += ow * (h - oh);
                x -= ow;
                y -= oh;
                ow = w - ow;
                oh = h - oh;
            }
        }
        const int shape_w = int(ow) < 8 ? 31 - __builtin_clz(ow | 1) : 3;
        const int shape_h = int(oh) < 8 ? 31 - __builtin_clz(oh | 1) : 3;
        const uint32_t entry = NTR_OBJ_SHAPES + shape_h * 8 + shape_w * 2;
        sw = rd8(entry);
        sh = rd8(entry + 1);
        w = ow;
        h = oh;
    }
    return 0;
}

// --- HD fonts ------------------------------------------------------------------------------

constexpr int kSuper = 8;           // samples per native pixel along each axis
constexpr float kFitRange = 1.35f;  // per-letter scale stays within [1/kFitRange, kFitRange] of the font's
constexpr int kFontSlots = 5;       // TextFont values; 0 (Other) is never drawn in HD

struct HdGlyph {
    int w = 0, h = 0;            // in samples: the game's cell times kSuper
    std::vector<uint8_t> value;  // 0 empty, 1 fill, 2/3 outline (2 bpp fonts)
};

// A letter of the game's font as smooth strokes, and what the window's text needs of it.
struct StrokeGlyph : HdGlyph {
    char32_t c = 0;       // 0: not known, or a picture
    bool redrawn = false;  // a mod's own letter, not known: as lines even beside our font
    bool bold = false;    // of a font of thick strokes
    bool plain = false;   // strokes too thick: the game's own pixels
    uint8_t left = 1, right = 0, top = 0, bottom = 0, cap = 0, base = 0;
    uint16_t ink[WindowGlyph::kCell] = {};  // by row
    TracedLetter traced;  // empty when plain
};

struct HdFont {
    std::vector<uint8_t> ttf;
    stbtt_fontinfo info{};
    bool ok = false;
    bool own_shape = false;            // no TrueType font: the game's own strokes, smooth (own_strokes)
    std::vector<uint32_t> codepoints;  // character of each glyph index of the game's font (0: none)
    uint32_t cglp = 0;                 // glyph section of the game's font, as last seen
    bool fitted = false;
    float scale = 0;  // TrueType units to native pixels
    std::unique_ptr<std::atomic<HdGlyph*>[]> glyphs{new std::atomic<HdGlyph*>[0x10000]()};

    HdFont() = default;
    HdFont(const HdFont&) = delete;
    HdFont& operator=(const HdFont&) = delete;
    ~HdFont() {
        if (!glyphs) return;
        for (size_t i = 0; i < 0x10000; ++i) delete glyphs[i].load(std::memory_order_relaxed);
    }
};

std::mutex g_fonts_mutex;                           // guards g_fonts growth and font-handle lookup
std::deque<HdFont> g_fonts;                         // every font loaded from the mods in use
std::atomic<HdFont*> g_font_for[kFontSlots] = {};  // the HD font used for each game font
HdFont* g_mod_font[kFontSlots] = {};                // the one a mod gives it, null without
HdFont* g_own_strokes = nullptr;                    // the game's own strokes, once asked for
bool g_strokes = false;                             // used where no mod gives a font
const char* const kFontNames[kFontSlots] = {"", "FONT8", "RUBI8", "FONT12", "FONT12T"};

// Value of pixel (x, y) of a glyph bitmap of the game (rows of cell_w pixels, MSB first).
int bitmap_value(uint32_t bitmap, int cell_w, int bpp, int x, int y) {
    const uint32_t bit = uint32_t(y * cell_w + x) * bpp;
    return (rd8(bitmap + bit / 8) >> (8 - bpp - bit % 8)) & ((1 << bpp) - 1);
}

// Picks the font scale from the cap height: the ink height of the first of "HAIO0" that the
// game's font has, over the TrueType box height of the same character.
bool fit(HdFont& f, const TextGlyph& g) {
    f.fitted = true;
    const uint32_t glyph_bytes = rd16(f.cglp + 2);
    for (uint32_t ch : {'H', 'A', 'I', 'O', '0'}) {
        const auto found = std::find(f.codepoints.begin(), f.codepoints.end(), ch);
        if (found == f.codepoints.end()) continue;
        const uint32_t bitmap = f.cglp + 8 + uint32_t(found - f.codepoints.begin()) * glyph_bytes;
        int first_row = -1, last_row = -1;
        for (int y = 0; y < g.cell_h; ++y) {
            for (int x = 0; x < g.cell_w; ++x) {
                if (bitmap_value(bitmap, g.cell_w, g.bpp, x, y) != 1) continue;
                if (first_row < 0) first_row = y;
                last_row = y;
            }
        }
        int x0, y0, x1, y1;
        if (first_row < 0 || !stbtt_GetCodepointBox(&f.info, int(ch), &x0, &y0, &x1, &y1) || y1 <= y0) continue;
        f.scale = float(last_row - first_row + 1) / float(y1 - std::max(y0, 0));
        return true;
    }
    f.scale = 0;
    return false;
}

// Bounding box of the game's ink (value 1) in a glyph, and how often each value occurs.
struct InkBox {
    int left = -1, right = -1, top = -1, bottom = -1;
    int count[4] = {};
};

InkBox measure_ink(const TextGlyph& g) {
    InkBox ink;
    for (int y = 0; y < g.cell_h; ++y) {
        for (int x = 0; x < g.cell_w; ++x) {
            const int v = bitmap_value(g.bitmap, g.cell_w, g.bpp, x, y);
            ink.count[v]++;
            if (v != 1) continue;
            if (ink.left < 0 || x < ink.left) ink.left = x;
            ink.right = std::max(ink.right, x);
            if (ink.top < 0) ink.top = y;
            ink.bottom = y;
        }
    }
    return ink;
}

// Grows the fill by one native pixel (a disc of radius kSuper) with `value`: the outline.
void add_outline(HdGlyph& out, uint8_t value) {
    const std::vector<uint8_t> fill = out.value;
    auto filled = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < out.w && y < out.h && fill[size_t(y) * out.w + x] != 0;
    };
    for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
            if (fill[size_t(y) * out.w + x]) continue;
            bool near = false;
            for (int dy = -kSuper; dy <= kSuper && !near; ++dy) {
                for (int dx = -kSuper; dx <= kSuper && !near; ++dx) {
                    near = dx * dx + dy * dy <= kSuper * kSuper && filled(x + dx, y + dy);
                }
            }
            if (near) out.value[size_t(y) * out.w + x] = value;
        }
    }
}

HdGlyph* rasterize(HdFont& f, const TextGlyph& g, uint32_t cp) {
    auto* out = new HdGlyph;
    out->w = g.cell_w * kSuper;
    out->h = g.cell_h * kSuper;
    out->value.assign(size_t(out->w) * out->h, 0);
    const InkBox ink = measure_ink(g);
    if (ink.left < 0) return out;  // blank glyph (a space)

    // Vertical scale: the font scale, adjusted (within kFitRange) to the game's ink height.
    float sy = f.scale * kSuper;
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&f.info, int(cp), sy, sy, &x0, &y0, &x1, &y1);
    if (y1 > y0) {
        const float k = float((ink.bottom - ink.top + 1) * kSuper) / float(y1 - y0);
        sy *= std::clamp(k, 1.0f / kFitRange, kFitRange);
    }
    // Horizontal scale: the same, narrowed when the letter is wider than the game's ink.
    float sx = sy;
    stbtt_GetCodepointBitmapBox(&f.info, int(cp), sx, sy, &x0, &y0, &x1, &y1);
    const int max_width = (ink.right - ink.left + 2) * kSuper;
    if (x1 - x0 > max_width) {
        sx *= float(max_width) / float(x1 - x0);
        stbtt_GetCodepointBitmapBox(&f.info, int(cp), sx, sy, &x0, &y0, &x1, &y1);
    }
    const int bw = x1 - x0, bh = y1 - y0;
    if (bw <= 0 || bh <= 0) return out;
    std::vector<uint8_t> coverage(size_t(bw) * bh);
    stbtt_MakeCodepointBitmap(&f.info, coverage.data(), bw, bh, bw, sx, sy, int(cp));

    // Centered on the game's ink.
    const int center_x = (ink.left + ink.right + 1) * kSuper / 2;
    const int center_y = (ink.top + ink.bottom + 1) * kSuper / 2;
    const int origin_x = center_x - bw / 2, origin_y = center_y - bh / 2;
    // Kept within half a pixel of the game's ink sideways and one pixel above and below (dots
    // and accents sit higher), so whatever the game draws around the letter stays visible.
    const int min_x = std::max(0, ink.left * kSuper - kSuper / 2);
    const int max_x = std::min(out->w, (ink.right + 1) * kSuper + kSuper / 2);
    const int min_y = std::max(0, (ink.top - 1) * kSuper);
    const int max_y = std::min(out->h, (ink.bottom + 2) * kSuper);
    for (int y = 0; y < bh; ++y) {
        const int oy = origin_y + y;
        if (oy < min_y || oy >= max_y) continue;
        for (int x = 0; x < bw; ++x) {
            const int ox = origin_x + x;
            if (ox < min_x || ox >= max_x || coverage[size_t(y) * bw + x] < 128) continue;
            out->value[size_t(oy) * out->w + ox] = 1;
        }
    }
    if (g.bpp == 2 && (ink.count[2] || ink.count[3])) add_outline(*out, ink.count[3] > ink.count[2] ? 3 : 2);
    return out;
}

// The game's letters are strokes one pixel wide: the same letter drawn as a pen would, along the middle of its pixels,
// with round ends. The steps of a slope or a curve are evened out; a corner between two straight strokes stays where it
// is. Null for a letter of thicker strokes: the steps are those of its outline then (art2d.h does those).
HdGlyph* own_strokes(const TextGlyph& g) {
    constexpr int kAround[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    constexpr float kRadius = 0.52f;
    struct Point {
        float x, y;
    };
    const auto ink = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < g.cell_w && y < g.cell_h && bitmap_value(g.bitmap, g.cell_w, g.bpp, x, y) == 1;
    };
    // Two pixels touching by a corner are joined unless one beside them already joins them.
    const auto joined = [&](int x, int y, int k) {
        const int dx = kAround[k][0], dy = kAround[k][1];
        return ink(x + dx, y + dy) && (k < 4 || (!ink(x + dx, y) && !ink(x, y + dy)));
    };
    const size_t cells = size_t(g.cell_w) * g.cell_h;
    std::vector<Point> at(cells);
    std::vector<int> pixels;
    size_t blocks = 0;  // full squares of four pixels
    for (int y = 0; y < g.cell_h; ++y) {
        for (int x = 0; x < g.cell_w; ++x) {
            if (!ink(x, y)) continue;
            const int i = y * g.cell_w + x;
            pixels.push_back(i);
            at[size_t(i)] = {float(x) + 0.5f, float(y) + 0.5f};
            blocks += ink(x + 1, y) && ink(x, y + 1) && ink(x + 1, y + 1);
        }
    }
    if (blocks * 8 > pixels.size()) return nullptr;
    const std::vector<Point> before = at;
    for (const int i : pixels) {
        const int x = i % g.cell_w, y = i / g.cell_w;
        int next[2] = {}, count = 0;
        bool slanted = false;
        for (int k = 0; k < 8; ++k) {
            if (!joined(x, y, k)) continue;
            if (count < 2) next[count] = i + kAround[k][1] * g.cell_w + kAround[k][0];
            count++;
            slanted |= k >= 4;
        }
        if (count != 2 || !slanted) continue;  // an end, a crossing, or straight strokes
        const Point &a = before[size_t(next[0])], &b = before[size_t(next[1])], &p = before[size_t(i)];
        at[size_t(i)] = {(a.x + 2 * p.x + b.x) / 4, (a.y + 2 * p.y + b.y) / 4};
    }
    auto* out = new HdGlyph;
    out->w = g.cell_w * kSuper;
    out->h = g.cell_h * kSuper;
    out->value.assign(size_t(out->w) * out->h, 0);
    const auto stroke = [&](Point a, Point b) {
        const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
        const auto low = [](float u, float v) { return std::max(0, int((std::min(u, v) - kRadius) * kSuper)); };
        const auto high = [](float u, float v, int most) { return std::min(most - 1, int((std::max(u, v) + kRadius) * kSuper)); };
        for (int y = low(a.y, b.y); y <= high(a.y, b.y, out->h); ++y) {
            for (int x = low(a.x, b.x); x <= high(a.x, b.x, out->w); ++x) {
                const float px = (float(x) + 0.5f) / kSuper - a.x, py = (float(y) + 0.5f) / kSuper - a.y;
                const float t = length > 0 ? std::clamp((px * dx + py * dy) / length, 0.0f, 1.0f) : 0.0f;
                const float ox = px - t * dx, oy = py - t * dy;
                if (ox * ox + oy * oy <= kRadius * kRadius) out->value[size_t(y) * out->w + x] = 1;
            }
        }
    };
    InkBox seen;
    for (const int i : pixels) {
        const int x = i % g.cell_w, y = i / g.cell_w;
        stroke(at[size_t(i)], at[size_t(i)]);
        for (const int k : {0, 1, 4, 5})  // each pair once
            if (joined(x, y, k)) stroke(at[size_t(i)], at[size_t(i + kAround[k][1] * g.cell_w + kAround[k][0])]);
    }
    if (g.bpp == 2) seen = measure_ink(g);
    if (seen.count[2] || seen.count[3]) add_outline(*out, seen.count[3] > seen.count[2] ? 3 : 2);
    return out;
}

uint32_t shape_of(const TextGlyph& g) {
    uint32_t hash = 2166136261u;
    const auto add = [&hash](uint32_t byte) { hash = (hash ^ byte) * 16777619u; };
    add(g.cell_w), add(g.cell_h), add(g.bpp);
    if (g.bpp != 1 && g.bpp != 2) return hash;
    for (uint32_t i = 0; i < (uint32_t(g.cell_w) * g.cell_h * g.bpp + 7) / 8; ++i) add(rd8(g.bitmap + i));
    return hash;
}

// The characters of a font of the game in memory, by glyph, and the place of its capitals.
struct FontMap {
    std::vector<char32_t> chars;
    uint8_t cap = 0, base = 0;
    bool bold = false;  // thick strokes
};

const FontMap& font_map(uint32_t cglp) {
    static std::unordered_map<uint64_t, FontMap> maps;
    const uint64_t key = uint64_t(rd32(cglp)) << 32 | cglp;  // its place and the size of its cells
    const auto [known, added] = maps.try_emplace(key);
    FontMap& map = known->second;
    if (!added) return map;
#ifdef NTR_CHARSET_HIGH
    // NFTR: the font's information comes just before its glyphs, and points to its code maps.
    uint32_t info = 0;
    for (const uint32_t size : {0x1Cu, 0x20u})
        if (rd32(cglp - 8 - size) == 0x46494E46) info = cglp - 8 - size;
    if (!info) return map;
    const auto place = [&](uint32_t at) { return at && at < 0x02000000 ? at + info - 0x10 : at; };  // not made an address yet
    const auto put = [&](uint32_t code, uint32_t glyph) {
        if (glyph >= 0x2000) return;
        const uint8_t bytes[2] = {uint8_t(code > 0xFF ? code >> 8 : code), uint8_t(code > 0xFF ? code & 0xFF : 0)};
        char32_t c = 0;
        if (game_char(bytes, code > 0xFF ? 2 : 1, c) != (code > 0xFF ? 2u : 1u)) return;
        if (glyph >= map.chars.size()) map.chars.resize(glyph + 1);
        if (!map.chars[glyph] || code < 0x100) map.chars[glyph] = c;
    };
    int left = 64;
    for (uint32_t at = place(rd32(info + 0x18)); at >= 0x02000000 && at < 0x02800000 && left--; at = place(rd32(at + 8))) {
        const uint32_t first = rd16(at), last = rd16(at + 2), method = rd16(at + 4);
        if (last < first) break;
        if (method == 2) {
            for (uint32_t i = 0, n = rd16(at + 12); i < n; ++i) put(rd16(at + 14 + 4 * i), rd16(at + 16 + 4 * i));
            continue;
        }
        for (uint32_t code = first; code <= last; ++code) put(code, method == 0 ? rd16(at + 12) + code - first : rd16(at + 12 + 2 * (code - first)));
    }
    const auto capital = std::find(map.chars.begin(), map.chars.end(), U'H');
    if (capital == map.chars.end()) return map;
    TextGlyph g{};
    g.cell_w = rd8(cglp), g.cell_h = rd8(cglp + 1), g.bpp = rd8(cglp + 6);
    g.bitmap = cglp + 8 + uint32_t(capital - map.chars.begin()) * rd16(cglp + 2);
    if (g.bpp != 1 && g.bpp != 2) return map;
    const InkBox ink = measure_ink(g);
    if (ink.top >= 0) map.cap = uint8_t(ink.bottom - ink.top + 1), map.base = uint8_t(ink.bottom + 1);
    map.bold = !std::unique_ptr<HdGlyph>(own_strokes(g));
#endif
    return map;
}

const stbtt_fontinfo* window_font(bool bold) {
    static stbtt_fontinfo font[2];
    static const bool ok = stbtt_InitFont(&font[0], kTextFont, stbtt_GetFontOffsetForIndex(kTextFont, 0)) != 0 &&
                           stbtt_InitFont(&font[1], kBoldFont, stbtt_GetFontOffsetForIndex(kBoldFont, 0)) != 0;
    return ok ? &font[bold] : nullptr;
}

// The large font of the game, once it has drawn a letter: the small ones are drawn as its letters, whose bitmaps have the
// room to show what they are.
uint32_t g_large_font = 0;
constexpr int kLargeCell = 11;

TextGlyph large_glyph(char32_t c) {
    TextGlyph g{};
    if (!g_large_font || !c) return g;
    const FontMap& map = font_map(g_large_font);
    const auto at = std::find(map.chars.begin(), map.chars.end(), c);
    if (at == map.chars.end()) return g;
    g.cell_w = rd8(g_large_font), g.cell_h = rd8(g_large_font + 1), g.bpp = rd8(g_large_font + 6);
    g.bitmap = g_large_font + 8 + uint32_t(at - map.chars.begin()) * rd16(g_large_font + 2);
    return g;
}

TracedLetter trace_glyph(const TextGlyph& g) {
    return trace_letter(g.cell_w, g.cell_h, [&](int x, int y) { return bitmap_value(g.bitmap, g.cell_w, g.bpp, x, y) == 1; });
}

std::unique_ptr<StrokeGlyph> stroke_letter(const TextGlyph& g, char32_t c, const FontMap& map) {
    auto out = std::make_unique<StrokeGlyph>();
    out->redrawn = c && game_letters_redrawn(kFontNames[int(g.font)]).count(c);
    if (HdGlyph* strokes = own_strokes(g)) {
        static_cast<HdGlyph&>(*out) = std::move(*strokes);
        delete strokes;
    } else {
        out->plain = true;
    }
    if (c && !out->redrawn && map.cap && g.cell_w <= WindowGlyph::kCell && g.cell_h <= WindowGlyph::kCell && window_font(map.bold) &&
        (c == ' ' || stbtt_FindGlyphIndex(window_font(map.bold), int(c)))) {
        const InkBox ink = measure_ink(g);
        out->c = c, out->cap = map.cap, out->base = map.base, out->bold = map.bold;
        if (ink.left >= 0) out->left = uint8_t(ink.left), out->right = uint8_t(ink.right), out->top = uint8_t(ink.top), out->bottom = uint8_t(ink.bottom);
        for (int y = 0; y < g.cell_h; ++y)
            for (int x = 0; x < g.cell_w; ++x)
                if (bitmap_value(g.bitmap, g.cell_w, g.bpp, x, y) == 1) out->ink[y] |= uint16_t(1u << x);
    }
    if (!out->plain) {
        // Its own shape when the mod drew it in the small font alone.
        const bool alone = out->redrawn && !game_letters_redrawn("FONT12").count(c);
        const TextGlyph large = g.cell_h < kLargeCell && !alone ? large_glyph(c) : TextGlyph{};
        out->traced = trace_glyph(large.bitmap ? large : g);
        if (large.bitmap) {
            const InkBox ink = measure_ink(g);
            out->traced = fit_letter(out->traced, ink.left, ink.top, ink.right, ink.bottom);
        }
        if (g.cell_h < kLargeCell) out->traced.radius = 0.43f;
        const InkBox ink = measure_ink(g);
        if (ink.left >= 0) out->left = uint8_t(ink.left), out->right = uint8_t(ink.right), out->top = uint8_t(ink.top), out->bottom = uint8_t(ink.bottom);
    }
    if (out->plain && !out->c) return nullptr;
    return out;
}

// By character and shape, never freed: a renderer may still read them. Null for a letter own_strokes() leaves alone.
std::unordered_map<uint64_t, std::unique_ptr<StrokeGlyph>> g_stroke_letters;
std::atomic<bool> g_window{false};  // text_hd_window
std::atomic<bool> g_window_sharp{false};  // text_hd_window_font

// Builds the HD version of a letter just drawn, once per glyph. Runs on the CPU thread; the
// 2D and 3D engines only read the result.
void prepare(TextGlyph& g, uint32_t cglp) {
    g.shape = shape_of(g);
    g.strokes = nullptr;
    const int slot = int(g.font);
    if (slot <= 0 || slot >= kFontSlots) return;
    HdFont* font = g_font_for[slot].load(std::memory_order_acquire);
    if (!font) return;
    HdFont& f = *font;
    if (f.own_shape) {
        const FontMap& map = font_map(cglp);
        if (g.cell_h >= kLargeCell && g.cell_h < 16 && g.bpp == 1 && map.cap) g_large_font = cglp;
        const char32_t c = g.index < map.chars.size() ? map.chars[g.index] : 0;
        const auto [known, added] = g_stroke_letters.try_emplace(uint64_t(g_large_font != 0) << 63 | uint64_t(c) << 32 | g.shape);
        if (added) known->second = stroke_letter(g, c, map);
        g.strokes = known->second.get();
        return;
    }
    if (!f.ok || g.index >= f.codepoints.size() || !f.codepoints[g.index]) return;
    const uint32_t cp = f.codepoints[g.index];
    if (!stbtt_FindGlyphIndex(&f.info, int(cp))) return;  // the TrueType font lacks it
    if (f.glyphs[g.index].load(std::memory_order_acquire)) return;
    f.cglp = cglp;
    if (!f.fitted && !fit(f, g)) return;
    if (f.scale <= 0) return;
    f.glyphs[g.index].store(rasterize(f, g, cp), std::memory_order_release);
}

// NTR_HD_TEXT=0 disables HD text (read once).
bool on() {
    static const bool disabled = [] {
        const char* env = std::getenv("NTR_HD_TEXT");
        return env && env[0] == '0';
    }();
    return !disabled;
}

int font_slot(const std::string& name) {
    for (int i = 1; i < kFontSlots; ++i) {
        if (name == kFontNames[i]) return i;
    }
    return 0;
}


// --- technique names -----------------------------------------------------------------------
// The name of a technique, shown big in its 3D cut-in ("Pluie de météores"), is a picture of
// the game's (data_iz/pic3d/script/<language>/mbv_c.pkb: entry "mbv_c<n>.pac_", named by the
// CRC-32 of that name, is technique n of command.dat; LZ10, 3 sections: the 4 bpp texels, the
// palette, then its size; IE1 keeps the entries as files of that folder), loaded into a texture
// as it is. The pictures are matched by their bytes, and each is drawn again from the
// technique's name (command.STR) with the HD font of FONT12 or the port's title font, fitted to the box of the game's letters with the game's colors: a fill (one color per
// row, for the pictures in gradient) inside an outline of the picture's width.

constexpr uint64_t kNameFnvBasis = 0xCBF29CE484222325ull, kNameFnvPrime = 0x100000001B3ull;
struct Names {
    std::unordered_map<uint64_t, std::u32string> by_key;  // by name_key
    std::vector<size_t> sizes;                            // the sizes of their texels, in bytes
};
std::atomic<const Names*> g_names{nullptr};  // read-only once there
std::atomic<HdFont*> g_own_font{nullptr};    // the port's font, once names are wanted without a mod
std::atomic<bool> g_names_own{false};

constexpr uint32_t kTitleFontId = 0xFFFFF;  // the font of the big names without a mod's, no index of g_fonts

// Kanit Black Italic, the titles of the launcher and the menus: as heavy as the game's big letters.
const HdFont* title_font() {
    static HdFont font;
    static const bool ok = [] {
        font.ok = true;
        font.ttf.assign(std::begin(kTitleFont), std::end(kTitleFont));
        return stbtt_InitFont(&font.info, font.ttf.data(), stbtt_GetFontOffsetForIndex(font.ttf.data(), 0)) != 0;
    }();
    return ok ? &font : nullptr;
}

// The font the names are drawn with: the mod's for FONT12, or ours.
HdFont* names_font() {
    if (HdFont* font = g_font_for[int(TextFont::Font12)].load(std::memory_order_acquire); font && !font->own_shape) return font;
    return g_names_own.load(std::memory_order_relaxed) ? g_own_font.load(std::memory_order_acquire) : nullptr;
}

// --- the small pictures of names (menus, a match's buttons)
// An entry of mbd_c.pkb is 1,024 bytes: its palette, its map of 14 x 2 tiles in order, and from 0x80 their 4 bpp dots.
// Dots: 0 nothing, 7 the letters' shadow, 15 the white around, 9 or 12 the letters (red, blue). IE2 adds a badge at the
// end of some, in 4 or 5: it stays the game's.
constexpr int kPictureW = 112, kPictureH = 16, kPictureHalf = kPictureW / 2;
constexpr uint32_t kPictureBytes = 1024, kPictureDots = 0x80;
constexpr uint8_t kNotName = 4;  // in `value`: the badge
struct NamePicture {
    std::u32string name;
    std::vector<uint8_t> value;         // 0 nothing, 1 letters, 2 around, 3 shadow
    std::atomic<HdGlyph*> hd{nullptr};
    HdFont* font = nullptr;             // that `hd` was drawn with
};
struct PictureFile {
    uint32_t rom = 0, size = 0;                    // where the game reads it
    std::unordered_map<uint32_t, uint32_t> at;     // its place in the file: index in g_pictures
};
std::deque<NamePicture> g_pictures;      // the game's thread adds them; the renderers read those that have a tag
std::vector<PictureFile> g_picture_files;
std::deque<std::unique_ptr<HdGlyph>> g_old_pictures;  // drawn with another font: a renderer may still read them

uint64_t name_key(const uint8_t* bytes, size_t size) {
    uint64_t hash = kNameFnvBasis;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * kNameFnvPrime;
    hash = (hash ^ size) * kNameFnvPrime;
    return hash ? hash : 1;
}

#if defined(NTR_CHARSET_HIGH) && defined(NTR_TECHNIQUE_NAMES)
// A file of the cartridge as the game reads it (mods included: game_files.h).
std::vector<uint8_t> game_file(const NitroFile& f) { return game_file_read(f.id); }

// Name `index` of a .STR table (32-byte grid, at most 128 bytes read, like the game).
std::u32string str_name(const std::vector<uint8_t>& table, size_t index) {
    std::u32string out;
    const size_t start = index * 32;
    if (start >= table.size()) return out;
    const size_t end = std::min(table.size(), start + 128);
    for (size_t at = start; at < end && table[at];) {
        char32_t c;
        const size_t used = game_char(&table[at], end - at, c);
        if (!used) return {};
        out.push_back(c);
        at += used;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
#endif

// --- drawing a name again

struct Rgb5 {
    uint8_t r, g, b;
    uint32_t packed() const { return uint32_t(r) | uint32_t(g) << 5 | uint32_t(b) << 10; }
    static Rgb5 unpack(uint32_t v) { return {uint8_t(v & 31), uint8_t(v >> 5 & 31), uint8_t(v >> 10 & 31)}; }
};

uint32_t most_frequent(const std::unordered_map<uint32_t, int>& counts, uint32_t fallback) {
    int best = 0;
    for (const auto& [color, n] : counts) {
        if (n > best || (n == best && color < fallback)) best = n, fallback = color;
    }
    return fallback;
}

// Distance (in pixels) from each pixel to the nearest pixel of `inside`, 0 inside: two passes
// of a 3x3 chamfer (1 and sqrt 2), close enough to round for outlines a few pixels wide.
std::vector<float> distance_out(const std::vector<uint8_t>& inside, int w, int h) {
    constexpr float kFar = 1e9f, kDiagonal = 1.41421356f;
    std::vector<float> d(inside.size());
    for (size_t i = 0; i < inside.size(); ++i) d[i] = inside[i] ? 0.0f : kFar;
    auto at = [&](int x, int y) -> float { return x < 0 || y < 0 || x >= w || y >= h ? kFar : d[size_t(y) * w + x]; };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float& v = d[size_t(y) * w + x];
            v = std::min({v, at(x - 1, y) + 1, at(x, y - 1) + 1, at(x - 1, y - 1) + kDiagonal, at(x + 1, y - 1) + kDiagonal});
        }
    }
    for (int y = h - 1; y >= 0; --y) {
        for (int x = w - 1; x >= 0; --x) {
            float& v = d[size_t(y) * w + x];
            v = std::min({v, at(x + 1, y) + 1, at(x, y + 1) + 1, at(x + 1, y + 1) + kDiagonal, at(x - 1, y + 1) + kDiagonal});
        }
    }
    return d;
}

// The name laid out in font units (y up): where each letter starts and the box of its ink; nothing when the font lacks one.
std::vector<float> lay_name(const stbtt_fontinfo& info, const std::u32string& text, float& ux0, float& ux1, float& uy0, float& uy1) {
    ux0 = 1e9f, ux1 = -1e9f, uy0 = 1e9f, uy1 = -1e9f;
    std::vector<float> pens;
    float pen = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != ' ' && !stbtt_FindGlyphIndex(&info, int(text[i]))) return {};
        if (i) pen += float(stbtt_GetCodepointKernAdvance(&info, int(text[i - 1]), int(text[i])));
        pens.push_back(pen);
        int advance, bearing, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(&info, int(text[i]), &advance, &bearing);
        if (text[i] != ' ' && stbtt_GetCodepointBox(&info, int(text[i]), &x0, &y0, &x1, &y1)) {
            ux0 = std::min(ux0, pen + float(x0)), ux1 = std::max(ux1, pen + float(x1));
            uy0 = std::min(uy0, float(y0)), uy1 = std::max(uy1, float(y1));
        }
        pen += float(advance);
    }
    if (ux1 <= ux0 || uy1 <= uy0) pens.clear();
    return pens;
}

// Its ink in a picture of W x H samples: 1 inside a letter; `coverage`, when asked for, has its soft edges (0-255).
std::vector<uint8_t> ink_name(const stbtt_fontinfo& info, const std::u32string& text, const std::vector<float>& pens, float sx, float sy,
                              float start, float baseline, int W, int H, std::vector<uint8_t>* coverage = nullptr) {
    std::vector<uint8_t> ink(size_t(W) * H, 0), glyph;
    if (coverage) coverage->assign(ink.size(), 0);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ' ') continue;
        const float gx = start + pens[i] * sx;
        const float fx = gx - std::floor(gx), fy = baseline - std::floor(baseline);
        int x0, y0, x1, y1;
        stbtt_GetCodepointBitmapBoxSubpixel(&info, int(text[i]), sx, sy, fx, fy, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0) continue;
        glyph.assign(size_t(gw) * gh, 0);
        stbtt_MakeCodepointBitmapSubpixel(&info, glyph.data(), gw, gh, gw, sx, sy, fx, fy, int(text[i]));
        const int ox = int(std::floor(gx)) + x0, oy = int(std::floor(baseline)) + y0;
        for (int y = std::max(0, -oy); y < gh && oy + y < H; ++y) {
            for (int x = std::max(0, -ox); x < gw && ox + x < W; ++x) {
                const uint8_t part = glyph[size_t(y) * gw + x];
                const size_t sample = size_t(oy + y) * W + ox + x;
                if (part >= 128) ink[sample] = 1;
                if (coverage) (*coverage)[sample] = std::max((*coverage)[sample], part);
            }
        }
    }
    return ink;
}

// A small picture's name in our letters: the fill in the box of the game's, their shadow one dot right and down, and the
// white around both, at kSuper samples a dot.
HdGlyph* draw_small_name(const NamePicture& p, const stbtt_fontinfo& info) {
    int x0 = kPictureW, x1 = -1, end = 0;
    for (size_t i = 0; i < p.value.size(); ++i) {
        const int x = int(i % kPictureW), v = p.value[i];
        if (v == 1) x0 = std::min(x0, x), x1 = std::max(x1, x);
        if (v && v != kNotName) end = std::max(end, x / 8 * 8 + 8);  // the game does not show the empty tiles after it
    }
    float left = 0, right = 0, top = 0, bottom = 0;
    const std::vector<float> pens = lay_name(info, p.name, left, right, bottom, top);
    if (x1 < 0 || pens.empty()) return nullptr;
    auto* out = new HdGlyph;
    out->w = kPictureW * kSuper, out->h = kPictureH * kSuper;
    const int W = out->w, H = out->h;
    // Every name at one size: a capital is 8 dots high on the 12th row, whatever the accents and the tails add.
    int cx0, cy0, cx1, cy1;
    if (!stbtt_GetCodepointBox(&info, 'H', &cx0, &cy0, &cx1, &cy1) || cy1 <= 0) return delete out, nullptr;
    const float sy = 8.0f * kSuper / float(cy1), room = (std::min(float(x1 + 1), float(end) - 2.4f) - float(x0)) * kSuper;
    const float sx = std::min(1.15f * sy, room / (right - left));
    const float baseline = 12.0f * kSuper, start = float(x0 * kSuper) - left * sx;
    std::vector<uint8_t> ink = ink_name(info, p.name, pens, sx, sy, start, baseline, W, H);
    std::vector<uint8_t> body(ink.size());
    const std::vector<float> letters = distance_out(ink, W, H);
    out->value.assign(ink.size(), 0);
    constexpr float kBold = 0.2f * kSuper;
    for (size_t i = 0; i < ink.size(); ++i) ink[i] = letters[i] <= kBold;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const size_t i = size_t(y) * W + x;
            const int back = kSuper * 3 / 4;
            const bool shadow = x >= back && y >= back && ink[size_t(y - back) * W + x - back];
            body[i] = ink[i] || shadow;
            out->value[i] = ink[i] ? 1 : shadow ? 3 : 0;
        }
    }
    const std::vector<float> d = distance_out(body, W, H);
    for (size_t i = 0; i < body.size(); ++i) {
        if (!out->value[i] && d[i] <= 1.25f * kSuper) out->value[i] = 2;
    }
    return out;
}

#if defined(NTR_CHARSET_HIGH) && defined(NTR_TECHNIQUE_NAMES)
const NitroFile* file_of(const std::string& path) {
    for (const NitroFile& f : game_files()) {
        if (f.path == path) return &f;
    }
    return nullptr;
}

// The name of technique `n` (command.dat, records of 28 bytes; command.STR).
std::u32string technique_name(const std::vector<uint8_t>& commands, const std::vector<uint8_t>& strings, uint32_t n) {
    constexpr size_t kCommandSize = 28, kNameIndex = 0x14;
    const size_t record = size_t(n) * kCommandSize;
    if (record + kCommandSize > commands.size()) return {};
    return str_name(strings, commands[record + kNameIndex] | commands[record + kNameIndex + 1] << 8);
}

// The names command.STR cuts short, or leaves in Japanese (186 and 187, twins of 182 and 162), as
// the game's own pictures write them. A name cut short in another language keeps its picture.
struct FullName {
    const char* language;
    uint32_t technique;
    const char32_t* name;
};
constexpr FullName kFullNames[] = {
    {"fr", 140, U"Trampoline du tonnerre"},
    {"fr", 172, U"Bouclier d'énergie totale"},
    {"fr", 186, U"Main magique"},
    {"fr", 187, U"Main céleste"},
    {"fr", 196, U"Batte toute-puissante"},
    {"fr", 209, U"Manchot empereur n° 2"},
    {"fr", 277, U"Manchot empereur n° 1"},
    {"fr", 283, U"Super trampoline du tonnerre"},
    {"fr", 454, U"Batte toute-puissante"},
};

// The entries named like a technique's that show something else: "Raté !", "Blocage" and the
// names of the teams, in their own colors (235-250), and drawn numbers (below 101).
bool technique_picture(uint32_t n) { return n > 100 && (n < 235 || n > 250); }

// The name to write for technique n: `name`, as command.STR has it, unless it is not whole.
std::u32string full_name(const std::string& language, uint32_t n, std::u32string name) {
    const bool cut = name.find(U'.') != std::u32string::npos;
    const bool japanese = std::any_of(name.begin(), name.end(), [](char32_t c) { return c >= 0x3040; });
    if (!cut && !japanese) return name;
    for (const FullName& full : kFullNames) {
        if (full.technique == n && language == full.language) return full.name;
    }
    return {};
}

// The 3D cut-in's pictures of one language: in IE2 one file and its index, in IE1 a file each.
void load_big_names(const std::string& folder, const std::string& language, const std::vector<uint8_t>& commands,
                    const std::vector<uint8_t>& strings, const std::unordered_map<uint32_t, uint32_t>& technique_of, Names& out, size_t& found) {
    std::vector<uint8_t> pac;
    auto add = [&](uint32_t technique, const std::vector<uint8_t>& file, size_t at, size_t packed) {
        if (!technique_picture(technique) || !lz10_decompress(file, at, packed, pac) || pac.size() < 0x20 || load32(&pac[0]) < 1) return;
        const uint32_t offset = load32(&pac[4]), size = load32(&pac[8]);
        if (offset > pac.size() || size > pac.size() - offset || size == 0) return;
        ++found;
        std::u32string name = full_name(language, technique, technique_name(commands, strings, technique));
        if (name.empty()) return;
        out.by_key[name_key(&pac[offset], size)] = std::move(name);
        if (std::find(out.sizes.begin(), out.sizes.end(), size) == out.sizes.end()) out.sizes.push_back(size);
    };
    const NitroFile *index_file = file_of(folder + "/mbv_c.pkh"), *body_file = file_of(folder + "/mbv_c.pkb");
    if (index_file && body_file) {
        const std::vector<uint8_t> pkh = game_file(*index_file), pkb = game_file(*body_file);
        for (size_t at = 0; at + 16 <= pkh.size(); at += 16) {
            const auto technique = technique_of.find(load32(&pkh[at]));
            if (technique != technique_of.end()) add(technique->second, pkb, load32(&pkh[at + 4]), load32(&pkh[at + 8]));
        }
        return;
    }
    for (const NitroFile& f : game_files()) {
        if (f.path.size() < folder.size() + 2 || f.path.compare(0, folder.size(), folder) != 0 || f.path[folder.size()] != '/') continue;
        const auto technique = technique_of.find(crc32(reinterpret_cast<const uint8_t*>(f.path.data()) + folder.size() + 1, f.path.size() - folder.size() - 1));
        if (technique == technique_of.end()) continue;
        const std::vector<uint8_t> file = game_file(f);
        add(technique->second, file, 0, file.size());
    }
}

// The small ones: "PackNum", then for each the technique's number, its place and its size.
void load_small_names(const std::string& folder, const std::vector<uint8_t>& commands, const std::vector<uint8_t>& strings) {
    const NitroFile *index_file = file_of(folder + "/mbd_c.pkh"), *body_file = file_of(folder + "/mbd_c.pkb");
    if (!index_file || !body_file) return;
    const std::vector<uint8_t> pkh = game_file(*index_file), pkb = game_file(*body_file);
    if (pkh.size() < 0x30 || std::memcmp(pkh.data(), "PackNum", 7) != 0) return;
    PictureFile file;
    // Where the game finds it: the FAT it reads, which a mod may have moved.
    file.rom = rom_read32(rom_read32(0x48) + uint32_t(body_file->id) * 8), file.size = uint32_t(pkb.size());
    for (size_t at = 0x30; at + 12 <= pkh.size(); at += 12) {
        const uint32_t place = load32(&pkh[at + 4]), size = load32(&pkh[at + 8]);
        if (size != kPictureBytes || place % 4 || place > pkb.size() || pkb.size() - place < size) continue;
        if (kPictureIds + 2 * g_pictures.size() + 2 > kGlyphSlots) break;
        std::u32string name = technique_name(commands, strings, load32(&pkh[at]));
        if (name.empty() || load32(&pkb[place]) != 3 || load32(&pkb[place + 20]) != kPictureDots) continue;
        NamePicture& p = g_pictures.emplace_back();
        p.name = std::move(name);
        p.value.assign(size_t(kPictureW) * kPictureH, 0);
        TextGlyph g{};
        g.font = TextFont::Picture, g.cell_w = g.columns = kPictureHalf, g.cell_h = kPictureH, g.bpp = 2;
        g.colors[1] = 9, g.colors[2] = 15, g.colors[3] = 7;
        int badge = kPictureW;
        for (int y = 0; y < kPictureH; ++y) {
            for (int x = 0; x < kPictureW; ++x) {
                const uint32_t tile = uint32_t(y / 8 * (kPictureW / 8) + x / 8);
                const uint8_t dot = pkb[place + kPictureDots + tile * 32 + uint32_t(y % 8 * 4 + x % 8 / 2)] >> (x % 2 * 4) & 15;
                if (dot == 4 || dot == 5) badge = std::min(badge, x - 1);
                if (dot == 12) g.colors[1] = 12;
                p.value[size_t(y) * kPictureW + x] = dot == 15 ? 2 : dot == 7 ? 3 : dot ? 1 : 0;
            }
        }
        for (int y = 0; y < kPictureH; ++y) {
            for (int x = badge; x < kPictureW; ++x) p.value[size_t(y) * kPictureW + x] = kNotName;
        }
        const uint32_t index = uint32_t(g_pictures.size() - 1);
        g_drawn[kPictureIds + 2 * index] = g_drawn[kPictureIds + 2 * index + 1] = g;
        file.at[place] = index;
    }
    if (!file.at.empty()) g_picture_files.push_back(std::move(file));
}
#endif

// Reads the names once they can be drawn: at startup, or when the setting comes on during the game.
void load_names() {
#if defined(NTR_CHARSET_HIGH) && defined(NTR_TECHNIQUE_NAMES)  // the games whose files this knows
    static bool loaded = false;
    if (loaded || !on()) return;
    {
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        if (g_fonts.empty() && !g_names_own.load(std::memory_order_relaxed)) return;
    }
    loaded = true;
    std::unordered_map<uint32_t, uint32_t> technique_of;  // CRC-32 of "mbv_c<n>.pac_" -> n
    for (uint32_t n = 0; n < 1000; ++n) {
        char entry[24];
        std::snprintf(entry, sizeof entry, "mbv_c%03u.pac_", n);
        technique_of[crc32(reinterpret_cast<const uint8_t*>(entry), std::strlen(entry))] = n;
    }
    auto names = std::make_unique<Names>();
    size_t found = 0;
    const std::string prefix = "data_iz/logic/", suffix = "/command.dat";
    std::vector<std::string> languages;
    for (const NitroFile& f : game_files()) {
        if (f.path.size() <= prefix.size() + suffix.size() || f.path.compare(0, prefix.size(), prefix) != 0 ||
            f.path.compare(f.path.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        languages.push_back(f.path.substr(prefix.size(), f.path.size() - prefix.size() - suffix.size()));
    }
    for (const std::string& language : languages) {
        const NitroFile *commands_file = file_of(prefix + language + "/command.dat"), *names_file = file_of(prefix + language + "/command.STR");
        if (!names_file) continue;
        const std::vector<uint8_t> commands = game_file(*commands_file), strings = game_file(*names_file);
        load_big_names("data_iz/pic3d/script/" + language, language, commands, strings, technique_of, *names, found);
        for (const char* folder : {"data_iz/pic2d/cmd/", "data_iz/pic2d/cmd01/"}) load_small_names(folder + language, commands, strings);
    }
    if (found || !g_pictures.empty()) {
        NTR_LOG("[hd] technique names: %zu of %zu large pictures, %zu small ones, drawn again as text\n", names->by_key.size(), found, g_pictures.size());
    }
    if (!names->by_key.empty()) g_names.store(names.release(), std::memory_order_release);
#endif
}

}  // namespace

// --- public interface ----------------------------------------------------------------------

int64_t text_space_of(const uint8_t* host) {
    Memory& m = memory();
    const uint8_t* ram = m.main_ram.data();
    if (host >= ram && host < ram + m.main_ram.size()) return host - ram;
    const uint8_t* vram = m.vram.data();
    if (host >= vram && host < vram + m.vram.size()) return kMainRamSize + (host - vram);
    return -1;
}

uint32_t text_tag(const uint8_t* host, int nibble) {
    if (!g_have_tags || !host) return 0;
    const int64_t index = text_space_of(host);
    if (index < 0) return 0;
    uint32_t* page = g_tag_pages[index / kPageBytes].get();
    return page ? tag_slot(page, index)[nibble] : 0;
}

const TextGlyph* text_glyph(uint32_t tag) {
    const uint32_t id = tag >> 16;
    return id ? &g_drawn[id] : nullptr;
}

int text_glyph_value(const TextGlyph& g, uint32_t tag) {
    if (g.font == TextFont::Picture) {
        const uint32_t id = (tag >> 16) - kPictureIds;
        return g_pictures[id / 2].value[size_t(tag >> 8 & 0xFF) * kPictureW + (tag & 0x3F) + id % 2 * kPictureHalf];
    }
    const uint32_t col = tag & 0x3F, row = (tag >> 8) & 0xFF;
    const uint32_t bit = (row * g.cell_w + col) * g.bpp;
    return (rd8(g.bitmap + bit / 8) >> (8 - g.bpp - bit % 8)) & ((1 << g.bpp) - 1);
}

void text_tags_copy(uint32_t dst, uint32_t src, uint32_t size) {
    if (!g_have_tags) return;
    while (size > 0) {
        // Stay within one page on both sides.
        const uint32_t chunk = std::min({size, kPageBytes - (dst & 0xFFF), kPageBytes - (src & 0xFFF)});
        const int64_t to = tag_index(dst), from = tag_index(src);
        if (to >= 0) {
            const uint32_t* src_page = from >= 0 ? tag_page(uint32_t(from), false) : nullptr;
            // A destination page is created only when there are tags to copy.
            if (uint32_t* dst_page = tag_page(uint32_t(to), src_page != nullptr)) {
                uint32_t* out = tag_slot(dst_page, to);
                const size_t bytes = chunk * 2 * sizeof(uint32_t);
                if (src_page) {
                    std::memmove(out, src_page + (from % kPageBytes) * 2, bytes);
                } else {
                    std::memset(out, 0, bytes);
                }
                tags_changed(to, chunk);
            }
        }
        dst += chunk;
        src += chunk;
        size -= chunk;
    }
}

void text_tags_clear(uint32_t dst, uint32_t size) {
    if (!g_have_tags) return;
    while (size > 0) {
        const uint32_t chunk = std::min(size, kPageBytes - (dst & 0xFFF));
        const int64_t to = tag_index(dst);
        uint32_t* page = to >= 0 ? tag_page(uint32_t(to), false) : nullptr;
        if (page) {
            std::memset(tag_slot(page, to), 0, chunk * 2 * sizeof(uint32_t));
            tags_changed(to, chunk);
        }
        dst += chunk;
        size -= chunk;
    }
}

int text_hd_value(uint32_t tag, float fx, float fy) {
    const TextGlyph* g = text_glyph(tag);
    if (!g || !on()) return -1;
    const int slot = int(g->font);
    int col = int(tag & 0x3F);
    const HdGlyph* hd = nullptr;
    if (g->font == TextFont::Picture) {
        const uint32_t id = (tag >> 16) - kPictureIds;
        if (names_font()) hd = g_pictures[id / 2].hd.load(std::memory_order_acquire);
        col += int(id % 2) * kPictureHalf;
    } else if (slot > 0 && slot < kFontSlots) {
        const HdFont* font = g_font_for[slot].load(std::memory_order_acquire);
        // Our own font is only drawn over the window: where it cannot be, the letter keeps the game's pixels.
        const bool sharp = g_window_sharp.load(std::memory_order_relaxed);
        hd = !font             ? nullptr
             : font->own_shape ? (sharp ? nullptr : static_cast<const HdGlyph*>(g->strokes))
                               : font->glyphs[g->index].load(std::memory_order_acquire);
    }
    if (!hd || hd->value.empty()) return -1;
    // Never past the pixel's own samples: at the very end of one the sum may round up to the next
    // (raster.comp.hlsl, sample_letters, works it out the same way).
    const int row = int((tag >> 8) & 0xFF);
    const int x = std::min(int((float(col) + fx) * kSuper), col * kSuper + kSuper - 1);
    const int y = std::min(int((float(row) + fy) * kSuper), row * kSuper + kSuper - 1);
    if (x < 0 || y < 0 || x >= hd->w || y >= hd->h) return 0;
    return hd->value[size_t(y) * hd->w + x];
}

int text_hd_load(const std::string& font, std::vector<uint8_t> ttf, std::vector<uint32_t> codepoints) {
    if (font_slot(font) == 0) return -1;
    std::lock_guard<std::mutex> lock(g_fonts_mutex);
    HdFont& f = g_fonts.emplace_back();
    f.ttf = std::move(ttf);
    f.codepoints = std::move(codepoints);
    const int offset = stbtt_GetFontOffsetForIndex(f.ttf.data(), 0);
    f.ok = offset >= 0 && stbtt_InitFont(&f.info, f.ttf.data(), offset);
    if (!f.ok) {
        g_fonts.pop_back();
        return -1;
    }
    return int(g_fonts.size() - 1);
}

namespace {

// The mod's font for a slot, or the game's own strokes, or none.
void choose_font(int slot) {
    HdFont* const chosen = g_mod_font[slot] ? g_mod_font[slot] : g_strokes ? g_own_strokes : nullptr;
    if (g_font_for[slot].exchange(chosen, std::memory_order_acq_rel) == chosen) return;
    // Letters already drawn (possibly on screen now) get their HD version in the new font, unless the memory of their
    // font has been used again since.
    for (uint32_t id = 1; chosen && id < kGlyphSlots; ++id) {
        TextGlyph& g = g_drawn[id];
        if (int(g.font) == slot && g.cglp && shape_of(g) == g.shape) prepare(g, g.cglp);
    }
    gpu3d_invalidate_textures();
}

}  // namespace

void text_hd_own_strokes(bool on) {
    if (g_strokes == on) return;
    g_strokes = on;
    if (!g_own_strokes) {
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        g_own_strokes = &g_fonts.emplace_back();
        g_own_strokes->own_shape = true;
    }
    for (int slot = 1; slot < kFontSlots; ++slot) choose_font(slot);
}

void text_hd_window(bool on) {
    if (g_window.exchange(on, std::memory_order_relaxed) != on) gpu3d_invalidate_textures();
}

void text_hd_window_font(bool sharp) {
    if (g_window_sharp.exchange(sharp, std::memory_order_relaxed) != sharp) gpu3d_invalidate_textures();
}

bool text_hd_traces() { return g_window.load(std::memory_order_relaxed) && !g_window_sharp.load(std::memory_order_relaxed); }

namespace {

const TracedLetter* large_letter(char32_t c) {
    static std::unordered_map<char32_t, TracedLetter> letters;
    if (!g_large_font) return nullptr;
    const auto [known, added] = letters.try_emplace(c);
    if (added) {
        const TextGlyph g = large_glyph(c);
        if (g.bitmap) known->second = trace_glyph(g);
    }
    return known->second.lines.empty() ? nullptr : &known->second;
}

}  // namespace

const TracedLetter* text_game_letter(char32_t c, bool always) { return g_window_sharp.load(std::memory_order_relaxed) && !always ? nullptr : large_letter(c); }

const TracedLetter* text_mod_letter(char32_t c) { return game_letters_redrawn("FONT12").count(c) ? large_letter(c) : nullptr; }

bool text_hd_window() { return g_window.load(std::memory_order_relaxed) && on(); }

const StrokeGlyph* window_letter(const TextGlyph& g) {
    const int slot = int(g.font);
    if (slot <= 0 || slot >= kFontSlots || !text_hd_window()) return nullptr;
    const HdFont* font = g_font_for[slot].load(std::memory_order_acquire);
    const auto* letter = font && font->own_shape ? static_cast<const StrokeGlyph*>(g.strokes) : nullptr;
    const bool drawn = letter && (g_window_sharp.load(std::memory_order_relaxed) ? letter->c != 0 || (letter->redrawn && !letter->traced.lines.empty()) : !letter->traced.lines.empty());
    return drawn && letter->bottom < WindowGlyph::kCell && letter->right < WindowGlyph::kCell ? letter : nullptr;
}

bool text_window_glyph(const TextGlyph& g, WindowGlyph& out) {
    const StrokeGlyph* letter = window_letter(g);
    if (!letter) return false;
    out.c = letter->c;
    out.left = letter->left, out.right = letter->right, out.top = letter->top, out.bottom = letter->bottom;
    out.columns = g.columns, out.cap = letter->cap, out.base = letter->base;
    out.traced = g_window_sharp.load(std::memory_order_relaxed) && letter->c ? nullptr : &letter->traced;
    out.edged = g.bpp == 2, out.bold = letter->bold;
    return true;
}

bool text_hd_followed(uint32_t tag) {
    return text_hd_value(tag, 0.5f, 0.5f) >= 0 || window_letter(*text_glyph(tag));
}

bool text_window_ink(const TextGlyph& g, int column, int row) {
    const StrokeGlyph* letter = window_letter(g);
    return letter && row < WindowGlyph::kCell && letter->ink[row] >> column & 1;
}

WordPicture text_word_picture(const std::u32string& word, bool bold, float cap, float width, float reach) {
    WordPicture out;
    const stbtt_fontinfo* font = window_font(bold);
    int cap_x0, cap_y0, cap_x1, cap_y1;
    if (!font || word.empty() || !stbtt_GetCodepointBox(font, 'H', &cap_x0, &cap_y0, &cap_x1, &cap_y1) || cap_y1 <= 0) return out;
    const float scale = cap / float(cap_y1);
    // The letters one after the other, in the font's units.
    std::vector<float> at;
    float pen = 0, low = 1e9f, high = -1e9f;
    int top = 0, bottom = 0;
    for (size_t i = 0; i < word.size(); ++i) {
        int advance = 0, bearing = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointHMetrics(font, int(word[i]), &advance, &bearing);
        at.push_back(pen);
        if (stbtt_GetCodepointBox(font, int(word[i]), &x0, &y0, &x1, &y1)) {
            low = std::min(low, pen + float(x0)), high = std::max(high, pen + float(x1));
            top = std::max(top, y1), bottom = std::min(bottom, y0);
        }
        pen += float(advance);
        if (i + 1 < word.size()) pen += float(stbtt_GetCodepointKernAdvance(font, int(word[i]), int(word[i + 1])));
    }
    if (high <= low) return out;
    // A word narrower than the game's has its letters set apart, not drawn wider: they would look bolder than the others.
    const float fit = std::clamp(width / ((high - low) * scale), 0.76f, 1.2f), across = scale * std::min(fit, 1.0f);
    const float apart = fit > 1 && word.size() > 1 ? (fit - 1) * (high - low) * scale / float(word.size() - 1) : 0;
    const float ink = (high - low) * across + apart * float(word.size() - 1);
    const int room = int(std::ceil(reach)) + 1;
    out.w = int(std::ceil(ink)) + 2 * room + 1;
    out.h = int(std::ceil(float(top - bottom) * scale)) + 2 * room + 2;
    const int line = int(std::ceil(float(top) * scale)) + room;  // the baseline
    out.x = float(room) - (width - ink) / 2;
    out.y = float(line);
    if (out.w > 4096 || out.h > 1024) return WordPicture{};
    out.fill.assign(size_t(out.w) * size_t(out.h), 0);
    std::vector<uint8_t> letter;
    for (size_t i = 0; i < word.size(); ++i) {
        const float x = float(room) + (at[i] - low) * across + apart * float(i), part = x - std::floor(x);
        int x0, y0, x1, y1;
        stbtt_GetCodepointBitmapBoxSubpixel(font, int(word[i]), across, scale, part, 0, &x0, &y0, &x1, &y1);
        const int w = x1 - x0, h = y1 - y0;
        if (w <= 0 || h <= 0) continue;
        letter.assign(size_t(w) * size_t(h), 0);
        stbtt_MakeCodepointBitmapSubpixel(font, letter.data(), w, h, w, across, scale, part, 0, int(word[i]));
        for (int v = 0; v < h; ++v) {
            for (int u = 0; u < w; ++u) {
                const int px = int(std::floor(x)) + x0 + u, py = line + y0 + v;
                if (px < 0 || py < 0 || px >= out.w || py >= out.h) continue;
                uint8_t& to = out.fill[size_t(py) * size_t(out.w) + size_t(px)];
                to = uint8_t(std::min(255, to + letter[size_t(v) * size_t(w) + size_t(u)]));
            }
        }
    }
    if (reach <= 0) return out;
    out.edge = out.fill;
    const int most = int(std::ceil(reach));
    for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
            float best = 0;
            for (int dy = -most; dy <= most; ++dy) {
                for (int dx = -most; dx <= most; ++dx) {
                    if (x + dx < 0 || y + dy < 0 || x + dx >= out.w || y + dy >= out.h) continue;
                    const uint8_t from = out.fill[size_t(y + dy) * size_t(out.w) + size_t(x + dx)];
                    if (float(from) <= best) continue;
                    best = std::max(best, float(from) * std::clamp(reach + 0.5f - std::sqrt(float(dx * dx + dy * dy)), 0.0f, 1.0f));
                }
            }
            out.edge[size_t(y) * size_t(out.w) + size_t(x)] = uint8_t(best);
        }
    }
    return out;
}

void text_hd_use(const std::string& font, int handle) {
    const int slot = font_slot(font);
    if (slot == 0) return;
    HdFont* chosen = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        if (handle >= 0 && size_t(handle) < g_fonts.size()) chosen = &g_fonts[size_t(handle)];
    }
    g_mod_font[slot] = chosen;
    choose_font(slot);
}

bool text_hd_drawing() {
    if (!on()) return false;
    if (g_names_own.load(std::memory_order_relaxed)) return true;
    for (int slot = 1; slot < kFontSlots; ++slot) {
        if (g_font_for[slot].load(std::memory_order_relaxed)) return true;
    }
    return false;
}

bool text_hd_debug() {
    static const bool debug = std::getenv("NTR_HD_TEXT_DEBUG") != nullptr;
    return debug;
}

// --- hooks (config/<game>/hle.tsv) ---------------------------------------------------------

// NNS_G2dCharCanvasDrawChar(canvas, font, x, y, cl, code).
void hle_nns_draw_char(Cpu& c, GuestFn orig) {
    Cpu helper = c;  // the state at entry, for the guest calls below
    const uint32_t canvas = c.r[0], font = c.r[1], sp = c.r[13];
    const int x = int32_t(c.r[2]), y = int32_t(c.r[3]);
    const uint32_t cl = rd32(sp), code = rd16(sp + 4);
    orig(c);
    if (!on()) return;

    // Glyph index of the character (the font's default glyph when missing), then its widths.
    helper.r[0] = font;
    helper.r[1] = code;
    call_address(helper, NTR_FONT_GLYPH_INDEX);
    const uint32_t glyph = helper.r[0] == 0xFFFF ? rd16(rd32(font) + 2) : helper.r[0];
    helper.r[0] = font;
    helper.r[1] = glyph;
    call_address(helper, NTR_FONT_GLYPH_WIDTHS);
    const uint32_t cwdh = helper.r[0];
    const uint32_t cglp = rd32(rd32(font) + 8);
    if (rd8(cglp + 7) != 0) return;  // rotated glyphs are not handled

    const uint32_t vtable = rd32(canvas + 0x14);
    const bool obj_canvas = vtable == NTR_CANVAS_VTABLE_OBJ;
    if (!obj_canvas && vtable != NTR_CANVAS_VTABLE_BG) return;
    const uint32_t chars = rd32(canvas);
    const uint32_t area_w = rd32(canvas + 4), area_h = rd32(canvas + 8);
    const uint32_t param = rd32(canvas + 0x10);
    const uint32_t depth = rd8(canvas + 0xC);
    if (depth != 4 && depth != 8) return;

    TextGlyph g{};
    g.font = font_of(font - 4, cglp);
    g.cell_w = rd8(cglp);
    g.cell_h = rd8(cglp + 1);
    g.bpp = rd8(cglp + 6);
    g.depth8 = depth == 8;
    g.index = uint16_t(glyph);
    g.bitmap = cglp + 8 + glyph * rd16(cglp + 2);
    const uint32_t color_mask = depth == 8 ? 0xFF : 0x0F;
    for (int v = 1; v < 4; ++v) g.colors[v] = uint8_t((cl + v - 1) & color_mask);
    g.cglp = cglp;
    prepare(g, cglp);

    const int x0 = x + int8_t(rd8(cwdh));
    const int width = rd8(cwdh + 1);
    const int rows = g.cell_h;
    if (width <= 0 || width > 0x3F || (g.bpp != 1 && g.bpp != 2)) return;
    tag_glyph_pixels(g, width, rows, [&](int col, int row, uint32_t* addr, int* nibble) {
        const int px = x0 + col, py = y + row;
        if (px < 0 || py < 0 || uint32_t(px) >= area_w * 8 || uint32_t(py) >= area_h * 8) return false;
        const uint32_t cx = uint32_t(px) >> 3, cy = uint32_t(py) >> 3;
        const uint32_t ch =
            obj_canvas ? obj1d_char(cx, cy, area_w, area_h, param & 0xFF, (param >> 8) & 0xFF) : param * cy + cx;
        *addr = chars + ch * depth * 8 + (py & 7) * depth + (px & 7) * depth / 8;
        *nibble = depth == 4 ? (px & 1) : 0;
        return true;
    });
}

namespace {

// A font blit: run the game's function, then tag what it drew.
void blit_and_tag(Cpu& c, GuestFn orig, Layout layout, int bpp) {
    const BlitCall call{c.r[0], c.r[1], c.r[2], c.r[3], c.r[13]};
    orig(c);
    if (on()) tag_blit(call, layout, bpp);
}

}  // namespace

void hle_font_blit_tiled4(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Tiled4, 1); }
void hle_font_blit_linear4(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Linear4, 1); }
void hle_font_blit_tiled8(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Tiled8, 1); }
void hle_font_blit_linear8(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Linear8, 1); }
void hle_font2_blit_tiled4(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Tiled4, 2); }
void hle_font2_blit_linear4(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Linear4, 2); }
void hle_font2_blit_tiled8(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Tiled8, 2); }
void hle_font2_blit_linear8(Cpu& c, GuestFn orig) { blit_and_tag(c, orig, Layout::Linear8, 2); }

// MIi_CpuCopy16/32/Fast and MI_CpuCopy8: (src, dst, size).
void hle_tags_copy_sdk(Cpu& c, GuestFn orig) {
    const uint32_t src = c.r[0], dst = c.r[1], size = c.r[2];
    orig(c);
    text_tags_copy(dst, src, size);
}

// memcpy: (dst, src, size).
void hle_tags_copy_c(Cpu& c, GuestFn orig) {
    const uint32_t dst = c.r[0], src = c.r[1], size = c.r[2];
    orig(c);
    text_tags_copy(dst, src, size);
}

// MIi_CpuClear16/32/Fast: (value, dst, size).
void hle_tags_clear_sdk(Cpu& c, GuestFn orig) {
    const uint32_t dst = c.r[1], size = c.r[2];
    orig(c);
    text_tags_clear(dst, size);
}

// MI_CpuFill8 and memset: (dst, value, size).
void hle_tags_clear_c(Cpu& c, GuestFn orig) {
    const uint32_t dst = c.r[0], size = c.r[2];
    orig(c);
    text_tags_clear(dst, size);
}

void text_hd_names_load() { load_names(); }

void text_hd_names_own(bool own) {
    if (own && !g_own_font.load(std::memory_order_acquire)) {
        const int handle = text_hd_load("FONT12", {std::begin(kBoldFont), std::end(kBoldFont)}, {});
        if (handle < 0) return;
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        g_own_font.store(&g_fonts[size_t(handle)], std::memory_order_release);
    }
    if (g_names_own.exchange(own, std::memory_order_relaxed) != own) gpu3d_invalidate_textures();
}

void text_hd_names_read(uint32_t rom, uint32_t dst, uint32_t size) {
    HdFont* font = names_font();
    if (!font) return;
    load_names();
    text_tags_clear(dst, size);  // a name read before into the same place
    for (const PictureFile& file : g_picture_files) {
        if (rom >= file.rom + file.size || rom + size <= file.rom) continue;
        for (uint32_t at = rom - file.rom; at + kPictureBytes <= rom - file.rom + size; at += kPictureBytes) {
            const auto found = file.at.find(at);
            if (found == file.at.end()) continue;
            NamePicture& p = g_pictures[found->second];
            if (p.font != font) {
                g_old_pictures.emplace_back(p.hd.exchange(draw_small_name(p, font->info), std::memory_order_acq_rel));
                p.font = font;
            }
            if (!p.hd.load(std::memory_order_relaxed)) continue;  // the font lacks one of its letters
            const uint32_t dots = dst + (at - (rom - file.rom)) + kPictureDots;
            for (int y = 0; y < kPictureH; ++y) {
                for (int x = 0; x < kPictureW; ++x) {
                    if (p.value[size_t(y) * kPictureW + x] == kNotName) continue;
                    const uint32_t tile = uint32_t(y / 8 * (kPictureW / 8) + x / 8);
                    const uint32_t id = kPictureIds + 2 * found->second + uint32_t(x / kPictureHalf);
                    set_tag(dots + tile * 32 + uint32_t(y % 8 * 4 + x % 8 / 2), x % 2, make_tag(id, y, x % kPictureHalf));
                }
            }
        }
    }
}

uint32_t text_hd_names_font(int scale) {
    if (!g_names.load(std::memory_order_acquire) || !on()) return 0;
    const HdFont* font = names_font();
    if (!font) return 0;
    if (font == g_own_font.load(std::memory_order_relaxed)) return scale > 1 && title_font() ? kTitleFontId : 0;
    std::lock_guard<std::mutex> lock(g_fonts_mutex);
    for (size_t i = 0; i < g_fonts.size(); ++i) {
        if (&g_fonts[i] == font) return uint32_t(i + 1);
    }
    return 0;
}

bool text_hd_name_size(size_t size) {
    const Names* names = g_names.load(std::memory_order_acquire);
    return names && std::find(names->sizes.begin(), names->sizes.end(), size) != names->sizes.end();
}

uint64_t text_hd_name_key(const uint8_t* bytes, size_t size) {
    const Names* names = g_names.load(std::memory_order_acquire);
    if (!names) return 0;
    const uint64_t key = name_key(bytes, size);
    return names->by_key.count(key) ? key : 0;
}

bool text_hd_name_picture(uint64_t key, uint32_t font_id, const uint8_t* texels, int w, int h, int shift,
                          std::vector<uint8_t>& out) {
    const Names* names = g_names.load(std::memory_order_acquire);
    if (!names) return false;
    const auto name = names->by_key.find(key);
    const bool title = font_id == kTitleFontId;
    const HdFont* font = title ? title_font() : nullptr;
    if (!title) {
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        if (font_id > 0 && size_t(font_id - 1) < g_fonts.size()) font = &g_fonts[size_t(font_id - 1)];
    }
    if (!font) font = names_font();
    if (name == names->by_key.end() || !font || !font->ok || w <= 0 || h <= 0 || shift < 0 || shift > 4) return false;
    const stbtt_fontinfo& info = font->info;
    const std::u32string& text = name->second;

    // The game's picture: the box of its letters, the outline's color and width, the fill.
    auto alpha = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h ? texels[(size_t(y) * w + x) * 4 + 3] : 0; };
    auto color = [&](int x, int y) {
        const uint8_t* t = &texels[(size_t(y) * w + x) * 4];
        return Rgb5{t[0], t[1], t[2]}.packed();
    };
    int bx0 = w, by0 = h, bx1 = -1, by1 = -1;
    std::unordered_map<uint32_t, int> edge_colors;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!alpha(x, y)) continue;
            bx0 = std::min(bx0, x), bx1 = std::max(bx1, x), by0 = std::min(by0, y), by1 = std::max(by1, y);
            if (!alpha(x - 1, y) || !alpha(x + 1, y) || !alpha(x, y - 1) || !alpha(x, y + 1)) edge_colors[color(x, y)]++;
        }
    }
    if (bx1 < 0) return false;
    const uint32_t outline = most_frequent(edge_colors, 0);
    std::vector<int> runs;  // outline pixels met from the left edge of each row of ink
    std::vector<uint32_t> row_fill(size_t(h), 0);
    std::unordered_map<uint32_t, int> all_fill;
    for (int y = by0; y <= by1; ++y) {
        std::unordered_map<uint32_t, int> fill;
        for (int x = bx0; x <= bx1; ++x) {
            if (!alpha(x, y)) continue;
            if (!alpha(x - 1, y)) {
                int run = 0;
                while (alpha(x + run, y) && color(x + run, y) == outline) ++run;
                if (run && alpha(x + run, y)) runs.push_back(run);  // not a row of outline only
            }
            if (color(x, y) != outline) fill[color(x, y)]++, all_fill[color(x, y)]++;
        }
        row_fill[size_t(y)] = fill.empty() ? ~0u : most_frequent(fill, 0);
    }
    if (all_fill.empty()) return false;
    const uint32_t fill_default = most_frequent(all_fill, 0);
    std::sort(runs.begin(), runs.end());
    const int thickness = std::clamp(runs.empty() ? 1 : runs[runs.size() / 2], 1, 3);

    float ux0 = 0, ux1 = 0, uy0 = 0, uy1 = 0;
    const std::vector<float> pens = lay_name(info, text, ux0, ux1, uy0, uy1);
    if (pens.empty()) return false;

    // Fitted into the game's box less its outline, a little bolder than the font (the game's
    // letters are heavy, and so is our title font); squeezed when wider, in the middle when narrower.
    const int zoom = 1 << shift;
    const float bold = title ? 0.5f : 0.7f * float(zoom), radius = float(thickness * zoom);
    float left = float((bx0 + thickness) * zoom) + bold;
    const float right = float((bx1 + 1 - thickness) * zoom) - bold;
    const float top = float((by0 + thickness) * zoom) + bold, bottom = float((by1 + 1 - thickness) * zoom) - bold;
    if (right - left < 1 || bottom - top < 1) return false;
    const float sy = (bottom - top) / (uy1 - uy0);
    const float sx = std::min(sy, (right - left) / (ux1 - ux0));
    left += (right - left - sx * (ux1 - ux0)) / 2;
    const int W = w * zoom, H = h * zoom;
    std::vector<uint8_t> soft;
    const std::vector<uint8_t> inside = ink_name(info, text, pens, sx, sy, left - ux0 * sx, top + uy1 * sy, W, H, &soft);
    const std::vector<float> d = distance_out(inside, W, H);

    const Rgb5 edge = Rgb5::unpack(outline);
    out.assign(size_t(W) * H * 4, 0);
    for (int y = 0; y < H; ++y) {
        const int row = std::clamp(y / zoom, by0, by1);
        const uint32_t row_color = row_fill[size_t(row)] == ~0u ? fill_default : row_fill[size_t(row)];
        const Rgb5 face = Rgb5::unpack(row_color);
        for (int x = 0; x < W; ++x) {
            const float dist = d[size_t(y) * W + x];
            const float a_outline = std::clamp(bold + radius + 0.5f - dist, 0.0f, 1.0f);
            if (a_outline <= 0) continue;
            const float a_face = title ? float(soft[size_t(y) * W + x]) / 255.0f : std::clamp(bold + 0.5f - dist, 0.0f, 1.0f);
            uint8_t* px = &out[(size_t(y) * W + x) * 4];
            px[0] = uint8_t(std::lround(edge.r + (face.r - edge.r) * a_face));
            px[1] = uint8_t(std::lround(edge.g + (face.g - edge.g) * a_face));
            px[2] = uint8_t(std::lround(edge.b + (face.b - edge.b) * a_face));
            px[3] = uint8_t(std::lround(31 * a_outline));
        }
    }
    return true;
}

}  // namespace ntr
