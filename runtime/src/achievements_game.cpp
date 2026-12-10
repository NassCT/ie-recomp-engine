// Achievements during play (ntr/achievements.h). Unlocks come only from the game's own save:
// it is read once at boot, which catches saves that already meet a condition and
// achievements introduced by a newer release, and again each time the game saves. That
// same read of the save also updates the Discord presence (discord.cpp).
//
// The game writes a save as a burst of backup memory writes spread over several frames, so
// the save is read only once the writes have stopped for a while. Savestates do not include
// the save, so loading a savestate or rewinding can neither grant nor revoke an achievement.
#include <deque>

#include <ntr/runtime.h>

#include "runtime.h"

namespace ntr {

namespace {

constexpr int kSettleFrames = 30;  // a save is complete after this many frames without writes

Achievements g_book;
bool g_active = false;        // definitions loaded
bool g_save_dirty = false;    // the game wrote to its save and it has not been read since
int g_frames_since_write = 0;
std::deque<size_t> g_to_announce;  // indices into g_book.list(), oldest first

void read_save_and_unlock(const char* reason) {
    g_save_dirty = false;
    const std::vector<uint8_t>& backup = card_save_data();
    const SaveSummary summary = read_save_data(backup.data(), backup.size());
    discord_save_changed(summary);  // the presence follows the save even without achievements
    if (!g_active) return;

    const std::vector<size_t> fresh = g_book.update(game_facts(summary));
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
    }
}

}  // namespace

void achievements_init(const std::string& save_path) {
    std::string error;
    if (g_book.load_definitions(host_base_path(), error)) {
        g_book.load_state(save_path);
        g_active = true;
        NTR_LOG("[achievements] %zu defined, %d unlocked in %s\n", g_book.list().size(), g_book.unlocked_count(),
                Achievements::state_path(save_path).c_str());
    } else {
        NTR_LOG("[achievements] off: %s\n", error.c_str());
    }
    read_save_and_unlock("the save at boot");
}

void achievements_game_saved() {
    g_save_dirty = true;
    g_frames_since_write = 0;
}

void achievements_frame() {
    if (!g_save_dirty) return;
    ++g_frames_since_write;
    if (g_frames_since_write >= kSettleFrames) read_save_and_unlock("the game saved");
}

void achievements_flush() {
    if (g_save_dirty) read_save_and_unlock("the game saved");
}

const Achievements& achievements() { return g_book; }

const Achievement* achievements_take_unlocked() {
    if (g_to_announce.empty()) return nullptr;
    const size_t index = g_to_announce.front();
    g_to_announce.pop_front();
    return &g_book.list()[index];
}

}  // namespace ntr
