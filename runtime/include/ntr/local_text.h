// A text that a game's or a mod's file gives in several languages (achievements.json, a mod's
// settings.json): one string for every language, or an object {"en": ..., "fr": ..., "pt-BR": ...}.
#pragma once

#include <string>
#include <vector>

#include <ntr/common.h>
#include <ntr/json.h>

namespace ntr {

struct LocalText {
    std::string en;                   // or the single string
    std::vector<std::string> others;  // by Language, empty where there is none

    // In the interface's language, else English, else whatever is set.
    const std::string& get() const {
        const size_t i = size_t(language());
        if (i < others.size() && !others[i].empty()) return others[i];
        if (!en.empty()) return en;
        for (const std::string& any : others) {
            if (!any.empty()) return any;
        }
        return en;
    }
};

// A language the file does not have is looked up in its catalogue by the English text: a community
// language has the achievements and the project's mod options there.
inline LocalText read_local_text(const Json& node) {
    LocalText text;
    if (node.is_string()) text.en = node.as_string();
    if (!node.is_object()) return text;
    text.en = node.get("en").as_string();
    for (const Language l : languages()) {
        std::string value = l == Language::English ? std::string() : node.get(language_code(l)).as_string();
        if (value.empty() && !text.en.empty()) {
            if (const char* tr = translate(l, text.en.c_str())) value = tr;
        }
        text.others.push_back(std::move(value));
    }
    return text;
}

}  // namespace ntr
