// The order of the shooters of a shoot-out (native_order.h): the DS's screen read, its keys answered, its own routines
// called to swap two of them and to give the list to the match.
//
// The screen is overlay 63 of IE1, 68 of IE2. Its object: +8 the state (4 it waits for the player, 7 and 8 it goes on),
// +0xC 1 while the stylus holds nobody, +0x70 the players' numbers in their order, +0x88 how many.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/native_order.h>

#include <algorithm>
#include <map>
#include <utility>

#include <ntr/common.h>
#include <ntr/ie_mod_api.h>

#include "mod_hooks.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kClass = per_game(0x02168198u, 0x0216B118u);
constexpr int kOverlay = kIe1 ? 63 : 68;
constexpr uint32_t kKeys = per_game(0x02167988u, 0x0216A908u);     // (object, pressed): once a frame
constexpr uint32_t kSwap = per_game(0x021676A8u, 0x0216A628u);     // (object, place, place)
constexpr uint32_t kPutBack = per_game(0x021675F0u, 0x0216A570u);  // (object, -1): the DS's pictures follow the list
constexpr uint32_t kDone = per_game(0x02167108u, 0x0216A088u);     // (object): the match has the list
constexpr uint32_t kSpeaks = per_game(0x02161CC0u, 0x02164AA0u), kSpeaker = per_game(0x020C4C18u, 0x020C4608u);  // (that object): a box is over the screen
constexpr uint32_t kFree = 4, kList = 0x70, kCount = 0x88, kMost = 11;
constexpr uint32_t kSoundOk = 1, kSoundMove = 8, kSoundNo = 4;
constexpr uint16_t kA = 1, kB = 2, kStart = 8, kRight = 0x10, kLeft = 0x20, kUp = 0x40, kDown = 0x80;

constexpr uint32_t kWireless = per_game(0x020CAC40u, 0x020CA380u) + 0x1A;
constexpr uint32_t kPlaces = per_game(0x020E09E0u, 0x020E0300u) + 0x81F0u;  // the players of the match, ours first

const int kOwner = 0;  // the hook's owner in the registry (the runtime)
bool g_ready = false, g_shown = false, g_speaks = false;  // the last: a box of the DS is over the screen
int g_focus = 0, g_carried = -1;
std::map<uint32_t, int> g_kick;  // by player's number, worked out by the game

// Two consoles: each waits for the other, the DS's screen says it.
uint32_t object() {
    if (!g_ready || !pages_on()) return 0;
    const uint32_t manager = state().scenes(), p = manager ? rd32(manager + 0x80u) : 0;
    return valid(p) && rd32(p) == kClass && overlay_at(kClass) == kOverlay && !rd8(kWireless) ? p : 0;
}

int count(uint32_t o) { return int(std::min(rd32(o + kCount), kMost)); }
uint32_t uid_at(uint32_t o, int place) { return rd16(o + kList + 2 * uint32_t(place)); }

// Two rows on the page: the first five, then the others.
int moved_by(int from, uint16_t keys, int n) {
    if (keys & kRight) return (from + 1) % n;
    if (keys & kLeft) return (from + n - 1) % n;
    if (n <= kOrderFirst || !(keys & (kUp | kDown))) return from;
    if (from < kOrderFirst) return std::min(from + kOrderFirst, n - 1);
    return std::min(from - kOrderFirst, kOrderFirst - 1);
}

void take(const Game& game, uint32_t o, int place) {
    g_focus = place;
    if (g_carried < 0) {
        g_carried = place;
        return sound(game, kSoundOk);
    }
    const int from = std::exchange(g_carried, -1);
    if (from == place) return sound(game, kSoundNo);
    game(kSwap, {o, uint32_t(from), uint32_t(place)});
    game(kPutBack, {o, ~0u});
    sound(game, kSoundOk);
}

