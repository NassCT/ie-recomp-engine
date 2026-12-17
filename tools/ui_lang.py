#!/usr/bin/env python3
"""The interface's translations: the catalogues runtime/ui/lang/<lang>.tsv and runtime/src/ui_lang_<lang>.h.

  python tools/ui_lang.py check    # what is missing, unused or wrong (exit code 1 if anything)
  python tools/ui_lang.py update   # adds the new texts of the code to every catalogue, to translate
  python tools/ui_lang.py gen      # writes runtime/src/ui_lang_<lang>.h from <lang>.tsv
  --lang fr                        # one language only (default: every one of LANGUAGES)

The code writes each text of the pause menu and of the first run as L("English").
The other languages (LANGUAGES: French, Italian, Japanese, Spanish, German) are looked up by the English text in a
catalogue compiled into the game (runtime/src/lang.cpp), English when missing. See
docs/decisions/0003 in ie-recomp-projet. A new language: a line in LANGUAGES, a value of
ntr::Language (runtime/include/ntr/common.h) and its table in lang.cpp, then "update" and "gen".

<lang>.tsv: one line per text, the English, a tab, the translation. Lines starting with # are
comments. In both columns \\n is a line break, \\t a tab and \\\\ a backslash. An empty
second column means "to translate": the text stays in English until it is filled in.

The header is committed (like known_dumps_<game>.h): the launcher (IE Recomp) compiles the runtime
on the player's PC without Python.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# The interface's languages besides English: code -> (name, C++ table of the header).
LANGUAGES = {"fr": ("French", "kUiFrench"), "it": ("Italian", "kUiItalian"),
             "ja": ("Japanese", "kUiJapanese"), "es": ("Spanish", "kUiSpanish"),
             "de": ("German", "kUiGerman")}
CATALOGUE = ROOT / "runtime" / "ui" / "lang" / "fr.tsv"
HEADER = ROOT / "runtime" / "src" / "ui_lang_fr.h"


def catalogue_path(lang: str) -> Path:
    return ROOT / "runtime" / "ui" / "lang" / f"{lang}.tsv"


def header_path(lang: str) -> Path:
    return ROOT / "runtime" / "src" / f"ui_lang_{lang}.h"

# Where the interface's texts are: the runtime (pause menu, first run) and the game's entry.
SOURCE_DIRS = ("runtime", "game")
SOURCE_SUFFIXES = (".cpp", ".h")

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
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw or raw.startswith("#"):
            continue
        if raw.count("\t") != 1:
            raise ValueError(f"{path.name}:{number}: expected English<TAB>translation")
        en, fr = (unescape_field(f) for f in raw.split("\t"))
        if en in out:
            raise ValueError(f"{path.name}:{number}: \"{escape_field(en)}\" is there twice")
        out[en] = fr
    return out


def write_catalogue(entries: dict[str, str], path: Path = CATALOGUE) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"{escape_field(en)}\t{escape_field(fr)}" for en, fr in entries.items()]
    path.write_text(catalogue_head(path.stem) + "\n".join(lines) + "\n", encoding="utf-8", newline="\n")


_FORMAT = re.compile(r"%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|z|j|t|L)?[diouxXeEfFgGaAcspn%]")


def format_specs(text: str) -> list[str]:
    """The printf conversions of a text, in order (%% included)."""
    return _FORMAT.findall(text)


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
        f"inline constexpr UiText {LANGUAGES[lang][1]}[] = {{",
        *body,
        "};",
        "",
        "}  // namespace ntr",
        "",
    ])


# --- the commands --------------------------------------------------------------------------

@dataclass
class Report:
    unreadable: list[Call]
    missing: list[str]  # in the code, not translated
    unused: list[str]  # in the catalogue, no longer in the code
    bad_format: list[str]  # the translation does not keep the English's %d, %s...
    header_stale: bool
    lang: str = "fr"

    def ok(self) -> bool:
        return not (self.unreadable or self.missing or self.unused or self.bad_format or self.header_stale)


def code_texts(calls: list[Call]) -> list[str]:
    """The English texts of the code, each once, in the order they appear."""
    return list(dict.fromkeys(c.en for c in calls if c.en is not None))


def check(root: Path = ROOT, catalogue: Path | None = None, header: Path | None = None, lang: str = "fr") -> Report:
    catalogue = catalogue or catalogue_path(lang)
    header = header or header_path(lang)
    calls = code_calls(root)
    entries = read_catalogue(catalogue)
    texts = code_texts(calls)
    in_code = set(texts)
    return Report(
        unreadable=[c for c in calls if c.error],
        missing=[t for t in texts if not entries.get(t)],
        unused=[en for en in entries if en not in in_code],
        bad_format=[en for en, fr in entries.items() if fr and format_specs(en) != format_specs(fr)],
        header_stale=not header.is_file() or header.read_text(encoding="utf-8") != render_header(entries, lang),
        lang=lang,
    )


def print_report(report: Report) -> None:
    for c in report.unreadable:
        print(f"{c.path.relative_to(ROOT)}:{c.line}: {c.error}")
    lang = report.lang
    for en in report.missing:
        print(f"{lang}: to translate: \"{escape_field(en)}\"")
    for en in report.unused:
        print(f"{lang}: unused (no longer in the code): \"{escape_field(en)}\"")
    for en in report.bad_format:
        print(f"{lang}: the translation does not keep the %d/%s of: \"{escape_field(en)}\"")
    if report.header_stale:
        print(f"{header_path(lang).relative_to(ROOT)} is out of date: run python tools/ui_lang.py gen")
    done = len(read_catalogue(catalogue_path(lang))) - len(report.missing) - len(report.unused)
    print(f"{lang}: {max(done, 0)} texts translated, {len(report.missing)} to translate, {len(report.unused)} unused")


def update(root: Path = ROOT, catalogue: Path = CATALOGUE, prune: bool = False) -> tuple[int, int]:
    """Adds the code's new texts (French empty); with prune, removes the unused ones.
    Returns (added, removed)."""
    entries = read_catalogue(catalogue)
    texts = code_texts(code_calls(root))
    added = [t for t in texts if t not in entries]
    for t in added:
        entries[t] = ""
    removed = 0
    if prune:
        keep = set(texts)
        removed = sum(1 for en in entries if en not in keep)
        entries = {en: fr for en, fr in entries.items() if en in keep}
    write_catalogue(entries, catalogue)
    return len(added), removed


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--lang", choices=sorted(LANGUAGES), help="one language (default: every one)")
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("check", help="report what is missing, unused or wrong")
    up = sub.add_parser("update", help="add the code's new texts to the catalogues")
    up.add_argument("--prune", action="store_true", help="also remove the texts no longer in the code")
    sub.add_parser("gen", help="write runtime/src/ui_lang_<lang>.h")
    args = ap.parse_args(argv)
    langs = [args.lang] if args.lang else list(LANGUAGES)

    if args.command == "check":
        reports = [check(lang=lang) for lang in langs]
        for report in reports:
            print_report(report)
        return 0 if all(r.ok() for r in reports) else 1
    for lang in langs:
        if args.command == "update":
            added, removed = update(catalogue=catalogue_path(lang), prune=args.prune)
            print(f"{catalogue_path(lang).relative_to(ROOT)}: {added} added, {removed} removed")
        else:
            header_path(lang).write_text(render_header(read_catalogue(catalogue_path(lang)), lang),
                                         encoding="utf-8", newline="\n")
            print(f"wrote {header_path(lang).relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
