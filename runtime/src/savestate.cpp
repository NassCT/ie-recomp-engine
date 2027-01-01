// Savestates (numbered slots in <data>/savestates/<stem>-slot<N>.state) and rewind.
//
// Saving the guest is not enough. Translated code runs the game's threads and tasks on
// fibers, and their host stacks hold the guest call chains, so the fiber stacks are part
// of the state (fiber.cpp) and come back at the same addresses on load. That is only
// valid for the very same executable, with the same mods: the file carries a fingerprint of
// all that and other builds refuse it. Where the executable loads elsewhere at each run
// (Android), the stacks' pointers into it are moved on load (fiber_state).
//
// The work happens on the main fiber while every game fiber is parked. A request from
// the host sets a flag; the running game fiber notices it in poll() and switches to the
// main fiber (savestate_poll), which saves or loads and then resumes whichever game fiber
// the (possibly loaded) state says was running. Between poll() and the switch no host
// frame keeps a heap pointer, since heap addresses differ from one run to the next.
//
// Rewind keeps states in memory, captured every few frames. Only the newest is stored
// whole; each older one is stored as the XOR against its successor with runs of equal
// 8-byte words skipped, which makes unchanged memory almost free. Stepping back loads the
// newest, then rebuilds and loads the older ones one by one. Rewind states are light
// (StateIo::light): instead of the 3D frame on screen at the chosen resolution (20 MB at x10),
// they keep the list of polygons it was drawn from, and loading one draws it again. Savestate
// files are unchanged.
//
// File layout (little endian): "IE3STATE", u32 version, u32 0, u64 build fingerprint,
// u64 save time (Unix seconds), u64 payload size, u64 FNV-1a of the payload, payload.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <functional>
#include <system_error>
#include <utility>

#include <ntr/registry.h>
#include <ntr/runtime.h>

#include "fiber.h"
#include "match_brain.h"
#include "pxi.h"
#include "runtime.h"
#include "sky_look.h"
#include "tournament.h"

namespace ntr {

bool g_savestate_pending = false;
std::string g_savestate_message;
bool g_savestate_loaded = false;

namespace {

constexpr char kFileMagic[8] = {'I', 'E', '3', 'S', 'T', 'A', 'T', 'E'};
constexpr uint32_t kFileVersion = 4;  // 2: the image's place in the fiber section; 3: the wireless
constexpr size_t kFileHeaderBytes = 48;
constexpr uint64_t kMaxStatePayload = uint64_t(64) << 20;  // 64 MiB
// Header field offsets.
constexpr size_t kHdrVersion = 8, kHdrBuild = 16, kHdrTime = 24, kHdrSize = 32, kHdrHash = 40;

bool to_local_time(std::time_t when, std::tm& out) {
#ifdef _WIN32
    return localtime_s(&out, &when) == 0;
#else
    return localtime_r(&when, &out) != nullptr;
#endif
}

// What the main fiber has to do at the next hand-over.
enum class Request { None, Save, Load, RewindCapture, RewindStep, GoalReplayBegin, GoalReplaySync, GoalReplayEnd, FreshKeep, FreshLoad, MomentKeep, MomentLoad };
Request g_request = Request::None;
int g_request_slot = 1;

Fiber* g_main_fiber = nullptr;
Fiber* g_resume_fiber = nullptr;  // game fiber to switch back to

// 64-bit FNV-1a.
class Fnv1a {
public:
    void bytes(const void* data, size_t n) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; i++) value_ = (value_ ^ p[i]) * 0x100000001B3ull;
    }
    void u64(uint64_t v) { bytes(&v, sizeof v); }
    uint64_t value() const { return value_; }

private:
    uint64_t value_ = 0xCBF29CE484222325ull;
};

uint64_t fnv1a(const std::vector<uint8_t>& data) {
    Fnv1a h;
    h.bytes(data.data(), data.size());
    return h.value();
}

// Fingerprint of this build and process layout: compile time of this file, format
// version, offsets of the code saved stacks return into, the recompiled function
// tables, where fiber stacks live, the size of the CPU state and the active mods.
uint64_t build_fingerprint() {
    static const char kCompiled[] = __DATE__ " " __TIME__;
    Fnv1a h;
    h.bytes(kCompiled, sizeof kCompiled);
    h.u64(kFileVersion);
    // Code and tables by their offset in the game's image, which may be loaded elsewhere in
    // another run (fiber_state moves the saved pointers).
    const uintptr_t image = fiber_image_base();
    h.u64(uintptr_t(&poll) - image);
    h.u64(uintptr_t(&savestate_poll) - image);
    h.u64(uintptr_t(&fiber_switch) - image);
    h.u64(uintptr_t(kRecompModules) - image);
    for (const ModuleEntry* m = kRecompModules; m != kRecompModules + kRecompModuleCount; ++m) {
        h.u64(m->count);
        if (m->count == 0) continue;
        h.u64(uintptr_t(m->funcs[0].fn) - image);
        h.u64(uintptr_t(m->funcs[m->count - 1].fn) - image);
    }
    h.u64(fiber_region());
    h.u64(sizeof(Cpu));
    h.u64(mods_fingerprint());  // modded files may already have been read by the game
    return h.value();
}

