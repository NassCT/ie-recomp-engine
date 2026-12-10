// runtime/src/lang.cpp on its own: compiled and run by tools/tests/test_ui_lang.py.
// Prints one line per failed check and exits with 1 if any failed.
#include <cstdio>
#include <cstring>
#include <string>

#include <ntr/common.h>

#include "ui_lang_fr.h"

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

bool same(const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; }

}  // namespace

int main() {
    using namespace ntr;
    expect(language() == Language::English, "English by default");
    expect(same(L("Resume"), "Resume"), "English");
    set_language(Language::French);
    expect(same(L("Resume"), "Reprendre"), "French from the catalogue");
    expect(same(L("not in the catalogue, ever"), "not in the catalogue, ever"), "English when missing");
    expect(translate_fr("") == nullptr || translate_fr("")[0] == '\0', "the empty text");

    // Every entry of the catalogue is found (the binary search and the sort agree).
    size_t found = 0, total = sizeof kUiFrench / sizeof kUiFrench[0];
    for (const UiText& t : kUiFrench) found += same(translate_fr(t.en), t.fr);
    expect(found == total, "every catalogue entry is found");

    expect(same(language_code(Language::English), "en") && same(language_code(Language::French), "fr"),
           "language codes");

    expect(ascii_fold("Écran à côté, œuvre « ça » – fin…") == "Ecran a cote, oeuvre \" ca \" - fin...", "ascii_fold");
    expect(ascii_fold("plain ASCII") == "plain ASCII", "ascii_fold keeps ASCII");
    expect(ascii_fold("\xC3") == "?", "ascii_fold, cut sequence");
    expect(ascii_fold("日本") == "??", "ascii_fold, outside Latin-1");

    if (!g_failures) std::printf("ok: %zu catalogue entries\n", total);
    return g_failures ? 1 : 0;
}
