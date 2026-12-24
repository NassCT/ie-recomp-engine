"""Photo mode and goal replays (docs/features/PHOTO-REPLAY.md).

Without the game:
- tools/tests/cpp/photo_test.cpp, compiled against runtime/src/gpu3d.cpp, wide_touch.cpp and
  pool.cpp (and runtime/src/photo_camera.h): the free camera's math (the game's view is the
  identity, the pivot stays put, turns are rigid, dolly, pan, zoom, a game camera folded into the
  projection), the filters, and the photo render of the last frame (nothing kept while not armed,
  4x the 3D resolution, the game's own frame untouched, a turned / panned / zoomed camera).
- both are off in the game (owner, 2026-12-24), NTR_PHOTO_REPLAY=1 turns them on here;
- the shortcuts photo_mode (F10) and goal_replay (G) in the defaults and the pause menu, and the
  [photo] settings.

With the game (skipped without build/cmake-rel-ie2fr/game/ie2(.exe), its ie2firestorm.pak and the
bot's save build/checkpoints/story3-ehime-arrivee.sav, game data not in git), about a minute:
- photo: the Ehime street (3D town) saved as a PNG at 4x the 3D resolution (x2 -> x8, 2048 x 1536),
  from the game's view and turned by 35 degrees (two different pictures);
- replay: a test goal (NTR_REPLAY_GOAL) then a replay (NTR_REPLAY_AT) from 10 s before it: the
  replayed frames are the same pictures as the first time, no checkpoint is out of step, main
  memory is the same after it as before, and the game then goes on to the pixel as in a run
  without the replay.
"""
import os
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME

