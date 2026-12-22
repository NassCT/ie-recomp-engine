// The game's side of the online state protocol (ntr/online_state.h).
#include <ntr/online_state.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <ntr/common.h>

namespace ntr::online {

namespace {

constexpr size_t kMaxChanges = 200;       // in one batch
constexpr size_t kPartBytes = 8000;       // of a document in one message
constexpr size_t kMaxDocument = 1 << 20;
constexpr uint64_t kLookMs = 1000;        // the game is compared once a second
constexpr uint64_t kBatchHurryMs = 1000;  // between two batches when one cannot wait
constexpr uint64_t kFullEveryMs = 5 * 60 * 1000;
constexpr uint64_t kFullMinMs = 21 * 1000;   // the server takes one every 20 s
constexpr uint64_t kFullRetryMs = 60 * 1000;
constexpr uint64_t kAnswerMs = 15 * 1000;    // without an answer, sent again
constexpr uint64_t kCalmSnapshotMs = 60 * 1000;  // on the free overworld a full state is enough

uint32_t crc32(const std::vector<uint8_t>& data) {
    uint32_t crc = ~0u;
    for (const uint8_t b : data) {
        crc ^= b;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    return ~crc;
}

void put(std::vector<uint8_t>& to, uint64_t value, int bytes) {
    for (int k = 0; k < bytes; k++) to.push_back(uint8_t(value >> (8 * k)));
}

std::string json_text(const std::string& text) { return json_write_compact(Json(text)); }

std::string number(int64_t n) { return std::to_string(n); }

int64_t whole(const Json& object, const char* key, int64_t otherwise = 0) {
    const double n = object.get(key).as_number(double(otherwise));
    return n >= -9.0e15 && n <= 9.0e15 ? int64_t(n) : otherwise;
}

std::vector<uint8_t> unhex(std::string_view text) {
    std::vector<uint8_t> bytes;
    if (text.size() % 2) return bytes;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t k = 0; k < text.size(); k += 2) {
        const int hi = digit(text[k]), lo = digit(text[k + 1]);
        if (hi < 0 || lo < 0) return {};
        bytes.push_back(uint8_t(hi * 16 + lo));
    }
    return bytes;
}

std::vector<uint8_t> digest(std::initializer_list<std::pair<const void*, size_t>> parts) {
    Sha256 h;
    for (const auto& [data, size] : parts) h.update(static_cast<const uint8_t*>(data), size);
    return unhex(h.hex());
}

std::vector<uint8_t> hmac(const std::vector<uint8_t>& key32, const uint8_t* data, size_t size) {
    std::array<uint8_t, 64> inner, outer;
    inner.fill(0x36);
    outer.fill(0x5C);
    for (size_t k = 0; k < key32.size(); k++) inner[k] ^= key32[k], outer[k] ^= key32[k];
    const std::vector<uint8_t> first = digest({{inner.data(), inner.size()}, {data, size}});
    return digest({{outer.data(), outer.size()}, {first.data(), first.size()}});
}

// "IE3MOMNT", u32 version, 12 bytes of nonce, the sealed text, 32 bytes of HMAC.
constexpr char kSealMagic[8] = {'I', 'E', '3', 'M', 'O', 'M', 'N', 'T'};
constexpr size_t kSealHead = 24, kSealTail = 32;

bool seal_keys(std::string_view key_hex, std::vector<uint8_t>& cipher, std::vector<uint8_t>& mac) {
    const std::vector<uint8_t> key = unhex(key_hex);
    if (key.size() != 32) return false;
    cipher = digest({{key.data(), key.size()}, {"cipher", 6}});
    mac = digest({{key.data(), key.size()}, {"mac", 3}});
    return true;
}

}  // namespace

// --- The notebook -------------------------------------------------------------------------------

std::string Notebook::check() const {
    std::vector<uint8_t> b;
    put(b, money, 4);
    put(b, friendship, 4);
    for (const auto& [item, n] : items) {
        put(b, item, 2);
        put(b, n, 1);
    }
    put(b, 0xFFFF, 2);
    for (const auto& [uid, p] : players) {
        put(b, uid, 2);
        put(b, p.xp, 4);
        put(b, p.level, 1);
        put(b, p.techniques.size(), 1);
        for (const uint16_t t : p.techniques) put(b, t, 2);
    }
    char text[9];
    std::snprintf(text, sizeof text, "%08" PRIx32, crc32(b));
    return text;
}

bool notebook_of_document(const std::string& text, Notebook& book) {
    Json document;
    std::string error;
    book = {};
    if (!json_parse(text, document, error)) return false;
    const Json& state = document.get("state");
    if (!state.is_object()) return false;
    book.money = uint32_t(whole(state.get("profile"), "money"));
    book.friendship = uint32_t(whole(state.get("profile"), "friendship"));
    for (const auto& [item, n] : state.get("items").members()) {
        if (const int64_t count = int64_t(n.as_number()); count > 0) {
            book.items[uint16_t(std::strtoul(item.c_str(), nullptr, 10))] = uint8_t(count);
        }
    }
    for (const Json& p : state.get("players").items()) {
        const uint16_t uid = uint16_t(whole(p, "uid"));
        if (uid == 0) continue;
        NotebookPlayer& q = book.players[uid];
        q = {uint32_t(whole(p, "xp")), uint8_t(whole(p, "level")), {}};
        for (const Json& t : p.get("techniques").items()) {
            if (const uint16_t id = uint16_t(t.as_number())) q.techniques.push_back(id);
        }
    }
    return true;
}

std::vector<std::string> take_notebook_changes(Notebook& book, const Notebook& now, const char* why, size_t limit) {
    std::vector<std::string> list;
    const std::string tail = std::string(",\"why\":\"") + why + "\"}";
    const auto room = [&] { return list.size() < limit; };
    if (now.money != book.money && room()) {
        list.push_back("{\"money\":" + number(int64_t(now.money) - book.money) + tail);
        book.money = now.money;
    }
    if (now.friendship != book.friendship && room()) {
        list.push_back("{\"friendship\":" + number(int64_t(now.friendship) - book.friendship) + tail);
        book.friendship = now.friendship;
    }
    std::vector<uint16_t> items;
    for (const auto& [item, n] : book.items) items.push_back(item);
    for (const auto& [item, n] : now.items) {
        if (!book.items.contains(item)) items.push_back(item);
    }
    std::sort(items.begin(), items.end());
    for (const uint16_t item : items) {
        const auto had = std::as_const(book.items).find(item), has = now.items.find(item);
        const int before = had == book.items.end() ? 0 : had->second, after = has == now.items.end() ? 0 : has->second;
        if (before == after) continue;
        if (!room()) break;
        list.push_back("{\"item\":" + number(item) + ",\"by\":" + number(after - before) + tail);
        if (after) book.items[item] = uint8_t(after);
        else book.items.erase(item);
    }
    for (auto& [uid, p] : book.players) {
        const auto found = now.players.find(uid);
        if (found == now.players.end() || found->second == p) continue;
        if (!room()) break;
        const NotebookPlayer& q = found->second;
        std::string text = "{\"player\":" + number(uid);
        if (q.xp != p.xp) text += ",\"xp\":" + number(q.xp);
        if (q.level != p.level) text += ",\"level\":" + number(q.level);
        if (q.techniques != p.techniques) {
            text += ",\"techniques\":[";
            for (size_t k = 0; k < q.techniques.size(); k++) text += (k ? "," : "") + number(q.techniques[k]);
            text += "]";
        }
        list.push_back(text + tail);
        p = q;
    }
    return list;
}

bool same_players(const Notebook& a, const Notebook& b) {
    return a.players.size() == b.players.size() &&
           std::equal(a.players.begin(), a.players.end(), b.players.begin(),
                      [](const auto& x, const auto& y) { return x.first == y.first; });
}

// --- The snapshot's file --------------------------------------------------------------------------

std::string sha256_hex(const void* data, size_t size) {
    Sha256 h;
    h.update(static_cast<const uint8_t*>(data), size);
    return h.hex();
}

// RFC 8439, 2.4.
void chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t* data, size_t size) {
    const auto word = [](const uint8_t* p) {
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    };
    uint32_t in[16] = {0x61707865, 0x3320646E, 0x79622D32, 0x6B206574};
    for (int k = 0; k < 8; k++) in[4 + k] = word(key + 4 * k);
    in[12] = counter;
    for (int k = 0; k < 3; k++) in[13 + k] = word(nonce + 4 * k);
    const auto turn = [](uint32_t v, int n) { return (v << n) | (v >> (32 - n)); };
    while (size > 0) {
        uint32_t x[16];
        std::memcpy(x, in, sizeof x);
        const auto quarter = [&](int a, int b, int c, int d) {
            x[a] += x[b], x[d] = turn(x[d] ^ x[a], 16);
            x[c] += x[d], x[b] = turn(x[b] ^ x[c], 12);
            x[a] += x[b], x[d] = turn(x[d] ^ x[a], 8);
            x[c] += x[d], x[b] = turn(x[b] ^ x[c], 7);
        };
        for (int round = 0; round < 10; round++) {
            quarter(0, 4, 8, 12), quarter(1, 5, 9, 13), quarter(2, 6, 10, 14), quarter(3, 7, 11, 15);
            quarter(0, 5, 10, 15), quarter(1, 6, 11, 12), quarter(2, 7, 8, 13), quarter(3, 4, 9, 14);
        }
        const size_t n = std::min<size_t>(size, 64);
        for (size_t k = 0; k < n; k++) data[k] ^= uint8_t((x[k / 4] + in[k / 4]) >> (8 * (k % 4)));
        in[12]++;
        data += n;
        size -= n;
    }
}

