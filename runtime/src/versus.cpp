// See versus.h and docs/online/VERSUS.md.
#include "versus.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include <ntr/guest.h>
#include <ntr/ie2_online_hooks.h>
#include <ntr/online_start.h>

#include "button_play.h"
#include "mod_hooks.h"
#include "online_start.h"
#include "runtime.h"
#include "wm_link.h"

namespace ntr {

namespace {

// The multiplayer lobby (« Match » of the multiplayer menu, bottom scene 15 of overlay 3) and the
// team lists it reads. Names and evidence: config/ie2fr/names.tsv.
struct LobbyAddresses {
    uint32_t app = 0;                // g_app: +0x08 the mode asked, +0x0C the current one, +0x30 its object
    uint32_t title_flags = 0;        // +0xC1: open on the multiplayer menu
    uint32_t menu_mode_init_fn = 0;  // overlay 3: the title mode opens its first scenes
    uint32_t lobby_frame_fn = 0;     // (lobby), each frame
    uint32_t rules_frame_fn = 0, rules_state_fn = 0;  // overlay 30, the rules before a match: each frame, and (scene, state)
    uint32_t teams_frame_fn = 0, teams_state_fn = 0;  // overlay 69, the two teams: the same
    uint32_t replace_scene_fn = 0;   // (scene manager, screen, scene)
    uint32_t lobby_scene = 0, lobby_offset = 0;  // the lobby's object in the mode's
    uint32_t menu_offset = 0;        // the multiplayer menu's, where the lobby's « Retour » goes
    uint32_t match = 0, team_fn = 0;
    uint32_t member_lists = 0;       // from the match object: 0 the story team, 2 the one that plays, 3-5 the saved ones
    uint32_t use_saved_team_fn = 0;  // (match, 0-2): that saved team plays
    uint32_t saved_team_choice = 0, saved_team_formation = 0, saved_team_captain = 0;
    uint32_t character_fn = 0, character_state_fn = 0, characters = 0;  // the player's characters, by place in the club
    uint32_t goals = 0;              // the real counts, a byte per team
    uint32_t consoles = 0;           // the wireless layer's: a bit per console connected, 0 the host's
    uint32_t away_flag = 0;          // not 0: this console plays the second team
    uint32_t over = 0;               // 1 once the match is decided
    uint32_t after_match = 0;        // not 0 from the page after the match (records, offer to save)
    uint32_t net = 0, net_close_entry_fn = 0;  // the wireless layer: no other console may join
    uint32_t guest_state = 0;        // (lobby): the last state the guest said, a byte
    uint32_t team_sides_fn = 0;      // (lobby): the host takes the first side, the guest the second
    uint32_t shootout = 0;           // goals of the shoot-out, a word per team, then its round (1 from the first kick)
    uint32_t exchange_fn = 0;        // (exchange, ...), each frame: the two consoles give each other their teams, true once done
    uint32_t exchange_read_fn = 0;   // (exchange, console): what that console has just sent
    uint32_t received = 0;           // the sets of packets of this frame, the newest first: a packet a console
    uint32_t period = 0;             // 3 values a period: before, playing, over (12 and more: the shoot-out)

