// The online state protocol in the running game (online_session.h, docs/online/STATE-PROTOCOL.md):
// the conversation is ntr/online_state.h; here, the game's memory, the two files kept beside the
// save (changes not sent yet, the sealed exact moment) and the host's requests.
#include "online_session.h"

#include <atomic>
#include <cinttypes>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <thread>
#include <utility>

#include <ntr/common.h>
#include <ntr/ie1_online_hooks.h>
#include <ntr/module_abi.h>  // NTR_ENGINE_VERSION
#include <ntr/registry.h>
#include <ntr/runtime.h>

#include "../game/save_file.h"
#include "../game/state.h"
#include "online_start.h"
#include "pxi.h"
#include "runtime.h"
#include "versus.h"

namespace ntr {

namespace {

namespace fs = std::filesystem;
using online::StateLink;

constexpr uint64_t kWelcomeWaitMs = 15000;  // then today's start, from the save on this PC
constexpr size_t kMaxMomentBytes = size_t(128) << 20;

// The thread that seals and writes the exact moment; its result is read by the next frame.
struct MomentWriter {
    std::thread thread;
    std::atomic<bool> running{false};
    std::mutex lock;
    std::optional<std::pair<std::string, std::string>> done;  // meta, hash

    ~MomentWriter() {
        if (thread.joinable()) thread.join();
    }
};

struct Session {
    bool begun = false;
    StateLink link;
    fs::path changes, moment;  // empty: no save file, nothing is kept
    online::OnlineState last = online::OnlineState::Dormant;
    bool welcomed = false;     // the server answered, with or without the protocol
    bool world = false;        // the world was opened (from anything) since the last start
    uint64_t full_story = 0;
    bool moment_wanted = false;
    bool moment_pending = false;  // asked, not written yet
    OnlineSessionFrame frame;
    MomentWriter writer;
} g_s;

uint64_t now_ms() { return online::steady_clock_ms(); }

std::vector<uint8_t> read_file(const fs::path& path) {
    std::vector<uint8_t> data;
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || size > kMaxMomentBytes) return data;
    if (FILE* f = open_file(path, "rb")) {
        data.resize(size_t(size));
        data.resize(std::fread(data.data(), 1, data.size(), f));
        std::fclose(f);
    }
    return data;
}

bool write_file(const fs::path& path, const void* data, size_t size) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path part = path;
    part += ".tmp";
    bool ok = false;
    if (FILE* f = open_file(part, "wb")) {
        ok = std::fwrite(data, 1, size, f) == size;
        ok = std::fclose(f) == 0 && ok;
    }
    ec.clear();
    if (ok) fs::rename(part, path, ec);
    if (ok && !ec) return true;
    NTR_LOG("[online] session: could not write %s\n", utf8_string(path).c_str());
    fs::remove(part, ec);
    return false;
}

void remove_file(const fs::path& path) {
    std::error_code ec;
    if (!path.empty()) fs::remove(path, ec);
}

bool read_notebook(online::Notebook& book) {
    const game::State* state = game_state();
    if (!state) return false;
    book = {};
    book.money = state->money();
    book.friendship = state->friendship();
    for (uint32_t item = 0; item < 1024; item++) {
        if (const int n = state->item_count(item); n > 0) book.items[uint16_t(item)] = uint8_t(n);
    }
    for (const game::Player& p : state->players()) book.players[p.uid] = {p.xp, p.level, p.techniques};
    return true;
}