std::vector<uint8_t> seal_snapshot(std::string_view key_hex, const std::vector<uint8_t>& nonce12, const std::string& meta,
                                   const std::vector<uint8_t>& state) {
    std::vector<uint8_t> cipher, mac, file;
    if (!seal_keys(key_hex, cipher, mac) || nonce12.size() != 12) return file;
    file.reserve(kSealHead + 4 + meta.size() + state.size() + kSealTail);
    file.insert(file.end(), kSealMagic, kSealMagic + 8);
    put(file, 1, 4);
    file.insert(file.end(), nonce12.begin(), nonce12.end());
    put(file, meta.size(), 4);
    file.insert(file.end(), meta.begin(), meta.end());
    file.insert(file.end(), state.begin(), state.end());
    chacha20_xor(cipher.data(), nonce12.data(), 1, file.data() + kSealHead, file.size() - kSealHead);
    const std::vector<uint8_t> tag = hmac(mac, file.data(), file.size());
    file.insert(file.end(), tag.begin(), tag.end());
    return file;
}

bool open_snapshot(std::string_view key_hex, const std::vector<uint8_t>& file, std::string& meta, std::vector<uint8_t>& state) {
    std::vector<uint8_t> cipher, mac;
    if (!seal_keys(key_hex, cipher, mac) || file.size() < kSealHead + 4 + kSealTail) return false;
    if (std::memcmp(file.data(), kSealMagic, 8) != 0 || file[8] != 1 || file[9] || file[10] || file[11]) return false;
    const size_t end = file.size() - kSealTail;
    const std::vector<uint8_t> tag = hmac(mac, file.data(), end);
    if (!std::equal(tag.begin(), tag.end(), file.begin() + std::ptrdiff_t(end))) return false;
    std::vector<uint8_t> text(file.begin() + kSealHead, file.begin() + std::ptrdiff_t(end));
    chacha20_xor(cipher.data(), file.data() + 12, 1, text.data(), text.size());
    const size_t size = size_t(text[0]) | size_t(text[1]) << 8 | size_t(text[2]) << 16 | size_t(text[3]) << 24;
    if (size > text.size() - 4) return false;
    meta.assign(text.begin() + 4, text.begin() + 4 + std::ptrdiff_t(size));
    state.assign(text.begin() + 4 + std::ptrdiff_t(size), text.end());
    return true;
}

