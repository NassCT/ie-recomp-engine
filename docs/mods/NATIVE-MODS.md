# Native mods (code mods)

*[Version française](NATIVE-MODS.fr.md)*

Data mods ([`MODS.md`](../modding/MODS.md)) replace the game's files, textures, music and text. **Native mods**
change its **code**: a mod ships a small shared library (`.dll`, `.so`, `.dylib`) that the game loads, and that
library can wrap or replace any recompiled function of the game, read and write its memory, call its functions,
change the buttons and the touch screen the game sees, draw over the picture and add options to the Mods page.
Because the whole game is recompiled to C++, every one of its functions is a real function on the PC: a mod hooks
it directly, without patching machine code.

The idea follows the mod system of the N64 recompilations (Zelda64Recomp, N64Recomp): hooks before, after or
instead of a function, an API exported by the runtime, a manifest per mod. The code here is our own.

| | Data mod | Native mod |
|---|---|---|
| What it is | files in a folder or a `.zip` | a folder with `mod.json` and a library built against `ie_mod_api.h` |
| Changes | NitroFS files, overlay data, HD textures, music | any function of the game, inputs, overlays on screen, plus everything a data mod does |
| Online | allowed | **refused** (fair play): not loaded while an online session is on |
| Savestates | own slots per set of mods | the same, and a new build of the library gives new slots |
| Platforms | all | Windows, Linux, macOS (Android: not yet) |

## How it works

```
ntr-recomp ─► fn_main_0209b438(Cpu& c) {            every routine of the game
                  NTR_HOOK_GATE(4324u, body_...);    one byte test: is this routine hooked?
                  body_fn_main_0209b438(c);          no: its own code, as before
              }
                         │ yes
                         ▼
              mod_hook_dispatch ─► pre hooks ─► replacement (or the original) ─► post hooks
```

- **Gate.** `ntr-recomp` gives every routine a slot and writes a gate at its entry (`NTR_HOOK_GATE`,
  `runtime/include/ntr/guest.h`). The gate reads one byte of `g_mod_hook_flags`; it is non-zero only while a mod
  hooks that routine. Without native mods, a call costs one load and one well-predicted branch. Direct calls,
  indirect calls (function pointers) and overlays all go through it. A build with `NTR_NO_MOD_HOOKS` removes it.
- **Registry.** `registry.cpp` (generated) gives each routine its slot and, when it has one, its name
  (`config/<game>/names.tsv`, the SDK names). `runtime/src/mod_hooks.cpp` resolves `"Bag_SetPlace"`,
  `"0x0209b438"`, `"func_0209b438"` or `"ov066:0x02167230"` (overlays share addresses, so an overlay function is
  named with its overlay) and keeps the hooks.
