// High-level ARM7 card service on PXI tag 11: the cartridge's backup memory (the game's
// save), kept in a 64 KiB buffer mirrored to a file.
//
// The game saves in many small writes (IE2: about 130 page programs in one frame); the file
// is written once per frame that had writes (card_frame), on a thread of its own: writing
// and renaming the whole file for each page took 100 ms of one frame here, more on Windows,
// and the sound ran out meanwhile. card_flush waits for the file at exit.
//
// NitroSDK protocol: request 0 announces that the next word is the address of the shared
// CARDiCommandArg block (0x60 bytes). Every other word is a request id. Its arguments
// sit in the block (+0x0C source, +0x10 destination, +0x14 length); the result goes to
// +0x00 and the request is acknowledged on tag 11 with the error bit set.
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#include <ntr/runtime.h>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kCardTag = 11;
constexpr uint32_t kBackupSize = 0x10000;  // 512 Kbit EEPROM, as CARD_IdentifyBackup(0x1001) says

// Offsets in the shared CARDiCommandArg block.
constexpr uint32_t kArgResult = 0x00, kArgSrc = 0x0C, kArgDst = 0x10, kArgLen = 0x14;

// CARD request ids.
constexpr uint32_t kReqInit = 0;
constexpr uint32_t kReqIdentify = 2;
constexpr uint32_t kReqReadId = 3;
constexpr uint32_t kReqReadBackup = 6;
constexpr uint32_t kReqWriteBackup = 7;
constexpr uint32_t kReqProgramBackup = 8;
constexpr uint32_t kReqVerifyBackup = 9;
constexpr uint32_t kReqErasePage = 10;
constexpr uint32_t kReqEraseSector = 11;
constexpr uint32_t kReqEraseChip = 12;
constexpr uint32_t kReqReadStatus = 13;
constexpr uint32_t kReqWriteStatus = 14;

// CARD_RESULT_* values.
constexpr uint32_t kResultOk = 0;
constexpr uint32_t kResultUnsupported = 3;
constexpr uint32_t kResultMismatch = 5;  // CARD_RESULT_ERROR

uint32_t g_arg_block = 0;      // guest address of CARDiCommandArg
bool g_next_is_block = false;  // the last word was request 0
std::vector<uint8_t> g_backup(kBackupSize, 0xFF);
fs::path g_backup_file;
std::atomic<uint64_t> g_backup_writes{0};  // complete writes of the save file (card_save_writes)

uint8_t& backup_at(uint32_t offset) { return g_backup[offset % kBackupSize]; }

// Copies the backup to a fresh .bak before the first write of the session.
void keep_previous_save(const fs::path& file) {
    static bool done = false;
    if (done) return;
    done = true;
    std::error_code ec;
    if (!fs::exists(file, ec)) return;
    fs::path copy = file;
    copy += ".bak";
    fs::copy_file(file, copy, fs::copy_options::overwrite_existing, ec);
    if (ec) NTR_LOG("[card] could not keep %s: %s\n", utf8_string(copy).c_str(), ec.message().c_str());
}

// Writes the whole backup (raw, as on the chip) to its file. The data goes to a
// temporary file first and is renamed over the old one, so a crash leaves either save
// intact.
void write_backup_file(const fs::path& file, const std::vector<uint8_t>& data) {
    std::error_code ec;
    // A bare name such as NTR_SAVE=test.sav has no parent to create.
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    keep_previous_save(file);
    fs::path tmp = file;
    tmp += ".tmp";
    bool ok = false;
    if (FILE* out = open_file(tmp, "wb")) {
        const size_t wrote = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), out);
        const bool flushed = std::fflush(out) == 0;
        const bool closed = std::fclose(out) == 0;
        ok = wrote == data.size() && flushed && closed;
    }
    if (ok) fs::rename(tmp, file, ec);
    if (ok && !ec) g_backup_writes.fetch_add(1, std::memory_order_release);
    if (!ok || ec) {
        NTR_LOG("[card] could not write %s: %s\n", utf8_string(file).c_str(),
                ok ? ec.message().c_str() : "incomplete write");
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
    }
}

