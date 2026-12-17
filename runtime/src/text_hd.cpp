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
#include <ntr/package.h>

#include "game.h"
#include "runtime.h"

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
bool g_have_tags = false;  // any page allocated yet

void prepare(const TextGlyph& g, uint32_t cglp);  // builds the HD letter, see below

// Next drawn-letter id, wrapping around and skipping 0.
uint32_t take_glyph_id() {
    const uint32_t id = g_next_id;
    g_next_id = g_next_id + 1 < kGlyphSlots ? g_next_id + 1 : 1;
    return id;
}

uint32_t make_tag(uint32_t id, int row, int column) { return id << 16 | uint32_t(row) << 8 | uint32_t(column); }

// Position of a guest address in the tag space, or -1 outside main RAM and VRAM.
int64_t tag_index(uint32_t addr) {
    const uint8_t* host = g_write_pages[addr >> 12];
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

uint32_t* tag_slot(uint32_t* page, int64_t index) { return page + (index % kPageBytes) * 2; }

void set_tag(uint32_t addr, int nibble, uint32_t tag) {
    const int64_t index = tag_index(addr);
    if (index < 0) return;
    tag_slot(tag_page(uint32_t(index), true), index)[nibble] = tag;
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

struct HdFont {
    std::vector<uint8_t> ttf;
    stbtt_fontinfo info{};
    bool ok = false;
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

// Builds the HD version of a letter just drawn, once per glyph. Runs on the CPU thread; the
// 2D and 3D engines only read the result.
void prepare(const TextGlyph& g, uint32_t cglp) {
    const int slot = int(g.font);
    if (slot <= 0 || slot >= kFontSlots) return;
    HdFont* font = g_font_for[slot].load(std::memory_order_acquire);
    if (!font) return;
    HdFont& f = *font;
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
// palette, then its size), loaded into a texture as it is. The pictures are matched by their
// bytes, and each is drawn again from the technique's name (command.STR) with the HD font of
// FONT12, fitted to the box of the game's letters with the game's colors: a fill (one color per
// row, for the pictures in gradient) inside an outline of the picture's width.

constexpr uint64_t kNameFnvBasis = 0xCBF29CE484222325ull, kNameFnvPrime = 0x100000001B3ull;
std::unordered_map<uint64_t, std::u32string> g_names;  // by name_key; read-only once loaded
std::vector<size_t> g_name_sizes;                       // the sizes of their texels, in bytes

uint64_t name_key(const uint8_t* bytes, size_t size) {
    uint64_t hash = kNameFnvBasis;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * kNameFnvPrime;
    hash = (hash ^ size) * kNameFnvPrime;
    return hash ? hash : 1;
}

#if defined(NTR_CHARSET_HIGH) && defined(NTR_TECHNIQUE_NAMES)
// A file of the cartridge as the game reads it (mods included: the FAT is the patched one).
std::vector<uint8_t> game_file(const NitroFile& f) {
    const uint32_t fat = rom_read32(0x48) + uint32_t(f.id) * 8;
    const uint32_t start = rom_read32(fat), end = rom_read32(fat + 4);
    std::vector<uint8_t> out;
    if (end <= start || end - start > (64u << 20)) return out;
    out.resize(end - start);
    rom_read(start, out.data(), uint32_t(out.size()));
    return out;
}

// One character of a name in the game's encoding at `at`: its length in bytes (0 at the end or
// on a character this does not know: the name is then left as the game's picture).
size_t name_char(const uint8_t* at, size_t left, char32_t& out) {
    static const char* const kHigh[] = {NTR_CHARSET_HIGH};
    const uint8_t b = at[0];
    if (b >= 0x20 && b < 0x7F) {
        out = b;
        return 1;
    }
    if (b >= 0xA1 && b <= 0xDF) {  // the game's own letters, in UTF-8
        const auto* u = reinterpret_cast<const uint8_t*>(kHigh[b - 0xA1]);
        if (u[0] < 0x80) out = u[0];
        else if ((u[0] & 0xE0) == 0xC0) out = char32_t(u[0] & 0x1F) << 6 | (u[1] & 0x3F);
        else out = char32_t(u[0] & 0x0F) << 12 | char32_t(u[1] & 0x3F) << 6 | (u[2] & 0x3F);
        return out == '?' ? 0 : 1;
    }
    if (left < 2) return 0;
    // Shift-JIS full-width forms of ASCII (fan translations write some names with them), and °.
    const uint16_t sj = uint16_t(b << 8 | at[1]);
    static constexpr struct { uint16_t code; char32_t ascii; } kPunctuation[] = {
        {0x8140, ' '}, {0x8143, ','}, {0x8144, '.'}, {0x8146, ':'}, {0x8147, ';'}, {0x8148, '?'}, {0x8149, '!'},
        {0x815E, '/'}, {0x8166, '\''}, {0x8168, '"'}, {0x8169, '('}, {0x816A, ')'}, {0x817B, '+'}, {0x817C, '-'},
        {0x8181, '='}, {0x818B, U'\u00B0'}, {0x8195, '&'}, {0x8196, '*'}};  // and the degree sign of n°
    if (sj >= 0x824F && sj <= 0x8258) out = char32_t('0' + sj - 0x824F);
    else if (sj >= 0x8260 && sj <= 0x8279) out = char32_t('A' + sj - 0x8260);
    else if (sj >= 0x8281 && sj <= 0x829A) out = char32_t('a' + sj - 0x8281);
    else {
        out = 0;
        for (const auto& p : kPunctuation) {
            if (p.code == sj) out = p.ascii;
        }
        if (!out) return 0;
    }
    return 2;
}

// Name `index` of a .STR table (32-byte grid, at most 128 bytes read, like the game).
std::u32string str_name(const std::vector<uint8_t>& table, size_t index) {
    std::u32string out;
    const size_t start = index * 32;
    if (start >= table.size()) return out;
    const size_t end = std::min(table.size(), start + 128);
    for (size_t at = start; at < end && table[at];) {
        char32_t c;
        const size_t used = name_char(&table[at], end - at, c);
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
        if (page) std::memset(tag_slot(page, to), 0, chunk * 2 * sizeof(uint32_t));
        dst += chunk;
        size -= chunk;
    }
}

int text_hd_value(uint32_t tag, float fx, float fy) {
    const TextGlyph* g = text_glyph(tag);
    if (!g || !on()) return -1;
    const int slot = int(g->font);
    if (slot <= 0 || slot >= kFontSlots) return -1;
    const HdFont* font = g_font_for[slot].load(std::memory_order_acquire);
    const HdGlyph* hd = font ? font->glyphs[g->index].load(std::memory_order_acquire) : nullptr;
    if (!hd) return -1;
    const int x = int((float(tag & 0x3F) + fx) * kSuper);
    const int y = int((float((tag >> 8) & 0xFF) + fy) * kSuper);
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

void text_hd_use(const std::string& font, int handle) {
    const int slot = font_slot(font);
    if (slot == 0) return;
    HdFont* chosen = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        if (handle >= 0 && size_t(handle) < g_fonts.size()) chosen = &g_fonts[size_t(handle)];
    }
    HdFont* previous = g_font_for[slot].exchange(chosen, std::memory_order_acq_rel);
    if (previous == chosen) return;
    gpu3d_invalidate_textures();
    if (!chosen) return;
    // Letters already drawn (possibly on screen now) get their HD version in the new font.
    for (uint32_t id = 1; id < kGlyphSlots; ++id) {
        const TextGlyph& g = g_drawn[id];
        if (int(g.font) == slot && g.cglp) prepare(g, g.cglp);
    }
}

bool text_hd_drawing() {
    if (!on()) return false;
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

void text_hd_names_load() {
#if defined(NTR_CHARSET_HIGH) && defined(NTR_TECHNIQUE_NAMES)  // the games whose files this knows
    if (g_fonts.empty() || !on()) return;  // no HD font in the mods in use
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    std::unordered_map<uint32_t, uint32_t> technique_of;  // CRC-32 of "mbv_c<n>.pac_" -> n
    for (uint32_t n = 0; n < 1000; ++n) {
        char entry[24];
        std::snprintf(entry, sizeof entry, "mbv_c%03u.pac_", n);
        technique_of[crc32(reinterpret_cast<const uint8_t*>(entry), std::strlen(entry))] = n;
    }
    const std::vector<NitroFile> files = nitro_files(rom_image());
    auto find = [&](const std::string& path) -> const NitroFile* {
        for (const NitroFile& f : files) {
            if (f.path == path) return &f;
        }
        return nullptr;
    };
    const std::string prefix = "data_iz/pic3d/script/", suffix = "/mbv_c.pkh";
    size_t found = 0, kept = 0;
    std::vector<uint8_t> pac;
    for (const NitroFile& index_file : files) {
        const std::string& path = index_file.path;
        if (path.size() <= prefix.size() + suffix.size() || path.compare(0, prefix.size(), prefix) != 0 ||
            path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        const std::string language = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
        const NitroFile* body_file = find(prefix + language + "/mbv_c.pkb");
        const NitroFile* commands_file = find("data_iz/logic/" + language + "/command.dat");
        const NitroFile* names_file = find("data_iz/logic/" + language + "/command.STR");
        if (!body_file || !commands_file || !names_file) continue;
        const std::vector<uint8_t> pkh = game_file(index_file), pkb = game_file(*body_file);
        const std::vector<uint8_t> commands = game_file(*commands_file), strings = game_file(*names_file);
        constexpr size_t kCommandSize = 28, kNameIndex = 0x14;
        for (size_t at = 0; at + 16 <= pkh.size(); at += 16) {
            const auto technique = technique_of.find(load32(&pkh[at]));
            if (technique == technique_of.end()) continue;
            const size_t record = size_t(technique->second) * kCommandSize;
            if (record + kCommandSize > commands.size()) continue;
            if (!lz10_decompress(pkb, load32(&pkh[at + 4]), load32(&pkh[at + 8]), pac) || pac.size() < 0x20 ||
                load32(&pac[0]) < 1) {
                continue;
            }
            const uint32_t offset = load32(&pac[4]), size = load32(&pac[8]);
            if (offset > pac.size() || size > pac.size() - offset || size == 0) continue;
            ++found;
            std::u32string name = str_name(strings, commands[record + kNameIndex] | commands[record + kNameIndex + 1] << 8);
            if (name.empty()) continue;
            g_names[name_key(&pac[offset], size)] = std::move(name);
            if (std::find(g_name_sizes.begin(), g_name_sizes.end(), size) == g_name_sizes.end()) g_name_sizes.push_back(size);
            ++kept;
        }
    }
    if (found) NTR_LOG("[hd] technique names: %zu pictures, %zu drawn again in HD\n", found, kept);
#endif
}

uint32_t text_hd_names_font() {
    if (g_names.empty() || !on()) return 0;
    const HdFont* font = g_font_for[int(TextFont::Font12)].load(std::memory_order_acquire);
    if (!font) return 0;
    std::lock_guard<std::mutex> lock(g_fonts_mutex);
    for (size_t i = 0; i < g_fonts.size(); ++i) {
        if (&g_fonts[i] == font) return uint32_t(i + 1);
    }
    return 0;
}

bool text_hd_name_size(size_t size) {
    return std::find(g_name_sizes.begin(), g_name_sizes.end(), size) != g_name_sizes.end();
}

uint64_t text_hd_name_key(const uint8_t* bytes, size_t size) {
    if (g_names.empty()) return 0;
    const uint64_t key = name_key(bytes, size);
    return g_names.count(key) ? key : 0;
}

bool text_hd_name_picture(uint64_t key, uint32_t font_id, const uint8_t* texels, int w, int h, int shift,
                          std::vector<uint8_t>& out) {
    const auto name = g_names.find(key);
    const HdFont* font = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_fonts_mutex);
        if (font_id > 0 && size_t(font_id - 1) < g_fonts.size()) font = &g_fonts[size_t(font_id - 1)];
    }
    if (!font) font = g_font_for[int(TextFont::Font12)].load(std::memory_order_acquire);
    if (name == g_names.end() || !font || !font->ok || w <= 0 || h <= 0 || shift < 0 || shift > 4) return false;
    const stbtt_fontinfo& info = font->info;
    const std::u32string& text = name->second;
    for (char32_t c : text) {
        if (c != ' ' && !stbtt_FindGlyphIndex(&info, int(c))) return false;
    }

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

    // The name laid out in font units (y up): its ink box.
    float ux0 = 1e9f, ux1 = -1e9f, uy0 = 1e9f, uy1 = -1e9f, pen = 0;
    std::vector<float> pens;
    for (size_t i = 0; i < text.size(); ++i) {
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
    if (ux1 <= ux0 || uy1 <= uy0) return false;

    // Fitted into the game's box less its outline, a little bolder than the font (the game's
    // letters are heavy); squeezed when wider, left-aligned like the game's when narrower.
    const int zoom = 1 << shift;
    const float bold = 0.7f * float(zoom), radius = float(thickness * zoom);
    const float left = float((bx0 + thickness) * zoom) + bold, right = float((bx1 + 1 - thickness) * zoom) - bold;
    const float top = float((by0 + thickness) * zoom) + bold, bottom = float((by1 + 1 - thickness) * zoom) - bold;
    if (right - left < 1 || bottom - top < 1) return false;
    const float sy = (bottom - top) / (uy1 - uy0);
    const float sx = std::min(sy, (right - left) / (ux1 - ux0));
    const int W = w * zoom, H = h * zoom;
    std::vector<uint8_t> ink(size_t(W) * H, 0);
    std::vector<uint8_t> glyph;
    const float baseline = top + uy1 * sy;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ' ') continue;
        const float gx = left + (pens[i] - ux0) * sx;
        const float fx = gx - std::floor(gx), fy = baseline - std::floor(baseline);
        int x0, y0, x1, y1;
        stbtt_GetCodepointBitmapBoxSubpixel(&info, int(text[i]), sx, sy, fx, fy, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0) continue;
        glyph.assign(size_t(gw) * gh, 0);
        stbtt_MakeCodepointBitmapSubpixel(&info, glyph.data(), gw, gh, gw, sx, sy, fx, fy, int(text[i]));
        const int ox = int(std::floor(gx)) + x0, oy = int(std::floor(baseline)) + y0;
        for (int y = 0; y < gh; ++y) {
            if (oy + y < 0 || oy + y >= H) continue;
            for (int x = 0; x < gw; ++x) {
                if (ox + x < 0 || ox + x >= W) continue;
                uint8_t& v = ink[size_t(oy + y) * W + ox + x];
                v = std::max(v, glyph[size_t(y) * gw + x]);
            }
        }
    }
    std::vector<uint8_t> inside(ink.size());
    for (size_t i = 0; i < ink.size(); ++i) inside[i] = ink[i] >= 128;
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
            const float a_face = std::clamp(bold + 0.5f - dist, 0.0f, 1.0f);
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
