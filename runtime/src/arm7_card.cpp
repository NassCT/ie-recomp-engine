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
//
// Native saves (save_store.h): from the moment the game's own save routine starts
// (hle_save_commit), the writes stay in the buffer and the file is written once the save is
// complete, so the file never holds half a save.
//
// Our own save (runtime/game/save_vault.h), the default for IE1 and IE2: the functions of the
// game that talk to the chip (SaveChip_Read, SaveChip_Write..., config/<game>/hle.tsv) are
// answered here directly, without the CARD library, its thread and the chip's requests. The game
// hands over the whole save in one buffer, filled at one moment; it goes to our own file
// (.iesave), and to the .sav beside it. NTR_SAVE_FORMAT=chip goes back to the imitated chip and
// the .sav alone. A game whose functions are not hooked (YEEJ) keeps the chip, but its save is
// kept in the same files.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include <ntr/module_abi.h>  // NTR_ENGINE_VERSION
#include <ntr/runtime.h>

#include "../game/save_vault.h"
#include "pxi.h"
#include "runtime.h"
#include "station.h"
#include "save_store.h"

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
std::optional<game::SaveVault> g_vault;  // our own save; none with NTR_SAVE_FORMAT=chip
std::atomic<uint64_t> g_backup_writes{0};  // complete writes of the save file (card_save_writes)
// Complete saves in the save file (card_saves_complete): one per native commit once the game's
// save routine has been seen, else one per write of the file, as before native saves.
std::atomic<uint64_t> g_complete_saves{0};
std::atomic<uint64_t> g_failed_writes{0};  // card_saves_failed
std::atomic<bool> g_unwritten{false};  // card_save_unwritten
std::atomic<bool> g_guest_refused{false};  // card_save_guest_refused: latest save refused before disk
bool g_save_lost = false;  // card_save_lost
bool g_memory_only = false;  // card_keep_in_memory
std::atomic<bool> g_native_seen{false};  // a hooked save routine ran this session

uint8_t& backup_at(uint32_t offset) { return g_backup[offset % kBackupSize]; }

// Copies the backup to a fresh .bak before the first write of the session.
void keep_previous_save(const fs::path& file) {
    static bool done = false;
    if (done) return;
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        done = true;
        return;
    }
    fs::path copy = file;
    copy += ".bak";
    // Beside it first: on a full disk the older .bak stays whole, and the next write tries again.
    fs::path fresh = copy;
    fresh += ".tmp";
    fs::copy_file(file, fresh, fs::copy_options::overwrite_existing, ec);
    if (!ec) fs::rename(fresh, copy, ec);
    done = !ec;
    if (!ec) return;
    NTR_LOG("[card] could not keep %s: %s\n", utf8_string(copy).c_str(), ec.message().c_str());
    std::error_code gone;
    fs::remove(fresh, gone);
}

// Writes the whole backup (raw, as on the chip) to its file. The data goes to a
// temporary file first and is renamed over the old one, so a crash leaves either save
// intact.
bool write_backup_file(const fs::path& file, const std::vector<uint8_t>& data) {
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
        return false;
    }
    return true;
}

// The same for our own save: the .iesave, the .sav, then the history of a complete save.
bool write_vault(const std::vector<uint8_t>& data, const std::optional<SaveCommit>& done) {
    keep_previous_save(g_backup_file);
    game::SaveInfo info;
    info.saved_at = save_time_text(done ? done->unix_seconds : int64_t(std::time(nullptr)));
    info.saved_by = done ? save_commit_kind_name(done->kind) : "chip";
    info.engine = NTR_ENGINE_VERSION;
    std::string error;
    const bool ok = g_vault->commit(data, info, error);
    if (!error.empty()) NTR_LOG("[save] %s\n", error.c_str());
    if (ok) g_backup_writes.fetch_add(1, std::memory_order_release);
    if (ok && done) {
        error.clear();
        std::string name = save_history_name(*done);
        name.resize(name.size() - 4);  // without ".sav"
        const std::vector<std::string> copies = g_vault->keep_copy(name, save_history_keep(), error);
        if (error.empty()) error = save_store_index(g_backup_file, data, *done, copies);
        if (!error.empty()) NTR_LOG("[save] history: %s\n", error.c_str());
    }
    return ok;
}

