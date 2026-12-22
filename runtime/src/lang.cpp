// The interface language (launcher and pause menu): English, the project's other languages, or one of the
// community's. They are data: ui_languages.h, made by tools/ui_lang.py from the files of runtime/ui/lang/.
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

#include "ui_languages.h"

namespace ntr {

namespace {

std::atomic<Language> g_language{Language::English};

const UiLanguage& info(Language language) {
    const size_t i = size_t(language);
    return kUiLanguages[i < std::size(kUiLanguages) ? i : 0];
}

// "pt_BR.UTF-8" -> "pt-br".
std::string plain_code(const std::string& code) {
    std::string out;
    for (char c : code) {
        if (c == '.' || c == '@') break;
        out += c == '_' ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

}  // namespace

void set_language(Language language) { g_language = language; }

Language language() { return g_language; }

std::vector<Language> languages() {
    std::vector<Language> all;
    for (size_t i = 0; i < std::size(kUiLanguages); i++) all.push_back(Language(i));
    return all;
}

const char* language_code(Language language) { return info(language).code; }
const char* language_name(Language language) { return info(language).name; }
bool language_is_community(Language language) { return *info(language).authors != 0; }
const char* language_authors(Language language) { return info(language).authors; }

bool language_from_code(const std::string& code, Language& out) {
    // The same code first, then the same language of another country ("pt" or "pt-PT" for "pt-BR").
    const std::string wanted = plain_code(code);
    const std::string base = wanted.substr(0, wanted.find('-'));
    for (const bool exact : {true, false}) {
        for (const Language l : languages()) {
            const std::string known = plain_code(language_code(l));
            if (exact ? known == wanted : known.substr(0, known.find('-')) == base) {
                out = l;
                return true;
            }
        }
    }
    return false;
}

const char* translate(Language language, const char* en) {
    // Binary search: each catalogue is sorted by its English text, compared as bytes (strcmp).
    const std::span<const UiText> table = info(language).texts;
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
    for (const UiText& t : info(language()).texts) {
        if (t.tr == text || std::strcmp(t.tr, text) == 0) return t.en;
    }
    return text;
}

std::string ascii_fold(const std::string& text) {
    // Two-byte UTF-8 letters of Latin-1 (U+00C0..U+00FF) and Latin Extended-A (Polish, Czech, Turkish...),
    // then the usual typographic marks; anything else outside ASCII becomes '?'.
    static const char kLatin1[] =
        "AAAAAAACEEEEIIII"  // U+00C0 ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏ (Æ -> A)
        "DNOOOOOxOUUUUYTs"  // U+00D0 ÐÑÒÓÔÕÖ×ØÙÚÛÜÝÞß
        "aaaaaaaceeeeiiii"  // U+00E0
        "dnooooo/ouuuuyty"; // U+00F0
    static const char kLatinA[] =
        "AaAaAaCcCcCcCcDd"  // U+0100 ĀāĂăĄąĆćĈĉĊċČčĎď
        "DdEeEeEeEeEeGgGg"  // U+0110 ĐđĒēĔĕĖėĘęĚěĜĝĞğ
        "GgGgHhHhIiIiIiIi"  // U+0120 ĠġĢģĤĥĦħĨĩĪīĬĭĮį
        "IiIiJjKkkLlLlLlL"  // U+0130 İıĲĳĴĵĶķĸĹĺĻļĽľĿ
        "lLlNnNnNnnNnOoOo"  // U+0140 ŀŁłŃńŅņŇňŉŊŋŌōŎŏ
        "OoOoRrRrRrSsSsSs"  // U+0150 ŐőŒœŔŕŖŗŘřŚśŜŝŞş (Œ is OE below)
        "SsTtTtTtUuUuUuUu"  // U+0160 ŠšŢţŤťŦŧŨũŪūŬŭŮů
        "UuUuWwYyYZzZzZzs"; // U+0170 ŰűŲųŴŵŶŷŸŹźŻżŽžſ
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
        else if (ok && cp >= 0x100 && cp <= 0x17F) out += kLatinA[cp - 0x100];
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
