"""IE2 the way Android runs it (roadmap 2.7.e, docs/development/ANDROID.md), tested on the PC.

Android loads the game (libmain.so) at another address on every launch, so a savestate's fiber
stacks hold pointers into an image that has moved; runtime/src/fiber.cpp moves them on load. The
test runs a position-independent build (build/cmake-pie-ie2fr, -DNTR_PIE=ON: the PC's address
randomisation plays Android's part): one run saves at frame 900 and takes pictures 300 and 600
frames later, a second run (the image elsewhere) loads at frame 10 and must show the same
pictures 300 and 600 frames after it. Then, under Xvfb, the phone layout (layout = phone, touch
controls on) in a 405 x 900 window: the screens at the top, the controls drawn below them in the
launcher's colours.

Integration test: skipped without build/cmake-pie-ie2fr/game/ie2 and ie2firestorm.pak next to it.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

from .test_ie2_newgame import read_bmp

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "build" / "cmake-pie-ie2fr" / "game"
EXE = GAME / "ie2"


def aslr() -> bool:
    try:
        return Path("/proc/sys/kernel/randomize_va_space").read_text().strip() != "0"
    except OSError:
        return False


@unittest.skipUnless(sys.platform == "linux" and EXE.exists() and (GAME / "ie2firestorm.pak").exists(),
                     "the position-independent IE2 build or its ie2firestorm.pak is missing")
class Ie2AndroidTest(unittest.TestCase):
    def run_game(self, data: Path, **env) -> str:
        e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(data),
                 NTR_SAVE=str(data / "t.sav"), **{k: str(v) for k, v in env.items()})
        r = subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True, errors="replace", timeout=600)
        self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-3000:])
        return r.stdout + r.stderr

    def test_savestate_follows_the_image(self):
        with tempfile.TemporaryDirectory() as t:
            data = Path(t)
            out = self.run_game(data, NTR_STATE_SAVE=900, NTR_SCREENSHOT_FRAMES="1200,1500",
                                NTR_SCREENSHOT=data / "a%d.bmp", NTR_EXIT_FRAME=1510)
            self.assertIn("slot 1 saved", out)
            out = self.run_game(data, NTR_STATE_LOAD=10, NTR_SCREENSHOT_FRAMES="310,610",
                                NTR_SCREENSHOT=data / "b%d.bmp", NTR_EXIT_FRAME=620)
            self.assertIn("slot 1 loaded", out)
            if aslr():
                self.assertIn("the game's image moved", out)
            self.assertEqual((data / "a1200.bmp").read_bytes(), (data / "b310.bmp").read_bytes())
            self.assertEqual((data / "a1500.bmp").read_bytes(), (data / "b610.bmp").read_bytes())

    @unittest.skipUnless(shutil.which("Xvfb"), "needs Xvfb")
    def test_phone_layout(self):
        with tempfile.TemporaryDirectory() as t:
            data = Path(t)
            ini = data / "phone.ini"
            ini.write_text("[video]\nlayout = phone\nphone_screens = auto\nfullscreen = false\nfilter = nearest\n"
                           "[touch]\ncontrols = on\nopacity = 60\nsize = 100\n", encoding="utf-8")
            display = ":%d" % (120 + os.getpid() % 100)
            xvfb = subprocess.Popen(["Xvfb", display, "-screen", "0", "1024x1024x24"],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                time.sleep(1)
                env = dict(os.environ, DISPLAY=display, NTR_FAST="1", NTR_MUTE="1", NTR_CONFIG=str(ini),
                           NTR_DATA_DIR=str(data), NTR_SAVE=str(data / "t.sav"), NTR_WINDOW_SIZE="405x900",
                           NTR_WINDOW_SHOT=f"600:{data / 'window.bmp'}", NTR_EXIT_FRAME="605")
                for key in ("NTR_HEADLESS", "WAYLAND_DISPLAY"):
                    env.pop(key, None)
                r = subprocess.run([str(EXE)], cwd=GAME, env=env, capture_output=True, text=True,
                                   errors="replace", timeout=600)
            finally:
                xvfb.terminate()
                xvfb.wait(timeout=30)
            self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-3000:])
            w, h, rows = read_bmp(data / "window.bmp")
            self.assertEqual((w, h), (405, 900))
            # The two screens fill the width at the top (405 x 607 together); the controls are
            # drawn in the 292 rows below them.
            def pixel(x, y):
                return tuple(rows[y][x * 3: x * 3 + 3])
            controls = [pixel(x, y) for y in range(650, 880, 10) for x in range(20, 390, 10)]
            self.assertTrue(any(min(p) > 40 for p in controls), "no touch control drawn")
            # Drawn in the launcher's style: A in green and B in red on the right (BMP rows are BGR).
            right = [pixel(x, y) for y in range(650, 880, 2) for x in range(210, 400, 2)]
            self.assertTrue(any(g > r + 40 and g > b + 40 for b, g, r in right), "no green A")
            self.assertTrue(any(r > g + 60 and r > b + 40 for b, g, r in right), "no red B")


if __name__ == "__main__":
    unittest.main()
