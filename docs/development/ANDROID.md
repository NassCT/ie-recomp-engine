# Android (roadmap 2.7.e, preview)

The game runs on Android phones and tablets (Android 7.0 or later, 64-bit ARM). No game code
and no game data are ever distributed: the app is made **on the player's PC** from their own
cartridge, exactly like the PC game (study `docs/etudes/2026-12-06-android.md` of
ie-recomp-projet, option A), then copied by the player to their phone.

## How the app is made

| Part | Where it comes from |
|---|---|
| `runtime.apk`: SDL3's Java side (`SDLActivity`), `libSDL3.so`, the manifest, the icon; no game | built by Gradle from `android/` on the release runner (`tools/android.py template`), shipped in the kit's Android add-on |
| `lib/arm64-v8a/libmain.so`: the runtime and the game's generated C++ | compiled on the player's PC with Android's NDK (the launcher downloads it once the player has accepted its licence) |
| `assets/game/<stem>.pak`, `assets/game/achievements/` | the player's own data package, made from their cartridge |
| the signature (APK Signature Scheme v2, ECDSA P-256) | a key made on the player's PC and kept there, never in a repository |

The launcher (IE Recomp, `src-tauri/src/android.rs` and `apk.rs`) does all of it for players:
Settings › Android. `tools/android.py` is the developers' way:

```sh
python3 tools/android.py sdl                    # SDL's Android archive -> build/android/sdl3/ (a prefix)
python3 tools/android.py template               # build/android/runtime.apk (Android SDK + Gradle)
python3 tools/android.py build --game ie2fr     # libmain.so with the NDK in ANDROID_NDK_HOME
python3 tools/android.py package --game ie2fr   # aligned APK, signed with apksigner and a key of
                                                # build/android/ (made with keytool)
```

The SDK and the NDK are not installed by the tool: their licence is accepted by whoever installs
them. The `Android` workflow (`.github/workflows/android.yml`, public repository only) builds the
runtime APK, compiles the runtime with the runner's NDK and makes the add-on as an artifact; the
release adds the add-on (`ie-recomp-kit-<version>-android.zip`, `tools/release.py --platform
android`) when the repository variable `ANDROID_KIT` is `true`.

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

The NDK is pinned (r29, sizes and SHA-1 from Android's repository). The launcher compiles with
`clang++ --target=aarch64-linux-android24 -fPIC -fno-stack-protector`, the generated code at
`-O1`, the rest at `-O2`, and links `-shared -lSDL3 -landroid -llog -static-libstdc++
-Wl,-z,max-page-size=16384` (16 KiB pages, as Android 15 devices may use).

## On the phone

- **Files**: `host_base_path()` is the app's folder on the shared storage,
  `Android/data/io.github.nassct.ierecomp/files/` (a PC sees it over USB, so saves can be copied
  in and out), or the internal one when the shared storage is not writable. The settings file,
  `saves/`, `savestates/` and `mods/` live there as on a PC.
- **The data package**: the APK carries it under `assets/game/`; on the first launch (and after
  an update that changes it) `host_unpack_bundle` (`runtime/src/android.cpp`, `bundle.cpp`) copies
  it to the app's folder, where the game reads it as on a PC. A stamp (`.bundle`) skips the copy
  when nothing changed.
- **Renderer**: Auto takes SDL's default (OpenGL ES 2); Vulkan can be chosen in the menu.
- **Sound**: SDL's audio (AAudio, or OpenSL ES on older phones).
- **Settings**: the first settings file of a phone uses `layout = phone` and `resolution_3d = 1`
  (`config.cpp`, `for_version`); the rest are the PC's defaults (decided by the owner on
  2026-12-10). Full screen always.
- **Background**: when the app goes to the background (home button, a call), the game pauses its
  sound, flushes the save card and the achievements and takes a savestate in slot 0 (`[game]
  suspend_state`, on by default). If Android closes the app while it is away, the next launch
  starts again from that state (« Back where you left off ») and deletes it; a state of another
  build is dropped. Back from the background, the state is deleted and the game goes on.
- **Back button**: opens and closes the pause menu.

### Savestates and a moving library

Android loads `libmain.so` at a different address on every launch, and a savestate holds the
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

Tests: `tools/tests/test_android.py` (layouts and fingers, hiding by hand, the face buttons'
diamond and the autohide timing, `tools/tests/cpp/touch_pad_test.cpp`; APK alignment of
`tools/android.py`), `tools/tests/test_ie2_android.py` (savestates across a moved image, the phone
layout drawn, fast forward left on after a tap, A's letter centred, faded out by `autohide`, only
the handle when hidden by hand).

## Not done yet

- Never run on a real phone: the first test is the owner's (see the journal).
- One app id (`io.github.nassct.ierecomp`) for every game and version: one version per phone.
- The first launch copies the data package (about 260 MB) with no picture on screen yet.
- No storage-access dialog to import a save from elsewhere: saves are copied over USB into
  `Android/data/io.github.nassct.ierecomp/files/saves/`.
- Mods: copied the same way into `mods/`; nothing in the app to install them.
