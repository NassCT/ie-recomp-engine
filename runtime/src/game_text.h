// One character of a text of the game (IE1 and IE2, European cartridges) as Unicode: ASCII, the game's own
// one-byte letters (NTR_CHARSET_HIGH, game_<game>.h) and the Shift-JIS full-width forms some names use.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "game.h"

#ifdef NTR_CHARSET_HIGH
namespace ntr {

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
        out = 0;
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
