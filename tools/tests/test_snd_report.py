"""tools/snd_report.py: music, effects and voices told apart in a sound driver log (roadmap 1.6.b)."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from snd_report import parse, voices  # noqa: E402

# a[3]: format in bits 24-25 (2 = ADPCM), loop in bits 26-27 (1 = repeat, 2 = once)
REPEAT, ONCE = (2 << 24) | (1 << 26), (2 << 24) | (2 << 26)
LOG = f"""[peek] frame 10
[snd] cmd 14 02000003 0223D000 00000400 {REPEAT:08X}
[snd] cmd 20 00000008 0000007F 00000000 00000000
[snd] cmd 14 02000005 023CF870 00000100 {ONCE:08X}
[snd] cmd 14 02560007 022A23D8 00000E5D {ONCE:08X}
[snd] cmd 14 0267000B 022A23D8 00000E5D {ONCE:08X}
[snd] cmd 14 02000006 022B0000 00000E5D {ONCE:08X}
"""


class SndReportTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "snd.log"
        self.path.write_text(LOG)

    def tearDown(self):
        self.tmp.cleanup()

    def test_parse(self):
        starts = parse(str(self.path))
        self.assertEqual(len(starts), 5)
        self.assertEqual((starts[0]["channel"], starts[0]["format"], starts[0]["loop"]), (3, "ADPCM", "repeat"))
        self.assertEqual(starts[1]["length"], 0x400)

    def test_one_voice(self):
        found = voices(parse(str(self.path)))
        # the pair on channels 7 and 11; the long sample alone on channel 6 is not a voice
        self.assertEqual([(v["channel"], v["addr"]) for v in found], [(11, 0x022A23D8)])


if __name__ == "__main__":
    unittest.main()
