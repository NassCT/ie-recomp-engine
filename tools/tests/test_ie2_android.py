"""IE2 the way Android runs it (roadmap 2.7.e, docs/development/ANDROID.md), tested on the PC.

Android loads the game (libmain.so) at another address on every launch, so a savestate's fiber
stacks hold pointers into an image that has moved; runtime/src/fiber.cpp moves them on load. The
test runs a position-independent build (build/cmake-pie-ie2fr, -DNTR_PIE=ON: the PC's address
randomisation plays Android's part): one run saves at frame 900 and takes pictures 300 and 600
frames later, a second run (the image elsewhere) loads at frame 10 and must show the same
pictures 300 and 600 frames after it. Then, under Xvfb, the phone layout (layout = phone, touch
controls on) in a 405 x 900 window: the screens at the top, the controls drawn below them in the
launcher's colours, fast forward lit after a tap (a switch), the held A's letter centred in its
circle; faded out by touch.autohide (NTR_TOUCH_CLOCK=frames); hidden by hand, only the handle.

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

    def run_phone(self, data: Path, touch: str, frame: int, **env) -> tuple:
        """The phone layout in a 405 x 900 window under Xvfb: the window's picture at `frame`."""
        ini = data / "phone.ini"
        ini.write_text("[video]\nlayout = phone\nphone_screens = auto\nfullscreen = false\nfilter = nearest\n"
                       "[touch]\ncontrols = on\nopacity = 60\nsize = 100\n" + touch, encoding="utf-8")
        display = ":%d" % (120 + os.getpid() % 100)
        xvfb = subprocess.Popen(["Xvfb", display, "-screen", "0", "1024x1024x24"],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        shot = data / "window.bmp"
        try:
            time.sleep(1)
            e = dict(os.environ, DISPLAY=display, NTR_FAST="1", NTR_MUTE="1", NTR_CONFIG=str(ini),
                     NTR_DATA_DIR=str(data), NTR_SAVE=str(data / "t.sav"), NTR_WINDOW_SIZE="405x900",
                     NTR_WINDOW_SHOT=f"{frame}:{shot}", NTR_EXIT_FRAME=str(frame + 5),
                     **{k: str(v) for k, v in env.items()})
            for key in ("NTR_HEADLESS", "WAYLAND_DISPLAY"):
                e.pop(key, None)
            r = subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True,
                               errors="replace", timeout=600)
        finally:
            xvfb.terminate()
            xvfb.wait(timeout=30)
        self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-3000:])
        w, h, rows = read_bmp(shot)
        self.assertEqual((w, h), (405, 900))
        shot.unlink()

        def pixel(x, y):  # (b, g, r): BMP rows are BGR
            return tuple(rows[y][x * 3: x * 3 + 3])
        return pixel

    # Where runtime/src/touch_pad.h puts the controls in a 405 x 900 window: the screens fill the
    # width at the top (405 x 607 together), the controls below; a unit of 41 pixels.
    U = 41
    TOP = 607 + 0.75 * U
    MIDDLE = 607 + max(3.3 * U, min(293 * 0.5 + 0.1 * U, 293 - 3.0 * U))
    FACES = 405 - 2.7 * U

    @unittest.skipUnless(shutil.which("Xvfb"), "needs Xvfb")
    def test_phone_layout(self):
        with tempfile.TemporaryDirectory() as t:
            # A held (a finger that never lifts) and fast forward switched on by a tap (lifted after ten
            # frames).
            pixel = self.run_phone(Path(t), "autohide = 0\n", 600, NTR_TOUCH_HOLD="a,ff-tap")
            controls = [pixel(x, y) for y in range(650, 880, 10) for x in range(20, 390, 10)]
            self.assertTrue(any(min(p) > 40 for p in controls), "no touch control drawn")
            # Drawn in the launcher's style: A in green and B in red on the right.
            right = [pixel(x, y) for y in range(650, 880, 2) for x in range(210, 400, 2)]
            self.assertTrue(any(g > r + 40 and g > b + 40 for b, g, r in right), "no green A")
            self.assertTrue(any(r > g + 60 and r > b + 40 for b, g, r in right), "no red B")
            # Fast forward is a switch: still on (lit orange) long after the finger left it.
            ff_x, u = 202.5 + 1.725 * self.U, self.U
            ff = [pixel(x, y) for y in range(int(self.TOP - 0.4 * u), int(self.TOP + 0.4 * u))
                  for x in range(int(ff_x - 0.4 * u), int(ff_x + 0.4 * u))]
            self.assertTrue(sum(r > 110 and r > g + 40 and g > b + 25 for b, g, r in ff) > 40, "fast forward not lit")
            # The letter of the held A (white) centred in its circle, within a pixel and a half.
            ax, ay, radius = self.FACES + 1.2 * u, self.MIDDLE, 0.62 * u * 0.7
            ink = [(x + 0.5, y + 0.5) for y in range(int(ay - radius), int(ay + radius) + 1)
                   for x in range(int(ax - radius), int(ax + radius) + 1)
                   if (x - ax) ** 2 + (y - ay) ** 2 <= radius ** 2 and min(pixel(x, y)) > 140]
            self.assertTrue(ink, "no letter on A")
            xs, ys = [p[0] for p in ink], [p[1] for p in ink]
            self.assertLess(abs((min(xs) + max(xs)) / 2 - ax), 1.5, "A's letter off-centre across")
            self.assertLess(abs((min(ys) + max(ys)) / 2 - ay), 1.5, "A's letter off-centre up and down")

    @unittest.skipUnless(shutil.which("Xvfb"), "needs Xvfb")
    def test_phone_controls_hidden(self):
        with tempfile.TemporaryDirectory() as t:
            below = [(x, y) for y in range(615, 895, 4) for x in range(0, 405, 4)]
            # touch.autohide = 1: faded out a second (60 frames) after the start, nothing drawn.
            pixel = self.run_phone(Path(t), "autohide = 1\n", 200, NTR_TOUCH_CLOCK="frames")
            self.assertFalse(any(min(pixel(x, y)) > 40 for x, y in below), "controls drawn after autohide")
            # Hidden by hand: only the small handle, where the eye was (left of the top row).
            pixel = self.run_phone(Path(t), "autohide = 0\n", 200, NTR_TOUCH_HOLD="hide")
            hx, u = 202.5 - 1.725 * self.U, self.U
            drawn = [(x, y) for x, y in below if max(pixel(x, y)) > 40]
            self.assertTrue(drawn, "no handle")
            self.assertTrue(all((x - hx) ** 2 + (y - self.TOP) ** 2 <= (0.5 * u) ** 2 for x, y in drawn),
                            "more than the handle drawn")


if __name__ == "__main__":
    unittest.main()