// A slot's file. Reading, the name older releases gave it (ie2-slot1.state) is used while
// only that one exists; writing always uses the version's stem.
std::filesystem::path slot_file(int slot, bool reading = false) {
    const std::string data_dir = host_data_path();
    const std::string suffix = "-slot" + std::to_string(slot) + ".state";
    std::filesystem::path dir = fs_path(data_dir.empty() ? "." : data_dir) / "savestates";
    // Each set of mods that changes the game's files has its own slots, so turning mods on and
    // off neither overwrites nor hides the states of another set: they come back with it.
    if (const uint64_t mods = mods_fingerprint(); mods != 0) {
        char sub[32];
        std::snprintf(sub, sizeof sub, "mods-%016llx", (unsigned long long)mods);
        dir /= sub;
    }
    if (reading) return fs_path(player_file(utf8_string(dir) + "/", suffix));
    return dir / (std::string(file_stem()) + suffix);
}

void write_u64(uint8_t* at, uint64_t v) {
    store32(at, uint32_t(v));
    store32(at + 4, uint32_t(v >> 32));
}

uint64_t read_u64(const uint8_t* at) { return uint64_t(load32(at + 4)) << 32 | load32(at); }

// The whole emulator state, module by module, in a fixed order. Fibers go first because
// the later modules refer to them by index.
void serialize_all(StateIo& io) {
    if (!io.loading()) field_zoom_saving(true);
    fiber_state(io);
    memory_state(io);
    cpu_state(io);
    timing_state(io);
    irq_state(io);
    thread_state(io);
    task_state(io);
    io_state(io);
    pxi_state(io);
    wm_state(io);
    gpu2d_state(io);
    sky_state(io);  // before the 3D, which may draw its last picture again
    gpu3d_state(io);
    sound_state(io);
    card_state(io);
    rtc_state(io);
    match_brain_state(io);
    io.section("GAME");
    int32_t resume = fiber_index(g_resume_fiber);
    io.value(resume);
    if (io.loading()) {
        wide_touch_reset();
        g_resume_fiber = fiber_at(resume);
        if (g_resume_fiber == nullptr || resume < 0) io.fail("no fiber to resume");
    }
    if (!io.loading()) field_zoom_saving(false);
    io.section("END ");
}

std::vector<uint8_t> capture_payload(size_t reserve, bool& ok, std::string& error, StateIo::Marks* marks = nullptr) {
    std::vector<uint8_t> payload;
    payload.reserve(reserve);
    StateIo io(payload, false);
    io.record_sections(marks);
    serialize_all(io);
    ok = io.ok();
    if (!ok) error = io.error();
    return payload;
}

// Writes header and payload to a temporary file renamed over `path` once complete.
bool write_state_file(const std::filesystem::path& path, const std::vector<uint8_t>& payload, std::string& error) {
    uint8_t header[kFileHeaderBytes] = {};
    std::memcpy(header, kFileMagic, sizeof kFileMagic);
    store32(header + kHdrVersion, kFileVersion);
    write_u64(header + kHdrBuild, build_fingerprint());
    write_u64(header + kHdrTime, uint64_t(std::time(nullptr)));
    write_u64(header + kHdrSize, payload.size());
    write_u64(header + kHdrHash, fnv1a(payload));

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path partial = path;
    partial += ".tmp";
    FILE* out = open_file(partial, "wb");
    if (out == nullptr) {
        error = "cannot create " + utf8_string(partial);
        return false;
    }
    bool ok = std::fwrite(header, 1, sizeof header, out) == sizeof header &&
              std::fwrite(payload.data(), 1, payload.size(), out) == payload.size();
    ok = std::fclose(out) == 0 && ok;
    if (ok) std::filesystem::rename(partial, path, ec);
    if (ok && !ec) return true;
    std::filesystem::remove(partial, ec);
    error = "cannot write " + utf8_string(path);
    return false;
}

enum class SlotStatus { Ok, Missing, Invalid, OtherBuild };

