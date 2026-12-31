// The cartridge's NFTR fonts (tools/ntr/font.py has their layout), read into dots.
#include <ntr/game_font.h>

#include <algorithm>
#include <iterator>
#include <vector>

#include "game_files.h"
#include "game_text.h"
#include "native_game.h"

namespace ntr {

#if defined(NTR_NATIVE_SCREENS) && defined(NTR_CHARSET_HIGH)

namespace {

struct Bytes {
    const std::vector<uint8_t>& d;
    uint32_t u8(size_t at) const { return at < d.size() ? d[at] : 0; }
    uint32_t u16(size_t at) const { return u8(at) | u8(at + 1) << 8; }
    uint32_t u32(size_t at) const { return u16(at) | u16(at + 2) << 16; }
};

GameFont read(const std::vector<uint8_t>& file) {
    GameFont out;
    const Bytes d{file};
    if (file.size() < 0x40 || d.u32(0) != 0x4E465452u) return out;  // "RTFN"
    const size_t info = d.u16(0x0C) + 8;  // of the section FINF
    const size_t glyphs = d.u32(info + 8), widths = d.u32(info + 12), codes = d.u32(info + 16);
    const uint32_t cell_w = d.u8(glyphs), cell_h = d.u8(glyphs + 1), size = d.u16(glyphs + 2), depth = d.u8(glyphs + 6);
    if (!cell_w || cell_w > 16 || cell_h > 16 || !size || !depth || depth > 2) return out;
    const auto letter = [&](uint32_t glyph) {
        GameLetter l;
        const size_t bits = glyphs + 8 + size_t(glyph) * size;
        for (uint32_t y = 0; y < cell_h; y++) {
            for (uint32_t x = 0; x < cell_w; x++) {
                const uint32_t at = (y * cell_w + x) * depth, value = d.u8(bits + at / 8) >> (8 - depth - at % 8) & ((1u << depth) - 1);
                if (value) l.rows[y] |= uint16_t(1u << x);
            }
        }
        for (size_t block = widths, n = 0; block && n < 64; block = d.u32(block + 4), n++) {
            const uint32_t first = d.u16(block), last = d.u16(block + 2);
            if (glyph < first || glyph > last) continue;
            const size_t at = block + 8 + 3 * size_t(glyph - first);
            l.left = int8_t(d.u8(at)), l.width = int(d.u8(at + 1)), l.advance = int(d.u8(at + 2));
            break;
        }
        return l;
    };
    const auto add = [&](uint32_t code, uint32_t glyph) {
        if (glyph == 0xFFFF || size_t(glyphs + 8 + size_t(glyph + 1) * size) > file.size()) return;
        const uint8_t two[2] = {uint8_t(code >> 8), uint8_t(code)};
        const bool wide = code > 0xFF;
        char32_t c = 0;
        if (game_char(wide ? two : two + 1, wide ? 2 : 1, c) != (wide ? 2u : 1u) || !c) return;
        if (!wide || !out.letters.count(c)) out.letters[c] = letter(glyph);  // the one-byte letter before the full-width one
    };
    for (size_t block = codes, n = 0; block && n < 256; block = d.u32(block + 8), n++) {
        const uint32_t first = d.u16(block), last = d.u16(block + 2), kind = d.u16(block + 4);
        if (kind == 0) {
            for (uint32_t c = first; c <= last && c <= 0xFFFF; c++) add(c, d.u16(block + 12) + c - first);
        } else if (kind == 1) {
            for (uint32_t c = first; c <= last && c <= 0xFFFF; c++) add(c, d.u16(block + 12 + 2 * size_t(c - first)));
        } else {
            for (uint32_t i = 0; i < d.u16(block + 12); i++) add(d.u16(block + 14 + 4 * size_t(i)), d.u16(block + 16 + 4 * size_t(i)));
        }
    }
    const auto capital = out.letters.find(U'E');
    if (capital == out.letters.end()) return GameFont();
    const uint16_t* const rows = capital->second.rows;
    while (out.top < 15 && !rows[out.top]) out.top++;
    for (int y = 0; y < 16; y++)
        if (rows[y]) out.bottom = y + 1;
    return out;
}

std::unordered_set<char32_t> redrawn(const std::string& font) {
    std::unordered_set<char32_t> out;
    const NitroFile* const file = game_file_find("/data_iz/font/" + font + ".NFTR");
    if (!file || game_file_origin(file->id).empty()) return out;
    const GameFont game = read(game_file_original(*file)), now = read(game_file_read(file->id));
    int plain = 0, plain_changed = 0;
    for (const auto& [c, letter] : now.letters) {
        const auto before = game.letters.find(c);
        if (before == game.letters.end()) continue;
        const bool changed = !std::equal(std::begin(letter.rows), std::end(letter.rows), before->second.rows);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) plain++, plain_changed += changed;
        if (changed) out.insert(c);
    }
    if (plain_changed * 2 > plain) out.clear();
    for (const auto& [letter, shown] : shown_letters()) out.erase(shown);
    return out;
}

}  // namespace

const std::unordered_set<char32_t>& game_letters_redrawn(const std::string& font) {
    static std::unordered_map<std::string, std::unordered_set<char32_t>> known;
    const auto [at, added] = known.try_emplace(font);
    if (added) at->second = redrawn(font);
    return at->second;
}

const GameFont* game_font(GameFace face) {
    static const char* const kPaths[3] = {"/data_iz/font/FONT12.NFTR", "/data_iz/font/FONT12T.NFTR", "/data_iz/font/FONT8.NFTR"};
    static GameFont fonts[3];
    static bool known[3] = {};
    const size_t i = size_t(face);
    if (!known[i]) fonts[i] = read(native::native_file(kPaths[i])), known[i] = true;
    return fonts[i].letters.empty() ? nullptr : &fonts[i];
}

#else

const GameFont* game_font(GameFace) { return nullptr; }
const std::unordered_set<char32_t>& game_letters_redrawn(const std::string&) {
    static const std::unordered_set<char32_t> none;
    return none;
}

#endif

}  // namespace ntr
