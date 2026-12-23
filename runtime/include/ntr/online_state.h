// The game's side of the online state protocol, `state.v1` (docs/online/STATE-PROTOCOL.md): the
// server holds the player's game, the running game sends what changes.
//
// Pure: no socket, no game memory, no window. The host (online_session.cpp) gives it what the game
// holds and what the server says, sends the messages it makes and does what it asks for.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ntr/json.h>

namespace ntr::online {

// --- The notebook: what goes in small changes ------------------------------------------------

struct NotebookPlayer {
    uint32_t xp = 0;
    uint8_t level = 0;
    std::vector<uint16_t> techniques;  // without the empty places
    bool operator==(const NotebookPlayer&) const = default;
};

struct Notebook {
    uint32_t money = 0, friendship = 0;
    std::map<uint16_t, uint8_t> items;  // those with a quantity above 0
    std::map<uint16_t, NotebookPlayer> players;
    bool operator==(const Notebook&) const = default;

    std::string check() const;  // the protocol's CRC-32, eight hexadecimal digits
};

// The one inside a save document (.iesave), read as the server reads it.
bool notebook_of_document(const std::string& text, Notebook& book);

// The changes, as {"money":-300,"why":"shop"}, from `book` to `now`, at most `limit` changes, which are applied to `book`. The players on one
// side only are left alone: they travel in a full state.
std::vector<std::string> take_notebook_changes(Notebook& book, const Notebook& now, const char* why, size_t limit);
// The two hold the same players (by number).
bool same_players(const Notebook& a, const Notebook& b);

// --- The snapshot's file ---------------------------------------------------------------------

// Sealed with a key only the server keeps (64 hexadecimal digits): ChaCha20, then HMAC-SHA-256.
// Empty when the key is not one.
std::vector<uint8_t> seal_snapshot(std::string_view key_hex, const std::vector<uint8_t>& nonce12, const std::string& meta,
                                   const std::vector<uint8_t>& state);
bool open_snapshot(std::string_view key_hex, const std::vector<uint8_t>& file, std::string& meta, std::vector<uint8_t>& state);
std::string sha256_hex(const void* data, size_t size);
void chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t* data, size_t size);

// --- The conversation with the server --------------------------------------------------------

// The running game, about once a second.
struct GameView {
    Notebook book;
    uint64_t story = 0;        // a print of everything the story sets
    uint64_t play_frames = 0;
    bool calm = false;         // a full state can be taken (the free overworld)
    bool in_match = false;     // a match against the game
    bool versus = false;       // a match between players: the server's
};

class StateLink {
public:
    // `kit`: this build of this game. `queue`: what queue_text() gave last, "" when nothing.
    // `snapshot_hash`: the hash of the snapshot's file on this PC, "" without one.
    void begin(std::string kit, const std::string& queue, std::string snapshot_hash);

    // --- from the server
    // `state`: the field of `welcome`; null when the server does not speak this protocol.
    void on_welcome(const Json& state, const std::string& character, uint64_t now_ms);
    void on_message(const Json& message, uint64_t now_ms);
    void on_disconnected();

    // --- to the server
    std::vector<std::string> take_outgoing();

    // --- what the host has to do
    enum class Ask : uint8_t {
        Nothing,
        Wait,      // the server's answer is on its way
        Question,  // « your session is still open »: answer()
        New,       // a character that never played: started()
        Load,      // document(): loaded()
        Restore,   // the snapshot, opened with resume_key(): restored() or not_restored()
    };
    Ask ask() const { return ask_; }
    void answer(bool yes, uint64_t now_ms);
    const std::string& document() const { return document_; }
    const std::string& resume_key() const { return resume_key_; }
    void started(uint64_t now_ms);
    void loaded(const Notebook& book, uint64_t now_ms);
    void restored(const std::string& meta, const Notebook& book, uint64_t now_ms);
    void not_restored(uint64_t now_ms);
    // The world is opened again from the start (a lost match, the end of the story): the server's
    // state is asked for again. False without the server: the last state of this PC then.
    bool reopen(uint64_t now_ms);

    bool active() const { return active_; }    // the server of this session speaks the protocol
    bool server_empty() const { return base_ == 0; }  // a new character: no full state there yet
    bool playing() const { return playing_; }  // the game in memory is the session's
    bool settled() const { return queue_.empty() && !full_ && unsent_snapshot_.empty() && !snapshot_sent_ms_; }
    int64_t closes_in_secs() const { return closes_in_; }
    int64_t seq() const { return seq_; }
    uint64_t last_look() const { return last_look_ms_; }