- **Loader.** `runtime/src/mods_native.cpp`: for each **enabled** mod (the launcher's Mods page, `[mods] enabled`)
  with a valid `mod.json`, loads the library, checks its dependencies and calls `ie_mod_init` once, before the
  game starts. Hooks are only registered there; after that the tables are read-only (guest code may switch
  fibers in the middle of a hooked call, so nothing may move under it).
- **Fair play.** While an online session is on, native mods are not loaded at all (`[mods] native mods are off
  online`), nor with the online start's test (`NTR_ONLINE_BOOT_TEST=1`). Input order in a frame: the player,
  then the online start's autopilot and online filter, then the native mods' input callbacks (Solo only).
  The online automatic save calls the game's save routine from the `Task_RunAll` frame hook: it goes
  through the hook gates like any guest call, with no hook installed online.

## A mod's folder

```
mods/
  my-mod/
    mod.ini          name, version, description, game = YEEF, YEEP...  (what the launcher lists)
    mod.json         the native part (below)
    settings.json    options shown on the Mods page of the launcher and of the pause menu (optional)
    native/
      my_mod.dll / .so / .dylib
    src/             the sources (optional; ignored by the game)
```

A native mod must be a **folder** (a library is never loaded from inside a `.zip`). It may also carry the files
of a data mod (`files/`, `hd/`, `music/`...). Like every mod, it is installed **disabled**.

### `mod.json`

```json
{
  "id": "my-mod",
  "version": "1.0.0",
  "api_version": 1,
  "games": ["YEEF", "YEEP", "YEEI", "YEES"],
  "library": {
    "windows": "native/my_mod.dll",
    "linux": "native/my_mod.so",
    "macos": "native/my_mod.dylib"
  },
  "hooks": {
    "*": ["FieldMenu_OnTouch"],
    "YEEF": ["ov066:0x02167230"],
    "YEEP": ["ov066:0x02166cd0"]
  },
  "dependencies": [{"id": "other-mod", "version": "1.2"}]
}
```

| Key | |
|---|---|
| `id` | 1-64 letters, digits, `-`, `_`, `.`; used by dependencies and in the log |
| `version` | shown in the log, compared by dependencies (`1.10` > `1.9`) |
| `api_version` | the `IE_MOD_API_VERSION` the mod was built with; a mod made for a newer game is refused |
| `games` | cartridge codes; empty or missing: any |
| `library` | the library of each platform, a path inside the folder |
| `hooks` | every function the library may hook: a list, or lists by cartridge (`"*"` for all). A hook on anything else is refused (`IE_ERR_UNDECLARED`), so the launcher and the player can see what a mod touches. A name that does not exist in this game turns the mod off |
| `dependencies` | native mods that must be enabled and loaded **before** this one (with a minimum version) |

## The API (`runtime/include/ntr/ie_mod_api.h`)

Plain C (C99), one header, MIT: copy it into your mod. The mod never links against the game; everything goes
through the function table passed to `ie_mod_init`. Later versions only append members (check `struct_size`).
This one logs every file the game opens (its `mod.json` lists `"hooks": ["FS_OpenFileEx"]`):

```c
#include "ie_mod_api.h"

static const IeModApi* api;
static IeMod* self;

/* FS_OpenFileEx(FSFile* file, const char* path, u32 mode): r1 is the path */
static int before_open(IeHookCall* call, void* user) {
    char path[64];
    uint32_t i;
    for (i = 0; i + 1 < sizeof path && (path[i] = (char)api->read8(call->args[1] + i)); i++) {}
    path[i] = 0;
    api->log(self, path);
    return IE_HOOK_CONTINUE;  /* or IE_HOOK_SKIP: the function does not run (set r0 yourself) */
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* a, IeMod* mod) {
    api = a;
    self = mod;
    if (api->hook(mod, "FS_OpenFileEx", IE_HOOK_PRE, before_open, NULL) < 0) return 1;
    return 0;  /* anything else turns the mod off */
}
```

| Function | |
|---|---|
| `log(mod, text)` | a line in the session log, `[mod <id>] text` |
| `read8/16/32`, `write8/16/32`, `read_block`, `write_block` | guest memory |
| `reg_get(cpu, n)`, `reg_set(cpu, n, v)` | registers of a hooked call (0-15) |
| `find_function(target, &overlay)` | address of a function by name or address |
| `hook(mod, target, kind, fn, user)` | `IE_HOOK_PRE` (may return `IE_HOOK_SKIP`), `IE_HOOK_POST` (r0 holds the result; `call->args` keeps the arguments as they came), `IE_HOOK_REPLACE` (instead of the function; `call_original(call)` runs it). Several replacements chain in load order. Only in `ie_mod_init` |
| `hook_enable(mod, id, on)` | turns a hook off and on later (an option); with every hook of a function off, its gate closes again |
| `call_original(call)` | in a replacement: the next replacement, else the original |
| `call_guest(cpu, address, args, count)` | in a hook: calls a game function (up to 4 arguments), keeps every register but r0 and returns r0 |
| `on_frame(mod, fn, user)` | once a frame (60/s), also without a window |
| `on_input(mod, fn, user)` | once a frame, before the game reads them: the DS buttons held and just pressed, the touch point; change them to remap buttons or to touch the screen |
| `draw_text`, `draw_rect` | an overlay over the game for this frame (window pixels, `0xRRGGBBAA`) |
| `setting(mod, option, fallback)` | the player's choice for an option of `settings.json` |
| `frame()`, `overlay_at(address)` | the frame number; the overlay loaded at an address (-1: none) |
| `file_size(path)`, `file_read(path, dst, capacity)` | a game file (`data_iz/...`, any case) as the game will read it, data mods and earlier native mods included (-1: no such file); check `struct_size` first |
| `file_replace(mod, path, data, size)` | new contents for a game file (copied, any size up to 256 MiB), in `ie_mod_init` only; through the game's file layer (`runtime/src/game_files.h`), like the files of a data mod |

Hooks run on the game's thread, inside its code: keep them short, and do not keep `IeHookCall` or `IeCpu`
pointers after the hook returns.

## The sample mods (`tools/tests/native_mods/samples`)

Code to read and what the tests run. They are in no kit and are not offered to players.

```sh
cmake -S tools/tests/native_mods/samples -B build/native-mods && cmake --build build/native-mods
# -> build/native-mods/mods/<mod>/ : copy them into the game's mods/ folder, enable them in the launcher
```

| Mod | Game | What it shows |
|---|---|---|
| **Marche rapide** (`marche-rapide`) | IE1 (EU) | `on_frame` and memory: the leader's step is scaled (×1.25, ×1.5, ×2) while no event script runs; walls still stop the walk |
| **Debug overlay** (`debug-overlay`) | IE1, IE2 | a **post hook on `FS_OpenFileEx`** (the last files opened, read from the arguments) and a pre hook on `FS_StartOverlay`, the overlays in place, the leader's position, drawn with `draw_text` |
| **Texte instantané** (`texte-instantane`) | IE1, IE2 (EU) | A **replacement hook** (`IE_HOOK_REPLACE`) on the dialogue's letter printer (IE1 `0x02057e80`, IE2 `0x020583a8`): it runs the original again and again (`call_original`, the arguments set back with `reg_set`) until the window's flags say the page is full, so each page appears at once. The game still writes every letter; a pause written in the text is kept. An option turns it off (`hook_enable`) |
| **Gains ×2** (`gains-x2`) | IE1, IE2 (EU) | Two options, **off by default** (×2, ×3): the **experience** of the match bonus screen (IE1 `ov059`, IE2 `ov064`) through a pre hook on the routine that adds experience to a player (IE1 `0x02082150`, IE2 `0x02083d7c`; `r2` scaled with `reg_set`), and the **prestige and friendship points** of that screen through pre hooks on its state machine (scaled in the screen object with `write32` just before the game adds them to the save). The game still clamps the totals |

Playing with the buttons (the name keyboard, the bag, « Sortez votre stylet ! », the matches) and the instant text
are part of the engine now, for every player: [`BUTTON-PLAY.md`](../features/BUTTON-PLAY.md). Texte instantané stays
here as an example of a replacement hook.

Checked on the French IE1 (`YEEF`, `tools/tests/test_native_mods.py`): Marche rapide and Debug overlay load with
their 2 hooks on a new game played to the field with the buttons; the leader walks 1.5 and 2 times as far in the same
frames (measured: 12056 → 18234 → 24112 units over 40 frames).

- **Texte instantané**: the first dialogue of the field shows its whole first page (three lines, 89 letters) 6 frames
  after A, against none without the mod (it writes a letter every 2 frames). On IE2 (`BEEF`), the first page of a
  dialogue (63 letters) shows whole on the first frame it shows letters.
- **Gains ×2**: a test helper (`tools/tests/native_mods/xp_caller.c`) calls the experience routine from a hook as
  the bonus screen does: 100 points give the team's first player 200 with `experience = x2`, 100 with the options
  off (IE1 and IE2). On a **whole match** (a local test save before a friendly match, `IE1_MATCH_SAVE`; skipped
  without one), played with the buttons to the « Victoire! » and the bonus screen, with the halves shortened by a
  test helper (`tools/tests/native_mods/short_halves.c`: the rules' first half, 1 800, set to 60 through
  `file_replace`) and the score forced to 3-0 (`NTR_POKE`, in the test only): with `points = x2` the bonus screen's
  191 prestige and 31 friendship points become 382 and 62, and the save's totals grow by exactly that.

The IE2 addresses were found by comparing the code of the two games (the same Level-5 engine: functions matched by
their instructions, calls and relocations masked), then checked in the game; the other IE2 cartridges' by
`tools/port_addresses.py` (every one at a constant shift: English 0x620, Italian 0x3C0, Spanish 0x1E0, Feu and Glace
alike). IE2's message window counts its letters at `+0x1E81` (IE1 `+0x1E85`).

## Write your own

1. Copy an example folder, change `mod.json` (`id`, `games`, `library`, `hooks`) and `mod.ini`.
2. Find the functions: `config/<game>/names.tsv` (names), `build/recomp-<game>/manifest.tsv` (every routine and its
   overlay), `docs/OVERLAYS-IE1.md`, `docs/online/IE1-HOOKS.md`, and `NTR_TRACE` builds
   ([`DEVELOPMENT.md`](../development/DEVELOPMENT.md)).
3. Build the library (any C or C++ compiler; on Windows MinGW-w64 or clang), put it in `native/`.
4. Enable the mod; the session log (`logs/sessions/`) shows `[mods] … native mod … loaded`, each hook, and your
   `log()` lines. `ie1 --check-mods` (what the launcher runs) reports a bad `mod.json`.

## Limits and next steps

- Android does not load native mods yet (code must be signed into the app there).
- A hook is on a routine's **entry**; patching the middle of a function means replacing the whole function.
- A native mod is code running with the game's rights: install only mods whose source you trust (the examples ship
  theirs). The launcher's Mods page (launcher `dev`, not released yet) marks a native mod with a **« code » badge**, lists
  the **functions it hooks** and its dependencies (read from `mod.json`), refuses one that cannot run on this PC
  (a `.zip`, no library for this system, a newer mod API than the kit, a kit without native mods) and **asks for
  trust** the first time a build of a native mod is turned on (a new build of the library asks again).
- Addresses: the example mods name most functions by address. They are measured on the French cartridges (IE1
  `YEEF`, IE2 `BEEF`); the main program is the same on the European cartridges of a game and the overlays and data
  only move by a constant (`docs/online/IE1-HOOKS.md`, `tools/port_addresses.py`), which the mods apply, but only
  `YEEF` and `BEEF` are checked by the tests.
