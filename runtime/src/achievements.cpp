// Local achievements (ntr/achievements.h): definitions from achievements.json, one state
// file per save, conditions evaluated against what the save says.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <system_error>

#include <ntr/achievements.h>
#include <ntr/common.h>

#include "known_dumps.h"  // NTR_GAME_SHORT_NAME

namespace ntr {

namespace fs = std::filesystem;

namespace {

bool slurp(const fs::path& path, std::string& text) {
    FILE* file = open_file(path, "rb");
    if (!file) return false;
    text.clear();
    char chunk[4096];
    size_t got;
    while ((got = std::fread(chunk, 1, sizeof chunk, file)) > 0) text.append(chunk, got);
    std::fclose(file);
    return true;
}

// The definitions' folder, next to the executable: achievements/, or achievements-<short name>/
// when there is one (achievements-ie1/: the launcher builds several games in one folder).
std::string achievements_folder(const std::string& root) {
    const std::string own = std::string("achievements-") + NTR_GAME_SHORT_NAME;
    std::error_code ec;
    return fs::is_directory(fs_path(root.empty() ? "." : root) / own, ec) ? own : "achievements";
}

fs::path achievements_dir(const std::string& root) {
    return fs_path(root.empty() ? "." : root) / achievements_folder(root);
}

bool is_leap(int64_t year) { return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0; }

// Leap years in [1, year).
int64_t leap_years_before(int64_t year) {
    int64_t y = year - 1;
    return y / 4 - y / 100 + y / 400;
}

// Days from 1970-01-01 to the given Gregorian date (year >= 1).
int64_t days_since_epoch(int64_t year, int month, int day) {
    static const int kDaysBeforeMonth[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int64_t days = (year - 1970) * 365 + leap_years_before(year) - leap_years_before(1970);
    days += kDaysBeforeMonth[month - 1] + (month > 2 && is_leap(year) ? 1 : 0);
    return days + day - 1;
}

// Applies a comparison operator; false if `op` is not one.
bool apply_op(const std::string& op, double have, double want, bool& result) {
    if (op == ">=") result = have >= want;
    else if (op == ">") result = have > want;
    else if (op == "<=") result = have <= want;
    else if (op == "<") result = have < want;
    else if (op == "==") result = have == want;
    else if (op == "!=") result = have != want;
    else return false;
    return true;
}

// A text that is either one string or an object of strings by language.
std::string localized(const Json& value, const char* language) {
    return value.is_string() ? value.as_string() : value.get(language).as_string();
}

// The text of the interface's language, English when it has none.
const std::string& pick_language(const std::string& en, const std::string& fr, const std::string& it,
                                 const std::string& ja, const std::string& es, const std::string& de) {
    const std::string* chosen = &en;
    switch (language()) {
        case Language::French: chosen = &fr; break;
        case Language::Italian: chosen = &it; break;
        case Language::Japanese: chosen = &ja; break;
        case Language::Spanish: chosen = &es; break;
        case Language::German: chosen = &de; break;
        default: break;
    }
    return chosen->empty() ? en : *chosen;
}

// The value a numeric field names; false for an unknown field.
bool numeric_fact(const std::string& field, const GameFacts& facts, double& value) {
    if (field == "chapter") value = facts.chapter;
    else if (field == "level") value = facts.level;
    else if (field == "members") value = facts.members;
    else if (field == "play_hours") value = facts.play_frames / (60.0 * 3600.0);
    else return false;
    return true;
}

}  // namespace

GameFacts game_facts(const SaveSummary& save) {
    GameFacts facts;
    if (!save.valid || save.empty || save.unknown) return facts;
    facts.saved = true;
    facts.finished = save.finished;
    facts.chapter = save.chapter;
    facts.level = save.level;
    facts.members = save.members;
    facts.play_frames = save.play_frames;
    facts.units = save.units;
    return facts;
}

const std::string& Achievement::name() const {
    return pick_language(name_en, name_fr, name_it, name_ja, name_es, name_de);
}

const std::string& Achievement::description() const {
    return pick_language(description_en, description_fr, description_it, description_ja, description_es,
                         description_de);
}

bool achievement_condition(const Json& c, const GameFacts& facts, bool& ok, std::string& error) {
    if (!c.is_object()) {
        error = "a condition must be an object";
        return false;
    }

    // {"all": [...]} or {"any": [...]}: every item is evaluated, errors included.
    for (const char* group : {"all", "any"}) {
        const Json& items = c.get(group);
        if (items.is_null()) continue;
        if (!items.is_array() || items.items().empty()) {
            error = "\"" + std::string(group) + "\" must be a list of conditions";
            return false;
        }
        const bool every = std::string(group) == "all";
        bool combined = every;
        for (const Json& item : items.items()) {
            bool one = false;
            if (!achievement_condition(item, facts, one, error)) return false;
            combined = every ? (combined && one) : (combined || one);
        }
        ok = combined;
        return true;
    }

    const std::string& source = c.get("source").as_string();
    if (source != "save") {
        error = "unknown source \"" + source + "\" (only \"save\" so far)";
        return false;
    }

    const std::string& field = c.get("field").as_string();
    if (field == "saved" || field == "finished") {
        ok = facts.saved && (field == "saved" || facts.finished);
        return true;
    }

    const Json& value = c.get("value");
    if (value.type() != Json::Type::Number) {
        error = "\"" + field + "\" needs a number in \"value\"";
        return false;
    }
    const double want = value.as_number();
    if (field == "has_unit") {
        const auto& units = facts.units;
        ok = facts.saved && std::find(units.begin(), units.end(), uint16_t(want)) != units.end();
        return true;
    }

    double have = 0;
    if (!numeric_fact(field, facts, have)) {
        error = "unknown field \"" + field + "\"";
        return false;
    }
    const std::string op = c.get("op").is_null() ? std::string(">=") : c.get("op").as_string();
    if (!apply_op(op, have, want, ok)) {
        error = "unknown op \"" + op + "\"";
        return false;
    }
    ok = facts.saved && ok;
    return true;
}

std::string local_timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    // Reading the local fields as UTC and subtracting the real time gives the UTC offset.
    const int64_t local_seconds = days_since_epoch(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday) * 86400 +
                                  local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec;
    const int64_t offset_minutes = (local_seconds - int64_t(now)) / 60;
    const int64_t magnitude = offset_minutes < 0 ? -offset_minutes : offset_minutes;

