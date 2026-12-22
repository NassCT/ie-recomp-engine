#!/usr/bin/env python3
"""The interface's translations: the catalogues runtime/ui/lang/<lang>.tsv and runtime/src/ui_lang_<lang>.h.

  python tools/ui_lang.py check    # what is missing, unused or wrong (exit code 1 if anything)
  python tools/ui_lang.py update   # adds the new texts of the code to every catalogue, to translate
  python tools/ui_lang.py gen      # writes runtime/src/ui_lang_<lang>.h from <lang>.tsv, and ui_languages.h
  --lang fr                        # one language only (default: every one); check then lists every text

The code writes each text of the pause menu and of the first run as L("English").
The other languages are looked up by the English text in a catalogue compiled into the game
(runtime/src/lang.cpp), English when missing. See docs/decisions/0003 in ie-recomp-projet.

LANGUAGES are the project's own: complete, checked strictly. Any other file of runtime/ui/lang/ is a
community language (pt-BR.tsv): it starts with "# language: its own name" and "# authors: GitHub names",
and may be incomplete. What it lacks, and the texts whose English has changed since, show in English and
never fail a check; only a file that cannot be read, a text that loses a %d or %s, or a letter the
menu's fonts do not have does (that text shows in English too). It also holds the achievements and the
mods' options. Adding one is adding its file, then "gen": docs/development/ADDING_A_LANGUAGE.md.

<lang>.tsv: one line per text, the English, a tab, the translation. Lines starting with # are
comments. In both columns \\n is a line break, \\t a tab and \\\\ a backslash. An empty
second column means "to translate": the text stays in English until it is filled in.

The header is committed (like known_dumps_<game>.h): the launcher (IE Recomp) compiles the runtime
on the player's PC without Python.
"""

from __future__ import annotations

import argparse
import difflib
import json
import re
import struct
import sys
from dataclasses import dataclass, field
from functools import cache
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# The project's languages besides English: code -> (name, C++ table of the header, its own name), in
# the order of ntr::Language (runtime/include/ntr/common.h).
LANGUAGES = {"fr": ("French", "kUiFrench", "Français"), "it": ("Italian", "kUiItalian", "Italiano"),
             "ja": ("Japanese", "kUiJapanese", "日本語"), "es": ("Spanish", "kUiSpanish", "Español"),
             "de": ("German", "kUiGerman", "Deutsch")}
CATALOGUE = ROOT / "runtime" / "ui" / "lang" / "fr.tsv"
HEADER = ROOT / "runtime" / "src" / "ui_lang_fr.h"
LANGUAGE_LIST = ROOT / "runtime" / "src" / "ui_languages.h"
FONTS = ROOT / "runtime" / "ui" / "fonts"
LATIN_FONTS = ("BarlowSemiCondensed-Medium", "BarlowSemiCondensed-Bold", "Kanit-BlackItalic", "Kanit-SemiBoldItalic")
JAPANESE_FONT = "NotoSansJP-Subset"  # merged into each of the others
_CODE = re.compile(r"[a-z]{2,3}(-[A-Za-z0-9]{2,8})*")


def catalogue_path(lang: str) -> Path:
    return ROOT / "runtime" / "ui" / "lang" / f"{lang}.tsv"


def header_path(lang: str) -> Path:
    return ROOT / "runtime" / "src" / f"ui_lang_{lang}.h"

# Where the interface's texts are: the runtime (pause menu, first run) and the game's entry.
SOURCE_DIRS = ("runtime", "game")
SOURCE_SUFFIXES = (".cpp", ".h")

def community_languages(folder: Path | None = None) -> list[str]:
    """The codes of the community languages: the files of runtime/ui/lang that are not the project's."""
    return sorted(p.stem for p in (folder or CATALOGUE.parent).glob("*.tsv") if p.stem not in LANGUAGES)


def array_name(lang: str) -> str:
    """The C++ table of a language: kUiFrench, kUiPtBr."""
    if lang in LANGUAGES:
        return LANGUAGES[lang][1]
    return "kUi" + "".join(part.capitalize() for part in lang.split("-"))


@dataclass
class Meta:
    """The first lines of a community language."""
    name: str  # in its own words, for the menu
    authors: list[str]


