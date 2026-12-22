"""The game's side of the online state protocol (docs/online/STATE-PROTOCOL.md): the notebook and its
sum, batches, full states, cuts, the sealed exact moment. No game file, no server."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CXX = shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")


@unittest.skipUnless(CXX, "no C++ compiler")
class OnlineState(unittest.TestCase):
    def test_conversation(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "online_state_test"
            src = ROOT / "runtime" / "src"
            built = subprocess.run(
                [CXX, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"),
                 str(ROOT / "tools" / "tests" / "cpp" / "online_state_test.cpp"),
                 *(str(src / n) for n in ("online_state.cpp", "json.cpp", "hash.cpp")), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
