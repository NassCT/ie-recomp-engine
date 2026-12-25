// End-to-end test of runtime/src/achievements_game.cpp + achievements.cpp + savedata.cpp +
// recomp_achievements.cpp against a fake RecompLauncher (run by test_recomp_achievements.py).
//
// Verifies:
//   - Boot with an existing save (chapter 3, level 10, 16 members) and first_save already in
//     .achievements.json sends save_loaded + event_earlier for first_save, chapter_02,
//     chapter_03, level_10, members_16 (NEVER live event).
//   - Local IE Recomp achievement tracking and popup queue (achievements_take_unlocked) keep
//     working identically.
//   - Saving during play (chapter 4) after 30 settle frames sends a LIVE event ("chapter_04",
//     no "earlier"), updates .achievements.json, and announces locally.
//   - achievements_casual("save_state") and achievements_presence(...) forward cleanly.
//   - Saving again right before shutdown (story_finished) is flushed by achievements_shutdown()
//     even before 30 settle frames elapse, sending LIVE event ("story_finished").
#include <ntr/achievements.h>
#include <ntr/common.h>
#include <ntr/recomp_achievements.h>
#include <ntr/runtime.h>
#include <ntr/savedata.h>

#include "runtime.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string g_base_path;
std::string g_stem = "ie2firestorm";
std::vector<uint8_t> g_backup(ntr::kSaveDataSize, 0xFF);
int g_discord_updates = 0;

uint32_t crc32(const uint8_t* data, size_t len) {
    uint32_t crc = ~0u;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

// Builds a synthetic valid IE2 EEPROM save (matching savedata.cpp's read_ie2_save).
std::vector<uint8_t> make_ie2_save(int chapter, int level, int members, bool finished) {
    std::vector<uint8_t> buf(ntr::kSaveDataSize, 0x00);
    std::memcpy(buf.data() + 4, "INAZUMA2_12_EU", 14);
    uint8_t* block = buf.data() + 0x40;
    uint8_t* fields = block + 0x10;
    ntr::store32(fields, 60u * 3600u * 2u);  // 2 hours play time
    fields[4] = uint8_t(finished ? 11 : chapter);
    fields[5] = uint8_t(level);
    fields[7] = uint8_t(members);
    ntr::store32(block, crc32(block + 4, 0x80 - 4));
    return buf;
}

void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

}  // namespace

namespace ntr {

void log_printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
}
void log_detail(const char*, ...) {}
void session_event(const char*, ...) {}

std::filesystem::path fs_path(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
std::string utf8_string(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}
FILE* open_file(const std::filesystem::path& path, const char* mode) {
#ifdef _WIN32
    const std::wstring wmode(mode, mode + std::strlen(mode));
    return _wfopen(path.c_str(), wmode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

const char* file_stem() { return g_stem.c_str(); }
std::string host_base_path() { return g_base_path; }
std::string android_intent_extra(const char*) { return ""; }
const std::vector<uint8_t>& card_save_data() { return g_backup; }
std::vector<uint8_t> station_guest_without(const std::vector<uint8_t>& image) { return image; }  // no guest here
void discord_save_changed(const SaveSummary&) { ++g_discord_updates; }
// The speedrun timer (speedrun_game.cpp) is not part of this test.
void speedrun_save_changed(const SaveSummary&) {}
void speedrun_assist(const char*) {}
void speedrun_shutdown() {}

}  // namespace ntr

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <base_dir> <save_path> [stem]\n", argv[0]);
        return 2;
    }
    g_base_path = argv[1];
    const std::string save_path = argv[2];
    if (argc >= 4) g_stem = argv[3];

    // Boot save: already at chapter 3, level 10, 16 members (first_save already in .achievements.json).
    g_backup = make_ie2_save(3, 10, 16, false);
    ntr::achievements_init(save_path);

    // Wait briefly for the fake launcher's quiet reply.
    for (int i = 0; i < 100 && !ntr::achievements_quiet_toasts(); ++i) {
        ntr::achievements_frame();
        sleep_ms(2);
    }

    // Drain boot announcements (chapter_02, chapter_03, level_10, members_16).
    std::string boot_announced;
    while (const ntr::Achievement* a = ntr::achievements_take_unlocked()) {
        if (!boot_announced.empty()) boot_announced += ",";
        boot_announced += a->id;
    }

    // Play progresses to chapter 4 and saves: after 30 settle frames, live unlock fires.
    g_backup = make_ie2_save(4, 10, 16, false);
    ntr::achievements_game_saved();
    for (int f = 0; f < 35; ++f) {
        ntr::achievements_frame();
        sleep_ms(1);
    }

    std::string live_announced;
    while (const ntr::Achievement* a = ntr::achievements_take_unlocked()) {
        if (!live_announced.empty()) live_announced += ",";
        live_announced += a->id;
    }

    ntr::achievements_presence("Chapter 4 · Tokyo");
    ntr::achievements_casual("save_state");

    // Finish the story and save right before exit (only 2 frames before shutdown -> flushed on exit!).
    g_backup = make_ie2_save(10, 50, 30, true);
    ntr::achievements_game_saved();
    ntr::achievements_frame();
    ntr::achievements_frame();

    const bool quiet = ntr::achievements_quiet_toasts();
    ntr::achievements_shutdown();

    std::printf("boot=%s live=%s quiet=%d unlocked=%d discord=%d\n", boot_announced.c_str(), live_announced.c_str(),
                quiet ? 1 : 0, ntr::achievements().unlocked_count(), g_discord_updates);
    return 0;
}