def read_meta(path: Path) -> Meta:
    if not _CODE.fullmatch(path.stem):
        raise ValueError(f"{path.name}: name the file after the language's code, such as nl.tsv or pt-BR.tsv")
    found = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        m = re.match(r"#\s*(language|authors):\s*(.*)", line)
        if m:
            found.setdefault(m.group(1), m.group(2).strip())
    authors = [a for a in re.split(r"[,\s]+", found.get("authors", "")) if a]
    if not found.get("language") or not authors:
        raise ValueError(f"{path.name}: it must start with \"# language: \" (its own name) and \"# authors: \"")
    return Meta(found["language"], authors)


def community_head(meta: Meta) -> str:
    return (f"# language: {meta.name}\n# authors: {', '.join(meta.authors)}\n"
            "# A community language of the pause menu: English<TAB>translation, one text per line.\n"
            "# Never change the English. Keep its %d, %s... in the same order. Nothing after the tab = still to\n"
            "# translate, shown in English. How to help: docs/development/ADDING_A_LANGUAGE.md\n")


def catalogue_head(lang: str) -> str:
    name = LANGUAGES[lang][0]
    head = (f"# The interface's {name} (pause menu, first run): English<TAB>{name}.\n"
            "# Made by tools/ui_lang.py update, translated by hand; see the tool's help for the format.\n"
            f"# Keep the %d, %s... of the English, in the same order. An empty {name} column = to translate.\n")
    if lang != "fr":
        head += "# A first translation that welcomes a native speaker's review.\n"
    return head


# --- reading the code ----------------------------------------------------------------------

@dataclass
class Call:
    path: Path
    line: int
    en: str | None  # None: the first argument is not a string literal (L(n.en))
    error: str = ""  # why the call cannot be read, if it cannot


_ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "'": "'", "?": "?",
            "a": "\a", "b": "\b", "f": "\f", "v": "\v", "0": "\0"}


def _skip_space(text: str, i: int) -> int:
    """Past spaces, line breaks and comments."""
    while i < len(text):
        if text[i].isspace():
            i += 1
        elif text.startswith("//", i):
            i = text.find("\n", i)
            i = len(text) if i < 0 else i
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            i = len(text) if end < 0 else end + 2
        else:
            break
    return i


def _string_literal(text: str, i: int) -> tuple[str, int]:
    """The value of the C string literal at text[i] == '"', and the index past it."""
    out = []
    i += 1
    while i < len(text):
        c = text[i]
        if c == '"':
            return "".join(out), i + 1
        if c == "\n":
            raise ValueError("line break inside a string")
        if c != "\\":
            out.append(c)
            i += 1
            continue
        e = text[i + 1]
        if e == "x":
            m = re.match(r"[0-9a-fA-F]+", text[i + 2:])
            if not m:
                raise ValueError("bad \\x escape")
            out.append(chr(int(m.group(0), 16)))
            i += 2 + len(m.group(0))
        elif e in "01234567" and re.match(r"[0-7]{1,3}", text[i + 1:]).group(0) != "0":
            digits = re.match(r"[0-7]{1,3}", text[i + 1:]).group(0)
            out.append(chr(int(digits, 8)))
            i += 1 + len(digits)
        elif e in _ESCAPES:
            out.append(_ESCAPES[e])
            i += 2
        else:
            raise ValueError(f"unknown escape \\{e}")
    raise ValueError("unterminated string")


def _strings(text: str, i: int) -> tuple[str | None, int, str]:
    """One argument made only of string literals ("a" "b"): (value, index past it, error).
    (None, i, "") when the argument does not start with a string literal."""
    i = _skip_space(text, i)
    if i >= len(text) or text[i] != '"':
        return None, i, ""
    parts = []
    while i < len(text) and text[i] == '"':
        try:
            value, i = _string_literal(text, i)
        except ValueError as e:
            return None, i, str(e)
        parts.append(value)
        i = _skip_space(text, i)
    if i >= len(text) or text[i] not in ",)":
        # A macro or an expression next to the literals: the text is not known before run time.
        return None, i, "the first argument is not only string literals (a macro? write it apart)"
    return "".join(parts), i, ""


_CALL = re.compile(r'(?<![\w.>:])L\(')
_STRING_OR_COMMENT = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*.*?\*/', re.S)


