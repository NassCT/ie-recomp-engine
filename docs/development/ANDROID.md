# Android (roadmap 2.7.e, decision 0010)

IE Recomp on Android is a **single signed host application** (`io.github.nassct.ierecomp`) that
bundles the mobile launcher UI, SDL3, and a game-free native module loader
(`libie_recomp_host.so`) — with **no game code and no game data**.

Each game (all 13 verified DS cartridges across IE1 FR/EN/IT/ES/JP and IE2 FR/EN/IT/ES Firestorm & Blizzard) is compiled **on the player's PC**
from their own cartridge into a private **game module** (`.iemod` archive) containing its
shared library (`libie1.so`, `libie2.so`, ...), its data package, achievements and a verified
`module.json` manifest. The player imports modules into the single host app (via Android's
Storage Access Framework; Wi-Fi QR transfer follows in the launcher), which stores them inside
its private directory, marks every `.so` read-only (Android 14+ safer dynamic code loading) and
loads them dynamically inside an isolated, non-exported `:game` process.

Standalone per-game launcher intents are never exported: game modules declare
`NTR_MODULE_FLAG_HOST_ONLY` / `host_only: true` and refuse to run outside
`io.github.nassct.ierecomp`.

## Architecture (decision 0010)

| Part | Role |
|---|---|
| Host app (`android/`, `io.github.nassct.ierecomp`) | Single exported `LauncherActivity` (game library picker, `.iemod` / `.zip` / `.so` module installer, trust-on-first-use PC key pinning) + non-exported `GameActivity` (`android:process=":game"`, extends `SDLActivity`). Holds `libSDL3.so` and `libie_recomp_host.so`, never any game code or data. |
| Native host loader (`android/host/host_loader.cpp` -> `libie_recomp_host.so`) | Invoked by `GameActivity` (`ntr_android_host_main`). Re-validates `module.json`, path containment, read-only permissions and SHA-256, `dlopen()`s the game's `.so`, checks ABI v1 + engine version + `NTR_MODULE_FLAG_HOST_ONLY`, and calls `ntr_module_run(&host_ctx)`. |
| C Module ABI (`runtime/include/ntr/module_abi.h`) | Pure C contract (`NTR_MODULE_ABI_VERSION = 1`, `NTR_MODULE_MAGIC = 0x4D52544E`) exporting `ntr_module_describe()` and `ntr_module_run(const NtrHostContext*)`. |
| C++ Module loader (`runtime/include/ntr/module_loader.h`, `runtime/src/module_loader.cpp`) | Portable `module.json` parser/validator, `.iemod`/`.zip` installer, SHA-256 verifier, read-only permission enforcer and RAII `DynamicGameModule` (`dlopen`/`dlsym`). Unit-tested directly on Linux x86_64. |
| Game module (`lib/arm64-v8a/lib<stem>.so` + `module.json` + `game/<stem>.pak` + `game/achievements/`) | Compiled on the player's PC with the Android NDK (`-DNTR_ANDROID_MODULE=ON`, default on Android) and packaged as `<stem>.iemod`. |
| Transitional fallback APK (`tools/android.py package`, `-DNTR_ANDROID_MODULE=OFF`) | Kept during transition per decision 0010 item 4; packages `libmain.so` and `assets/game/` into a locally signed APK. |

## Developer commands (`tools/android.py`)

```sh
python3 tools/android.py sdl                    # SDL's Android archive -> build/android/sdl3/
python3 tools/android.py host                   # libie_recomp_host.so (game-free host loader, NDK)
python3 tools/android.py template               # build/android/runtime.apk (single host app, SDK + Gradle)
python3 tools/android.py build --game ie2fr     # libie2.so game module with ANDROID_NDK_HOME
python3 tools/android.py module --game ie2fr    # build/android/ie2firestorm.iemod (verified manifest + SHA-256)
```

For the transitional fallback APK:

```sh
python3 tools/android.py build --game ie2fr --legacy-apk
python3 tools/android.py package --game ie2fr
```

