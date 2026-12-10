"""tools/ie2_music.py: the names of IE1's and IE2's music for music mods (roadmap 1.6.b).

Made-up sound.pkh/.pkb, .SAD header and bgm_collection.bin (no game data): the sequenced tracks
are the bundles whose first part is a "smdl", named at +0x20 without the extension; a stream's
loop flag, channels, rate and length come from its "sadl" header and size; the music player's
titles are keyed by track name. IE1's sound.ph/.pb: 32-byte records (name, offset, size), a track
is a "smdl" with a "swdl" of the same name. `compare` matches names in lower case.
"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie2_music  # noqa: E402


def bundle(magic: bytes, name: str) -> bytes:
    part = bytearray(0x40)
    part[0:4] = magic
    part[0x20:0x20 + len(name)] = name.encode()
    return struct.pack("<4I", 0x10, 0x50, 0x50, 0x40) + bytes(part)


class Ie2MusicTest(unittest.TestCase):
    def test_sequences(self):
        entries = [bundle(b"smdl", "M207.SMD"), bundle(b"sedl", "3D_071.SED"), bundle(b"smdl", "J15.SMD")]
        pkb, pkh = b"", b""
        for k, e in enumerate(entries):
            pkh += struct.pack("<4I", k, len(pkb), len(e), 0)
            pkb += e
        self.assertEqual(ie2_music.sequences(pkh, pkb), ["J15", "M207"])

    def test_stream(self):
        sad = bytearray(0x100 + 2 * 16 * 1000)
        sad[0:4] = b"sadl"
        sad[0x31], sad[0x32], sad[0x33] = 1, 2, 0xB4  # loops, stereo, Procyon at 32728 Hz
        info = ie2_music.stream(bytes(sad))
        self.assertEqual((info["loops"], info["channels"], info["rate"]), (True, 2, 32728))
        self.assertAlmostEqual(info["seconds"], 30000 / 32728)
        sad[0x31], sad[0x32], sad[0x33] = 0, 1, 0x72  # once, mono, IMA-ADPCM at 16364 Hz
        info = ie2_music.stream(bytes(sad))
        self.assertEqual((info["loops"], info["channels"], info["rate"]), (False, 1, 16364))
        self.assertAlmostEqual(info["seconds"], 64000 / 16364)
        self.assertIsNone(ie2_music.stream(b"RIFF" + bytes(300)))

    def test_ie1_sequences(self):
        files = [("M01.SMD", b"smdl"), ("M01.SWD", b"swdl"), ("2D_000.SED", b"sedl"), ("2D_000.SWD", b"swdl"),
                 ("J15.SMD", b"smdl")]  # J15: no bank, not a track
        ph, pb = b"", b""
        for name, magic in files:
            part = magic + bytes(0x3C)
            ph += name.encode().ljust(24, b"\0") + struct.pack("<II", len(pb), len(part))
            pb += part
        self.assertEqual(sorted(ie2_music.ph_files(ph, pb)), sorted(n for n, _ in files))
        self.assertEqual(list(ie2_music.ph_sequences(ph, pb)), ["M01"])

    def test_compare(self):
        a = [{"name": "M207", "digest": "1"}, {"name": "TITLE", "digest": "2"}, {"name": "M01", "digest": "3"}]
        b = [{"name": "m207", "digest": "1"}, {"name": "TITLE", "digest": "9"}, {"name": "P19", "digest": "4"}]
        self.assertEqual(ie2_music.compare(a, b), {"only_first": ["M01"], "only_second": ["P19"], "different": ["TITLE"]})

    def test_titles(self):
        rec = bytearray(144)
        rec[0:4] = b"M206"
        rec[16:16 + 9] = b"Test song"
        got = ie2_music.titles(bytes(rec) * 2, lambda b: b.split(b"\0")[0].decode())
        self.assertEqual(got, {"m206": "Test song"})


if __name__ == "__main__":
    unittest.main()