// --- The conversation -----------------------------------------------------------------------------

void StateLink::begin(std::string kit, const std::string& queue, std::string snapshot_hash) {
    *this = StateLink{};
    kit_ = std::move(kit);
    disk_hash_ = std::move(snapshot_hash);
    Json q;
    std::string error;
    if (queue.empty() || !json_parse(queue, q, error)) return;
    character_ = q.get("character").as_string();
    session_ = q.get("session").as_string();
    base_ = whole(q, "base");
    for (const Json& b : q.get("batches").items()) {
        queue_.push_back({whole(b, "seq"), whole(b, "base"), b.get("body").as_string()});
        seq_ = queue_.back().seq;
    }
    if (const Json& f = q.get("full"); f.is_object()) {
        const std::string& text = f.get("text").as_string();
        full_ = Full{next_id_++, whole(f, "seq"), text, sha256_hex(text.data(), text.size()), f.get("reason").as_string()};
        seq_ = std::max(seq_, full_->seq);
    }
}

std::string StateLink::queue_text() const {
    if (queue_.empty() && !full_) return "";
    std::string text = "{\"character\":" + json_text(character_) + ",\"session\":" + json_text(session_) + ",\"base\":" + number(base_) +
                       ",\"batches\":[";
    for (size_t k = 0; k < queue_.size(); k++) {
        text += std::string(k ? "," : "") + "\n{\"seq\":" + number(queue_[k].seq) + ",\"base\":" + number(queue_[k].base) +
                ",\"body\":" + json_text(queue_[k].body) + "}";
    }
    text += "]";
    if (full_) {
        text += ",\n\"full\":{\"seq\":" + number(full_->seq) + ",\"reason\":" + json_text(full_->reason) + ",\"text\":" + json_text(full_->text) + "}";
    }
    return text + "}\n";
}

