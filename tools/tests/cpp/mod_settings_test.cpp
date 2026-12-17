// runtime/src/mod_settings.cpp on its own (with json.cpp and lang.cpp): compiled and run by
// tools/tests/test_mod_settings.py. Config's few members used here are defined below, keyed
// "section.key" in lower case like config.cpp. Prints one line per failed check and exits
// with 1 if any failed.
#include <cctype>
#include <cstdio>
#include <string>

#include <ntr/common.h>
#include <ntr/mod_settings.h>

namespace ntr {

namespace {
std::string key_of(const std::string& section, const std::string& key) {
    std::string out = section + "." + key;
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
}  // namespace

const Config::Entry* Config::find(const std::string& section, const std::string& key) const {
    auto it = entries.find(key_of(section, key));
    return it != entries.end() ? &it->second : nullptr;
}
std::string Config::get(const std::string& section, const std::string& key) const {
    const Entry* entry = find(section, key);
    return entry ? entry->value : std::string();
}
void Config::set(const std::string& section, const std::string& key, const std::string& value) {
    Entry& entry = entries[key_of(section, key)];
    entry.value = value;
    if (entry.line == 0) entry.line = -1;
}

}  // namespace ntr

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

// The HD text mod's option, as tools/hd_text.py writes it.
const char* kSettings = R"({"settings": [{"id": "hd_font", "label": "Font", "default": "default",
  "options": [{"id": "default", "label": "Game"}, {"id": "atkinson", "label": "Atkinson"},
              {"id": "rubik", "label": "Rubik"}]}]})";

}  // namespace

int main() {
    using namespace ntr;
    std::vector<ModSetting> settings;
    std::string error;
    expect(mod_settings_parse(kSettings, settings, error) && settings.size() == 1, "settings.json parsed");
    const ModSetting& font = settings.front();

    const ModKey fr = mod_key("TexteHD", "Texte HD (police au choix)", "Texte HD | HD Text");
    expect(fr.id == "TexteHD", "id is the folder");
    expect(mod_key("TexteHD.zip", "", "").id == "TexteHD", "id of a .zip drops the extension");
    expect(fr.former.size() == 3 && fr.former[0] == "Texte HD (police au choix)" && fr.former[1] == "Texte HD" &&
               fr.former[2] == "HD Text",
           "former names: the current name, then former_names");

    {  // 0.1.31 and before, French: "Texte HD / hd_font" (lower case once saved).
        Config config;
        config.set("mod_settings", "texte hd / hd_font", "rubik");
        expect(mod_setting_get(config, fr, font) == "rubik", "old French name read");
        expect(mod_settings_migrate(config, fr, settings), "migration changes the config");
        expect(config.get("mod_settings", "TexteHD / hd_font") == "rubik", "choice moved under the id");
        expect(config.get("mod_settings", "Texte HD / hd_font").empty(), "old key cleared");
        expect(!mod_settings_migrate(config, fr, settings), "second migration changes nothing");
        expect(mod_setting_get(config, fr, font) == "rubik", "choice kept after migration");
    }
    {  // English cartridge, 0.1.31: "HD Text / hd_font".
        Config config;
        const ModKey en = mod_key("TexteHD", "HD text (choose a font)", "Texte HD | HD Text");
        config.set("mod_settings", "HD Text / hd_font", "atkinson");
        expect(mod_setting_get(config, en, font) == "atkinson", "old English name read");
        mod_settings_migrate(config, en, settings);
        expect(config.get("mod_settings", "texteHD / hd_font") == "atkinson", "English choice moved");
    }
    {  // Stored under the name of 167e94d (no former_names needed: the current name counts).
        Config config;
        const ModKey bare = mod_key("TexteHD", "Texte HD (police au choix)", "");
        config.set("mod_settings", "Texte HD (police au choix) / hd_font", "atkinson");
        expect(mod_setting_get(config, bare, font) == "atkinson", "current name read");
    }
    {  // The id wins over an old entry; setting a choice clears the old entries.
        Config config;
        config.set("mod_settings", "TexteHD / hd_font", "atkinson");
        config.set("mod_settings", "Texte HD / hd_font", "rubik");
        expect(mod_setting_get(config, fr, font) == "atkinson", "id entry first");
        mod_settings_migrate(config, fr, settings);
        expect(config.get("mod_settings", "TexteHD / hd_font") == "atkinson", "migration keeps the id entry");
        expect(config.get("mod_settings", "Texte HD / hd_font").empty(), "old entry cleared anyway");
        config.set("mod_settings", "HD Text / hd_font", "atkinson");
        mod_setting_set(config, fr, "hd_font", "rubik");
        expect(config.get("mod_settings", "TexteHD / hd_font") == "rubik", "set writes under the id");
        expect(config.get("mod_settings", "HD Text / hd_font").empty(), "set clears the old entries");
    }
    {  // Nothing stored, or an unknown choice: the default.
        Config config;
        expect(mod_setting_get(config, fr, font) == "default", "default when nothing stored");
        expect(!mod_settings_migrate(config, fr, settings), "nothing to migrate");
        config.set("mod_settings", "Texte HD / hd_font", "gone");
        expect(mod_setting_get(config, fr, font) == "default", "unknown choice: default");
    }
    {  // A mod with no name in mod.ini: its name is its folder, which is the id already.
        Config config;
        const ModKey plain = mod_key("my-mod", "", "");
        expect(plain.former.empty(), "no name, no former names");
        mod_setting_set(config, plain, "hd_font", "rubik");
        expect(mod_setting_get(config, plain, font) == "rubik", "plain mod round trip");
    }
    {  // Option ids and choice ids with CR or LF are rejected (INI injection guard).
        std::vector<ModSetting> bad;
        std::string err;
        expect(!mod_settings_parse(
                   R"({"settings":[{"id":"a\rb","label":"X","options":[{"id":"ok","label":"OK"}]}]})", bad, err),
               "option id with CR rejected");
        expect(!mod_settings_parse(
                   R"({"settings":[{"id":"ok","label":"X","options":[{"id":"a\nb","label":"Bad"}]}]})", bad, err),
               "choice id with LF rejected");
        expect(!mod_settings_parse(
                   R"({"settings":[{"id":"ok","label":"X","options":[{"id":"a\rb","label":"Bad"}]}]})", bad, err),
               "choice id with CR rejected");
    }
    {  // Spanish and German localized labels and hints.
        std::vector<ModSetting> loc;
        std::string err;
        expect(mod_settings_parse(
                   R"json({"settings":[{"id":"hd_font","label":{"en":"Text font (HD)","es":"Fuente del texto (HD)","de":"Textschriftart (HD)"},"hint":{"en":"Hint","es":"Ayuda","de":"Hinweis"},"default":"default","options":[{"id":"default","label":{"en":"Default","es":"Predeterminado","de":"Standard"}}]}]})json",
                   loc, err) && loc.size() == 1,
               "localized settings parsed");
        set_language(Language::Spanish);
        expect(loc[0].label.get() == "Fuente del texto (HD)", "Spanish mod label");
        expect(loc[0].hint.get() == "Ayuda", "Spanish mod hint");
        expect(loc[0].choices[0].label.get() == "Predeterminado", "Spanish option label");
        set_language(Language::German);
        expect(loc[0].label.get() == "Textschriftart (HD)", "German mod label");
        expect(loc[0].hint.get() == "Hinweis", "German mod hint");
        expect(loc[0].choices[0].label.get() == "Standard", "German option label");
        set_language(Language::English);
    }
    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
