"""tools/check_package.py: a kit with game data or game code is refused (roadmap 2.7.d)."""
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from check_package import problems  # noqa: E402

GOOD = ["ie-recomp-kit/version.txt", "ie-recomp-kit/bin/ntr-recomp.exe", "ie-recomp-kit/bin/dsd.exe",
        "ie-recomp-kit/SDL3.dll", "ie-recomp-kit/runtime/host.cpp", "ie-recomp-kit/achievements/icon.png",
        "ie-recomp-kit/games/ie1/achievements/icons/a.png", "ie-recomp-kit/games/ie1/manifest.tsv"]


class CheckPackageTest(unittest.TestCase):
    def check(self, names):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "p.zip"
            with zipfile.ZipFile(path, "w") as z:
                for name in names:
                    z.writestr(name, b"x")
            return problems(str(path))

    def test_good_package(self):
        self.assertEqual(self.check(GOOD), [])

    def test_game_data_refused(self):
        for bad in ("ie-recomp-kit/ie2.nds", "ie-recomp-kit/boej.pak", "ie-recomp-kit/saves/a.sav",
                    "ie-recomp-kit/shot.png", "ie-recomp-kit/gen/funcs.h", "ie-recomp-kit/boej.exe",
                    "ie-recomp-kit/savestates/boej-slot1.state", "ie-recomp-kit/ie2.exe", "ie-recomp-kit/ie2",
                    "ie-recomp-kit/ie2.pak", "ie-recomp-kit/ie1.exe", "ie-recomp-kit/games/ie1/shot.png",
                    "ie-recomp-kit/games/ie1/ie1.pak"):
            with self.subTest(bad):
                self.assertTrue(self.check(GOOD + [bad]))

    def test_one_top_folder(self):
        self.assertTrue(self.check(GOOD + ["other/readme.txt"]))

    def test_tools_needed(self):
        """ntr-recomp and dsd must be in the kit."""
        for tool in ("ntr-recomp", "dsd"):
            with self.subTest(tool):
                self.assertTrue(self.check([n for n in GOOD if tool not in n]))


if __name__ == "__main__":
    unittest.main()
