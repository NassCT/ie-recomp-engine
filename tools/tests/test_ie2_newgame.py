"""IE2 from the title screen to the first map: a new game is started with scripted input
(NTR_INPUT) and played to the first free walk in the neighbourhood.

The route, in emulated frames (60 per second, the same on every machine):
  2400       A skips the rest of the intro video: the title screen ("Nouvelle partie")
  3100       A on "Nouvelle partie", 3500 A closes the explanation of the save name
  3600       A types "1" on the keyboard, 3700 a touch on OK (bottom screen 74,166)
  4100-17900 A every 150 frames: warnings, opening scene, Mark's room, the house, the street
  18100-     Mark walks down the street (DOWN, LEFT, UP) and meets Andy

Integration test: it runs build/cmake-rel-ie2fr/game/ie2(.exe) with the game data package
made from the player's own dump (ie2firestorm.pak next to it). Skipped when either is missing
(python tools/extract.py <dump> --game ie2fr, then python tools/build.py --game ie2fr).
About a minute: it plays 19 000 frames.
"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "build" / "cmake-rel-ie2fr" / "game"
EXE = GAME / ("ie2.exe" if os.name == "nt" else "ie2")

TITLE_FRAME, NAME_FRAME, HOUSE_FRAME, STREET_FRAME, LAST_FRAME = 2990, 3700, 10500, 14000, 18990


def route() -> str:
    steps = ["2400-2410:A", "3100-3106:A", "3500-3506:A", "3600-3606:A", "3700-3708:TOUCH@74,166"]
    steps += [f"{f}-{f + 6}:A" for f in range(4100, 18000, 150)]
    steps += ["18100-18300:DOWN", "18400-18600:LEFT", "18700-18900:UP"]
    return ";".join(steps)


def read_bmp(path: Path) -> tuple[int, int, list[bytes]]:
    """(width, height, rows of RGB pixels top to bottom) of an uncompressed 24 or 32-bit BMP."""
    data = path.read_bytes()
    offset = int.from_bytes(data[10:14], "little")
    width = int.from_bytes(data[18:22], "little", signed=True)
    height = int.from_bytes(data[22:26], "little", signed=True)
    bpp = int.from_bytes(data[28:30], "little")
    step = bpp // 8
    stride = (width * step + 3) & ~3
    rows = []
    for y in range(abs(height)):
        row = data[offset + y * stride: offset + y * stride + width * step]
        rows.append(b"".join(row[x * step: x * step + 3] for x in range(width)))
    if height > 0:  # stored bottom up
        rows.reverse()
    return width, abs(height), rows


def colours(rows: list[bytes]) -> int:
    return len({row[i:i + 3] for row in rows for i in range(0, len(row), 3)})


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2NewGameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        frames = (TITLE_FRAME, NAME_FRAME, HOUSE_FRAME, STREET_FRAME, LAST_FRAME)
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME="19000",
                   NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
                   NTR_SCREENSHOT=str(Path(cls.tmp.name) / "shot-%d.bmp"))
        # A save of its own: the player's saves are left alone.
        env["NTR_SAVE"] = str(Path(cls.tmp.name) / "test.sav")
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=900, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def shot(self, frame: int) -> tuple[list[bytes], list[bytes]]:
        """(top screen rows, bottom screen rows) of a screenshot."""
        path = Path(self.tmp.name) / f"shot-{frame}.bmp"
        self.assertTrue(path.exists(), f"no screenshot at frame {frame}\n" + self.out[-2000:])
        _, height, rows = read_bmp(path)
        return rows[:height // 2], rows[height // 2:]

    def overlays_at(self, frame: int) -> list[str]:
        """The active overlays of the state dump that comes with the screenshot of that frame."""
        lines = self.out.splitlines()
        start = next(i for i, line in enumerate(lines) if f"screenshot, frame {frame}," in line)
        line = next(line for line in lines[start:] if "active overlays:" in line)
        return line.split("active overlays:")[1].split()

    def test_plays_to_the_end_without_unhandled_code(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertNotIn("unhandled at", self.out)
        self.assertIn("exit at frame 19000", self.out)

    def test_title_screen(self):
        # Overlay 3 is the title screen; the intro video (95) is gone. The logo fills the top screen.
        self.assertIn("3", self.overlays_at(TITLE_FRAME))
        top, bottom = self.shot(TITLE_FRAME)
        # Measured on 2026-12-05: 298 colours above, 228 below ("Nouvelle partie" over the bus).
        self.assertGreater(colours(top), 200)
        self.assertGreater(colours(bottom), 100)

    def test_save_name_keyboard(self):
        # The keyboard (19 colours, flat panels) has replaced the title screen's bus below.
        _, title_bottom = self.shot(TITLE_FRAME)
        top, bottom = self.shot(NAME_FRAME)
        self.assertNotEqual(bottom, title_bottom)
        self.assertGreater(colours(bottom), 10)

    def test_field_after_the_opening(self):
        # Overlay 0 is loaded with the field (house, street): the 3D scene below, the map above.
        for frame in (HOUSE_FRAME, STREET_FRAME, LAST_FRAME):
            with self.subTest(frame=frame):
                self.assertIn("0", self.overlays_at(frame))
                top, bottom = self.shot(frame)
                # Measured: the 2D map above has 22-32 colours, the 3D scene below over a thousand.
                self.assertGreater(colours(top), 15)
                self.assertGreater(colours(bottom), 500)

    def test_mark_walks(self):
        # The same place before and after the walk would give the same picture.
        self.assertNotEqual(self.shot(STREET_FRAME)[1], self.shot(LAST_FRAME)[1])


if __name__ == "__main__":
    unittest.main()