def _code_positions(text: str) -> list[int]:
    """Start of each L( outside comments, strings and character literals."""
    hidden = [(m.start(), m.end()) for m in _STRING_OR_COMMENT.finditer(text)]
    out, h = [], 0
    for m in _CALL.finditer(text):
        while h < len(hidden) and hidden[h][1] <= m.start():
            h += 1
        if h < len(hidden) and hidden[h][0] <= m.start() < hidden[h][1]:
            continue
        out.append(m.start())
    return out


# A table whose texts reach L() at run time ({"key", "English"}, then L(t.en)) is marked with a comment on the line of its first brace or just above:
#   // ui_lang: en=2      the 2nd string literal of each {...} of the table is English
_TABLE = re.compile(r"//\s*ui_lang:\s*en=(\d+)")
_ROW = re.compile(r"\{([^{}]*)\}")


def table_texts(path: Path, text: str) -> list[Call]:
    out = []
    for m in _TABLE.finditer(text):
        n = int(m.group(1))
        open_brace = text.rfind("{", 0, m.start())
        # The table's brace: on the marker's line (before the comment), else the next one.
        line_start = text.rfind("\n", 0, m.start()) + 1
        start = open_brace if open_brace >= line_start else text.find("{", m.end())
        end = text.find("};", start)
        if start < 0 or end < 0:
            out.append(Call(path, text.count("\n", 0, m.start()) + 1, None, "ui_lang table without {...};"))
            continue
        for row in _ROW.finditer(text, start + 1, end):
            line = text.count("\n", 0, row.start()) + 1
            literals = re.findall(r'"(?:\\.|[^"\\\n])*"', row.group(1))
            if len(literals) < n:
                out.append(Call(path, line, None, f"ui_lang table row without a string number {n}"))
                continue
            out.append(Call(path, line, _string_literal(literals[n - 1], 0)[0]))
    return out


def calls_in(path: Path, text: str) -> list[Call]:
    out = []
    for start in _code_positions(text):
        line = text.count("\n", 0, start) + 1
        en, _, error = _strings(text, start + 2)
        out.append(Call(path, line, en, error))
    return out + table_texts(path, text)


def source_files(root: Path = ROOT) -> list[Path]:
    files = []
    for d in SOURCE_DIRS:
        files += [p for p in sorted((root / d).rglob("*")) if p.suffix in SOURCE_SUFFIXES and p.is_file()]
    return files


def code_calls(root: Path = ROOT) -> list[Call]:
    calls = []
    for path in source_files(root):
        text = path.read_text(encoding="utf-8")
        if "L(" in text or "ui_lang:" in text:
            calls += calls_in(path, text)
    return calls


# --- the catalogue -------------------------------------------------------------------------

def escape_field(text: str) -> str:
    return text.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")


def unescape_field(text: str) -> str:
    return re.sub(r"\\(.)", lambda m: {"n": "\n", "t": "\t", "\\": "\\"}.get(m.group(1), "\\" + m.group(1)), text)


def read_catalogue(path: Path = CATALOGUE) -> dict[str, str]:
    """English -> translation ("" = to translate), in file order. Duplicates are an error."""
    out: dict[str, str] = {}
    if not path.is_file():
        return out
    for number, raw in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        if not raw or raw.startswith("#"):
            continue
        if raw.count("\t") != 1:
            raise ValueError(f"{path.name}:{number}: expected English<TAB>translation")
        en, fr = (unescape_field(f) for f in raw.split("\t"))
        if en in out:
            raise ValueError(f"{path.name}:{number}: \"{escape_field(en)}\" is there twice")
        out[en] = fr
    return out


def write_catalogue(entries: dict[str, str], path: Path = CATALOGUE, meta: Meta | None = None) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"{escape_field(en)}\t{escape_field(fr)}" for en, fr in entries.items()]
    head = community_head(meta) if meta else catalogue_head(path.stem)
    path.write_text(head + "\n".join(lines) + "\n", encoding="utf-8", newline="\n")


_FORMAT = re.compile(r"%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|z|j|t|L)?[diouxXeEfFgGaAcspn%]")


def format_specs(text: str) -> list[str]:
    """The printf conversions of a text, in order (%% included)."""
    return _FORMAT.findall(text)


