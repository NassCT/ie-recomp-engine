/* Texte instantané (instant text): a dialogue's page appears at once instead of letter by letter.
 * Example native mod (docs/mods/NATIVE-MODS.md), MIT.
 *
 * Inazuma Eleven's message window (one object in the main program's data, French cartridge
 * 0x020DCA30) is updated once a frame by its own routine (0x02057630), which calls the letter
 * printer (0x02057e80: the window, its page at +0x21C, a flag) while the window's flags (+0x10)
 * say "printing" (bit 0x2) and not "closed" (0x50). The printer shows one letter after a short
 * wait (letters shown at +0x1E85) and sets bit 0x4 once the page is full. A replacement hook on
 * the printer runs it again and again, within the same frame, until that bit is set: the game
 * itself writes every letter, only the waits are gone. The routine is in the main program, at the
 * same address on the four European cartridges (YEEF, YEEP, YEEI, YEES; measured on YEEF).
 *
 * Inazuma Eleven 2 has the same message window: its printer is the same code (0x020583a8, found by
 * comparing the two games' code) with the same flags, at the same address on its eight cartridges
 * (Feu and Glace in French, English, Italian and Spanish: BEEF, BEBF, ...); its count of letters
 * shown is 4 bytes earlier (+0x1E81, measured on BEEF).
 */
#include <stdio.h>
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;
static int32_t g_hook = -1;
static uint64_t g_pages;    /* pages filled at once */
static uint64_t g_letters;  /* printer calls the waits saved */
static uint32_t g_window;   /* the first window printed (logged once, for the tests) */
static uint32_t g_shown = 0x1E85u;  /* the count of letters shown, in the window (IE2: 0x1E81) */
#define SHOWN g_shown

#define FLAGS 0x10u
#define PRINTING 0x2u
#define PAGE_FULL 0x4u
#define STOPPED 0x50u
/* A page has at most a few hundred letters; the loop never runs away. A pause written in the
 * text (the letter count stays put) is kept: the loop stops and the game's own wait goes on. */
#define MAX_STEPS 1024
#define IDLE_STEPS 8

static int printing(uint32_t window) {
    const uint32_t flags = g_api->read32(window + FLAGS);
    return (flags & PRINTING) && !(flags & (PAGE_FULL | STOPPED));
}

static int replace_printer(IeHookCall* call, void* user) {
    const uint32_t window = call->args[0];
    int steps = 0, idle = 0;
    uint8_t shown;
    (void)user;
    g_api->call_original(call);
    if (!g_window) {
        char line[64];
        g_window = window;
        snprintf(line, sizeof line, "message window at 0x%08x", (unsigned)window);
        g_api->log(g_mod, line);
    }
    shown = g_api->read8(window + SHOWN);
    while (steps < MAX_STEPS && idle < IDLE_STEPS && printing(window)) {
        int r;
        uint8_t now;
        for (r = 0; r < 4; r++) g_api->reg_set(call->cpu, r, call->args[r]);
        g_api->call_original(call);
        steps++;
        now = g_api->read8(window + SHOWN);
        idle = now == shown ? idle + 1 : 0;
        shown = now;
    }
    steps -= idle;
    if (steps > 1) {
        g_pages++;
        g_letters += (uint64_t)steps;
        if (g_pages <= 3 || g_pages % 50 == 0) {
            char line[96];
            snprintf(line, sizeof line, "page %llu shown at once (%d steps)", (unsigned long long)g_pages, steps);
            g_api->log(g_mod, line);
        }
    }
    return 0;
}

static void on_frame(uint64_t frame, void* user) {
    static int last = -1;
    const int on = strcmp(g_api->setting(g_mod, "instant", "on"), "on") == 0;
    (void)frame;
    (void)user;
    if (on != last) {
        g_api->hook_enable(g_mod, g_hook, on);
        last = on;
    }
}

/* The letter printer: Inazuma Eleven 2's cartridges start with B (BEEF, BEBF...), IE1's with Y. */
static const char* printer(void) { return g_api->game_code[0] == 'B' ? "0x020583a8" : "0x02057e80"; }

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    if (api->api_version < 1 || api->struct_size < offsetof(IeModApi, file_size)) return 1;
    g_api = api;
    g_mod = mod;
    if (api->game_code[0] == 'B') g_shown = 0x1E81u;
    g_hook = api->hook(mod, printer(), IE_HOOK_REPLACE, replace_printer, NULL);
    if (g_hook < 0) return 2;
    api->on_frame(mod, on_frame, NULL);
    api->log(mod, "ready: dialogue pages appear at once");
    return 0;
}