// Everything the story sets: another print, and the changes wait for the next full state.
uint64_t story_print() {
    const game::State* state = game_state();
    if (!state) return 0;
    uint64_t h = 0xCBF29CE484222325ull;
    const auto add = [&](uint64_t v) { h = (h ^ v) * 0x100000001B3ull; };
    add(uint64_t(state->chapter()));
    add(uint64_t(state->area()));
    for (uint32_t n = 0; n < 256; n++) add(state->event_variable(n));
    const std::pair<const char*, uint32_t> flags[] = {{"events.marks_a", 64},  {"events.marks_b", 64}, {"events.flags_a", 128},
                                                      {"events.flags_b", 128}, {"players_met", 2400},  {"players_joined", 2400}};
    for (const auto& [path, count] : flags) {
        for (uint32_t bit = 0; bit < count; bit++) add(state->flag(path, bit));
    }
    static const bool log = std::getenv("NTR_LOG_ONLINE_STATE") != nullptr;
    if (log) {  // which part of it moved
        static std::vector<uint32_t> before;
        std::vector<uint32_t> now;
        for (uint32_t n = 0; n < 256; n++) now.push_back(state->event_variable(n));
        for (const auto& [path, count] : flags) {
            for (uint32_t bit = 0; bit < count; bit++) now.push_back(state->flag(path, bit));
        }
        for (size_t k = 0; k < before.size(); k++) {
            if (now[k] != before[k]) NTR_LOG("[online] story print: value %zu, %u -> %u\n", k, before[k], now[k]);
        }
        before = std::move(now);
    }
    return h;
}

bool read_view(online::GameView& view) {
    if (!read_notebook(view.book)) return false;
    view.story = story_print();
    view.play_frames = game_state()->play_frames();
    view.calm = g_s.frame.calm;
    view.in_match = g_s.frame.in_match;
    view.versus = g_s.frame.versus;
    return true;
}

std::string kit() {
    char text[96];
    std::snprintf(text, sizeof text, "%s %s %016" PRIx64, file_stem(), NTR_ENGINE_VERSION, savestate_build_id());
    return text;
}

// The moment is the game's memory; the save that is on the card goes before it: the next run has it too when the
// world has to be opened again without the server.
void add_card(std::vector<uint8_t>& state) {
    const std::vector<uint8_t>& card = card_save_data();
    uint8_t size[4];
    store32(size, uint32_t(card.size()));
    state.insert(state.begin(), card.begin(), card.end());
    state.insert(state.begin(), size, size + sizeof size);
}

bool take_card(std::vector<uint8_t>& state, std::vector<uint8_t>& card) {
    if (state.size() < 4 || load32(state.data()) > state.size() - 4) return false;
    const auto from = state.begin() + 4, to = from + std::ptrdiff_t(load32(state.data()));
    card.assign(from, to);
    state.erase(state.begin(), to);
    return true;
}

// Between two of the game's steps: the last changes leave, then this very moment is sealed.
void moment_kept(std::vector<uint8_t>&& payload) {
    online::GameView view;
    std::string meta;
    const uint64_t now = now_ms();
    if (payload.empty() || !read_view(view)) {
        g_s.moment_pending = false;
        return;
    }
    g_s.link.flush(view, now);
    if (!g_s.link.snapshot_meta(view.book, meta)) {
        NTR_LOG("[online] session: this moment is not kept, something changed that no message tells\n");
        g_s.link.want_full();
        g_s.moment_pending = false;
        return;
    }
    add_card(payload);
    if (g_s.writer.thread.joinable()) g_s.writer.thread.join();
    g_s.writer.running = true;
    g_s.writer.thread = std::thread([key = g_s.link.snapshot_key(), meta, path = g_s.moment, state = std::move(payload)] {
        std::random_device random;
        std::vector<uint8_t> nonce;
        while (nonce.size() < 12) {
            const uint32_t v = random();
            for (int k = 0; k < 4; k++) nonce.push_back(uint8_t(v >> (8 * k)));
        }
        const std::vector<uint8_t> file = online::seal_snapshot(key, nonce, meta, state);
        if (!file.empty() && write_file(path, file.data(), file.size())) {
            const std::string hash = online::sha256_hex(file.data(), file.size());
            std::lock_guard guard(g_s.writer.lock);
            g_s.writer.done.emplace(meta, hash);
        }
        g_s.writer.running = false;
    });
}

