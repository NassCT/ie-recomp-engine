// Mod options: reading a mod's settings.json and storing the player's choices in the
// settings file (see ntr/mod_settings.h for the format).
#include <ntr/json.h>
#include <ntr/mod_settings.h>

namespace ntr {

namespace {

// A label or hint: one string for every language, or an object with "en", "fr", "it" and "ja".
ModText read_text(const Json& node) {
    ModText text;
    if (node.is_object()) {
        text.en = node.get("en").as_string();
        text.fr = node.get("fr").as_string();
        text.it = node.get("it").as_string();
        text.ja = node.get("ja").as_string();
    } else if (node.is_string()) {
        const std::string& same = node.as_string();
        text.en = text.fr = text.it = text.ja = same;
    }
    return text;
}

// The key of an option in [mod_settings]: "<mod name> / <option id>".
std::string settings_key(const std::string& mod, const std::string& option) {
    std::string key = mod;
    key += " / ";
    key += option;
    return key;
}

// Option ids end up in an INI key, so they may not hold characters with a meaning there.
bool usable_option_id(const std::string& id) { return !id.empty() && id.find_first_of("/=[]\n") == std::string::npos; }

}  // namespace

const std::string& ModText::get() const {
    // Preference order: the interface language, English, then any translation present.
    const std::string* preferred = &en;
    switch (language()) {
    case Language::French:
        preferred = &fr;
        break;
    case Language::Italian:
        preferred = &it;
        break;
    case Language::Japanese:
        preferred = &ja;
        break;
    default:
        break;
    }
    if (!preferred->empty()) return *preferred;
    if (!en.empty()) return en;
    for (const std::string* any : {&fr, &it, &ja}) {
        if (!any->empty()) return *any;
    }
    return fr;
}

bool mod_settings_parse(const std::string& text, std::vector<ModSetting>& out, std::string& error) {
    out.clear();
    Json root;
    if (!json_parse(text, root, error)) return false;
    for (const Json& node : root.get("settings").items()) {
        ModSetting setting;
        setting.id = node.get("id").as_string();
        setting.label = read_text(node.get("label"));
        setting.hint = read_text(node.get("hint"));
        for (const Json& option : node.get("options").items()) {
            ModSetting::Choice choice;
            choice.id = option.get("id").as_string();
            choice.label = read_text(option.get("label"));
            setting.choices.push_back(std::move(choice));
        }
        setting.fallback = node.get("default").as_string();

        if (!usable_option_id(setting.id) || setting.choices.empty()) {
            error = L("an option without an id or choices");
            return false;
        }
        bool default_listed = false;
        for (const ModSetting::Choice& choice : setting.choices) {
            if (choice.id.empty()) {
                error = setting.id + L(": a choice without an id");
                return false;
            }
            if (choice.id == setting.fallback) default_listed = true;
        }
        // A missing or unknown default falls back to the first choice.
        if (!default_listed) setting.fallback = setting.choices.front().id;
        out.push_back(std::move(setting));
    }
    return true;
}

std::string mod_setting_get(const Config& config, const std::string& mod, const ModSetting& setting) {
    const std::string stored = config.get(kModSettingsSection, settings_key(mod, setting.id));
    for (const ModSetting::Choice& choice : setting.choices) {
        if (choice.id == stored) return stored;
    }
    return setting.fallback;
}

void mod_setting_set(Config& config, const std::string& mod, const std::string& id, const std::string& choice) {
    config.set(kModSettingsSection, settings_key(mod, id), choice);
}

}  // namespace ntr
