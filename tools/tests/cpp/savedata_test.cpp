// Unit and achievements-boot tests for runtime/src/savedata.cpp (YEEJ 3-slot reader,
// EU IE1/IE2 active-flag and single-slot compatibility, and achievements_init integration).
#include <ntr/achievements.h>
#include <ntr/common.h>
#include <ntr/recomp_achievements.h>
#include <ntr/runtime.h>
#include <ntr/savedata.h>

#include "runtime.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kSaveVersion = 0x19150A04u;
constexpr size_t kSummaryOffset = 0x40;
constexpr size_t kSummarySize = 0x80;
constexpr size_t kYeejSlotStride = 0x5540;
constexpr size_t kYeejSaveCount = 0x54;

int g_failures = 0;
std::string g_base_path;
std::string g_stem = "ie1jp";
std::vector<uint8_t> g_backup(ntr::kSaveDataSize, 0xFF);
ntr::SaveSummary g_last_discord;
int g_discord_updates = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

struct YeejSlotSpec {
    bool active = false;
    bool present = false;
    uint32_t save_count = 0;
    uint32_t play_frames = 0;
    uint8_t chapter = 1;
    uint8_t level = 1;
    uint8_t members = 1;
    std::vector<uint8_t> player;
    std::vector<uint8_t> team;
    bool good_crc = true;
};

std::vector<uint8_t> make_yeej_save(const YeejSlotSpec (&slots)[3], bool real_header = true) {
    std::vector<uint8_t> d(ntr::kSaveDataSize, 0xFF);
    std::memset(d.data() + 4, 0, 0x3C);
    std::memcpy(d.data() + 4, "INAZUMA_ELEVEN\0\0", 16);
    std::memcpy(d.data() + 0x14, "YEEJ", 4);
    if (real_header) {
        ntr::store32(d.data() + 0x18, kSaveVersion);
        ntr::store32(d.data() + 0x1C, uint32_t(kSummaryOffset));
    }
    for (size_t i = 0; i < 3; ++i) {
        d[0x24 + i] = slots[i].active ? 1u : 0u;
        if (!slots[i].present) continue;
        uint8_t* blk = d.data() + kSummaryOffset + i * kYeejSlotStride;
        std::memset(blk, 0, kSummarySize);
        ntr::store32(blk + 0x08, kSaveVersion);
        ntr::store32(blk + 0x10, slots[i].play_frames);
        blk[0x14] = slots[i].chapter;
        blk[0x15] = slots[i].level;
        blk[0x16] = 1;
        blk[0x17] = slots[i].members;
        if (!slots[i].player.empty()) {
            const size_t n = std::min<size_t>(slots[i].player.size(), 24);
            std::memcpy(blk + 0x1C, slots[i].player.data(), n);
        }
        if (!slots[i].team.empty()) {
            const size_t n = std::min<size_t>(slots[i].team.size(), 32);
            std::memcpy(blk + 0x34, slots[i].team.data(), n);
        }
        ntr::store32(blk + kYeejSaveCount, slots[i].save_count);
        const uint32_t crc = ntr::crc32_bytes(blk + 4, kSummarySize - 4) ^ (slots[i].good_crc ? 0u : 1u);
        ntr::store32(blk, crc);
    }
    ntr::store32(d.data(), ntr::crc32_bytes(d.data() + 4, 0x3C));
    return d;
}

std::vector<uint8_t> make_eu_save(const char* magic, const char* code, bool real_header, bool active, bool write_block,
                                  uint8_t chapter, uint8_t level, uint8_t members, const char* team, bool good_crc) {
    std::vector<uint8_t> d(ntr::kSaveDataSize, 0xFF);
    std::memset(d.data() + 4, 0, 0x3C);
    std::memcpy(d.data() + 4, magic, std::strlen(magic));
    std::memcpy(d.data() + 0x14, code, 4);
    if (real_header) {
        ntr::store32(d.data() + 0x18, kSaveVersion);
        ntr::store32(d.data() + 0x1C, uint32_t(kSummaryOffset));
    }
    d[0x24] = active ? 1u : 0u;
    ntr::store32(d.data(), ntr::crc32_bytes(d.data() + 4, 0x3C));
    if (write_block) {
        uint8_t* blk = d.data() + kSummaryOffset;
        std::memset(blk, 0, kSummarySize);
        ntr::store32(blk + 0x10, 266922u);
        blk[0x14] = chapter;
        blk[0x15] = level;
        blk[0x16] = 1;
        blk[0x17] = members;
        std::memcpy(blk + 0x1C, "Mark", 4);
        if (team) {
            const size_t n = std::min<size_t>(std::strlen(team), 16);
            std::memcpy(blk + 0x34, team, n);
        }
        // Sentinel bytes immediately after the 16-byte EU team name must not leak into summary.team.
        std::memcpy(blk + 0x44, "EXTRA_SENTINEL", 14);
        const uint32_t crc = ntr::crc32_bytes(blk + 4, kSummarySize - 4) ^ (good_crc ? 0u : 1u);
        ntr::store32(blk, crc);
    }
    return d;
}

