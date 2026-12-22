// The game's side of the online state protocol (runtime/src/online_state.cpp), without a server.
#include <ntr/online_state.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace ntr {  // hash.cpp's file reader: not used here
FILE* open_file(const std::filesystem::path&, const char*) { return nullptr; }
const unsigned char* map_file(const std::string&, size_t&) { return nullptr; }
void unmap_file(const unsigned char*, size_t) {}
std::filesystem::path fs_path(const std::string& s) { return s; }
}

using namespace ntr;
using namespace ntr::online;

namespace {

int g_bad = 0;
#define CHECK(x)                                                    \
    do {                                                            \
        if (!(x)) {                                                 \
            std::printf("line %d: %s\n", __LINE__, #x);             \
            g_bad++;                                                \
        }                                                           \
    } while (0)

const std::string kKey(64, 'a');

Json parse(const std::string& text) {
    Json j;
    std::string error;
    if (!json_parse(text, j, error)) std::printf("bad JSON: %s\n", text.c_str()), g_bad++;
    return j;
}

Json welcome(int base, int seq, bool fresh_session, const std::string& resume = "null", const char* session = "s1") {
    return parse("{\"version\":1,\"session\":\"" + std::string(session) + "\",\"new_session\":" + (fresh_session ? "true" : "false") +
                 ",\"base\":" + std::to_string(base) + ",\"seq\":" + std::to_string(seq) +
                 ",\"pending_from\":null,\"keep_secs\":600,\"batch_min_ms\":5000,\"snapshot_min_ms\":20000,\"resume\":" + resume + "}");
}

Json opened(const char* mode, const char* session, int base, int seq, const char* more = "") {
    return parse("{\"type\":\"state_opened\",\"mode\":\"" + std::string(mode) + "\",\"session\":\"" + session + "\",\"base\":" +
                 std::to_string(base) + ",\"seq\":" + std::to_string(seq) + ",\"snapshot_key\":\"" + kKey + "\"" + more + "}");
}

const std::string kDocument =
    R"({"format":"ie-recomp-save","state":{"profile":{"money":1000,"friendship":5},"items":{"12":2,"13":0},)"
    R"("players":[{"slot":0,"uid":1,"xp":10,"level":3,"techniques":[31,0,44]},{"slot":1,"uid":0}]}})";

Json state_full(int base, int seq, const std::string& text) {
    Json j = parse("{\"type\":\"state_full\",\"id\":1,\"base\":" + std::to_string(base) + ",\"seq\":" + std::to_string(seq) +
                   ",\"reason\":\"open\",\"part\":0,\"parts\":1}");
    j.set("hash", sha256_hex(text.data(), text.size()));
    j.set("text", text);
    return j;
}

// One message is waiting, of this type.
Json only(StateLink& link, const char* type) {
    const std::vector<std::string> list = link.take_outgoing();
    if (list.size() != 1) {
        std::printf("%zu messages instead of one %s\n", list.size(), type), g_bad++;
        return {};
    }
    Json j = parse(list[0]);
    if (j.get("type").as_string() != type) std::printf("%s instead of %s\n", list[0].c_str(), type), g_bad++;
    return j;
}

GameView view_of(const Notebook& book, uint64_t story = 7) {
    GameView v;
    v.book = book;
    v.story = story;
    v.calm = true;
    return v;
}

// A game loaded from the server's state, playing.
Notebook play(StateLink& link, uint64_t now) {
    link.begin("kit", "", "");
    link.on_welcome(welcome(3, 9, true), "c1", now);
    CHECK(only(link, "state_open").get("mode").as_string() == "fresh");
    link.on_message(opened("fresh", "s1", 3, 9), now);
    CHECK(link.ask() == StateLink::Ask::Wait);
    link.on_message(state_full(3, 9, kDocument), now);
    CHECK(link.ask() == StateLink::Ask::Load && link.document() == kDocument);
    Notebook book;
    CHECK(notebook_of_document(link.document(), book));
    link.loaded(book, now);
    CHECK(only(link, "state_loaded").get("hash").as_string() == sha256_hex(kDocument.data(), kDocument.size()));
    link.tick(view_of(book), now);
    CHECK(link.playing() && link.take_outgoing().empty());
    return book;
}

void test_notebook() {
    Notebook b;
    CHECK(notebook_of_document(kDocument, b));
    CHECK(b.money == 1000 && b.items.size() == 1 && b.items[12] == 2 && b.players.size() == 1);
    CHECK((b.players[1] == NotebookPlayer{10, 3, {31, 44}}));
    Notebook now = b;
    now.money = 700;
    now.items.erase(12);
    now.items[20] = 1;
    now.players[1] = {15, 4, {31, 44, 50}};
    now.players[9] = {1, 1, {}};  // a new one: in a full state only
    const auto list = take_notebook_changes(b, now, "shop", 200);
    CHECK(list.size() == 4);
    CHECK(list[0] == R"({"money":-300,"why":"shop"})");
    CHECK(list[1] == R"({"item":12,"by":-2,"why":"shop"})");
    CHECK(list[2] == R"({"item":20,"by":1,"why":"shop"})");
    CHECK(list[3] == R"({"player":1,"xp":15,"level":4,"techniques":[31,44,50],"why":"shop"})");
    CHECK(!b.players.contains(9) && !same_players(b, now));
    CHECK(take_notebook_changes(b, now, "shop", 200).empty());
    // zlib.crc32(struct.pack("<IIHBHHIBBHH", 1000, 5, 12, 2, 0xFFFF, 1, 10, 3, 2, 31, 44))
    Notebook c;
    notebook_of_document(kDocument, c);
    CHECK(c.check() == "c8b03b9b");
}

void test_seal() {
    // RFC 8439, 2.4.2.
    uint8_t key[32], text[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    for (int k = 0; k < 32; k++) key[k] = uint8_t(k);
    const uint8_t nonce[12] = {0, 0, 0, 0, 0, 0, 0, 0x4A, 0, 0, 0, 0};
    chacha20_xor(key, nonce, 1, text, 114);
    const uint8_t first[8] = {0x6E, 0x2E, 0x35, 0x9A, 0x25, 0x68, 0xF9, 0x80}, last[4] = {0x5E, 0x42, 0x87, 0x4D};
    CHECK(std::memcmp(text, first, 8) == 0 && std::memcmp(text + 110, last, 4) == 0);

    const std::vector<uint8_t> state(100000, 7), n(12, 3);
    std::vector<uint8_t> file = seal_snapshot(kKey, n, "{}", state), out;
    std::string meta;
    CHECK(open_snapshot(kKey, file, meta, out) && meta == "{}" && out == state);
    CHECK(!open_snapshot(std::string(64, 'b'), file, meta, out));
    file[500] ^= 1;
    CHECK(!open_snapshot(kKey, file, meta, out));
    CHECK(seal_snapshot("short", n, "{}", state).empty());
}

void test_play() {
    StateLink link;
    uint64_t now = 100000;
    Notebook book = play(link, now);
    // A change waits for its second, and for the time between two batches.
    book.money -= 100;
    link.tick(view_of(book), now += 1000);
    Json b = only(link, "state_batch");
    CHECK(b.get("seq").as_number() == 10 && b.get("base").as_number() == 3 && !b.get("pending").as_bool());
    CHECK(b.get("check").as_string() == book.check());
    book.money -= 100;
    link.tick(view_of(book), now += 1000);
    CHECK(link.take_outgoing().empty());
    // The story moves: from here, batches wait for a full state.
    link.tick(view_of(book, 8), now += 5000);
    CHECK(only(link, "state_batch").get("pending").as_bool());
    CHECK(!link.settled() && link.take_queue_changed());
    link.on_message(parse(R"({"type":"state_ack","seq":11})"), now);
    CHECK(link.settled() && link.queue_text().empty());
    CHECK(link.wants_full(now += 30000));
    link.on_full(kDocument, book, 8, false, now);
    Json f = only(link, "state_full");
    CHECK(f.get("seq").as_number() == 11 && f.get("reason").as_string() == "story" && f.get("text").as_string() == kDocument);
    CHECK(!link.wants_full(now + 60000));  // one at a time
    link.on_message(parse(R"({"type":"state_full_ack","id":1,"base":4,"seq":11})"), now);
    CHECK(link.settled() && !link.wants_full(now + 60000));
    // The exact moment, then a change: that moment is of no use.
    std::string meta;
    CHECK(link.snapshot_meta(book, meta));
    link.on_snapshot(meta, "h", now);
    CHECK(only(link, "state_snapshot").get("seq").as_number() == 11);
    book.friendship++;
    CHECK(!link.snapshot_meta(book, meta));
    link.flush(view_of(book, 8), now);
    CHECK(only(link, "state_batch").get("base").as_number() == 4);
    link.on_snapshot(meta, "h", now);
    CHECK(link.take_outgoing().empty());
    // A match between players: never.
    GameView v = view_of(book, 8);
    CHECK(link.wants_snapshot(v, now + 100000));
    v.versus = true;
    CHECK(!link.wants_snapshot(v, now + 100000));
}

void test_cut() {
    StateLink link;
    uint64_t now = 100000;
    Notebook book = play(link, now);
    link.on_disconnected();
    book.money += 5;
    link.tick(view_of(book), now += 6000);
    link.on_full(kDocument, book, 7, false, now);
    book.money += 5;
    link.tick(view_of(book), now += 6000);
    CHECK(link.take_outgoing().empty());
    const std::string kept = link.queue_text();
    link.on_welcome(welcome(3, 9, false), "c1", now);
    CHECK(only(link, "state_open").get("mode").as_string() == "live");
    link.on_message(opened("live", "s1", 3, 9), now);
    std::vector<std::string> list = link.take_outgoing();
    CHECK(list.size() == 3 && parse(list[0]).get("seq").as_number() == 10 && parse(list[1]).get("type").as_string() == "state_full" &&
          parse(list[2]).get("seq").as_number() == 11);
    // Asked again from a number; one confirmed is not sent any more.
    link.on_message(parse(R"({"type":"state_ack","seq":10})"), now);
    link.on_message(parse(R"({"type":"state_need","from_seq":11})"), now);
    list = link.take_outgoing();
    CHECK(list.size() == 2);

    // The program ended before: the next one sends the same, then starts afresh.
    StateLink next;
    next.begin("kit", kept, "");
    next.on_welcome(welcome(3, 9, false), "c1", now);
    CHECK(only(next, "state_open").get("mode").as_string() == "live");
    next.on_message(opened("live", "s1", 3, 9), now);
    CHECK(next.take_outgoing().size() == 3);
    next.on_message(parse(R"({"type":"state_full_ack","id":1,"base":4,"seq":10})"), now);
    CHECK(next.take_outgoing().empty());
    next.on_message(parse(R"({"type":"state_ack","seq":11})"), now);
    CHECK(only(next, "state_open").get("mode").as_string() == "fresh");
    CHECK(next.queue_text().empty());

    // ... but not in another session, nor for another character.
    StateLink other;
    other.begin("kit", kept, "");
    other.on_welcome(welcome(3, 9, false), "c2", now);
    CHECK(only(other, "state_open").get("mode").as_string() == "fresh");
}

void test_resume() {
    const std::string offer = R"({"seq":9,"hash":"h1","kit":"kit","closes_in_secs":300})";
    uint64_t now = 100000;
    StateLink link;
    link.begin("kit", "", "h1");
    link.on_welcome(welcome(3, 9, false, offer), "c1", now);
    CHECK(link.ask() == StateLink::Ask::Question && link.take_outgoing().empty());
    link.answer(true, now);
    const Json o = only(link, "state_open");
    CHECK(o.get("mode").as_string() == "resume" && o.get("hash").as_string() == "h1" && o.get("seq").as_number() == 9);
    link.on_message(opened("resume", "s2", 3, 9, ",\"resume_key\":\"k\""), now);
    CHECK(link.ask() == StateLink::Ask::Restore && link.resume_key() == "k");
    Notebook book;
    notebook_of_document(kDocument, book);
    book.players[9] = {1, 1, {}};  // met in the scene, unknown to the server
    link.restored(R"({"story":"0000000000000007","moved":true,"players":[1]})", book, now);
    CHECK(link.playing() && link.ask() == StateLink::Ask::Nothing);
    book.money++;
    link.tick(view_of(book), now += 6000);
    const Json b = only(link, "state_batch");
    CHECK(b.get("pending").as_bool() && b.get("session").as_string() == "s2");
    CHECK(link.wants_full(now + 60000));

    // Refused, another file, another build: never asked twice.
    StateLink no;
    no.begin("kit", "", "h1");
    no.on_welcome(welcome(3, 9, false, offer), "c1", now);
    no.answer(true, now);
    no.take_outgoing();
    no.on_message(parse(R"({"type":"state_refused","what":"resume","reason":"late"})"), now);
    CHECK(only(no, "state_open").get("mode").as_string() == "fresh");
    CHECK(no.take_notice() == StateLink::Notice::ResumeRefused);
    for (const auto& [kit, hash] : {std::pair{"kit", "h2"}, std::pair{"kit2", "h1"}, std::pair{"kit", ""}}) {
        StateLink l;
        l.begin(kit, "", hash);
        l.on_welcome(welcome(3, 9, false, offer), "c1", now);
        CHECK(only(l, "state_open").get("mode").as_string() == "fresh");
    }
}

void test_refused_and_new() {
    StateLink link;
    uint64_t now = 100000;
    Notebook book = play(link, now);
    book.money += 100;
    link.tick(view_of(book), now += 6000);
    link.take_outgoing();
    link.on_message(parse(R"({"type":"state_refused","what":"batch","seq":10,"reason":"impossible"})"), now);
    CHECK(link.settled() && link.take_notice() == StateLink::Notice::PutBack);
    link.tick(view_of(book), now += 6000);
    CHECK(link.take_outgoing().empty());
    link.on_message(state_full(3, 9, kDocument), now);
    CHECK(link.ask() == StateLink::Ask::Load);
    // No answer: asked again, never a silent wait for ever.
    StateLink slow;
    slow.begin("kit", "", "");
    slow.on_welcome(welcome(3, 9, true), "c1", now);
    slow.take_outgoing();
    slow.tick({}, now + 1000);
    CHECK(slow.take_outgoing().empty());
    slow.tick({}, now + 16000);
    CHECK(only(slow, "state_open").get("mode").as_string() == "fresh");

    // A new character: nothing before its first full state.
    StateLink fresh;
    fresh.begin("kit", "", "");
    fresh.on_welcome(welcome(0, 0, true), "c1", now);
    fresh.take_outgoing();
    fresh.on_message(opened("fresh", "s1", 0, 0), now);
    CHECK(fresh.ask() == StateLink::Ask::New);
    fresh.started(now);
    book.money += 100;
    fresh.tick(view_of(book), now += 6000);
    CHECK(fresh.take_outgoing().empty() && fresh.wants_full(now));
    fresh.on_full(kDocument, book, 7, false, now);
    CHECK(only(fresh, "state_full").get("reason").as_string() == "new_character");

    // A server without the protocol: nothing at all.
    StateLink today;
    today.begin("kit", "", "h1");
    today.on_welcome(Json(), "c1", now);
    today.tick(view_of(book), now + 60000);
    CHECK(!today.active() && today.take_outgoing().empty() && !today.wants_full(now));
}

}  // namespace

int main() {
    test_notebook();
    test_seal();
    test_play();
    test_cut();
    test_resume();
    test_refused_and_new();
    if (!g_bad) std::printf("online_state: ok\n");
    return g_bad ? 1 : 0;
}
