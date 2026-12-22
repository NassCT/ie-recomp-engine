// The interface's catalogues (runtime/src/ui_lang_<lang>.h and ui_languages.h, made by tools/ui_lang.py).
#pragma once

#include <span>

namespace ntr {

// One text: the English, as the code writes it in L("..."), and its translation.
struct UiText {
    const char* en;
    const char* tr;
};

struct UiLanguage {
    const char* code;  // the [ui] language value
    const char* name;  // in its own words
    std::span<const UiText> texts;  // sorted by the English text; empty for English
    const char* authors;  // a community language's translators; empty for the project's own
};

}  // namespace ntr
