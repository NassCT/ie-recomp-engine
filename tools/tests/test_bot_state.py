"""Bot mode savestates: "state save N" / "state load N" over the bot pipe (drive.py "ss N" /
"sl N") put the game back where it was saved.

On the title screen of Inazuma Eleven 1: save to slot 1, a screenshot, touch "Nouvelle partie"
(the name screen opens), load slot 1, a screenshot: the same image as the first one, and the
slot's file is in NTR_DATA_DIR/savestates.

Out of range slots ("ss 7": the engine has 6) reply with a clear error, without the game.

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


if __name__ == "__main__":
    unittest.main()