bool StateLink::take_queue_changed() { return std::exchange(queue_changed_, false); }
std::vector<std::string> StateLink::take_outgoing() { return std::exchange(out_, {}); }
std::vector<std::string> StateLink::take_log() { return std::exchange(log_, {}); }
StateLink::Notice StateLink::take_notice() { return std::exchange(notice_, Notice::None); }

void StateLink::on_welcome(const Json& w, const std::string& character, uint64_t now) {
    open_ = false;
    out_.clear();
    opening_.clear();
    receiving_id_ = 0;
    active_ = w.is_object() && whole(w, "version") == 1;
    if (!active_) return;
    batch_min_ms_ = uint64_t(std::max<int64_t>(whole(w, "batch_min_ms", 5000), 1000));
    snapshot_min_ms_ = uint64_t(std::max<int64_t>(whole(w, "snapshot_min_ms", 20000), 10000));
    const Json& r = w.get("resume");
    offered_ = r.is_object();
    offered_seq_ = whole(r, "seq");
    offered_hash_ = r.get("hash").as_string();
    offered_kit_ = r.get("kit").as_string();
    closes_in_ = whole(r, "closes_in_secs");
    server_pending_ = !w.get("pending_from").is_null();
    const std::string& theirs = w.get("session").as_string();
    if (playing_) {  // the game never stopped
        character_ = character;
        return open("live", now);
    }
    ask_ = Ask::Wait;
    const bool ours = character_ == character && session_ == theirs && !w.get("new_session").as_bool();
    character_ = character;
    if (!queue_.empty() || full_) {
        if (ours) {  // the run before ended with changes the server has not got
            sending_old_ = true;
            say("changes kept from the last session: " + number(int64_t(queue_.size())) + (full_ ? " and a full state" : ""));
            return open("live", now);
        }
        say("changes of a session that is over are left out");
        queue_.clear();
        full_.reset();
        queue_changed_ = true;
    }
    session_ = theirs;
    choose(now);
}

void StateLink::choose(uint64_t now) {
    sending_old_ = false;
    if (offered_ && !disk_hash_.empty() && disk_hash_ == offered_hash_ && kit_ == offered_kit_) {
        ask_ = Ask::Question;
        return;
    }
    if (offered_) say(disk_hash_.empty() ? "a session is open, its last moment is on another PC" : "a session is open, its last moment is another one");
    ask_ = Ask::Wait;
    open("fresh", now);
}

