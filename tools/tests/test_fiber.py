"""The fibers' context switch (runtime/src/fiber.cpp), on its own (roadmap 2.7.e).

The switch is hand-written assembly: x86-64 (Windows and System V) and ARM64 (AAPCS64, for
Android). tools/tests/fiber/fiber_check.cpp makes two fibers that switch back and forth deep
in recursive calls; values kept in callee-saved registers (integer and floating point) must
survive, and both fibers must compute the same totals on every machine. Built and run for the
host with g++; for ARM64 with aarch64-linux-gnu-g++ and run with qemu-aarch64 when both are
installed (apt install g++-aarch64-linux-gnu qemu-user), else that test is skipped.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCES = [ROOT / "tools" / "tests" / "fiber" / "fiber_check.cpp", ROOT / "runtime" / "src" / "fiber.cpp"]
FLAGS = ["-std=c++20", "-O2", "-I", str(ROOT / "runtime" / "src"), "-I", str(ROOT / "runtime" / "include")]


def build_and_run(compiler: str, runner: list[str], extra: list[str]) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "fiber_check"
        subprocess.run([compiler, *FLAGS, *extra, *map(str, SOURCES), "-o", str(exe)], check=True,
                       capture_output=True, text=True)
        run = subprocess.run([*runner, str(exe)], capture_output=True, text=True, timeout=300)
    if run.returncode != 0:
        raise AssertionError(f"exit {run.returncode}\n{run.stdout}\n{run.stderr}")
    return run.stdout


HOST = sys.platform.startswith("linux") and shutil.which("g++")
ARM64 = shutil.which("aarch64-linux-gnu-g++") and shutil.which("qemu-aarch64")


class FiberTest(unittest.TestCase):
    @unittest.skipUnless(HOST, "needs Linux and g++")
    def test_host(self):
        out = build_and_run("g++", [], [])
        self.assertIn("ok", out)
        self.__class__.host_out = out

    @unittest.skipUnless(HOST and ARM64, "needs aarch64-linux-gnu-g++ and qemu-aarch64")
    def test_arm64(self):
        out = build_and_run("aarch64-linux-gnu-g++", ["qemu-aarch64", "-L", "/usr/aarch64-linux-gnu"], ["-static"])
        self.assertIn("ok", out)
        # The same work gives the same totals as on the host.
        host = build_and_run("g++", [], [])
        self.assertEqual(out, host)


if __name__ == "__main__":
    unittest.main()
