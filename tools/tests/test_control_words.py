"""The player's controls in the words and pictures of IE1 and IE2 (runtime/src/control_words.cpp,
docs/features/CONTROL-WORDS.md).

- tools/tests/cpp/control_words_test.cpp: the fingerprints, the sentences, nothing found in noise.
- The data: fingerprints only, our sentences free of the DS's words and in the game's font.
- With NTR_GAME_PICTURES (a folder made by `tools/image.py export` from the player's own cartridge; no
  picture is in the repository): every card is found, in the same place of the enum, darker too, and not any
  more once a mod changes one pixel.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import control_words as cw  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
DATA = (SRC / "control_words_data.h").read_text(encoding="utf-8")
PICTURES = os.environ.get("NTR_GAME_PICTURES", "")


def compiler():
    return next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)


class ControlWordsDataTest(unittest.TestCase):
    def test_wired(self):
        self.assertIn("src/control_words.cpp", (ROOT / "runtime/CMakeLists.txt").read_text(encoding="utf-8"))
        self.assertIn("control_words_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))
        self.assertIn("ui::control_picture", (SRC / "host.cpp").read_text(encoding="utf-8"))

    def test_sentences(self):
        sentences = re.findall(r'\{0x[0-9A-F]{16}ull, "(\w\w)", "(.*)"\}', DATA)
        self.assertEqual({lang for lang, _ in sentences}, {"fr", "en", "it"})
        self.assertGreater(len(sentences), 45)
        for lang, s in sentences:
            with self.subTest(s):
                self.assertNotRegex(s, r"(?i)stylet|tactile|écran|touche[rz]?\b|manette|bouton|stylus|touch|screen|"
                                       r"button|stilo|schermo|tocca|pulsant")
                self.assertTrue(set(re.findall(r"\{(\w+)\}", s)) <= {"A", "B", "X", "Y", "MOVE"}, s)
                self.assertLess(len(s) + 60, 0x200)
                # "{MOVE}" is "the stick" or the names of four keys: only after "with"
                self.assertEqual(s.count("{MOVE}"), s.count({"fr": "avec", "en": "with", "it": "con"}[lang] + " {MOVE}"))

    def test_no_double_fingerprint(self):
        prints = re.findall(r"\{(0x[0-9A-F]{16})ull", DATA)
        self.assertEqual(len(prints), len(set(prints)))

    def test_fingerprints_of_the_tool(self):
        self.assertEqual(cw.picture_fingerprint([5, 9, 5, 7]), cw.picture_fingerprint([1, 2, 1, 0]))
        self.assertNotEqual(cw.picture_fingerprint([5, 9, 5, 7]), cw.picture_fingerprint([5, 9, 7, 5]))
        self.assertEqual(cw.text_fingerprint(b"a\\nb"), cw.text_fingerprint(b"a\nb"))


@unittest.skipUnless(compiler(), "no C++ compiler")
class ControlWordsCppTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.tmp.name) / ("control_words_test.exe" if os.name == "nt" else "control_words_test")
        build = subprocess.run([compiler(), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-DNTR_CONTROL_WORDS_ALONE",
                                "-I", str(ROOT / "runtime" / "include"), str(SRC / "control_words.cpp"),
                                str(ROOT / "tools/tests/cpp/control_words_test.cpp"), "-o", str(cls.exe)],
                               capture_output=True, text=True)
        if build.returncode:
            raise AssertionError(build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_unit(self):
        run = subprocess.run([str(self.exe)], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("ok", run.stdout)

    def marks(self, *pictures):
        files = []
        for i, px in enumerate(pictures):
            files.append(Path(self.tmp.name) / f"{i}.bin")
            files[-1].write_bytes(struct.pack(f"<{256 * 192}H", *px))
        out = subprocess.run([str(self.exe), *map(str, files)], capture_output=True, text=True, timeout=60, check=True).stdout
        return [line.split(":", 1)[1].split() for line in out.splitlines()]

    @unittest.skipUnless(PICTURES and Path(PICTURES).is_dir(), "NTR_GAME_PICTURES (pictures of the player's own cartridge) missing")
    def test_cards_of_the_cartridge(self):
        known = set(re.findall(r"\{(0x[0-9A-F]{16})ull", DATA.split("kCards[]")[1].split("};")[0]))
        seen = 0
        for path in sorted(Path(PICTURES).rglob("*.png")):
            if path.name.split(".")[0].lower() not in cw.CARDS:
                continue
            px = cw.rgb15(path)
            if len(px) != 256 * 192 or f"0x{cw.picture_fingerprint(px):016X}" not in known:
                continue
            seen += 1
            with self.subTest(path.name):
                changed = list(px)
                changed[256 * 100 + 128] ^= 0x0421
                same, modded = self.marks(px, changed)
                self.assertEqual(len(same), 1)
                self.assertIn("@0,0,256x192", same[0])
                self.assertFalse([m for m in modded if "256x192" in m])
                mixed = subprocess.run([str(self.exe), "--mixed", str(Path(self.tmp.name) / "0.bin")], capture_output=True,
                                       text=True, timeout=60, check=True).stdout.split()
                self.assertEqual(mixed, ["0", "1", "0.25"])
        self.assertGreater(seen, 10)


if __name__ == "__main__":
    unittest.main()