// Checks a slot's file; reads the payload too when `payload` is given.
SlotStatus read_state_file(int slot, uint64_t& saved_at, std::vector<uint8_t>* payload) {
    const std::filesystem::path path = slot_file(slot, true);
    FILE* in = open_file(path, "rb");
    if (in == nullptr) return SlotStatus::Missing;
    uint8_t header[kFileHeaderBytes] = {};
    SlotStatus status = SlotStatus::Ok;
    if (std::fread(header, 1, sizeof header, in) != sizeof header ||
        std::memcmp(header, kFileMagic, sizeof kFileMagic) != 0) {
        status = SlotStatus::Invalid;
    } else if (load32(header + kHdrVersion) != kFileVersion || read_u64(header + kHdrBuild) != build_fingerprint()) {
        status = SlotStatus::OtherBuild;
    }
    saved_at = read_u64(header + kHdrTime);
    if (status == SlotStatus::Ok && payload != nullptr) {
        std::error_code ec;
        const uint64_t file_size = std::filesystem::file_size(path, ec);
        const uint64_t wanted = read_u64(header + kHdrSize);
        if (ec || file_size < kFileHeaderBytes || wanted > kMaxStatePayload ||
            wanted != file_size - kFileHeaderBytes) {
            status = SlotStatus::Invalid;
        } else {
            payload->resize(size_t(wanted));
            const bool complete = std::fread(payload->data(), 1, payload->size(), in) == payload->size();
            if (!complete || fnv1a(*payload) != read_u64(header + kHdrHash)) status = SlotStatus::Invalid;
        }
    }
    std::fclose(in);
    return status;
}

// Loads `payload` as the current state. If that fails partway, the state from before
// the attempt is loaded back, so nothing is left half-replaced.
// `light`: a rewind state (StateIo::light).
bool apply_payload(std::vector<uint8_t>& payload, std::string& error, bool light = false) {
    std::vector<uint8_t> before;
    before.reserve(payload.size());
    StateIo save_before(before, false, light);
    serialize_all(save_before);
    StateIo load(payload, true, light);
    serialize_all(load);
    if (load.ok()) return true;
    error = load.error();
    StateIo undo(before, true, light);
    serialize_all(undo);
    return false;
}

// Test aid (NTR_STATE_VERIFY): right after a load, the state is captured again and compared byte
// for byte with what was loaded. Nothing has run in between, so a difference is a field that a
// module does not restore, or writes from something other than the state (padding, host data).
// Logs "[state] roundtrip identical" or, per section that differs, how many bytes and the first.
void verify_roundtrip(const std::vector<uint8_t>& loaded) {
    std::vector<uint8_t> again;
    again.reserve(loaded.size());
    StateIo::Marks marks;
    StateIo io(again, false);
    io.record_sections(&marks);
    serialize_all(io);
    if (!io.ok()) {
        NTR_LOG("[state] roundtrip: no capture (%s)\n", io.error().c_str());
        return;
    }
    bool same = again.size() == loaded.size();
    for (size_t i = 0; i < marks.size(); i++) {
        const size_t from = marks[i].second;
        const size_t to = i + 1 < marks.size() ? marks[i + 1].second : again.size();
        size_t count = 0, first = 0;
        for (size_t at = from; at < to; at++) {
            if (at < loaded.size() && again[at] == loaded[at]) continue;
            if (count++ == 0) first = at;
        }
        if (count == 0) continue;
        same = false;
        const uint32_t tag = marks[i].first;
        NTR_LOG("[state] roundtrip: section %c%c%c%c differs in %zu of %zu bytes, first at +%zu\n", char(tag),
                char(tag >> 8), char(tag >> 16), char(tag >> 24), count, to - from, first - from);
    }
    if (again.size() != loaded.size())
        NTR_LOG("[state] roundtrip: %zu bytes loaded, %zu saved again\n", loaded.size(), again.size());
    if (same) NTR_LOG("[state] roundtrip identical (%zu bytes)\n", again.size());
}

// Slot 0 goes on from where the player was only while the save file is the one it was taken with: an imported or
// edited save, or another one chosen since, is never played over by an older game. Its fingerprint is kept beside.
std::filesystem::path slot0_save_print_file(bool reading) { return fs_path(utf8_string(slot_file(0, reading)) + ".save"); }

std::string save_print() {
    char text[24];
    std::snprintf(text, sizeof text, "%016llx", (unsigned long long)fnv1a(card_save_data()));
    return text;
}

bool keep_save_print() {
    FILE* f = open_file(slot0_save_print_file(false), "wb");
    if (f == nullptr) return false;
    const std::string print = save_print();
    const bool ok = std::fwrite(print.data(), 1, print.size(), f) == print.size();
    return std::fclose(f) == 0 && ok;
}

bool same_save_print() {
    FILE* f = open_file(slot0_save_print_file(true), "rb");
    if (f == nullptr) return false;
    char text[32] = {};
    const size_t n = std::fread(text, 1, sizeof text - 1, f);
    std::fclose(f);
    return std::string(text, n) == save_print();
}

std::string slot_message(const char* words, int slot) {
    char text[200];
    std::snprintf(text, sizeof text, words, slot);
    return text;
}

