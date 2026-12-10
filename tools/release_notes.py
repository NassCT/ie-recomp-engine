#!/usr/bin/env python3
"""Release text of a game kit, in every language: release-notes/<lang>.md, section "## X.Y.Z".

    python3 tools/release_notes.py 0.1.41 > notes.md

Writes one block per language, each after a marker line `<!-- lang:xx -->` (English first); the
launcher shows the block of the player's language (ie-recomp, src/lib/updates.ts). Fails
if the English notes have no section for this version, or an empty one: a release always says
what it changes. A language without the section is left out (the launcher falls back to English).
"""
import re
import sys
from pathlib import Path

NOTES = Path(__file__).resolve().parent.parent / "release-notes"


def section(text: str, version: str) -> str:
    lines = text.splitlines()
    try:
        start = next(i for i, l in enumerate(lines) if l.strip() == f"## {version}")
    except StopIteration:
        return ""
    out = []
    for line in lines[start + 1:]:
        if line.startswith("## "):
            break
        out.append(line)
    body = "\n".join(out).strip()
    return body if re.search(r"^- ", body, re.M) else ""


def release_text(version: str, notes: Path = NOTES) -> str:
    langs = sorted(p.stem for p in notes.glob("*.md"))
    langs.sort(key=lambda l: l != "en")
    blocks = []
    for lang in langs:
        body = section((notes / f"{lang}.md").read_text(encoding="utf-8"), version)
        if body:
            blocks.append(f"<!-- lang:{lang} -->\n{body}\n")
        elif lang == "en":
            raise SystemExit(f"release-notes/en.md has no notes for {version}: write them first")
    return "\n".join(blocks)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: tools/release_notes.py X.Y.Z")
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stdout.write(release_text(sys.argv[1]))
