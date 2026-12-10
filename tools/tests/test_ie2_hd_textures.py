"""HD texture packs (roadmap 3.6): NTR_TEXTURE_DUMP and hd/textures/ in a mod; smooth textures.

tools/hd_textures.py needs no game: a texture enlarged pixel by pixel, a mod folder from a dump,
the names and sizes the engine refuses. The game test plays test_ie2_newgame.py's route to Mark's
house (frame 10 500) at 3D resolution 2 with NTR_TEXTURE_DUMP, makes two mods from the dump (each
texture twice as large pixel by pixel, and with its colours changed) and plays it again with each:
the first draws exactly the same picture (the larger texture lines up texel for texel), the second
changes the 3D screen only; NTR_SMOOTH_TEXTURES=1 (video.smooth_textures) changes the 3D screen
only too. The dump and the mods stay in a temporary folder (game data). Skipped
without build/cmake-rel-ie2fr/game/ie2(.exe) and its ie2firestorm.pak.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import hd_textures  # noqa: E402  (tools/hd_textures.py)
from ntr.png import read_png, write_png_rgba  # noqa: E402

from .test_ie2_newgame import EXE, GAME, read_bmp, route  # noqa: E402

FRAME = 10500
SCALE = 2


def png(w, h, pixel):
    return write_png_rgba(w, h, [b"".join(bytes(pixel(x, y)) for x in range(w)) for y in range(h)])


class ToolTest(unittest.TestCase):
    def test_upscale(self):
        w, h, rows = read_png(hd_textures.upscale_png(png(8, 16, lambda x, y: (x * 30, y * 15, 7, 255 if x else 0)), 4))
        self.assertEqual((w, h), (32, 64))
        self.assertEqual(rows[5][9], (60, 15, 7, 255))   # texel (2, 1)
        self.assertEqual(rows[63][3], (0, 225, 7, 0))    # texel (0, 15), see-through

    def test_upscale_and_check(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            (t / "dump").mkdir()
            (t / "dump" / "8x16_0123456789abcdef.png").write_bytes(png(8, 16, lambda x, y: (1, 2, 3, 255)))
            (t / "dump" / "other.png").write_bytes(png(8, 8, lambda x, y: (1, 2, 3, 255)))
            self.assertEqual(hd_textures.upscale(t / "dump", t / "mod", 2), 0)
            self.assertEqual([f.name for f in (t / "mod" / "hd" / "textures").iterdir()], ["8x16_0123456789abcdef.png"])
            self.assertIn("game = BEEF", (t / "mod" / "mod.ini").read_text(encoding="utf-8"))
            self.assertEqual(hd_textures.problems(t / "mod"), [])
            textures = t / "mod" / "hd" / "textures"
            (textures / "8x8_0123456789abcdef.png").write_bytes(png(24, 24, lambda x, y: (0, 0, 0, 255)))
            (textures / "12x8_0123456789abcdef.png").write_bytes(png(12, 8, lambda x, y: (0, 0, 0, 255)))
            (textures / "readme.txt").write_text("x")
            found = hd_textures.problems(t / "mod")
            self.assertEqual(len(found), 3)
            self.assertIn("12x8_0123456789abcdef.png: no texture of the game is 12x8", found)
            self.assertIn("8x8_0123456789abcdef.png: 24x24, not 8x8 times 1, 2, 4, 8 or 16", found)
            self.assertEqual(hd_textures.upscale(t / "dump", t / "mod", 3), 2)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), "the IE2 build or ie2firestorm.pak is missing")
class HdTexturesGameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = cls.t = Path(cls.tmp.name)
        shutil.copy2(EXE, t / EXE.name)  # mods/ is read next to the game
        (t / "ie2firestorm.pak").symlink_to(GAME / "ie2firestorm.pak")
        cls.logs, cls.shots = {}, {}
        cls.play({"game": {"NTR_MODS": "", "NTR_TEXTURE_DUMP": str(t / "dump")}})
        hd_textures.upscale(t / "dump", t / "mods" / "Double", 2)
        hd_textures.upscale(t / "dump", t / "mods" / "Colours", 1)
        for f in (t / "mods" / "Colours" / "hd" / "textures").iterdir():
            w, h, rows = read_png(f.read_bytes())
            f.write_bytes(write_png_rgba(w, h, [b"".join(bytes((255 - r, g, 255 - b, a)) for r, g, b, a in row)
                                                for row in rows]))
        cls.play({"double": {"NTR_MODS": "Double"}, "colours": {"NTR_MODS": "Colours"},
                  "smooth": {"NTR_MODS": "", "NTR_SMOOTH_TEXTURES": "1"}})

    @classmethod
    def play(cls, runs):
        procs = {}
        for name, extra in runs.items():
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(FRAME + 1),
                       NTR_INPUT=route(), NTR_SCREENSHOT_FRAMES=str(FRAME), NTR_3D_SCALE=str(SCALE),
                       NTR_SCREENSHOT=str(cls.t / f"{name}-%d.bmp"), NTR_SAVE=str(cls.t / f"{name}.sav"), **extra)
            procs[name] = subprocess.Popen([str(cls.t / EXE.name)], env=env, cwd=cls.t, stdout=subprocess.PIPE,
                                           stderr=subprocess.STDOUT, text=True, errors="replace")
        for name, p in procs.items():
            cls.logs[name] = p.communicate(timeout=900)[0]
            cls.shots[name] = read_bmp(cls.t / f"{name}-{FRAME}.bmp")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_dump(self):
        names = [f.stem for f in (self.t / "dump").iterdir()]
        self.assertGreater(len(names), 50)
        self.assertTrue(all(hd_textures.NAME.match(n) for n in names))

    def test_double_is_the_same_picture(self):
        self.assertIn("HD textures", self.logs["double"])
        self.assertIn("[hd] texture ", self.logs["double"])
        self.assertEqual(self.shots["double"], self.shots["game"])

    def changed(self, name):
        w, h, game = self.shots["game"]
        _, _, other = self.shots[name]
        return [(y, x) for y in range(h) for x in range(w) if game[y][x * 3:x * 3 + 3] != other[y][x * 3:x * 3 + 3]]

    def test_colours_change_the_3d_only(self):
        w, h, _ = self.shots["game"]
        changed = self.changed("colours")
        self.assertGreater(len(changed), w * h // 8)
        self.assertGreaterEqual(min(changed)[0], h // 2)  # the 3D is on the bottom screen there

    def test_smooth_textures_change_the_3d_only(self):
        """video.smooth_textures (NTR_SMOOTH_TEXTURES): bilinear filtering, on the 3D screen only."""
        w, h, _ = self.shots["game"]
        changed = self.changed("smooth")
        self.assertGreater(len(changed), w * h // 20)
        self.assertGreaterEqual(min(changed)[0], h // 2)


if __name__ == "__main__":
    unittest.main()