void save_slot(int slot) {
    bool captured = false;
    std::string error;
    StateIo::Marks marks;
    const bool verify = std::getenv("NTR_STATE_VERIFY") != nullptr;
    const std::vector<uint8_t> payload = capture_payload(size_t(8) << 20, captured, error, verify ? &marks : nullptr);
    if (!captured || !write_state_file(slot_file(slot), payload, error)) {
        NTR_LOG("[state] slot %d not saved: %s\n", slot, error.c_str());
        g_savestate_message = L("Error saving slot ") + std::to_string(slot);
        return;
    }
    if (slot == 0 && !keep_save_print()) {
        NTR_LOG("[state] slot 0 not kept: the save's fingerprint cannot be written\n");
        savestate_delete(0);
        return;
    }
    if (verify && marks.size() > 1) {
        // The emulated machine without the host stacks of the fibers (section FIBR comes first):
        // their dead slots keep host addresses that change with each process (ASLR), so two
        // processes replaying the same state compare by this hash, not the file.
        Fnv1a h;
        h.bytes(payload.data() + marks[1].second, payload.size() - marks[1].second);
        NTR_LOG("[state] machine hash %016llx (without host stacks)\n", (unsigned long long)h.value());
    }
    NTR_LOG("[state] slot %d saved (%zu KiB, cycle %llu)\n", slot, payload.size() >> 10,
            (unsigned long long)now_cycles());
    // Slot 0 is the state the app takes when it goes to the background (Android): no message.
    g_savestate_message = slot == 0 ? std::string() : slot_message(L("Slot %d saved"), slot);
    // Its picture and place, for the pause menu's cards.
    const std::string file = utf8_string(slot_file(slot));
    host_write_main_screen(file + ".png", 384, 288);
    if (FILE* f = open_file(fs_path(file + ".txt"), "wb")) {
        const std::string place = discord_place();
        std::fwrite(place.data(), 1, place.size(), f);
        std::fclose(f);
    }
    // The folder of a set of mods names them, for the launcher (one per line).
    if (mods_fingerprint() != 0) {
        if (FILE* f = open_file(slot_file(slot).parent_path() / "mods.txt", "wb")) {
            for (const std::string& name : mods_changing_files()) std::fprintf(f, "%s\n", name.c_str());
            std::fclose(f);
        }
    }
    session_savestate(true, slot);
}

void load_slot(int slot) {
    uint64_t saved_at = 0;
    std::vector<uint8_t> payload;
    const SlotStatus status = read_state_file(slot, saved_at, &payload);
    if (slot == 0 && status != SlotStatus::Ok) {  // the background state of another build: dropped
        NTR_LOG("[state] the state saved in the background is not usable: the game starts afresh\n");
        savestate_delete(0);
        return;
    }
    if (status == SlotStatus::Missing) {
        g_savestate_message = slot_message(L("Slot %d is empty"), slot);
        return;
    }
    if (status == SlotStatus::Invalid) {
        NTR_LOG("[state] slot %d: damaged file\n", slot);
        g_savestate_message = slot_message(L("Slot %d: damaged file"), slot);
        return;
    }
    if (status == SlotStatus::OtherBuild) {
        NTR_LOG("[state] slot %d was saved by another build of the game\n", slot);
        g_savestate_message = slot_message(L("Slot %d: from another build of the game"), slot);
        return;
    }
    if (slot == 0) {
        const bool same = same_save_print();
        savestate_delete(0);  // used once, and gone before it is tried: a state that crashed would come back at every start
        if (!same) {
            NTR_LOG("[state] the save changed since the app was left: the game starts afresh\n");
            return;
        }
    }
    std::string error;
    if (!apply_payload(payload, error)) {
        NTR_LOG("[state] slot %d cannot be loaded: %s\n", slot, error.c_str());
        g_savestate_message = slot_message(L("Slot %d: damaged file"), slot);
        return;
    }
    NTR_LOG("[state] slot %d loaded (cycle %llu)\n", slot, (unsigned long long)now_cycles());
    if (std::getenv("NTR_STATE_VERIFY") != nullptr) verify_roundtrip(payload);
    g_savestate_message = slot_message(L("Slot %d loaded"), slot);
    if (slot == 0) g_savestate_message = L("Back where you left off");
    session_savestate(false, slot);
    if (slot != 0) achievements_casual("save_state");
    rewind_clear();
    g_savestate_loaded = true;
}

// --- rewind -----------------------------------------------------------------------------

constexpr size_t kRewindBudget = size_t(256) << 20;  // bytes, all deltas together

struct RewindBuffer {
    bool enabled = false;
    size_t capacity = 0;                    // most deltas kept
    std::vector<uint8_t> newest;            // whole
    uint64_t newest_tag = 0;                // the host's game frame it was taken at (goal replays)
    uint64_t next_tag = 0;                  // for the next capture (rewind_tag_next)
    std::deque<uint64_t> older_tags;        // with `older`, the tag of the state each delta gives back
    bool newest_applied = false;            // a step already went back to `newest`
    std::deque<std::vector<uint8_t>> older; // deltas, oldest at the front
    size_t older_bytes = 0;
    std::vector<uint8_t> spare;             // reused capture buffer
    uint64_t capture_count = 0, capture_time_ns = 0;  // statistics for the log
};
RewindBuffer g_rw;

