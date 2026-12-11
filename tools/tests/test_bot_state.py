"""Bot mode savestates: "state save N" / "state load N" over the bot pipe (drive.py "ss N" /
"sl N") put the game back where it was saved.

On the title screen of Inazuma Eleven 1: save to slot 1, a screenshot, touch "Nouvelle partie"
(the name screen opens), load slot 1, a screenshot: the same image as the first one, and the
slot's file is in NTR_DATA_DIR/savestates.

Out of range slots ("ss 7": the engine has 6) reply with a clear error, without the game.

When the game restarts itself (a lost match resets the system; host.cpp relaunch() starts a new
process on the same pipes), drive.py carries on with the new process and its replies stay in
step: a fake game (a Python script speaking the bot protocol) restarts once, without the game.

Integration test: skipped without build/cmake-rel-ie1/game/ie1(.exe) and its ie1.pak. About ten
seconds.
"""

import contextlib
import io
import os
import socket
import sys
import tempfile
import threading
import unittest
from pathlib import Path

from .test_ie1_boot import EXE, GAME

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bot"))
import drive  # noqa: E402


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class BotStateTest(unittest.TestCase):
    def test_load_returns_to_the_saved_frame(self):
        with tempfile.TemporaryDirectory() as tmp:
            g = drive.Game(str(EXE), tmp, f"{tmp}/test.sav", {"NTR_RTC": "2026-12-08 01:00:00"})
            try:
                for c in ("w 1000", "t 128 96 4 600", "ss 1", "shot saved", "t 128 98 4 150", "shot moved",
                          "sl 1", "shot loaded"):
                    self.assertNotEqual(g.run(c), "?", c)
            finally:
                g.run("quit")
                g.p.wait(timeout=30)
                g.log.close()
                g.inp.close()
            shots = {n: (Path(tmp) / "shots" / f"{n}.bmp").read_bytes() for n in ("saved", "moved", "loaded")}
            self.assertNotEqual(shots["saved"], shots["moved"], "the touch changed nothing")
            self.assertEqual(shots["saved"], shots["loaded"])
            self.assertTrue(list((Path(tmp) / "savestates").glob("*-slot1.state")))


class SlotRangeTest(unittest.TestCase):
    """No game: a Game whose pipe is never written to, so an out-of-range slot must not reach it."""

    def game(self):
        g = drive.Game.__new__(drive.Game)
        g.frame = 0
        g.send = lambda s: self.fail(f"sent to the game: {s}")
        return g

    def test_out_of_range_slots_say_so(self):
        g = self.game()
        for cmd in ("ss 7", "sl 7", "ss 0", "sl 9"):
            out = g.run(cmd)
            self.assertTrue(out.startswith("error: no savestate slot"), out)
            self.assertIn("1-6", out)
        self.assertIn("nothing saved", g.run("ss 7"))
        self.assertIn("nothing loaded", g.run("sl 7"))

    @unittest.skipUnless(hasattr(socket, "AF_UNIX"), "the bot's control socket is a Unix socket")
    def test_client_reports_the_error_on_stderr(self):
        with tempfile.TemporaryDirectory() as tmp:
            g = self.game()
            g.d = tmp
            g.inp = io.StringIO()
            os.makedirs(tmp, exist_ok=True)
            srv = socket.socket(socket.AF_UNIX); srv.bind(f"{tmp}/ctl"); srv.listen(1)

            def one():
                c, _ = srv.accept()
                c.sendall(g.run(c.recv(4096).decode().strip()).encode()); c.close()
            t = threading.Thread(target=one); t.start()
            err = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err), \
                    self.assertRaises(SystemExit) as e:
                drive.client(tmp, "ss 7")
            t.join(); srv.close()
            self.assertEqual(e.exception.code, 1)
            self.assertIn("no savestate slot 7", err.getvalue())


FAKE_GAME = r'''#!PYTHON
# The bot protocol of host.cpp, enough for drive.Game: "frame N", reads answered with the
# generation, "input" ends a frame. Generations below FAKE_RESTARTS (1) restart after 3 frames
# like relaunch().
import os, subprocess, sys
gen = int(os.environ.get("FAKE_GEN", "0"))
out = open(os.environ["NTR_BOT_TO"], "w"); inp = open(os.environ["NTR_BOT_FROM"])
frame = 0
while True:
    if gen < int(os.environ.get("FAKE_RESTARTS", "1")) and frame == 3:
        print("[host] restarting the game", flush=True)
        # like SDL_CreateProcess in the background: the new game's stdout is not the log
        subprocess.Popen([sys.executable, __file__], env=dict(os.environ, FAKE_GEN=str(gen + 1)),
                         stdout=subprocess.DEVNULL, start_new_session=True)
        sys.exit(0)
    out.write(f"frame {gen * 1000 + frame}\n"); out.flush()
    for line in inp:
        if line.startswith("read"):
            out.write(f"data {gen:02x}\n"); out.flush()
        elif line.startswith("quit"):
            sys.exit(0)
        elif line.startswith("input"):
            break
    frame += 1
'''