void StateLink::answer(bool yes, uint64_t now) {
    if (ask_ != Ask::Question) return;
    ask_ = Ask::Wait;
    open(yes ? "resume" : "fresh", now);
}

void StateLink::open(const char* mode, uint64_t now) {
    opening_ = mode;
    opening_ms_ = now;
    open_ = false;
    std::string text = "{\"type\":\"state_open\",\"mode\":\"" + opening_ + "\",\"session\":" + json_text(session_);
    if (opening_ == "resume") {
        text += ",\"seq\":" + number(offered_seq_) + ",\"hash\":" + json_text(offered_hash_) + ",\"kit\":" + json_text(kit_);
    }
    out_.push_back(text + "}");
}

void StateLink::on_disconnected() {
    open_ = false;
    opening_.clear();
    receiving_id_ = 0;
    out_.clear();
    snapshot_sent_ms_ = 0;
}

void StateLink::on_message(const Json& m, uint64_t now) {
    const std::string& type = m.get("type").as_string();
    if (type == "state_opened") return opened(m, now);
    if (type == "state_refused") return refused(m, now);
    if (type == "state_full") return receive(m, now);
    if (type == "state_ack") {
        drop_batches(whole(m, "seq"));
        sent_ms_ = now;
    } else if (type == "state_full_ack") {
        if (full_ && full_->id == uint32_t(whole(m, "id"))) {
            base_ = whole(m, "base");
            full_.reset();
            queue_changed_ = true;
            say("full state " + number(base_) + " kept by the server");
        }
        drop_batches(whole(m, "seq"));
        sent_ms_ = now;
    } else if (type == "state_need") {
        if (m.get("full").as_bool()) {
            say("the server asks for a full state (" + m.get("reason").as_string() + ")");
            need_full_ = true;
        } else {
            send_waiting(whole(m, "from_seq"), now);
        }
    } else if (type == "state_snapshot_ack") {
        snapshot_sent_ms_ = 0;
    }
    flushed_old(now);
}

void StateLink::opened(const Json& m, uint64_t now) {
    if (opening_.empty() || m.get("mode").as_string() != opening_) return;
    const std::string mode = std::exchange(opening_, "");
    session_ = m.get("session").as_string();
    key_ = m.get("snapshot_key").as_string();
    base_ = whole(m, "base");
    const int64_t last = whole(m, "seq");
    say("session opened (" + mode + "), full state " + number(base_) + ", change " + number(last));
    if (mode == "live") {
        open_ = true;
        drop_batches(last);
        seq_ = std::max(seq_, last);
        send_waiting(0, now);
        if (!unsent_snapshot_.empty()) send_snapshot(now);
        flushed_old(now);
        return;
    }
    queue_.clear();
    full_.reset();
    queue_changed_ = true;
    unsent_snapshot_.clear();
    seq_ = last;
    if (mode == "resume") {
        resume_key_ = m.get("resume_key").as_string();
        ask_ = Ask::Restore;
    } else if (base_ == 0) {
        ask_ = Ask::New;
    } else {
        ask_ = Ask::Wait;  // the state follows
        opening_ms_ = now;
    }
}

void StateLink::receive(const Json& m, uint64_t now) {
    const uint32_t id = uint32_t(whole(m, "id")), part = uint32_t(whole(m, "part"));
    if (part == 0) {
        receiving_id_ = id;
        receiving_next_ = 0;
        receiving_.clear();
        receiving_hash_ = m.get("hash").as_string();
    }
    if (id != receiving_id_ || part != receiving_next_ || receiving_.size() > kMaxDocument) {
        receiving_id_ = 0;
        return;  // asked again by tick()
    }
    receiving_ += m.get("text").as_string();
    if (++receiving_next_ < uint32_t(whole(m, "parts"))) return;
    receiving_id_ = 0;
    if (sha256_hex(receiving_.data(), receiving_.size()) != receiving_hash_) return say("the state came damaged");
    document_ = std::move(receiving_);
    base_ = whole(m, "base");
    seq_ = whole(m, "seq");
    opening_ms_ = now;
    say("full state " + number(base_) + " received (" + m.get("reason").as_string() + "), change " + number(seq_));
    ask_ = Ask::Load;
}

