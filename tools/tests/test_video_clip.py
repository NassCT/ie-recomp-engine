"""Videos of recorded sessions (tools/video_clip.py): which picture each file of the game goes to."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import smooth_check  # noqa: E402
import video_clip  # noqa: E402


class VideoClipTest(unittest.TestCase):
    def test_places(self):
        self.assertEqual(video_clip.place("0000100-0000-100.bmp", 100), 0)
        self.assertEqual(video_clip.place("0000101-0000-000.bmp", 100), 1)
        self.assertEqual(video_clip.place("0000101-5000-050.bmp", 100), 2)
        # 60 pictures a second for 59.83 frames: one more after some six seconds, so that the sound stays in step.
        self.assertEqual(video_clip.place("0000700-0000-100.bmp", 100), 602)

    def test_variables(self):
        self.assertEqual(video_clip.variables(["A=1", "B=x=y"]), {"A": "1", "B": "x=y"})
        with self.assertRaises(SystemExit):
            video_clip.variables(["A"])

    def test_inputs_of_the_bot(self):
        """tools/bot/drive.py's line "N keys x y" is what the game gets at its frame N (checked in a match)."""
        with tempfile.TemporaryDirectory() as tmp:
            inputs, out = Path(tmp) / "inputs.txt", Path(tmp) / "inputs.rec"
            inputs.write_text("4 - -1 -1\n5 A -1 -1\n6 A -1 -1\n7 - 20 30\n", encoding="utf-8")
            smooth_check.recording(inputs, out, "2026-07-01 12:00:00")
            self.assertEqual(out.read_text(encoding="utf-8"), "# rtc 2026-07-01 12:00:00\n5-6:A\n7-7:TOUCH@20,30\n")


if __name__ == "__main__":
    unittest.main()