    void tick(const GameView& view, uint64_t now_ms);
    // The changes not sent yet leave now (a match ended, a snapshot, quit).
    void flush(const GameView& view, uint64_t now_ms, const char* why = "unknown");

    // A full state is wanted at the next calm moment; `text` is its .iesave.
    bool wants_full(uint64_t now_ms) const;
    void want_full() { want_full_ = true; }
    // The game writes it over a few frames: no batch leaves in between.
    void full_started() { writing_full_ = true; }
    void full_dropped() { writing_full_ = false; }
    // `story`: the print when the writing started.
    void on_full(std::string text, const Notebook& book, uint64_t story, bool quit, uint64_t now_ms);

    // The snapshot: flush(), then a capture of the game with the notebook of that very moment;
    // `meta` goes in its file. False: not now.
    bool wants_snapshot(const GameView& view, uint64_t now_ms) const;
    bool snapshot_meta(const Notebook& book, std::string& meta) const;
    const std::string& snapshot_key() const { return key_; }
    void on_snapshot(const std::string& meta, const std::string& hash, uint64_t now_ms);
    void snapshot_tried(uint64_t now_ms) { last_snapshot_ms_ = now_ms; }

    // What must survive the end of the program: written to disk each time it changes.
    std::string queue_text() const;
    bool take_queue_changed();

    // Something the player should be told, once.
    enum class Notice : uint8_t { None, ResumeRefused, PutBack, SessionOver };
    Notice take_notice();
    std::vector<std::string> take_log();

private:
    struct Batch {
        int64_t seq = 0, base = 0;
        std::string body;  // from "pending" to the end: it never changes
    };
    struct Full {
        uint32_t id = 0;
        int64_t seq = 0;
        std::string text, hash, reason;
    };

    void open(const char* mode, uint64_t now_ms);
    void choose(uint64_t now_ms);
    void opened(const Json& m, uint64_t now_ms);
    void refused(const Json& m, uint64_t now_ms);
    void receive(const Json& m, uint64_t now_ms);
    void put_back(uint64_t now_ms);
    void send_batch(const Batch& b);
    void send_full(const Full& f);
    void send_snapshot(uint64_t now_ms);
    void send_waiting(int64_t from, uint64_t now_ms);
    void drop_batches(int64_t up_to);
    void flushed_old(uint64_t now_ms);
    void say(std::string line) { log_.push_back(std::move(line)); }

    std::string kit_, disk_hash_;
    std::string character_;
    bool active_ = false;   // the server speaks the protocol
    bool playing_ = false;
    bool open_ = false;     // state_opened came on this connection
    bool sending_old_ = false;  // batches of the run before, at the start
    bool put_back_ = false;     // refused: everything waits for the state the server sends
    bool need_full_ = false;    // the server takes no batch before a full state
    Ask ask_ = Ask::Nothing;
    std::string opening_;       // the mode asked, until the answer
    uint64_t opening_ms_ = 0;

    std::string session_, key_, resume_key_;
    std::string offered_hash_, offered_kit_;  // welcome.resume
    int64_t offered_seq_ = 0, closes_in_ = 0;
    bool offered_ = false, server_pending_ = false;
    uint64_t batch_min_ms_ = 5000, snapshot_min_ms_ = 20000;

    int64_t base_ = 0, seq_ = 0;
    Notebook book_;             // what the server has once it has everything sent
    std::vector<Batch> queue_;  // not confirmed, in order
    std::optional<Full> full_;  // not confirmed
    uint32_t next_id_ = 1;
    bool story_known_ = false, moved_ = false, want_full_ = false, writing_full_ = false, was_match_ = false;
    uint64_t story_ = 0;        // of the last full state
    uint64_t last_look_ms_ = 0, last_batch_ms_ = 0, last_full_ms_ = 0, sent_ms_ = 0;
    uint64_t full_retry_ms_ = 0, hurry_until_ms_ = 0;

    std::string snapshot_hash_, unsent_snapshot_;
    int64_t snapshot_seq_ = 0;
    uint64_t last_snapshot_ms_ = 0, snapshot_sent_ms_ = 0;

    std::string document_, receiving_, receiving_hash_;
    uint32_t receiving_id_ = 0, receiving_next_ = 0;

    std::vector<std::string> out_, log_;
    bool queue_changed_ = false;
    Notice notice_ = Notice::None;
};

}  // namespace ntr::online
