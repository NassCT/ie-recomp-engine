// The station, engine side (station.h).
//
// Three of the game's routines are hooked (mod_hooks.h), only when the train runs:
//  - the event scripts' commands: the agent's « yes » ends with a line for the game's debug log, whose number is ours;
//  - at an arrival, the application's start and its mode switch, once: the save is put in the game's variables and the
//    story mode opened, as for an online start (online_start.cpp), then the game is left alone. The way to the station
//    is the travel map's own: the number of the place, and the chapter's script it starts.
#include "station.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>

#include <SDL3/SDL_stdinc.h>

#include <ntr/common.h>
#include <ntr/guest.h>
#include <ntr/ie2_online_hooks.h>
#include <ntr/online_start.h>
#include <ntr/runtime.h>
#include <ntr/station.h>
#include <ntr/station_guest.h>

#include "../game/save_file.h"
#include "game.h"
#include "game_files.h"
#include "mod_hooks.h"
#include "online_start.h"
#include "runtime.h"

#ifndef NTR_LANGUAGE
#define NTR_LANGUAGE ""  // the Japanese cartridge: no language folder, and no train
#endif

namespace ntr {

namespace fs = std::filesystem;

namespace {

// The games a train goes between: those whose start and save are mapped (online_start_addresses).
struct Line {
    const char *exe, *stem, *old_stem, *code;
    bool ie2;
};
constexpr Line kLines[] = {
    {"ie1", "ie1", "", "YEEF", false},   {"ie1en", "ie1en", "", "YEEP", false},
    {"ie1it", "ie1it", "", "YEEI", false}, {"ie1es", "ie1es", "", "YEES", false},
    {"ie2", "ie2firestorm", "ie2", "BEEF", true}, {"ie2", "ie2blizzard", "ie2glace", "BEBF", true},
    {"ie2en", "ie2firestorm-en", "", "BEEP", true}, {"ie2en", "ie2blizzard-en", "", "BEBP", true},
    {"ie2it", "ie2firestorm-it", "", "BEEI", true}, {"ie2it", "ie2blizzard-it", "", "BEBI", true},
    {"ie2es", "ie2firestorm-es", "", "BEES", true}, {"ie2es", "ie2blizzard-es", "", "BEBS", true},
};

struct {
    bool on = false, go = false, arrives = false, failed = false;
    StationOther other;
    online::OnlineStartAddresses at;
    station::Stop stop;  // of this game's save, at an arrival
    bool ie2 = false;
    std::string other_save;             // its path
    std::vector<uint8_t> other_image;
} g;
// Who came with the train. `clean`: the save as it is on the disk.
struct {
    station::Guest who;
    station::PlayerTables tables;
    std::vector<uint8_t> clean, came_to;  // came_to: the same, when he came
    std::string path;
    // Out of the club since: the game's memory keeps some of him until it is closed, each save is cleaned (guest_excluded).
    uint16_t left = 0;
    uint32_t since = 0;  // Guest::since of who left
} g_guest;
int kOwner;  // the address names these hooks in the registry

bool env_on(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] && v[0] != '0';
}

std::string existing(const std::string& dir, const Line& line, const char* suffix) {
    for (const char* stem : {line.stem, line.old_stem}) {
        std::error_code ec;
        if (const std::string path = dir + stem + suffix; stem[0] && fs::is_regular_file(fs_path(path), ec)) return path;
    }
    return {};
}

// The save the other game would open: the one its settings name ([game] save, as the launcher writes it), else its own name.
std::string save_of(const std::string& data, const Line& line) {
    Config settings;
    if (const std::string ini = existing(data, line, ".ini"); !ini.empty()) config_load(ini, settings);
    // Written in the file, only: what is not there is filled with this game's own settings, so its own save.
    const auto entry = settings.entries.find("game.save");
    const std::string name = entry == settings.entries.end() || !entry->second.line ? "" : entry->second.value;
    const bool plain = !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == std::string::npos;
    if (!plain || name == std::string(line.stem) + ".sav") return existing(data + "saves/", line, ".sav");
    std::error_code ec;
    return fs::is_regular_file(fs_path(data + "saves/" + name), ec) ? data + "saves/" + name : std::string();
}

std::vector<uint8_t> read_save(const std::string& path) {
    std::vector<uint8_t> image(game::kImageSize);
    FILE* f = open_file(fs_path(path), "rb");
    if (!f) return {};
    const size_t got = std::fread(image.data(), 1, image.size(), f);
    std::fclose(f);
    if (got != image.size() || game::image_blank(image) || !game::image_usable(image)) image.clear();
    return image;
}

struct Found {
    bool prepared = false;  // the other game is beside this one, with or without a save
    int rank = -1;          // -1: no save
    StationOther other;
    std::string save;
    std::vector<uint8_t> image;
};

// The other game: the one the train came from, else a version of this one's language, else the save played last.
Found find_other(bool from_ie2) {
    Found found;
    const char* from = std::getenv("NTR_STATION_FROM");
    const std::string data = host_data_path();
    fs::file_time_type best_time{};
    for (const Line& line : kLines) {
        if (line.ie2 == from_ie2) continue;
#ifdef _WIN32
        const std::string exe = host_base_path() + line.exe + ".exe";
#else
        const std::string exe = host_base_path() + line.exe;
#endif
        std::error_code ec;
        const std::string pak = existing(host_base_path(), line, ".pak");
        if (pak.empty() || !fs::is_regular_file(fs_path(exe), ec)) continue;
        found.prepared = true;
        const std::string save = save_of(data.empty() ? "./" : data, line);
        if (save.empty()) continue;
        const std::vector<uint8_t> image = read_save(save);
        if (image.empty()) continue;
        const char letter = std::string_view(NTR_LANGUAGE) == "fr" ? 'F' : std::string_view(NTR_LANGUAGE) == "it" ? 'I' : std::string_view(NTR_LANGUAGE) == "sp" ? 'S' : 'P';
        const int rank = from && std::string(from) == line.stem ? 2 : line.code[3] == letter ? 1 : 0;
        const fs::file_time_type time = fs::last_write_time(fs_path(save), ec);
        if (rank < found.rank || (rank == found.rank && time <= best_time)) continue;
        found.rank = rank, best_time = time;
        found.other = {exe, pak, line.stem, line.ie2, station::read_stop(image, line.ie2).open};
        found.save = save, found.image = image;
    }
    return found;
}

// A cartridge with a train, never online.
bool on_the_line(online::Cartridge& cart) {
#ifdef __ANDROID__
    (void)cart;
    return false;
#else
    return !host_online_session() && online::is_online_cartridge(game_version().game_code, cart, true) &&
           online::online_start_addresses(cart).mapped();
#endif
}

station::PlayerTables player_tables() {
    station::PlayerTables t;
    const std::string folder = std::string("data_iz/logic/") + NTR_LANGUAGE + "/";
    const auto read = [](const std::string& name) {
        const NitroFile* file = game_file_find(name);
        return file ? game_file_current(file->id) : std::vector<uint8_t>();
    };
    t.base = read(folder + "unitbase.dat"), t.stat = read(folder + "unitstat.dat"), t.uid = read(folder + "unitno.dat");
    t.curves = read("data_iz/logic/lvup_exp.dat"), t.forms = read("data_iz/logic/unitchange.dat");
    return t;
}

// Under another name first: a cut leaves the older file.
bool write_file(const std::string& path, const void* data, size_t size) {
    const fs::path to = fs_path(path), part = fs_path(path + ".part");
    FILE* f = open_file(part, "wb");
    if (!f) return false;
    const bool wrote = std::fwrite(data, 1, size, f) == size;
    std::error_code ec;
    if ((std::fclose(f) == 0) && wrote) fs::rename(part, to, ec);
    else ec = std::make_error_code(std::errc::io_error);
    if (ec) NTR_LOG("[station] could not write %s\n", path.c_str());
    return !ec;
}

void remove_file(const std::string& path) {
    std::error_code ec;
    fs::remove(fs_path(path), ec);
}

int on_event_command(IeHookCall* hook, void*) {
    const Cpu& c = *reinterpret_cast<const Cpu*>(hook->cpu);
    const uint32_t record = rd32(c.r[1]);
    // The record: number, size, command, how many arguments, their kinds, then the text's number and ours.
    if (rd16(record + 4) == station::kEventLog && rd8(record + 6) == 2 && rd32(record + 16) == station::kGoMark) g.go = true;
    modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

bool g_deferred = false;  // the application starts: its first mode waits

int on_main_init(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    g_deferred = true;
    modhooks::call_original(hook);  // asks for the title mode, opens nothing
    g_deferred = false;
    if (!online_start_open_save(c, g.at)) {
        NTR_LOG("[station] this save cannot be opened by itself: the title instead\n");
        g.arrives = false;
        return IE_HOOK_CONTINUE;
    }
    g.stop = station::read_stop(card_save_data(), g.ie2);
    wr32(g.at.app_addr + 0x08, online::kIe1AppModeStory);
    call_address(c, g.at.switch_mode_fn);
    return IE_HOOK_CONTINUE;
}

int on_switch_mode(IeHookCall* hook, void*) {
    if (!g_deferred) modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

bool hook(uint32_t address, const char* module, IeHookFn fn) {
    char where[32];
    std::snprintf(where, sizeof where, "%s0x%08x", module, address);
    modhooks::Target target;
    std::string error;
    if (modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_REPLACE, fn, nullptr) >= 0) return true;
    NTR_LOG("[station] no hook on %s: %s\n", where, error.c_str());
    return false;
}

}  // namespace

bool station_child() { return env_on("NTR_STATION_CHILD"); }
bool station_forced() { return station_child() || env_on("NTR_STATION"); }

StationReport station_report() {
    online::Cartridge cart{};
    if (!on_the_line(cart)) return {};
    const bool ie2 = online::online_game_of(cart) == 2;
    const Found found = find_other(ie2);
    const StationNews news = !found.prepared ? StationNews::NoGame : found.rank < 0 ? StationNews::NoSave
                             : found.other.open ? StationNews::Ready : StationNews::Closed;
    return {news, !ie2};
}

bool station_on() { return g.on; }
bool station_failed() { return g.failed; }
bool station_arrives() { return g.arrives; }
const StationOther& station_other() { return g.other; }

bool station_take_go() {
    const bool go = g.go;
    g.go = false;
    return go;
}

bool station_walks() {
    // Also from the square itself, where the train saves: the agent is put there when the map is entered (STATION.md).
    const bool goes = g.stop.open && g.stop.outside && g.stop.script;
    NTR_LOG("[station] saved on %s: %s\n", g.stop.map.c_str(), goes ? "to the station" : "the game goes on there");
    return goes;
}

void station_travel(Cpu& c) { online_start_travel(c, g.at, station::kSquare, g.stop.place, g.stop.script); }

uint32_t station_reset_parameter() { return g.arrives ? online::kIe1OnlineBootResetParameter : 0; }

void station_install_hooks() {
#ifndef __ANDROID__
    static bool done = false;
    online::Cartridge cart{};
    if (done || modhooks::locked() || !on_the_line(cart)) return;
    done = true;
    if (!station_forced() && !host_config().get_bool("game", "station")) return;
    g.ie2 = online::online_game_of(cart) == 2;
    g.at = online::online_start_addresses(cart);
    Found found = find_other(g.ie2);
    g.other = std::move(found.other), g.other_save = std::move(found.save), g.other_image = std::move(found.image);
    if (found.rank >= 0 && hook(g.at.event_run_fn, "ov015:", on_event_command)) {
        g.on = true;
        NTR_LOG("[station] a train to %s, its station is %s\n", g.other.stem.c_str(), g.other.open ? "open" : "still closed");
    } else {
        g.failed = found.rank >= 0;
    }
    if (env_on("NTR_STATION_ARRIVES") && !std::getenv("NTR_RESET_PARAMETER")) {
        g.arrives = hook(g.at.main_init_fn, "", on_main_init) && hook(g.at.switch_mode_fn, "", on_switch_mode);
    }
#endif
}

// Still kept behind a test switch until reviewed and tested in game with players.
bool station_guest_on() { return g.on && env_on("NTR_STATION_GUEST"); }

std::vector<StationTraveller> station_guest_choices() {
    std::vector<StationTraveller> out;
    if (!station_guest_on()) return out;
    const std::vector<uint8_t> home = station_guest_without(card_save_data());  // as last saved: who came by train stays out
    for (station::Candidate& c : station::guest_candidates(home, g.other_image, player_tables())) out.push_back({c.uid, std::move(c.name)});
    return out;
}

void station_guest_send(uint16_t uid) {
    const std::string path = g.other_save + ".guest";
    remove_file(path);
    if (!uid) return;
    const std::string text = station::guest_write({uid, file_stem(), game::image_checksum(g.other_image), {}, station::play_frames(g.other_image)});
    if (write_file(path, text.data(), text.size())) NTR_LOG("[station] player %u goes to %s\n", uid, g.other.stem.c_str());
}

void station_guest_board(std::vector<uint8_t>& image, const std::string& save_path) {
#ifndef __ANDROID__
    online::Cartridge cart{};
    const char* asked = std::getenv("NTR_STATION_GUEST");
    if (host_online_session() || (asked && asked[0] == '0') || !online::is_online_cartridge(game_version().game_code, cart, true)) return;
    const std::string path = save_path + ".guest";
    FILE* f = open_file(fs_path(path), "rb");
    if (!f) return;
    std::string text(game::kImageSize + 256, '\0');
    text.resize(std::fread(text.data(), 1, text.size(), f));
    std::fclose(f);
    station::Guest guest;
    if (!station::guest_read(text, guest) || !station::guest_fits(image, guest)) {
        NTR_LOG("[station] %s is of another save: nobody comes\n", path.c_str());
        return;
    }
    station::PlayerTables tables = player_tables();
    std::vector<uint8_t> with = image;
    const station::Joined joined = station::guest_join(with, guest, tables);
    if (joined == station::Joined::No) {
        NTR_LOG("[station] player %u cannot be in this team\n", guest.uid);
        return;
    }
    // Before the team changes for the first time: the save as it is, for the player.
    if (guest.with.empty() && !write_file(save_path + ".before-guest", image.data(), image.size())) return;
    g_guest = {std::move(guest), std::move(tables), image, image, path, 0, 0};
    image = std::move(with);
    NTR_LOG("[station] player %u of %s is in the team (%s)\n", g_guest.who.uid, g_guest.who.from.c_str(), joined == station::Joined::Back ? "as saved" : "new");
#else
    (void)image, (void)save_path;
#endif
}

uint16_t station_guest_uid() { return g_guest.who.uid; }

uint64_t station_guest_memory() {
    if (g_guest.who.uid) return uint64_t(g_guest.who.since) << 32 | g_guest.who.uid;
    return g_guest.left ? uint64_t(g_guest.since) << 32 | 0x10000u | g_guest.left : 0;
}

std::vector<uint8_t> station_guest_without(const std::vector<uint8_t>& image) {
    std::vector<uint8_t> out = image;
    if (g_guest.who.uid) station::guest_leave(out, g_guest.clean, g_guest.who.uid, g_guest.tables);
    return out;
}

std::vector<uint8_t> station_guest_saved(const std::vector<uint8_t>& image) {
    std::vector<uint8_t> out = image;
    if (g_guest.left) {
        if (!station::guest_excluded(out, g_guest.came_to, g_guest.since, g_guest.left, g_guest.tables)) return image;  // erased or half written
        return station::guest_present(out, g_guest.left, g_guest.tables) ? image : out;  // the same player has joined by himself
    }
    if (!g_guest.who.uid) return image;
    if (station::guest_leave(out, g_guest.clean, g_guest.who.uid, g_guest.tables)) {
        if (station::guest_present(out, g_guest.who.uid, g_guest.tables)) {
            NTR_LOG("[station] refused to write save: player %u is still present after leaving\n", g_guest.who.uid);
            return {};
        }
        g_guest.clean = out;
        g_guest.who.without = game::image_checksum(out);
        g_guest.who.with = image;
        const std::string text = station::guest_write(g_guest.who);
        if (!write_file(g_guest.path, text.data(), text.size()))
            NTR_LOG("[station] could not update %s; save on disk is still without player %u\n", g_guest.path.c_str(), g_guest.who.uid);
        return out;
    }
    if (game::image_blank(image) || game::image_health(image) != game::Health::Good) {
        NTR_LOG("[station] refused to write save: could not remove player %u from an unreadable save\n", g_guest.who.uid);
        return {};
    }
    station::guest_excluded(out, g_guest.came_to, g_guest.who.since, g_guest.who.uid, g_guest.tables);
    if (station::guest_present(out, g_guest.who.uid, g_guest.tables)) {
        NTR_LOG("[station] refused to write save: player %u is still present\n", g_guest.who.uid);
        return {};
    }
    NTR_LOG("[station] player %u has left the club\n", g_guest.who.uid);
    remove_file(g_guest.path);
    g_guest.left = g_guest.who.uid, g_guest.since = g_guest.who.since;
    g_guest.who = {};
    rewind_clear();  // older rewind frames still hold the guest in memory
    return out;
}

void station_guest_home() {
    if (!g_guest.who.uid) return;
    NTR_LOG("[station] player %u goes home\n", g_guest.who.uid);
    remove_file(g_guest.path);
}

void station_put_agent() {
    if (!g.on) return;
    const std::string language = NTR_LANGUAGE, folder = "data_iz/script/" + language + "/";
    const std::string names[] = {(g.ie2 ? folder : std::string("data_iz/script/")) + "eve", folder + "evet"};
    station::Pack packs[2];
    const NitroFile* files[4] = {};
    for (int i = 0; i < 4; i++) {
        files[i] = game_file_find(names[i / 2] + (i % 2 ? ".pkb" : ".pkh"));
        if (!files[i]) {
            NTR_LOG("[station] no %s in this cartridge: no train\n", names[i / 2].c_str());
            g.on = false, g.failed = true;
            return;
        }
        (i % 2 ? packs[i / 2].body : packs[i / 2].index) = game_file_current(files[i]->id);
    }
    const int chapters = station::add_agent(packs[0], packs[1], g.ie2,
                                            station::agent_talk(language == "sp" ? "es" : language, g.other.ie2, g.other.open));
    if (!chapters) {
        NTR_LOG("[station] the chapters' scripts are not those expected: no train\n");
        g.on = false, g.failed = true;
        return;
    }
    for (int i = 0; i < 4; i++) {
        const auto data = std::make_shared<std::vector<uint8_t>>(std::move(i % 2 ? packs[i / 2].body : packs[i / 2].index));
        game_file_replace(files[i]->id, uint32_t(data->size()), [data] { return data->data(); }, "station");
    }
    NTR_LOG("[station] the agent is in %d chapters\n", chapters);
}

}  // namespace ntr
