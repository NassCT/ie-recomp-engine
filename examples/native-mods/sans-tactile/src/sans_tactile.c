/* Sans tactile (no touch): plays the touch-screen-only actions of Inazuma Eleven (European
 * cartridges) with the buttons. Example native mod (docs/mods/NATIVE-MODS.md), MIT.
 *
 *  - Name keyboard (new game, overlay 40): the D-pad moves the game's own cursor, but only a
 *    touch types a key. A touches the key under the cursor (key index at +0x68 of the
 *    keyboard screen object, 12 keys a row; positions measured on the French cartridge).
 *  - Field: Select touches the bag icon (the field menu), wherever the player moved it. The
 *    mod learns where the icon is from a hook on the field menu's touch handler
 *    (FieldMenu_OnTouch, r0 = the menu, icon x/y at +0x104/+0x106).
 *  - "Sortez votre stylet !" before a match (overlay 66): A touches the middle. The screen is
 *    seen by hooks on its methods (the class's method table, per cartridge).
 *
 * The buttons it uses are taken from the game on those screens only, so nothing else changes.
 */
#include <stdio.h>
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;
static IeMod* g_mod;

/* Field menu: the menu object, and the frame its touch handler last ran (every field frame). */
static uint32_t g_field_menu;
static uint64_t g_field_seen;
/* The stylus screen's methods ran on this frame. */
static uint64_t g_stylus_seen;

/* A touch the mod plays: frames left, and where. */
static int g_tap_frames;
static int g_tap_x, g_tap_y;

/* IE1 (docs/OVERLAYS-IE1.md), French addresses, moved like the rest on the other cartridges:
 * the scene manager (+0x80: the bottom screen's object, word 0 its class), the bottom-screen
 * overlay area, the name keyboard (overlay 40) and its class. */
#define SCENES 0x02197960u
#define BOTTOM_AREA 0x021662C0u
#define OV_KEYBOARD 40
#define KEYBOARD_CLASS 0x02169B44u
#define KEYBOARD_INDEX 0x68u

/* Shift of the cartridge's data and overlays from the French one (docs/online/IE1-HOOKS.md). */
static uint32_t shift(void) {
    const char* code = g_api->game_code;
    if (strcmp(code, "YEEP") == 0) return 0x560u;
    if (strcmp(code, "YEEI") == 0) return 0x200u;
    if (strcmp(code, "YEES") == 0) return 0x120u;
    return 0;
}

static int pre_field_menu(IeHookCall* call, void* user) {
    (void)user;
    g_field_menu = g_api->reg_get(call->cpu, 0);
    g_field_seen = g_api->frame();
    return IE_HOOK_CONTINUE;
}

static int pre_stylus(IeHookCall* call, void* user) {
    (void)call;
    (void)user;
    g_stylus_seen = g_api->frame();
    return IE_HOOK_CONTINUE;
}

static void tap(int x, int y) {
    g_tap_frames = 4;
    g_tap_x = x;
    g_tap_y = y;
}

/* Where key `i` of the name keyboard is on the bottom screen. */
static int key_position(uint32_t i, int* x, int* y) {
    if (i < 12) *x = 42 + 16 * (int)i, *y = 71;
    else if (i < 24) *x = 50 + 16 * (int)(i - 12), *y = 87;
    else if (i == 24) *x = 38, *y = 103;  /* caps lock */
    else if (i < 36) *x = 58 + 16 * (int)(i - 25), *y = 103;
    else if (i == 36) *x = 42, *y = 119;  /* shift */
    else if (i < 46) *x = 66 + 16 * (int)(i - 37), *y = 119;
    else if (i == 46) *x = 222, *y = 119;  /* erase */
    else if (i == 47) *x = 54, *y = 135;   /* accents */
    else if (i == 48) *x = 142, *y = 135;  /* space */
    else if (i == 49) *x = 222, *y = 135;
    else return 0;
    return 1;
}

/* The name keyboard's screen object when it is the bottom screen, else 0. */
static uint32_t keyboard(void) {
    uint32_t screen;
    if (g_api->overlay_at(BOTTOM_AREA - shift()) != OV_KEYBOARD) return 0;
    screen = g_api->read32(SCENES - shift() + 0x80u);
    if (screen < 0x02000000u || screen >= 0x02400000u) return 0;
    return g_api->read32(screen) == KEYBOARD_CLASS - shift() ? screen : 0;
}

static int enabled(const char* option) { return strcmp(g_api->setting(g_mod, option, "on"), "on") == 0; }

static void on_input(IeInput* in, void* user) {
    (void)user;
    const uint64_t now = g_api->frame();
    const int field = g_field_menu && now - g_field_seen <= 2;
    const int stylus = now - g_stylus_seen <= 2;
    const uint32_t keys = keyboard();
    char line[128];
    int x, y;

    if (g_tap_frames == 0 && !in->touching) {
        if (keys && (in->pressed & IE_BUTTON_A) && enabled("keyboard")) {
            const uint32_t index = g_api->read32(keys + KEYBOARD_INDEX);
            if (key_position(index, &x, &y)) {
                tap(x, y);
                snprintf(line, sizeof line, "A: touch key %u of the keyboard at %d,%d", (unsigned)index, x, y);
                g_api->log(g_mod, line);
            }
        } else if (stylus && (in->pressed & IE_BUTTON_A) && enabled("stylus")) {
            tap(128, 96);
            g_api->log(g_mod, "A: touch the stylus screen");
        } else if (field && (in->pressed & IE_BUTTON_SELECT) && enabled("bag")) {
            x = (int16_t)g_api->read16(g_field_menu + 0x104u);
            y = (int16_t)g_api->read16(g_field_menu + 0x106u);
            tap(x + 16, y + 16);  /* the icon is 32x32 */
            snprintf(line, sizeof line, "Select: touch the bag icon at %d,%d", x + 16, y + 16);
            g_api->log(g_mod, line);
        }
    }
    if (g_tap_frames > 0) {
        g_tap_frames--;
        in->touching = 1;
        in->touch_x = g_tap_x;
        in->touch_y = g_tap_y;
        /* the buttons that made the touch are not the game's */
        in->buttons &= (uint16_t)~(IE_BUTTON_A | IE_BUTTON_SELECT);
    }
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    static const uint32_t kStylusMethods[] = {0x02167230u, 0x021670F0u, 0x02168ADCu, 0x02168C94u, 0x02168ED8u, 0x02168F48u};
    char target[40];
    size_t i;
    if (api->api_version < 1 || api->struct_size < sizeof(IeModApi)) return 1;
    g_api = api;
    g_mod = mod;
    if (api->hook(mod, "FieldMenu_OnTouch", IE_HOOK_PRE, pre_field_menu, NULL) < 0) return 2;
    for (i = 0; i < sizeof kStylusMethods / sizeof kStylusMethods[0]; i++) {
        snprintf(target, sizeof target, "ov066:0x%08x", (unsigned)(kStylusMethods[i] - shift()));
        if (api->hook(mod, target, IE_HOOK_PRE, pre_stylus, NULL) < 0) return 3;
    }
    api->on_input(mod, on_input, NULL);
    api->log(mod, "ready: A types on the name keyboard and touches the stylus screen, Select opens the bag");
    return 0;
}
