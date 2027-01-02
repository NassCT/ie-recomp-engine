"""Widescreen: one setting for the layout and the 3D, and the touch screen over its whole width.

[video] widescreen = auto | 16:10 | 16:9 | 21:9 | off (runtime/src/config.cpp, host.cpp
read_layout_settings) gives the window its shape and widens the 3D at once; it replaced the
wide and ultrawide layouts and their widescreen = true / false. Older files are read as the
nearest new setting (migrate_widescreen): layout = wide or ultrawide becomes 16:9 or 21:9
whatever their widescreen, a true or false under another layout becomes off. auto, the default
since 2026-12-10, picks from the display's shape (widescreen.h auto_widescreen_for_size):
21:9 from 2.05, 16:9 from 1.68, 16:10 from 1.50, off below; off without a display (headless).

Touch (host.cpp touch_reach, host_touch): in widescreen the whole picture of the bottom screen
takes the stylus (mouse, gamepad stylus, scripts), but the game only takes x from 0 to 255: the
SDK's TP_GetCalibratedPoint clamps it, and IE2's field and bag icon read it unsigned. A touch
beside the 4:3 part reaches the game at the nearest point of its border, on the same row:
the game's touch data (IE2: 0x020C44E0, x, y, touch, validity) shows x = 0 for a touch left
of the 4:3 part and the right edge for one right of it (before this, a point left of it read
as 65 500-odd and the bag icon jumped to the right edge).

Checked without the game: the defaults in both languages, the pause menu's choices, and the
standalone C++ tests (tools/tests/cpp/widescreen_test.cpp compiled against gpu3d.cpp,
wide_touch.cpp, pool.cpp and widescreen.h): widened GX BOX_TEST (0x70) and polygon clipping
across 4:3, 16:9 and 21:9 (sub-viewports, POS_TEST and CLIPMTX_RESULT untouched), widescreen
polygon headroom with DS-clamped RAM_COUNT, per-frame/savestate margin preservation, widened
touch coordinate mapping/drag clamping, gamepad stylus floor in negative left margins, and
wide_touch hooks (1-frame lag, ADC right-edge rounding 254/255, smooth drag back left,
narrowed margin fit). With the game (skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak): the setting each kind of file gives (a few frames each), and
touches far left and right on the title screen (about ten seconds). With the bot's save
build/checkpoints/story3-ehime-arrivee.sav (game data, not in git; skipped without it): the
Ehime street in 16:9, the bag icon dragged from its corner into the left widescreen columns
stops at the left border (x = 1, where the game clamps it) instead of jumping to the right one
(about forty seconds).
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "bot"))
import drive  # noqa: E402

TOUCH = 0x020C44E0  # IE2's touch data: u16 x, y, touch, validity (func_0203f1dc copies it there)
BAG_X = 0x020D4498  # the bag icon's saved place (0x020D3B60 + 0x938), clamped by the game to 1..224
SAVE = ROOT / "build" / "checkpoints" / "story3-ehime-arrivee.sav"
BOOT = "w 600;k START 6 200;k A 6 200;t 128 96 6 200;k A 6 200;k A 6 300;w 200"  # tools/regress_cases.json


def defaults(lang: str) -> str:
    text = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
    parts = text.split("kDefaultConfigFr")
    return parts[0] if lang == "en" else parts[1]


class WidescreenSettingTest(unittest.TestCase):
    def test_defaults(self):
        for lang in ("en", "fr"):
            video = defaults(lang).split("[video]")[1].split("\n[")[0]
            self.assertIn("\nwidescreen = auto\n", video, lang)
            self.assertNotIn("widescreen = false", video, lang)
            self.assertIn("\nlayout = hybrid\n", video, lang)
            layout_doc = video.split("layout = hybrid")[0].split("widescreen = auto")[1]
            self.assertNotRegex(layout_doc, r";\s+(wide|ultrawide)\s*:", lang)

    def test_pause_menu(self):
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn('"video", "widescreen", {"auto", "16:10", "16:9", "21:9", "off"}', ui)
        self.assertIn('"video", "layout", {"stacked", "side-by-side", "single", "hybrid"}', ui)
        self.assertNotIn('toggle_row(L("Widescreen 3D")', ui)


MOCK_SDL3_H = """#pragma once
#include <cstddef>
#include <cstdint>
struct SDL_Surface { int w, h, pitch; void* pixels; };
struct SDL_IOStream {};
constexpr uint32_t SDL_PIXELFORMAT_RGBA32 = 1;
inline uint64_t SDL_GetTicksNS() { return 0; }
inline SDL_Surface* SDL_CreateSurface(int, int, uint32_t) { return nullptr; }
inline bool SDL_SavePNG(SDL_Surface*, const char*) { return false; }
inline void SDL_DestroySurface(SDL_Surface*) {}
inline SDL_IOStream* SDL_IOFromConstMem(const void*, size_t) { return nullptr; }
inline SDL_Surface* g_mock_png = nullptr;  // what every PNG holds
inline SDL_Surface* SDL_LoadPNG_IO(SDL_IOStream*, bool) { return g_mock_png; }
inline SDL_Surface* SDL_ConvertSurface(SDL_Surface* s, uint32_t) { return s; }
inline const char* SDL_GetError() { return ""; }
"""


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _supports_asan_ubsan(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run(
            [compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True, text=True)
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


@unittest.skipUnless(_compiler(), "no C++ compiler")
class WidescreenEngineCppTest(unittest.TestCase):
    def _run_suite(self, extra_flags: list[str], label: str) -> None:
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            mock_inc = Path(tmp) / "mock"
            (mock_inc / "SDL3").mkdir(parents=True)
            (mock_inc / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
            for hdr in ("game_ie2fr.h", "game_ie1.h"):
                with self.subTest(header=hdr, mode=label):
                    stem = Path(hdr).stem
                    exe = Path(tmp) / (
                        f"widescreen_test_{stem}_{label}.exe" if os.name == "nt" else f"widescreen_test_{stem}_{label}"
                    )
                    build = subprocess.run(
                        [_compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                         *extra_flags,
                         f'-DNTR_GAME_HEADER="{hdr}"',
                         "-I", mock_inc, "-I", ROOT / "runtime" / "include", "-I", src,
                         src / "gpu3d.cpp", ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp", src / "art2d.cpp", src / "traced_letter.cpp",
                 src / "word_picture.cpp", src / "wide_touch.cpp", src / "pool.cpp",
                         ROOT / "tools" / "tests" / "cpp" / "widescreen_test.cpp", "-pthread", "-o", exe],
                        capture_output=True, text=True)
                    self.assertEqual(build.returncode, 0, build.stderr)
                    env = dict(os.environ)
                    if any("fsanitize" in f for f in extra_flags):
                        env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                        env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
                    run = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=60)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn("ok", run.stdout)

    def test_box_test_clipping_and_touch(self):
        self._run_suite([], "std")

    def test_box_test_clipping_and_touch_asan_ubsan(self):
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._run_suite(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")

    def test_wide_touch_compiles_for_all_game_headers(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            for hdr in ("game_ie2fr.h", "game_ie2en.h", "game_ie2it.h", "game_ie2es.h",
                        "game_ie1.h", "game_ie1en.h", "game_ie1it.h", "game_ie1es.h", "game_ie1jp.h"):
                with self.subTest(header=hdr):
                    obj = Path(tmp) / f"{hdr}.o"
                    build = subprocess.run(
                        [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                         f'-DNTR_GAME_HEADER="{hdr}"',
                         "-I", ROOT / "runtime" / "include", "-I", src,
                         "-c", src / "wide_touch.cpp", "-o", obj],
                        capture_output=True, text=True)
                    self.assertEqual(build.returncode, 0, build.stderr)


class Ie1WidescreenConfigTest(unittest.TestCase):
    """Widescreen touch, bag, and 3D sprite culling hooks across IE1 and IE2."""

    HOOKS = {
        "Input_PollTouch": "wide_touch_poll",
        "Bag_SetPlace": "wide_bag_set",
        "Bag_GetPlace": "wide_bag_get",
        "FieldMenu_OnTouch": "wide_bag_fit",
        "Sprite_DrawPart": "wide_bag_draw",
        "Sprite3D_IsOnScreen": "wide_sprite_cull",
    }
    IE1_SHIFTS = {"ie1": 0x0, "ie1en": 0x560, "ie1it": 0x200, "ie1es": 0x120}
    ALL_SPRITE_CULL = {
        "ie1": (0x02095C74, 0x0202BAFC),
        "ie1en": (0x02095C74, 0x0202BAFC),
        "ie1it": (0x02095C74, 0x0202BAFC),
        "ie1es": (0x02095C74, 0x0202BAFC),
        "ie1jp": (0x0207EEE8, 0x0208CE60),
        "ie2fr": (0x0209855C, 0x0202BC70),
        "ie2en": (0x0209855C, 0x0202BC70),
        "ie2it": (0x0209855C, 0x0202BC70),
        "ie2es": (0x0209855C, 0x0202BC70),
    }

    @staticmethod
    def _tsv_rows(path: Path) -> list[list[str]]:
        return [line.split("\t") for line in path.read_text(encoding="utf-8").splitlines()
                if line.strip() and not line.startswith("#")]

    @staticmethod
    def _header_macros(game: str) -> dict[str, int]:
        text = (ROOT / "runtime" / "src" / f"game_{game}.h").read_text(encoding="utf-8")
        out: dict[str, int] = {}
        for m in re.finditer(r"^#define (NTR_WIDE_\w+)\s+(0x[0-9A-Fa-f]+|\d+)u?\b", text, re.M):
            out[m.group(1)] = int(m.group(2), 0)
        return out

    def test_ie1_variants_have_matching_widescreen_hooks_and_symbols(self):
        for game, shift in self.IE1_SHIFTS.items():
            with self.subTest(game=game):
                hle = {r[0]: r[1] for r in self._tsv_rows(ROOT / "config" / game / "hle.tsv")}
                for fn, hle_id in self.HOOKS.items():
                    self.assertEqual(hle.get(fn), hle_id)

                names = {r[2]: (r[0], int(r[1], 16)) for r in self._tsv_rows(ROOT / "config" / game / "names.tsv")}
                expected_names = {
                    "Input_PollTouch": ("main", 0x0203F0DC),
                    "Bag_SetPlace": ("main", 0x0209B438),
                    "Bag_GetPlace": ("main", 0x0209B448),
                    "FieldMenu_OnTouch": ("ov000", 0x021058EC - shift),
                    "Sprite3D_IsOnScreen": ("main", 0x02095C74),
                    "Sprite_DrawPart": ("main", 0x020912AC),
                }
                for fn, (mod, addr) in expected_names.items():
                    self.assertEqual(names.get(fn), (mod, addr), f"{game} names.tsv {fn}")

                sym_main = (ROOT / "config" / game / "dsd" / "arm9" / "symbols.txt").read_text(encoding="utf-8")
                sym_ov0 = (ROOT / "config" / game / "dsd" / "arm9" / "overlays" / "ov000" / "symbols.txt").read_text(
                    encoding="utf-8")
                self.assertIn("Input_PollTouch kind:function(arm,size=0x16c) addr:0x0203f0dc", sym_main)
                self.assertIn("Bag_SetPlace kind:function(arm,size=0x10) addr:0x0209b438", sym_main)
                self.assertIn("Bag_GetPlace kind:function(arm,size=0x58) addr:0x0209b448", sym_main)
                self.assertIn("Sprite3D_IsOnScreen kind:function(arm,size=0xa0) addr:0x02095c74", sym_main)
                self.assertIn(f"FieldMenu_OnTouch kind:function(arm,size=0x3d0) addr:{0x021058EC - shift:#010x}", sym_ov0)

    def test_all_nine_games_have_wide_sprite_cull_hook(self):
        for game, (cull_addr, wts_addr) in self.ALL_SPRITE_CULL.items():
            with self.subTest(game=game):
                hle = {r[0]: r[1] for r in self._tsv_rows(ROOT / "config" / game / "hle.tsv")}
                self.assertEqual(hle.get("Sprite3D_IsOnScreen"), "wide_sprite_cull")
                names = {r[2]: (r[0], int(r[1], 16)) for r in self._tsv_rows(ROOT / "config" / game / "names.tsv")}
                self.assertEqual(names.get("Sprite3D_IsOnScreen"), ("main", cull_addr))
                sym_main = (ROOT / "config" / game / "dsd" / "arm9" / "symbols.txt").read_text(encoding="utf-8")
                self.assertIn(f"Sprite3D_IsOnScreen kind:function(arm,size=0xa0) addr:{cull_addr:#010x}", sym_main)
                macros = self._header_macros(game)
                self.assertEqual(macros.get("NTR_WIDE_WORLD_TO_SCR"), wts_addr)

    def test_game_headers_have_aligned_wide_macros(self):
        for game, shift in self.IE1_SHIFTS.items():
            with self.subTest(game=game):
                m = self._header_macros(game)
                self.assertEqual(m, {
                    "NTR_WIDE_TOUCH_DATA": 0x020C4B20 - shift,
                    "NTR_WIDE_TOUCH_OVERLAY": 0,
                    "NTR_WIDE_TOUCH_OVERLAY_AT": 0x02105AE8 - shift,
                    "NTR_WIDE_BAG_OVERLAY": 0,
                    "NTR_WIDE_BAG_DRAG_RET": 0x02105AE8 - shift,
                    "NTR_WIDE_BAG_DRAG_TOUCH_REG": 8,
                    "NTR_WIDE_BAG_DRAG_MENU_REG": 9,
                    "NTR_WIDE_BAG_ICON_X": 0x104,
                    "NTR_WIDE_BAG_PLACE": 0x938,
                    "NTR_WIDE_BAG_MAX_X": 224,
                    "NTR_WIDE_BAG_SPRITE": 0xFA,
                    "NTR_WIDE_BAG_SET_SHOWN": 0x02100898 - shift,
                    "NTR_WIDE_WORLD_TO_SCR": 0x0202BAFC,
                })
        for game in ("ie2fr", "ie2en", "ie2it", "ie2es"):
            with self.subTest(game=game):
                m = self._header_macros(game)
                self.assertEqual(m.get("NTR_WIDE_BAG_DRAG_TOUCH_REG"), 9)
                self.assertEqual(m.get("NTR_WIDE_BAG_DRAG_MENU_REG"), 10)
                self.assertEqual(m.get("NTR_WIDE_WORLD_TO_SCR"), 0x0202BC70)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class WidescreenCppTest(unittest.TestCase):
    def test_widescreen_helpers(self):
        self.cpp("widescreen_1610_test")

    def test_backdrop(self):
        self.cpp("wide_backdrop_test")

    def cpp(self, name: str) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (name + (".exe" if os.name == "nt" else ""))
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / f"{name}.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

def run_settings(ini: str) -> str:
    """The game's log for a few frames with this settings file."""
    with tempfile.TemporaryDirectory() as tmp:
        cfg = Path(tmp) / "test.ini"
        cfg.write_text(ini, encoding="utf-8")
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="3",
                   NTR_CONFIG=str(cfg), NTR_DATA_DIR=tmp, NTR_SAVE=str(Path(tmp) / "test.sav"),
                   NTR_LOG_FILE="")
        out = subprocess.run([str(EXE)], cwd=GAME, env=env, capture_output=True, text=True, timeout=120)
        return out.stdout + out.stderr


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2WidescreenSettingTest(unittest.TestCase):
    CASES = [
        ("", "off"),  # auto, headless: no display
        ("[video]\nwidescreen = auto\n", "off"),
        ("[video]\nwidescreen = 16:10\n", "16:10"),
        ("[video]\nwidescreen = 16:9\n", "16:9"),
        ("[video]\nwidescreen = 21:9\nlayout = stacked\n", "21:9"),
        ("[video]\nwidescreen = off\nlayout = single\n", "off"),
        # Older files: the wide and ultrawide layouts, with or without their widescreen 3D.
        ("[video]\nlayout = wide\nwidescreen = true\n", "16:9"),
        ("[video]\nlayout = ultrawide\nwidescreen = false\n", "21:9"),
        ("[video]\nlayout = wide\n", "16:9"),
        ("[video]\nlayout = hybrid\nwidescreen = true\n", "off"),
        # Saved by Notepad with a UTF-8 byte order mark: the first section still counts.
        ("\ufeff[video]\nwidescreen = 21:9\n", "21:9"),
    ]

    def test_each_file(self):
        for ini, shape in self.CASES:
            with self.subTest(ini=ini):
                log = run_settings(ini)
                found = re.findall(r"\[host\] widescreen: (\S+)", log)
                self.assertTrue(found, log[-2000:])
                self.assertEqual(found[-1], shape)
                self.assertNotIn("is not auto, off, 16:10, 16:9 or 21:9", log)

    def test_auto_follows_the_display(self):
        """In a window (SDL's offscreen driver), auto picks from the display's shape (NTR_DISPLAY_SIZE)."""
        for size, shape in (("1920x1080", "16:9"), ("1280x800", "16:10"), ("2560x1600", "16:10"),
                            ("2560x1080", "21:9"), ("3440x1440", "21:9"), ("1024x768", "off"), ("1280x1024", "off")):
            with self.subTest(size=size):
                with tempfile.TemporaryDirectory() as tmp:
                    cfg = Path(tmp) / "test.ini"
                    cfg.write_text("[video]\nfullscreen = false\n", encoding="utf-8")
                    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_DISPLAY_SIZE=size, NTR_FAST="1",
                               NTR_MUTE="1", NTR_EXIT_FRAME="3", NTR_CONFIG=str(cfg), NTR_DATA_DIR=tmp,
                               NTR_SAVE=str(Path(tmp) / "test.sav"), NTR_LOG_FILE="")
                    env.pop("NTR_HEADLESS", None)
                    out = subprocess.run([str(EXE)], cwd=GAME, env=env, capture_output=True, text=True, timeout=120)
                found = re.findall(r"\[host\] widescreen: (\S+)", out.stdout + out.stderr)
                self.assertTrue(found, (out.stdout + out.stderr)[-2000:])
                self.assertEqual(found[-1], shape)


