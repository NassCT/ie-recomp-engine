#!/usr/bin/env python3
"""The interface's French: the catalogue runtime/ui/lang/fr.tsv and runtime/src/ui_lang_fr.h.

  python tools/ui_lang.py check    # what is missing, unused or wrong (exit code 1 if anything)
  python tools/ui_lang.py update   # adds the new texts of the code to fr.tsv, to translate
  python tools/ui_lang.py gen      # writes runtime/src/ui_lang_fr.h from fr.tsv

The code writes each text of the pause menu and of the first run as L("English").
French is looked up by the English text in a catalogue compiled into the game (runtime/src/
lang.cpp), English when missing. See docs/decisions/0003 in ie-recomp-projet.

fr.tsv: one line per text, the English, a tab, the French. Lines starting with # are
comments. In both columns \\n is a line break, \\t a tab and \\\\ a backslash. An empty
French column means "to translate": the text stays in English until it is filled in.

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
CATALOGUE = ROOT / "runtime" / "ui" / "lang" / "fr.tsv"
HEADER = ROOT / "runtime" / "src" / "ui_lang_fr.h"
# Where the interface's texts are: the runtime (pause menu, first run) and the game's entry.
SOURCE_DIRS = ("runtime", "game")
SOURCE_SUFFIXES = (".cpp", ".h")

CATALOGUE_HEAD = """\
# The interface's French (pause menu, first run): English<TAB>French.
# Made by tools/ui_lang.py update, translated by hand; see the tool's help for the format.
# Keep the %d, %s... of the English, in the same order. An empty French column = to translate.
"""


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
    """English -> French ("" = to translate), in file order. Duplicates are an error."""
    out: dict[str, str] = {}
    if not path.is_file():
        return out
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw or raw.startswith("#"):
            continue
        if raw.count("\t") != 1:
            raise ValueError(f"{path.name}:{number}: expected English<TAB>French")
        en, fr = (unescape_field(f) for f in raw.split("\t"))
        if en in out:
            raise ValueError(f"{path.name}:{number}: \"{escape_field(en)}\" is there twice")
        out[en] = fr
    return out


def write_catalogue(entries: dict[str, str], path: Path = CATALOGUE) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"{escape_field(en)}\t{escape_field(fr)}" for en, fr in entries.items()]
    path.write_text(CATALOGUE_HEAD + "\n".join(lines) + "\n", encoding="utf-8", newline="\n")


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


def render_header(entries: dict[str, str]) -> str:
    rows = sorted(((en, fr) for en, fr in entries.items() if fr), key=lambda e: e[0].encode("utf-8"))
    body = [f"    {{{_c_string(en)},\n     {_c_string(fr)}}}," for en, fr in rows]
    if not body:  # an array needs one element; this English text is never asked for
        body = ['    {"", ""},']
    return "\n".join([
        "// Generated by tools/ui_lang.py from runtime/ui/lang/fr.tsv: do not edit.",
        "// Sorted by the English text, compared as bytes (lang.cpp searches it by halves).",
        "#pragma once",
        "",
        "namespace ntr {",
        "",
        "struct UiText {",
        "    const char* en;",
        "    const char* fr;",
        "};",
        "",
        "inline constexpr UiText kUiFrench[] = {",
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
    bad_format: list[str]  # the French does not keep the English's %d, %s...
    header_stale: bool

    def ok(self) -> bool:
        return not (self.unreadable or self.missing or self.unused or self.bad_format or self.header_stale)


def code_texts(calls: list[Call]) -> list[str]:
    """The English texts of the code, each once, in the order they appear."""
    return list(dict.fromkeys(c.en for c in calls if c.en is not None))


def check(root: Path = ROOT, catalogue: Path = CATALOGUE, header: Path = HEADER) -> Report:
    calls = code_calls(root)
    entries = read_catalogue(catalogue)
    texts = code_texts(calls)
    in_code = set(texts)
    return Report(
        unreadable=[c for c in calls if c.error],
        missing=[t for t in texts if not entries.get(t)],
        unused=[en for en in entries if en not in in_code],
        bad_format=[en for en, fr in entries.items() if fr and format_specs(en) != format_specs(fr)],
        header_stale=not header.is_file() or header.read_text(encoding="utf-8") != render_header(entries),
    )


def print_report(report: Report) -> None:
    for c in report.unreadable:
        print(f"{c.path.relative_to(ROOT)}:{c.line}: {c.error}")
    for en in report.missing:
        print(f"to translate: \"{escape_field(en)}\"")
    for en in report.unused:
        print(f"unused (no longer in the code): \"{escape_field(en)}\"")
    for en in report.bad_format:
        print(f"the French does not keep the %d/%s of: \"{escape_field(en)}\"")
    if report.header_stale:
        print(f"{HEADER.relative_to(ROOT)} is out of date: run python tools/ui_lang.py gen")
    done = len(read_catalogue()) - len(report.missing) - len(report.unused)
    print(f"{max(done, 0)} texts translated, {len(report.missing)} to translate, {len(report.unused)} unused")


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
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("check", help="report what is missing, unused or wrong")
    up = sub.add_parser("update", help="add the code's new texts to fr.tsv")
    up.add_argument("--prune", action="store_true", help="also remove the texts no longer in the code")
    sub.add_parser("gen", help="write runtime/src/ui_lang_fr.h")
    args = ap.parse_args(argv)

    if args.command == "check":
        report = check()
        print_report(report)
        return 0 if report.ok() else 1
    if args.command == "update":
        added, removed = update(prune=args.prune)
        print(f"{CATALOGUE.relative_to(ROOT)}: {added} added, {removed} removed")
        return 0
    HEADER.write_text(render_header(read_catalogue()), encoding="utf-8", newline="\n")
    print(f"wrote {HEADER.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
