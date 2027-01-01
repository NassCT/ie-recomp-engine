# Development

Details for whoever builds, tests or analyzes the game (Inazuma Eleven 2, `config/ie2fr`). The summary is in the
[README](../../README.md); the mod format, in [`MODS.md`](../modding/MODS.md); IE2's text and data, in
[`IE2-TEXT.md`](../modding/IE2-TEXT.md) and [`IE2-DATA.md`](../modding/IE2-DATA.md); the notes of the IE2 port, in
[`docs/ie2/`](../ie2/README.md). Running the match bot on your own PC (Fedora, Ubuntu, WSL): [`BOT.md`](BOT.md).

Requirements: Python 3.12+, CMake 3.28+, Ninja, a C++20 compiler (GCC or Clang on Linux/macOS; on Windows, Clang from
**LLVM-MinGW** with Ninja for native builds, or MinGW-w64 when cross-compiling from Linux) and SDL3.
**MSVC is not supported for the runtime or the game** (`runtime/src/fiber.cpp` uses GNU/Clang inline assembly,
`CMakeLists.txt` enables `-fno-stack-protector` for GCC/Clang, and `tools/build.py` configures Windows hosts with
`-G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_EXE_LINKER_FLAGS=-static`); only the standalone
`recompiler/` subproject (`cmake -S recompiler`) also compiles with MSVC, as exercised by the Windows job in
`.github/workflows/tests.yml`.

```sh
# identifies the dump by SHA-1, extracts it to build/extract-ie2fr/<variant>/,
# writes config/ie2fr/layout/<variant>.json and the game data package build/ie2fr.pak
python3 tools/extract.py "path/to/your/dump.nds"

# compares a modified dump with the retail one (code x data)
python3 tools/compare_dumps.py retail.nds other.nds --json build/diff.json

# fast static checks (no ROM needed; all run in CI)
python3 tools/gen_known_dumps.py --check
python3 tools/shaders.py --check
python3 tools/ui_lang.py check
python3 tools/release_notes.py --check

# tests (synthetic data, no ROM needed — includes test_recomp_diff.py, test_recomp_semantics.py,
# test_recomp_switch.py and test_ci_and_docs.py)
python3 -m unittest discover -s tools/tests -t tools

# ASan/UBSan C++ safety suites (Linux; NTR_REQUIRE_ASAN=1 fails instead of skipping if ASan is absent)
NTR_REQUIRE_ASAN=1 PYTHONPATH=tools python3 -m unittest \
  tests.test_runtime_safety tests.test_shutdown_signals tests.test_cpp_units tests.test_vram_cache -v

# all tests, the ones that play IE2 included (needs tools/build.py; ~15 min);
# fails if a game test was skipped. -k <text> picks tests, --quick leaves the game ones out
python3 tools/test_game.py
```