ROOT = Path(__file__).resolve().parents[2]
SAVE = ROOT / "build" / "checkpoints" / "story3-ehime-arrivee.sav"
# Continue, then the Ehime street (tools/regress_cases.json's boot), then a little walk.
ROUTE = ("600-606:START;806-812:A;1012-1018:TOUCH@128,96;1218-1224:A;1424-1430:A;"
         "1500-1530:LEFT;1530-1600:UP;1600-1606:A;1700-1760:DOWN")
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
inline SDL_Surface* SDL_LoadPNG_IO(SDL_IOStream*, bool) { return nullptr; }
inline SDL_Surface* SDL_ConvertSurface(SDL_Surface*, uint32_t) { return nullptr; }
inline const char* SDL_GetError() { return ""; }
"""


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def png_size(path: Path) -> tuple[int, int]:
    data = path.read_bytes()[:24]
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    return struct.unpack(">II", data[16:24])


@unittest.skipUnless(_compiler(), "no C++ compiler")
class PhotoCppTest(unittest.TestCase):
    def test_camera_filters_and_render(self):
        src = ROOT / "runtime" / "src"
        flags = []
        if os.environ.get("NTR_REQUIRE_ASAN") == "1" and os.name == "posix":
            flags = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        with tempfile.TemporaryDirectory() as tmp:
            mock = Path(tmp) / "mock"
            (mock / "SDL3").mkdir(parents=True)
            (mock / "SDL3" / "SDL.h").write_text(MOCK_SDL3_H, encoding="utf-8")
            exe = Path(tmp) / ("photo_test.exe" if os.name == "nt" else "photo_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *flags,
                 '-DNTR_GAME_HEADER="game_ie2fr.h"', "-I", mock, "-I", ROOT / "runtime" / "include", "-I", src,
                 src / "gpu3d.cpp", ROOT / "tools" / "tests" / "cpp" / "no_control_words.cpp", src / "art2d.cpp", src / "traced_letter.cpp",
                 src / "word_picture.cpp", src / "wide_touch.cpp", src / "pool.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "photo_test.cpp", "-pthread", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1")
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120, env=env)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class PhotoSettingsTest(unittest.TestCase):
    def test_shortcuts_and_settings(self):
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        config = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn('"photo_mode", "goal_replay"};', host)
        for part in config.split("kDefaultConfigFr")[:2]:  # the English and French defaults
            self.assertIn("photo_mode = F10\ngoal_replay = G\n", part)
            self.assertIn("photo_mode =\ngoal_replay =\n", part)  # gamepad: none
            self.assertIn("[photo]\nsize = 4\nreplay_offer = true\nreplay_seconds = 10\nreplay_speed = 50\n", part)
        for key in ("photo_mode", "goal_replay"):
            self.assertIn('{"%s", "' % key, ui)  # listed in Controls, with a help sentence
        # Off for the players: no page, no shortcut, no inputs kept, no notice.
        self.assertIn("opts.photo_available = photo_and_replays_on() && !online_rules();", host)
        self.assertIn("(b == kBindPhoto || b == kBindGoalReplay) && !photo_and_replays_on()", host)
        self.assertIn("if (g_replay.active || !photo_and_replays_on()) return;", host)
        self.assertRegex(ui, r'kHidden\[\] = \{[^}]*"photo_mode", "goal_replay"\}')  # not online


def run_game(tmp: Path, env: dict, exit_frame: int) -> str:
    sav = tmp / "game.sav"
    shutil.copyfile(SAVE, sav)
    full = dict(os.environ, NTR_PHOTO_REPLAY="1", NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_SAVE=str(sav), NTR_INPUT=ROUTE,
                NTR_EXIT_FRAME=str(exit_frame), **env)
    run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8", errors="replace", env=full,
                         timeout=600, cwd=GAME)
    out = run.stdout + run.stderr
    assert run.returncode == 0, out[-2000:]
    assert "unhandled at" not in out
    return out


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists() and SAVE.exists(),
                     f"{EXE}, its ie2firestorm.pak or {SAVE.name} missing")
class PhotoGameTest(unittest.TestCase):
    def test_photo_at_four_times_the_3d_resolution(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            shots = {}
            for yaw in (0, 35):
                out = run_game(tmp, {"NTR_3D_SCALE": "2", "NTR_PHOTO_FRAME": "1900",
                                     "NTR_PHOTO_OUT": str(tmp / f"photo{yaw}.png"), "NTR_PHOTO_YAW": str(yaw)}, 1930)
                self.assertIn("[photo] 2048x1536 saved to", out)
                self.assertEqual(png_size(tmp / f"photo{yaw}.png"), (2048, 1536))
                shots[yaw] = (tmp / f"photo{yaw}.png").read_bytes()
            self.assertNotEqual(shots[0], shots[35])

    def test_replay_comes_back_exactly(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            # The replay starts at 1850 (game frame 1200, 10 s before the goal at 1800): frame 2210
            # shows game frame 1560 again; at 2501 the game goes on with its frame 1851.
            out = run_game(tmp, {"NTR_REPLAY_GOAL": "1800", "NTR_REPLAY_AT": "1850",
                                 "NTR_SCREENSHOT_FRAMES": "1560,2210,2501,2550",
                                 "NTR_SCREENSHOT": str(tmp / "r%d.bmp")}, 2560)
            self.assertIn("[replay] goal replay from game frame 1200 to 1850 (goal at 1800)", out)
            back = re.search(r"\[replay\] back: memory [0-9a-f]+ \((\w+)\); (\d+) checkpoint", out)
            self.assertIsNotNone(back, out[-2000:])
            self.assertEqual(back.group(1), "same")
            self.assertEqual(back.group(2), "0")
            self.assertIn("[replay] back to the match at frame 2501", out)
            self.assertEqual((tmp / "r1560.bmp").read_bytes(), (tmp / "r2210.bmp").read_bytes())
            ref = tmp / "ref"
            ref.mkdir()
            run_game(ref, {"NTR_SCREENSHOT_FRAMES": "1851,1900", "NTR_SCREENSHOT": str(ref / "r%d.bmp")}, 1910)
            self.assertEqual((ref / "r1851.bmp").read_bytes(), (tmp / "r2501.bmp").read_bytes())
            self.assertEqual((ref / "r1900.bmp").read_bytes(), (tmp / "r2550.bmp").read_bytes())


if __name__ == "__main__":
    unittest.main()