// Little-endian 8-byte word at byte `offset`; bytes past the end read as zero.
uint64_t load_word(const std::vector<uint8_t>& buf, size_t offset) {
    uint64_t w = 0;
    if (offset < buf.size()) std::memcpy(&w, buf.data() + offset, std::min<size_t>(8, buf.size() - offset));
    return w;
}

// Delta turning `next` back into `prev`:
//   u64 size of prev, then records (u32 equal words, u32 changed words, changed words as
//   prev XOR next), covering ceil(prev size / 8) words. A missing tail compares as zeros.
std::vector<uint8_t> xor_delta(const std::vector<uint8_t>& prev, const std::vector<uint8_t>& next) {
    std::vector<uint8_t> out(8);
    write_u64(out.data(), prev.size());
    const size_t total = (prev.size() + 7) / 8;
    auto differs = [&](size_t w) { return load_word(prev, w * 8) != load_word(next, w * 8); };
    for (size_t w = 0; w < total;) {
        const size_t equal_from = w;
        while (w < total && !differs(w)) w++;
        const size_t changed_from = w;
        while (w < total && differs(w)) w++;
        const size_t changed = w - changed_from;
        const size_t record = out.size();
        out.resize(record + 8 + changed * 8);
        store32(out.data() + record, uint32_t(changed_from - equal_from));
        store32(out.data() + record + 4, uint32_t(changed));
        for (size_t k = 0; k < changed; k++) {
            const uint64_t x = load_word(prev, (changed_from + k) * 8) ^ load_word(next, (changed_from + k) * 8);
            std::memcpy(out.data() + record + 8 + k * 8, &x, 8);
        }
    }
    out.shrink_to_fit();
    return out;
}

std::vector<uint8_t> undo_delta(const std::vector<uint8_t>& delta, const std::vector<uint8_t>& next) {
    const size_t size = size_t(read_u64(delta.data()));
    std::vector<uint8_t> prev((size + 7) / 8 * 8);
    for (size_t off = 0; off < prev.size(); off += 8) {
        const uint64_t w = load_word(next, off);
        std::memcpy(prev.data() + off, &w, 8);
    }
    size_t word = 0;
    size_t at = 8;
    while (at < delta.size()) {
        word += load32(delta.data() + at);
        const uint32_t changed = load32(delta.data() + at + 4);
        at += 8;
        for (uint32_t k = 0; k < changed; k++, word++, at += 8) {
            uint64_t x, w;
            std::memcpy(&x, delta.data() + at, 8);
            std::memcpy(&w, prev.data() + word * 8, 8);
            w ^= x;
            std::memcpy(prev.data() + word * 8, &w, 8);
        }
    }
    prev.resize(size);
    return prev;
}

// Drops the oldest deltas beyond the count or memory limits.
void rewind_shrink() {
    while (!g_rw.older.empty() && (g_rw.older.size() > g_rw.capacity || g_rw.older_bytes > kRewindBudget)) {
        g_rw.older_bytes -= g_rw.older.front().size();
        g_rw.older.pop_front();
        g_rw.older_tags.pop_front();
    }
}

void rewind_take() {
    const auto started = std::chrono::steady_clock::now();
    std::vector<uint8_t>& current = g_rw.spare;
    current.clear();
    current.reserve(g_rw.newest.size() + (64u << 10));
    StateIo io(current, false, true);
    serialize_all(io);
    if (!io.ok()) {
        NTR_LOG("[rewind] state not captured: %s\n", io.error().c_str());
        return;
    }
    if (!g_rw.newest.empty()) {
        g_rw.older.push_back(xor_delta(g_rw.newest, current));
        g_rw.older_tags.push_back(g_rw.newest_tag);
        g_rw.older_bytes += g_rw.older.back().size();
        rewind_shrink();
    }
    g_rw.newest.swap(current);  // the previous newest becomes the spare buffer
    g_rw.newest_tag = g_rw.next_tag;
    g_rw.newest_applied = false;
    g_rw.capture_count++;
    const auto elapsed = std::chrono::steady_clock::now() - started;
    g_rw.capture_time_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
}

void rewind_back() {
    if (g_rw.newest.empty()) return;
    // Once the newest has been loaded, go one older; at the oldest, load it again.
    if (g_rw.newest_applied && !g_rw.older.empty()) {
        g_rw.newest = undo_delta(g_rw.older.back(), g_rw.newest);
        g_rw.newest_tag = g_rw.older_tags.back();
        g_rw.older_bytes -= g_rw.older.back().size();
        g_rw.older.pop_back();
        g_rw.older_tags.pop_back();
    }
    std::string error;
    if (!apply_payload(g_rw.newest, error, true)) {
        NTR_LOG("[rewind] state cannot be loaded: %s\n", error.c_str());
        rewind_clear();
        return;
    }
    g_rw.newest_applied = true;
    g_savestate_loaded = true;
    achievements_casual("save_state");
}

