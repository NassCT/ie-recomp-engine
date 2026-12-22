// runtime/src/lang.cpp on its own: compiled and run by tools/tests/test_ui_lang.py.
// Prints one line per failed check and exits with 1 if any failed.
#include <cstdio>
#include <cstring>
#include <string>

#include <ntr/common.h>

#include "ui_languages.h"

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

    set_language(Language::Italian);
    expect(same(L("Resume"), "Riprendi"), "Italian from its catalogue");
    set_language(Language::Japanese);
    expect(same(L("Resume"), "再開"), "Japanese from its catalogue");
    expect(same(english_of(L("Resume")), "Resume"), "the English of a translated text");
    expect(same(L("not in the catalogue, ever"), "not in the catalogue, ever"), "English when missing (ja)");
    set_language(Language::Spanish);
    expect(same(L("Resume"), "Reanudar"), "Spanish from its catalogue");
    expect(same(L("Widescreen"), "Pantalla panorámica"), "Spanish widescreen term");
    expect(same(english_of(L("Resume")), "Resume"), "the English of a Spanish text");
    expect(same(L("not in the catalogue, ever"), "not in the catalogue, ever"), "English when missing (es)");
    set_language(Language::German);
    expect(same(L("Resume"), "Fortsetzen"), "German from its catalogue");
    expect(same(L("Widescreen"), "Breitbild"), "German widescreen term");
    expect(same(L("Pause menu"), "Pausenmenü"), "German pause menu term");
    expect(same(english_of(L("Resume")), "Resume"), "the English of a German text");
    expect(same(L("not in the catalogue, ever"), "not in the catalogue, ever"), "English when missing (de)");
    set_language(Language::French);

    // Every entry of each catalogue is found (the binary search and the sort agree).
    size_t found = 0, total = 0;
    for (const Language l : languages()) {
        for (const UiText& t : kUiLanguages[size_t(l)].texts) found += same(translate(l, t.en), t.tr), total++;
    }
    expect(found == total, "every catalogue entry is found");

    expect(same(language_code(Language::English), "en") && same(language_code(Language::French), "fr") &&
               same(language_code(Language::Italian), "it") && same(language_code(Language::Japanese), "ja") &&
               same(language_code(Language::Spanish), "es") && same(language_code(Language::German), "de"),
           "language codes");
    expect(same(language_name(Language::Spanish), "Español"), "Spanish language name");
    expect(same(language_name(Language::German), "Deutsch"), "German language name");
    Language parsed = Language::English;
    expect(language_from_code("it-IT", parsed) && parsed == Language::Italian, "it-IT is Italian");
    expect(language_from_code("IT", parsed) && parsed == Language::Italian, "IT is case-insensitive Italian");
    expect(language_from_code("es", parsed) && parsed == Language::Spanish, "es is Spanish");
    expect(language_from_code("ES", parsed) && parsed == Language::Spanish, "ES is case-insensitive Spanish");
    expect(language_from_code("es-ES", parsed) && parsed == Language::Spanish, "es-ES is Spanish");
    expect(language_from_code("es_ES.UTF-8", parsed) && parsed == Language::Spanish, "es_ES.UTF-8 is Spanish");
    expect(language_from_code("de", parsed) && parsed == Language::German, "de is German");
    expect(language_from_code("DE", parsed) && parsed == Language::German, "DE is case-insensitive German");
    expect(language_from_code("de-DE", parsed) && parsed == Language::German, "de-DE is German");
    expect(language_from_code("de_DE.UTF-8", parsed) && parsed == Language::German, "de_DE.UTF-8 is German");
    expect(language_from_code("ja", parsed) && parsed == Language::Japanese, "ja is Japanese");
    expect(language_from_code("JA", parsed) && parsed == Language::Japanese, "JA is case-insensitive Japanese");
    expect(language_from_code("ja_JP", parsed) && parsed == Language::Japanese, "ja_JP is Japanese");
    expect(language_from_code("FR", parsed) && parsed == Language::French, "FR is case-insensitive French");
    expect(language_from_code("fr-FR", parsed) && parsed == Language::French, "fr-FR is French");
    expect(language_from_code("eN", parsed) && parsed == Language::English, "eN is case-insensitive English");
    expect(language_from_code("En_US.UTF-8", parsed) && parsed == Language::English, "En_US.UTF-8 is English");
    expect(!language_from_code("xx", parsed) && !language_from_code("xx-YY", parsed), "a language with no file");

    // A community language: found by its code or by the language alone, in English where it lacks a text.
    for (const char* code : {"pt-BR", "pt-br", "pt_BR.UTF-8", "pt", "PT", "pt-PT"}) {
        parsed = Language::English;
        expect(language_from_code(code, parsed) && same(language_code(parsed), "pt-BR"), code);
    }
    expect(language_is_community(parsed) && !language_is_community(Language::German), "which ones are the community's");
    expect(same(language_name(parsed), "Português (Brasil)"), "a community language's name");
    set_language(parsed);
    expect(same(L("Resume"), "Continuar"), "Portuguese from its catalogue");
    expect(language_from_code("pl_PL", parsed), "Polish");
    expect(same(translate(parsed, "Resume"), "Wznów"), "Polish from its catalogue");
    expect(same(english_of(L("Quit")), "Quit"), "the English of a Portuguese text");
    expect(same(L("not in the catalogue, ever"), "not in the catalogue, ever"), "English when missing (pt-BR)");
    set_language(Language::French);
    expect(!language_from_code("english", parsed), "word without separator is rejected");
    expect(!language_from_code("french", parsed), "french without separator is rejected");
    expect(!language_from_code("itx", parsed), "3-letter code is rejected");
    expect(!language_from_code("f", parsed) && !language_from_code("", parsed), "short/empty codes rejected");

    expect(ascii_fold("Écran à côté, œuvre « ça » – fin…") == "Ecran a cote, oeuvre \" ca \" - fin...", "ascii_fold");
    expect(ascii_fold("¡Español! ¿Qué tal?") == "!Espanol! ?Que tal?", "ascii_fold Spanish");
    expect(ascii_fold("„Größe“ — Überprüfung!") == "\"Grose\" - Uberprufung!", "ascii_fold German");
    expect(ascii_fold("Conquista: configurações, não, você") == "Conquista: configuracoes, nao, voce", "ascii_fold Portuguese");
    expect(ascii_fold("Zażółć gęślą jaźń, ŁÓDŹ") == "Zazolc gesla jazn, LODZ", "ascii_fold Polish");
    expect(ascii_fold("Příliš žluťoučký kůň, İstanbul ığş Őű Œuvre") == "Prilis zlutoucky kun, Istanbul igs Ou OEuvre",
           "ascii_fold Czech, Turkish, Hungarian");
    expect(ascii_fold("plain ASCII") == "plain ASCII", "ascii_fold keeps ASCII");
    expect(ascii_fold("\xC3") == "?", "ascii_fold, cut sequence");
    expect(ascii_fold("日本") == "??", "ascii_fold, outside Latin-1");

    if (!g_failures) std::printf("ok: %zu catalogue entries\n", total);
    return g_failures ? 1 : 0;
}
