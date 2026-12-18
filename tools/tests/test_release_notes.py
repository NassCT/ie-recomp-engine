"""tools/release_notes.py: the release text of a kit, one block per language (roadmap 2.3.c)."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import release_notes  # noqa: E402


class ReleaseNotesTest(unittest.TestCase):
    def write(self, tmp, lang, text):
        (Path(tmp) / f"{lang}.md").write_text(text, encoding="utf-8")

    def test_blocks_english_first(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.write(tmp, "fr", "## 0.2.0\n\n### Ajouté\n- **Texte** : é.\n\n## 0.1.0\n\n- **Vieux** : x.\n")
            self.write(tmp, "en", "# Notes\n\n## 0.2.0\n\n### Added\n- **Text**: e.\n")
            out = release_notes.release_text("0.2.0", Path(tmp))
            self.assertTrue(out.startswith("<!-- lang:en -->\n### Added\n- **Text**: e."))
            self.assertIn("<!-- lang:fr -->\n### Ajouté\n- **Texte** : é.", out)
            self.assertNotIn("Vieux", out)

    def test_english_required(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.write(tmp, "en", "## 0.1.0\n\n### Added\n")
            self.write(tmp, "fr", "## 0.1.0\n\n- **Texte** : x.\n")
            with self.assertRaises(SystemExit):
                release_notes.release_text("0.1.0", Path(tmp))

    def test_current_version_has_notes(self):
        version = (Path(release_notes.NOTES).parent / "VERSION").read_text(encoding="utf-8").strip()
        text = release_notes.release_text(version)
        for lang in release_notes.REQUIRED_LANGS:
            with self.subTest(lang=lang):
                self.assertIn(f"<!-- lang:{lang} -->", text)

    def test_committed_notes_parity(self):
        self.assertEqual(release_notes.check_notes(), [])

    def test_check_catches_bullet_mismatch_and_duplicates(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.write(tmp, "en", "## 0.2.0\n- **One**: a.\n\n## 0.1.0\n- **Zero**: b.\n")
            self.write(tmp, "fr", "## 0.2.0\n- **Un**: a.\n- **Doublon**: x.\n\n## 0.1.0\n- **Zero**: b.\n")
            found = release_notes.check_notes(Path(tmp), version="0.2.0")
            self.assertTrue(any("0.2.0" in p and "2 entries" in p for p in found), found)

        with tempfile.TemporaryDirectory() as tmp:
            self.write(tmp, "en", "## 0.1.0\n- **One**: a.\n\n## 0.1.0\n- **Two**: b.\n")
            found = release_notes.check_notes(Path(tmp), version="0.1.0")
            self.assertTrue(any("duplicate" in p for p in found), found)

    def test_check_catches_missing_required_language_or_section(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.write(tmp, "en", "## 0.2.0\n- **One**: a.\n")
            self.write(tmp, "fr", "## 0.1.0\n- **Zero**: b.\n")
            found = release_notes.check_notes(Path(tmp), version="0.2.0", required_langs=("en", "fr", "es", "de"))
            self.assertTrue(any("es.md" in p and "missing" in p for p in found), found)
            self.assertTrue(any("de.md" in p and "missing" in p for p in found), found)
            self.assertTrue(any("fr.md" in p and "no notes for current VERSION 0.2.0" in p for p in found), found)


if __name__ == "__main__":
    unittest.main()