def date_specs(text: str) -> list[str]:
    """The strftime conversions of a date format, sorted (a language may reorder them); [] elsewhere."""
    return sorted(re.findall(r"%.", text)) if "%Y" in text else []


def keeps_formats(en: str, tr: str) -> bool:
    """Whether a translation takes the same arguments as its English, with no stray %."""
    if date_specs(en):
        return date_specs(en) == date_specs(tr)
    return format_specs(en) == format_specs(tr) and _FORMAT.sub("", en).count("%") == _FORMAT.sub("", tr).count("%")


# --- community languages ---------------------------------------------------------------------

def font_codepoints(path: Path) -> set[int]:
    """The characters a TrueType font has (its cmap table, formats 4 and 12)."""
    data = path.read_bytes()
    tables = struct.unpack(">H", data[4:6])[0]
    cmap = next(off for i in range(tables)
                for tag, _, off, _ in [struct.unpack(">4sIII", data[12 + i * 16:28 + i * 16])]
                if tag == b"cmap")
    cps: set[int] = set()
    for i in range(struct.unpack(">H", data[cmap + 2:cmap + 4])[0]):
        _, _, off = struct.unpack(">HHI", data[cmap + 4 + i * 8:cmap + 12 + i * 8])
        sub = cmap + off
        fmt = struct.unpack(">H", data[sub:sub + 2])[0]
        if fmt == 4:
            n = struct.unpack(">H", data[sub + 6:sub + 8])[0] // 2
            ends = struct.unpack(f">{n}H", data[sub + 14:sub + 14 + 2 * n])
            starts = struct.unpack(f">{n}H", data[sub + 16 + 2 * n:sub + 16 + 4 * n])
            for start, end in zip(starts, ends):
                if start != 0xFFFF:
                    cps.update(range(start, end + 1))
        elif fmt == 12:
            for g in range(struct.unpack(">I", data[sub + 12:sub + 16])[0]):
                start, end, _ = struct.unpack(">III", data[sub + 16 + g * 12:sub + 28 + g * 12])
                cps.update(range(start, end + 1))
    return cps


@cache
def menu_characters() -> frozenset[int]:
    """What the pause menu can draw in each of its fonts."""
    latin = set.intersection(*(font_codepoints(FONTS / f"{name}.ttf") for name in LATIN_FONTS))
    return frozenset(latin | font_codepoints(FONTS / f"{JAPANESE_FONT}.ttf") | {ord("\n"), ord("\t")})


def undrawable(text: str) -> str:
    """The characters of a text that the menu's fonts do not have."""
    return "".join(sorted({c for c in text if ord(c) not in menu_characters()}))


def usable(entries: dict[str, str]) -> dict[str, str]:
    """The texts of a community language the menu shows; the others stay in English. The spaces around
    a text are the English's: many are glued to a name, and editors remove them."""
    out = {}
    for en, tr in entries.items():
        if tr.strip() and keeps_formats(en, tr) and not undrawable(tr):
            out[en] = en[:len(en) - len(en.lstrip(" "))] + tr.strip(" ") + en[len(en.rstrip(" ")):]
    return out


def file_texts(root: Path = ROOT) -> list[str]:
    """The English of the achievements and of the project's mod options: they come with the project's
    languages in their own files, a community language has them in its catalogue."""
    out: list[str] = []

    def add(value) -> None:
        if isinstance(value, dict) and isinstance(value.get("en"), str):
            out.append(value["en"])

    for path in sorted((root / "config").glob("*/achievements/achievements.json")):
        for item in json.loads(path.read_text(encoding="utf-8")).get("achievements", []):
            add(item.get("name"))
            add(item.get("description"))
    for path in sorted((root / "mods").glob("*/settings.json")) + sorted((root / "config").glob("*/mods/*/settings.json")):
        for setting in json.loads(path.read_text(encoding="utf-8")).get("settings", []):
            add(setting.get("label"))
            add(setting.get("hint"))
            for option in setting.get("options", []):
                add(option.get("label"))
    return list(dict.fromkeys(out))


def texts_for(lang: str, calls: list[Call], root: Path = ROOT) -> list[str]:
    texts = code_texts(calls)
    return texts if lang in LANGUAGES else list(dict.fromkeys(texts + file_texts(root)))