void StateLink::refused(const Json& m, uint64_t now) {
    const std::string& what = m.get("what").as_string();
    const std::string& reason = m.get("reason").as_string();
    say("the server refused: " + what + " (" + reason + ")");
    if (what == "resume") {
        notice_ = Notice::ResumeRefused;
        ask_ = Ask::Wait;
        return open("fresh", now);
    }
    if (what == "live") {  // the session is over
        if (playing_) {
            notice_ = Notice::SessionOver;
            put_back(now);
        }
        return open("fresh", now);
    }
    if (what == "batch" || what == "full") {
        notice_ = Notice::PutBack;
        put_back(now);
    } else if (what == "message") {
        open_ = false;
        if (reason == "not_open") open("live", now);
    } else if (what == "snapshot") {
        snapshot_sent_ms_ = 0;
    }
    flushed_old(now);
}

// What was sent is void: the state the server has follows.
void StateLink::put_back(uint64_t now) {
    queue_.clear();
    full_.reset();
    queue_changed_ = true;
    unsent_snapshot_.clear();
    snapshot_sent_ms_ = 0;
    put_back_ = true;
    opening_ms_ = now;
    full_retry_ms_ = now + kFullRetryMs;
}

// The changes of the run before are at the server, or never will be: now the start can go on.
void StateLink::flushed_old(uint64_t now) {
    if (!sending_old_ || !open_ || (!queue_.empty() || full_)) return;
    sending_old_ = put_back_ = need_full_ = false;
    offered_ = false;  // what was just confirmed came after that moment
    ask_ = Ask::Wait;
    open("fresh", now);
}

void StateLink::started(uint64_t now) {
    ask_ = Ask::Nothing;
    playing_ = open_ = true;
    book_ = {};
    story_known_ = moved_ = put_back_ = want_full_ = writing_full_ = was_match_ = false;
    need_full_ = true;  // the server knows nothing of this character yet
    disk_hash_.clear();
    last_full_ms_ = last_snapshot_ms_ = now;
}

void StateLink::loaded(const Notebook& book, uint64_t now) {
    out_.push_back("{\"type\":\"state_loaded\",\"hash\":\"" + sha256_hex(document_.data(), document_.size()) + "\"}");
    document_.clear();
    ask_ = Ask::Nothing;
    playing_ = open_ = true;
    book_ = book;
    story_known_ = moved_ = put_back_ = need_full_ = want_full_ = writing_full_ = was_match_ = false;
    disk_hash_.clear();
    last_full_ms_ = last_snapshot_ms_ = now;
}

void StateLink::restored(const std::string& meta, const Notebook& book, uint64_t now) {
    Json m;
    std::string error;
    json_parse(meta, m, error);
    resume_key_.clear();
    disk_hash_.clear();
    ask_ = Ask::Nothing;
    playing_ = open_ = true;
    // Only the players the server knows: the others wait for a full state, as before.
    book_ = book;
    std::erase_if(book_.players, [&](const auto& p) {
        const std::vector<Json>& known = m.get("players").items();
        return std::none_of(known.begin(), known.end(), [&](const Json& uid) { return uid.as_number() == p.first; });
    });
    want_full_ = !same_players(book, book_);
    writing_full_ = was_match_ = false;
    story_ = std::strtoull(m.get("story").as_string().c_str(), nullptr, 16);
    story_known_ = m.get("story").is_string();
    moved_ = m.get("moved").as_bool() || server_pending_;
    need_full_ = m.get("need_full").as_bool();
    put_back_ = false;
    last_full_ms_ = last_snapshot_ms_ = now;
}

void StateLink::not_restored(uint64_t now) {
    resume_key_.clear();
    disk_hash_.clear();
    notice_ = Notice::ResumeRefused;
    ask_ = Ask::Wait;
    open("fresh", now);
}

bool StateLink::reopen(uint64_t now) {
    if (!playing_ || !open_) return false;
    playing_ = false;
    ask_ = Ask::Wait;
    open("fresh", now);
    return true;
}