// The thread that writes the save file: the newest backup waits in `pending` (an older one
// not written yet is replaced). A complete save (`commit`) also goes to the history
// (save_store_commit). Never freed: the detached thread may outlive static destructors.
struct SaveWriter {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<uint8_t> pending;
    fs::path file;
    std::optional<SaveCommit> commit;
    // The save the disk refused (full, unplugged...), kept to be written again (retry).
    std::vector<uint8_t> refused;
    std::optional<SaveCommit> refused_commit;
    uint64_t cancel_gen = 0;  // bumped when a newer save is refused before reaching disk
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
            const std::optional<SaveCommit> done = commit;
            const uint64_t my_cancel = cancel_gen;
            commit.reset();
            has_pending = false;
            writing = true;
            guard.unlock();
            const bool written = g_vault ? write_vault(data, done) : write_backup_file(to, data);
            if (written && (done || !g_native_seen.load(std::memory_order_acquire))) {
                g_complete_saves.fetch_add(1, std::memory_order_release);
            }
            if (!written) g_failed_writes.fetch_add(1, std::memory_order_release);
            if (written && done && !g_vault) {
                const std::string error = save_store_commit(to, data, *done, save_history_keep());
                if (!error.empty()) NTR_LOG("[save] history: %s\n", error.c_str());
            }
            guard.lock();
            if (my_cancel == cancel_gen) {
                if (written) {
                    g_unwritten.store(false, std::memory_order_release);
                    g_guest_refused.store(false, std::memory_order_release);
                    refused.clear();
                    refused_commit.reset();
                } else {
                    g_guest_refused.store(false, std::memory_order_release);
                    g_unwritten.store(true, std::memory_order_release);
                    refused = std::move(data);
                    refused_commit = done;
                    if (has_pending && !commit) commit = done;  // the newer data completes the same save
                }
            }
            writing = false;
            changed.notify_all();
        }
    }

    void submit(const fs::path& to, const std::vector<uint8_t>& data, const std::optional<SaveCommit>& done) {
        std::lock_guard guard(lock);
        pending = data;
        file = to;
        if (done) commit = done;  // a later plain write keeps the commit of the same data
        else if (!commit) commit = refused_commit;
        has_pending = true;
        if (!started) {
            started = true;
            std::thread([this] { run(); }).detach();
        }
        changed.notify_all();
    }

    // A newer save was refused before reaching disk: drop any older queued or disk-refused save so
    // a retry cannot run, and an in-flight older write cannot clear g_unwritten or overwrite refused.
    void cancel_pending() {
        std::lock_guard guard(lock);
        cancel_gen++;
        pending.clear();
        commit.reset();
        refused.clear();
        refused_commit.reset();
        has_pending = false;
        g_guest_refused.store(true, std::memory_order_release);
        g_unwritten.store(true, std::memory_order_release);
    }

    // The refused save once more, unless a newer one is on its way.
    void retry() {
        std::lock_guard guard(lock);
        if (has_pending || writing || refused.empty() || g_guest_refused.load(std::memory_order_acquire)) return;
        pending = std::move(refused);
        refused.clear();
        commit = refused_commit;
        refused_commit.reset();
        has_pending = true;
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
SaveTransaction g_save;                  // the game's save routine in progress (save_store.h)
std::optional<SaveCommit> g_commit;      // the complete save the next file write carries
SaveCommitKind g_save_kind = SaveCommitKind::Game;  // the outermost save routine running

void commit_save(SaveCommitKind kind) {
    g_backup_dirty = true;
    g_commit = SaveCommit{kind, g_save.commits(), int64_t(std::time(nullptr))};
    NTR_LOG("[save] %s save complete (commit %llu)\n", save_commit_kind_name(kind),
            static_cast<unsigned long long>(g_save.commits()));
    session_game_saved();
    achievements_save_complete();
}

// A write of the backup: the file follows at the end of the frame, or once the game's save
// routine has returned. `saved`: a write of the game's data (not an erase).
void write_backup_file(bool saved = false) {
    if (g_backup_file.empty()) return;
    static const bool at_exit = std::atexit(card_flush) == 0;  // any exit waits for the file
    (void)at_exit;
    if (!g_save.write()) return;  // waits for the commit
    g_backup_dirty = true;
    if (saved) {
        session_game_saved();
        achievements_game_saved();
    }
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
            write_backup_file(true);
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

void show_loaded_save(const std::string& shown) {
    NTR_LOG("[card] loaded save %s\n", shown.c_str());
    // The session line names the save relative to the data directory when it is inside.
    std::error_code ec;
    fs::path rel = fs::relative(g_backup_file, fs_path(host_data_path()), ec);
    const bool inside = !ec && !rel.empty() && utf8_string(*rel.begin()) != "..";
    session_info("save", inside ? utf8_string(rel) : shown);
}

}  // namespace

// Only the protocol state is saved: the backup memory stays out of savestates, so
// loading one never rolls the player's save back.
// A save routine open when the state is loaded is forgotten: the restored fibers end their
// own (SaveTransaction::end ignores a routine it did not see begin).
void card_state(StateIo& io) {
    io.section("CARD");
    io.value(g_arg_block);
    io.value(g_next_is_block);
    if (io.loading()) g_save.reset();
}

// SaveFile_Write and SaveFile_Update (config/<game>/hle.tsv): the game's own save routines.
// The chip's writes from the start of the routine reach the file together (card_frame).
namespace {
void save_routine(Cpu& c, GuestFn orig, SaveCommitKind kind) {
    g_native_seen.store(true, std::memory_order_release);
    if (!g_save.open()) g_save_kind = kind;
    g_save.begin();
    orig(c);
    g_save.end();
    if (g_vault && g_save.finish()) commit_save(g_save_kind);
}
}  // namespace

// The game's own chip functions (its SaveChip class: r0 the object, r1 the offset, r2 the size, r3
// the buffer, 1 in r0 when it worked), answered from the save in memory. Nothing of the CARD
// library runs, so its last result stays what the start of the game left: no error.
void hle_save_chip_present(Cpu& c, GuestFn orig) {
    if (!g_vault) return orig(c);
    c.r[0] = 1;
}

void hle_save_chip_done(Cpu& c, GuestFn orig) { hle_save_chip_present(c, orig); }

void hle_save_chip_read(Cpu& c, GuestFn orig) {
    if (!g_vault) return orig(c);
    const uint32_t at = c.r[1], size = c.r[2], to = c.r[3];
    for (uint32_t i = 0; i < size; i++) wr8(to + i, backup_at(at + i));
    c.r[0] = 1;
}

void hle_save_chip_write(Cpu& c, GuestFn orig) {
    if (!g_vault) return orig(c);
    const uint32_t at = c.r[1], size = c.r[2], from = c.r[3];
    for (uint32_t i = 0; i < size; i++) backup_at(at + i) = rd8(from + i);
    if (at != 0) game_layer_check_save(g_backup);
    write_backup_file(true);
    c.r[0] = 1;
}

void hle_save_commit(Cpu& c, GuestFn orig) { save_routine(c, orig, SaveCommitKind::Game); }
void hle_save_commit_update(Cpu& c, GuestFn orig) { save_routine(c, orig, SaveCommitKind::Update); }

void arm7_card_init(const std::string& save_path) {
    g_backup_file = save_path.empty() ? default_backup_file() : fs_path(save_path);
    const std::string shown = utf8_string(g_backup_file);
    const char* format = std::getenv("NTR_SAVE_FORMAT");
    g_vault.reset();
    if (!format || std::string(format) != "chip") g_vault.emplace(g_backup_file);
    bool loaded = false;
    std::error_code there_ec;
    const bool there = fs::exists(g_backup_file, there_ec);
    if (g_vault) {
        game::SaveVault::Opened opened = g_vault->open();
        for (const std::string& note : opened.notes) NTR_LOG("[save] %s\n", note.c_str());
        loaded = opened.source != game::SaveVault::Source::None;
        NTR_LOG("[save] %s: %s\n", shown.c_str(), game::source_name(opened.source));
        if (loaded) {
            g_backup = std::move(opened.image);
            show_loaded_save(shown);
        } else {
            g_backup.assign(kBackupSize, 0xFF);
            session_info("save", "new game");
        }
    } else if (FILE* file = open_file(g_backup_file, "rb")) {
        std::vector<uint8_t> buf(kBackupSize, 0xFF);
        const size_t got = std::fread(buf.data(), 1, buf.size(), file);
        std::fclose(file);
        if (got == kBackupSize) {
            g_backup = std::move(buf);
            loaded = true;
            show_loaded_save(shown);
        } else {
            g_backup.assign(kBackupSize, 0xFF);
            NTR_LOG("[card] save %s is truncated (%zu of %u bytes): new game\n", shown.c_str(), got, kBackupSize);
            session_info("save", "new game");
        }
    } else {
        NTR_LOG("[card] no save at %s: new game\n", shown.c_str());
        session_info("save", "new game");
    }
    g_save_lost = there && !loaded;
    if (g_vault && loaded) station_guest_board(g_backup, shown);
    replay_initial_save(g_backup, loaded);
    achievements_init(utf8_string(g_backup_file));
    pxi_register_service(kCardTag, on_card_word);
}

const std::vector<uint8_t>& card_save_data() { return g_backup; }

void card_keep_in_memory(bool on) { g_memory_only = on; }

void card_set_image(std::vector<uint8_t> image) {
    image.resize(kBackupSize, 0xFF);
    g_backup = std::move(image);
    g_backup_dirty = false;
    g_save_lost = false;
    g_commit.reset();
}

uint64_t card_save_writes() { return g_backup_writes.load(std::memory_order_acquire); }
uint64_t card_saves_complete() { return g_complete_saves.load(std::memory_order_acquire); }
uint64_t card_saves_failed() { return g_failed_writes.load(std::memory_order_acquire); }

bool card_save_unwritten() { return g_unwritten.load(std::memory_order_acquire); }

bool card_save_guest_refused() { return g_guest_refused.load(std::memory_order_acquire); }

bool card_save_lost() { return g_save_lost; }

std::string card_save_path() { return g_backup_file.empty() ? std::string() : utf8_string(g_backup_file); }

void card_retry_save() {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point last;
    if (!card_save_unwritten() || card_save_guest_refused()) return;
    const Clock::time_point now = Clock::now();
    if (now - last < std::chrono::seconds(5)) return;
    last = now;
    save_writer().retry();
}

void card_frame() {
    switch (g_save.frame()) {
        case SaveTransaction::Frame::Commit:
            commit_save(g_save_kind);
            break;
        case SaveTransaction::Frame::Forced:
            NTR_LOG("[save] the game's save is still open after %u frames: written as it is\n",
                    SaveTransaction::kMaxOpenFrames);
            commit_save(SaveCommitKind::Forced);
            break;
        case SaveTransaction::Frame::Nothing:
            break;
    }
    if (!g_backup_dirty) {
        card_retry_save();
        return;
    }
    g_backup_dirty = false;
    if (g_memory_only) {
        g_backup_writes.fetch_add(1, std::memory_order_release);
        if (g_commit || !g_native_seen.load(std::memory_order_acquire)) g_complete_saves.fetch_add(1, std::memory_order_release);
        g_commit.reset();
        return;
    }
    const std::vector<uint8_t> to_write = station_guest_saved(g_backup);  // the train's guest stays in memory
    if (to_write.empty()) {
        g_failed_writes.fetch_add(1, std::memory_order_release);
        save_writer().cancel_pending();
        g_commit.reset();
        return;
    }
    save_writer().submit(g_backup_file, to_write, g_commit);
    g_commit.reset();
}

bool card_save_pending() { return g_save.pending(); }

// At exit, a save the game was still writing stays out of the file: the last complete one
// is kept (a DS switched off at that moment would have lost it).
void card_flush() {
    if (g_save.pending()) NTR_LOG("[save] closed during a save: the last complete save is kept\n");
    card_frame();
    save_writer().wait();
    if (!card_save_unwritten()) return;
    if (card_save_guest_refused()) {
        NTR_LOG("[save] closed without the last save: the guest could not be removed safely\n");
        return;
    }
    save_writer().retry();  // the last chance of a save the disk refused
    save_writer().wait();
    if (card_save_unwritten()) NTR_LOG("[save] closed without the last save: the disk refused it\n");
}

}  // namespace ntr