// The thread that writes the save file: the newest backup waits in `pending` (an older one
// not written yet is replaced). Never freed: the detached thread may outlive static destructors.
struct SaveWriter {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<uint8_t> pending;
    fs::path file;
    bool has_pending = false;
    bool writing = false;
    bool started = false;

    void run() {
        std::unique_lock guard(lock);
        for (;;) {
            changed.wait(guard, [this] { return has_pending; });
            std::vector<uint8_t> data;
            data.swap(pending);
            const fs::path to = file;
            has_pending = false;
            writing = true;
            guard.unlock();
            write_backup_file(to, data);
            guard.lock();
            writing = false;
            changed.notify_all();
        }
    }

    void submit(const fs::path& to, const std::vector<uint8_t>& data) {
        std::lock_guard guard(lock);
        pending = data;
        file = to;
        has_pending = true;
        if (!started) {
            started = true;
            std::thread([this] { run(); }).detach();
        }
        changed.notify_all();
    }

    void wait() {
        std::unique_lock guard(lock);
        changed.wait(guard, [this] { return !has_pending && !writing; });
    }
};

SaveWriter& save_writer() {
    static SaveWriter* writer = new SaveWriter;
    return *writer;
}

bool g_backup_dirty = false;  // written by the game since the last card_frame

// A write of the backup: the file follows at the end of the frame.
void write_backup_file() {
    if (g_backup_file.empty()) return;
    static const bool at_exit = std::atexit(card_flush) == 0;  // any exit waits for the file
    (void)at_exit;
    g_backup_dirty = true;
}

uint32_t run_request(uint32_t req) {
    const uint32_t src = rd32(g_arg_block + kArgSrc);
    const uint32_t dst = rd32(g_arg_block + kArgDst);
    const uint32_t len = rd32(g_arg_block + kArgLen);
    switch (req) {
        case kReqIdentify:
        case kReqReadStatus:
        case kReqWriteStatus:
            return kResultOk;
        case kReqReadBackup:
            for (uint32_t i = 0; i < len; i++) wr8(dst + i, backup_at(src + i));
            return kResultOk;
        case kReqWriteBackup:
        case kReqProgramBackup:
            for (uint32_t i = 0; i < len; i++) backup_at(dst + i) = rd8(src + i);
            write_backup_file();
            session_game_saved();
            achievements_game_saved();
            return kResultOk;
        case kReqVerifyBackup:
            for (uint32_t i = 0; i < len; i++) {
                if (backup_at(dst + i) != rd8(src + i)) return kResultMismatch;
            }
            return kResultOk;
        case kReqErasePage:
        case kReqEraseSector:
            for (uint32_t i = 0; i < len; i++) backup_at(dst + i) = 0xFF;
            write_backup_file();
            return kResultOk;
        case kReqEraseChip:
            g_backup.assign(kBackupSize, 0xFF);
            write_backup_file();
            return kResultOk;
        case kReqReadId:  // not answered by this driver
        default: {
            static LogCap cap;
            if (cap.allow("[card]", "unsupported request")) NTR_LOG("[card] unsupported request %u\n", req);
            return kResultUnsupported;
        }
    }
}

void on_card_word(uint32_t word, bool) {
    if (g_next_is_block) {
        g_next_is_block = false;
        g_arg_block = word;
        wr32(g_arg_block + kArgResult, kResultOk);
        pxi_reply(kCardTag, 0, true);
        return;
    }
    if (word == kReqInit) {
        g_next_is_block = true;
        return;
    }
    const uint32_t result = run_request(word);
    static const bool log_card = std::getenv("NTR_LOG_CARD") != nullptr;
    if (log_card) {
        NTR_LOG("[card] request %u src %08X dst %08X len %X -> %u\n", word, rd32(g_arg_block + kArgSrc),
                rd32(g_arg_block + kArgDst), rd32(g_arg_block + kArgLen), result);
    }
    wr32(g_arg_block + kArgResult, result);
    pxi_reply(kCardTag, word, true);
}

