// Options that a mod exposes to the player. They are declared in settings.json at the mod's
// root, beside mod.ini (docs/modding/MODS.md, "Mod options"), and appear on the Mods page of
// the settings, both in the launcher and in the pause menu. The player's picks are stored in
// <stem>.ini (ie2.ini) under [mod_settings], one key per mod and option,
// "<mod id> / <option id> = <choice id>", where the id is the mod's folder in mods/ (without
// ".zip"), so they survive mod updates and a new display name. Older versions keyed them by
// the name in mod.ini: such an entry, under the current name or one listed in mod.ini's
// former_names, is still read and moved under the id (mod_settings_migrate).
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
    std::string en, fr, it, ja, es, de;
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

// Where a mod's choices are stored: its id, and the names older versions stored them under.
struct ModKey {
    std::string id;                  // the folder in mods/, without ".zip"
    std::vector<std::string> former;  // [mod] name, then [mod] former_names, from mod.ini
};

struct ModSettings {
    std::string name;     // [mod] name in mod.ini, shown on the page
    ModKey key;           // keys the choices in <stem>.ini
    std::string version;  // displayed on the page
    std::string description;  // [mod] description in mod.ini
    bool enabled = true;  // listed in [mods] enabled (the launcher shows disabled mods too)
    std::vector<ModSetting> settings;
};

constexpr const char* kModSettingsFile = "settings.json";
constexpr const char* kModSettingsSection = "mod_settings";

// Parses the contents of a settings.json. Returns false with a player-facing message.
bool mod_settings_parse(const std::string& text, std::vector<ModSetting>& out, std::string& error);
// The ModKey of a mod: its folder name in mods/ ("TexteHD" or "TexteHD.zip"), the name in its
// mod.ini, and mod.ini's former_names ("Texte HD | HD Text").
ModKey mod_key(const std::string& folder, const std::string& name, const std::string& former_names);
// Reads the player's choice for one option of a mod (the stored choice if it is a known
// one, the option's default otherwise), and stores a new choice (under the id; an entry left
// under a former name is cleared).
std::string mod_setting_get(const Config& config, const ModKey& mod, const ModSetting& setting);
void mod_setting_set(Config& config, const ModKey& mod, const std::string& id, const std::string& choice);
// Moves the choices still stored under a former name of the mod to its id. Returns true when
// the config changed (to be saved).
bool mod_settings_migrate(Config& config, const ModKey& mod, const std::vector<ModSetting>& settings);

}  // namespace ntr
