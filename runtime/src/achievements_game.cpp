// Achievements during play (ntr/achievements.h). Unlocks come only from the game's own save:
// it is read once at boot, which catches saves that already meet a condition and
// achievements introduced by a newer release, and again each time the game saves. That
// same read of the save also updates the Discord presence (discord.cpp).
//
// When started from RecompLauncher (RL_SESSION), unlocks are also forwarded over the Recomp
// Achievements channel (ntr/recomp_achievements.h, source "events"): unlocks already present
// on disk at boot go as earlier (Casual, never Ranked), while unlocks earned when the game
// saves during play go live (Ranked unless savestates/rewind/debug marked the session Casual).
//
// The game writes a save as a burst of backup memory writes spread over several frames, so
// the save is read only once the writes have stopped for a while. Savestates do not include
// the save, so loading a savestate or rewinding can neither grant nor revoke an achievement.
#include <cstdlib>
#include <deque>
#include <string>

#include <ntr/recomp_achievements.h>
#include <ntr/runtime.h>

#include "runtime.h"
#include "station.h"

namespace ntr {

namespace {

constexpr int kSettleFrames = 30;  // a save is complete after this many frames without writes

Achievements g_book;
RecompAchievements g_recomp;
bool g_active = false;        // definitions loaded
bool g_save_dirty = false;    // the game wrote to its save and it has not been read since
int g_frames_since_write = 0;
std::deque<size_t> g_to_announce;  // indices into g_book.list(), oldest first

// Maps the active cartridge version to its sub-game id in recomplauncher.json.
std::string recomp_game_id() {
    if (const char* env = std::getenv("NTR_RECOMP_GAME_ID"); env && *env) return env;
    const std::string stem = file_stem();
    if (stem == "ie2firestorm" || stem == "ie2firestorm-en" || stem == "ie2firestorm-it" ||
        stem == "ie2firestorm-es")
        return "ie-recomp--ie2firestorm";
    if (stem == "ie2blizzard" || stem == "ie2blizzard-en" || stem == "ie2blizzard-it" ||
        stem == "ie2blizzard-es")
        return "ie-recomp--ie2blizzard";
    if (stem == "ie1" || stem == "ie1en" || stem == "ie1it" || stem == "ie1es" || stem == "ie1jp")
        return "ie-recomp--ie1";
    return "ie-recomp--" + stem;
}

std::string recomp_version() {
    if (const char* env = std::getenv("NTR_LAUNCHER_VERSION"); env && *env) return env;
    return "";
}

void read_save_and_unlock(const char* reason, bool from_boot) {
    g_save_dirty = false;
    const std::vector<uint8_t> backup = station_guest_without(card_save_data());
    const SaveSummary summary = read_save_data(backup.data(), backup.size());
    discord_save_changed(summary);  // the presence follows the save even without achievements
    speedrun_save_changed(summary);  // chapter splits
    if (!g_active) return;

    const GameFacts facts = game_facts(summary);
    if (from_boot) {
        if (facts.saved) g_recomp.save_loaded();
        // Report unlocks already recorded for this save so RecompLauncher keeps them as Casual.
        for (const Achievement& a : g_book.list()) {
            if (g_book.status(a.id).unlocked) g_recomp.event_earlier(a.id);
        }
    }

    const std::vector<size_t> fresh = g_book.update(facts);
    if (fresh.empty()) {
        log_detail("[achievements] checked (%s): nothing new\n", reason);
        return;
    }
    std::string error;
    if (!g_book.save_state(error)) NTR_LOG("[achievements] %s\n", error.c_str());
    for (const size_t index : fresh) {
        const std::string& id = g_book.list()[index].id;
        NTR_LOG("[achievements] unlocked %s (%s)\n", id.c_str(), reason);
        session_event("achievement unlocked: %s", id.c_str());
        g_to_announce.push_back(index);
        if (from_boot) g_recomp.event_earlier(id);
        else g_recomp.event(id);
    }
}

}  // namespace

void achievements_init(const std::string& save_path) {
    const std::string game_id = recomp_game_id();
    g_recomp.set_info(game_id, recomp_version());
    if (const std::string extra = android_intent_extra("RL_SESSION"); !extra.empty()) {
        g_recomp.set_session(extra);
    }
    const bool connected = g_recomp.init("nds");
    if (connected) {
        NTR_LOG("[achievements] Recomp Achievements connected (%s)\n", game_id.c_str());
    } else if (g_recomp.test_mode()) {
        NTR_LOG("[achievements] Recomp Achievements test mode active (%s)\n", game_id.c_str());
    } else if (g_recomp.active()) {
        log_detail("[achievements] Recomp Achievements channel waiting (%s)\n", game_id.c_str());
    }

    std::string error;
    if (g_book.load_definitions(host_base_path(), error)) {
        g_book.load_state(save_path);
        g_active = true;
        NTR_LOG("[achievements] %zu defined, %d unlocked in %s\n", g_book.list().size(), g_book.unlocked_count(),
                Achievements::state_path(save_path).c_str());
    } else {
        NTR_LOG("[achievements] off: %s\n", error.c_str());
    }
    read_save_and_unlock("the save at boot", true);
}

void achievements_game_saved() {
    g_save_dirty = true;
    g_frames_since_write = 0;
}

// The native save event (arm7_card.cpp, commit_save): the save in memory is whole, so it is read
// now instead of after kSettleFrames without writes.
void achievements_save_complete() { read_save_and_unlock("the game saved", false); }

void achievements_frame() {
    g_recomp.frame();
    if (!g_save_dirty) return;
    ++g_frames_since_write;
    if (g_frames_since_write >= kSettleFrames) read_save_and_unlock("the game saved", false);
}

void achievements_flush() {
    if (g_save_dirty) read_save_and_unlock("the game saved", false);
    g_recomp.flush();
}

void achievements_shutdown() {
    speedrun_shutdown();  // every exit goes through here: the run is written
    achievements_flush();
    g_recomp.shutdown();
}

void achievements_casual(const char* reason) {
    speedrun_assist(reason);  // the same things make a speedrun assisted
    if (reason && *reason) g_recomp.casual(reason);
}

void achievements_presence(const std::string& text) {
    if (!text.empty()) g_recomp.presence(text);
}

bool achievements_quiet_toasts() { return g_recomp.quiet_toasts(); }

const Achievements& achievements() { return g_book; }

const Achievement* achievements_take_unlocked() {
    if (g_to_announce.empty()) return nullptr;
    const size_t index = g_to_announce.front();
    g_to_announce.pop_front();
    return &g_book.list()[index];
}

}  // namespace ntr
