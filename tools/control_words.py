#!/usr/bin/env python3
"""Fingerprints of the texts and pictures of IE1 and IE2 that speak of the DS's own controls.

The engine replaces them by the player's keys or gamepad buttons (docs/features/CONTROL-WORDS.md).
runtime/src/control_words_data.h holds the fingerprints of the originals: no text, no picture. To add
a cartridge language, with your own dump:

  python tools/image.py export <rom.nds> <empty folder> <build/folder> --retail  # the game's pictures, as PNG
  python tools/control_words.py cards <build/folder> --like "Inazuma Eleven 2, French"  # the lines of kCards,
                                                     # with the page numbers of a cartridge already there
  python tools/control_words.py part <picture.png> <x> <y> <w> <h>         # one part: a letter, a tab
  python tools/control_words.py note <picture.png> <x> <y> <w> <h>         # a line of kNotes: a part of a message
  python tools/control_words.py texts <evet.pkh> <evet.pkb> [--grep WORDS] # the lines that name controls
  python tools/control_words.py scripts <eve.pkh> <eve.pkb>                # the same in IE1 Japan's scripts

`texts` prints the game's text: keep its output out of the repository.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

FNV, PRIME = 0xCBF29CE484222325, 0x100000001B3
# The picture's name (tools/image.py export) -> our card; "1/6" is read from the original by hand.
CARDS = {
    "mpd_m01": "Announce", "mpd_m02": "Announce",
    "tt10": "Move", "tt11": "Intercept", "tt20": "Pass", "tt21": "PassAndGo", "tt22": "Plan", "tt23": "Shoot",
    "tt27": "Force", "tt28": "Sprint", "tt30": "Special", "tt31": "TimeOut", "tt80": "Walk", "tt81": "Menu",
    "tt82": "Talk", "tt83": "Recap", "tt85": "Swap", "tt88": "LongShot", "tt91": "Burst", "mbd_tutorial_21": "Burst",
}
WORDS = (r"stylet|tactile|écran|bouton|manette|stylus|touch|screen|button|pad\b|stilo|pennino|schermo|pulsant|"
         r"lápiz|pantalla|botón|\b[ABXYLR]\b|スタイラス|タッチ|ボタン|画面")


def fnv(numbers) -> int:
    h = FNV
    for n in numbers:
        h = ((h ^ n) * PRIME) & 0xFFFFFFFFFFFFFFFF
    return h


def text_fingerprint(text: bytes) -> int:
    """Of a line of dialogue as the game shows it: its "\\n" and "\\f" are one byte."""
    return fnv(text.replace(b"\\n", b"\n").replace(b"\\f", b"\f"))


def script_lines(data: bytes):
    """The lines written in a script of IE1 Japan: [u16 step][u8 kind][u8 size with these 4][text, two NUL or more, to
    a multiple of 4], without their "%2F" (a furigana) and "%1C" (a colour), which the game takes out before it
    shows them."""
    at = 4
    while at < len(data) - 4:
        size, end = data[at - 1], data.find(b"\0", at)
        if end - at < 4 or not 6 <= size - (end - at) <= 9 or any(data[end:at + size - 4]):
            at += 4
            continue
        line = re.sub(rb"%\d+[FC]", b"", data[at:end])
        try:
            yield line, line.decode("cp932")
        except UnicodeDecodeError:
            pass
        at += size


def picture_fingerprint(pixels: list[int]) -> int:
    """Of RGB15 pixels, row by row: the colours are numbered in the order they appear."""
    seen: dict[int, int] = {}
    return fnv(seen.setdefault(p, len(seen)) for p in pixels)


def rgb15(path: Path, box=None) -> list[int]:
    from PIL import Image

    im = Image.open(path).convert("RGB")
    im = im.crop(box or (0, 0, 256, 192))
    data = im.tobytes()
    return [data[i] >> 3 | (data[i + 1] >> 3) << 5 | (data[i + 2] >> 3) << 10 for i in range(0, len(data), 3)]


def luma(c: int) -> int:
    return ((c & 31) * 77 + (c >> 5 & 31) * 150 + (c >> 10 & 31) * 29) * 255 // (31 * 256)


def pages_like(title: str) -> dict[str, tuple[str, str, str]]:
    """Of the cards of a cartridge in control_words_data.h: name -> card, page, number of pages."""
    data = (Path(__file__).resolve().parents[1] / "runtime/src/control_words_data.h").read_text(encoding="utf-8")
    part = data.split("kCards[]")[1].split("};")[0].split(f"// {title}\n")[1]
    out = {}
    for line in part.splitlines():
        m = re.match(r"\s*\{0x\w+, (\w+), (\d+), (\d+), \d+\},\s*// (\w+)", line)
        if not m:
            break  # the next cartridge
        out[m[4]] = m.group(1, 2, 3)
    return out


def card_lines(folder: Path, like: str = "") -> list[str]:
    pages = pages_like(like) if like else {}
    out = {}
    for path in sorted(folder.rglob("*.png")):
        name = path.name.split(".")[0].lower()
        card = CARDS.get(name) or CARDS.get(name.removesuffix("a"))
        if not card:
            continue
        px = rgb15(path)
        print_ = picture_fingerprint(px)
        light = sum(luma(p) for p in px[::7]) // len(px[::7])
        what, page, count = pages.get(name, (card, 0, 0))
        out.setdefault(print_, f"    {{0x{print_:016X}ull, {what}, {page}, {count}, {light}}},  // {name}")
    return list(out.values())


def is_light(c: int) -> bool:
    r, g, b = c & 31, c >> 5 & 31, c >> 10 & 31
    return r >= 20 and abs(r - g) <= 1 and abs(g - b) <= 1


def note_line(path: Path, x: int, y: int, w: int, h: int) -> str:
    """The part's fingerprint, its size, then one of its light pixels and which of the 16 pixels from there are light."""
    px = rgb15(path, (x, y, x + w, y + h))
    def row_at(i: int) -> int:
        return sum(1 << n for n in range(min(16, w - i % w)) if is_light(px[i + n]))

    # The light pixel followed by the most changes: the rarest start in a scan. 0 when no pixel is light (a fixed place).
    starts = [i for i, c in enumerate(px) if is_light(c) and i % w + min(16, w // 2) <= w]
    probe = max(starts, key=lambda i: (row_at(i) ^ row_at(i) >> 1).bit_count(), default=0)
    row = row_at(probe)
    return f"0x{picture_fingerprint(px):016X}ull, {w}, {h}, {probe % w}, {probe // w}, 0x{row:04X}"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("cards")
    c.add_argument("folder", type=Path)
    c.add_argument("--like", default="", help="the cartridge whose page numbers to take, as written in kCards")
    p = sub.add_parser("part")
    p.add_argument("picture", type=Path)
    p.add_argument("box", type=int, nargs=4)
    n = sub.add_parser("note")
    n.add_argument("picture", type=Path)
    n.add_argument("box", type=int, nargs=4)
    t = sub.add_parser("texts")
    t.add_argument("index", type=Path)
    t.add_argument("pack", type=Path)
    t.add_argument("--grep", default=WORDS)
    j = sub.add_parser("scripts")
    j.add_argument("index", type=Path)
    j.add_argument("pack", type=Path)
    j.add_argument("--grep", default="ボタン|タッチ[しペ]")
    args = ap.parse_args()
    if args.cmd == "cards":
        print("\n".join(card_lines(args.folder, args.like)))
    elif args.cmd == "part":
        x, y, w, h = args.box
        print(f"0x{picture_fingerprint(rgb15(args.picture, (x, y, x + w, y + h))):016X}ull")
    elif args.cmd == "note":
        print(note_line(args.picture, *args.box))
    elif args.cmd == "scripts":
        from ntr import lz10
        from ntr.text import read_pack

        for key, data in read_pack(args.index.read_bytes(), args.pack.read_bytes()):
            for text, shown in script_lines(lz10.decompress(data) if data[:1] == b"\x10" else data or b""):
                if re.search(args.grep, shown):
                    print(f"0x{text_fingerprint(text):016X}ull  {key}  {shown}")
    else:
        import ie2_text
        from ntr.text import read_pack

        for key, data in read_pack(args.index.read_bytes(), args.pack.read_bytes()):
            if not data:
                continue
            for n, (_, kind, _, text) in enumerate(ie2_text.records(ie2_text.unpacked(data))):
                shown = ie2_text.decode(text) if kind in ie2_text.TEXT_KINDS else ""
                if re.search(args.grep, shown, re.IGNORECASE):
                    print(f"0x{text_fingerprint(text):016X}ull  {key}:{n}  {shown}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