void post_request(Request r) {
    g_request = r;
    g_savestate_pending = true;
}

// --- goal replays ---------------------------------------------------------------------------
//
// A replay goes back to a rewind state taken before the goal and lets the game run again from
// there with the inputs the host logged (host.cpp), then loads back the state it started from.
// The rewind states are left as they are: the ones the replay needs are rebuilt in copies. A
// few of them (checkpoints, about one a second) are kept for the replay to come back in step on
// the way, should the game not run exactly the same way twice.
struct GoalReplay {
    bool active = false;
    std::vector<uint8_t> back;  // the state the replay started from, loaded back at its end
    std::vector<std::pair<uint64_t, std::vector<uint8_t>>> checkpoints;  // tag, state; oldest first
    uint64_t start_tag = 0, sync_tag = 0;
    int every = 60;
    uint64_t hash_before = 0, hash_after = 0;
    int out_of_step = 0;  // checkpoints where the replay had drifted
};
GoalReplay g_goal;

// FNV-1a of main memory: the test of an exact return (NTR_LOG "[replay] ...").
uint64_t main_ram_hash() { return fnv1a(memory().main_ram); }

void goal_replay_begin() {
    g_goal.checkpoints.clear();
    // The tags of the states, oldest first, and the ones to rebuild.
    std::vector<uint64_t> tags(g_rw.older_tags.begin(), g_rw.older_tags.end());
    if (!g_rw.newest.empty()) tags.push_back(g_rw.newest_tag);
    std::vector<uint64_t> wanted;
    for (uint64_t t : tags) {
        if (t < g_goal.start_tag) continue;
        if (wanted.empty() || t - wanted.back() >= uint64_t(g_goal.every)) wanted.push_back(t);
    }
    if (g_rw.newest.empty() || wanted.empty() || wanted.front() != g_goal.start_tag) {
        NTR_LOG("[replay] no rewind state at game frame %llu\n", (unsigned long long)g_goal.start_tag);
        return;
    }
    auto keep = [&](uint64_t tag, const std::vector<uint8_t>& state) {
        if (std::find(wanted.begin(), wanted.end(), tag) != wanted.end()) g_goal.checkpoints.emplace_back(tag, state);
    };
    std::vector<uint8_t> cur = g_rw.newest;
    keep(g_rw.newest_tag, cur);
    for (size_t i = g_rw.older.size(); i-- > 0;) {
        if (g_rw.older_tags[i] < g_goal.start_tag) break;
        cur = undo_delta(g_rw.older[i], cur);
        keep(g_rw.older_tags[i], cur);
    }
    std::reverse(g_goal.checkpoints.begin(), g_goal.checkpoints.end());
    // The state now, to come back to.
    g_goal.back.clear();
    StateIo io(g_goal.back, false, true);
    serialize_all(io);
    if (!io.ok()) {
        NTR_LOG("[replay] the state now cannot be kept: %s\n", io.error().c_str());
        g_goal.checkpoints.clear();
        return;
    }
    g_goal.hash_before = main_ram_hash();
    std::string error;
    if (!apply_payload(g_goal.checkpoints.front().second, error, true)) {
        NTR_LOG("[replay] the state before the goal cannot be loaded: %s\n", error.c_str());
        g_goal.checkpoints.clear();
        g_goal.back.clear();
        return;
    }
    g_goal.active = true;
    NTR_LOG("[replay] from game frame %llu (%zu checkpoints), memory %016llx\n", (unsigned long long)g_goal.start_tag,
            g_goal.checkpoints.size(), (unsigned long long)g_goal.hash_before);
}

void goal_replay_sync() {
    if (!g_goal.active) return;
    for (auto& [tag, state] : g_goal.checkpoints) {
        if (tag != g_goal.sync_tag) continue;
        const uint64_t played = main_ram_hash();
        std::string error;
        if (!apply_payload(state, error, true)) {
            NTR_LOG("[replay] checkpoint %llu: %s\n", (unsigned long long)tag, error.c_str());
        } else if (main_ram_hash() != played) {
            g_goal.out_of_step++;  // the game did not run the same way twice: brought back in step
        }
        return;
    }
}

void goal_replay_end() {
    if (!g_goal.active) return;
    std::string error;
    if (!apply_payload(g_goal.back, error, true)) {
        // Cannot happen with a state just taken by this build; the game stays where the replay is.
        NTR_LOG("[replay] the state before the replay cannot be loaded back: %s\n", error.c_str());
    }
    g_goal.hash_after = main_ram_hash();
    // Main memory must be exactly as before (the test of tools/tests/test_photo_replay.py).
    NTR_LOG("[replay] back: memory %016llx (%s); %d checkpoint(s) out of step\n", (unsigned long long)g_goal.hash_after,
            g_goal.hash_after == g_goal.hash_before ? "same" : "DIFFERENT", g_goal.out_of_step);
    g_goal = GoalReplay{};
}

}  // namespace