void run_unit_tests() {
    // Shift-JIS "円堂" (4 bytes) and 20-byte (> 16 B) area name "サークル棟エリア２Ｆ".
    const std::vector<uint8_t> endo = {0x89, 0x7E, 0x93, 0xB0};
    const std::vector<uint8_t> area20 = {
        0x83, 0x54, 0x81, 0x5B, 0x83, 0x4E, 0x83, 0x8B, 0x93, 0x8F,
        0x83, 0x47, 0x83, 0x8A, 0x83, 0x41, 0x82, 0x51, 0x82, 0x65,
    };
    const std::vector<uint8_t> area32(32, 'A');
    const std::vector<uint8_t> area_short = {0x89, 0xCD, 0x90, 0xEC, 0x95, 0x7E};

    // 1. YEEJ Slot 1 only.
    {
        const YeejSlotSpec slots[3] = {
            {true, true, 1, 3600, 1, 5, 11, endo, area20, true},
            {},
            {},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.blank && !s.unknown, "YEEJ slot 1 only valid & non-empty");
        expect(s.play_frames == 3600 && s.chapter == 1 && s.level == 5 && s.members == 11 && !s.finished,
               "YEEJ slot 1 fields");
        expect(std::memcmp(s.user, endo.data(), endo.size()) == 0, "YEEJ slot 1 user bytes");
        expect(std::memcmp(s.team, area20.data(), area20.size()) == 0 && s.team[area20.size()] == '\0',
               "YEEJ slot 1 preserves >16-byte Shift-JIS area name");
    }

    // 2. YEEJ Slot 2 only (Slot 1 = 0xFF, Slot 3 = 0xFF).
    {
        const YeejSlotSpec slots[3] = {
            {},
            {true, true, 1, 7200, 2, 9, 13, endo, area32, true},
            {},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.unknown, "YEEJ slot 2 only valid & non-empty");
        expect(s.play_frames == 7200 && s.chapter == 2 && s.level == 9 && s.members == 13, "YEEJ slot 2 fields");
        expect(std::memcmp(s.team, area32.data(), 32) == 0 && s.team[32] == '\0',
               "YEEJ slot 2 preserves full 32-byte area name + NUL");
    }

    // 3. YEEJ Slot 1 deleted in-game (header[0x24] = 0 with stale valid bytes), Slot 2 active.
    {
        const YeejSlotSpec slots[3] = {
            {false, true, 99, 999999, 10, 99, 100, {'O', 'L', 'D'}, area_short, true},
            {true, true, 2, 4800, 3, 12, 16, endo, area20, true},
            {},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.unknown, "YEEJ deleted slot 1 + active slot 2 valid");
        expect(s.chapter == 3 && s.level == 12 && s.members == 16 && s.play_frames == 4800,
               "YEEJ ignores deleted slot 1 and selects slot 2");
        expect(std::memcmp(s.user, endo.data(), endo.size()) == 0, "YEEJ deleted slot 1 user matches slot 2");
    }

    // 4. YEEJ Slot 3 only (Slots 1 & 2 = 0xFF).
    {
        const YeejSlotSpec slots[3] = {
            {},
            {},
            {true, true, 4, 14400, 11, 45, 32, endo, area_short, true},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.unknown, "YEEJ slot 3 only valid & non-empty");
        expect(s.chapter == 10 && s.finished && s.level == 45 && s.members == 32 && s.play_frames == 14400,
               "YEEJ slot 3 fields + story finished clamp");
        expect(std::memcmp(s.team, area_short.data(), area_short.size()) == 0, "YEEJ slot 3 area bytes");
    }

    // 5. YEEJ multi-slot tie-breaking by (save_count, play_frames).
    {
        // Slot 2 and Slot 3 tie on save_count=5; Slot 3 wins on play_frames=25000 > 10000;
        // both beat Slot 1 (save_count=2, play_frames=50000).
        const YeejSlotSpec slots[3] = {
            {true, true, 2, 50000, 3, 10, 12, {'S', '1'}, area_short, true},
            {true, true, 5, 10000, 6, 20, 20, {'S', '2'}, area20, true},
            {true, true, 5, 25000, 7, 25, 22, {'S', '3'}, area_short, true},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.unknown, "YEEJ multi-slot valid");
        expect(s.chapter == 7 && s.play_frames == 25000 && s.user[0] == 'S' && s.user[1] == '3',
               "YEEJ multi-slot picks highest (save_count, play_frames)");
    }
    {
        // Exact tie on (save_count, play_frames) keeps the earlier slot (matches launcher saves.rs).
        const YeejSlotSpec slots[3] = {
            {true, true, 3, 9000, 4, 15, 14, {'F', 'I', 'R', 'S', 'T'}, area_short, true},
            {true, true, 3, 9000, 8, 30, 30, {'S', 'E', 'C'}, area_short, true},
            {},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && s.chapter == 4 && s.user[0] == 'F',
               "YEEJ exact tie on (save_count, play_frames) keeps earlier slot");
    }

    // 6. YEEJ all 3 flags cleared in real header (even with stale valid bytes) -> empty, not unknown.
    {
        const YeejSlotSpec slots[3] = {
            {false, true, 1, 3600, 2, 8, 11, endo, area_short, true},
            {false, true, 2, 7200, 5, 20, 18, endo, area20, true},
            {},
        };
        const auto raw = make_yeej_save(slots);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && s.empty && !s.unknown && !s.blank, "YEEJ all 3 slots deleted -> empty");
    }

    // 7. YEEJ corrupted CRC32: single bad slot -> unknown; mixed bad + valid -> picks valid slot.
    {
        const YeejSlotSpec bad_only[3] = {
            {},
            {true, true, 1, 3600, 2, 8, 11, endo, area_short, false},
            {},
        };
        const auto raw = make_yeej_save(bad_only);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && s.empty && s.unknown, "YEEJ bad CRC slot -> unknown");
    }
    {
        const YeejSlotSpec mixed[3] = {
            {true, true, 9, 90000, 9, 40, 40, endo, area_short, false},
            {true, true, 2, 7200, 4, 15, 16, endo, area20, true},
            {},
        };
        const auto raw = make_yeej_save(mixed);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.unknown && s.chapter == 4 && s.play_frames == 7200,
               "YEEJ bad slot + valid slot falls back cleanly to valid slot");
    }

    // 8. YEEJ synthetic header (0x18 == 0, 0x1C == 0) backward compatibility.
    {
        const YeejSlotSpec slots[3] = {
            {},
            {false, true, 3, 5400, 5, 18, 20, endo, area_short, true},
            {},
        };
        const auto raw = make_yeej_save(slots, /*real_header=*/false);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && !s.unknown && s.chapter == 5,
               "YEEJ synthetic header without flags scans all 3 slots");
    }
    {
        // Synthetic header with explicit flag set on slot 2 ignores stale slot 1.
        const YeejSlotSpec slots[3] = {
            {false, true, 99, 99999, 10, 50, 50, {'O', 'L', 'D'}, area_short, true},
            {true, true, 1, 1800, 2, 7, 11, endo, area20, true},
            {},
        };
        const auto raw = make_yeej_save(slots, /*real_header=*/false);
        const ntr::SaveSummary s = ntr::read_save_data(raw.data(), raw.size());
        expect(s.valid && !s.empty && s.chapter == 2, "YEEJ synthetic header with flag honors header[0x24..0x27]");
    }

    // 9. Empty, blank, truncated, and null inputs.
    {
        const std::vector<uint8_t> blank(ntr::kSaveDataSize, 0xFF);
        const ntr::SaveSummary sb = ntr::read_save_data(blank.data(), blank.size());
        expect(sb.valid && sb.blank && sb.empty && !sb.unknown, "all-0xFF blank cartridge");

        const std::vector<uint8_t> zeros(ntr::kSaveDataSize, 0x00);
        const ntr::SaveSummary sz = ntr::read_save_data(zeros.data(), zeros.size());
        expect(!sz.valid && sz.empty && !sz.blank, "all-0x00 empty buffer is invalid");

        const std::vector<uint8_t> tiny(128, 0xFF);
        const ntr::SaveSummary st = ntr::read_save_data(tiny.data(), tiny.size());
        expect(!st.valid && st.empty, "truncated buffer is invalid");

        const ntr::SaveSummary sn = ntr::read_save_data(nullptr, ntr::kSaveDataSize);
        expect(!sn.valid && sn.empty, "null pointer is invalid");
    }

    // 10. EU IE1 (YEEF/YEEP/YEEI/YEES) and EU IE2 (BEEF/BEBF) single-slot compatibility.
    {
        const auto ie1_active = make_eu_save("INAZUMA_11_EU", "YEEF", true, true, true, 4, 14, 18, "Raimon", true);
        const ntr::SaveSummary s = ntr::read_save_data(ie1_active.data(), ie1_active.size());
        expect(s.valid && !s.empty && !s.unknown && s.chapter == 4 && s.level == 14 && s.members == 18,
               "EU IE1 real header active");
        expect(std::strcmp(s.team, "Raimon") == 0, "EU IE1 team name without sentinel leak");

        // Deleted in-game: header[0x24] == 0 on real header must report empty even with stale bytes.
        const auto ie1_deleted = make_eu_save("INAZUMA_11_EU", "YEEP", true, false, true, 8, 30, 35, "Raimon", true);
        const ntr::SaveSummary sd = ntr::read_save_data(ie1_deleted.data(), ie1_deleted.size());
        expect(sd.valid && sd.empty && !sd.unknown, "EU IE1 real header[0x24]==0 reports empty");

        // EU IE2 real header active, bad CRC, deleted, and synthetic header.
        const auto ie2_active = make_eu_save("INAZUMA2_12_EU", "BEEF", true, true, true, 12, 55, 60, "0123456789ABCDEF", true);
        const ntr::SaveSummary s2 = ntr::read_save_data(ie2_active.data(), ie2_active.size());
        expect(s2.valid && !s2.empty && !s2.unknown && s2.chapter == 10 && s2.finished && s2.level == 55,
               "EU IE2 real header active + story finished");
        expect(std::strcmp(s2.team, "0123456789ABCDEF") == 0, "EU IE2 copies exactly 16 team bytes");

        const auto ie2_bad = make_eu_save("INAZUMA2_12_EU", "BEBF", true, true, true, 3, 10, 12, "Raimon", false);
        const ntr::SaveSummary s2b = ntr::read_save_data(ie2_bad.data(), ie2_bad.size());
        expect(s2b.valid && s2b.empty && s2b.unknown, "EU IE2 bad CRC -> unknown");

        const auto ie2_deleted = make_eu_save("INAZUMA2_12_EU", "BEEF", true, false, true, 3, 10, 12, "Raimon", true);
        const ntr::SaveSummary s2d = ntr::read_save_data(ie2_deleted.data(), ie2_deleted.size());
        expect(s2d.valid && s2d.empty && !s2d.unknown, "EU IE2 real header[0x24]==0 -> empty");

        const auto ie2_synth = make_eu_save("INAZUMA2_12_EU", "BEEF", false, false, true, 6, 22, 24, "Raimon", true);
        const ntr::SaveSummary s2s = ntr::read_save_data(ie2_synth.data(), ie2_synth.size());
        expect(s2s.valid && !s2s.empty && !s2s.unknown && s2s.chapter == 6,
               "EU IE2 synthetic header (0x18=0, 0x24=0) stays backward compatible");

        const auto ie2_never = make_eu_save("INAZUMA2_12_EU", "BEEF", true, true, false, 0, 0, 0, nullptr, true);
        const ntr::SaveSummary s2n = ntr::read_save_data(ie2_never.data(), ie2_never.size());
        expect(s2n.valid && s2n.empty && !s2n.unknown, "EU IE2 all-0xFF summary block -> empty");
    }

    // 11. IE3 DS ("INAZUMA_ELEVEN3") must not be treated as YEEJ.
    {
        std::vector<uint8_t> ie3(ntr::kSaveDataSize, 0x00);
        std::memcpy(ie3.data() + 4, "INAZUMA_ELEVEN3", 16);
        const ntr::SaveSummary s = ntr::read_save_data(ie3.data(), ie3.size());
        expect(s.valid && s.empty && !s.unknown, "INAZUMA_ELEVEN3 stays on IE3 path");
    }
}

