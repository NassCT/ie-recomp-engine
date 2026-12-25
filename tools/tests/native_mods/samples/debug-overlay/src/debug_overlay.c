/* Debug overlay: a panel over the game with what the code is doing, for modders. Example native
 * mod (docs/mods/NATIVE-MODS.md), MIT. Works on every IE1 and IE2 cartridge.
 *
 *  - post hook on FS_OpenFileEx: the last files the game opened (path read from r1 at the call)
 *    and whether they were found (r0 after it);
 *  - pre hook on FS_StartOverlay: the overlays loaded, with a count;
 *  - the overlays now in the main and bottom-screen areas (api->overlay_at);
 *  - on IE1 (European), the leader's position on the field.
 */
#include <stdio.h>
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;

#define RECENT 4
static char g_files[RECENT][64];
static int g_file_found[RECENT];
static unsigned g_files_opened;
static unsigned g_overlays_started;
static int g_last_overlay = -1;
static int g_ie1;
static uint32_t g_shift;
static int g_corner;  /* settings: 0 left, 1 right */

static int post_open(IeHookCall* call, void* user) {
    int i, k;
    (void)user;
    for (i = RECENT - 1; i > 0; i--) {
        memcpy(g_files[i], g_files[i - 1], sizeof g_files[i]);
        g_file_found[i] = g_file_found[i - 1];
    }
    for (k = 0; k + 1 < (int)sizeof g_files[0]; k++) {
        g_files[0][k] = (char)g_api->read8(call->args[1] + (uint32_t)k);
        if (!g_files[0][k]) break;
    }
    g_files[0][k] = 0;
    g_file_found[0] = g_api->reg_get(call->cpu, 0) != 0;
    g_files_opened++;
    return 0;
}

static int pre_overlay(IeHookCall* call, void* user) {
    (void)user;
    g_last_overlay = (int)g_api->read32(call->args[0]);  /* FS_StartOverlay(FSOverlayInfo*): the id comes first */
    g_overlays_started++;
    return IE_HOOK_CONTINUE;
}

static void on_frame(uint64_t frame, void* user) {
    char line[160];
    float x, y = 8;
    int i;
    (void)user;
    if (strcmp(g_api->setting(g_mod, "show", "on"), "on") != 0) return;
    g_corner = strcmp(g_api->setting(g_mod, "corner", "left"), "right") == 0;
    x = g_corner ? 900.0f : 8.0f;
    g_api->draw_rect(g_mod, x - 4, y - 4, 360, 150, 0x000000B0u);
    snprintf(line, sizeof line, "IE Recomp debug overlay  %s %s  frame %llu", g_api->game_id, g_api->game_code,
             (unsigned long long)frame);
    g_api->draw_text(g_mod, x, y, 0x7CFC9AFFu, line);
    y += 16;
    snprintf(line, sizeof line, "overlays: main %d, bottom %d   started %u (last %d)",
             g_api->overlay_at(0x020FCD40u - g_shift), g_api->overlay_at(0x021662C0u - g_shift), g_overlays_started,
             g_last_overlay);
    g_api->draw_text(g_mod, x, y, 0xFFFFFFFFu, line);
    y += 16;
    if (g_ie1) {
        const uint32_t mgr = g_api->read32(0x020C4C2Cu - g_shift);
        uint32_t e = 0, slot;
        if (mgr >= 0x02000000u && mgr < 0x02400000u && g_api->read32(mgr + 0x18u)) {
            for (slot = 0; slot < 24 && !e; slot++) {  /* the leader: the party's first handle */
                if (g_api->read32(mgr + 0x30u + slot * 0xD4u + 0x5Cu) == g_api->read32(mgr + 0x18u)) e = mgr + 0x30u + slot * 0xD4u;
            }
        }
        if (e) {
            snprintf(line, sizeof line, "leader: x %d  y %d  z %d", (int)g_api->read32(e + 0x84u), (int)g_api->read32(e + 0x88u),
                     (int)g_api->read32(e + 0x8Cu));
            g_api->draw_text(g_mod, x, y, 0xFFE08AFFu, line);
        }
        y += 16;
    }
    snprintf(line, sizeof line, "files opened: %u", g_files_opened);
    g_api->draw_text(g_mod, x, y, 0xFFFFFFFFu, line);
    y += 16;
    for (i = 0; i < RECENT && g_files[i][0]; i++) {
        snprintf(line, sizeof line, "  %s%s", g_files[i], g_file_found[i] ? "" : "  (absent)");
        g_api->draw_text(g_mod, x, y, 0xB0D8FFFFu, line);
        y += 16;
    }
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    const char* code = api->game_code;
    if (api->api_version < 1 || api->struct_size < sizeof(IeModApi)) return 1;
    g_api = api;
    g_mod = mod;
    g_ie1 = code[0] == 'Y' && code[3] != 'J';
    g_shift = strcmp(code, "YEEP") == 0 ? 0x560u : strcmp(code, "YEEI") == 0 ? 0x200u : strcmp(code, "YEES") == 0 ? 0x120u : 0;
    if (code[0] != 'Y') g_shift = 0;  /* IE2: the areas are only shown as the overlay numbers there */
    if (api->hook(mod, "FS_OpenFileEx", IE_HOOK_POST, post_open, NULL) < 0) return 2;
    if (api->hook(mod, "FS_StartOverlay", IE_HOOK_PRE, pre_overlay, NULL) < 0) return 3;
    api->on_frame(mod, on_frame, NULL);
    api->log(mod, "ready");
    return 0;
}
