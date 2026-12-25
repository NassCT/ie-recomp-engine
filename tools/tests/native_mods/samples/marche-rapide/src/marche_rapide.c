/* Marche rapide (fast walk): the team leader walks faster on the field of Inazuma Eleven
 * (European cartridges). Example native mod (docs/mods/NATIVE-MODS.md), MIT.
 *
 * Each frame, how far the leader moved since the last frame is scaled by the chosen factor
 * (settings.json: x1.25, x1.5, x2), while no event script runs (cutscenes keep their pace) and
 * only for a step (a jump, a new map or a warp is left alone). The game's own collision runs
 * on the next frame from where the leader is, so walls still stop the walk.
 */
#include <stdlib.h>
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;
static uint32_t g_shift;
static uint32_t g_last_entity;
static int32_t g_last[3];

/* FR addresses (docs/online/IE1-HOOKS.md); the other cartridges are lower by g_shift. */
#define CHAR_MGR_PTR 0x020C4C2Cu
#define EVENT_RUNNING 0x020E093Cu
#define MAX_STEP 0x4000  /* larger moves are not a walk */

static int factor_percent(void) {
    const char* f = g_api->setting(g_mod, "speed", "150");
    const int p = atoi(f);
    return p >= 100 && p <= 300 ? p : 150;
}

static uint32_t leader_entity(void) {
    const uint32_t mgr = g_api->read32(CHAR_MGR_PTR - g_shift);
    uint32_t handle, slot;
    if (mgr < 0x02000000u || mgr >= 0x02400000u) return 0;
    if ((int32_t)g_api->read32(mgr + 0x28u) <= 0) return 0;  /* party count */
    handle = g_api->read32(mgr + 0x18u);
    if (!handle) return 0;
    for (slot = 0; slot < 24; slot++) {
        const uint32_t e = mgr + 0x30u + slot * 0xD4u;
        if (g_api->read32(e + 0x5Cu) == handle) return e;
    }
    return 0;
}

static void on_frame(uint64_t frame, void* user) {
    const uint32_t e = leader_entity();
    const int percent = factor_percent();
    int32_t now[3];
    int i, moved = 0, small = 1;
    (void)frame;
    (void)user;
    if (!e) {
        g_last_entity = 0;
        return;
    }
    for (i = 0; i < 3; i++) now[i] = (int32_t)g_api->read32(e + 0x84u + 4u * (uint32_t)i);
    if (e == g_last_entity && g_api->read32(EVENT_RUNNING - g_shift) == 0 && percent != 100) {
        for (i = 0; i < 3; i += 2) {  /* x and z: the ground plane */
            const int32_t d = now[i] - g_last[i];
            if (d) moved = 1;
            if (abs(d) > MAX_STEP) small = 0;
        }
        if (moved && small) {
            for (i = 0; i < 3; i += 2) {
                const int32_t d = now[i] - g_last[i];
                now[i] += (int32_t)((int64_t)d * (percent - 100) / 100);
                g_api->write32(e + 0x84u + 4u * (uint32_t)i, (uint32_t)now[i]);
            }
        }
    }
    g_last_entity = e;
    memcpy(g_last, now, sizeof g_last);
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    const char* code = api->game_code;
    if (api->api_version < 1 || api->struct_size < sizeof(IeModApi)) return 1;
    g_api = api;
    g_mod = mod;
    g_shift = strcmp(code, "YEEP") == 0 ? 0x560u : strcmp(code, "YEEI") == 0 ? 0x200u : strcmp(code, "YEES") == 0 ? 0x120u : 0;
    api->on_frame(mod, on_frame, NULL);
    api->log(mod, "ready");
    return 0;
}