Nothing here accepts a licence: the Android SDK and NDK must already be installed by whoever
uses them (the licence is theirs to accept). The `Android` workflow
(`.github/workflows/android.yml`, public repository only) builds the host APK, compiles the
runtime and `ie-recomp-host` for arm64 with the runner's NDK, and stages the Android add-on
(`ie-recomp-kit-<version>-android.zip`, `tools/release.py --platform android`) when `ANDROID_KIT`
is `true`. `tools/check_package.py --android` verifies both the standalone `build/android/runtime.apk`
and the Android add-on archive (including its nested `runtime.apk`, refusing any `assets/game/`,
`.iemod`, `module.json`, `libie*.so` other than `libie_recomp_host.so`, or `libmain.so`) in both
`android.yml` and `release.yml`.

## Module bundle format (`.iemod`)

A `.iemod` file is a standard ZIP archive with:

- `module.json`: `format_version` (`1`), `abi_version` (`1`), `host_only` (`true`),
  `engine_version` (must match the host app's `VERSION`), `sdl_version`, `abi` (`arm64-v8a`),
  `module_id` (`ie1`, `ie2firestorm`, `ie2blizzard`, ...), `game_id`, `game_code`, `region`,
  `languages`, `title`, optional `subtitle`, `library` (`lib/arm64-v8a/lib<stem>.so`),
  `library_sha256`, `pak` (`game/<stem>.pak`), `pak_sha256`, optional `achievements`, and
  optional `signer_fingerprint` / `signature` (player PC signing key fingerprint, pinned on
  first import).
- `lib/arm64-v8a/lib<stem>.so` (stored uncompressed).
- `game/<stem>.pak` (stored uncompressed) and `game/achievements/...`.

## The add-on

```text
ie-recomp-kit/
  version.txt
  android/runtime.apk
  android/sdl3/include/, android/sdl3/lib/libSDL3.so    (arm64-v8a)
  android/ndk.txt          revision=29.0.14206865, dir=android-ndk-r29, api=24, sdl3=3.4.18,
                           <host>=<url> <size> <sha1> for windows, linux and macos
  android/ndk-license.txt  the licence the player reads and accepts (Android's repository2-3.xml)
  licenses/SDL3.txt
```

The NDK is pinned (r29, sizes and SHA-1 from Android's repository). Game modules compile with
`clang++ --target=aarch64-linux-android24 -fPIC -fno-stack-protector -DNTR_ANDROID_MODULE=1`,
the generated code at `-O1`, the rest at `-O2`, and link `-shared -lSDL3 -landroid -llog
-static-libstdc++ -Wl,-soname,lib<stem>.so -Wl,-z,max-page-size=16384` (16 KiB pages, as
Android 15 devices may use).

## On the phone

- **Private storage layout**: inside `Context.getFilesDir()`, `modules/<module_id>/` stores the
  unpacked module (with `lib<stem>.so` marked read-only) and `data/<module_id>/` stores the
  player's settings (`.ini`), `saves/`, `savestates/`, `mods/` and `logs/`. Updating or
  removing a module keeps `data/<module_id>/` intact so player saves are preserved. Orphaned
  `.staging-*` and `.backup-*` directories from interrupted imports are cleaned automatically on
  startup.
- **Host launcher comfort**: `LauncherActivity` uses the glass-navy theme (`#050B1E` / `#0E1A3A`),
  adapts seamlessly between portrait (1 column) and landscape (2-column grid) without aborting an
  in-progress import or backup export, respects Android 15 (`targetSdk 35`) system bar insets,
  provides accessible `contentDescription` labels and gamepad focus, and localizes all strings
  and import/launch error messages into all 6 project languages (`en`, `fr`, `it`, `ja`, `es`,
  `de`).
- **Cartridge titles & Preview tag**: `GameCatalog` always displays each cartridge's authentic
  original title, adds the translated edition name underneath as a muted subtitle when it differs
  from the original title, always displays the localized `Region · Language` badge, never mixes
  Firestorm and Blizzard, and keeps Japanese IE1 (`YEEJ`) marked as `Preview` (`Q2=B`).
- **Save backups (SAF)**: `SaveBackupManager` inspects `data/<module_id>/saves/` and lets the
  player export a verified `.zip` backup (saves + optional `.ini` + `backup_info.json`) via
  Android's Storage Access Framework (`ACTION_CREATE_DOCUMENT`), requiring zero broad storage
  permissions.
- **Renderer**: Auto takes SDL's default (OpenGL ES 2); Vulkan can be chosen in the menu.
- **Sound**: SDL's audio (AAudio, or OpenSL ES on older phones).
- **Settings**: `GameLaunchConfig` (atomic `.ini.tmp` + rename write) and
  `config_set_mobile_defaults` preserve `layout = phone`, `phone_screens = auto`,
  `resolution_3d = 1`, `[touch] controls = auto` and `[game] suspend_state = true` without
  overwriting an existing player `.ini`. Full screen always (`widescreen` and `second_window` do
  not apply in the phone layout). `GameActivity` keeps the screen awake (`FLAG_KEEP_SCREEN_ON`)
  during active sessions for Bluetooth/USB gamepad comfort.
- **Background & Quick-resume safety**: when the app goes to the background (home button, a call),
  the game pauses its sound, flushes the save card and the achievements and takes a savestate in
  slot 0 (`[game] suspend_state`, on by default). If Android closes the app while it is away, the
  next launch starts again from that state ("Back where you left off") and deletes it; a state of
  another build is dropped. Upgrading a module automatically clears stale slot-0 states while
  leaving `.sav` saves and manual slots 1–9 untouched, and the Manage dialog also lets the player
  clear slot 0 manually if needed. Back from the background, the state is deleted and the game
  goes on.
- **Back button**: opens and closes the pause menu.

### Savestates and a moving library

Android loads `lib<stem>.so` at a different address on every launch, and a savestate holds the
fiber stacks, full of return addresses into the game's code. `runtime/src/fiber.cpp` therefore
records where the game's image was (`fiber_image_base`, and the image's size from
`dl_iterate_phdr`) and, when a state is loaded into an image that moved, adds the distance to
every stack word that pointed into the old image (`relocate_into_image`). Values that only look
like such a pointer would be moved too; none was seen, and the savestate fingerprint compares the
code's offsets so a state of another build is refused as before. On the PC the game is linked at
a fixed address (`-no-pie`), so nothing moves; `-DNTR_PIE=ON` builds it position-independent to
test this on the PC (`tools/tests/test_ie2_android.py`: a state saved in one run loads in a
second run, the image elsewhere, and shows the same pictures 300 and 600 frames later).

## The phone layout and the touch controls

`layout = phone` (`runtime/src/touch_pad.h`, drawn and read in `host.cpp`):

- **Upright**: both screens stacked at the full width at the top, the touch controls below them.
  A phone too short for that (a tablet) keeps the screens as large as they fit and draws the
  controls over them.
- **Lying flat**: side by side for a controller; with the touch controls, stacked in the middle
  with the controls beside them, so they never cover the bottom screen. `[video] phone_screens`
  (`auto`, `stacked`, `side-by-side`) and the button with two squares change it.
- **Touch controls** (`[touch] controls = auto | on | off`, `opacity`, `size`, `autohide`):
  cross, A B X Y, L R, START SELECT, the menu (three bars), the layout (two squares), fast
  forward and the eye. Auto shows them while no controller is connected. Several fingers at
  once; a finger on the bottom screen is the stylus.
  - Fast forward is a switch: one tap turns it on (the button stays lit), the next turns it off.
  - `autohide` (seconds, 0 to 60, default 5, 0 = never): the controls fade out after that long
    without a touch and come back at the next touch anywhere. That touch only brings them back,
    except on the bottom screen, where it is the stylus as always. A finger held on a control
    keeps them shown.
  - The eye hides them by hand (in a match, say): only a small faint handle stays at its place,
    and a tap on it brings them back.
- The pause menu's Display page shows these settings on Android instead of the PC's window rows
  (touch controls, opacity, size and "Hide after", each with its help sentence).

`NTR_WINDOW_SIZE=405x900` opens a window of that size on the PC to look at it:

```sh
printf '[video]\nlayout = phone\n[touch]\ncontrols = on\n' > /tmp/phone.ini
NTR_CONFIG=/tmp/phone.ini NTR_WINDOW_SIZE=405x900 build/cmake-rel-ie2fr/game/ie2
```

## Compiling a game on the phone (decision 0015, in progress)

The goal: the phone prepares the game from the player's cartridge file, without a PC. What the
phone will run is developed and tested here on a PC first. Nothing of this has run on a phone yet.

- `ntr-recomp --emit-c [--routines-per-file <n>] <manifest.tsv> <output dir>` writes the game in C
  instead of C++ (`<module>_<n>.c`, `registry.c`). The translation is the same text, rewritten by
  `recompiler/src/to_c.cpp`: the phone's compiler needs no C++ library, and not even a C one,
  since the only header is `runtime/include/ntr/guest_c.h`. That header calls the runtime by its
  C++ symbols, so the runtime does not change and does not know which language the game was
  written in. A file declares only what it calls and holds 100 routines (400 in C++).
- `ntr-recomp extract` reads the cartridge file piece by piece: 15 MiB of memory for a 256 MiB
  file, where it used to load all of it.
- To build a game for the PC from the C code, point CMake at that folder:
  `-DNTR_GENERATED_DIR=<output dir>`.

Measured on IE1 (14 101 routines, clang 18 for x86-64, `-O1 -fPIC`, four files at once): the C
code takes as much processor time as the C++ code (about 300 s), because nearly all of it goes
into optimising; the largest compiler process takes 140 MiB instead of 242, mostly thanks to the
smaller files. For Android's arm64 target the C code takes 229 s, and 187 MiB at most.

Tests: `tools/tests/test_recomp_c.py` (same behaviour as the C++ code on random routines, same
layouts, native hooks), `test_recomp_diff.py` (C and C++ against the interpreter).

## Automated tests (runnable on Linux without an Android SDK)

- `tools/tests/test_android.py`:
  - `TouchPadTest` (`tools/tests/cpp/touch_pad_test.cpp`): phone layouts, finger routing, manual hide, face button diamond and autohide timing.
  - `ModuleAbiLoaderCppTest` (`tools/tests/cpp/module_loader_test.cpp`): compiles real Linux x86_64 test modules (`libie1.so`, `libie2.so`, negative ABI/magic/engine/standalone/missing-symbol modules) and `libie_recomp_host.so`, installs `.iemod` bundles, verifies read-only permissions, SHA-256, `dlopen`/`dlsym`, `ntr_module_describe` / `ntr_module_run` and mobile config defaults.
  - `ModulePackagingTest`: `.iemod` packaging and verification across all 9 DS engine configs (13 verified cartridge variants).
  - `AndroidManifestAndGradleTest`: enforces single exported `LauncherActivity` (with rotation `configChanges` and zero broad storage permissions), non-exported `:game` `GameActivity` with zero intent-filters, Gradle/ABI pin agreement, theme color alignment, and RecompLauncher info-log hygiene.
  - `AndroidJavaBridgeTest` (`tools/tests/java/AndroidModuleHostTest.java`): runs pure Java 8 JVM tests on `ModuleManifest`, `GameLaunchConfig`, `ModuleStore`, `GameCatalog`, `ModuleError` and `SaveBackupManager` against Python-packed `.iemod` bundles, and compile-verifies all host Java sources (`LauncherActivity`, `GameActivity`, `ModuleBridge`, etc.) with `javac --release 8 -Xlint:all -Werror`.
  - `AndroidStringResourcesTest`: validates all 6 Android string resource files (`en`, `fr`, `it`, `ja`, `es`, `de`) for 100% key parity, printf specifier parity, Android quote escaping, glossary cartridge titles and Preview badges, and exact reference coverage.
  - `ApkPackingTest`: legacy transition APK alignment and version stem checks.
- `tools/tests/test_ie2_android.py`: savestates across a moved image (`-DNTR_PIE=ON`), phone layout rendering and touch controls.

## Not done yet

- Real device test of the single host APK (`LauncherActivity` -> `.iemod` import -> `:game` `GameActivity` -> `libie_recomp_host.so` -> `libie2.so`) with Android SDK / NDK installed by the owner.
- PC launcher (Tauri 2) UI & Rust export of `.iemod` bundles and local Wi-Fi QR transfer.
- Full Tauri 2 mobile launcher WebView UI (optional evolution beyond the native `LauncherActivity` v1 host) and SAF save/mod import.
- Project signing key for releasing the single signed host APK via GitHub `releases/latest` and Obtainium.