void rewind_configure(bool enabled, int seconds, int interval) {
    g_rw.enabled = enabled;
    g_rw.capacity = size_t(std::max(1, seconds * 60 / std::max(1, interval)));
    if (!enabled) rewind_clear();
    rewind_shrink();
}

void rewind_clear() {
    g_rw.newest = {};
    g_rw.newest_tag = 0;
    g_rw.older_tags = {};
    g_rw.newest_applied = false;
    g_rw.older = {};
    g_rw.older_bytes = 0;
    g_rw.spare = {};
}

bool rewind_enabled() { return g_rw.enabled; }

void rewind_request_capture() {
    if (g_rw.enabled && g_request == Request::None) post_request(Request::RewindCapture);
}

bool rewind_request_step() {
    if (!g_rw.enabled || g_rw.newest.empty()) return false;
    // A step replaces a pending capture, never a save or load.
    if (g_request == Request::None || g_request == Request::RewindCapture) post_request(Request::RewindStep);
    return !g_rw.newest_applied || !g_rw.older.empty();
}

void rewind_tag_next(uint64_t tag) { g_rw.next_tag = tag; }

std::vector<uint64_t> rewind_tags() {
    std::vector<uint64_t> tags(g_rw.older_tags.begin(), g_rw.older_tags.end());
    if (!g_rw.newest.empty()) tags.push_back(g_rw.newest_tag);
    return tags;
}

uint64_t rewind_newest_tag() { return g_rw.newest_tag; }

bool goal_replay_request_begin(uint64_t start_tag, int checkpoint_every) {
    if (g_goal.active || g_rw.newest.empty() || g_request == Request::Save || g_request == Request::Load || g_request == Request::MomentKeep || g_request == Request::MomentLoad) return false;
    g_goal.start_tag = start_tag;
    g_goal.every = std::max(1, checkpoint_every);
    post_request(Request::GoalReplayBegin);  // replaces a pending rewind capture
    return true;
}

bool goal_replay_request_sync(uint64_t tag) {
    if (!g_goal.active || g_request != Request::None) return false;
    for (const auto& checkpoint : g_goal.checkpoints) {
        if (checkpoint.first == tag) {
            g_goal.sync_tag = tag;
            post_request(Request::GoalReplaySync);
            return true;
        }
    }
    return false;
}

void goal_replay_request_end() {
    if (!g_goal.active) return;
    post_request(Request::GoalReplayEnd);  // replaces a pending sync
}

bool goal_replay_running() { return g_goal.active; }

void rewind_log() {
    if (g_rw.capture_count == 0) return;
    NTR_LOG("[rewind] %zu states back (%zu KiB of deltas, the newest %zu KiB), %.2f ms per capture\n",
            g_rw.older.size() + 1, g_rw.older_bytes >> 10, g_rw.newest.size() >> 10,
            g_rw.capture_time_ns / 1e6 / double(g_rw.capture_count));
}

void savestate_request_save(int slot) {
    if (tournament_away()) return;  // a match that is not in the player's game
    g_request_slot = slot;
    post_request(Request::Save);
}

void savestate_request_load(int slot) {
    if (tournament_away()) return;
    g_request_slot = slot;
    post_request(Request::Load);
}

bool savestate_delete(int slot) {
    bool ok = true;
    // The file read is the older name while only that one exists: both go.
    for (int pass = 0; pass < 4; pass++) {
        const std::filesystem::path file = slot_file(slot, true);
        std::error_code ec;
        if (!std::filesystem::exists(file, ec)) break;
        for (const char* suffix : {"", ".png", ".txt", ".save"}) {
            const std::filesystem::path path = fs_path(utf8_string(file) + suffix);
            std::error_code rm;
            std::filesystem::remove(path, rm);
            if (rm) {
                NTR_LOG("[state] cannot delete %s: %s\n", utf8_string(path).c_str(), rm.message().c_str());
                ok = false;
            }
        }
        if (!ok) break;
    }
    if (ok) NTR_LOG("[state] slot %d deleted\n", slot);
    return ok;
}

// The file next to slot's state with this suffix, "" when it does not exist.
std::string slot_sidecar(int slot, const char* suffix) {
    const std::string path = utf8_string(slot_file(slot, true)) + suffix;
    std::error_code ec;
    return std::filesystem::exists(fs_path(path), ec) ? path : "";
}

std::string savestate_thumbnail(int slot) { return slot_sidecar(slot, ".png"); }

std::string savestate_place(int slot) {
    const std::string path = slot_sidecar(slot, ".txt");
    if (path.empty()) return "";
    std::string text;
    if (FILE* f = open_file(fs_path(path), "rb")) {
        char buf[256];
        const size_t n = std::fread(buf, 1, sizeof buf, f);
        text.assign(buf, n);
        std::fclose(f);
    }
    return text;
}