int keys_before(IeHookCall* call, void*) {
    const uint32_t o = call->args[0];
    if (!o || o != object()) return IE_HOOK_CONTINUE;
    const Game game{*reinterpret_cast<Cpu*>(call->cpu)};
    const int area = take_page_area(), n = count(o);
    if (g_speaks = game(kSpeaks, {rd32(kSpeaker)}); g_speaks) return IE_HOOK_CONTINUE;
    if (rd32(o + 8) != kFree || rd32(o + 0xC) != 1 || !n) return IE_HOOK_SKIP;
    for (int i = 0; i < n; i++) {
        const uint32_t uid = uid_at(o, i);
        if (g_kick.count(uid)) continue;
        int16_t stats[8] = {};
        if (const uint32_t e = entry_by_uid(game, uid)) read_stats(game, e, stats);
        g_kick[uid] = stats[1];
    }
    const uint16_t keys = uint16_t(call->args[1]);
    if (area >= kOrderPick && area < kOrderPick + n) {
        take(game, o, area - kOrderPick);
    } else if (area == kOrderDone || (keys & kStart)) {
        g_carried = -1;
        sound(game, kSoundOk);
        game(kDone, {o});
    } else if (g_carried >= 0 && (area == kOrderBack || (keys & kB))) {
        g_carried = -1;
        sound(game, kSoundNo);
    } else if (keys & kA) {
        take(game, o, std::min(g_focus, n - 1));
    } else if (const int to = moved_by(std::min(g_focus, n - 1), keys, n); to != g_focus) {
        g_focus = to;
        sound(game, kSoundMove);
    }
    return IE_HOOK_SKIP;
}

}  // namespace

void native_order_install_hooks() {
    if (g_ready || modhooks::locked()) return;
    const std::string where = hook_place(kOverlay, kKeys);
    modhooks::Target target;
    std::string error;
    g_ready = modhooks::resolve(where, target, error) && modhooks::add(&kOwner, target, IE_HOOK_PRE, keys_before, nullptr) >= 0;
    if (!g_ready) NTR_LOG("[order] no hook on %s %s\n", where.c_str(), error.c_str());
}

void native_order_forget() {
    g_focus = 0, g_carried = -1, g_speaks = false;
    g_kick.clear();
}

bool native_order_view(OrderView& v) {
    const uint32_t o = object();
    if (!o || g_speaks) {
        if (!o) g_speaks = false;
        if (g_shown) drop_page_areas();  // a click made as it closed is not for the next page
        g_shown = false, g_focus = 0, g_carried = -1;
        g_kick.clear();
        return false;
    }
    g_shown = true;
    v.dark = rd32(o + 8) < kFree ? 1 : 1 - gpu2d_light();
    if (v.dark >= 1) return true;
    const int n = count(o);
    int unpacked = 0;
    for (int i = 0; i < n; i++) {
        OrderPlayer p;
        for (uint32_t k = 0; k < 16; k++) {
            const uint32_t e = rd32(kPlaces + 4 * k);
            const auto who = valid(e) ? state().person(e) : std::nullopt;
            if (!who || who->uid != uid_at(o, i)) continue;
            p.who.uid = who->uid, p.who.element = who->element, p.who.position = who->position, p.who.captain = who->captain;
            p.who.name = letters_at(who->nickname_at, 16);
            p.fp = who->fp, p.fp_max = who->fp_max;
            unpacked += native_portrait(e, PageTeam::Ours, p.who, unpacked < 3);
            break;
        }
        const auto kick = g_kick.find(uid_at(o, i));
        p.kick = kick != g_kick.end() ? kick->second : 0;
        v.players.push_back(std::move(p));
    }
    v.focus = std::clamp(g_focus, 0, std::max(0, n - 1)), v.carried = g_carried < n ? g_carried : -1;
    return true;
}

#else

void native_order_install_hooks() {}
bool native_order_view(OrderView&) { return false; }
void native_order_forget() {}

#endif

}  // namespace ntr
