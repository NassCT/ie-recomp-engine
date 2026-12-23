"""The game's side of the online state protocol (docs/online/STATE-PROTOCOL.md): the notebook and its
sum, batches, full states, cuts, the sealed exact moment. No game file, no server."""
import os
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

    @unittest.skipIf(os.name == "nt", "POSIX paths")
    def test_moment_and_card(self):
        """An exact moment taken back brings the save of its session too: without the server, a lost match does not
        open a new game over the character."""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "online_session_test"
            src, game, cpp = ROOT / "runtime" / "src", ROOT / "runtime" / "game", ROOT / "tools" / "tests" / "cpp"
            built = subprocess.run(
                [CXX, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(cpp / "session_link"),
                 "-I", str(ROOT / "runtime" / "include"), "-I", str(src), str(cpp / "online_session_test.cpp"),
                 *(str(src / n) for n in ("online_session.cpp", "online_state.cpp", "json.cpp", "hash.cpp")),
                 *(str(game / n) for n in ("save_file.cpp", "layout.cpp")), "-pthread", "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            for step in ("keep", "resume"):
                run = subprocess.run([str(exe), step, tmp], capture_output=True, text=True, timeout=60)
                self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), step + ": " + run.stdout + run.stderr)

    def test_match_called_off_while_opening(self):
        """The other player leaves in the frame between the kept game and the lobby: the world is not opened anew."""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "online_start_test"
            src, cpp = ROOT / "runtime" / "src", ROOT / "tools" / "tests" / "cpp"
            built = subprocess.run(
                [CXX, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", '-DNTR_GAME_HEADER="game_ie2fr.h"',
                 "-I", str(ROOT / "runtime" / "include"), "-I", str(src), str(cpp / "online_start_test.cpp"),
                 str(src / "online_start.cpp"), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
