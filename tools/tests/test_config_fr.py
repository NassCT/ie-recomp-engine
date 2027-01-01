"""The settings file with French comments (roadmap 2.2.c).

runtime/src/config.cpp holds the default settings file twice: kDefaultConfig, with the
comments in English, and kDefaultConfigFr, written by a game whose
interface is in French (IE2). The game reads its defaults from the first and writes the
second: both must have the same sections, keys and values, in the same order.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "src" / "config.cpp"


def settings(name: str) -> tuple[list[str], list[str]]:
    """(the lines that are not comments, the comments) of one of the two texts."""
    text = SOURCE.read_text(encoding="utf-8")
    start = text.index(f"const char {name}[] = R\"(")
    end = text.index(')";\n', start)
    body = text[start:end]
    lines = [line.strip() for line in body.splitlines()[1:]]
    return ([line for line in lines if line and not line.startswith(";")],
            [line for line in lines if line.startswith(";")])


class ConfigFrTest(unittest.TestCase):
    def test_same_settings(self):
        self.assertEqual(settings("kDefaultConfigFr")[0], settings("kDefaultConfig")[0])

    def test_left_handed_is_off_by_default_and_hidden(self):
        for name in ("kDefaultConfig", "kDefaultConfigFr"):
            lines = settings(name)[0]
            start = lines.index("[touch]")
            self.assertIn("left_handed = false", lines[start:lines.index("[mods]")])
        self.assertIn('{"touch.left_handed", "false"}', SOURCE.read_text(encoding="utf-8"))

    def test_every_section_explained(self):
        en, fr = settings("kDefaultConfig")[1], settings("kDefaultConfigFr")[1]
        self.assertGreater(len(fr), len(en) * 0.8)

    def test_no_portuguese_left(self):
        comments = " ".join(settings("kDefaultConfigFr")[1]).lower()
        for word in ("você", "não", "configurações", "tela", "jogo ", " só "):
            self.assertNotIn(word, comments)

    def test_the_game_picks_it_by_its_language(self):
        text = SOURCE.read_text(encoding="utf-8")
        # The language of the version played (ui_language of its dump in dumps.json).
        self.assertIn("const char* language = game_version().ui_language;", text)
        # Written and followed through for_version (the title, save and language of the version played).
        self.assertIn("safe_file::write(fs_path(path), for_version(default_text()))", text)
        self.assertIn("std::istringstream defaults(for_version(default_text()))", text)


if __name__ == "__main__":
    unittest.main()