void moment_tick(uint64_t now) {
    if (g_s.moment_pending && !g_s.writer.running) {
        std::optional<std::pair<std::string, std::string>> done;
        {
            std::lock_guard guard(g_s.writer.lock);
            done.swap(g_s.writer.done);
        }
        if (done) {
            g_s.link.on_snapshot(done->first, done->second, now);
            g_s.moment_pending = false;
        }
    }
    if (g_s.moment.empty() || g_s.moment_pending || !g_s.frame.world) return;
    online::GameView view;  // only what the choice needs
    view.calm = g_s.frame.calm;
    view.versus = g_s.frame.versus;
    const bool due = g_s.link.wants_snapshot(view, now);
    const bool asked = g_s.moment_wanted && !view.versus && g_s.link.playing() && !g_s.link.snapshot_key().empty();
    if (!due && !asked) return;
    if (!moment_request_keep(moment_kept)) return;
    g_s.moment_wanted = false;
    g_s.moment_pending = true;
    g_s.link.snapshot_tried(now);
}

void say_log() {
    for (const std::string& line : g_s.link.take_log()) NTR_LOG("[online] session: %s\n", line.c_str());
}

void save_changes() {
    if (g_s.changes.empty() || !g_s.link.take_queue_changed()) return;
    const std::string text = g_s.link.queue_text();
    if (text.empty()) remove_file(g_s.changes);
    else write_file(g_s.changes, text.data(), text.size());
}

// The file is used once, whatever comes of it.
void restore(const std::function<void()>& wait) {
    std::string meta;
    std::vector<uint8_t> state, card;
    const bool opened = online::open_snapshot(g_s.link.resume_key(), read_file(g_s.moment), meta, state) && take_card(state, card);
    remove_file(g_s.moment);
    if (!opened) {
        NTR_LOG("[online] session: the kept moment cannot be opened\n");
        return g_s.link.not_restored(now_ms());
    }
    auto failed = std::make_shared<std::atomic<bool>>(false);
    const auto done = [meta, card, failed](bool ok) {
        online::Notebook book;
        if (!ok || !read_notebook(book)) {
            *failed = true;
            return;
        }
        NTR_LOG("[online] session: back at the exact moment\n");
        card_set_image(card);
        g_s.link.restored(meta, book, now_ms());
        g_s.world = true;
        host_online_resumed();
    };
    while (!moment_request_load(state, done)) wait();
    while (!*failed) wait();  // replaced by the kept moment
    g_s.link.not_restored(now_ms());
}

}  // namespace

void online_session_begin() {
    g_s.begun = true;
    std::string changes, hash;
    if (const std::string save = card_save_path(); !save.empty()) {
        const fs::path file = fs_path(save);
        const fs::path folder = file.parent_path() / "session";
        const std::string name = utf8_string(file.filename());
        g_s.changes = folder / fs_path(name + ".changes");
        g_s.moment = folder / fs_path(name + ".moment");
        const std::vector<uint8_t> text = read_file(g_s.changes);
        changes.assign(text.begin(), text.end());
        if (const std::vector<uint8_t> sealed = read_file(g_s.moment); !sealed.empty()) {
            hash = online::sha256_hex(sealed.data(), sealed.size());
        }
    }
    g_s.link.begin(kit(), changes, hash);
}

void online_session_frame(online::OnlineSessionController& link, const OnlineSessionFrame& frame) {
    if (!g_s.begun) return;
    g_s.frame = frame;
    const uint64_t now = now_ms();
    const online::OnlineState state = link.state();
    if (state != online::OnlineState::Connected && g_s.last == online::OnlineState::Connected && g_s.link.active()) {
        g_s.link.on_disconnected();
        g_s.moment_wanted = g_s.link.playing();
    }
    g_s.last = state;
    for (const std::string& text : link.take_state_messages()) {
        Json m;
        std::string error;
        if (!json_parse(text, m, error)) continue;
        if (m.get("type").as_string() == "welcome") {
            g_s.welcomed = true;
            g_s.link.on_welcome(m.get("state"), link.local_character_id(), now);
            card_keep_in_memory(g_s.link.active());
        } else {
            g_s.link.on_message(m, now);
        }
    }
    if (g_s.link.active()) {
        online::GameView view;
        if (!g_s.link.playing()) {
            g_s.link.tick(view, now);
        } else if (frame.world && now - g_s.link.last_look() >= 1000 && read_view(view)) {
            g_s.link.tick(view, now);
        }
        moment_tick(now);
        // Another state came while the player plays (the server put the game back, or it answered
        // after the start): the world is opened again from it.
        const StateLink::Ask ask = g_s.link.ask();
        if (g_s.world && ask != StateLink::Ask::Nothing && ask != StateLink::Ask::Wait && !g_s.moment_pending &&
            !versus_on()) {
            g_s.world = false;
            host_request_reset(online::kIe1OnlineBootResetParameter);
        }
    }
    save_changes();
    for (std::string& text : g_s.link.take_outgoing()) link.send_state(std::move(text));
    say_log();
}