def start(tmp: str, sav: str, ini: str) -> "drive.Game":
    cfg = Path(tmp) / "wide.ini"
    cfg.write_text(ini, encoding="utf-8")
    return drive.Game(str(EXE), tmp, sav, {"NTR_RTC": "2026-12-08 01:00:00", "NTR_CONFIG": str(cfg)})


def stop(g: "drive.Game"):
    g.run("quit")
    g.p.wait(timeout=30)
    g.log.close()
    g.inp.close()


def touch_data(g: "drive.Game") -> tuple[int, int, int]:
    raw = g.read(TOUCH, 6)
    return tuple(int.from_bytes(raw[i:i + 2], "little") for i in (0, 2, 4))


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2WidescreenTouchTest(unittest.TestCase):
    def test_touches_beside_the_4_3_part_reach_its_border(self):
        with tempfile.TemporaryDirectory() as tmp:
            g = start(tmp, f"{tmp}/test.sav", "[video]\nwidescreen = 21:9\n")
            try:
                g.run("w 600")
                g.run("t -80 100 3 0")  # far left: in the 21:9 columns (96 on each side)
                x, y, down = touch_data(g)
                self.assertEqual((x, down), (0, 1))
                self.assertIn(y, range(98, 103))
                g.run("w 10")
                g.run("t 330 40 3 0")  # far right
                x, y, down = touch_data(g)
                self.assertEqual(down, 1)
                self.assertIn(x, (254, 255))  # the right edge, through the ADC calibration
                self.assertIn(y, range(38, 43))
            finally:
                stop(g)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(SAVE.exists(), f"no bot save {SAVE.name} in build/checkpoints (game data, not in git)")
class Ie2WidescreenBagTest(unittest.TestCase):
    def test_bag_dragged_into_the_left_columns_stays_on_the_left(self):
        with tempfile.TemporaryDirectory() as tmp:
            shutil.copy(SAVE, f"{tmp}/test.sav")
            g = start(tmp, f"{tmp}/test.sav", "[video]\nwidescreen = 16:9\n")
            try:
                for c in BOOT.split(";"):
                    g.run(c)
                g.run("shot street")
                bmp = (Path(tmp) / "shots" / "street.bmp").read_bytes()
                self.assertEqual(int.from_bytes(bmp[18:22], "little"), 340)  # the street's 3D is widened
                self.assertEqual(int.from_bytes(g.read(BAG_X, 2), "little"), 224)  # top-right corner
                # Grab the bag (32x32 from 224,2) and drag it into the left columns (16:9: 42 on each side).
                g.run("drag 240 18 -40 100 40 20")
                self.assertEqual(int.from_bytes(g.read(BAG_X, 2), "little"), 1)
            finally:
                stop(g)


if __name__ == "__main__":
    unittest.main()
