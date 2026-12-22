"""The interface's languages (docs/decisions/0003 in ie-recomp-projet): tools/ui_lang.py, the
catalogues runtime/ui/lang/*.tsv and runtime/src/lang.cpp."""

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


class CommunityTest(unittest.TestCase):
    """Community languages: incomplete is fine, a file that is wrong is said."""

    HEAD = "# language: Nederlands\n# authors: someone, someone-else\n"

    def folder(self, text, name="nl.tsv"):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name) / name
        path.write_text(text, encoding="utf-8")
        return path

    def report(self, rows):
        path = self.folder(self.HEAD + rows)
        header = path.with_suffix(".h")
        header.write_text(ui_lang.render_header(ui_lang.read_catalogue(path), "nl"), encoding="utf-8")
        return ui_lang.check(catalogue=path, header=header, lang="nl")

    def test_committed_files(self):
        self.assertLessEqual({"pl", "pt-BR"}, set(ui_lang.community_languages()))
        for lang in ui_lang.community_languages():
            with self.subTest(lang=lang):
                r = ui_lang.check(lang=lang)
                self.assertTrue(r.ok(), f"run python tools/ui_lang.py --lang {lang} check")
                self.assertGreater(r.percent(), 0)
                self.assertEqual(ui_lang.undrawable(ui_lang.read_meta(ui_lang.catalogue_path(lang)).name), "")

    def test_language_list_up_to_date(self):
        self.assertEqual(ui_lang.LANGUAGE_LIST.read_text(encoding="utf-8"), ui_lang.language_list(),
                         "run python tools/ui_lang.py gen")

    def test_missing_and_changed_texts_are_no_problem(self):
        r = self.report("Resume\tHervatten\nA text whose English changed\tOud\nQuit\t\n")
        self.assertTrue(r.ok())
        self.assertEqual(r.unused, ["A text whose English changed"])
        self.assertIn("Quit", r.missing)
        self.assertNotIn("Resume", r.missing)

    def test_wrong_formats_and_letters_are_said_and_stay_in_english(self):
        r = self.report("Chapter %d\tHoofdstuk %s\nResume\tДалее\nQuit\tStoppen 100%\n"
                        "%Y-%m-%d %H:%M:%S\t%d-%m-%Y %H:%M:%Q\n")
        self.assertFalse(r.ok())
        self.assertEqual(sorted(r.bad_format), ["%Y-%m-%d %H:%M:%S", "Chapter %d", "Quit"])
        self.assertEqual(r.no_glyph, ["Resume"])
        self.assertEqual(ui_lang.usable({"Chapter %d": "Hoofdstuk %s", "Resume": "Далее"}), {})

    def test_outer_spaces_are_the_englishs(self):
        self.assertEqual(ui_lang.usable({"Press ": "Druk op", " saved": "bewaard"}),
                         {"Press ": "Druk op ", " saved": " bewaard"})

    def test_achievements_are_in_the_file(self):
        texts = ui_lang.texts_for("nl", [])
        self.assertIn("Kickoff", texts)
        self.assertEqual(ui_lang.texts_for("fr", []), [])

    def test_first_lines(self):
        meta = ui_lang.read_meta(self.folder("\ufeff" + self.HEAD))
        self.assertEqual((meta.name, meta.authors), ("Nederlands", ["someone", "someone-else"]))
        for text, name in ((self.HEAD, "dutch-language.tsv"), ("# language: Nederlands\n", "nl.tsv"), ("", "nl.tsv")):
            with self.assertRaises(ValueError):
                ui_lang.read_meta(self.folder(text, name))

    def test_polish_can_be_drawn(self):
        self.assertEqual(ui_lang.undrawable("ĄĆĘŁŃÓŚŹŻąćęłńóśźż „”–… ãõçáéíóúâêôàü"), "")

    def test_one_more_file_is_one_more_language(self):
        out = ui_lang.render_language_list({"pl": ui_lang.Meta("Polski", ["x"]), "pt-BR": ui_lang.Meta("Português (Brasil)", ["y"])})
        self.assertIn('{"pl", "Polski", kUiPl, "x"},', out)
        self.assertIn('#include "ui_lang_pl.h"', out)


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