# --- the header ----------------------------------------------------------------------------

def _c_string(text: str) -> str:
    out = []
    for ch in text:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif ord(ch) < 0x20:
            out.append(f"\\{ord(ch):03o}")
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def render_header(entries: dict[str, str], lang: str = "fr") -> str:
    if lang not in LANGUAGES:
        entries = usable(entries)
    rows = sorted(((en, tr) for en, tr in entries.items() if tr), key=lambda e: e[0].encode("utf-8"))
    body = [f"    {{{_c_string(en)},\n     {_c_string(tr)}}}," for en, tr in rows]
    if not body:  # an array needs one element; this English text is never asked for
        body = ['    {"", ""},']
    return "\n".join([
        f"// Generated by tools/ui_lang.py from runtime/ui/lang/{lang}.tsv: do not edit.",
        "// Sorted by the English text, compared as bytes (lang.cpp searches it by halves).",
        "#pragma once",
        "",
        '#include "ui_text.h"',
        "",
        "namespace ntr {",
        "",
        f"inline constexpr UiText {array_name(lang)}[] = {{",
        *body,
        "};",
        "",
        "}  // namespace ntr",
        "",
    ])


def render_language_list(metas: dict[str, Meta]) -> str:
    """runtime/src/ui_languages.h: every language, the project's in the order of ntr::Language."""
    rows = [("en", "English", "{}", "")]
    rows += [(code, name, array, "") for code, (_, array, name) in LANGUAGES.items()]
    rows += [(code, meta.name, array_name(code), ", ".join(meta.authors)) for code, meta in sorted(metas.items())]
    codes = sorted([*LANGUAGES, *metas])
    return "\n".join([
        "// Generated by tools/ui_lang.py from the files of runtime/ui/lang/: do not edit.",
        "// The interface's languages: English, the project's (ntr::Language), then the community's.",
        "#pragma once",
        "",
        *(f'#include "ui_lang_{code}.h"' for code in codes),
        '#include "ui_text.h"',
        "",
        "namespace ntr {",
        "",
        "inline constexpr UiLanguage kUiLanguages[] = {",
        *(f"    {{{_c_string(code)}, {_c_string(name)}, {array}, {_c_string(authors)}}}," for code, name, array, authors in rows),
        "};",
        "",
        "}  // namespace ntr",
        "",
    ])


def language_list() -> str:
    return render_language_list({code: read_meta(catalogue_path(code)) for code in community_languages()})


# --- the commands --------------------------------------------------------------------------

@dataclass
class Report:
    unreadable: list[Call]
    missing: list[str]  # in the code, not translated
    unused: list[str]  # in the catalogue, no longer in the code
    bad_format: list[str]  # the translation does not keep the English's %d, %s...
    header_stale: bool
    lang: str = "fr"
    total: int = 0  # texts to translate, done or not
    no_glyph: list[str] = field(default_factory=list)  # with a character the menu's fonts do not have

    def ok(self) -> bool:
        problems = self.unreadable or self.bad_format or self.no_glyph or self.header_stale
        if self.lang in LANGUAGES:
            problems = problems or self.missing or self.unused
        return not problems

    def percent(self) -> int:
        return 100 * (self.total - len(self.missing)) // max(self.total, 1)


def code_texts(calls: list[Call]) -> list[str]:
    """The English texts of the code, each once, in the order they appear."""
    return list(dict.fromkeys(c.en for c in calls if c.en is not None))


def check(root: Path = ROOT, catalogue: Path | None = None, header: Path | None = None, lang: str = "fr") -> Report:
    catalogue = catalogue or catalogue_path(lang)
    header = header or header_path(lang)
    calls = code_calls(root)
    entries = read_catalogue(catalogue)
    texts = texts_for(lang, calls, root)
    in_code = set(texts)
    shown = entries if lang in LANGUAGES else usable(entries)
    return Report(
        unreadable=[c for c in calls if c.error],
        missing=[t for t in texts if not shown.get(t)],
        unused=[en for en in entries if en not in in_code],
        bad_format=[en for en, fr in entries.items() if fr and not keeps_formats(en, fr)],
        header_stale=not header.is_file() or header.read_text(encoding="utf-8") != render_header(entries, lang),
        lang=lang,
        total=len(texts),
        no_glyph=[] if lang in LANGUAGES else [en for en, tr in entries.items() if undrawable(tr)],
    )