void StateLink::tick(const GameView& view, uint64_t now) {
    if (!active_) return;
    // No answer to an opening, or a state that did not come whole: asked again.
    const bool waiting = !opening_.empty() || (ask_ == Ask::Wait && !sending_old_) || put_back_;
    if (waiting && ask_ != Ask::Load && now - opening_ms_ > kAnswerMs) {
        if (put_back_ && base_ == 0) {  // nothing to go back to: a full state again, later
            put_back_ = false;
            need_full_ = true;
        } else {
            return open(opening_.empty() ? "fresh" : std::string(opening_).c_str(), now);
        }
    }
    if (sending_old_ && open_ && now - opening_ms_ > 2 * kAnswerMs) {
        queue_.clear();
        full_.reset();
        queue_changed_ = true;
        flushed_old(now);
    }
    if (!playing_ || put_back_ || now - last_look_ms_ < kLookMs) return;
    last_look_ms_ = now;
    if (!story_known_) {
        story_ = view.story;
        story_known_ = true;
    }
    if (view.story != story_) moved_ = true;
    if (!same_players(view.book, book_)) want_full_ = true;  // a new player goes in a full state
    if (was_match_ && !view.in_match) {
        want_full_ = true;
        hurry_until_ms_ = now + batch_min_ms_;
    }
    was_match_ = view.in_match;
    if (now - last_batch_ms_ >= (now < hurry_until_ms_ ? kBatchHurryMs : batch_min_ms_)) {
        flush(view, now, now < hurry_until_ms_ ? "match" : "unknown");
    }
    if (open_ && (!queue_.empty() || full_) && now - sent_ms_ > kAnswerMs) send_waiting(0, now);
    if (snapshot_sent_ms_ && now - snapshot_sent_ms_ > kAnswerMs) snapshot_sent_ms_ = 0;
}

void StateLink::flush(const GameView& view, uint64_t now, const char* why) {
    if (!playing_ || put_back_ || need_full_ || writing_full_) return;
    if (story_known_ && view.story != story_) moved_ = true;
    for (;;) {
        const std::vector<std::string> changes = take_notebook_changes(book_, view.book, why, kMaxChanges);
        if (changes.empty()) return;
        std::string body = std::string("\"pending\":") + (moved_ ? "true" : "false") + ",\"play_frames\":" + number(int64_t(view.play_frames)) +
                           ",\"changes\":[";
        for (size_t k = 0; k < changes.size(); k++) body += (k ? "," : "") + changes[k];
        body += "],\"check\":\"" + book_.check() + "\"}";
        queue_.push_back({++seq_, base_, std::move(body)});
        queue_changed_ = true;
        last_batch_ms_ = now;
        if (open_) {
            if (queue_.size() == 1 && !full_) sent_ms_ = now;
            send_batch(queue_.back());
        }
    }
}

void StateLink::send_batch(const Batch& b) {
    out_.push_back("{\"type\":\"state_batch\",\"session\":" + json_text(session_) + ",\"seq\":" + number(b.seq) + ",\"base\":" + number(b.base) +
                   "," + b.body);
}

void StateLink::send_full(const Full& f) {
    std::vector<std::string_view> parts;
    for (std::string_view rest = f.text; !rest.empty();) {
        size_t n = std::min(rest.size(), kPartBytes);
        while (n < rest.size() && (uint8_t(rest[n]) & 0xC0) == 0x80) n--;  // a character stays whole
        parts.push_back(rest.substr(0, n));
        rest.remove_prefix(n);
    }
    for (size_t k = 0; k < parts.size(); k++) {
        out_.push_back("{\"type\":\"state_full\",\"session\":" + json_text(session_) + ",\"id\":" + number(f.id) + ",\"seq\":" + number(f.seq) +
                       ",\"reason\":" + json_text(f.reason) + ",\"part\":" + number(int64_t(k)) + ",\"parts\":" + number(int64_t(parts.size())) +
                       ",\"size\":" + number(int64_t(f.text.size())) + ",\"hash\":\"" + f.hash + "\",\"text\":" + json_text(std::string(parts[k])) + "}");
    }
}

