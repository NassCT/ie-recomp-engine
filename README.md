# IE Recomp engine: Inazuma Eleven 2 and Inazuma Eleven

**English** · [Français](README.fr.md) · [Italiano](docs/lang/README.it.md) · [日本語](docs/lang/README.ja.md)

<p align="center">
  <img src="docs/media/compare-field-ds.png" width="200" alt="Ehime's west street on the DS: the map on the top screen, the 3D town on the bottom one, at the DS's resolution">
  <img src="docs/media/compare-field-recomp.webp" width="533" alt="The same moment in IE Recomp: a sharp 3D town filling a 16:9 window, the map in a corner">
  <br><sub><b>Left:</b> the DS (×1, both screens as on the console). <b>Right:</b> the same frame in the port: 3D ×4, SMAA, HD text, widescreen 16:9.</sub>
</p>

A native PC port of **Inazuma Eleven 2** (Tempête de Feu / Firestorm and Tempête de Glace / Blizzard) and
**Inazuma Eleven** (Nintendo DS) by **static recompilation**: the game's ARM code is translated to C++ and compiled for
the PC, and the DS hardware it used (2D and 3D graphics, sound, touch screen, cartridge, ARM7) is reimplemented around
it. No emulator.

**To play, get the launcher: [IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest).** It downloads this
engine's kit, checks your dump and compiles the game on your PC.

> [!IMPORTANT]
> **The game is not included.** The repository and the kit carry no game data and no game code: the launcher
> prepares and compiles the game on the player's PC from a dump of **their own** cartridge. This is a non-profit
> fan project with no affiliation to LEVEL-5 or Nintendo.

<p align="center">
  <img src="docs/media/compare-match-ds.png" width="200" alt="A special move in a match against Epsilon on the DS">
  <img src="docs/media/compare-match-recomp.webp" width="533" alt="The same special move in the port, sharp 3D in a 16:9 window">
  <br><sub>A special move in a match ("Pluie de météores", French cartridge), DS and port, same frame.</sub>
</p>

## What the port adds

- 3D at 1× to 10× the DS resolution (or Auto, default ×2) with a built-in performance benchmark (`--benchmark` or pause menu), smooth textures, anti-aliasing (FXAA, SMAA) and AMD FSR 1 with the GPU renderers; optional 30 fps display cap (at full 60 Hz game speed) for frame generation tools.
- Four screen layouts (stacked, side by side, single screen, hybrid), an optional second independent window for the bottom screen, and a single widescreen setting (Auto by default, 16:10, 16:9, 21:9 or Off) that widens the 3D and shows the other screen as a picture in picture the mouse moves and resizes.
- 6 savestates, rewind, fast-forward and auto-A.
- Keyboard, mouse on the touch screen and controllers (a stylus cursor on the right stick, so a controller alone plays
  the matches), all remappable; a pause menu in English (default), French, Italian or Japanese.
- Local achievements per save (with RecompLauncher achievements bridge), Discord Rich Presence (always on), and a session log with an exact replay for bug reports (F8).
- Mods as folders or `.zip` files, as BPS patches with no game data ([`MODS.md`](docs/modding/MODS.md)); the
  `TexteHD` (`TexteHD-en` on European IE2) mod ("HD text (choose a font)") draws the game's text again at the window's resolution with a font
  picked in its options; by default it replaces nothing.

<p align="center">
  <img src="docs/media/widescreen-21-9.webp" width="740" alt="Ehime in the 21:9 ultrawide layout: the 3D widened, the map in a corner">
  <br><sub>Widescreen 21:9 (experimental).</sub>
</p>