    char date[32];
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &local);
    char zone[16];
    std::snprintf(zone, sizeof zone, "%c%02d:%02d", offset_minutes < 0 ? '-' : '+', int(magnitude / 60 % 100),
                  int(magnitude % 60));
    return std::string(date) + zone;
}

bool Achievements::load_definitions(const std::string& root, std::string& error) {
    root_ = root;
    list_.clear();
    const fs::path path = achievements_dir(root) / "achievements.json";
    const std::string where = utf8_string(path);
    std::string text;
    if (!slurp(path, text)) {
        error = "cannot read " + where;
        return false;
    }
    Json doc;
    if (!json_parse(text, doc, error)) {
        error = where + ": " + error;
        return false;
    }

    for (const Json& item : doc.get("achievements").items()) {
        Achievement a;
        a.id = item.get("id").as_string();
        const bool repeated =
            std::any_of(list_.begin(), list_.end(), [&](const Achievement& other) { return other.id == a.id; });
        std::string problem;
        bool unused = false;
        if (a.id.empty()) {
            problem = "no \"id\"";
        } else if (repeated) {
            problem = "repeated";
        } else {
            achievement_condition(item.get("condition"), GameFacts{}, unused, problem);
        }
        if (!problem.empty()) {
            NTR_LOG("[achievements] %s: \"%s\" left out: %s\n", where.c_str(), a.id.c_str(), problem.c_str());
            continue;
        }

        const Json& name = item.get("name");
        const Json& description = item.get("description");
        a.name_en = localized(name, "en");
        a.name_fr = localized(name, "fr");
        a.description_en = localized(description, "en");
        a.description_fr = localized(description, "fr");
        a.name_it = localized(name, "it");
        a.name_ja = localized(name, "ja");
        a.name_es = localized(name, "es");
        a.name_de = localized(name, "de");
        a.description_it = localized(description, "it");
        a.description_ja = localized(description, "ja");
        a.description_es = localized(description, "es");
        a.description_de = localized(description, "de");
        if (a.name_en.empty()) a.name_en = !a.name_fr.empty() ? a.name_fr : a.id;
        if (a.description_en.empty()) a.description_en = a.description_fr;
        a.icon = item.get("icon").as_string();
        a.hidden = item.get("hidden").as_bool();
        a.condition = item.get("condition");
        list_.push_back(std::move(a));
    }
    return true;
}