void run_achievements_yeej_case(const std::string& base_dir, const std::string& save_path, const std::string& mode) {
    g_base_path = base_dir;
    g_stem = "ie1jp";
    const std::vector<uint8_t> endo = {0x89, 0x7E, 0x93, 0xB0};
    const std::vector<uint8_t> area = {0x89, 0xCD, 0x90, 0xEC, 0x95, 0x7E};

    if (mode == "slot1") {
        const YeejSlotSpec slots[3] = {
            {true, true, 1, 7200, 2, 10, 16, endo, area, true},
            {},
            {},
        };
        g_backup = make_yeej_save(slots);
    } else if (mode == "slot2") {
        const YeejSlotSpec slots[3] = {
            {},
            {true, true, 1, 10800, 3, 10, 16, endo, area, true},
            {},
        };
        g_backup = make_yeej_save(slots);
    } else if (mode == "slot2_deleted1") {
        const YeejSlotSpec slots[3] = {
            {false, true, 50, 999999, 10, 80, 90, {'O', 'L', 'D'}, area, true},
            {true, true, 1, 1200, 1, 5, 8, endo, area, true},
            {},
        };
        g_backup = make_yeej_save(slots);
    } else if (mode == "slot3") {
        const YeejSlotSpec slots[3] = {
            {},
            {},
            {true, true, 2, 14400, 4, 10, 16, endo, area, true},
        };
        g_backup = make_yeej_save(slots);
    } else if (mode == "all_deleted") {
        const YeejSlotSpec slots[3] = {
            {false, true, 5, 7200, 5, 25, 20, endo, area, true},
            {false, true, 6, 9000, 6, 30, 22, endo, area, true},
            {},
        };
        g_backup = make_yeej_save(slots);
    } else {
        std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
        ++g_failures;
        return;
    }

    ntr::achievements_init(save_path);
    std::string boot_unlocked;
    while (const ntr::Achievement* a = ntr::achievements_take_unlocked()) {
        if (!boot_unlocked.empty()) boot_unlocked += ",";
        boot_unlocked += a->id;
    }

    // For slot2_deleted1, also test saving live progress into Slot 2 during play.
    std::string live_unlocked;
    if (mode == "slot2_deleted1") {
        const YeejSlotSpec updated[3] = {
            {false, true, 50, 999999, 10, 80, 90, {'O', 'L', 'D'}, area, true},
            {true, true, 2, 7200, 2, 10, 16, endo, area, true},
            {},
        };
        g_backup = make_yeej_save(updated);
        ntr::achievements_game_saved();
        for (int f = 0; f < 35; ++f) ntr::achievements_frame();
        while (const ntr::Achievement* a = ntr::achievements_take_unlocked()) {
            if (!live_unlocked.empty()) live_unlocked += ",";
            live_unlocked += a->id;
        }
    }

    ntr::achievements_shutdown();
    std::printf("mode=%s boot=%s live=%s count=%d discord=%d ch=%d empty=%d\n", mode.c_str(), boot_unlocked.c_str(),
                live_unlocked.c_str(), ntr::achievements().unlocked_count(), g_discord_updates, g_last_discord.chapter,
                g_last_discord.empty ? 1 : 0);
}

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
void discord_save_changed(const SaveSummary& s) {
    g_last_discord = s;
    ++g_discord_updates;
}
// The speedrun timer (speedrun_game.cpp) is not part of this test.
void speedrun_save_changed(const SaveSummary&) {}
void speedrun_assist(const char*) {}
void speedrun_shutdown() {}

}  // namespace ntr

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "--unit") == 0) {
        run_unit_tests();
        if (g_failures == 0) std::printf("ok\n");
        return g_failures ? 1 : 0;
    }
    if (argc >= 5 && std::strcmp(argv[1], "--ach-yeej") == 0) {
        run_achievements_yeej_case(argv[2], argv[3], argv[4]);
        return g_failures ? 1 : 0;
    }
    std::fprintf(stderr, "usage: %s --unit | --ach-yeej <base_dir> <save_path> <mode>\n", argv[0]);
    return 2;
}
