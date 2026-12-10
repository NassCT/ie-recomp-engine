"""The interface's French (docs/decisions/0003 in ie-recomp-projet): tools/ui_lang.py, the
catalogue runtime/ui/lang/fr.tsv and runtime/src/lang.cpp."""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import ui_lang

ROOT = Path(__file__).resolve().parents[2]


class ExtractTest(unittest.TestCase):
    def texts(self, source):
        return [(c.en, c.error) for c in ui_lang.calls_in(Path("x.cpp"), source)]

    def test_literals_joined_and_unescaped(self):
        src = 'f(L("Line one\\n" "and \\"two\\""));'
        self.assertEqual(self.texts(src), [('Line one\nand "two"', "")])

    def test_comments_strings_and_other_names_ignored(self):
        src = '// L("in a comment", "x")\nauto s = "L(\\"in a string\\", \\"x\\")"; obj.L("member", "x"); NL("other", "x");'
        self.assertEqual(self.texts(src), [])

    def test_dynamic_argument_is_not_a_text(self):
        self.assertEqual(self.texts("L(n.en);"), [(None, "")])

    def test_macro_next_to_a_literal_is_an_error(self):
        (en, error), = self.texts('L("code " NTR_GAME_CODE);')
        self.assertIsNone(en)
        self.assertIn("macro", error)

    def test_marked_table(self):
        src = ('const T kRows[] = {  // ui_lang: en=2\n'
               '    {"key", "English one"},\n'
               '    {"k2", "English two"},\n'
               '};\n')
        self.assertEqual(self.texts(src), [("English one", ""), ("English two", "")])

    def test_format_specs(self):
        self.assertEqual(ui_lang.format_specs("%d of %zu, 100%%, %02u:%s"), ["%d", "%zu", "%%", "%02u", "%s"])

    def test_field_escaping_round_trip(self):
        for text in ("a\nb", "tab\there", "back\\slash", "plain"):
            self.assertEqual(ui_lang.unescape_field(ui_lang.escape_field(text)), text)

    def test_header_sorted_by_bytes(self):
        out = ui_lang.render_header({"b": "B", "a": "A", "É": "E", "Z": "z", "todo": ""})
        positions = [out.index(f'{{"{k}"') for k in ("Z", "a", "b", "É")]
        self.assertEqual(positions, sorted(positions))
        self.assertNotIn('"todo"', out)


class CatalogueTest(unittest.TestCase):
    """The committed catalogue against the code: run python tools/ui_lang.py check for details."""

    @classmethod
    def setUpClass(cls):
        cls.reports = [ui_lang.check(lang=lang) for lang in ui_lang.LANGUAGES]
        cls.report = cls.reports[0]

    def test_every_call_is_readable(self):
        self.assertEqual([f"{c.path.name}:{c.line}: {c.error}" for c in self.report.unreadable], [])

    def test_every_text_is_translated(self):
        for r in self.reports:
            self.assertEqual(r.missing, [], f"run python tools/ui_lang.py update, then translate {r.lang}.tsv")

    def test_no_unused_text(self):
        for r in self.reports:
            self.assertEqual(r.unused, [], "run python tools/ui_lang.py update --prune")

    def test_formats_kept(self):
        for r in self.reports:
            self.assertEqual(r.bad_format, [], r.lang)

    def test_header_up_to_date(self):
        for r in self.reports:
            self.assertFalse(r.header_stale, f"run python tools/ui_lang.py gen ({r.lang})")

    def test_spaces_at_the_ends_kept(self):
        # The texts are pieces glued to names and numbers: their outer spaces matter. French
        # adds one before : ; ! ? (" : un choix" for ": a choice"), the only difference allowed.
        for lang in ui_lang.LANGUAGES:
            for en, fr in ui_lang.read_catalogue(ui_lang.catalogue_path(lang)).items():
                with self.subTest(lang=lang, en=en):
                    french_space = lang == "fr" and en[:1] in ":;!?" and fr[:2] == " " + en[:1]
                    self.assertEqual(en[:1] == " " or french_space, fr[:1] == " ")
                    self.assertEqual(en[-1:] == " ", fr[-1:] == " ")


def _compiler():
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


@unittest.skipUnless(_compiler(), "no C++ compiler")
class LangCppTest(unittest.TestCase):
    """runtime/src/lang.cpp compiled alone, with tools/tests/cpp/lang_test.cpp."""

    def test_lang_cpp(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("lang_test.exe" if os.name == "nt" else "lang_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "runtime" / "include",
                 "-I", ROOT / "runtime" / "src", ROOT / "runtime" / "src" / "lang.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "lang_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
