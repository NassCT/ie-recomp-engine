/* IE Recomp native mod API (docs/mods/NATIVE-MODS.md).
 *
 * A native mod is a mod folder (mods/<id>/, with its mod.ini for the launcher) that also has a
 * mod.json manifest and a shared library (.dll, .so, .dylib) built against this header only.
 * The game loads it when the mod is enabled (never online), then calls the library's
 *
 *     IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod);
 *
 * once, before the game starts. There the mod registers its hooks and callbacks through `api`;
 * it returns 0 on success (anything else turns the mod off). ie_mod_shutdown(), when exported,
 * is called at exit.
 *
 * Everything goes through the function table: the mod never links against the game, so one
 * build of a mod works with every build of the game that has the same IE_MOD_API_VERSION
 * (later versions only append members; check api->struct_size before using a new one).
 *
 * Plain C (C99), no allocation crosses the boundary, strings are UTF-8. MIT licence, like the
 * engine: copy this header into your mod's sources.
 */
#ifndef IE_MOD_API_H
#define IE_MOD_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IE_MOD_API_VERSION 1u
#define IE_MOD_INIT_SYMBOL "ie_mod_init"
#define IE_MOD_SHUTDOWN_SYMBOL "ie_mod_shutdown"

#if defined(_WIN32)
#define IE_MOD_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define IE_MOD_EXPORT __attribute__((visibility("default")))
#else
#define IE_MOD_EXPORT
#endif

/* The mod as the game knows it (opaque); every call that registers something takes it. */
typedef struct IeMod IeMod;
/* The ARM9 state of the running guest code (opaque); only valid inside a hook. */
typedef struct IeCpu IeCpu;

/* DS buttons, as bits of IeInput.buttons (set = held). */
enum {
    IE_BUTTON_A = 1u << 0,
    IE_BUTTON_B = 1u << 1,
    IE_BUTTON_SELECT = 1u << 2,
    IE_BUTTON_START = 1u << 3,
    IE_BUTTON_RIGHT = 1u << 4,
    IE_BUTTON_LEFT = 1u << 5,
    IE_BUTTON_UP = 1u << 6,
    IE_BUTTON_DOWN = 1u << 7,
    IE_BUTTON_R = 1u << 8,
    IE_BUTTON_L = 1u << 9,
    IE_BUTTON_X = 1u << 10,
    IE_BUTTON_Y = 1u << 11
};

/* Kinds of hook. */
enum {
    IE_HOOK_PRE = 0,     /* IeHookFn before the function; may skip it (IE_HOOK_SKIP) */
    IE_HOOK_POST = 1,    /* IeHookFn after it; r0 holds its result */
    IE_HOOK_REPLACE = 2  /* IeHookFn instead of it; api->call_original() runs the original */
};

/* What a pre hook returns. */
enum {
    IE_HOOK_CONTINUE = 0,
    IE_HOOK_SKIP = 1  /* the function (and the later pre hooks) do not run: set r0 yourself */
};

/* Errors (negative return values). */
enum {
    IE_OK = 0,
    IE_ERR_ARGUMENT = -1,    /* a null pointer, a bad kind or register */
    IE_ERR_NOT_FOUND = -2,   /* no recompiled function by that name or address */
    IE_ERR_UNDECLARED = -3,  /* the target is not in the "hooks" list of mod.json */
    IE_ERR_TOO_LATE = -4,    /* hooks are registered in ie_mod_init only */
    IE_ERR_TAKEN = -5,       /* another mod already replaces this function */
    IE_ERR_CONTEXT = -6      /* not callable here (e.g. call_guest outside a hook) */
};

/* One call of a hooked function. */
typedef struct IeHookCall {
    IeCpu* cpu;               /* registers: api->reg_get / api->reg_set */
    uint32_t address;         /* the function's guest address (bit 0 set for Thumb) */
    int32_t overlay;          /* its overlay, -1 for the main program */
    uint32_t args[4];         /* r0-r3 when the function was entered */
    uint32_t return_address;  /* lr when it was entered */
    void* internal;           /* the game's (call_original) */
} IeHookCall;

typedef int (*IeHookFn)(IeHookCall* call, void* user);  /* pre: IE_HOOK_*; post/replace: ignored */
typedef void (*IeFrameFn)(uint64_t frame, void* user);

/* The inputs the game is about to see this frame; an input callback may change them. */
typedef struct IeInput {
    uint16_t buttons;        /* IE_BUTTON_* held (after the player's mapping) */
    uint16_t pressed;        /* IE_BUTTON_* that went down since the last frame */
    int32_t touching;        /* the stylus is down */
    int32_t touch_x;         /* 0-255 on the bottom screen */
    int32_t touch_y;         /* 0-191 */
} IeInput;
typedef void (*IeInputFn)(IeInput* input, void* user);

