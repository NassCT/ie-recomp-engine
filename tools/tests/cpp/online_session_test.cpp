// runtime/src/online_session.cpp with a game, a card and a server played by the test: what the world is opened from.
//   online_session_test keep DIR     a session is played, its exact moment is written in DIR
//   online_session_test resume DIR   the next run takes it back, then the connection is lost
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <thread>

#include <ntr/common.h>
#include <ntr/ie1_online_hooks.h>
#include <ntr/module_abi.h>  // NTR_ENGINE_VERSION
#include <ntr/online_state.h>
#include <ntr/runtime.h>

#include "../../../runtime/game/save_file.h"
#include "../../../runtime/game/state.h"
#include "../../../runtime/src/online_session.h"

namespace {

int g_bad = 0;
#define CHECK(x)                                                    \
    do {                                                            \
        if (!(x)) {                                                 \
            std::printf("line %d: %s\n", __LINE__, #x);             \
            g_bad++;                                                \
        }                                                           \
    } while (0)

ntr::online::Notebook g_book;  // of the game in memory
std::vector<uint8_t> g_card(ntr::game::kImageSize, 0xFF);  // the save the launcher brought: a new character's
std::string g_folder;
uint64_t g_clock = 1000000;
std::function<void(std::vector<uint8_t>&&)> g_keep;
std::vector<uint8_t> g_loaded_moment;
int g_resets = 0;

}  // namespace

namespace ntr {

void log_printf(const char*, ...) {}
FILE* open_file(const std::filesystem::path& path, const char* mode) { return std::fopen(path.string().c_str(), mode); }
const unsigned char* map_file(const std::string&, size_t&) { return nullptr; }
void unmap_file(const unsigned char*, size_t) {}
std::filesystem::path fs_path(const std::string& s) { return s; }
std::string utf8_string(const std::filesystem::path& path) { return path.string(); }
const char* file_stem() { return "game"; }
uint64_t savestate_build_id() { return 1; }

const std::vector<uint8_t>& card_save_data() { return g_card; }
std::string card_save_path() { return g_folder + "/online.sav"; }
void card_set_image(std::vector<uint8_t> image) {
    image.resize(game::kImageSize, 0xFF);
    g_card = std::move(image);
}
void card_keep_in_memory(bool) {}

void host_request_reset(uint32_t) { g_resets++; }
void host_online_resumed() {}
void host_online_refuse_save() { std::printf("the save was refused\n"), std::exit(1); }
bool host_online_name_expected() { return true; }
bool versus_on() { return false; }

bool moment_request_keep(std::function<void(std::vector<uint8_t>&&)> kept) {
    g_keep = std::move(kept);
    return true;
}
bool moment_request_load(std::vector<uint8_t> moment, std::function<void(bool)> done) {
    g_loaded_moment = std::move(moment);
    done(true);
    return true;
}

const game::State* game_state() {
    alignas(game::State) static unsigned char room[sizeof(game::State)];
    return reinterpret_cast<const game::State*>(room);
}

namespace game {
uint32_t State::number(std::string_view path) const {
    return path == "profile.money" ? g_book.money : path == "profile.friendship" ? g_book.friendship : 0;
}
int State::item_count(uint32_t item) const {
    const auto at = g_book.items.find(uint16_t(item));
    return at == g_book.items.end() ? 0 : at->second;
}
uint32_t State::event_variable(uint32_t) const { return 0; }
bool State::flag(std::string_view, uint32_t) const { return false; }
std::vector<Player> State::players() const {
    std::vector<Player> all;
    for (const auto& [uid, p] : g_book.players) {
        Player q{};
        q.uid = uid, q.xp = p.xp, q.level = p.level, q.techniques = p.techniques;
        all.push_back(q);
    }
    return all;
}
}  // namespace game

namespace online {
uint64_t steady_clock_ms() noexcept { return g_clock; }
}  // namespace online

}  // namespace ntr

using namespace ntr;

namespace {

const std::string kKey(64, 'a');
struct Replaced {};  // the game's own thread, once another moment is in its place

game::Image a_save() {
    const game::Cartridge* c = game::find_cartridge("YEEF");
    game::Image image(game::kImageSize, 0xFF);
    std::memset(image.data(), 0, c->layout->data_end);
    std::strcpy(reinterpret_cast<char*>(&image[4]), "INAZUMA_11_EU");
    std::memcpy(&image[0x14], "YEEF", 4);
    store32(&image[0x18], 0x19150A04);
    store32(&image[0x1C], 0x40);
    image[0x24] = 1;
    store32(&image[0x4C], c->layout->data_end - 0x40);
    game::fix_checksums(image, *c->layout);
    return image;
}

std::string welcome(const std::string& resume) {
    return R"({"type":"welcome","state":{"version":1,"session":"s1","new_session":false,"base":3,"seq":9,"pending_from":null,)"
           R"("keep_secs":600,"batch_min_ms":5000,"snapshot_min_ms":20000,"resume":)" + resume + "}}";
}

std::string opened(const char* mode, const char* more) {
    return std::string(R"({"type":"state_opened","mode":")") + mode + R"(","session":"s1","base":3,"seq":9,"snapshot_key":")" + kKey + '"' + more + "}";
}

std::string document() { return game::encode(a_save(), {"2026-12-23T00:00:00Z", "game", "test"}); }

std::string state_full() {
    const std::string text = document();
    Json m;
    std::string error;
    json_parse(R"({"type":"state_full","id":1,"base":3,"seq":9,"reason":"open","part":0,"parts":1})", m, error);
    m.set("hash", online::sha256_hex(text.data(), text.size()));
    m.set("text", text);
    return json_write_compact(m);
}

void frame(online::OnlineSessionController& link, bool world) {
    g_clock += 17;
    online_session_frame(link, {world, true, false, false});
}

bool asked(const online::OnlineSessionController& link, const char* what) {
    return !link.to_server.empty() && link.to_server.back().find(what) != std::string::npos;
}

int keep() {
    online::OnlineSessionController link;
    online_session_begin();
    link.from_server.push_back(welcome("null"));
    frame(link, false);
    CHECK(asked(link, R"("mode":"fresh")"));
    link.from_server = {opened("fresh", ""), state_full()};
    frame(link, false);
    CHECK(online_session_start([] { throw Replaced{}; }) == OnlineSessionStart::Loaded);
    CHECK(card_save_data() == a_save());
    CHECK(online::notebook_of_document(document(), g_book));
    online_session_started(OnlineSessionStart::Loaded);
    frame(link, true);
    online_session_moment();
    frame(link, true);
    CHECK(g_keep != nullptr);
    if (!g_keep) return g_bad;
    g_keep(std::vector<uint8_t>(1000, 0x5A));
    for (int k = 0; k < 1000 && !asked(link, "state_snapshot"); k++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        frame(link, true);
    }
    CHECK(asked(link, "state_snapshot"));
    return g_bad;
}

int resume() {
    std::ifstream file(g_folder + "/session/online.sav.moment", std::ios::binary);
    const std::string sealed((std::istreambuf_iterator<char>(file)), {});
    file.close();
    char kit[96];
    std::snprintf(kit, sizeof kit, "game %s %016x", NTR_ENGINE_VERSION, 1);
    CHECK(online::notebook_of_document(document(), g_book));

    online::OnlineSessionController link;
    online_session_begin();
    link.from_server.push_back(welcome(R"({"seq":9,"hash":")" + online::sha256_hex(sealed.data(), sealed.size()) + R"(","kit":")" + kit +
                                       R"(","closes_in_secs":300})"));
    frame(link, false);
    CHECK(online_session_asks());
    online_session_answer(true);
    frame(link, false);
    link.from_server.push_back(opened("resume", (R"(,"resume_key":")" + kKey + '"').c_str()));
    frame(link, false);
    try {
        online_session_start([] { throw Replaced{}; });
        CHECK(!"the moment replaces the start");
    } catch (const Replaced&) {
    }
    CHECK(online_session_playing() && g_loaded_moment == std::vector<uint8_t>(1000, 0x5A));
    frame(link, true);

    // The connection is lost, then the match is: the world is opened again, without the server.
    link.now = online::OnlineState::Disconnected;
    frame(link, true);
    CHECK(online_session_start([] { throw Replaced{}; }) == OnlineSessionStart::Local);
    CHECK(card_save_data() == a_save());  // the character, not the empty save of this PC: a new game would start
    return g_bad;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    g_folder = argv[2];
    const int bad = std::strcmp(argv[1], "keep") == 0 ? keep() : resume();
    if (bad == 0) std::printf("ok\n");
    return bad != 0;
}
