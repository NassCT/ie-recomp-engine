/* Test helper (tools/tests/test_native_mods.py), not an example: on the field, at the frame given by
 * XP_CALLER_AT, calls the game's routine that adds experience to a player (0x02082150: the team
 * 0x020E8E00, the first player of the team's list, 100 points) from a hook, as the match bonus
 * screen does, and logs that player's experience before and after. With the Gains ×2 mod on, its
 * hook scales the 100. */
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

static int pre_field(IeHookCall* call, void* user) {
    uint32_t args[3] = {TEAM, 0, 100u};
    const uint32_t record = PLAYERS;
    uint32_t before;
    char line[96];
    (void)user;
    if (g_done || g_api->frame() < g_at) return IE_HOOK_CONTINUE;
    g_done = 1;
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