    bool mapped() const { return app != 0; }
};

LobbyAddresses lobby_addresses(online::Cartridge cart) {
    LobbyAddresses a;
    if (online::online_game_of(cart) != 2) return a;  // IE1 has the same mode, not mapped yet
    a.app = 0x020C44C0;
    a.title_flags = 0x020C4A14;
    a.menu_mode_init_fn = 0x02101C04;
    a.replace_scene_fn = 0x0203E150;
    a.lobby_scene = 15;
    a.lobby_frame_fn = 0x0210E968;
    a.rules_frame_fn = 0x0216ABFC;
    a.rules_state_fn = 0x021694EC;
    a.teams_frame_fn = 0x0216BE04;
    a.teams_state_fn = 0x02169480;
    a.lobby_offset = 0x1D14;
    a.menu_offset = 0x2494;
    a.match = 0x020E8720;
    a.team_fn = 0x0206B704;
    a.member_lists = 0x34C;
    a.use_saved_team_fn = 0x02084D34;
    a.saved_team_choice = 0x020CB60C;
    a.saved_team_formation = 0x020CB600;
    a.saved_team_captain = 0x020CB606;
    a.character_fn = 0x02131E48;
    a.character_state_fn = 0x02035D88;
    a.characters = 0x84;
    a.goals = 0x020CA408;
    a.away_flag = 0x020CA406;
    a.over = 0x020CA3FD;
    a.after_match = 0x020C4A78;
    a.period = 0x020CA3FF;
    a.exchange_fn = 0x02125878;
    a.exchange_read_fn = 0x02125AAC;
    a.received = 0x020C7500;
    a.consoles = 0x020CDC20;
    a.net = 0x020C54E0;
    a.net_close_entry_fn = 0x0209EFB8;
    a.guest_state = 0x020C7500 + 0xF0 + 0x24;
    a.team_sides_fn = 0x02105470;
    a.shootout = 0x020E8CD4;
    return a;
}

// Fields of the lobby's object, and the values of its state the way in goes through.
constexpr uint32_t kPhase = 0x08, kState = 0x0C, kNextState = 0x10, kTeamThen = 0x18, kCursor = 0x40,
                   kWait = 0x78, kFull = 0x7C, kFound = 0xB0;
constexpr uint32_t kPhaseRunning = 4;
constexpr uint32_t kStateMenu = 1, kStateHost = 5, kStateRoom = 8, kStateSearch = 0x0B, kStateList = 0x0C, kStateJoin = 0x0D,
                   kStateGathered = 0x10, kStateOptions = 0x11, kStateStart = 0x12, kStateSides = 0x1B;
constexpr uint32_t kRulesOpen = 5, kRulesChosen = 6, kTeamsOpen = 4, kTeamsSeen = 6;
constexpr uint32_t kScenePitch = 0x37;  // the players take their places, « Début »
constexpr uint8_t kFirstShootoutPeriod = 12;
constexpr uint32_t kMemberListSize = 0x20;
constexpr uint8_t kFirstCrest = 101;
constexpr uint32_t kWirelessPlace = 0xC5;  // in a character
constexpr uint32_t kCalmFrames = 3 * 60;  // for the save of a calm moment, then the last save does
constexpr uint32_t kFadeFrames = 10 * 60;
constexpr uint32_t kArrivalFrames = 60 * 60;  // for the moment to be kept
constexpr uint64_t kArrivalMs = 60 * 1000;    // for the other player: real time, the game is hurried there

// The cartridge waits for each player's answer without limit: this gives it one. `longest`: seconds to answer,
// `last`: at most this once the other player has answered.
struct Patience {
    int longest = 0, last = 0;
    bool always_shown = false;  // else the last ten seconds only
};
Patience patience(MatchWait wait, bool first = false) {  // `first`: before the first kick-off
    switch (wait) {
    case MatchWait::Place: case MatchWait::PlaceReady: case MatchWait::Menu: return {first ? 60 : 30, 15, true};
    case MatchWait::Timeout: case MatchWait::TimeoutReady: return {45, 15, true};
    case MatchWait::Pause: case MatchWait::PauseReady: return {30, 10, true};
    case MatchWait::Order: return {45, 45, true};
    case MatchWait::Kick: case MatchWait::KickTheirs: return {15, 15};
    case MatchWait::Choice: case MatchWait::ChoiceMade: return {20, 20};
    case MatchWait::Text: return {25, 25};
    case MatchWait::None: break;
    }
    return {};
}
bool theirs(MatchWait wait) {
    return wait == MatchWait::PlaceReady || wait == MatchWait::TimeoutReady || wait == MatchWait::PauseReady ||
           wait == MatchWait::KickTheirs || wait == MatchWait::ChoiceMade;
}
// The same stop of the match: an answer taken back, or a menu opened from it, does not give the time back.
int stop_of(MatchWait wait) {
    switch (wait) {
    case MatchWait::PlaceReady: case MatchWait::Place: return 1;
    case MatchWait::TimeoutReady: case MatchWait::Timeout: return 2;
    case MatchWait::PauseReady: case MatchWait::Pause: return 3;
    case MatchWait::ChoiceMade: case MatchWait::Choice: return 4;
    default: return 5 + int(wait);
    }
}

enum class Phase : uint8_t { Off, Calm, Saving, Keeping, Opening, Lobby, Match, Leaving };

int kOwner;
LobbyAddresses g_at;

struct Versus {
    Phase phase = Phase::Off;
    VersusRole role = VersusRole::Host;
    uint64_t frames = 0, since_ms = 0;  // in this phase
    uint32_t saves = 0;
    std::vector<uint8_t> world;       // the kept moment
    std::vector<uint8_t> save_image;  // and the save memory, which a moment does not hold
    bool role_given = false, joined = false, arrived = false, ended = false;
    uint32_t lobby_state = 0, scene = 0, pitch_since = 0;
    uint8_t period = 0;
    VersusResult result;
    bool result_ready = false;
    // What the match waits for, for how long (frames), and what is left to each player.
    MatchWait wait = MatchWait::None;
    int since = 0, gone = 0, mine_left = 0, theirs_left = 0, tries = 0, held = 0;
};
Versus g_v;
uint16_t g_keys = 0;  // DS buttons pressed for a player whose time is up

void enter(Phase phase) {
    g_v.phase = phase;
    g_v.frames = 0;
    g_v.since_ms = online::steady_clock_ms();
}

uint64_t waited_ms() { return online::steady_clock_ms() - g_v.since_ms; }

uint32_t call(Cpu& c, uint32_t fn, uint32_t r0 = 0, uint32_t r1 = 0, uint32_t r2 = 0) {
    const uint32_t sp = c.r[13];
    c.r[0] = r0, c.r[1] = r1, c.r[2] = r2;
    call_address(c, fn);
    c.r[13] = sp;
    return c.r[0];
}

void start_leaving(const char* why, bool by_choice = true) {
    NTR_LOG("[versus] over: %s\n", why);
    g_v.result.gave_up = !g_v.result.played && (by_choice || !g_v.arrived);
    enter(Phase::Leaving);
}

// The title mode has opened its first scenes: the lobby instead of the menu before it.
int on_menu_mode_init(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t manager = c.r[0];
    modhooks::call_original(hook);
    if (g_v.phase == Phase::Opening) {
        const uint32_t result = c.r[0];
        call(c, g_at.replace_scene_fn, manager, 0, g_at.lobby_scene);
        c.r[0] = result;
        enter(Phase::Lobby);
    }
    return IE_HOOK_CONTINUE;
}

uint32_t lobby() {
    const uint32_t mode = rd32(g_at.app + 0x30);
    if (rd32(g_at.app + 0x0C) != online::kIe1AppModeTitle || rd32(g_at.app + 0x08) != 0 || mode == 0) return 0;
    const uint32_t scene = rd32(mode + 0x80);  // the bottom screen's scene
    return scene == mode + g_at.lobby_offset ? scene : 0;
}

// The lobby's own states, given as its menus do (0x02106D08, the A button): create or search,
// then the first room found, which is the only one the link can show.
void lobby_frame() {
    if (!g_v.joined && waited_ms() > kArrivalMs) return start_leaving("the other player did not come");
    const uint32_t at = lobby();
    if (at == 0) {
        // The screens before the match (confirmation, shirts, rules, ground) are other scenes.
        const uint32_t mode = rd32(g_at.app + 0x30);
        const bool menu = rd32(g_at.app + 0x0C) == online::kIe1AppModeTitle && mode != 0 &&
                          rd32(mode + 0x80) == mode + g_at.menu_offset;
        if (menu && g_v.role_given) start_leaving("the lobby was closed");
        return;
    }
    if (rd32(at + kPhase) != kPhaseRunning || rd32(at + kNextState) != 0) return;
    const uint32_t state = rd32(at + kState);
    if (state != g_v.lobby_state) {
        g_v.lobby_state = state;
        NTR_LOG("[versus] lobby state 0x%02x (frame %llu, %.1f s)\n", state, (unsigned long long)g_v.frames, waited_ms() / 1000.0);
    }
    if (state == kStateMenu) {
        if (g_v.role_given && g_v.joined) {
            return start_leaving("back at the lobby's menu");
        }
        const bool host = g_v.role == VersusRole::Host;
        wr32(at + kCursor, host ? 0 : 1);
        wr32(at + kTeamThen, host ? kStateHost : kStateSearch);
        wr32(at + kNextState, host ? kStateHost : kStateSearch);
        g_v.role_given = true;
    } else if (state == kStateList && int32_t(rd32(at + kWait)) <= 0 && int32_t(rd32(at + kFound)) > 0) {
        wr32(at + kCursor, 0);
        wr32(at + kNextState, kStateJoin);
    } else if (!g_v.joined && (rd16(g_at.consoles) & ~1u) != 0 && (state == kStateRoom || state > kStateJoin)) {
        g_v.joined = true;
    }
}

// The host then says what its player would: no one else joins, no option changed, the match starts.
// The guest's lobby follows the host's by itself.
int on_lobby_frame(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t at = lobby();
    if (g_v.phase == Phase::Lobby && g_v.role == VersusRole::Host && g_v.joined && at != 0 && at == c.r[0] &&
        rd32(at + kPhase) == kPhaseRunning && rd32(at + kNextState) == 0) {
        const uint32_t state = rd32(at + kState);
        const bool followed = rd8(g_at.guest_state) == state;  // the guest only moves one step at a time
        if (state == kStateRoom && rd8(at + kFull) != 0) {
            call(c, g_at.net_close_entry_fn, g_at.net);
            wr32(at + kNextState, kStateGathered);
        } else if (state == kStateOptions && followed) {
            wr32(at + kNextState, kStateSides);
        } else if (state == kStateSides && followed) {
            wr32(at + kNextState, kStateStart);
            call(c, g_at.team_sides_fn, at);
        }
        c.r[0] = at;
    }
    modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

// The match mode's own screens before the pitch: the rules, then the two teams. Each is answered with
// the routine its « OK » calls, as soon as it takes an answer. The rules are the host's, the guest's follow.
int on_rules_frame(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t scene = c.r[0];
    if (g_v.phase == Phase::Match && g_v.role == VersusRole::Host && rd32(scene + 4) == kRulesOpen) {
        call(c, g_at.rules_state_fn, scene, kRulesChosen);
        c.r[0] = scene;
    }
    modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

int on_teams_frame(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t scene = c.r[0];
    if (g_v.phase == Phase::Match && rd32(scene + 8) == kTeamsOpen && rd32(scene + 0x18) == 0) {
        call(c, g_at.teams_state_fn, scene, kTeamsSeen);
        c.r[0] = scene;
    }
    modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

// The exchange of the teams, about 190 pieces. Each console sends a piece again and again until the other one says it has
// it: a round trip a piece, 29 s for two players 120 ms apart. But our link loses nothing and keeps the order: a piece
// that has left will come, so the next one can leave right after it. For that, every packet that came is read, not only
// the newest as the game does, and the other console must have started to read.
constexpr uint32_t kPacket = 0x78, kPacketRoom = 0xF0;
constexpr uint32_t kHostHeader = 4;                 // before the host's own packet, in what it sends
constexpr uint32_t kGiven[] = {0x58, 0x5C, 0x70};   // in a packet, a byte a console: the kind, the item, the piece
constexpr uint32_t kGiving[] = {0x04, 0x18, 0x28};  // in the exchange, a word a console: the same
constexpr uint32_t kItemsHad = 0x60, kItemsToGive = 0x38;  // in a packet, in the exchange: a word a console, a bit an item
constexpr uint32_t kKindOfBothTeams = 3;  // the only one whose items go from 0 to 31; the others have 16, from 0, 16, 32 or 48

struct Exchange {
    uint32_t at = 0;     // the exchange this is about
    bool heard = false;  // the other console has read a first piece
    std::array<uint8_t, 3> sent{};  // what the last packet that left gave
    std::vector<std::array<uint8_t, kPacket>> came;  // the other console's packets not read yet, the oldest first
    std::array<uint8_t, kPacket> newest{};
} g_exchange;

constexpr size_t kPacketsKept = 256;  // outside the exchange nobody reads them

bool exchanging() { return g_v.phase == Phase::Match && !g_v.arrived; }
uint32_t my_console() { return g_v.role == VersusRole::Host ? 0 : 1; }

void on_packet(bool sent, const uint8_t* data, size_t size) {
    if (!exchanging()) return;
    const size_t header = sent == (g_v.role == VersusRole::Host) ? kHostHeader : 0;
    if (size < header + kPacket) return;
    data += header;
    if (sent) {
        for (int k = 0; k < 3; k++) g_exchange.sent[k] = data[kGiven[k] + my_console()];
    } else {
        if (g_exchange.came.size() >= kPacketsKept) g_exchange.came.erase(g_exchange.came.begin(), g_exchange.came.begin() + kPacketsKept / 2);
        std::copy_n(data, kPacket, g_exchange.came.emplace_back().begin());
    }
}

int on_exchange(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    const uint32_t at = c.r[0], arg = c.r[1], mine = my_console(), theirs = 1 - mine;
    if (exchanging()) {
        if (g_exchange.at != at) g_exchange = {at, false, {}, {}, {}};  // it has read nothing yet: the other one repeats its first
        const uint32_t newest = g_at.received + kPacketRoom * theirs;
        for (const auto& packet : std::exchange(g_exchange.came, {})) {
            for (uint32_t i = 0; i < kPacket; i++) wr8(newest + i, packet[i]);
            call(c, g_at.exchange_read_fn, at, theirs);
            g_exchange.newest = packet;
        }
        if (g_exchange.heard)  // what the game has may be older
            for (uint32_t i = 0; i < kPacket; i++) wr8(newest + i, g_exchange.newest[i]);
        bool sent = true, answered = true;
        for (int k = 0; k < 3; k++) {
            const uint8_t giving = uint8_t(rd32(at + kGiving[k] + 4 * mine));
            sent = sent && g_exchange.sent[k] == giving;
            answered = answered && rd8(newest + kGiven[k] + mine) == giving;
        }
        if (answered && rd32(at + kGiving[0] + 4 * mine) != 0) g_exchange.heard = true;
        if (sent && g_exchange.heard) {
            for (int k = 0; k < 3; k++) wr8(newest + kGiven[k] + mine, g_exchange.sent[k]);
            // And the items the other console has had, a bit each: ours up to this one. An older map would send the game
            // to an item that does not exist.
            const uint32_t kind = g_exchange.sent[0], item = g_exchange.sent[1];
            const uint32_t bit = kind == kKindOfBothTeams ? item & 31 : item & 15;
            wr32(newest + kItemsHad + 4 * mine, rd32(at + kItemsToGive + 4 * mine) & uint32_t((2ull << bit) - 1));
        }
        c.r[0] = at, c.r[1] = arg;
    }
    modhooks::call_original(hook);
    return IE_HOOK_CONTINUE;
}

// More than half of the way to black (MASTER_BRIGHT).
bool dark(uint32_t reg) {
    const uint16_t bright = rd16(reg);
    return bright >> 14 == 2 && (bright & 0x1F) > 8;
}

// The loading card stays until the pitch is there: what the game goes through before it is not
// the player's.
void match_scenes() {
    const uint32_t mode = rd32(g_at.app + 0x30);
    if (mode < 0x02000000 || mode >= 0x02400000 || rd32(g_at.app + 0x0C) != 2) return;
    uint32_t now[2];
    for (uint32_t screen = 0; screen < 2; screen++)
        now[screen] = rd32(mode + 0x24 + (rd32(mode + 0x18 + 4 * screen) & 7) * 0x18 + 0x0C * screen);
    if (now[0] != g_v.scene) {
        g_v.scene = now[0];
        NTR_LOG("[versus] scene 0x%02x (frame %llu, %.1f s)\n", now[0], (unsigned long long)g_v.frames, waited_ms() / 1000.0);
    }
    if (g_v.arrived || now[0] != kScenePitch || now[1] != kScenePitch + 1) return;
    // There, it is black for a while, then behind a fade: the card stays over that too.
    const bool shown = button_play_wait(MatchWait::None) == MatchWait::Place && !dark(0x0400006Cu) && !dark(0x0400106Cu);
    if (!shown && g_v.pitch_since++ < kFadeFrames) return;
    g_v.arrived = true;
    NTR_LOG("[versus] the pitch is there (frame %llu, %.1f s)\n", (unsigned long long)g_v.frames, waited_ms() / 1000.0);
    host_versus_arrived();
}

// Nobody holds the other player: when the time is up, the answer is given for them.
void wait_frame() {
    constexpr int kSecond = 60, kEvery = 40, kHeld = 6;  // the game does not read the buttons at every frame
    if (++g_v.held > kHeld) g_keys = 0;
    button_play_wait_tick();
    const MatchWait now = button_play_wait(g_v.wait);
    const bool brief = stop_of(g_v.wait) == 4;
    if (now == MatchWait::None || (now == MatchWait::Text && brief)) {
        // A picture passes between two screens of the same stop: taking a choice back gives no time back.
        g_v.mine_left--, g_v.theirs_left--;
        if (g_v.wait != MatchWait::None && ++g_v.gone > (brief ? 75 : 90)) g_v.wait = MatchWait::None;
        return;
    }
    g_v.gone = 0;
    const Patience p = patience(now, rd8(g_at.period) == 0);
    const bool same = g_v.wait != MatchWait::None &&
                      (stop_of(now) == stop_of(g_v.wait) || now == MatchWait::Menu || g_v.wait == MatchWait::Menu);
    if (!same) {
        g_v.since = g_v.tries = 0;
        g_v.mine_left = g_v.theirs_left = p.longest * kSecond;
    }
    g_v.wait = now;
    g_v.since++;
    g_v.mine_left--;
    g_v.theirs_left--;
    if (theirs(now)) {
        g_v.theirs_left = std::min(g_v.theirs_left, p.last * kSecond);
        return;
    }
    if (button_play_other_ready(now)) g_v.mine_left = std::min(g_v.mine_left, p.last * kSecond);
    if (g_v.mine_left > 0 || -g_v.mine_left % kEvery != 0) return;
    g_keys = button_play_answer(now, g_v.tries++);
    g_v.held = 0;
}

}  // namespace

bool versus_clock(VersusClock& out) {
    if (g_v.phase != Phase::Match || !g_v.arrived || g_v.wait == MatchWait::None || g_v.gone > 0) return false;
    out.mine = !theirs(g_v.wait);
    if (!out.mine && button_play_other_ready(g_v.wait)) return false;  // both have answered
    out.seconds = std::max(0, (out.mine ? g_v.mine_left : g_v.theirs_left) + 59) / 60;
    return patience(g_v.wait).always_shown || (out.mine ? out.seconds <= 10 : g_v.since > 180);
}

uint16_t versus_keys() { return g_v.phase == Phase::Match ? g_keys : 0; }

bool versus_supported(online::Cartridge other) { return g_at.mapped() && lobby_addresses(other).mapped(); }

bool versus_request(VersusRole role) {
    if (!g_at.mapped() || g_v.phase != Phase::Off) return false;
    g_v = Versus{};
    g_exchange = {};
    g_v.role = role;
    enter(Phase::Calm);
    NTR_LOG("[versus] asked: %s\n", role == VersusRole::Host ? "host" : "join");
    return true;
}

bool versus_on() { return g_v.phase != Phase::Off; }
bool versus_waits_for_player() { return g_v.phase == Phase::Calm && g_v.frames > 2 * kCalmFrames; }
bool versus_away() { return g_v.phase >= Phase::Opening; }
bool versus_opens() {
    return g_v.phase == Phase::Opening || g_v.phase == Phase::Lobby || (g_v.phase == Phase::Match && !g_v.arrived);
}
bool versus_in_lobby() { return g_v.phase == Phase::Lobby; }
bool versus_in_match() { return g_v.phase == Phase::Match; }
bool versus_opening() { return g_v.phase == Phase::Opening; }

bool versus_take_result(VersusResult& out) {
    if (!g_v.result_ready || g_v.phase != Phase::Off) return false;
    g_v.result_ready = false;
    out = g_v.result;
    return true;
}

void versus_leave(const char* why, bool by_choice) {
    if (g_v.phase == Phase::Off || g_v.phase == Phase::Leaving || versus_finished()) return;
    if (!versus_away()) {
        NTR_LOG("[versus] over before it started: %s\n", why);
        g_v.result.gave_up = true;
        g_v.result_ready = true;
        return enter(Phase::Off);
    }
    start_leaving(why, by_choice);
}

bool versus_finished() { return g_v.phase == Phase::Match && g_v.ended; }

VersusResult versus_score(bool gave_up) {
    VersusResult result = g_v.result;
    result.gave_up = gave_up && !g_v.ended;
    return result;
}

void versus_frame(const VersusWorld& world, const std::function<void()>& save) {
    if (g_v.phase == Phase::Off) return;
    g_v.frames++;
    const bool calm = world.calm;
    const uint32_t saved = world.saves;
    const auto keep = [] {
        if (moment_request_keep([](std::vector<uint8_t>&& moment) { g_v.world = std::move(moment); })) enter(Phase::Keeping);
    };
    switch (g_v.phase) {
    case Phase::Off: case Phase::Opening: break;
    case Phase::Calm:
        if (g_v.frames > kArrivalFrames) {
            versus_leave("the player is busy");
            break;
        }
        if (!calm) {  // a dialogue, a menu, a scene: it is found again as it is, and the team is the last saved one
            if (g_v.frames > kCalmFrames && world.saved_game) keep();
            break;
        }
        g_v.saves = saved;
        save();
        enter(Phase::Saving);
        break;
    case Phase::Saving:  // the team that plays is the one of this moment
        if ((calm && saved != g_v.saves) || (g_v.frames > kCalmFrames && world.saved_game)) keep();
        break;
    case Phase::Keeping:
        if (g_v.world.empty()) {  // cannot be kept: said in the log
            versus_leave("the world cannot be kept");
            break;
        }
        g_v.save_image = card_save_data();
        NTR_LOG("[versus] the place and the save are kept (%zu bytes)\n", g_v.world.size());
        card_keep_in_memory(true);
        enter(Phase::Opening);
        host_online_loading();
        fresh_state_request_load();
        break;
    case Phase::Lobby: lobby_frame(); break;
    case Phase::Match: {
        match_scenes();
        if (g_v.arrived) wait_frame();
        if (!g_v.arrived && waited_ms() > kArrivalMs) return start_leaving("the pitch did not open", false);
        const uint8_t home = rd8(g_at.goals), away = rd8(g_at.goals + 1);
        const bool second = rd8(g_at.away_flag) != 0;
        if (home <= 99 && away <= 99) g_v.result.mine = second ? away : home, g_v.result.theirs = second ? home : away;
        if (rd8(g_at.period) >= kFirstShootoutPeriod && rd32(g_at.shootout + 8) != 0) {
            const uint32_t first = rd32(g_at.shootout), other = rd32(g_at.shootout + 4);
            g_v.result.shootout = true;
            if (first <= 99 && other <= 99) g_v.result.my_kicks = int(second ? other : first), g_v.result.their_kicks = int(second ? first : other);
        }
        if (const uint8_t period = rd8(g_at.period); period != g_v.period) {
            g_v.period = period;
            NTR_LOG("[versus] period %u, over %u, goals %u - %u\n", period, rd8(g_at.over), home, away);
        }
        if (rd8(g_at.over) == 1) g_v.ended = g_v.result.played = true;
        // « Victoire ! » is the last of it: the records and the save the game offers next are not the player's.
        if (g_v.ended && rd8(g_at.after_match) != 0) start_leaving("the match is over");
        break;
    }
    case Phase::Leaving:
        if (g_v.world.empty()) break;  // on its way back
        if (!moment_request_load(g_v.world, [](bool ok) {
                if (!ok) NTR_LOG("[versus] the world is opened again from the last save\n");
                card_set_image(std::exchange(g_v.save_image, {}));
                host_versus_world_back(ok);
                g_v.result_ready = true;
                enter(Phase::Off);
            })) break;
        g_v.world.clear();
        break;
    }
}

void versus_install_hooks() {
    online::Cartridge cart{};
    if (!host_online_start(cart)) return;
    const LobbyAddresses at = lobby_addresses(cart);
    if (!at.mapped()) return;
    const struct { int overlay; uint32_t address; IeHookFn fn; } hooks[] = {
        {3, at.menu_mode_init_fn, on_menu_mode_init}, {3, at.lobby_frame_fn, on_lobby_frame},
        {30, at.rules_frame_fn, on_rules_frame}, {69, at.teams_frame_fn, on_teams_frame},
        {1, at.exchange_fn, on_exchange}};
    for (const auto& [overlay, address, fn] : hooks) {
        char where[32];
        std::snprintf(where, sizeof where, "ov%03d:0x%08x", overlay, address);
        modhooks::Target target;
        std::string error;
        if (!modhooks::resolve(where, target, error) || modhooks::add(&kOwner, target, IE_HOOK_REPLACE, fn, nullptr) < 0) {
            NTR_LOG("[versus] no hook on %s: %s\n", where, error.c_str());
            return;
        }
    }
    wm_tap_set(on_packet);
    g_at = at;
}

// The story team plays: it is put in the first saved multiplayer team, as the game's « Multijoueur
// › Équipe » screen would, and chosen. All of it goes away with the versus.
void versus_open_lobby(Cpu& c) {
    const uint32_t team = call(c, g_at.team_fn, g_at.match, 0);
    const uint32_t lists = g_at.match + g_at.member_lists;
    for (uint32_t k = 0; k < kMemberListSize; k += 2) wr16(lists + 3 * kMemberListSize + k, rd16(lists + k));
    wr16(g_at.saved_team_formation, rd16(team + 0x3E));
    uint16_t captain = 0;
    for (uint32_t i = 0; i < g_at.characters; i++) {
        const uint32_t character = call(c, g_at.character_fn, i);
        if (character == 0 || !(rd16(character + 0xF0) & 1)) continue;
        // The place on the pitch the wireless match reads: the one of the list, 1 to 16 (0: not in the team).
        const uint16_t id = rd16(character + 0x42);
        uint8_t place = 0;
        for (uint32_t k = 0; k < kMemberListSize / 2 && place == 0; k++) {
            if (id != 0 && rd16(lists + 2 * k) == id) place = uint8_t(k + 1);
        }
        wr8(character + kWirelessPlace, place);
        const uint32_t state = call(c, g_at.character_state_fn, character);
        if (state != 0 && (rd16(state + 0x5A) & 0x8000)) captain = rd16(character + 0x42);
    }
    if (captain == 0) captain = rd16(lists);  // the story has none: the first of the list, its goalkeeper
    wr16(g_at.saved_team_captain, captain);
    // Two story teams have the same name: each is called after its player.
    if (const std::vector<uint8_t> name = online::online_player_name(host_online_name()); !name.empty() && name.size() <= 12) {
        for (uint32_t i = 0; i < 32; i++) wr8(team + i, i < name.size() ? name[i] : 0);
    }
    // The crest of the multiplayer teams: the match cannot draw the story one (1, Raimon).
    if (rd8(team + 0x2D) < kFirstCrest) wr8(team + 0x2D, kFirstCrest);
    wr8(g_at.saved_team_choice, 0);
    call(c, g_at.use_saved_team_fn, g_at.match, 0);
    NTR_LOG("[versus] team: formation %u, captain %u, crest %u\n", rd16(g_at.saved_team_formation), captain, rd8(team + 0x2D));
    wr8(g_at.title_flags + 0xC1, 1);
    wr32(g_at.app + 0x08, online::kIe1AppModeTitle);
}

bool versus_takes_exit(uint32_t asked) {
    switch (g_v.phase) {
    case Phase::Lobby:
        if (asked != online::kIe1AppModeMatch) break;
        NTR_LOG("[versus] the match opens (after %.1f s in the lobby)\n", waited_ms() / 1000.0);
        enter(Phase::Match);
        return false;
    case Phase::Match:  // asked on several frames until it opens
        if (asked == online::kIe1AppModeMatch) return false;
        break;
    case Phase::Leaving: return true;
    default: return false;
    }
    NTR_LOG("[versus] the game leaves for mode %u, goals %d - %d\n", asked, g_v.result.mine, g_v.result.theirs);
    start_leaving("the game is done", false);
    return true;
}

}  // namespace ntr