std::string Achievements::icon_path(const Achievement& a) const {
    return a.icon.empty() ? std::string() : utf8_string(achievements_dir(root_) / fs_path(a.icon));
}

std::string Achievements::state_path(const std::string& save_path) {
    return utf8_string(fs_path(save_path).replace_extension(".achievements.json"));
}

void Achievements::load_state(const std::string& save_path) {
    save_path_ = save_path;
    state_.clear();
    const std::string path = state_path(save_path);
    std::string text;
    if (!slurp(fs_path(path), text)) return;  // nothing unlocked yet
    Json doc;
    std::string error;
    if (!json_parse(text, doc, error)) {
        NTR_LOG("[achievements] %s: %s (starting over)\n", path.c_str(), error.c_str());
        return;
    }
    for (const Json& item : doc.get("achievements").items()) {
        const std::string& id = item.get("id").as_string();
        if (id.empty()) continue;
        AchievementStatus s;
        s.unlocked = item.get("unlocked").as_bool();
        s.unlocked_at = item.get("unlocked_at").as_string();
        state_.emplace_back(id, s);
    }
}

bool Achievements::save_state(std::string& error) const {
    if (save_path_.empty()) return true;

    Json entries = Json::array();
    const std::string folder = achievements_folder(root_);
    auto append = [&entries, &folder](const std::string& id, const AchievementStatus& s, const std::string& icon) {
        Json entry = Json::object();
        entry.set("id", id);
        entry.set("unlocked", s.unlocked);
        entry.set("unlocked_at", s.unlocked ? Json(s.unlocked_at) : Json());
        entry.set("icon", icon.empty() ? Json() : Json(folder + "/" + icon));
        entries.push(std::move(entry));
    };
    for (const Achievement& a : list_) append(a.id, status(a.id), a.icon);
    // Keep what was unlocked under definitions this release does not have.
    for (const auto& [id, s] : state_) {
        const bool known = std::any_of(list_.begin(), list_.end(), [&](const Achievement& a) { return a.id == id; });
        if (!known && s.unlocked) append(id, s, "");
    }

    Json doc = Json::object();
    doc.set("save", utf8_string(fs_path(save_path_).filename()));
    doc.set("version", 1);
    doc.set("achievements", std::move(entries));
    const std::string text = json_write(doc);

    // Whole file to a temporary name, then renamed over the old one.
    const fs::path path = fs_path(state_path(save_path_));
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    fs::path temp = path;
    temp += ".tmp";
    FILE* file = open_file(temp, "wb");
    if (!file) {
        error = "cannot write " + utf8_string(temp);
        return false;
    }
    bool ok = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    ok = (std::fclose(file) == 0) && ok;
    ec.clear();
    if (ok) fs::rename(temp, path, ec);
    if (ok && !ec) return true;
    error = "cannot write " + utf8_string(path) + (ec ? ": " + ec.message() : "");
    fs::remove(temp, ec);
    return false;
}

const AchievementStatus& Achievements::status(const std::string& id) const {
    static const AchievementStatus kLocked;
    auto it = std::find_if(state_.begin(), state_.end(), [&](const auto& entry) { return entry.first == id; });
    return it == state_.end() ? kLocked : it->second;
}

int Achievements::unlocked_count() const {
    return int(std::count_if(list_.begin(), list_.end(), [this](const Achievement& a) { return status(a.id).unlocked; }));
}

std::vector<size_t> Achievements::update(const GameFacts& facts) {
    std::vector<size_t> newly;
    std::string stamp;  // one time for everything unlocked together
    for (size_t index = 0; index < list_.size(); index++) {
        const Achievement& a = list_[index];
        if (status(a.id).unlocked) continue;
        bool met = false;
        std::string ignored;
        if (!achievement_condition(a.condition, facts, met, ignored) || !met) continue;
        if (stamp.empty()) stamp = local_timestamp();
        auto it = std::find_if(state_.begin(), state_.end(), [&](const auto& entry) { return entry.first == a.id; });
        if (it == state_.end()) it = state_.insert(state_.end(), {a.id, AchievementStatus{}});
        it->second.unlocked = true;
        it->second.unlocked_at = stamp;
        newly.push_back(index);
    }
    return newly;
}

}  // namespace ntr
