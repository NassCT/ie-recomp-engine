"""Native music in savestates (roadmap 4.9): a state saved while the native music plays goes on
with the same music after a load, instead of starting the song again.

The route of test_ie2_newgame.py with [audio] native_sound on (NTR_NATIVE_SOUND=1): the opening
cutscene's track (M206) plays from about frame 7300. A first run saves slot 1 at frame 9000 and
goes on to 9400 without input, recording its sound (NTR_WAV); a second run loads the state at
frame 10 and plays 400 frames more, recording too. The second run's sound after the load must be the first
run's after its save, sample for sample: the native player (section NMUS of the state) and the
DS channels are restored together. NTR_STATE_VERIFY also checks that the state loaded and saved
again is the same bytes.

Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About a minute.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
import wave
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, route

SAVE_FRAME = 9000
AFTER = 400


def samples(path: Path) -> bytes:
    with wave.open(str(path)) as w:
        return w.readframes(w.getnframes())


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class NativeMusicStateTest(unittest.TestCase):
    @staticmethod
    def run_game(data: Path, **env) -> str:
        e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_NATIVE_SOUND="1", NTR_LOG_MUSIC="1",
                 NTR_RTC="2010-07-01 12:00:00", NTR_DATA_DIR=str(data), NTR_SAVE=str(data / "t.sav"),
                 **{k: str(v) for k, v in env.items()})
        e.pop("NTR_MODS", None)
        r = subprocess.run([str(EXE)], cwd=GAME, env=e, capture_output=True, text=True, errors="replace", timeout=900)
        return r.stdout + r.stderr

    def test_music_goes_on_after_a_load(self):
        with tempfile.TemporaryDirectory() as tmp:
            first = Path(tmp) / "first"
            first.mkdir()
            # no input after the save: the second run has none after its load
            steps = [s for s in route().split(";") if int(s.split("-")[1].split(":")[0]) < SAVE_FRAME]
            out = self.run_game(first, NTR_INPUT=";".join(steps), NTR_STATE_SAVE=SAVE_FRAME, NTR_EXIT_FRAME=SAVE_FRAME + AFTER,
                                NTR_WAV=first / "a.wav")
            self.assertIn("slot 1 saved", out, out[-2000:])
            self.assertIn("m206: native music", out, out[-2000:])
            second = Path(tmp) / "second"
            shutil.copytree(first, second)
            out = self.run_game(second, NTR_STATE_LOAD=10, NTR_STATE_VERIFY=1, NTR_EXIT_FRAME=10 + AFTER,
                                NTR_WAV=second / "b.wav")
            self.assertIn("slot 1 loaded", out, out[-2000:])
            self.assertIn("[state] roundtrip identical", out, out[-2000:])
            self.assertNotIn("could not be restored", out)
            a, b = samples(first / "a.wav"), samples(second / "b.wav")
            # the last 300 frames of the second run (5 s; 4 bytes a sample)
            tail = b[-300 * 546 * 4:]
            self.assertGreater(len(set(tail)), 16, "silent: no music after the load")
            self.assertTrue(tail in a, "the music after the load is not the music after the save")


if __name__ == "__main__":
    unittest.main()
