/* Gains ×2 (rewards ×2): more experience, prestige points and friendship points after a match.
 * Example native mod (docs/mods/NATIVE-MODS.md), MIT. Both options are off until the player
 * turns them on (×2 or ×3).
 *
 * After a match, Inazuma Eleven shows its bonus screen (overlay 59, "clbonus"):
 *  - the experience bar fills step by step; each step goes through the routine that adds
 *    experience to a player (main program, 0x02082150: r0 the team, r1 the player's id, r2 the
 *    experience). It is only called from there, so a pre hook that scales r2 scales the
 *    experience of the matches;
 *  - then the screen object's state machine (two classes of the overlay, 0x021675e4 and
 *    0x02169368, r0 the screen, r1 the new state) adds the prestige points and the friendship
 *    points it holds (+0x60/+0x64, or +0x4C/+0x50 for the second class) to the save when it
 *    enters state 7. A pre hook scales those two fields just before, once per screen.
 * The game still clamps the totals (999 999 points, level 99).
 *
 * Inazuma Eleven 2 has the same bonus screen (overlay 64): the same experience routine (main
 * 0x02083d7c) and the same two state machines (0x0216a574 and 0x0216c33c, the same offsets), found
 * by comparing the two games' code; its other cartridges load the overlay lower (BEEP/BEBP 0x620,
 * BEEI/BEBI 0x3C0, BEES/BEBS 0x1E0, tools/port_addresses.py).
 */
#include <stdio.h>
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;
static uint32_t g_scaled_screen;  /* the bonus screen whose points were scaled */
static uint64_t g_xp_calls;

/* Inazuma Eleven 2's cartridges start with B (BEEF, BEBF...), IE1's with Y. */
static int ie2(void) { return g_api->game_code[0] == 'B'; }

/* Shift of the cartridge's data and overlays from the French one (IE1: docs/online/IE1-HOOKS.md;
 * IE2: Feu and Glace alike). */
static uint32_t shift(void) {
    const char* code = g_api->game_code;
    if (ie2()) {
        if (code[3] == 'P') return 0x620u;
        if (code[3] == 'I') return 0x3C0u;
        if (code[3] == 'S') return 0x1E0u;
        return 0;
    }
    if (strcmp(code, "YEEP") == 0) return 0x560u;
    if (strcmp(code, "YEEI") == 0) return 0x200u;
    if (strcmp(code, "YEES") == 0) return 0x120u;
    return 0;
}

/* "off" (1), "x2", "x3". */
static uint32_t factor(const char* option) {
    const char* v = g_api->setting(g_mod, option, "off");
    if (strcmp(v, "x2") == 0) return 2;
    if (strcmp(v, "x3") == 0) return 3;
    return 1;
}

static int pre_experience(IeHookCall* call, void* user) {
    const uint32_t f = factor("experience");
    const int32_t xp = (int32_t)call->args[2];
    (void)user;
    if (f > 1 && xp > 0) {
        g_api->reg_set(call->cpu, 2, (uint32_t)(xp * (int32_t)f));
        if (g_xp_calls++ < 3) {
            char line[96];
            snprintf(line, sizeof line, "experience of player %u: %d -> %d", (unsigned)call->args[1], (int)xp, (int)(xp * (int32_t)f));
            g_api->log(g_mod, line);
        }
    }
    return IE_HOOK_CONTINUE;
}

static void scale(uint32_t address, uint32_t f, const char* what) {
    const int32_t v = (int32_t)g_api->read32(address);
    char line[96];
    if (v <= 0) return;
    g_api->write32(address, (uint32_t)(v * (int32_t)f));
    snprintf(line, sizeof line, "%s: %d -> %d", what, (int)v, (int)(v * (int32_t)f));
    g_api->log(g_mod, line);
}

/* user: the offset of the prestige points in the screen object (friendship right after). */
static int pre_bonus_state(IeHookCall* call, void* user) {
    const uint32_t screen = call->args[0];
    const uint32_t offset = (uint32_t)(size_t)user;
    const uint32_t f = factor("points");
    if (call->args[1] != 7 || g_api->read32(screen + 8) == 7 || f == 1 || screen == g_scaled_screen) return IE_HOOK_CONTINUE;
    g_scaled_screen = screen;
    scale(screen + offset, f, "prestige points");
    scale(screen + offset + 4, f, "friendship points");
    return IE_HOOK_CONTINUE;
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    char target[40];
    if (api->api_version < 1 || api->struct_size < offsetof(IeModApi, file_size)) return 1;
    g_api = api;
    g_mod = mod;
    if (api->hook(mod, ie2() ? "0x02083d7c" : "0x02082150", IE_HOOK_PRE, pre_experience, NULL) < 0) return 2;
    snprintf(target, sizeof target, "%s:0x%08x", ie2() ? "ov064" : "ov059", (unsigned)((ie2() ? 0x0216A574u : 0x021675E4u) - shift()));
    if (api->hook(mod, target, IE_HOOK_PRE, pre_bonus_state, (void*)(size_t)0x60) < 0) return 3;
    snprintf(target, sizeof target, "%s:0x%08x", ie2() ? "ov064" : "ov059", (unsigned)((ie2() ? 0x0216C33Cu : 0x02169368u) - shift()));
    if (api->hook(mod, target, IE_HOOK_PRE, pre_bonus_state, (void*)(size_t)0x4C) < 0) return 4;
    api->log(mod, "ready: experience and points of the match bonus screen scaled (options, off by default)");
    return 0;
}
