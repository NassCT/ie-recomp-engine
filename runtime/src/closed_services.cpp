// What the games gave through services that no longer answer (roadmap 1.7.d, decision 0018,
// docs/modding/CLOSED-SERVICES.md): the Nintendo Wi-Fi Connection closed in 2014, and the link of
// IE2's two versions needs a second console with the other cartridge.
//
// The player asks for them where the games always did, in Multiplayer on the title screen, and the
// games' own screens do the rest:
//  - Download > Nintendo WFC: "Update?", Yes. The screen would start connecting; it goes to its
//    result instead, with the gifts set in the save's copy as the download set them: "Download
//    complete", then the game's own "Save and quit?" (No puts back what was there). With every gift
//    already there it says "No new data".
//  - Secret (IE2; the game lists it once Torch or Gazelle has been met in the forest): after two
//    seconds of search the game is told that it has seen the other version, and shows its own success.
//    Chaos then waits at the Royal Academy.
// Never online: the server decides there.
#include <string>

#include <ntr/guest.h>

#include "closed_services.h"
#include "game.h"
#include "mod_hooks.h"
#include "runtime.h"

namespace ntr {

// One more weekly player each week of the service, in an order of the save's own.
static constexpr uint8_t kWeeklyPlayers = 52;

bool gifts_add(uint8_t (&gifts)[4]) {
    // Items 1 to 8, how many of the weekly players, the 8 players, items 101 to 104 (item.dat 0x29).
    static constexpr uint8_t kAll[4] = {0xFF, 0x00, 0xFF, 0x0F};
    bool added = false;
    for (int i = 0; i < 4; i++) {
        added |= (gifts[i] & kAll[i]) != kAll[i];
        gifts[i] |= kAll[i];
    }
    if (gifts[1] < kWeeklyPlayers) {
        gifts[1] = kWeeklyPlayers;
        added = true;
    }
    return added;
}

#ifdef NTR_GIFTS

namespace {

const int kOwner = 0;  // the hooks' owner in the registry (the runtime, not a mod)
#ifdef NTR_GIFTS_2008
constexpr uint32_t kGiftBytes = 3;
#else
constexpr uint32_t kGiftBytes = 4;
#endif

// The download screen: the library's last two results, or the only one of IE1 Japan.
constexpr uint32_t kConnecting = 1, kResultShown = 2;
#ifdef NTR_GIFTS_2008
constexpr uint32_t kDownloadResult = 0xE4, kDownloadLastResult = kDownloadResult;
constexpr uint32_t kNewData = 4, kNoNewData = 5;
#else
constexpr uint32_t kDownloadResult = 0x3E0, kDownloadLastResult = 0x3E4;
constexpr uint32_t kNewData = 7, kNoNewData = 8;
#endif

void read_gifts(uint8_t gifts[4]) {
    gifts[3] = 0xFF;  // IE1 Japan has no items 101 to 104: nothing to add
    for (uint32_t i = 0; i < kGiftBytes; i++) gifts[i] = rd8(NTR_GIFTS + i);
}

int download_state_before(IeHookCall* call, void*) {
    if (host_online_session() || call->args[1] != kConnecting) return IE_HOOK_CONTINUE;
    uint8_t gifts[4];
    read_gifts(gifts);
    const bool added = gifts_add(gifts);
    for (uint32_t i = 0; i < kGiftBytes; i++) wr8(NTR_GIFTS + i, gifts[i]);
    const uint32_t screen = call->args[0], result = added ? kNewData : kNoNewData;
    wr32(screen + kDownloadResult, result);
    wr32(screen + kDownloadLastResult, result);
    reinterpret_cast<Cpu*>(call->cpu)->r[1] = kResultShown;
    NTR_LOG("[services] download screen answered: %s\n", added ? "new data" : "nothing new");
    return IE_HOOK_CONTINUE;
}

#ifdef NTR_FN_SAVE_LOAD
// The "Save and quit?" after a download writes the items 1 to 8 and the weekly count, not the other two bytes.
// A save that holds both of those in full has asked for the download: the rest is given back as it is read.
int save_loaded_after(IeHookCall*, void*) {
    if (host_online_session() || rd8(NTR_GIFTS) != 0xFF || rd8(NTR_GIFTS + 1) < kWeeklyPlayers) return IE_HOOK_CONTINUE;
    uint8_t gifts[4];
    read_gifts(gifts);
    if (!gifts_add(gifts)) return IE_HOOK_CONTINUE;
    for (uint32_t i = 0; i < kGiftBytes; i++) wr8(NTR_GIFTS + i, gifts[i]);
    NTR_LOG("[services] downloaded gifts completed in the loaded save\n");
    return IE_HOOK_CONTINUE;
}
#endif

#ifdef NTR_FN_SECRET_UPDATE
// The "Secret" screen: its state, the frames spent searching, whether the other version was seen.
constexpr uint32_t kSecretState = 0x0C, kSecretFrames = 0x10C, kSecretSeen = 0x2D;
constexpr uint32_t kSearching = 1;
constexpr uint32_t kShownFrames = 120;   // of "Searching..." before the answer
constexpr uint32_t kTimeoutFrames = 0x708;  // past it the game concludes: seen or nobody

int secret_update_before(IeHookCall* call, void*) {
    const uint32_t screen = call->args[0];
    if (host_online_session() || rd32(screen + kSecretState) != kSearching) return IE_HOOK_CONTINUE;
    const uint32_t frames = rd32(screen + kSecretFrames);
    if (frames < kShownFrames || frames > kTimeoutFrames) return IE_HOOK_CONTINUE;
    wr8(screen + kSecretSeen, 1);
    wr32(screen + kSecretFrames, kTimeoutFrames + 1);
    NTR_LOG("[services] link with the other version answered\n");
    return IE_HOOK_CONTINUE;
}
#endif

void add(const char* where, IeHookFn fn, int32_t kind = IE_HOOK_PRE) {
    modhooks::Target target;
    std::string error;
    if (!modhooks::resolve(where, target, error) || modhooks::add(&kOwner, target, kind, fn, nullptr) < 0) {
        NTR_LOG("[services] no hook on %s %s\n", where, error.c_str());
    }
}

}  // namespace

bool gifts_missing() {
    uint8_t gifts[4];
    read_gifts(gifts);
    return gifts_add(gifts);
}

void closed_services_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    add(NTR_FN_DOWNLOAD_STATE, download_state_before);
#ifdef NTR_FN_SAVE_LOAD
    add(NTR_FN_SAVE_LOAD, save_loaded_after, IE_HOOK_POST);
#endif
#ifdef NTR_FN_SECRET_UPDATE
    add(NTR_FN_SECRET_UPDATE, secret_update_before);
#endif
}

#else

bool gifts_missing() { return false; }
void closed_services_install_hooks() {}

#endif

}  // namespace ntr