std::string savestate_describe(int slot) {
    uint64_t saved_at = 0;
    switch (read_state_file(slot, saved_at, nullptr)) {
        case SlotStatus::Missing: return "";
        case SlotStatus::Invalid: return L("Damaged file");
        case SlotStatus::OtherBuild: return L("From another version of the game");
        case SlotStatus::Ok: break;
    }
    const std::time_t when = std::time_t(saved_at);
    std::tm tm{};
    char text[64] = "";
    if (!to_local_time(when, tm) || std::strftime(text, sizeof text, L("%Y-%m-%d %H:%M:%S"), &tm) == 0) {
        return L("Damaged file");
    }
    return text;
}

// --- the freshly started game ---------------------------------------------------------------
//
// Online, a return to the title or a console reset goes back to the game as it was once started,
// kept in memory: nothing of the match, the scene or the threads that asked for it is left.
namespace {
std::vector<uint8_t> g_fresh;
FreshState g_fresh_status = FreshState::None;

void fresh_keep() {
    StateIo io(g_fresh, false, true);
    serialize_all(io);
    g_fresh_status = io.ok() ? FreshState::Kept : FreshState::Unavailable;
    if (io.ok()) NTR_LOG("[state] the started game is kept (%zu KiB)\n", g_fresh.size() >> 10);
    else NTR_LOG("[state] the started game cannot be kept: %s\n", io.error().c_str());
}

void fresh_load() {
    std::vector<uint8_t> payload = g_fresh;
    std::string error;
    if (!apply_payload(payload, error, true)) {
        NTR_LOG("[state] the started game cannot be loaded: %s\n", error.c_str());
        g_fresh_status = FreshState::Unavailable;
        return;
    }
    arm7_wm_forget();
    rtc_start_now();  // the game's clock goes back with it: it tells the time of today again
    rewind_clear();
    g_savestate_loaded = true;
}

// --- the session's exact moment -------------------------------------------------------------
std::function<void(std::vector<uint8_t>&&)> g_moment_kept;
std::function<void(bool)> g_moment_done;
std::vector<uint8_t> g_moment;

void moment_keep() {
    static size_t size = 0;
    bool ok = false;
    std::string error;
    std::vector<uint8_t> payload = capture_payload(size + 4096, ok, error);
    size = payload.size();
    if (!ok) {
        NTR_LOG("[state] this moment cannot be kept: %s\n", error.c_str());
        payload.clear();
    }
    std::exchange(g_moment_kept, nullptr)(std::move(payload));
}

void moment_load() {
    std::vector<uint8_t> payload = std::exchange(g_moment, {});
    std::string error;
    const bool ok = apply_payload(payload, error);
    if (ok) {
        arm7_wm_forget();  // a match between two players may have ended here: its link still speaks
        rtc_start_now();
        rewind_clear();
        g_savestate_loaded = true;
    } else {
        NTR_LOG("[state] the moment cannot be loaded: %s\n", error.c_str());
    }
    std::exchange(g_moment_done, nullptr)(ok);
}
}  // namespace

bool moment_request_keep(std::function<void(std::vector<uint8_t>&&)> kept) {
    if (g_request != Request::None || g_goal.active) return false;
    g_moment_kept = std::move(kept);
    post_request(Request::MomentKeep);
    return true;
}

bool moment_request_load(std::vector<uint8_t> moment, std::function<void(bool)> done) {
    if (g_request != Request::None || g_goal.active) return false;  // the end of a goal's replay would take its place
    g_moment = std::move(moment);
    g_moment_done = std::move(done);
    post_request(Request::MomentLoad);
    return true;
}

uint64_t savestate_build_id() { return build_fingerprint(); }

FreshState fresh_state() { return g_fresh_status; }
void fresh_state_request_keep() { post_request(Request::FreshKeep); }
void fresh_state_request_load() { post_request(Request::FreshLoad); }

void savestate_poll() {
    g_resume_fiber = fiber_current();
    fiber_switch(g_main_fiber);
}

void savestate_run(Fiber* game) {
    g_main_fiber = fiber_current();
    g_resume_fiber = game;
    for (;;) {
        fiber_switch(g_resume_fiber);
        g_savestate_pending = false;
        const Request request = g_request;
        g_request = Request::None;
        switch (request) {
            case Request::Save: save_slot(g_request_slot); break;
            case Request::Load: load_slot(g_request_slot); break;
            case Request::RewindCapture: rewind_take(); break;
            case Request::RewindStep: rewind_back(); break;
            case Request::GoalReplayBegin: goal_replay_begin(); break;
            case Request::GoalReplaySync: goal_replay_sync(); break;
            case Request::GoalReplayEnd: goal_replay_end(); break;
            case Request::FreshKeep: fresh_keep(); break;
            case Request::FreshLoad: fresh_load(); break;
            case Request::MomentKeep: moment_keep(); break;
            case Request::MomentLoad: moment_load(); break;
            case Request::None: break;
        }
    }
}

}  // namespace ntr
