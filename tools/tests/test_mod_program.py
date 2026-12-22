"""arm9.bin.bps, a mod's changes to the data of the main program (roadmap 4.2.a).

Compiles and runs tools/tests/cpp/mod_program_test.cpp against runtime/src/mod_program.cpp,
nitro.cpp and package.cpp: reading the cartridge's program (compressed or not, corrupt), what a
patch may change (data) and may not (start area, code, addresses of functions, ITCM, autoload
list), other versions, sizes, and hostile patches (bounds, huge numbers, random actions), also
under ASan and UBSan. Needs a C++20 compiler. Then checks how mods.cpp and boot.cpp use it.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_cpp_units import _compiler, _supports_asan_ubsan

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ModProgramCppTest(unittest.TestCase):
    def _build_and_run(self, flags: list[str]) -> None:
        src = ROOT / "runtime" / "src"
        sources = [src / name for name in ("mod_program.cpp", "nitro.cpp", "package.cpp", "files.cpp", "lang.cpp")]
        sources.append(ROOT / "tools" / "tests" / "cpp" / "mod_program_test.cpp")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("mod_program_test.exe" if os.name == "nt" else "mod_program_test")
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
            run = subprocess.run([str(exe), tmp], env=env, capture_output=True, text=True, timeout=120,
                                 encoding="utf-8", errors="replace")
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_mod_program(self):
        self._build_and_run([])

    def test_mod_program_asan_ubsan(self):
        if not _supports_asan_ubsan(_compiler()):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"])


if __name__ == "__main__":
    unittest.main()