bool online_session_on() { return g_s.link.active(); }
bool online_session_playing() { return g_s.link.playing(); }
bool online_session_server_empty() { return g_s.link.server_empty(); }
bool online_session_settled() { return g_s.link.settled() && !g_s.moment_pending && !g_s.moment_wanted; }
bool online_session_wants_full() { return g_s.link.wants_full(now_ms()) && !g_s.moment_pending; }
void online_session_ask_full() { g_s.link.want_full(); }

void online_session_full_started() {
    g_s.link.full_started();
    g_s.full_story = story_print();
}

void online_session_full_done(bool quit) {
    game::SaveInfo info;
    info.saved_by = "game";
    info.engine = NTR_ENGINE_VERSION;
    std::string text = game::encode(card_save_data(), info);
    online::Notebook book;
    if (!online::notebook_of_document(text, book)) return online_session_full_dropped();
    g_s.link.on_full(std::move(text), book, g_s.full_story, quit, now_ms());
}

void online_session_full_dropped() { g_s.link.full_dropped(); }
void online_session_moment() { g_s.moment_wanted = true; }
online::StateLink::Notice online_session_notice() { return g_s.link.take_notice(); }

bool online_session_asks() { return !g_s.world && g_s.link.ask() == StateLink::Ask::Question; }
void online_session_answer(bool yes) {
    NTR_LOG("[online] session: the player chose %s\n", yes ? "yes, the exact moment" : "no");
    g_s.link.answer(yes, now_ms());
    if (!yes) remove_file(g_s.moment);
}

OnlineSessionStart online_session_start(const std::function<void()>& wait) {
    if (!g_s.begun || !host_online_name_expected()) return OnlineSessionStart::Local;
    g_s.world = false;
    const uint64_t since = now_ms();
    while (!g_s.welcomed && now_ms() - since < kWelcomeWaitMs) wait();
    if (!g_s.link.active()) return OnlineSessionStart::Local;
    if (g_s.link.playing() && g_s.link.ask() == StateLink::Ask::Nothing && !g_s.link.reopen(now_ms())) return OnlineSessionStart::Local;
    for (;;) {
        switch (g_s.link.ask()) {
            case StateLink::Ask::Nothing:
                return OnlineSessionStart::Local;
            case StateLink::Ask::New:
                card_set_image({});
                return OnlineSessionStart::New;
            case StateLink::Ask::Load: {
                game::Decoded state = game::decode(g_s.link.document());
                if (state.status != game::DecodeStatus::Ok) {
                    NTR_LOG("[online] session: the server's state cannot be read: %s\n", state.error.c_str());
                    host_online_refuse_save();
                }
                card_set_image(std::move(state.image));
                return OnlineSessionStart::Loaded;
            }
            case StateLink::Ask::Restore:
                restore(wait);
                break;
            case StateLink::Ask::Question:
            case StateLink::Ask::Wait:
                wait();
                break;
        }
    }
}

void online_session_started(OnlineSessionStart how) {
    g_s.world = true;
    if (how == OnlineSessionStart::New) g_s.link.started(now_ms());
    if (how != OnlineSessionStart::Loaded) return;
    online::Notebook book;
    if (!online::notebook_of_document(g_s.link.document(), book)) host_online_refuse_save();
    g_s.link.loaded(book, now_ms());
}

}  // namespace ntr
