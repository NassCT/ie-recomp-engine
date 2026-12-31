"""The 2D that keeps what did not change (NTR_NATIVE_2D, runtime/src/kept_2d.h) gives the pictures of the 2D that
draws all, on made-up frames (tools/tests/cpp/kept_2d_test.cpp), and leaves lines as they were."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
CPP = ROOT / "tools" / "tests" / "cpp"
COMPILER = next((name for name in ("c++", "g++", "clang++") if shutil.which(name)), None)
SEEDS, FRAMES = range(1, 9), 400


@unittest.skipUnless(COMPILER, "no C++ compiler")
class Kept2dTest(unittest.TestCase):
    def build(self, folder: str, *flags: str) -> Path:
        exe = Path(folder) / "kept_2d_test"
        sources = [SRC / name for name in ("gpu2d.cpp", "vram.cpp", "memory.cpp", "art2d.cpp", "pool.cpp")]
        built = subprocess.run([COMPILER, "-std=c++20", "-Wall", "-Wextra", "-Werror", *flags, "-I", str(ROOT / "runtime" / "include"),
                                "-I", str(SRC), *map(str, sources), str(CPP / "kept_2d_test.cpp"), "-pthread", "-o", str(exe)],
                               capture_output=True, text=True)
        self.assertEqual(built.returncode, 0, built.stderr)
        return exe

    def frames(self, exe: Path, mode: str, seed: int, count: int) -> tuple[list[str], str]:
        env = {k: v for k, v in os.environ.items() if not k.startswith("NTR_")}
        run = subprocess.run([str(exe), str(seed), str(count)], env={**env, "NTR_NATIVE_2D": mode, "ASAN_OPTIONS": "detect_leaks=0"},
                             capture_output=True, text=True, timeout=600)
        self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout.splitlines(), run.stderr

    def test_same_pictures(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            exe = self.build(folder, "-O2")
            for seed in SEEDS:
                with self.subTest(seed=seed):
                    drawn, _ = self.frames(exe, "0", seed, FRAMES)
                    self.assertGreater(len(set(line.split()[1] for line in drawn)), FRAMES // 3)
                    self.assertEqual(drawn, self.frames(exe, "1", seed, FRAMES)[0])
                    checked, log = self.frames(exe, "2", seed, FRAMES)
                    self.assertEqual(drawn, checked)
                    self.assertNotIn("not what is drawn", log)

    def test_sanitized(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            flags = ("-fsanitize=address,undefined", "-fno-sanitize-recover=undefined")
            probe = Path(folder) / "probe.cpp"
            probe.write_text("int main() {}\n", encoding="utf-8")
            if subprocess.run([COMPILER, *flags, str(probe), "-o", str(Path(folder) / "probe")], capture_output=True).returncode:
                self.skipTest("no sanitizers")
            exe = self.build(folder, "-O1", *flags)
            self.assertEqual(self.frames(exe, "0", 99, 120)[0], self.frames(exe, "1", 99, 120)[0])


if __name__ == "__main__":
    unittest.main()
