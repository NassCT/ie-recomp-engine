// The interface language (launcher and pause menu): English or French.
//
// The code writes every text in English: L("English"). For French, L looks the English text up in a catalogue (runtime/ui/lang/fr.tsv, turned into
// ui_lang_fr.h by tools/ui_lang.py, sorted bytewise) and falls back to English when it is
// missing. See docs/decisions/0003 in the project repository (ie-recomp-projet).
//
// No other dependency than the C++ library: tools/tests/test_ui_lang.py compiles this file
// alone with a small test program.
#include <atomic>
#include <cstring>
#include <iterator>

#include <ntr/common.h>

#include "ui_lang_fr.h"

namespace ntr {

namespace {

std::atomic<Language> g_language{Language::English};

}  // namespace

void set_language(Language language) { g_language = language; }

Language language() { return g_language; }

const char* language_code(Language language) {
    switch (language) {
        case Language::French: return "fr";
        default: return "en";
    }
}

const char* translate_fr(const char* en) {
    // Binary search: kUiFrench is sorted by its English text, compared as bytes (strcmp).
    const UiText* lo = std::begin(kUiFrench);
    size_t count = std::size(kUiFrench);
    while (count > 0) {
        size_t half = count / 2;
        int c = std::strcmp(lo[half].en, en);
        if (c == 0) return lo[half].fr;
        if (c < 0) {
            lo += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    return nullptr;
}

const char* L(const char* en) {
    if (language() != Language::French) return en;
    const char* fr = translate_fr(en);
    return fr ? fr : en;
}

std::string ascii_fold(const std::string& text) {
    // Two-byte UTF-8 letters of Latin-1 (U+00C0..U+00FF), then the typographic marks French
    // uses; anything else outside ASCII becomes '?'.
    static const char kLatin1[] =
        "AAAAAAACEEEEIIII"  // U+00C0 ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏ (Æ -> A)
        "DNOOOOOxOUUUUYTs"  // U+00D0 ÐÑÒÓÔÕÖ×ØÙÚÛÜÝÞß
        "aaaaaaaceeeeiiii"  // U+00E0
        "dnooooo/ouuuuyty"; // U+00F0
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            out += char(c);
            i++;
            continue;
        }
        // Length of the UTF-8 sequence, and its code point when it is complete.
        size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        uint32_t cp = n == 1 ? 0 : c & (0x7F >> n);
        bool ok = n > 1 && i + n <= text.size();
        for (size_t k = 1; ok && k < n; k++) {
            unsigned char t = static_cast<unsigned char>(text[i + k]);
            ok = (t & 0xC0) == 0x80;
            cp = cp << 6 | (t & 0x3F);
        }
        if (!ok) n = 1;
        if (ok && cp >= 0xC0 && cp <= 0xFF) out += kLatin1[cp - 0xC0];
        else if (ok && (cp == 0x152 || cp == 0x153)) out += cp == 0x152 ? "OE" : "oe";
        else if (ok && (cp == 0x2018 || cp == 0x2019)) out += '\'';
        else if (ok && (cp == 0x201C || cp == 0x201D || cp == 0xAB || cp == 0xBB)) out += '"';
        else if (ok && (cp == 0x2013 || cp == 0x2014)) out += '-';
        else if (ok && cp == 0x2026) out += "...";
        else if (ok && (cp == 0xA0 || cp == 0x202F)) out += ' ';
        else out += '?';
        i += n;
    }
    return out;
}

}  // namespace ntr
