// The interface language (launcher and pause menu): English, French, Italian, Japanese, Spanish or German.
//
// The code writes every text in English: L("English"). For another language, L looks the English
// text up in that language's catalogue (runtime/ui/lang/<lang>.tsv, turned into ui_lang_<lang>.h
// by tools/ui_lang.py, sorted bytewise) and falls back to English when it is missing. See
// docs/decisions/0003 in the project repository (ie-recomp-projet).
//
// No other dependency than the C++ library: tools/tests/test_ui_lang.py compiles this file
// alone with a small test program.
#include <atomic>
#include <cctype>
#include <cstring>
#include <iterator>
#include <span>

#include <ntr/common.h>

#include "ui_lang_de.h"
#include "ui_lang_es.h"
#include "ui_lang_fr.h"
#include "ui_lang_it.h"
#include "ui_lang_ja.h"

namespace ntr {

namespace {

std::atomic<Language> g_language{Language::English};

// The catalogue of a language; empty for English.
std::span<const UiText> catalogue(Language language) {
    switch (language) {
        case Language::French: return kUiFrench;
        case Language::Italian: return kUiItalian;
        case Language::Japanese: return kUiJapanese;
        case Language::Spanish: return kUiSpanish;
        case Language::German: return kUiGerman;
        default: return {};
    }
}

}  // namespace

void set_language(Language language) { g_language = language; }

Language language() { return g_language; }

const char* language_code(Language language) {
    switch (language) {
        case Language::French: return "fr";
        case Language::Italian: return "it";
        case Language::Japanese: return "ja";
        case Language::Spanish: return "es";
        case Language::German: return "de";
        default: return "en";
    }
}

const char* language_name(Language language) {
    switch (language) {
        case Language::French: return "Français";
        case Language::Italian: return "Italiano";
        case Language::Japanese: return "日本語";
        case Language::Spanish: return "Español";
        case Language::German: return "Deutsch";
        default: return "English";
    }
}

bool language_from_code(const std::string& code, Language& out) {
    if (code.size() < 2) return false;
    if (code.size() > 2 && code[2] != '-' && code[2] != '_' && code[2] != '.' && code[2] != '@') return false;
    const char a = char(std::tolower(static_cast<unsigned char>(code[0])));
    const char b = char(std::tolower(static_cast<unsigned char>(code[1])));
    for (Language l : {Language::English, Language::French, Language::Italian, Language::Japanese, Language::Spanish,
                       Language::German}) {
        const char* tag = language_code(l);
        if (a == tag[0] && b == tag[1]) {
            out = l;
            return true;
        }
    }
    return false;
}

const char* translate(Language language, const char* en) {
    // Binary search: each catalogue is sorted by its English text, compared as bytes (strcmp).
    const std::span<const UiText> table = catalogue(language);
    const UiText* lo = table.data();
    size_t count = table.size();
    while (count > 0) {
        size_t half = count / 2;
        int c = std::strcmp(lo[half].en, en);
        if (c == 0) return lo[half].tr;
        if (c < 0) {
            lo += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    return nullptr;
}

const char* translate_fr(const char* en) { return translate(Language::French, en); }

const char* L(const char* en) {
    const Language now = language();
    if (now == Language::English) return en;
    const char* tr = translate(now, en);
    return tr ? tr : en;
}

const char* english_of(const char* text) {
    for (const UiText& t : catalogue(language())) {
        if (t.tr == text || std::strcmp(t.tr, text) == 0) return t.en;
    }
    return text;
}

std::string ascii_fold(const std::string& text) {
    // Two-byte UTF-8 letters of Latin-1 (U+00C0..U+00FF), then the typographic marks French,
    // Spanish and German use; anything else outside ASCII becomes '?'.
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
        else if (ok && cp == 0xA1) out += '!';
        else if (ok && (cp == 0x152 || cp == 0x153)) out += cp == 0x152 ? "OE" : "oe";
        else if (ok && (cp == 0x2018 || cp == 0x2019)) out += '\'';
        else if (ok && (cp == 0x201C || cp == 0x201D || cp == 0x201E || cp == 0xAB || cp == 0xBB)) out += '"';
        else if (ok && (cp == 0x2013 || cp == 0x2014)) out += '-';
        else if (ok && cp == 0x2026) out += "...";
        else if (ok && (cp == 0xA0 || cp == 0x202F)) out += ' ';
        else out += '?';
        i += n;
    }
    return out;
}

}  // namespace ntr
