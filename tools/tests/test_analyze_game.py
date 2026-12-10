"""Tests for the game selector of tools/analyze.py (--game / NTR_GAME)."""

import os
import tempfile
import unittest
from argparse import Namespace
from pathlib import Path
from unittest import mock

import analyze


class GameSelectorTest(unittest.TestCase):
    def setUp(self):
        env = mock.patch.dict(os.environ)
        env.start()
        self.addCleanup(env.stop)
        os.environ.pop("NTR_GAME", None)

    def test_default_game_is_ie2fr(self):
        self.assertEqual(analyze.parse_game([]), "ie2fr")

    def test_env_selects_game(self):
        os.environ["NTR_GAME"] = "xyz"
        self.assertEqual(analyze.parse_game([]), "xyz")

    def test_flag_wins_over_env(self):
        os.environ["NTR_GAME"] = "xyz"
        self.assertEqual(analyze.parse_game(["--game", "ie2fr", "manifest"]), "ie2fr")

    def test_game_dir(self):
        self.assertEqual(analyze.game_dir("ie2fr"), analyze.ROOT / "config" / "ie2fr")

    def test_unknown_game_lists_choices(self):
        with self.assertRaises(SystemExit) as ctx:
            analyze.game_dir("xyz")
        message = str(ctx.exception)
        for part in ("unknown game 'xyz'", "ie2fr"):
            self.assertIn(part, message)

    def test_work_dirs_per_game(self):
        self.assertEqual(analyze.work_dir("dsd", "ie2fr"), analyze.ROOT / "build" / "dsd-ie2fr")

    def test_every_build_dir_is_per_game(self):
        # A hard-coded build/<dir> would let one game overwrite the other's files (e.g. Ghidra's -overwrite).
        source = Path(analyze.__file__).read_text(encoding="utf-8")
        self.assertNotIn('ROOT / "build" /', source)

    @unittest.skipUnless(os.name == "nt", "Windows only")
    def test_tool_path_finds_exe_on_windows(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "dsd.exe"
            exe.write_bytes(b"")
            os.environ.pop("DSD_TEST", None)
            self.assertEqual(analyze.tool_path("DSD_TEST", Path(tmp) / "dsd"), exe)

    def test_dsd_rejects_wrong_dump(self):
        with tempfile.TemporaryDirectory() as tmp:
            rom = Path(tmp) / "not ie2.nds"
            rom.write_bytes(b"\x00" * 1024)
            fake_dsd = Path(tmp) / "dsd.exe"
            fake_dsd.write_bytes(b"")
            version = mock.Mock(stdout="ds-decomp-cli 0.12.1\n")
            with mock.patch.object(analyze, "GAME", "ie2fr"), \
                    mock.patch.object(analyze, "CONFIG", analyze.game_dir("ie2fr")), \
                    mock.patch.object(analyze, "tool_path", return_value=fake_dsd), \
                    mock.patch.object(analyze.subprocess, "run", return_value=version):
                with self.assertRaises(SystemExit) as ctx:
                    analyze.cmd_dsd(Namespace(rom=rom, force=False))
        self.assertIn("233487cc", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
