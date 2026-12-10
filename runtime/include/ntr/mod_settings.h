// Options that a mod exposes to the player. They are declared in settings.json at the mod's
// root, beside mod.ini (docs/modding/MODS.md, "Mod options"), and appear on the Mods page of
// the settings, both in the launcher and in the pause menu. The player's picks are stored in
// <stem>.ini (ie2.ini) under [mod_settings], one key per mod and option,
// "<mod name from mod.ini> / <option id> = <choice id>", so they survive mod updates.
//
//   {"settings": [{"id": "hd_font", "label": {"en": "Text font", "fr": "Police du texte"},
//                  "hint": {...}, "default": "default",
//                  "options": [{"id": "default", "label": {...}}, {"id": "atkinson", "label": "Atkinson"}]}]}
//
// Labels and hints are either a single string used for every language or an object
// {"en": ..., "fr": ...}. The meaning of each option is up to the port; for
// instance "hd_font" selects the HD text font (hd/fonts.json, where "default" is the game's).
#pragma once

#include <string>
#include <vector>

#include <ntr/common.h>

namespace ntr {

struct ModText {
    std::string en, fr, it, ja;
    const std::string& get() const;  // current language (ntr::language()), else English, else whatever is set
};

struct ModSetting {
    struct Choice {
        std::string id;
        ModText label;
    };
    std::string id;
    ModText label, hint;
    std::vector<Choice> choices;
    std::string fallback;  // the JSON's "default": used until the player picks something
};

struct ModSettings {
    std::string name;     // [mod] name in mod.ini, which is also the key prefix in <stem>.ini
    std::string version;  // displayed on the page
    std::string description;  // [mod] description in mod.ini
    bool enabled = true;  // listed in [mods] enabled (the launcher shows disabled mods too)
    std::vector<ModSetting> settings;
};

constexpr const char* kModSettingsFile = "settings.json";
constexpr const char* kModSettingsSection = "mod_settings";

// Parses the contents of a settings.json. Returns false with a player-facing message.
bool mod_settings_parse(const std::string& text, std::vector<ModSetting>& out, std::string& error);
// Reads the player's choice for one option of a mod (the stored choice if it is a known
// one, the option's default otherwise), and stores a new choice.
std::string mod_setting_get(const Config& config, const std::string& mod, const ModSetting& setting);
void mod_setting_set(Config& config, const std::string& mod, const std::string& id, const std::string& choice);

}  // namespace ntr