// The default save file: saves/<[game] save> under the data directory. A save left by
// older builds in ./saves/boej.sav is copied there once. The version's own save
// (saves/ie2firestorm.sav) is read under its older name (saves/ie2.sav) while only that
// one exists.
fs::path default_backup_file() {
    std::string name = host_config().get("game", "save");
    const bool plain_name = !name.empty() && name != "." && name != ".." &&
                            name.find_first_of("/\\:") == std::string::npos;
    if (!plain_name) {
        if (!name.empty()) {
            NTR_LOG("[card] [game] save = %s is not a file name in saves/: using %s.sav\n", name.c_str(), file_stem());
        }
        name = std::string(file_stem()) + ".sav";
    }
    const std::string data_dir = host_data_path();
    const fs::path saves = fs_path(data_dir.empty() ? "." : data_dir) / "saves";
    fs::path file = saves / fs_path(name);
    if (name == std::string(file_stem()) + ".sav") file = fs_path(player_file(utf8_string(saves) + "/", ".sav"));
    const fs::path legacy = fs_path("saves") / "boej.sav";
    std::error_code ec;
    if (name == "boej.sav" && !fs::exists(file, ec) && fs::exists(legacy, ec)) {
        fs::create_directories(file.parent_path(), ec);
        std::error_code copy_ec;
        if (fs::copy_file(legacy, file, copy_ec) && !copy_ec) {
            std::error_code abs_ec;
            const fs::path abs = fs::absolute(legacy, abs_ec);
            NTR_LOG("[card] copied the save from %s\n", utf8_string(abs_ec ? legacy : abs).c_str());
        } else {
            NTR_LOG("[card] could not copy the save from %s: %s\n", utf8_string(legacy).c_str(),
                    copy_ec.message().c_str());
        }
    }
    return file;
}

}  // namespace

// Only the protocol state is saved: the backup memory stays out of savestates, so
// loading one never rolls the player's save back.
void card_state(StateIo& io) {
    io.section("CARD");
    io.value(g_arg_block);
    io.value(g_next_is_block);
}

void arm7_card_init(const std::string& save_path) {
    g_backup_file = save_path.empty() ? default_backup_file() : fs_path(save_path);
    const std::string shown = utf8_string(g_backup_file);
    FILE* file = open_file(g_backup_file, "rb");
    bool loaded = false;
    if (file) {
        std::vector<uint8_t> buf(kBackupSize, 0xFF);
        const size_t got = std::fread(buf.data(), 1, buf.size(), file);
        std::fclose(file);
        if (got == kBackupSize) {
            g_backup = std::move(buf);
            loaded = true;
            NTR_LOG("[card] loaded save %s\n", shown.c_str());
            // The session line names the save relative to the data directory when it is inside.
            std::error_code ec;
            fs::path rel = fs::relative(g_backup_file, fs_path(host_data_path()), ec);
            const bool inside = !ec && !rel.empty() && utf8_string(*rel.begin()) != "..";
            session_info("save", inside ? utf8_string(rel) : shown);
        } else {
            g_backup.assign(kBackupSize, 0xFF);
            NTR_LOG("[card] save %s is truncated (%zu of %u bytes): new game\n", shown.c_str(), got, kBackupSize);
            session_info("save", "new game");
        }
    } else {
        NTR_LOG("[card] no save at %s: new game\n", shown.c_str());
        session_info("save", "new game");
    }
    replay_initial_save(g_backup, loaded);
    achievements_init(utf8_string(g_backup_file));
    pxi_register_service(kCardTag, on_card_word);
}

const std::vector<uint8_t>& card_save_data() { return g_backup; }

uint64_t card_save_writes() { return g_backup_writes.load(std::memory_order_acquire); }

std::string card_save_path() { return g_backup_file.empty() ? std::string() : utf8_string(g_backup_file); }

void card_frame() {
    if (!g_backup_dirty) return;
    g_backup_dirty = false;
    save_writer().submit(g_backup_file, g_backup);
}

void card_flush() {
    card_frame();
    save_writer().wait();
}

}  // namespace ntr
