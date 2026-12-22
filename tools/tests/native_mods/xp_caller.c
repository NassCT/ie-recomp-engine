/* Test helper (tools/tests/test_native_mods.py), not an example: on the field, at the frame given by
 * XP_CALLER_AT, calls the game's routine that adds experience to a player (0x02082150: the team
 * 0x020E8E00, the first player of the team's list, 100 points) from a hook, as the match bonus
 * screen does, and logs that player's experience before and after. With the Gains ×2 mod on, its
 * hook scales the 100.
 * On Inazuma Eleven 2 (French cartridges) the same routine is 0x02083d7c, the team 0x020E8720
 * with its list at +0xC44; the helper logs the word of the save data (0x020CA380) that grew. */
#include <stdio.h>
#include <stdlib.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;
static uint64_t g_at;
static int g_done;

/* French cartridge: the team's players, 0x70 bytes each (+0 experience), in the order of the
 * team's list of ids (team +0xBE0, two u16 a player), as the routine finds them. */
#define TEAM 0x020E8E00u
#define PLAYERS 0x020CB7E8u

#define IE2_TEAM 0x020E8720u
#define IE2_SAVE 0x020CA380u
#define IE2_SAVE_SIZE 0x8000u

static uint32_t g_save[IE2_SAVE_SIZE / 4];

static void ie2_call(IeHookCall* call) {
    uint32_t args[3] = {IE2_TEAM, 0, 100u};
    uint32_t i;
    char line[96];
    args[1] = g_api->read16(g_api->read32(IE2_TEAM + 0xC44u));
    g_api->read_block(g_save, IE2_SAVE, IE2_SAVE_SIZE);
    g_api->call_guest(call->cpu, 0x02083d7cu, args, 3);
    for (i = 0; i < IE2_SAVE_SIZE / 4; i++) {
        const uint32_t now = g_api->read32(IE2_SAVE + 4 * i);
        if (now != g_save[i]) {
            snprintf(line, sizeof line, "player %u: save word +0x%x %u -> %u", (unsigned)args[1], (unsigned)(4 * i),
                     (unsigned)g_save[i], (unsigned)now);
            g_api->log(g_mod, line);
            return;
        }
    }
    g_api->log(g_mod, "the save did not change");
}

static int pre_field(IeHookCall* call, void* user) {
    uint32_t args[3] = {TEAM, 0, 100u};
    const uint32_t record = PLAYERS;
    uint32_t before;
    char line[96];
    (void)user;
    if (g_done || g_api->frame() < g_at) return IE_HOOK_CONTINUE;
    g_done = 1;
    if (g_api->game_code[0] == 'B') {
        ie2_call(call);
        return IE_HOOK_CONTINUE;
    }
    args[1] = g_api->read16(g_api->read32(TEAM + 0xBE0u));
    before = g_api->read32(record);
    g_api->call_guest(call->cpu, 0x02082150u, args, 3);
    snprintf(line, sizeof line, "first player experience %u -> %u", (unsigned)before, (unsigned)g_api->read32(record));
    g_api->log(g_mod, line);
    return IE_HOOK_CONTINUE;
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    const char* at = getenv("XP_CALLER_AT");
    g_api = api;
    g_mod = mod;
    g_at = at ? (uint64_t)atoll(at) : 0;
    return api->hook(mod, "FieldMenu_OnTouch", IE_HOOK_PRE, pre_field, NULL) < 0;
}
