// Offline achievements, tracked per save file. Used by the game (checked whenever the game
// saves, announced with a popup, listed in the pause menu) and by the launcher (its
// Achievements tab).
//
// Files:
//   achievements/achievements.json      definitions, shipped with the release (from
//                                       config/<game>/achievements/)
//   achievements/icons/*.png            icons
//   saves/<save>.achievements.json      per save: every achievement, whether and when it was
//                                       unlocked, and its icon
//
// One definition looks like:
//   { "id": "chapter_02", "name": {"en": "...", "fr": "..."}, "description": {"en": "...", ...},
//     "icon": "icons/chapter_02.png", "hidden": false,
//     "condition": { "source": "save", "field": "chapter", "op": ">=", "value": 2 } }
// A condition is either a single comparison against the game's save or an "all" / "any"
// combination of conditions. Source "save" (the only source for now) offers the fields:
// chapter, level (of the team), members, play_hours, has_unit (value: a unit number), saved
// (true once the game has been saved) and finished (true once the story is complete; IE2's
// save records it, IE3's does not). Once unlocked, an achievement stays unlocked no matter
// what the save holds afterwards.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/json.h>
#include <ntr/savedata.h>

namespace ntr {

// The values conditions are evaluated against. Filled from the save for now; live RAM
// state could feed it later.
struct GameFacts {
    bool saved = false;     // the save holds a game (nothing else here means anything otherwise)
    bool finished = false;  // story complete (IE2)
    int chapter = 0, level = 0, members = 0;
    uint32_t play_frames = 0;     // at 60 per second
    std::vector<uint16_t> units;  // unit numbers on the team's roster
};
GameFacts game_facts(const SaveSummary& save);

struct Achievement {
    std::string id;
    // The name and the description in each language of the interface (empty: English's).
    std::string name_en, name_fr, name_it, name_ja, name_es, name_de;
    std::string description_en, description_fr, description_it, description_ja, description_es, description_de;
    std::string icon;     // path under achievements/
    bool hidden = false;  // shown as "???" while locked
    Json condition;
    // Text in the interface language (launcher and pause menu).
    const std::string& name() const;
    const std::string& description() const;
};

struct AchievementStatus {
    bool unlocked = false;
    std::string unlocked_at;  // ISO 8601 local time with UTC offset, e.g. "2026-10-29T14:03:12-03:00"
};

class Achievements {
public:
    // Reads <root>/achievements/achievements.json. Returns false with a message if the file
    // is unusable; individual bad definitions are logged and skipped.
    bool load_definitions(const std::string& root, std::string& error);
    const std::vector<Achievement>& list() const { return list_; }
    std::string icon_path(const Achievement& a) const;  // full path of the icon file

    // The state file next to a save: "saves/x.sav" -> "saves/x.achievements.json".
    static std::string state_path(const std::string& save_path);
    // Without a state file, nothing is unlocked yet.
    void load_state(const std::string& save_path);
    bool save_state(std::string& error) const;  // rewrites the whole file (temporary file, then rename)
    const std::string& save_path() const { return save_path_; }
    const AchievementStatus& status(const std::string& id) const;
    int unlocked_count() const;

    // Unlocks every locked achievement whose condition `facts` meets and returns their
    // indices in list().
    std::vector<size_t> update(const GameFacts& facts);

private:
    std::string root_;
    std::vector<Achievement> list_;
    std::string save_path_;
    std::vector<std::pair<std::string, AchievementStatus>> state_;  // keyed by id, in file order
};

// Evaluates a condition into `ok`. Returns false with a message when the condition is
// malformed, in which case `ok` is meaningless.
bool achievement_condition(const Json& condition, const GameFacts& facts, bool& ok, std::string& error);
std::string local_timestamp();  // the current time, formatted like AchievementStatus::unlocked_at

}  // namespace ntr