// Everything not confirmed, in the order it was made: a full state goes after the batches inside it.
void StateLink::send_waiting(int64_t from, uint64_t now) {
    sent_ms_ = now;
    bool full_sent = !full_;
    for (const Batch& b : queue_) {
        if (!full_sent && b.seq > full_->seq) {
            send_full(*full_);
            full_sent = true;
        }
        if (b.seq >= from) send_batch(b);
    }
    if (!full_sent) send_full(*full_);
}

void StateLink::drop_batches(int64_t up_to) {
    const size_t before = queue_.size();
    std::erase_if(queue_, [&](const Batch& b) { return b.seq <= up_to; });
    if (queue_.size() != before) queue_changed_ = true;
}

bool StateLink::wants_full(uint64_t now) const {
    if (!playing_ || put_back_ || full_ || now < full_retry_ms_) return false;
    if (last_full_ms_ && now - last_full_ms_ < kFullMinMs && !need_full_) return false;
    return need_full_ || moved_ || want_full_ || now - last_full_ms_ >= kFullEveryMs;
}

void StateLink::on_full(std::string text, const Notebook& book, uint64_t story, bool quit, uint64_t now) {
    writing_full_ = false;
    if (!playing_ || put_back_) return;
    const char* reason = quit ? "quit" : base_ == 0 ? "new_character" : need_full_ ? "asked" : moved_ ? "story" : "calm";
    const std::string hash = sha256_hex(text.data(), text.size());
    full_ = Full{next_id_++, seq_, std::move(text), hash, reason};
    book_ = book;
    story_ = story;
    story_known_ = true;
    moved_ = need_full_ = want_full_ = false;
    last_full_ms_ = sent_ms_ = now;
    queue_changed_ = true;
    if (open_) send_full(*full_);
}

bool StateLink::wants_snapshot(const GameView& view, uint64_t now) const {
    if (!active_ || !playing_ || put_back_ || need_full_ || writing_full_ || view.versus || key_.empty()) return false;
    return now - last_snapshot_ms_ >= (view.calm ? std::max(kCalmSnapshotMs, snapshot_min_ms_) : snapshot_min_ms_);
}

bool StateLink::snapshot_meta(const Notebook& book, std::string& meta) const {
    if (!active_ || !playing_ || put_back_ || writing_full_) return false;
    // A new player waits for a full state; anything else that differs is a change no batch has.
    Notebook known = book_;
    if (!take_notebook_changes(known, book, "unknown", 1).empty()) return false;
    char story[24];
    std::snprintf(story, sizeof story, "%016" PRIx64, story_);
    meta = "{\"character\":" + json_text(character_) + ",\"session\":" + json_text(session_) + ",\"seq\":" + number(seq_) + ",\"kit\":" + json_text(kit_) +
           (story_known_ ? ",\"story\":\"" + std::string(story) + "\"" : "") + ",\"moved\":" + (moved_ ? "true" : "false") +
           ",\"need_full\":" + (need_full_ ? "true" : "false") + ",\"players\":[";
    for (const auto& [uid, p] : book_.players) meta += (meta.back() == '[' ? "" : ",") + number(uid);
    meta += "]}";
    return true;
}

void StateLink::on_snapshot(const std::string& meta, const std::string& hash, uint64_t now) {
    Json m;
    std::string error;
    if (!json_parse(meta, m, error) || m.get("session").as_string() != session_) return;
    snapshot_seq_ = whole(m, "seq");
    unsent_snapshot_ = hash;
    if (open_) send_snapshot(now);
}

void StateLink::send_snapshot(uint64_t now) {
    const std::string hash = std::exchange(unsent_snapshot_, "");
    if (snapshot_seq_ != seq_) return;  // a change came since: the server would refuse it
    out_.push_back("{\"type\":\"state_snapshot\",\"session\":" + json_text(session_) + ",\"seq\":" + number(snapshot_seq_) + ",\"hash\":\"" + hash +
                   "\",\"kit\":" + json_text(kit_) + "}");
    snapshot_sent_ms_ = now;
}

}  // namespace ntr::online