Dumps not in `dumps.json` are refused. Each dump there has its SHA-1, its version (`game_code`, `stem`, `title`...,
see "Versions of the game"), and where it comes from, for the launcher's list of games: `region`, the cartridge's
market (`EUR` Europe, `FRA` France, `ITA` Italy, `ESP` Spain, `JPN` Japan..., `REGIONS` in `tools/gen_known_dumps.py`), and
`languages`, the languages of the game's text on it (ISO 639-1, the default one first: `["en"]`, `["fr"]`).
`tools/gen_known_dumps.py` refuses a dump without them (`python3 tools/gen_known_dumps.py --check` verifies that every committed `runtime/src/known_dumps_<game>.h` matches `config/<game>/dumps.json` and runs in CI). The pause menu defaults to English (`en`) for every version
(decided 2026-12-10; changeable in the launcher or the menu's pause menu), while `ui_language` (per dump, else the
game's) chooses the language of the comments written into the default `.ini` settings file (`fr` or `en`). For
experiments, use `--allow-unknown`. Every tool takes `--game <game>` (or `NTR_GAME`) to work on another `config/<game>`;
the default is `ie2fr`, and the full set of 9 configs (13 verified cartridges) is `ie2fr`, `ie2en`, `ie2it`, `ie2es`
(Inazuma Eleven 2, Firestorm and Blizzard editions) and `ie1`, `ie1en`, `ie1it`, `ie1es`, `ie1jp` (Inazuma Eleven 1,
with `ie1jp` tagged Preview per `Q2=B`; see below). Each game has its own build folders, `build/<dir>-<game>`.

## Branches

| Branch | What it is |
|---|---|
| `main` | the public engine: the default branch, the releases (`.github/workflows/release.yml` publishes when `VERSION` changes) |
| `dev` | the integration branch: every game (IE2 and IE1) in one tree; what the owner tests. Each push on the public repository builds the kit with all games, kept as `dev-kit-windows` and `dev-kit-linux` (and `dev-kit-macos` when `MACOS_KIT` is enabled) artifacts of the Build workflow (the launcher's `IE_RECOMP_DEV_KIT`) |
| topic branches | short-lived work branches per topic or fix, merged into `dev` when stable |

`dev` goes to `main` when it is ready to be public. To test the latest integration:

```sh
git switch dev && git pull
python3 tools/build.py                 # IE2 (build/cmake-rel-ie2fr)
python3 tools/build.py --game ie1      # IE1 (build/cmake-rel-ie1)
```

On the public repository (`NassCT/ie-recomp-engine`, synced from `dev`), the Build workflow runs on `main` and `dev`
(and pull requests), and the Tests workflow runs on every push: it checks `gen_known_dumps.py --check`,
`shaders.py --check`, `ui_lang.py check` and `release_notes.py --check`, builds `ntr-recomp` (so
`test_recomp_diff.py`, `test_recomp_semantics.py` and `test_recomp_switch.py` always execute on Linux and Windows),
runs the full `tools/tests` suite (including `test_ci_and_docs.py`), and runs the Linux `asan-ubsan` job with
`NTR_REQUIRE_ASAN=1`. On the private repository (`NassCT/ie-recomp-engine-private`), workflows run only when started
manually (`workflow_dispatch`).

## Repository layout

| Folder | Contents |
|---|---|
| `recompiler/` | `ntr-recomp` (C++20): dsd manifest → C++, or C with `--emit-c` (`cartridge` extracts the code modules from the dump and decrypts DS Protect, `image` program model, `decode` ARM/Thumb decoder, `translate` flow analysis and C++ emitter, `to_c` rewrites that C++ in C) |
| `runtime/` | Runtime (C++20): memory, CPU, ARM interpreter, IRQ, timers, threads, PXI/ARM7 in HLE, VRAM, 2D, 3D, sound, SDL3 window, dynamic module loader (`module_loader.cpp`) |
| `runtime/game/` | The game layer: what a save holds and where it lives in memory (`layout/<game>.tsv`), the objects' addresses on each cartridge (`symbols.tsv`, found by `tools/game_layout.py` and checked in the code at the start), the running game by name (`state.h`, `game_state()`), our save files (`save_file.h`, `save_vault.h`; [`SAVE-FILES.md`](../modding/SAVE-FILES.md)). `*_tables.h`, `letters.h` and `objects/` are generated |
| `game/` | The game's executable (`ie2`, the `short_name` of `dumps.json`) or Android game module (`lib<stem>.so`), and its Windows icon (`icon_<game>.ico`, `icon.rc`) |
| `android/` | Single 6-language Android host app (`io.github.nassct.ierecomp`, Gradle, SAF save backups) and game-free native module loader (`android/host/host_loader.cpp` → `libie_recomp_host.so`; decision 0010) |
| `runtime/ui/` | `ntr-ui`: Dear ImGui screens used by the game (pause menu, interactive Nintendo DS controls diagram `ds_diagram.h`, 6-language catalogues `lang/{fr,it,ja,es,de}.tsv`) |
| `tools/` | Python tools (`ntr/` reads the ROM; `extract.py` extracts; `compare_dumps.py` compares dumps; `analyze.py` runs dsd/Ghidra; `gen_known_dumps.py` writes and `--check`-verifies `runtime/src/known_dumps_<game>.h` from `dumps.json`; `ui_lang.py` checks and generates `ui_lang_<lang>.h`; `embed_font.py` subsets Japanese glyphs and writes `fonts_embedded.h`; `mod.py` makes, checks and turns mods into patches; `ntr/bps.py` makes and applies BPS patches; `shaders.py` compiles the shaders of `runtime/shaders/` to SPIR-V, DXIL and Metal MSL 2.3 in `runtime/src/shaders_embedded.h`, regenerates MSL with `--update-msl`, and verifies them with `--check`; `gpu3d_shaders.py` does the same for the compute shaders of `runtime/shaders/gpu3d/`; `gpu3d_compare/` compares both 3D renderers on captured frames; `recomp_achievements.py` generates and checks `docs/recomp-achievements/*.json`; `ie2_text.py` exports and applies IE2's text (formats in `ntr/text.py`, LZ10 in `ntr/lz10.py`); `ie2_data.py` / `ie1_data.py` export and apply players, techniques, teams and items; `ie2_save.py` / `ie1_save.py` inspect and edit saves; `ie_save.py` converts and checks our own save files; `game_layout.py` makes and `check`s the tables of `runtime/game`; `carry_names.py` pairs the functions of two games or cartridges by their code, with a confidence, and carries their names (`report`, `apply`, `explain`, `check` against the code); `image.py` edits the text drawn on the menus' pictures (`ntr/image.py`, fonts in `ntr/font.py`, PNG in `ntr/png.py`); `hd_text.py` makes the HD text mod and `hd_textures.py` HD texture packs; `android.py` builds the Android host APK, `libie_recomp_host.so`, and `.iemod` game modules; `phone.py` prepares a game as a phone will (C compiler only, engine compiled beforehand); `build.py` builds for development; `release.py` assembles the kit; `check_package.py` verifies PC kits, standalone `runtime.apk` and Android add-ons; `release_notes.py` checks and assembles multilingual release notes; `ghidra/` has the Ghidra scripts; `tests/` has the tests, including `test_recomp_diff.py` differential ARMv5TE/Thumb-1 execution against `interp.cpp` and `test_ci_and_docs.py` workflow/documentation checks) |
| `config/<game>/` | Per-game configs (`ie2fr`, `ie2en`, `ie2it`, `ie2es`, `ie1`, `ie1en`, `ie1it`, `ie1es`, `ie1jp`): `dumps.json` (known dumps and identity), `layout/<variant>.json` (addresses, overlays, hashes), `dsd/` (ds-decomp's functions, sections and relocations), `names.tsv`, `hle.tsv`, `code_blobs.tsv`, `dsprot.tsv` (EU builds), `code_variants.tsv` (IE2), `charset.tsv`, `achievements/` (6 languages) and bundled `mods/` (`TexteHD`, `TexteHD-en`, `TexteHD-it`, `TexteHD-es`). No game data |
| `docs/` | `features/` (`PHOTO-REPLAY.md`: photo mode and goal replays; `DIALOGUE-BOX.md`: the dialogues in our own box; `FIELD-MENU.md`: the field's menu and its bag drawn by us; `BUTTON-PLAY.md`: playing with the buttons and the text speed; `CONTROL-WORDS.md`: the player's controls in the game's texts and pictures; `NATIVE-SCREENS.md`: a screen of the game as one page of the window), `development/` (this document, `ANDROID.md`, `BOT.md`), `modding/` (mods, IE1/IE2 text, data and save), `mods/` (`NATIVE-MODS.md`: code mods, function hooks, `ie_mod_api.h`), `graphics/` (`GRAPHICS.md`, `NATIVE-3D.md`, `PERFORMANCE.md`), `online/` (`IE1-PROTOCOL.md`, `IE1-HOOKS.md`, `IE1-REMOTE-PLAYERS.md`, `IE1-PREFERENCES.md`), `lang/` (`README.it.md`, `README.ja.md`, `README.es.md`, `README.de.md`; `README.md` and `README.fr.md` are at the repository root), `recomp-achievements/` and `ie2/` (the notes of the IE2 port, in French) |
| `.github/workflows/` | CI: kit builds (`build.yml`), tests (`tests.yml`), releases (`release.yml`), Android host/add-on (`android.yml`) and shader recompilation (`shaders.yml`, pinned `dxc` SHA-256 + `spirv-cross` MSL 2.3) |
| `tools/tests/native_mods/samples/` | Sample native mods, for the tests and as examples of code (C, built against `runtime/include/ntr/ie_mod_api.h` only; no game data): Marche rapide, Debug overlay, Texte instantané, Gains ×2 ([`NATIVE-MODS.md`](../mods/NATIVE-MODS.md)) |
| `build/` | Local output (extraction, generated code). Ignored by git |

## Static analysis

Requires [ds-decomp](https://github.com/AetiasHax/ds-decomp) v0.12.1 and Ghidra 12.1.4 with JDK 21. The paths come
from `DSD`, `GHIDRA_INSTALL_DIR` and `JAVA_HOME`; without these variables, the defaults are in `~/tools`.

```sh
python3 tools/analyze.py dsd retail.nds     # function map -> config/ie2fr/dsd (only accepts the retail dump)
python3 tools/analyze.py names              # applies config/ie2fr/names.tsv to the symbols
python3 tools/analyze.py ghidra             # headless project -> build/ghidra-ie2fr/ie2fr.gpr
python3 tools/analyze.py decompile OS_Halt 0x02011d10
python3 tools/analyze.py export ram itcm    # pseudo-C of whole blocks -> build/ghidra-ie2fr/export/
```

Contents of `build/extract-ie2fr/<variant>/`:

| Path | Contents |
|---|---|
| `arm9.bin` | ARM9 decompressed (BLZ), base 0x02000000 |
| `arm7.bin` | ARM7, base 0x02380000 |
| `autoload/01ff8000.bin`, `autoload/027e0000.bin` | ITCM and DTCM |
| `overlays/ovNNN.bin` | Decompressed overlays |
| `files/` | NitroFS (`data_iz/…`, `dwc/…`) |

## Recompile and run

SDL3 comes from the system (on Arch, the `sdl3` package; on Debian/Ubuntu, `libsdl3-dev` when available).

```sh
python3 tools/extract.py retail.nds          # once: extraction + build/ie2fr.pak
python3 tools/build.py                       # manifest -> ntr-recomp -> build/cmake-rel-ie2fr/game/ie2 (+ ie2firestorm.pak next to it)
./build/cmake-rel-ie2fr/game/ie2             # no arguments: uses the ie2firestorm.pak in the executable's folder
```

The function map (`config/ie2fr/dsd`) is committed, so `analyze.py dsd` is only needed to make it again. The CMake
target of the game is its file name (`cmake --build <dir> --target ie2`). The path of a package (`ie2firestorm.pak`) or of a `.nds`
can also be given as an argument.

**Savestates:** 6 slots (`kStateSlots = 6`), each in a file in `savestates/` in the game's folder (`ie2firestorm-slot1.state` to
`ie2firestorm-slot6.state`, ~6 MB each; slot 0 is reserved for Android's background suspend state). **F5** saves in the chosen slot, **F9** loads, **F6**/**F7** choose the slot; the
pause menu has the **Savestates** page, with each slot's date. Loading does not touch the game's own save
(`saves/ie2firestorm.sav` by default). A savestate also keeps the stacks of the recompiled code, so it only opens in the same
`ie2.exe` that made it, and with the same mods: after an update (which recompiles the game) or a change of mods,
the old slots show as "from another version of the game or with other mods".

## Inazuma Eleven 1 (`ie1`)

IE1 is built from the same tree as IE2 (`dev`, `main`). Its overlay survey is
[`OVERLAYS-IE1.md`](../OVERLAYS-IE1.md) (IE2's: [`OVERLAYS.md`](../OVERLAYS.md)).

`config/ie1` is Inazuma Eleven 1, French cartridge (`YEEF`, SHA-1 `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52`). It is
the same Level-5 engine and NitroSDK 5.4 as IE2, with its own overlays (91) and DS Protect 1.28 in overlay 90:

```sh
python3 tools/extract.py --game ie1 "Inazuma Eleven (France).nds"   # build/ie1.pak
python3 tools/build.py --game ie1                                     # build/cmake-rel-ie1/game/ie1 (+ ie1.pak)
```

How the config was made, so that another IE1 cartridge can be added the same way:

| File | Made by |
|---|---|
| `dsd/` | `tools/analyze.py --game ie1 dsd <dump>` (ds-decomp finds the DS Protect functions itself) |
| `names.tsv` | `tools/port_names.py --from ie2fr --to ie1` (394 of IE2's 395 names), then `tools/analyze.py --game ie1 names` |
| `hle.tsv`, `charset.tsv` | IE2's, with IE1's name of the Mobiclip blob |
| `code_blobs.tsv` | the two blobs of IE2 found again by their bytes (block copy routines; Mobiclip decoder in overlay 88) |
| `dsprot.tsv` | the 44 functions with `dsprot=` in the overlay 90 symbols of `dsd/` |
| `runtime/src/game_ie1.h` | IE2's addresses (`game_ie2fr.h`) followed to the same functions' literal pools in IE1 |

What IE1 has of the engine's player features: the pause menu (all pages, 6 languages, interactive DS controls diagram),
savestates, music mods (checked on the title theme `TITLE` and the school's track `M01`: `[music] m01: music track`
with `NTR_LOG_MUSIC=1`; IE1 loads a track's sequence apart from its bank), the sound mixer at the DS rate, 22
achievements in 6 languages (`config/ie1*/achievements`, with Recomp Achievements `ie-recomp--ie1`), complete Discord
Rich Presence (intro video, title screen, story places with accented names, and live match overlay/score across all 5
IE1 builds `YEEF`/`YEEP`/`YEEI`/`YEES`/`YEEJ`; `test_ie1_discord.py`), European save inspection/editing
(`tools/ie1_save.py`, [`IE1-SAVE.md`](../modding/IE1-SAVE.md)), widened 3D (`BOX_TEST`, `Sprite3D_IsOnScreen` and EU
touch/bag), and online client hooks for European IE1 (`docs/online/IE1-HOOKS.md`). Tests: `test_ie1_features.py`,
`test_ie1_discord.py`, `test_ie1_regions.py`, `test_ie1_save_format.py`.

### The other IE1 cartridges (`ie1en`, `ie1it`, `ie1es`, `ie1jp`)

| Config | Cartridge | SHA-1 | Region, languages | INI comments (`ui_language`) |
|---|---|---|---|---|
| `ie1` | `YEEF`, France | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` | `FRA`, `["fr"]` | `fr` |
| `ie1en` | `YEEP`, Europe (English) | `d55169c0b93d26b4037379d3b81a61b5404945e5` | `EUR`, `["en"]` | `en` |
| `ie1it` | `YEEI`, Italy | `c9208e3548a690bf74a481c4eaad61277fe862e5` | `ITA`, `["it"]` | `en` (`it` in `dumps.json`) |
| `ie1es` | `YEES`, Spain | `bd19705d83b1ccaf512ee873ff6ff574d8e211de` | `ESP`, `["es"]` | `en` (`es` in `dumps.json`) |
| `ie1jp` | `YEEJ`, Japan (**Preview**) | `e74f1ccb2e948dea1f094a89df6247ce4fd631da` | `JPN`, `["ja"]` | `en` (`ja` in `dumps.json`) |

(The pause menu itself defaults to English `en` for every version.)

Each European cartridge holds one language only (one `data_iz/.../<lang>` folder, no choice in the game). Their code
is the same build but they cannot share a config (nor a `code_variants.tsv`): the main ARM9 differs in size (FR
`0xc2a38`, EN `0xc24d8`, IT `0xc2838`, ES `0xc2918` bytes decompressed), the language function at `0x0209d648` is 4 bytes
longer on `YEEP`, and everything after it moves: the data, the BSS and the overlay bases by −0x560 (EN), −0x200 (IT)
and −0x120 (ES) from the French ones. Overlay code moves with them; 83 overlays differ by their pointers only, ARM7 is
the same. A new European cartridge of the same build (e.g. Germany) is mostly automatic:

```sh
python3 tools/analyze.py --game ie1de dsd <dump>                              # needs build/dsd-ie1de/extract
python3 tools/port_names.py --from ie1 --to ie1de && python3 tools/analyze.py --game ie1de names
python3 tools/port_addresses.py --from ie1 --to ie1de --header runtime/src/game_ie1.h  # game_ie1de.h
```

then `dumps.json` (its `short_name`, `region`, `languages`, `ui_language`), `dsprot.tsv` and the Mobiclip blob of
`code_blobs.tsv` moved by the overlay delta (checked against the `dsd/` symbols), `hle.tsv` with the blob's name,
`charset.tsv` and `achievements/` copied, `game/icon_<game>.ico`, `tools/gen_known_dumps.py --game <game>`, the
cartridge's addresses in `tools/bot/ie1_match.py` (`ADDRESSES`, chosen from the game code in RAM at 0x027FFE0C) and
its stem in `tools/check_package.py`. `tools/port_addresses.py` maps every function of one config to the other by
the sequence of function sizes (`difflib`), then follows an address through the literal pools that load it; each
address of the header gets votes, and the test `test_port_addresses.py` checks `game_ie1en.h`, `game_ie1it.h` and
`game_ie1es.h` against them. European save files have the same layout (`INAZUMA_11_EU` and the game code at `0x14`).
`tools/ie1_data.py` reads each cartridge's language folder (`--game ie1en`), and writes the cartridge's code in a mod's
`game =`.

The Japanese 2008 cartridge (`config/ie1jp`, `YEEJ`, NitroSDK 4.2, 68 overlays, no DS Protect, Shift-JIS, Mobiclip
decoder in main ARM9 via 6 `code_blobs.tsv` ranges, `INAZUMA_ELEVEN\0` saves read by `runtime/src/savedata.cpp`) is
implemented and live-verified through intro video, title screen, hiragana name entry, chapter 1 exploration, save/load
(`first_save`), widescreen, Discord presence and 6-language pause menu (`test_ie1_regions.py::Ie1JapaneseTest`), and
stays labeled **Preview** (`Q2=B`) pending a full playthrough.

## Interface languages (6 languages, Q6=A)

The pause menu, notices, achievements, mod settings, Android host app and engine READMEs come in **6 languages**:
English (`en`), French (`fr`), Italian (`it`), Japanese (`ja`), Spanish (`es`) and German (`de`). The code writes
English, `L("Play")`; `runtime/src/lang.cpp` looks the text up in the catalogue of the current language
(`runtime/ui/lang/<lang>.tsv`, compiled to `runtime/src/ui_lang_<lang>.h`, 370 translated entries each) and falls back
to English if a line is missing.

```sh
python3 tools/ui_lang.py update             # adds the code's new texts to every catalogue (empty translation)
python3 tools/ui_lang.py gen                # writes runtime/src/ui_lang_<lang>.h
python3 tools/ui_lang.py --lang de check    # all translated? (without --lang: every language; runs in CI)
```

The Italian, Japanese, Spanish and German catalogues welcome reviews from native speakers. The Japanese glyphs come
from a subset of Noto Sans JP (`runtime/ui/fonts/NotoSansJP-Subset.ttf`, SIL Open Font License,
`licenses/noto-sans-jp.txt` in the kit), merged into the menu's fonts. After a change of `ja.tsv`, achievements, or mod
settings (`mods/*/settings.json` and `config/*/mods/*/settings.json`), check that every character is in the subset:
`tools/embed_font.py --japanese <NotoSansJP-Regular.ttf>` rebuilds the subset from all of those sources, then
`tools/embed_font.py` writes `runtime/ui/fonts_embedded.h`.

Beside these six, **community languages** are one file each, may be incomplete and need no code:
[`ADDING_A_LANGUAGE.md`](ADDING_A_LANGUAGE.md). Brazilian Portuguese (`pt-BR`) and Polish (`pl`) are the first.

## Inazuma Eleven 2, European cartridges (`ie2en`, `ie2it`, `ie2es`)

Alongside French `config/ie2fr` (`BEEF` *Tempête de Feu* / `BEBF` *Tempête de Glace*), three additional European IE2
language configs are built from the same tree (each holding both Firestorm and Blizzard editions in one executable via
`code_variants.tsv` — 18 BIOS stubs and 14 calls):

| Config | Firestorm / Blizzard codes | SHA-1 (Firestorm / Blizzard) | Data folder & BSS shift |
|---|---|---|---|
| `ie2en` | `BEEP` / `BEBP` (`EUR · EN`) | `e4fc850f...` / `18f2efd0...` | `data_iz/*/en`, `−0x620` |
| `ie2it` | `BEEI` / `BEBI` (`ITA · IT`) | `c2c74696...` / `2a5a4673...` | `data_iz/*/it`, `−0x3C0` |
| `ie2es` | `BEES` / `BEBS` (`ESP · ES`) | `d5332d94...` / `2d261051...` | `data_iz/*/sp`, `−0x1E0` |

```sh
python3 tools/extract.py --game ie2en "Inazuma Eleven 2 - Firestorm (Europe).nds"   # build/ie2en.pak
python3 tools/extract.py --game ie2en "Inazuma Eleven 2 - Blizzard (Europe).nds"    # build/ie2en-blizzard.pak
python3 tools/build.py --game ie2en      # build/cmake-rel-ie2en/game/ie2en (+ ie2firestorm-en.pak, ie2blizzard-en.pak)
```

| | Firestorm (`BEEP` / `BEEI` / `BEES`) | Blizzard (`BEBP` / `BEBI` / `BEBS`) |
|---|---|---|
| executable | `ie2en` / `ie2it` / `ie2es` | the same |
| data package, settings, save | `ie2firestorm-<lang>.pak`, `.ini`, `saves/ie2firestorm-<lang>.sav` | `ie2blizzard-<lang>.*` |
| achievements next to the executable | `achievements-ie2<lang>/` (or `achievements/`) | the same |
| mods | `game = BEEP, BEBP` (or `BEEI, BEBI` / `BEES, BEBS`) | the same |

The pause menu is in the PC's language at the first start when it is one of the six, else in English (as for every version), and the settings file comments follow `ui_language` in
`dumps.json`; Discord Rich Presence names the regions in each cartridge's language (`logic/<lang>/BinderData_AREA.dat`).
Saves share the `INAZUMA2_12_EU` layout with each cartridge's game code at `0x14`, so achievements and `tools/ie2_save.py`
read them seamlessly. How each European config was built (and how a German cartridge can be added the same way):

| File | Made by |
|---|---|
| `dsd/` | `tools/analyze.py --game ie2en dsd <Firestorm dump>` |
| `names.tsv` | `tools/port_names.py --from ie2fr --to ie2en` (all 395 names), then `tools/analyze.py --game ie2en names` |
| `hle.tsv`, `charset.tsv` | ie2fr's (the fonts are the same files), with the Mobiclip blob's new name |
| `code_blobs.tsv` | ie2fr's two blobs, found again by their bytes (the block copies at the same address; the Mobiclip decoder in overlay 95, shifted by the BSS delta) |
| `dsprot.tsv` | ie2fr's, overlay 97 shifted by the BSS delta (checked: `ntr-recomp extract` decrypts it as ds-decomp does) |
| `code_variants.tsv` | Blizzard's BIOS stubs found by their bytes in its secure area, and the words of the ARM9 and overlays that differ from Firestorm's (10 calls in the main program, 4 in overlay 14, as Tempête de Glace's); both cartridges then give the same modules outside the secure area |
| `runtime/src/game_ie2<lang>.h` | ie2fr's addresses, each looked up in the literal pools at the same offset of the same module in the two dumps (or in the bss, shifted by `−0x620` / `−0x3C0` / `−0x1E0`) |
| `achievements/` | ie2fr's (localized in all 6 languages) |

The tools that read the game's text and tables (`ie2_text.py`, `ie2_data.py`, `ie2_save.py --game`, `image.py`,
`ie2_music.py`) take any of these cartridges: they find the language folder (`fr`, `en`, `it`, `sp`) from the
cartridge's game code and the `languages` of its dump (`tools/ntr/games.py`), and write the mods for that game's
versions. The match bot reads `ie2en` memory with `bot N ie2en` (`tools/bot/drive.py`): the ball and the camera are in
the bss, `0x620` lower, and it finds the players through the pointer at `0x020E8D58` (`0x020E9378` on French).
`test_ie2en.py` and `test_ie2_regions.py` check the configs, builds, title screens, saves, HD text and widescreen.

## Versions of the game (Tempête de Feu, Tempête de Glace)

`config/ie2fr` plays both French versions of IE2 with the same executable: Tempête de Feu (`BEEF`, the canonical
dump) and Tempête de Glace (`BEBF`). Each dump of `dumps.json` names its version (`game_code`, `stem`, `old_stem`,
`title`, `subtitle`, `discord_game_image`); `tools/gen_known_dumps.py` writes them into `runtime/src/known_dumps_<game>.h`
(`NTR_GAME_VERSIONS`). The game reads the code of the data package (offset 0x0C, as in the `.nds` header) before it
opens its window, and plays that version: title of the window, Discord presence ("Inazuma Eleven 2 - Tempête de
Glace"; its picture, `ie2blizzard.png` in the launcher's repository, is a copy of Tempête de Feu's for now), and
the files below, named after the version's English name (Firestorm, Blizzard).

| | Tempête de Feu (Firestorm) | Tempête de Glace (Blizzard) |
|---|---|---|
| data package | `ie2firestorm.pak` | `ie2blizzard.pak` |
| settings | `ie2firestorm.ini` | `ie2blizzard.ini` |
| game save | `saves/ie2firestorm.sav` | `saves/ie2blizzard.sav` |
| savestates | `savestates/ie2firestorm-slotN.state` (and `mods-*/`) | `savestates/ie2blizzard-slotN.state` |
| screenshots | `ie2firestorm-<date>.png` | `ie2blizzard-<date>.png` |
| launcher: cartridge copy, pictures, safety copies | `cartridge/ie2firestorm.nds`, `art-ie2firestorm/`, `backups/ie2firestorm/` | `cartridge/ie2blizzard.nds`, `art-ie2blizzard/`, `backups/ie2blizzard/` |
| names of older releases (`old_stem`) | `ie2.*`, `art/` | `ie2glace.*`, `art-ie2glace/` |

The executable keeps its name (`ie2`, `ie2.exe`): it plays both versions, so it is named after neither
(`short_name`, `NTR_FILE_STEM`). With no argument it opens the first package it finds, in that order; the launcher
passes the package of the version chosen. A save keeps the game code at 0x14, so the launcher lists each version's
saves apart.

Older releases named the files `ie2.*` and `ie2glace.*`. The launcher renames them at startup (its
`src-tauri/src/rename.rs`: never overwrites, never deletes, the chosen save follows its file). The game, which can
be started without the launcher, renames nothing: it reads a file under its old name while the new one is missing
(`version_file()` in `runtime/src/files.cpp`: the package, the settings, the version's default save, the savestate
slots) and writes new files under the new name. The kit's `game.txt` lists the versions and their stems
(`versions=BEEF:ie2firestorm,BEBF:ie2blizzard`): a launcher gives a game built from an older kit, which still reads
`ie2.ini`, the new settings file with `NTR_CONFIG`. `test_ie2_blizzard.py` checks the old names.

The two versions have the same code but for 18 BIOS call stubs that the linker placed elsewhere in the ARM9 secure
area (0x02000000-0x02000800), and the 14 `blx` that call them (10 in the main program, 4 in overlay 14).
`config/ie2fr/code_variants.tsv` lists both, and `ntr-recomp extract <cartridge> <dir> dsprot.tsv
code_variants.tsv` copies each stub to Tempête de Feu's address and points the calls at it: a Tempête de Glace
cartridge then gives the same modules, byte for byte, so the same generated code (checked: identical `gen/`). The
other differences are 43 files, all videos and ending pictures (`movie/fr/*.mods`, `pic2d/ending/fr/`, `INAZUMA.INI`,
`ROM_TIME.TXT`), which stay in each version's package. The text, the tables and the fonts are the same, so the mods
made by the tools fit both (`game = BEEF, BEBF`). `tools/extract.py` writes a Tempête de Glace package to
`build/ie2fr-glace.pak`, and `tools/build.py` places it next to the executable as `ie2blizzard.pak`;
`test_ie2_blizzard.py` plays it (skipped without it).

## Settings

The first time, the game creates `ie2firestorm.ini` (`ie2blizzard.ini`) next to the executable, with the default values and comments. It is
read when the game opens; delete it to go back to the defaults.
The pause menu edits every setting and applies it at once. Discord Rich Presence has no setting: it is always on
(an older file's `discord_presence` is not read).

| Section | Options |
|---|---|
| `[video]` | `layout` (`hybrid`, default on PC: a 16:9 window by the monitor's height, both screens in a column and the bottom one enlarged; `stacked`: one above the other as on the DS; `side-by-side`; `single`: one screen only; `phone`: default on Android, touch layout with `phone_screens`; older `wide` and `ultrawide` migrate to `widescreen = 16:9`/`21:9` with `layout = hybrid`, and `wide_layout = true/false` reads as `hybrid`/`stacked`), `phone_screens` (`auto`, default in `phone` layout: stacked when upright, side by side when landscape with a controller or stacked between touch controls, `stacked` or `side-by-side`), `wide_side` (`left` or `right`: the side of the column in `hybrid`), `pip_spot` (`top-left` ... `bottom-right`, eight snap spots, or `custom` at `pip_x`, `pip_y` percent of the window), `pip_size` (10 to 60 % of the window's height; at the default spot it also moves out of the way of dialogues and menus by itself, [`GRAPHICS.md`](../graphics/GRAPHICS.md)), `swap_screens` (the two screens trade places; shortcut `swap_screens`, F4), `second_window` (default `false`: opens the bottom screen—or top with `swap_screens`—in a second independent SDL3 window so it can sit on another monitor; closing it reverts to a single window; does not apply in `phone` layout), `widescreen` (`auto`, default, `16:10`, `16:9`, `21:9` or `off`; experimental: one screen large and the other small over it, the 3D 308, 340 or 448 pixels wide, see [`GRAPHICS.md`](../graphics/GRAPHICS.md); `auto` picks from the shape of the display the window is on, width over height: 2.05 or more gives `21:9`, 1.68 or more (16:9) `16:9`, 1.50 or more (16:10, 3:2) `16:10`, narrower (4:3, 5:4) `off`, picked again when the window changes display or a display changes mode, `off` without a display; a double click with the right mouse button on the small screen puts it back at its default place and size), `window_scale` (window size, only `stacked` and `side-by-side`), `resolution_3d` (1 to 8, default 1 on Android, or `auto`, the default on PC: the highest scale from 1 to 8 the processor keeps at full speed, measured on the frames shown in the window and changed while playing, see [`PERFORMANCE.md`](../graphics/PERFORMANCE.md) and `runtime/src/res_auto.h`; without a window `auto` stays at 2), `interpolate_3d` ("Smooth 3D": the 3D at the display's rate instead of 30 pictures/s, see [`GRAPHICS.md`](../graphics/GRAPHICS.md); default `false`), `fullscreen` (default `true`), `text_font` (`ds`, default, or `modern`), see [`NATIVE-SCREENS.md`](../features/NATIVE-SCREENS.md), `theme` (`original`, default, `orange` or `white`: the game's menu and Players page, same document), `camera_zoom` (60 to 100, default 100: pulls the camera back in the towns, see [`GRAPHICS.md`](../graphics/GRAPHICS.md)), `api` (`auto` = SDL_GPU on the API SDL picks, Direct3D 12 or Vulkan, else SDL's default renderer, Direct3D 11 on Windows and OpenGL on Linux; `d3d11` (Windows only) and `opengl` = SDL's renderer on that API; `vulkan` and `d3d12` (Windows only) = SDL_GPU, in beta; if the chosen one does not open, it falls back to the default; applies when the game opens), `integer_scale` (enlarge only by integer multiples, with `stacked`, `side-by-side` or `second_window`), `renderer` (`software`, default, or `gpu`: the graphics card draws the 3D, see [`NATIVE-3D.md`](../graphics/NATIVE-3D.md)), `supersampling` (`off`, `2`, `3` or `4`, with `renderer = gpu`), `post_aa` (`off` or `smaa`: anti-aliasing of the 3D over the finished image, not with `d3d11` or `opengl`; the HUD and text stay out through the 3D mask), `smooth_textures` (bilinear filtering of the 3D textures, default `false`), `smooth_fades` (the games' slow fades in small steps, default `true`, see [`GRAPHICS.md`](../graphics/GRAPHICS.md)), `vsync` (`auto`, default: on a display within 0.5 % of n × 59.83 Hz, 60, 59.94, or 120 with `d3d11`/`opengl`, each frame is presented with vsync every n refreshes and the game runs at the display's pace, 0.29 % faster than a DS at 60 Hz, the sound following; other displays as `off`; `on`: vsync on the other displays too, at the DS pace; `off`: the DS pace without vsync, as before; see `runtime/src/frame_pacer.h`), `fps_cap` (`60`, default, `unlimited`: with `interpolate_3d`, as many pictures as the PC makes, without vsync, or `30`: presents every second frame at a steady 30 fps while game logic, sound and controls stay at full 60 Hz DS speed, intended for frame-generation tools; disables `interpolate_3d` while active). The plans for GPU, AA and upscalers are in [`GRAPHICS.md`](../graphics/GRAPHICS.md); HD texture packs are mods ([`MODS.md`](../modding/MODS.md)) |
| `[audio]` | `volume` (0 to 100, default 35); `music_volume` and `effects_volume` (0 to 100, default 100, under `volume`; the voices and the weather go with the effects, the videos' sound with the music); `mute` (default `false`); `mute_unfocused` (default `false`); `interpolation`: `off` (default, the DS holds each channel sample), `linear` or `cubic` (smoother than the DS; `NTR_SOUND_INTERPOLATION` overrides it); `native_sound` (default `false`: the music and the sound effects played by the native sequencer, [`NATIVE-MUSIC.md`](../features/NATIVE-MUSIC.md)); `native_reverb` (default `false`) |
| `[game]` | `station` (default `false`, a try): the train between IE1 and IE2 ([`STATION.md`](../features/STATION.md)); `button_play` (default `true`: the buttons do what the stylus does, matches included, [`BUTTON-PLAY.md`](../features/BUTTON-PLAY.md)); `fast_forward_speed`: fast-forward speed, 2 to 10 (times normal; default 4); `rewind`, `rewind_seconds` (default 30); `match_difficulty`: `normal` (default, the original game), `hard` or `expert` (IE2 and IE1 cartridges; never online; [`MATCH-AI.md`](../modding/MATCH-AI.md)); `suspend_state` (Android: default `true`, saves slot 0 when entering background); `save`: the file in `saves/` the game loads and writes (default `<stem>.sav`; the launcher chooses it in "Play") |
| `[touch]` | `controls` (`auto`, default: shown on a touch screen while no gamepad is connected, `on` or `off`), `opacity` (10 to 100 %, default 60), `size` (50 to 200 %, default 100), `autohide` (seconds of inactivity before fading out, 0 to 60, default 5, 0 = never) |
| `[ui]` | `language`: language of the game's pause menu, `en`, `fr`, `it`, `ja`, `es`, `de` or a community language such as `pt-BR` (any other code shows in English; `en` by default for every version; the comments of the file follow the cartridge, `ui_language` in `dumps.json`); the game's text does not change. The launcher sets it, and the menu's General page changes it. `achievement_popups` (default `true`): a notice in the corner of the screen when an achievement is unlocked. `match_stats` (default `true`): the match statistics card after the final whistle; `speedrun_timer` (default `false`, Solo only) and `speedrun_corner` (`top_left`, `top_right`, `bottom_left`, `bottom_right`): the speedrun timer ([`SPEEDRUN-STATS.md`](../features/SPEEDRUN-STATS.md)). `button_icons` (`auto`, default: those of the device used last, the keyboard after a key press, else the gamepad last pressed, by its type: Xbox, PlayStation or Nintendo; before any input the first gamepad connected, else the keyboard; `xbox`, `playstation`, `nintendo` or `keyboard`): the button icons of the pause menu and the interactive Nintendo DS controls diagram (`runtime/ui/ds_diagram.h`), the same setting as the launcher's Settings › Controls, which writes it. Discord Rich Presence (`runtime/src/discord.cpp`, local IPC with the Discord app, no SDK; only in player sessions; `NTR_DISCORD_APP_ID` changes the application ID) is always on, without a setting; it does nothing while Discord is not running |
| `[mods]` | `enabled`: mods of `mods/` turned on (folder and `.zip` names), comma-separated; when two mods replace the same file, the later one wins (the launcher's Mods page takes care of this; see [`MODS.md`](../modding/MODS.md)) |
| `[keyboard]` | one line per DS button (`A`, `B`, ..., `UP`, `DOWN`) and per shortcut (`fast_forward`, `fast_forward_toggle`, `turbo`, `turbo_toggle`, `screenshot`, `debug_dump`, `fullscreen`, `save_state`, `load_state`, `state_slot_prev`, `state_slot_next`, `menu`, `rewind`, `pause`, `swap_screens`), keys separated by commas, for example `SELECT = Left Shift, Right Shift, Backspace`. Empty turns it off. With `by_position = true` (the default) a key is an SDL scancode name, its place on a US QWERTY keyboard whatever the layout (`UP = W` is Z on AZERTY), and the pause menu and the launcher show the name the player's layout prints; with `false`, SDL key names of the layout (files from before 0.1.61: a file without `by_position` is moved over once, keys still at the old defaults taking the new ones and keys the player chose kept at their place). The launcher's Settings › Controls reads and writes this section too, in every version's file of the game. |
| `[gamepad]` | the same, with buttons by position (`south`, `east`, `west`, `north`), `start`, `back`, `leftshoulder`, `dpup` etc., and axes with a direction (`lefty-` = analog stick up, `righttrigger`). By default, the left stick also moves the d-pad. |

Invalid values show in the session log (`logs/sessions/`) with the line number, and the default is used instead.
Without a window (`NTR_HEADLESS`), the file is only read if `NTR_CONFIG` points at it, so tests do not depend on
the player's settings.

## Achievements

Local achievements per save (`runtime/include/ntr/achievements.h`), plus an optional local **Recomp Achievements**
bridge (`RL_SESSION`, `runtime/src/recomp_achievements.cpp`, [`docs/recomp-achievements/README.md`](../recomp-achievements/README.md))
that stays completely dormant outside RecompLauncher. The game checks the conditions in the game's own save: once on
opening and again every time the game saves (when writes to the save stop for 30 frames). Savestates and rewind do not
touch the save (and mark a RecompLauncher session as `Casual`), so they neither give nor take achievements. What was
unlocked shows in a notice in the corner of the screen, on a pause menu page and on the launcher's Achievements page,
which can also check an old or imported save ("Check this save").

| File | Contents |
|---|---|
| `config/<game>/achievements/achievements.json` | the definitions in all 6 languages (`en`, `fr`, `it`, `ja`, `es`, `de`; the kit carries them as `achievements/`; `tools/build.py` copies them next to the executable) |
| `config/<game>/achievements/icons/*.png` | the icons (8 bits per channel PNG; 64×64) |
| `docs/recomp-achievements/*.json` | RecompLauncher event lists (`ie2firestorm.json`, `ie2blizzard.json`, `ie1.json`), generated and verified by `python3 tools/recomp_achievements.py --check` |
| `saves/<save>.achievements.json` | per save: every achievement, `unlocked`, `unlocked_at` (ISO 8601 with time zone, the PC's real time) and `icon`. The launcher renames it together with the `.sav`. An unlocked achievement never goes back, even if it disappears from the definitions |

A definition:

```json
{ "id": "chapter_02",
  "name": {"en": "...", "fr": "...", "it": "...", "ja": "...", "es": "...", "de": "..."},
  "description": {"en": "...", "fr": "...", "it": "...", "ja": "...", "es": "...", "de": "..."},
  "icon": "icons/chapter_02.png", "hidden": false,
  "condition": {"source": "save", "field": "chapter", "op": ">=", "value": 2} }
```

The condition is a test on the save (`"source": "save"`, the only source for now) or `{"all": [...]}` /
`{"any": [...]}` of other conditions. Fields: `saved` (the save has a saved game), `chapter`, `level` (of the
team), `members`, `play_hours`, `finished` (the story is complete) and `has_unit` (`value` = unit number in the
roster), with `op` (`>=` if omitted,
`>`, `==`, `!=`, `<=`, `<`) and `value`. A definition with an error is left out and shows in the log
(`[achievements]`). `hidden: true` shows "???" until unlocked. The fields come from `ntr/savedata.h` (the save
reader, the same as the Saves page); conditions on the live state (RAM) need a new source in `GameFacts`.

IE2's list (23, across `ie2fr`, `ie2en`, `ie2it`, `ie2es`): first save; chapters 2 to 10 and the end of the story; team
level 10, 25, 50, 75 and 99; 16, 30, 50 and 100 members; 10, 50 and 100 hours played. IE1's list (22, across `ie1`,
`ie1en`, `ie1it`, `ie1es`, `ie1jp`) covers the same milestones with `chapter_10` as its win condition. Every icon is
drawn by `tools/achievement_icons.py` (ImageMagick), which only makes the missing ones and overwrites existing ones
with `--force`.

## Diagnostic files

Each time the game opens is a session, named by date and time (`2026-10-27_14-03-12`). The game writes, in the
`logs/` folder next to the executable:

| File | Contents |
|---|---|
| `logs/sessions/<session>.log` | everything that shows in the terminal, with the frame number and the time on each line, plus the files the game opens. `[session]` lines mark what the player did: game saves, savestates, pause menu, known screens (table in `runtime/src/cpu.cpp`). Crashes and hangs (no frame for 5 s) go into the log with the machine state, and each second with frames above 16.7 ms (FPS drops, stuttering sound) makes a `[perf]` line. |
| `logs/replays/<session>.txt` + `.sav` | the whole session (buttons and touch per frame, the clock's start time and the save it started from). With them the session repeats exactly: `NTR_REPLAY=logs/replays/<session>.txt NTR_SAVE=<copy of the .sav>`. |
| `logs/history.txt` | one line when each player session starts (version, mods, save) and another when it ends (duration, frames, reason, saves, savestates, FPS drops, hangs, last screen). A crash ends with `reason: crashed`, and `[fatal]` lines in the log say what it was and in which of the game's routines (tests: `NTR_CRASH=<frame>`). A start without an end = the game was killed, or ended by the system before it could write (a full stack, a damaged heap): started by the launcher, it adds the exit code. Never deleted. |
| `logs/launcher.log` | the launcher's log (the previous one in `launcher.old.log`). |

The 20 most recent sessions are kept. Scripted or windowless runs (`NTR_INPUT`, `NTR_REPLAY`, `NTR_HEADLESS`) do not
go into the history; with `NTR_LOG_FILE` the log goes to the given path and the `logs/` folder is not used at all.
If something goes wrong, press **F8** at the moment (writes the state to the log and a screenshot), close the game
and send these files.

## Non-regression suite (pictures from in-game saves)

`tools/regress.py` replays short scenes from in-game saves and compares them, pixel by pixel, with references
recorded earlier on the same machine. A replay is deterministic (same build, same input, `NTR_RTC` fixed, no
settings file, no mods: same frame, same picture), so any change in a picture or in main RAM is a change of
behavior: a regression, or an intended change whose references must be recorded again.

The cases are in `tools/regress_cases.json` (in git: a save name, `tools/bot/drive.py` commands played after a
shared boot script that picks Continue, and the frames to compare). They cover the opening video and the title
screen, walking and a dialogue in Ehime, the field menu, Kyoto's street and a street challenge, Osaka, and a story
match (kick-off, a duel, a technique, half time with the clock moved to 39:30). The saves and the references are
game data and stay out of git: saves in `build/checkpoints/` (`--saves`), references in `build/regress/ref/`
(`--ref`, one folder per case with a PNG per frame and `ref.json`, the RAM hashes per 64 KiB block).

```sh
python3 tools/regress.py list                 # cases, and whether their save and references are here
python3 tools/regress.py record               # (re)write the references with the current build
python3 tools/regress.py check                # compare; exit status 1 if a case differs
python3 tools/regress.py check -k match       # only the cases whose name contains "match"
python3 tools/regress.py check --exe path/to/other/ie2 --tolerance 8 --max-pixels 50
```

A frame fails when more than `--max-pixels` pixels (default 0) have a channel that moved by more than
`--tolerance` (default 0). For each failed frame, `build/regress/out/<case>/` gets the new picture and a diff
picture (reference | new | differing pixels in red), plus the game log; RAM blocks that differ are listed
(`--no-ram` compares the pictures only). The match cases are played by the match bot (`drive.py` `bot`), which
decides from the screen and memory: after a change of picture it may play otherwise, and the check names the
first frame whose input differs from the reference run (`inputs.txt` next to the references). Each case runs in
its own process, two at once (`-j`); the whole suite takes about 6 minutes on a loaded 4-core machine. A small
change of the 3D colors (the low bit of red cleared on textured polygons) made 10 of the 11 cases fail; the duel
case, 2D only, passed. `test_ie2_regress.py` runs `check` as a test and is skipped when the saves or the
references are absent. Record the references with a build known to be good, before the change to test; after an
intended change of the picture, look at the diff pictures, then record again.

## Windows (cross-compiling from WSL/Linux)

Requires MinGW-w64 (`pacman -S mingw-w64-gcc` on Arch). `ntr-recomp` is still built and run on Linux; only the
game is built for Windows. CMake downloads the official `SDL3-devel-*-mingw` package. The result is `ie2.exe`
(static libstdc++) plus `SDL3.dll`, which must be in the same folder. `--dist` copies both and `ie2firestorm.pak`; the pack
is only copied again when it changes.

```sh
python3 tools/build.py --windows                       # build/cmake-win-ie2fr/game/ie2.exe
python3 tools/build.py --windows --dist /mnt/c/Games/ie2  # and copies to C:\Games\ie2
```

Opened from Explorer, `ie2.exe` hides the console window (everything goes to the session log in
`logs/sessions/`); opened from a terminal, the output stays there, and `NTR_CONSOLE=1` keeps the console.

### The Windows build on Linux

Wine 12 runs the Windows game on Linux, Direct3D 12 included, on Mesa's software Vulkan driver. It says whether the game
starts, draws and plays as on Windows; not how fast, nor how a real driver behaves. Ubuntu's own Wine 9 did not start here:
take `wine-devel` and `wine-devel-amd64` from dl.winehq.org (`dpkg -x` in a folder is enough).

```sh
export LLVM_MINGW=$PWD/build/tools/llvm-mingw-<version>   # unpacked by tools/release.py --platform windows
cmake -S . -B build/cmake-win-ie2fr -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchains/llvm-mingw-x86_64.cmake \
  -DLLVM_MINGW=$LLVM_MINGW -DCMAKE_BUILD_TYPE=Release -DNTR_GAME=ie2fr -DNTR_GENERATED_DIR=$PWD/build/recomp-ie2fr/gen
cmake --build build/cmake-win-ie2fr --target ie2 -j4
```

In one folder outside the repository: `ie2.exe`, the `.pak`, `SDL3.dll`, and `libc++.dll`, `libunwind.dll` and
`libwinpthread-1.dll` of llvm-mingw. Then a script `ie2` beside them, which `tools/bot/drive.py serve` takes for the game
(its pipes and `NTR_WINDOW=1` work through Wine):

```sh
#!/bin/bash
unset LD_LIBRARY_PATH
export WINEPREFIX=$HOME/wine-ie WINEDLLOVERRIDES="mscoree,mshtml=d" VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
cd "$(dirname "$0")" && exec wine ./ie2.exe "$@"
```

`WINEDLLOVERRIDES` keeps Wine from waiting on a window that offers to install .NET. It needs a display (Xvfb will do).

## Android (decision 0010)

IE Recomp on Android (roadmap 2.7.e, decision 0010) is a **single signed host application**
(`io.github.nassct.ierecomp`) bundling the 6-language mobile launcher UI, SAF save backups, SDL3 and the game-free
native module loader (`libie_recomp_host.so`). Each game is compiled on the player's PC from their own cartridge into
a private dynamic **game module** (`.iemod` archive holding `module.json`, `lib/arm64-v8a/lib<stem>.so`, the `.pak`
data package and achievements) and imported into the host app, which loads it in an isolated, non-exported `:game`
process. The kit's Android add-on (`python3 tools/release.py --platform android`, after `tools/android.py host` and
`tools/android.py template`) brings the game-free host APK, SDL3 for Android and the pinned NDK metadata.
`tools/android.py` builds and packages modules (`host`, `template`, `build`, `module`; transitional fallback APK via
`--legacy-apk` / `package`). Everything about it (`.iemod` format, private storage layout, savestates with a moving
library, phone layout, `phone_screens`, touch controls, `NTR_WINDOW_SIZE`, `-DNTR_PIE=ON`, automated Linux tests) is
in [ANDROID.md](ANDROID.md).

## Release (the kit)

The launcher is **IE Recomp** (the [ie-recomp](https://github.com/NassCT/ie-recomp) repository, Tauri): it
downloads the kit, then prepares and compiles the game on the player's PC.

```sh
python3 tools/release.py                    # build/release/ie-recomp-kit-<VERSION>-windows.zip, sha256sums.txt
python3 tools/release.py --platform linux   # the same for Linux (system compiler and SDL3)
python3 tools/release.py --platform macos   # macOS, universal (arm64 + x86_64, macOS 11+), on a Mac
python3 tools/release.py --game ie2fr       # a kit of IE2 only
```

The kit holds every game of `--game` (default `ie2fr,ie2en,ie2it,ie2es,ie1,ie1en,ie1it,ie1es,ie1jp`, the main game
first — all 9 configs / 13 verified cartridges). Each game's own files (`game.txt` with its game, stem and versions,
`manifest.tsv`, `dsprot.tsv`, `code_variants.tsv`, `icon.ico`, `achievements/`, `mods/`) are in `games/<game>/`; the
main game's are also at the top of the kit, where launchers that know a single game per kit look for them. The top
`game.txt` lists the versions of all 13 cartridges
(`versions=BEEF:ie2firestorm,BEBF:ie2blizzard,BEEP:ie2firestorm-en,BEBP:ie2blizzard-en,BEEI:ie2firestorm-it,BEBI:ie2blizzard-it,BEES:ie2firestorm-es,BEBS:ie2blizzard-es,YEEF:ie1,YEEP:ie1en,YEEI:ie1it,YEES:ie1es,YEEJ:ie1jp`)
and the games (`games=ie2fr,ie2en,ie2it,ie2es,ie1,ie1en,ie1it,ie1es,ie1jp`). The launcher (ie-recomp,
`prepare.rs`, `Sdk::for_version`) builds the game of the version the player chose, with its own code modules
(`modules/`, `modules-ie1/`) and build stamp; next to the executables, IE1's achievements are in `achievements-ie1/`,
which the game reads before `achievements/` (`runtime/src/achievements.cpp`).

`--kit` is still accepted and changes nothing: the kit is the only package. It needs no dump. Its single folder,
`ie-recomp-kit/`, is the SDK itself (`SDL3.dll` on Windows, `achievements/` and `mods/` from `config/ie2fr/`,
`licenses/` with the engine's MIT notice `ie-recomp-engine.txt` and the third-party licences summarized in
[`THIRD_PARTY_NOTICES.md`](../../THIRD_PARTY_NOTICES.md), and):
- `ntr-recomp` (`ntr-recomp extract`, on the player's PC, takes the code out of the dump and decrypts the DS Protect
  functions listed in `dsprot.tsv`; with `code_variants.tsv`, a Tempête de Glace cartridge gives the same code as
  Tempête de Feu's, see "Versions of the game") and `dsd` v0.12.1 (for launchers up to ie2-launcher 0.1.29, and for games
  without a `dsprot.tsv`);
- `game.txt` (the game and its file stem) and the function manifest with `{modules}/...` paths
  (`analyze.py manifest --template`);
- the sources of the runtime, of `game/main.cpp`, of the pause menu (`runtime/ui`) and of Dear ImGui;
- SDL3's headers and import library (Windows), or with `SDL3_DIR` its headers and shared library (Linux, macOS);
- `toolchain.txt`, with llvm-mingw pinned by URL and SHA-256 (Windows).

`ntr-recomp` is cross-built for Windows with the same llvm-mingw the launcher downloads
(`cmake/toolchains/llvm-mingw-x86_64.cmake`), downloaded once to `build/tools/`. The CI
(`.github/workflows/release.yml`) builds the Windows and Linux kits (plus macOS with `MACOS_KIT` and Android with
`ANDROID_KIT`), checks every archive (`tools/check_package.py`, including `--android` for the Android add-on and its
nested `runtime.apk`) and publishes them with `sha256sums.txt` in the launcher's repository, with the 6-language notes
of `release-notes/<lang>.md` (`en`, `fr`, `it`, `ja`, `es`, `de`, validated by `tools/release_notes.py --check`).

### macOS (roadmap 2.7.c, not published yet)

The macOS kit (`ie-recomp-kit-<VERSION>-macos.zip`) is **universal**: `ntr-recomp` is built with
`CMAKE_OSX_ARCHITECTURES=arm64;x86_64` and `CMAKE_OSX_DEPLOYMENT_TARGET=11.0`, `dsd` is the two pinned
ds-decomp releases (`dsd-macos-arm64`, `dsd-macos-x86_64`) joined by `lipo` (arm64 only when `lipo` is missing,
off a Mac), and SDL3 comes universal from `SDL3_DIR` (`libSDL3.0.dylib`). The player's Mac compiles the game for
itself with Apple's `c++` from the Command Line Tools (the launcher, `prepare.rs`); the game finds SDL3 next to it
(`-rpath @executable_path`). It is linked without `-no-pie` (Apple silicon only runs position-independent programs):
a savestate there lasts as long as the game runs.

The `macos` job of `release.yml` builds it on `macos-latest`, checks it, checks that its programs and SDL3 hold
both architectures, and compiles the runtime, the pause menu, Dear ImGui and `game/main.cpp` from the kit with
Apple's compiler for arm64 and x86_64, as the launcher does (the game's own code only exists on the player's Mac).
It only runs when the repository variable `MACOS_KIT` is `true`: set it on the **public** repository, which builds
the releases and where macOS runners are free; the publish job then adds the kit to the `game-vX.Y.Z` release.

What differs on macOS in the runtime:
- **Fibers** (`runtime/src/fiber.cpp`): Mach-O symbol names (`_ntr_fiber_swap`), no `.type`/`.size`; the stack
  address is a hint (no `MAP_FIXED_NOREPLACE`).
- **Discord** (`runtime/src/discord.cpp`): the socket is looked for in every candidate folder (`TMPDIR`, macOS's
  per-user folder, even when `XDG_RUNTIME_DIR` is set) and marked `SO_NOSIGPIPE` (macOS has no `MSG_NOSIGNAL`), so a
  closed Discord never stops the game.
- **Graphics**: `api = auto` takes SDL_GPU on **Metal**. The kit embeds SPIR-V, DXIL and MSL 2.3 shaders
  (`runtime/src/shaders_embedded.h`, entrypoint `main0`), so SMAA works natively on Metal and is
  enabled in the pause menu (`ui.cpp`); `vulkan` works with MoltenVK installed, otherwise the game falls back to
  SDL's default renderer (Metal).
- Controllers, sound and the window come from SDL3, as on the other systems.

What only a Mac can check: the kit job itself (the first run may need fixes), the game's window, sound and
controllers, the Metal renderer, Discord's presence.

To check the runtime against libc++ (the C++ library of Apple's compiler) on Linux:
`clang++ -std=c++20 -stdlib=libc++ -fsyntax-only -Iruntime/include -Iruntime/src -Iruntime/ui -I<imgui>
-I<imgui>/backends -DNTR_KNOWN_DUMPS_HEADER='"known_dumps_ie2fr.h"' -DNTR_GAME_HEADER='"game_ie2fr.h"' <file>.cpp`
(package `libc++-18-dev`).

The game accepts `--check-mods` (what the folders in `mods/` would do) and `--benchmark` (runs the built-in 3D resolution performance benchmark and exits with a summary; see [`PERFORMANCE.md`](../graphics/PERFORMANCE.md)).

`tools/build.py --trace` makes a build with function tracing in `build/cmake-ie2fr`. On Ctrl+C, it prints the last 256
functions called.

Environment variables:

- **Save:** `NTR_SAVE` (default: `saves/<[game] save>` in the executable's folder, `saves/ie2firestorm.sav` without the key;
  a save that only exists in `saves/` of the current folder, where earlier versions wrote, is copied the first
  time). Each complete save (the game's own save routine returned, `runtime/src/save_store.h`) is also copied to
  `saves/history/<save name>/` with an `index.json`; `NTR_SAVE_HISTORY=n` keeps the n newest copies (default 3, 0 for
  none).
- **Settings:** `NTR_CONFIG` (another file instead of `ie2firestorm.ini`). The variables below take priority over it.
- **Mods:** `NTR_MODS=folder1,mod2.zip` turns these mods on instead of `[mods] enabled` (useful without a window,
  when `ie2firestorm.ini` is not read). `NTR_GAME_FILES=<folder>`: loose files (`data_iz/...`) that replace the
  game's after the mods (`runtime/src/game_files.h`, docs/modding/MODS.md).
- **Native stylus point:** `NTR_NATIVE_TOUCH=1` gives the game the host's pixel in `TP_GetCalibratedPoint` instead
  of the SDK's conversion of a sensor reading (one pixel apart for most columns and rows; off by default, the bot's
  touches are tuned on the old point); `NTR_NATIVE_TOUCH=check` keeps the old point and logs, once, how many columns
  and rows differ (`[tp]`, `runtime/src/arm7_input.cpp`).
- **Window and pace:** `NTR_SCALE` (initial scale; default from `ie2firestorm.ini`, 2); `NTR_FAST` (no 60 Hz limit,
  no vsync); `NTR_HEADLESS` (no window and no limit); `NTR_DISPLAY_HZ` (the display's refresh rate for `[video] vsync`,
  for SDL's offscreen video driver, which reports none); `NTR_DISPLAY_SIZE` (the display's size, e.g. `2560x1080`,
  for `[video] widescreen = auto`); `NTR_PRESENT_DUMP=<folder>` with `NTR_PRESENT_FRAMES=<first-last>` (writes every
  picture presented, those between two game frames included, as an ideal display of that rate would get them:
  `tools/smooth_check.py` measures the motion from them); `NTR_PACING_LOG` (a `[pacing]` line every second: frames
  shown and caught up, the smallest audio queue and its target, the underruns of that second and since the start with
  the sound missing in them, the gaps refilled on purpose (pause, savestate, rewind), the frames dropped and the audio
  device events). Without it the log still has a `[perf]` line for each second with late frames, an `[audio]` line
  for each second where the sound ran out, the audio device (`[host] audio:` driver, device, rate, block size), each
  audio device plugged in, out or changed (`[audio] device ...`: on Windows a cut there comes from the system, not
  the game) and, at exit, the session's underruns. `NTR_STALL=first-last/every:ms` makes one frame in `every` of the
  range `ms` longer (a hiccup, to test the audio queue: `NTR_STALL=600-3600/300:60`).
  With `NTR_PACING_LOG=1`, `[pacing] audio detail` also reports the actual wall-clock window, the number of source
  queue observations and its min/mean/max in milliseconds, normal producer submission intervals (mean/max), and
  absolute deviation from the preceding chunk's nominal duration. Pauses, device changes, rewind, fast-forward and
  invalid queue readings break the interval; absent observations are `n/a`, not an empty queue. Underruns, shortfall,
  refills and overflow drops are increments since the preceding report. `shortfall_ms` converts the source samples
  requested beyond the queued amount during genuine underruns, not recorded audible silence or hardware latency.
  The existing log lines and audio control algorithm are unchanged; these extra observations need the diagnostic flag.
- **Graphics API:** `NTR_GPU_API=auto|d3d11|opengl|vulkan|d3d12` takes priority over `api` in `ie2firestorm.ini`. The log
  says the API in use (`[host] renderer: ...`) and, if the chosen one does not open, why.
- **3D resolution:** `NTR_3D_SCALE=1..10` (default: `resolution_3d` from `ie2firestorm.ini` with a window, `auto`; 1 without a
  window). Only the 3D gets resolution, and the 2D layers are stretched. The game and the DS screen capture keep
  seeing the native image. Captures (F12, F8, `NTR_SCREENSHOT_FRAMES`) come out at the size shown in the window;
  F12's goes to `screenshots/` (next to the executable) as PNG, the others are BMP. F12 takes the window as the player sees
  it (the two screens stacked when one is in a second window). At `scale >= 2` (with ≥16 polygons), the 3D
  rasterizer splits the frame into disjoint 16-row horizontal strips (`kStripRows = 16`, per-strip triangle binning)
  dispatched over `BandPool`: `NTR_3D_THREADS` defaults to auto (`0`/unset = 1..4 cores), `1` forces single-threaded
  execution, and values `2..16` select an explicit thread count up to 16; the output is bit-for-bit identical across
  any thread count. When the PC does not keep up with a 3D resolution above ×2 chosen by hand, the game tells the
  player once and offers a lower one in the pause menu ([`PERFORMANCE.md`](../graphics/PERFORMANCE.md), `[perf]`
  lines); `NTR_SLOW_NOTICE=<frame>` shows that notice at a frame, for tests.
- **Performance benchmark:** `--benchmark` or `NTR_BENCHMARK=1` runs the built-in 3D resolution benchmark (windowed or
  headless), sweeping `NTR_BENCHMARK_SCALES` (default `1,2,3,4`,
  clamped `1..8`), discarding `NTR_BENCHMARK_WARMUP` frames per scale (default `30`), measuring `NTR_BENCHMARK_FRAMES`
  frames per scale (default `900`), and optionally writing a JSON report to `NTR_BENCHMARK_OUT`. See
  [`PERFORMANCE.md`](../graphics/PERFORMANCE.md).
- **Audio:** `NTR_MUTE` (no audio device); `NTR_WAV=file.wav` records the sound output (also works without a
  window); `NTR_NATIVE_SOUND=1` / `0` overrides `[audio] native_sound`, `=mute` keeps the native music and sound
  effects silent (the rest of the sound alone, for `tools/tests/compare_native_sound.py`), `=music` / `=sfx` play
  only that part natively and `=sfxmute` the sound effects natively but silent; `NTR_NATIVE_VOICES=1` clears IE2's voices
  ([`NATIVE-MUSIC.md`](../features/NATIVE-MUSIC.md), off by default); `NTR_DUMP_SND=1` logs every SND command with
  the output sample it takes effect at; `NTR_LOG_MUSIC=1` logs the music banks, the native tracks and the native sound effects (`[sfx]`: each sound, bank and note).
- **Clock:** the RTC uses the PC's local time; `NTR_RTC="2010-07-01 12:00:00"` starts from a fixed moment and
  advances with emulated time (reproducible tests).
- **Automatic tests:**
  - `NTR_INPUT` scripts the input per frame, for example `300-310:TOUCH@128,96;900-905:A+START`;
  - `NTR_SCREENSHOT_FRAMES` (comma-separated list) with `NTR_SCREENSHOT` (path; `%d` becomes the frame number)
    saves frames as BMP;
  - `NTR_EXIT_FRAME` quits after N frames;
  - `NTR_WINDOW_SHOT=frame:path` saves the whole window at that frame as BMP, with what is drawn over the game
    (the achievement notice, for example);
  - `NTR_TOUCH_HOLD=a,r,start,ff,up-right` holds those touch controls (phone layout) with fingers that never lift, to picture their pressed look; `hide` hides them by hand (only the handle stays), a name ending in `-tap` (`ff-tap`) is lifted ten frames later; `NTR_TOUCH_CLOCK=frames` counts `[touch] autohide` in frames (60 a second) instead of time;
  - `NTR_MENU_SHOT=frame:path` opens the pause menu at that frame, saves it as PNG a few frames later and quits; `NTR_UI_PAGE` (states, achievements, display, sound, controls, controls-gamepad, general, mods, or `caller:N` for the N-th page the game adds: 0 achievements, then Match and Speedrun when they are shown) picks the page and `NTR_UI_MOD` a mod's options; `NTR_MENU_SHOT_AFTER=n` saves the n-th frame of the menu instead of the 8th
  - `NTR_VIRTUAL_PAD=[type,]first-last:button;...` plugs an SDL virtual gamepad (type `ps5`, `xboxone`...); a range written `m20-20` counts frames of the pause menu, so tests can drive the menu with a gamepad
  - `NTR_STATE_SAVE=N` / `NTR_STATE_LOAD=N` save to / load from savestate slot 1 at frame N;
  - `NTR_STATE_VERIFY=1` captures the state again right after each slot load and compares it byte for byte with the file: `[state] roundtrip identical`, or one `[state] roundtrip:` line per section that differs (bytes, first offset). A state loaded and saved again must be the same bytes (rewind, replays and tests rely on it; `test_ie2_savestate_roundtrip.py`). Each save also logs `[state] machine hash`: the state without the fibers' host stacks, whose dead slots keep host addresses that change with each process (ASLR), so two processes replaying the same state with the same input compare by it;
  - `NTR_SPEEDRUN_FILE=path` writes the speedrun timer's splits file there instead of `speedrun/<stem>.json`;
    `NTR_STATS_LOG=n` logs a `[stats]` line every n frames of a match; `NTR_STATS_CARD=frame` brings up the match
    statistics card at that frame ([`SPEEDRUN-STATS.md`](../features/SPEEDRUN-STATS.md));
  - `NTR_REWIND=first-last` holds rewind over those frames (rewind is on even without a window);
  - `NTR_FAST_FORWARD=first-last` holds fast forward over those frames (it only changes the pace of a window).
  - `NTR_LIGHT_FRAMES=first-last` makes those frames light, as a window catching up does when the 3D resolution is
    too high for the processor: 3D at native size, no enlarged picture (see [`PERFORMANCE.md`](../graphics/PERFORMANCE.md));
  - `NTR_REQUIRE_ASAN=1` makes sanitizer C++ unit tests (`test_cpp_units.py`, `test_vram_cache.py`) fail instead of
    skipping when AddressSanitizer / UndefinedBehaviorSanitizer is unavailable (enabled in the `asan-ubsan` CI job in
    `.github/workflows/tests.yml`).
- **Debugging:**
  - `NTR_LOG_IRQ`, `NTR_LOG_THREAD`, `NTR_LOG_CARD`, `NTR_DUMP_SND` (each SND command and SND alarm, with `@` and the output sample it happens at, 32728 per second), `NTR_LOG_MUSIC` (each music track and sound bank the game plays, by name: the names of music mods), `NTR_LOG_TP`, `NTR_LOG_3D`
    (polygons, GX `BOX_TEST` and `Sprite3D_IsOnScreen` widescreen stats every 60 buffer swaps);
  - `NTR_LOG_DETAIL` / `NTR_DIAGNOSTIC` (also enabled when `NTR_PACING_LOG` is set): record raw `SDL_GetError()` details for non-fatal fallback paths (`host.cpp` via `log_detail`, `ui.cpp`, `gpu3d.cpp`), kept off by default so normal session logs stay free of RecompLauncher Troubleshoot false positives;
  - `NTR_PEEK=address:size` prints game memory every frame;
  - `NTR_WATCH=address:size,...` (hex address, size in bytes; any build) logs who reads and writes that RAM:
    `[watch] R16 020E8954 = 0708 lr 0210A3B4`, once per access, address and `lr`, with the counts when the game
    quits. `lr` is the return address of the guest function doing the access (the caller of a small getter), to look
    up in the generated code (`build/recomp-<game>/gen`); a function that uses `r14` for something else shows a
    meaningless `lr`. Only the 4 KiB pages of the range are slowed. This is how the readers of a table copied in
    memory (a match's rule, `docs/modding/IE2-DATA.md`) are found;
  - `NTR_MATCH_DIFFICULTY=normal|hard|expert` takes priority over `[game] match_difficulty`, and
    `NTR_MATCH_TUNING=pressers,markers,gap,chasers,runners,percent` replaces the tuning of hard and expert, to
    measure variants with the match bot ([`MATCH-AI.md`](../modding/MATCH-AI.md)); `NTR_MATCH_DECISIONS=1` turns on
    the rivals' decisions (off by default), `NTR_MATCH_SHOTS` and `NTR_MATCH_PASSES` tune them, `NTR_MATCH_LOG=1` logs each one;
  - `NTR_POKE=first-last:address=byte;...` (hex address and byte) writes that byte every frame of the range, to test a
    hypothesis without recompiling;
  - `NTR_NATIVE_VIDEO=1` plays the Mobiclip videos of IE1 and IE2 with the decoder translated ahead of time (a whole
    code blob in one function, `recompiler/src/translate.cpp`) instead of the interpreter (`interp.cpp`), about ten times
    faster for the same pictures. Off by default. `[blob] no translation at <address>` in the log: a jump the translator
    did not foresee, that went on in the interpreter (none in the videos of the French cartridges). What reads the
    registers from outside while it runs (`lr` of a memory watch, a crash report) sees them as of its last wait: leave it off for that;
  - `NTR_3D_SHARE_SMALL=0` never shares a 3D picture of the DS's size between the processor's cores, `1` does from 64 polygons on; by default a phone
    does as `1`, a PC for the heavy ones only (`PERFORMANCE.md`);
  - `NTR_KEEP_3D=0` draws the 3D at every frame at the DS's size, also when nothing changed; `2` draws it and compares (`PERFORMANCE.md`)
  - `NTR_NATIVE_2D=1` (the default on Android; 0: off) leaves the 2D that did not change since the last frame as it is instead of drawing it again
    (`runtime/src/kept_2d.h`, [`PERFORMANCE.md`](../graphics/PERFORMANCE.md)). Off by default elsewhere, and with `NTR_WATCH`. With the
    graphics card's 3D, only the changed lines are sent to the card. `=2` draws all and compares: `[2d] kept ...: not what
    is drawn` in the log is a bug;
  - `NTR_PROFILE=start-end` (only in the `--trace` build) counts the functions called in those frames.
  - `NTR_TRACE_AT=address` (hex, only in the `--trace` build) prints, the first time that guest function is entered,
    the 256 functions entered before it, the registers and the top of the stack; with `NTR_TRACE_FROM=frame`, the first
    time from that frame on. `NTR_TRACE_LOG=address,address,...` (same build) logs every entry of those functions
    with the frame, the caller and r0-r3. A read from unmapped memory also prints
    the function that made it (and, in the `--trace` build, the functions before it, once).