/* The function table given to ie_mod_init. Members are only ever appended. */
typedef struct IeModApi {
    uint32_t struct_size;  /* sizeof(IeModApi) of the game: check it before using later members */
    uint32_t api_version;  /* IE_MOD_API_VERSION of the game */
    const char* engine_version;  /* "0.1.63" */
    const char* game_id;         /* engine config: "ie1", "ie1en", "ie2fr"... */
    const char* game_code;       /* cartridge: "YEEF", "BEEF"... */

    /* Log line in the session log, prefixed by the mod's id. */
    void (*log)(IeMod* mod, const char* text);

    /* Guest memory (main RAM, VRAM, I/O...). Unmapped reads give 0. */
    uint8_t (*read8)(uint32_t address);
    uint16_t (*read16)(uint32_t address);
    uint32_t (*read32)(uint32_t address);
    void (*write8)(uint32_t address, uint8_t value);
    void (*write16)(uint32_t address, uint16_t value);
    void (*write32)(uint32_t address, uint32_t value);
    void (*read_block)(void* dst, uint32_t address, uint32_t size);
    void (*write_block)(uint32_t address, const void* src, uint32_t size);

    /* Registers of the CPU of a hook call: 0-15 (13 sp, 14 lr, 15 pc). */
    uint32_t (*reg_get)(IeCpu* cpu, int reg);
    void (*reg_set)(IeCpu* cpu, int reg, uint32_t value);

    /* Finds a recompiled function: by name ("Bag_SetPlace", names.tsv), by address
     * ("0x0209b438"), or by address in an overlay ("ov000:0x021058ec"). Returns its address
     * (bit 0 set for Thumb) or 0, and its overlay (-1 for the main program) in *overlay. */
    uint32_t (*find_function)(const char* target, int32_t* overlay);

    /* Hooks the function `target` (same forms as find_function; it must be listed in the
     * "hooks" of mod.json). Only during ie_mod_init. Returns a hook id >= 0 or IE_ERR_*. */
    int32_t (*hook)(IeMod* mod, const char* target, int32_t kind, IeHookFn fn, void* user);
    /* Turns a hook on or off later (e.g. from an option); hooks start on. */
    void (*hook_enable)(IeMod* mod, int32_t hook_id, int32_t on);
    /* Inside a replace hook: runs the replaced function as the game would (next mod's
     * replacement, else the original). */
    void (*call_original)(IeHookCall* call);
    /* Inside a hook: calls a guest function with up to 4 arguments, keeps every register
     * but r0, and returns its r0. IE_ERR_CONTEXT-like 0 when cpu is null. */
    uint32_t (*call_guest)(IeCpu* cpu, uint32_t address, const uint32_t* args, int32_t count);

    /* Once a frame (60 times a second), after the frame is shown. */
    void (*on_frame)(IeMod* mod, IeFrameFn fn, void* user);
    /* Once a frame, before the game reads the buttons and the touch screen. */
    void (*on_input)(IeMod* mod, IeInputFn fn, void* user);

    /* Overlay drawn over the game for the current frame (call it from on_frame), in pixels of
     * the window from its top left corner; colour 0xRRGGBBAA. Not drawn without a window. */
    void (*draw_text)(IeMod* mod, float x, float y, uint32_t rgba, const char* text);
    void (*draw_rect)(IeMod* mod, float x, float y, float w, float h, uint32_t rgba);

    /* The player's choice for an option of the mod's settings.json (shown on the Mods page
     * of the launcher and of the pause menu), or `fallback` when there is none. The returned
     * string stays valid until the next call. */
    const char* (*setting)(IeMod* mod, const char* option_id, const char* fallback);

    /* Frames since the game started. */
    uint64_t (*frame)(void);
    /* The overlay loaded at a guest address (-1: none). */
    int32_t (*overlay_at)(uint32_t address);

    /* The game's files (NitroFS), by path: "data_iz/logic/fr/team.pkb", any case, the same paths
     * as files/ in a data mod. Check struct_size before using these (added after version 1.0).
     * Size of the file as the game will read it (the data mods and the native mods loaded before
     * included), or -1 when the game has no such file. */
    int64_t (*file_size)(const char* path);
    /* Copies the file as the game will read it into dst (at most `capacity` bytes) and returns
     * its size (-1: no such file); dst may be null to get the size only. */
    int64_t (*file_read)(const char* path, void* dst, uint32_t capacity);
    /* Gives the file new contents (copied; any size up to 256 MiB). Only in ie_mod_init; a later
     * mod replacing the same file wins. IE_OK or IE_ERR_*. */
    int32_t (*file_replace)(IeMod* mod, const char* path, const void* data, uint32_t size);
} IeModApi;

typedef int (*IeModInitFn)(const IeModApi* api, IeMod* mod);
typedef void (*IeModShutdownFn)(void);

#ifdef __cplusplus
}
#endif

#endif /* IE_MOD_API_H */
