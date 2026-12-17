"""C++ unit tests for runtime security and core fixes (roadmap 1.7.c).

Compiles and runs tools/tests/cpp/security_units_test.cpp directly against runtime/src/
(io.cpp, nitro.cpp, package.cpp, json.cpp, hash.cpp, files.cpp, lang.cpp, discord.cpp,
rom.cpp): 64-bit REG_SQRT bounds, .pak overflow and overlap rejection, BLZ growth cap,
ZIP method=0 size check, EOCD comment length, DEFLATE max_size and start_size bounds,
JSON UTF-16 surrogate validation and locale-independent floats, SHA-256 of 0-byte files,
Discord UTF-8 boundary clipping, and null lazy ROM patches. Needs a C++20 compiler.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _supports_asan_ubsan(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run(
            [compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True, text=True)
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SecurityCppUnitsTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        src = ROOT / "runtime" / "src"
        sources = [
            src / "io.cpp",
            src / "nitro.cpp",
            src / "package.cpp",
            src / "json.cpp",
            src / "hash.cpp",
            src / "files.cpp",
            src / "lang.cpp",
            src / "discord.cpp",
            src / "rom.cpp",
            ROOT / "tools" / "tests" / "cpp" / "security_units_test.cpp",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"security_units_test_{label}.exe" if os.name == "nt" else f"security_units_test_{label}")
            cmd = [
                compiler, "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                *extra_flags,
                "-DNTR_KNOWN_DUMPS_HEADER=\"known_dumps_ie2fr.h\"",
                "-DNTR_GAME_HEADER=\"game_ie2fr.h\"",
                "-I", str(ROOT / "runtime" / "include"),
                "-I", str(src),
                *map(str, sources),
                "-pthread",
                "-o", str(exe),
            ]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"build ({label}) failed:\n{build.stderr}")
            env = dict(os.environ)
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe), tmp], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertIn("ok", run.stdout)

    def test_security_units(self):
        self._build_and_run([], "std")

    def test_security_units_asan_ubsan(self):
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")


if __name__ == "__main__":
    unittest.main()
