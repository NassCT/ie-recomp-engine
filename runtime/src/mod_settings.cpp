// Mod options: reading a mod's settings.json and storing the player's choices in the
// settings file (see ntr/mod_settings.h for the format).
#include <cctype>

#include <ntr/json.h>
#include <ntr/mod_settings.h>

namespace ntr {

namespace {

// A label or hint: one string for every language, or an object with "en", "fr", "it", "ja", "es" and "de".
ModText read_text(const Json& node) {
    ModText text;
    if (node.is_object()) {
        text.en = node.get("en").as_string();
        text.fr = node.get("fr").as_string();
        text.it = node.get("it").as_string();
        text.ja = node.get("ja").as_string();
        text.es = node.get("es").as_string();
        text.de = node.get("de").as_string();
    } else if (node.is_string()) {
        const std::string& same = node.as_string();
        text.en = text.fr = text.it = text.ja = text.es = text.de = same;
    }
    return text;
}

// The key of an option in [mod_settings]: "<mod id> / <option id>" (formerly "<mod name> / <option id>").
std::string settings_key(const std::string& mod, const std::string& option) {
    std::string key = mod;
    key += " / ";
    key += option;
    return key;
}

std::string lower(std::string text) {
    for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string trim(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

// The former names of a mod that are not its id (keys ignore case, as in Config).
std::vector<std::string> other_names(const ModKey& mod) {
    std::vector<std::string> names;
    for (const std::string& name : mod.former) {
        if (!name.empty() && lower(name) != lower(mod.id)) names.push_back(name);
    }
    return names;
}

// Option ids end up in an INI key, so they may not hold characters with a meaning there.
bool usable_option_id(const std::string& id) { return !id.empty() && id.find_first_of("/=[]\r\n") == std::string::npos; }
bool usable_choice_id(const std::string& id) { return !id.empty() && id.find_first_of("\r\n") == std::string::npos; }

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
    case Language::Spanish:
        preferred = &es;
        break;
    case Language::German:
        preferred = &de;
        break;
    default:
        break;
    }
    if (!preferred->empty()) return *preferred;
    if (!en.empty()) return en;
    for (const std::string* any : {&fr, &it, &ja, &es, &de}) {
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
            if (!usable_choice_id(choice.id)) {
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

ModKey mod_key(const std::string& folder, const std::string& name, const std::string& former_names) {
    ModKey key;
    key.id = folder;
    const std::string zip = ".zip";
    if (key.id.size() > zip.size() && lower(key.id.substr(key.id.size() - zip.size())) == zip)
        key.id.resize(key.id.size() - zip.size());
    if (!trim(name).empty()) key.former.push_back(trim(name));
    for (size_t start = 0; start <= former_names.size();) {
        size_t end = former_names.find('|', start);
        if (end == std::string::npos) end = former_names.size();
        const std::string one = trim(former_names.substr(start, end - start));
        if (!one.empty()) key.former.push_back(one);
        start = end + 1;
    }
    return key;
}

std::string mod_setting_get(const Config& config, const ModKey& mod, const ModSetting& setting) {
    auto known = [&](const std::string& stored) {
        for (const ModSetting::Choice& choice : setting.choices) {
            if (choice.id == stored) return true;
        }
        return false;
    };
    const std::string stored = config.get(kModSettingsSection, settings_key(mod.id, setting.id));
    if (known(stored)) return stored;
    // Not stored under the id yet: a choice made before, under a name of the mod.
    if (stored.empty()) {
        for (const std::string& name : other_names(mod)) {
            const std::string old = config.get(kModSettingsSection, settings_key(name, setting.id));
            if (known(old)) return old;
        }
    }
    return setting.fallback;
}

void mod_setting_set(Config& config, const ModKey& mod, const std::string& id, const std::string& choice) {
    config.set(kModSettingsSection, settings_key(mod.id, id), choice);
    for (const std::string& name : other_names(mod)) {
        if (config.find(kModSettingsSection, settings_key(name, id)))
            config.set(kModSettingsSection, settings_key(name, id), "");  // not written by config_save
    }
}

bool mod_settings_migrate(Config& config, const ModKey& mod, const std::vector<ModSetting>& settings) {
    bool changed = false;
    for (const ModSetting& setting : settings) {
        const std::string key = settings_key(mod.id, setting.id);
        std::string moved;
        for (const std::string& name : other_names(mod)) {
            const Config::Entry* old = config.find(kModSettingsSection, settings_key(name, setting.id));
            if (!old || old->value.empty()) continue;
            if (moved.empty()) moved = old->value;  // the current name first, then the older ones
            config.set(kModSettingsSection, settings_key(name, setting.id), "");
            changed = true;
        }
        if (!moved.empty() && config.get(kModSettingsSection, key).empty()) config.set(kModSettingsSection, key, moved);
    }
    return changed;
}

}  // namespace ntr