> [!NOTE]
> **Limits.** The 3D rasterizer runs on the processor in 16-row horizontal strips (1 to 4 threads automatically, up to 16 with `NTR_3D_THREADS`); its cost grows with the square of the scale
> (about 4 ms a frame at ×1 and 11 ms at ×4 on the developer's PC), so ×6 and above need a strong CPU. SMAA, FXAA and
> FSR 1 need the SDL_GPU renderer (Vulkan or Direct3D 12) and smooth the 3D only; smooth textures, interpolation, HD
> text and HD textures need a scale above 1. Widescreen widens engine A's 3D and GX `BOX_TEST` culling: the 2D stays 4:3 in the middle,
> objects culled directly in ARM code outside `BOX_TEST` can still pop in at the sides, screens with no
> 3D stay 4:3 and matches were not checked closely. Details: [`GRAPHICS.md`](docs/graphics/GRAPHICS.md).

## Accepted dumps

| Game | Code | Progress | SHA-1 of the `.nds` |
|---|---|---|---|
| Inazuma Eleven 2 - Tempête de Feu (France) | `BEEF` | 100 % (story + post-game) | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 - Tempête de Glace (France) | `BEBF` | 100 % (story + post-game) | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven 2: Firestorm (Europe, English) | `BEEP` | ~10 % tested | `e4fc850fb5e574d5cce7b33ea333a4851eaea061` |
| Inazuma Eleven 2: Blizzard (Europe, English) | `BEBP` | ~10 % tested | `18f2efd017f9e17779dbbb2c6834fd5e46b7459c` |
| Inazuma Eleven (France) | `YEEF` | 100 % (story + post-game) | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven (Europe, English) | `YEEP` | ~5 % tested | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven (Italy) | `YEEI` | ~5 % tested | `c9208e3548a690bf74a481c4eaad61277fe862e5` |

Only these unmodified dumps are accepted (`config/<game>/dumps.json`, with each cartridge's `region` and `languages`).
*Progress*: how much of the game has been played on that cartridge; "tested" versions run the same program as a 100 % one.
The French IE2 cartridges (`ie2fr`) are the most tested ones; the European IE2 cartridges hold English only (`ie2en`, files
`ie2firestorm-en.*` and `ie2blizzard-en.*`); each European IE1 cartridge has its own language (`ie1`, `ie1en`, `ie1it`).
The Japanese *イナズマイレブン* (`YEEJ`) is not supported yet: it is another build of the game
([`OVERLAYS-IE1.md`](docs/OVERLAYS-IE1.md), "The Japanese cartridge"). Each game's two versions share one executable:
the content (Nelly or Silvia, version-only players, videos, ending pictures) comes from the player's cartridge.

Other languages: [Français](README.fr.md), [Italiano](docs/lang/README.it.md), [日本語](docs/lang/README.ja.md).

<a id="controls"></a>
<details>
<summary><b>Controls</b></summary>

Keys are bound by their place on the keyboard: on a French (AZERTY) keyboard they read as below, on a QWERTY
keyboard the same places are W A S D, Q E and Z X C V.

| DS | Keyboard (AZERTY labels) | Controller |
|---|---|---|
| D-pad | Z Q S D or the arrow keys | D-pad or left stick |
| A / B / X / Y | V / C / X / W | buttons by position, as on a Nintendo controller |
| L / R | A / E | shoulders |
| Start / Select | Enter / Shift or Backspace | Start / Back |
| Touch screen | mouse on the bottom screen | right stick moves a cursor; left stick click holds the stylus down (drag), right stick click taps |

Pause menu: Esc. Fast-forward: Tab (hold) or F2. Auto-A: F (hold) or F3. Savestates: F5 save, F9 load, F6 and F7
pick the slot. Rewind: R (hold). Pause: P. Swap the screens: F4. Mark a problem in the log: F8. Fullscreen: F11.
Screenshot: F12.
The controller's stylus cursor (stick, speed, acceleration) is in the pause menu's Controls page.
Everything can be changed in `ie2firestorm.ini`, the launcher or the pause menu.

</details>

## Building

The engine takes more than one game (`config/<game>`, `runtime/src/known_dumps_<game>.h`, `runtime/src/game_<game>.h`);
every game is built from the same tree (`--game ie1en`) and the kit holds them all.

<details>
<summary><b>Build steps</b></summary>

Requirements: Python 3.12+, CMake 3.28+, Ninja, a C++20 compiler (GCC or Clang; MinGW-w64 / llvm-mingw on Windows) and SDL3, plus the retail dump.

```sh
python3 tools/extract.py retail.nds        # once: checks the dump, writes build/ie2fr.pak
python3 tools/build.py                     # recompiles and builds build/cmake-rel-ie2fr/game/ie2
./build/cmake-rel-ie2fr/game/ie2
python3 -m unittest discover -s tools/tests -t tools   # tests (no ROM needed)
```

Windows builds, the kit, static analysis and the environment variables used for testing:
[`docs/development/DEVELOPMENT.md`](docs/development/DEVELOPMENT.md).

</details>

## Documentation

| Document | Contents |
|---|---|
| [Development](docs/development/DEVELOPMENT.md) | repository layout, building, the kit, static analysis, settings, logs and environment variables |
| [Android](docs/development/ANDROID.md) | single Android host app (`io.github.nassct.ierecomp`), `.iemod` game modules, phone layout and touch controls |
| [Match bot](docs/development/BOT.md) | setting up and running the headless match bot |
| [Mods](docs/modding/MODS.md) | the mod format, BPS patches, HD text and textures, tools |
| [IE2's text](docs/modding/IE2-TEXT.md), [data](docs/modding/IE2-DATA.md) and [save](docs/modding/IE2-SAVE.md); [IE1's data](docs/modding/IE1-DATA.md) and [save](docs/modding/IE1-SAVE.md) | translating the game, exporting players, techniques, teams and items as JSON, and reading/editing save files |
| [Graphics](docs/graphics/GRAPHICS.md) & [Performance](docs/graphics/PERFORMANCE.md) | GPU renderers, anti-aliasing, upscalers, widescreen, frame pacing and automatic 3D resolution |
| [The IE2 port](docs/ie2/README.md) | technical report, build notes, the French interface (in French) |
| [Changelog](CHANGELOG.md) | what changed (in French) |

## Contributing

- Never commit ROMs, dumps, extracted files, saves or pieces of the game's code (`.gitignore` blocks the common
  cases). Mods go in as `.bps` patches.
- Run the tests (`python3 -m unittest discover -s tools/tests -t tools`) before a pull request.
- Branches: `main` is the public engine (releases); `dev` is the integration branch, with every game, that the
  owner tests; topic branches are merged into `dev` when stable. Pull requests go
  to `dev` ([`DEVELOPMENT.md`](docs/development/DEVELOPMENT.md#branches)).

## Credits

- [ds-decomp](https://github.com/AetiasHax/ds-decomp) (Aetias): the function map (`config/ie2fr/dsd`); `dsd`
  still ships in the kit for older launchers (its DS Protect decryption: credit to taxicat1).
- [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui),
  [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), [SMAA](https://www.iryoku.com/smaa/),
  [AMD FidelityFX FSR 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) and the fonts of the interface and
  of `TexteHD` (SIL Open Font License). Their licences ship in the kit's `licenses/` or next to the files.
- [Ghidra](https://github.com/NationalSecurityAgency/ghidra), for static analysis.
- [FFCCEOT-Recomp](https://github.com/JonathanDC64/FFCCEOT-Recomp), a static recompilation of a DS game, and
  [melonDS](https://github.com/melonDS-emu/melonDS) and [GBATEK](https://problemkaputt.de/gbatek.htm) for the
  hardware.
- Thanks to matheus2x, whose Inazuma Eleven 3 port was the starting point of this project.

## Legal notice

The engine's code is under the [MIT License](LICENSE) (it started from matheus2x's MIT-licensed port, whose copyright line is kept). Third-party components keep their own licences (see above). The screenshots in `docs/media/` show LEVEL-5's game.

*Inazuma Eleven* and its characters belong to LEVEL-5 Inc. You need a legitimate copy of the game to play. The
generated `.pak` files and game executables (such as `ie2firestorm.pak` and `ie2.exe`) contain the game's data and code: they are for personal use only and must not
be distributed.