def print_report(report: Report, details: bool = True) -> None:
    """`details`: also the texts a community language lacks (they are not a problem)."""
    for c in report.unreadable:
        print(f"{c.path.relative_to(ROOT)}:{c.line}: {c.error}")
    lang = report.lang
    community = lang not in LANGUAGES
    if details or not community:
        for en in report.missing:
            print(f"{lang}: to translate: \"{escape_field(en)}\"")
        for en in report.unused:
            near = difflib.get_close_matches(en, report.missing, 1, 0.7) if community else []
            print(f"{lang}: unused (no longer in the code): \"{escape_field(en)}\""
                  + (f"; now \"{escape_field(near[0])}\"?" if near else ""))
    for en in report.bad_format:
        print(f"{lang}: the translation does not keep the %d/%s of: \"{escape_field(en)}\"")
    if report.no_glyph:
        entries = read_catalogue(catalogue_path(lang))
        for en in report.no_glyph:
            print(f"{lang}: the menu's fonts do not have {undrawable(entries[en])}: \"{escape_field(en)}\"")
    if report.header_stale:
        print(f"{header_path(lang).relative_to(ROOT)} is out of date: run python tools/ui_lang.py gen")
    counts = f"{report.total - len(report.missing)} texts translated, {len(report.missing)} to translate, {len(report.unused)} unused"
    if community:
        print(f"{lang}: {report.percent()} % (community, by {', '.join(read_meta(catalogue_path(lang)).authors)}): {counts}")
    else:
        print(f"{lang}: {counts}")


def update(root: Path = ROOT, catalogue: Path = CATALOGUE, prune: bool = False) -> tuple[int, int]:
    """Adds the code's new texts (French empty); with prune, removes the unused ones.
    Returns (added, removed)."""
    entries = read_catalogue(catalogue)
    texts = texts_for(catalogue.stem, code_calls(root), root)
    added = [t for t in texts if t not in entries]
    for t in added:
        entries[t] = ""
    removed = 0
    if prune:
        keep = set(texts)
        removed = sum(1 for en in entries if en not in keep)
        entries = {en: fr for en, fr in entries.items() if en in keep}
    write_catalogue(entries, catalogue, None if catalogue.stem in LANGUAGES else read_meta(catalogue))
    return len(added), removed


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--lang", choices=sorted([*LANGUAGES, *community_languages()]), help="one language (default: every one)")
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("check", help="report what is missing, unused or wrong")
    up = sub.add_parser("update", help="add the code's new texts to the catalogues")
    up.add_argument("--prune", action="store_true", help="also remove the texts no longer in the code")
    sub.add_parser("gen", help="write runtime/src/ui_lang_<lang>.h")
    args = ap.parse_args(argv)
    langs = [args.lang] if args.lang else [*LANGUAGES, *community_languages()]
    try:
        return run(args, langs)
    except ValueError as e:  # a catalogue that cannot be read
        print(f"error: {e}")
        return 1


def run(args: argparse.Namespace, langs: list[str]) -> int:
    if args.command == "check":
        reports = [check(lang=lang) for lang in langs]
        for report in reports:
            print_report(report, details=args.lang is not None)
        listed = LANGUAGE_LIST.is_file() and LANGUAGE_LIST.read_text(encoding="utf-8") == language_list()
        if not listed:
            print(f"{LANGUAGE_LIST.relative_to(ROOT)} is out of date: run python tools/ui_lang.py gen")
        return 0 if listed and all(r.ok() for r in reports) else 1
    for lang in langs:
        if args.command == "update":
            added, removed = update(catalogue=catalogue_path(lang), prune=args.prune)
            print(f"{catalogue_path(lang).relative_to(ROOT)}: {added} added, {removed} removed")
        else:
            header_path(lang).write_text(render_header(read_catalogue(catalogue_path(lang)), lang),
                                         encoding="utf-8", newline="\n")
            print(f"wrote {header_path(lang).relative_to(ROOT)}")
    if args.command == "gen":
        LANGUAGE_LIST.write_text(language_list(), encoding="utf-8", newline="\n")
        print(f"wrote {LANGUAGE_LIST.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