@unittest.skipUnless(hasattr(os, "mkfifo"), "the bot talks to the game through named pipes (Unix only)")
class RestartTest(unittest.TestCase):
    def test_commands_stay_in_step_after_the_game_restarts(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "fake-game"
            exe.write_text(FAKE_GAME.replace("PYTHON", sys.executable))
            exe.chmod(0o755)
            work = Path(tmp) / "w"
            work.mkdir()
            g = drive.Game(str(exe), str(work), f"{work}/t.sav", {})
            try:
                self.assertEqual(g.run("r 0 1"), "00")
                self.assertEqual(g.run("w 5"), "frame 1002")  # 3 frames, restart, 2 more frames
                self.assertEqual(g.run("r 0 1"), "01")  # the new game answers, not one line late
                self.assertEqual(g.run("w 1"), "frame 1003")
            finally:
                g.run("quit")
                g.log.close()
                g.inp.close()

    def test_the_restart_line_may_reach_the_log_after_the_pipe_closes(self):
        # host.cpp closes the bot pipes in session_end(), before its stdout (the log) is flushed
        late = FAKE_GAME.replace('''        print("[host] restarting the game", flush=True)''',
                                 '''        out.close(); import time; time.sleep(0.5)
        print("[host] restarting the game", flush=True)''')
        self.assertNotEqual(late, FAKE_GAME)
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "fake-game"
            exe.write_text(late.replace("PYTHON", sys.executable))
            exe.chmod(0o755)
            work = Path(tmp) / "w"
            work.mkdir()
            g = drive.Game(str(exe), str(work), f"{work}/t.sav", {})
            try:
                self.assertEqual(g.run("w 5"), "frame 1002")
                self.assertEqual(g.run("r 0 1"), "01")
            finally:
                g.run("quit")
                g.log.close()
                g.inp.close()

    def test_a_restarted_game_can_restart_again(self):
        # the second restart is not in our log: the restarted game's stdout is not ours
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "fake-game"
            exe.write_text(FAKE_GAME.replace("PYTHON", sys.executable))
            exe.chmod(0o755)
            work = Path(tmp) / "w"
            work.mkdir()
            g = drive.Game(str(exe), str(work), f"{work}/t.sav", {"FAKE_RESTARTS": "2"})
            try:
                self.assertEqual(g.run("w 8"), "frame 2002")  # 1, 2, 1000-1002, 2000-2002
                self.assertEqual(g.run("r 0 1"), "02")
            finally:
                g.run("quit")
                g.log.close()
                g.inp.close()

    def test_a_game_that_exits_is_still_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "fake-game"
            exe.write_text(FAKE_GAME.replace("PYTHON", sys.executable).replace('print("[host] restarting the game", flush=True)', 'sys.exit(0)'))
            exe.chmod(0o755)
            g = drive.Game(str(exe), tmp, f"{tmp}/t.sav", {})
            with self.assertRaises(EOFError):
                g.run("w 5")
            g.log.close()
            g.inp.close()


    def test_relative_exe_and_package(self):
        # BOT.md starts the game as build/cmake-rel-ie2fr/game/ie2, a path relative to the
        # checkout, while the game runs in its own folder; PAK=<file> is its first argument
        logs = FAKE_GAME.replace('gen = int(', 'print("argv", sys.argv[1:], flush=True)\ngen = int(')
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "game" / "fake-game"
            exe.parent.mkdir()
            exe.write_text(logs.replace("PYTHON", sys.executable))
            exe.chmod(0o755)
            work = Path(tmp) / "w"
            work.mkdir()
            pak = Path(tmp) / "other.pak"
            g = drive.Game(os.path.relpath(exe), str(work), f"{work}/t.sav",
                           {"PAK": os.path.relpath(pak), "FAKE_RESTARTS": "0"})
            try:
                self.assertEqual(g.run("w 2"), "frame 2")
            finally:
                g.run("quit")
                g.p.wait(timeout=10)
                g.log.close()
                g.inp.close()
            self.assertIn(f"argv ['{pak}']", (work / "log").read_text())


if __name__ == "__main__":
    unittest.main()
