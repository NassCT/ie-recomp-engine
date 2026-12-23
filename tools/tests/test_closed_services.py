"""What the closed online services gave (roadmap 1.7.d, runtime/src/closed_services.cpp).

tools/tests/cpp/closed_services_test.cpp runs the two hooks on fake screens with the addresses of every
European cartridge (the French, English, Italian and Spanish IE1 and IE2) and of the Japanese IE1. Also checked here: those
cartridges all have the addresses, and an address is the French one's lowered by the cartridge's shift.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
GAMES = ("ie1", "ie1en", "ie1it", "ie1es", "ie2fr", "ie2en", "ie2it", "ie2es")
SHIFT = {"ie1": 0, "ie1en": 0x560, "ie1it": 0x200, "ie1es": 0x120, "ie2fr": 0, "ie2en": 0x620, "ie2it": 0x3C0, "ie2es": 0x1E0}


def compiler():
    return next((n for n in ("c++", "g++", "clang++") if shutil.which(n)), None)


def addresses(game: str) -> list[int]:
    text = (SRC / f"game_{game}.h").read_text(encoding="utf-8")
    found = re.findall(r"#define (?:NTR_GIFTS|NTR_FN_DOWNLOAD_STATE|NTR_FN_SECRET_UPDATE) \"?(?:ov\d+:)?0x([0-9a-fA-F]+)", text)
    return [int(x, 16) for x in found]


class AddressesTest(unittest.TestCase):
    def test_every_cartridge(self):
        for game in GAMES:
            french = addresses("ie1" if game.startswith("ie1") else "ie2fr")
            self.assertEqual(len(french), 2 if game.startswith("ie1") else 3)
            self.assertEqual(addresses(game), [a - SHIFT[game] for a in french], game)

    def test_japanese_cartridge(self):
        """The first version of IE1 has its own places (read in its code): 3 gift bytes, another download screen."""
        self.assertEqual(addresses("ie1jp"), [0x020CA050, 0x021019B8])
        self.assertIn("NTR_GIFTS_2008", (SRC / "game_ie1jp.h").read_text(encoding="utf-8"))


@unittest.skipUnless(compiler() and os.name != "nt", "no C++ compiler")
class HooksTest(unittest.TestCase):
    def test_hooks(self):
        for game in ("ie2fr", "ie2en", "ie1", "ie1es", "ie1jp"):
            with self.subTest(game), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / "test"
                build = subprocess.run(
                    [compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", f'-DNTR_GAME_HEADER="game_{game}.h"',
                     "-I", ROOT / "runtime" / "include", "-I", SRC, SRC / "memory.cpp", SRC / "io.cpp",
                     SRC / "closed_services.cpp", ROOT / "tools" / "tests" / "cpp" / "closed_services_test.cpp", "-o", exe],
                    capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stderr[-3000:])
                run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
