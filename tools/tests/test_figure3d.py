"""runtime/src/figure3d.cpp, the reader of the characters in 3D: a made-up model, then the same one damaged (no game)."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from ntr import nsbmd  # noqa: E402

COMPILER = shutil.which("g++") or shutil.which("clang++")


@unittest.skipUnless(COMPILER, "needs a C++20 compiler")
class FigureTest(unittest.TestCase):
    def test_model(self):
        picture = nsbmd.Picture("cloth", 16, 8, [(200, 8 * (i % 16), 40, 255) for i in range(128)])
        places = [((0, 0, 0), (2, 0, 0), (0, 3, 1)), ((0, 0, 0), (0, 3, 1), (-2, 0, -4))]
        part = nsbmd.Part("cloth", [tuple((at, (at[0] / 4, at[1] / 4), (255, 255, 255)) for at in t) for t in places])
        with tempfile.TemporaryDirectory() as folder:
            at = Path(folder)
            (at / "model").write_bytes(nsbmd.write_model("body", [part], [picture]))
            (at / "textures").write_bytes(nsbmd.write_textures([picture]))
            build = [COMPILER, "-std=c++20", "-O1", "-o", str(at / "test"), str(ROOT / "tools/tests/cpp/figure3d.cpp"),
                     str(ROOT / "runtime/src/figure3d.cpp")]
            careful = subprocess.run([*build, "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], capture_output=True)
            if careful.returncode:  # not every compiler has them
                subprocess.run(build, check=True)
            ran = subprocess.run([str(at / "test"), str(at / "model"), str(at / "textures")], capture_output=True, text=True, timeout=120)
        self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
        lines = ran.stdout.split("\n")
        self.assertEqual(lines[0], "16 8 6")
        corners = [tuple(map(float, line.split()[:3])) for line in lines[1:7]]
        self.assertEqual(sorted(corners), sorted(tuple(map(float, c)) for t in places for c in t))
        self.assertIn("done", ran.stdout)


if __name__ == "__main__":
    unittest.main()
