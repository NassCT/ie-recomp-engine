"""data.json, the changes of a mod inside the game's tables, texts and packs (docs/modding/MODS.md).

Compiles and runs tools/tests/cpp/mod_data_test.cpp against runtime/src/mod_data.cpp, then again under ASan and UBSan.
Needs a C++20 compiler."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_cpp_units import _compiler, _supports_asan_ubsan

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ModDataCppTest(unittest.TestCase):
    def _build_and_run(self, flags: list[str]) -> None:
        src = ROOT / "runtime" / "src"
        sources = [src / name for name in ("mod_data.cpp", "json.cpp", "package.cpp", "files.cpp", "lang.cpp")]
        sources.append(ROOT / "tools" / "tests" / "cpp" / "mod_data_test.cpp")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("mod_data_test.exe" if os.name == "nt" else "mod_data_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *flags,
                 '-DNTR_KNOWN_DUMPS_HEADER="known_dumps_ie2fr.h"', '-DNTR_GAME_HEADER="game_ie2fr.h"',
                 "-I", str(ROOT / "runtime" / "include"), "-I", str(src), *map(str, sources), "-pthread", "-o", str(exe)],
                capture_output=True, text=True, encoding="utf-8", errors="replace")
            self.assertEqual(build.returncode, 0, build.stderr)
            env = dict(os.environ)
            if flags:
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=120, encoding="utf-8", errors="replace")
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_mod_data(self):
        self._build_and_run([])

    @unittest.skipUnless(_compiler() and _supports_asan_ubsan(_compiler()), "no ASan/UBSan")
    def test_mod_data_asan_ubsan(self):
        self._build_and_run(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"])


if __name__ == "__main__":
    unittest.main()
