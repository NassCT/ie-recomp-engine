// One character of a text of the game (IE1 and IE2, European cartridges) as Unicode: ASCII, the game's own
// one-byte letters (NTR_CHARSET_HIGH, game_<game>.h) and the Shift-JIS full-width forms some names use.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <string>

#include "game.h"

#ifdef NTR_CHARSET_HIGH
namespace ntr {

// A letter a translation adds to the game's fonts (tools/ntr/letters.py, the same codes), or 0.
inline char32_t added_letter(uint16_t code) {
    static constexpr char32_t kAfter[] = U"\u00DF\u1E9E\u0218\u0219\u021A\u021B\u00C5\u00E5\u00DE\u00FE\u00AB\u00BB";
    const uint32_t row = (code >> 8) - 0x85u, place = (code & 0xFF) - 0x80u;
    if (row > 1 || place >= 125) return 0;
    const uint32_t i = row * 125 + place;
    return i < 0x80 ? char32_t(0x100 + i) : i - 0x80 < std::size(kAfter) - 1 ? kAfter[i - 0x80] : 0;
}

// The character at `at`: its length in bytes, 0 at the end or on a character this does not know.
inline size_t game_char(const uint8_t* at, size_t left, char32_t& out) {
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
        out = added_letter(sj);
        for (const auto& p : kPunctuation) {
            if (p.code == sj) out = p.ascii;
        }
        if (!out) return 0;
    }
    return 2;
}

// A text of at most `size` bytes, up to its 0, in UTF-8; line breaks become spaces, an unknown character is left out.
inline std::string game_text(const uint8_t* at, size_t size) {
    std::string out;
    for (size_t i = 0; i < size && at[i];) {
        char32_t c = 0;
        size_t used = 1;
        if (at[i] == '\n') c = ' ';
        else if (const size_t n = game_char(at + i, size - i, c)) used = n;
        else if (at[i] >= 0x81 && (at[i] <= 0x9F || at[i] >= 0xE0)) used = 2;
        i += used;
        if (!c) continue;
        if (c < 0x80) out += char(c);
        else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
        else out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace ntr
#endif

namespace ntr {

// A text in UTF-8 in the game's one-byte letters, line breaks kept; nothing when the cartridge has no letter for one
// of its characters (a Japanese cartridge takes ASCII only).
inline std::optional<std::string> game_text_encode(const std::string& utf8) {
#ifdef NTR_CHARSET_HIGH
    static const char* const kHigh[] = {NTR_CHARSET_HIGH};
#endif
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        const uint8_t b = uint8_t(utf8[i]);
        if (b == '\n' || (b >= 0x20 && b < 0x7F)) {
            out += char(b);
            ++i;
            continue;
        }
        const size_t length = (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : 0;
        if (!length || i + length > utf8.size()) return std::nullopt;
        const std::string letter = utf8.substr(i, length);
        i += length;
        if (letter == "\u2019") {  // the typographic apostrophe
            out += '\'';
            continue;
        }
        size_t code = 0;
#ifdef NTR_CHARSET_HIGH
        for (size_t k = 0; k < sizeof kHigh / sizeof *kHigh && !code; ++k) {
            if (letter == kHigh[k]) code = 0xA1 + k;
        }
#endif
        if (!code) return std::nullopt;
        out += char(code);
    }
    return out;
}

}  // namespace ntr
