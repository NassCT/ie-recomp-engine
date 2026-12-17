"""C++ unit tests (standard + ASan/UBSan) for DS-C01, DS-C05, DS-I07, and DS-I09.

Compiles and runs tools/tests/cpp/mem_bundle_config_test.cpp against the real runtime
sources (memory.cpp, bundle.cpp, config.cpp, dispatch.cpp, package.cpp, files.cpp,
hash.cpp, lang.cpp):
- DS-C01: 2 KiB palette/OAM slow-path mirroring across 0x05000800..0x05000FFF and
  0x07000800..0x07000FFF with zero heap OOB under ASan + UBSan.
- DS-C05: Android bundle Zip Slip rejection for absolute paths, drive prefixes,
  backslashes, embedded NULs, and '..' traversal.
- DS-I07: Overlay unload identity check preserving newer overlapping overlays.
- DS-I09: Atomic .ini writes with .tmp cleanup, invalid bool fallback to built-in
  default (including default=true), and strict integer parsing rejecting trailing
  garbage such as "35abc" / "77abc".
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORBIDDEN = re.compile(r"\b(missing|not found|error|failed)\b", re.I)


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


def _runtime_sources() -> list[Path]:
    src = ROOT / "runtime" / "src"
    return [
        src / "memory.cpp",
        src / "bundle.cpp",
        src / "config.cpp",
        src / "dispatch.cpp",
        src / "package.cpp",
        src / "files.cpp",
        src / "hash.cpp",
        src / "lang.cpp",
        ROOT / "tools" / "tests" / "cpp" / "mem_bundle_config_test.cpp",
    ]


@unittest.skipUnless(_compiler(), "no C++ compiler")
class MemBundleConfigCppTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"mem_bundle_config_{label}.exe" if os.name == "nt" else f"mem_bundle_config_{label}")
            work = Path(tmp) / "work"
            work.mkdir()
            cmd = [
                compiler, "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                *extra_flags,
                "-DNTR_KNOWN_DUMPS_HEADER=\"known_dumps_ie2fr.h\"",
                "-DNTR_GAME_HEADER=\"game_ie2fr.h\"",
                "-I", str(ROOT / "runtime" / "include"),
                "-I", str(src),
                *map(str, _runtime_sources()),
                "-pthread",
                "-o", str(exe),
            ]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"build ({label}) failed:\n{build.stderr}")
            env = dict(os.environ)
            if extra_flags:
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe), str(work)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "ok", run.stdout)

    def test_standard_build(self):
        self._build_and_run([], "std")

    def test_asan_ubsan_build(self):
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")


class MemBundleConfigLogHygieneTest(unittest.TestCase):
    def test_normal_logs_have_no_recomp_launcher_triggers(self):
        for rel in (
            "runtime/src/memory.cpp",
            "runtime/src/bundle.cpp",
            "runtime/src/config.cpp",
            "runtime/src/dispatch.cpp",
        ):
            text = (ROOT / rel).read_text(encoding="utf-8")
            for m in re.finditer(r'NTR_LOG\s*\(\s*"([^"]+)"', text):
                self.assertIsNone(FORBIDDEN.search(m.group(1)), f"{rel}: {m.group(1)}")


if __name__ == "__main__":
    unittest.main()
