"""The offline tournament (runtime/src/tournament.cpp, tournament_draw.cpp): the draw, and where it must not be."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"


def _compiler() -> str | None:
    return next((n for n in ("g++", "clang++") if shutil.which(n)), None)


class TournamentTest(unittest.TestCase):
    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_draw(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("tournament.exe" if os.name == "nt" else "tournament")
            cmd = [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"),
                   str(ROOT / "tools" / "tests" / "cpp" / "tournament_test.cpp"), str(SRC / "tournament_draw.cpp"), "-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")

    def test_behind_its_switch_and_never_online(self) -> None:
        code = (SRC / "tournament.cpp").read_text(encoding="utf-8")
        install = code[code.index("void tournament_install()"):code.index("bool tournament_ready()")]
        self.assertIn('getenv("NTR_TOURNAMENT")', install)
        self.assertIn("!host_online_session()", install)

    def test_the_save_file_is_back_only_with_its_image(self) -> None:
        code = (SRC / "tournament.cpp").read_text(encoding="utf-8")
        self.assertEqual(code.count("card_keep_in_memory(true)"), 1)
        self.assertEqual(code.count("card_keep_in_memory(false)"), 1)
        self.assertLess(code.index("card_set_image("), code.index("card_keep_in_memory(false)"))
        self.assertLess(code.index("g.save_image = card_save_data()"), code.index("card_keep_in_memory(true)"))


if __name__ == "__main__":
    unittest.main()
