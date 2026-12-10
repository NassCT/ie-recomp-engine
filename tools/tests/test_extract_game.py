"""Tests for tools/extract.py's game selector: per-game default paths (same rule as analyze.py)."""

import os
import unittest
from pathlib import Path
from unittest import mock

import extract

ROOT = Path(extract.__file__).resolve().parent.parent


class ExtractGameTest(unittest.TestCase):
    def setUp(self):
        env = mock.patch.dict(os.environ)
        env.start()
        self.addCleanup(env.stop)
        os.environ.pop("NTR_GAME", None)

    def test_default_game_is_ie2fr(self):
        args = extract.parse_args(["rom.nds"])
        self.assertEqual((args.out, args.config, args.pak),
                         (ROOT / "build" / "extract-ie2fr", ROOT / "config" / "ie2fr", ROOT / "build" / "ie2fr.pak"))

    def test_game_sets_all_three_paths(self):
        args = extract.parse_args(["rom.nds", "--game", "ie2fr"])
        self.assertEqual((args.out, args.config, args.pak),
                         (ROOT / "build" / "extract-ie2fr", ROOT / "config" / "ie2fr", ROOT / "build" / "ie2fr.pak"))

    def test_env_selects_game(self):
        os.environ["NTR_GAME"] = "xyz"
        self.assertEqual(extract.parse_args(["rom.nds"]).config, ROOT / "config" / "xyz")

    def test_explicit_path_wins(self):
        args = extract.parse_args(["rom.nds", "--game", "ie2fr", "--out", "elsewhere"])
        self.assertEqual(args.out, Path("elsewhere"))
        self.assertEqual(args.pak, ROOT / "build" / "ie2fr.pak")


if __name__ == "__main__":
    unittest.main()
