"""Native sound effects in savestates (roadmap 4.9): a state saved while a native sound effect
plays goes on with the same sound after a load, sample for sample.

The route of test_ie2_newgame.py with [audio] native_sound on (NTR_NATIVE_SOUND=1, the music and
the sound effects native): the title screen's jingle (3D_901.SED, a sound effect of six notes
over six seconds) starts at frame 2504. A first run saves slot 1 at frame 2600, while it plays,
and goes on 300 frames without input (the route has none then), recording its sound (NTR_WAV); a
second run loads the state at frame 10 and plays 300 frames more. The second run's sound after the load, the rest of the sound
effect included, must be the first run's after its save: the native players (section NSFX of the
state, after the music's NMUS) and the DS channels are restored together.

Integration test, like test_ie2_newgame.py: skipped without build/cmake-rel-ie2fr/game/ie2(.exe)
and its ie2firestorm.pak. About a minute.
"""
import shutil
import tempfile
import unittest
from pathlib import Path

from . import test_ie2_native_music_state as music_state
from .test_ie2_newgame import EXE, GAME, route

SAVE_FRAME = 2600
AFTER = 300
FRAME_BYTES = 546 * 4  # a frame of 16-bit stereo samples at 32 728 Hz (rounded down)


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class NativeSfxStateTest(unittest.TestCase):
    def test_sound_effect_goes_on_after_a_load(self):
        with tempfile.TemporaryDirectory() as tmp:
            first = Path(tmp) / "first"
            first.mkdir()
            steps = [s for s in route().split(";") if int(s.split("-")[1].split(":")[0]) < SAVE_FRAME]
            out = music_state.NativeMusicStateTest.run_game(first, NTR_INPUT=";".join(steps), NTR_STATE_SAVE=SAVE_FRAME,
                                                NTR_EXIT_FRAME=SAVE_FRAME + AFTER, NTR_WAV=first / "a.wav")
            self.assertIn("slot 1 saved", out, out[-2000:])
            self.assertRegex(out, r"\[sfx\] [1-9]\d* sound\(s\) saved in the state", out[-2000:])
            second = Path(tmp) / "second"
            shutil.copytree(first, second)
            out = music_state.NativeMusicStateTest.run_game(second, NTR_STATE_LOAD=10, NTR_STATE_VERIFY=1, NTR_EXIT_FRAME=10 + AFTER,
                                                NTR_WAV=second / "b.wav")
            self.assertIn("slot 1 loaded", out, out[-2000:])
            self.assertIn("[state] roundtrip identical", out, out[-2000:])
            self.assertRegex(out, r"\[sfx\] ([1-9]\d*) sound\(s\) in the state, \1 restored", out[-2000:])
            a, b = music_state.samples(first / "a.wav"), music_state.samples(second / "b.wav")
            # all but the first 2 frames after the load: the rest of the jingle, then the title screen
            after = b[-(AFTER - 2) * FRAME_BYTES:]
            self.assertGreater(len(set(after)), 16, "silent after the load")
            self.assertTrue(after in a, "the sound after the load is not the sound after the save")


if __name__ == "__main__":
    unittest.main()
