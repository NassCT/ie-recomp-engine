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
};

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
    HdFont* chosen = handle >= 0 && size_t(handle) < g_fonts.size() ? &g_fonts[size_t(handle)] : nullptr;
    HdFont* previous = g_font_for[slot].exchange(chosen, std::memory_order_acq_rel);
    if (previous == chosen || !chosen) return;
    // Letters already drawn (possibly on screen now) get their HD version in the new font.
    for (uint32_t id = 1; id < kGlyphSlots; ++id) {
        const TextGlyph& g = g_drawn[id];
        if (int(g.font) == slot && g.cglp) prepare(g, g.cglp);
    }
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

}  // namespace ntr
