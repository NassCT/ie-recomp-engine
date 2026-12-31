"""The letters of the game's own font drawn as lines, and the words of its pictures (runtime/src/traced_letter.cpp,
word_picture.cpp, docs/graphics/REDRAWN-2D.md)."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"


def compiler():
    return next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)


class TracedLetterTest(unittest.TestCase):
    def run_test(self, name, *sources):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / name
            build = subprocess.run(
                [compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(SRC), "-I", str(ROOT / "runtime" / "include"),
                 str(ROOT / "tools" / "tests" / "cpp" / f"{name}.cpp"), *(str(SRC / s) for s in sources),
                 "-o", str(exe)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stderr)

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_lines(self):
        self.run_test("traced_letter_test", "traced_letter.cpp")

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_words(self):
        self.run_test("word_picture_test", "word_picture.cpp", "traced_letter.cpp")

    @unittest.skipUnless(compiler(), "no C++ compiler")
    def test_what_is_over_a_word(self):
        self.run_test("window_cover_test")

    def test_the_table_is_sorted(self):
        """The engine searches it by halves."""
        keys = [int(line.rstrip("ul,"), 16) for line in (SRC / "word_pictures.h").read_text(encoding="utf-8").split()]
        self.assertGreater(len(keys), 500)
        self.assertEqual(keys, sorted(set(keys)))


if __name__ == "__main__":
    unittest.main()
