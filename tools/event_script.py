#!/usr/bin/env python3
"""Adds a character with a dialogue to a map of IE1 or IE2 (European cartridges), from a small description.

  python3 tools/event_script.py add build/ie1.pak agent.json out/       # out/files/...: the files changed, for a mod
  python3 tools/event_script.py show build/ie2fr.pak 21110000           # a script, one command a line, with its text

agent.json:
  {"map": "mr02b07", "uid": 1754, "variant": 41, "at": [3.5, 0.14, -22], "facing": 0,
   "talk": ["Bonjour!", {"ask": "On y va?", "yes": ["En route!", {"log": "GO"}], "no": ["Une autre fois."]}]}

"uid" is the player record that gives the look (unitbase.dat), "variant" a number of your own from 26 on, but 40, the
engine's own agent of the station: the game's passers-by of IE2 have less, and answer with their own text. "talk": a line said, a question, {"shop": n}, the
counter of a shop ("sell": true to sell to it, "style": 0 food, 1 clothes, 2 boots), or {"log": text}, a
command that writes to the game's debug log and does nothing else. A text may be one
per language ({"fr": ..., "en": ...}). "\\n" is a new row (three a page, about 37 letters each), "\\f" a new page.
The formats and what is known of the commands: docs/modding/WORLD.md. Nothing of the game is in what this file holds.
"""
import argparse
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie_world  # noqa: E402
from ie2_text import encode, records as text_records, text_file, unpacked  # noqa: E402
from ntr import lz10  # noqa: E402
from ntr.games import localize  # noqa: E402
from ntr.text import write_pack  # noqa: E402

INT, FIXED, STRING, RESULT, VARIABLE = 1, 2, 3, 4, 5
TEXT, NAME = 1, 3  # the kinds of the strings here are their argument's place, from 1
# The events, and the commands used here.
ON_MAP, ON_TALK = 0x1017, 0x1014
FUNCTION, WHEN, OPEN, CLOSE, ELSE, IF = 0x3001, 0x6012, 0x6001, 0x6002, 0x600C, 0x6008
SAME_TEXT, THIS_MAP, EQUAL, SPOKEN_TO, SPOKEN_VARIANT = 0x7011, 0x4027, 0x7003, 0x4015, 0x405F
LOOK, PUT, TURN = 0x3058, 0x305A, 0x305C
SPEAKER, SAY, ASK, ANSWER, END_TALK, LOG = 0x301A, 0x301D, 0x3057, 0x4020, 0x301E, 0x3070
SHOP_STYLE, SCREEN, NO_WINDOW, PICTURE_BACK = 0x4089, 0x307E, 0x4058, 0x3004
BUY, SELL = 10, 16  # the screens of a shop
CHAPTERS = {"ie1": (91000000, 91990000), "ie2": (21000000, 21990000)}


class Script:
    """The commands of a script being written after those it has, with the strings they use."""

    back = 0  # of the picture of the top screen after a shop, as each game does

    def __init__(self, code: bytes, text: bytes):
        self.code, self.text = bytearray(code), text_records(text)
        self.steps, self.strings = struct.unpack_from("<HH", code, 12)
        if len(code) != 0x20 + struct.unpack_from("<I", code, 0x10)[0] or len(self.text) != self.strings:
            raise ValueError("this script keeps its strings elsewhere")

    def functions(self) -> list[tuple[int, int]]:
        """(number, event) of each function."""
        return [(a[0][1], a[1][1]) for _, op, a in ie_world.records(bytes(self.code)) if op == FUNCTION]

    def next_function(self) -> int:
        n = max(n for n, _ in self.functions()) + 1
        if n >= 256:  # a script being run keeps a byte for each number
            raise ValueError("this script has no function number left")
        return n

    def add(self, op: int, *args, wait: bool = True) -> int:
        """One command: ints, floats (1/4096), bytes (a string), ("R", step), ("V", variable). Returns its step.
        wait: the script goes on once the command is over (a question does not wait: its answers show with it)."""
        self.steps += 1
        kinds, values = [], []
        for place, a in enumerate(args, 1):
            if isinstance(a, bytes):
                kinds.append(STRING)
                values.append(self.strings)
                self.text.append([self.steps, place, 0, a])
                self.strings += 1
            elif isinstance(a, tuple):
                kinds.append(RESULT if a[0] == "R" else VARIABLE)
                values.append(a[1])
            else:
                kinds.append(FIXED if isinstance(a, float) else INT)
                values.append(round(a * 4096) if isinstance(a, float) else a)
        types = bytearray((len(kinds) + 7) // 8 * 4)
        for i, k in enumerate(kinds):
            types[i // 2] |= k << 4 * (i % 2)
        body = bytes(types) + struct.pack(f"<{len(values)}i", *values)
        self.code += struct.pack("<HHHBB", self.steps, 8 + len(body), op, len(kinds), wait) + body
        return self.steps

    def open(self, depth: int) -> int:
        """A block: its end is written by close()."""
        self.add(OPEN, depth, 0)
        return len(self.code) - 4

    def close(self, depth: int, opened: int) -> None:
        start = struct.unpack_from("<H", self.code, opened - 16)[0]
        struct.pack_into("<i", self.code, opened, self.add(CLOSE, depth, start))

    def files(self) -> tuple[bytes, bytes]:
        text = text_file(self.text)
        records = len(self.code) - 0x20
        struct.pack_into("<IHHII", self.code, 8, 0x20 + records + len(text) - 4, self.steps, self.strings, records, len(text) - 4)
        return bytes(self.code), text


def write_talk(s: Script, who: tuple[int, int], steps: list, depth: int, line) -> None:
    for step in steps:
        if isinstance(step, dict) and "log" in step:
            s.add(LOG, step["log"].encode("ascii"))
            continue
        if isinstance(step, dict) and "shop" in step:
            # As the game's own counters do: the dialogue away, the look of the shop, its screen, the place again.
            s.add(END_TALK)
            s.add(NO_WINDOW, 0)
            s.add(SHOP_STYLE, step.get("style", 0), step["shop"])
            s.add(SCREEN, SELL if step.get("sell") else BUY, step["shop"])
            s.add(PICTURE_BACK, s.back)
            continue
        s.add(SPEAKER, 1, *who, 1)
        if isinstance(step, str) or "ask" not in step:
            s.add(SAY, line(step))
            continue
        s.add(SAY, line(step["ask"]), wait=False)
        s.add(ASK)
        s.add(IF, ("R", s.steps + 2))
        s.add(ANSWER)
        block = s.open(depth)
        write_talk(s, who, step.get("yes", []), depth + 1, line)
        s.close(depth, block)
        s.add(ELSE, depth)
        block = s.open(depth)
        write_talk(s, who, step.get("no", []), depth + 1, line)
        s.close(depth, block)


def add_character(s: Script, c: dict, line) -> None:
    """Two functions at the end of a chapter's script: the character put on its map, and what it says."""
    who, place = (c["uid"], c["variant"]), c["map"].encode("ascii")
    number = s.next_function()
    s.add(FUNCTION, number, ON_MAP)
    s.add(WHEN, ("R", s.steps + 2))
    s.add(SAME_TEXT, ("R", s.steps + 2), place)
    s.add(THIS_MAP)
    block = s.open(0)
    s.add(LOOK, *who, *([c["look"]] if "look" in c else []))
    s.add(PUT, *who, *map(float, c["at"]))
    s.add(TURN, *who, float(c.get("facing", 0)))
    s.close(0, block)

    s.add(FUNCTION, number + 1, ON_TALK)
    at = s.steps + 1
    s.add(WHEN, ("R", at + 1), ("R", at + 3), ("R", at + 5))
    s.add(SAME_TEXT, ("R", at + 2), place)
    s.add(THIS_MAP)
    s.add(EQUAL, ("R", at + 4), who[0])
    s.add(SPOKEN_TO)
    s.add(EQUAL, ("R", at + 6), who[1])
    s.add(SPOKEN_VARIANT)
    block = s.open(0)
    write_talk(s, who, c["talk"], 1, line)
    s.add(END_TALK)
    s.close(0, block)


def packs(world: ie_world.World) -> tuple[str, str]:
    """The script pack and its text's, without .pkh or .pkb."""
    names = ("eve" if world.game == "ie1" else "fr/eve", "fr/evet")
    return tuple(localize("data_iz/script/" + n, world.lang) for n in names)


def with_characters(lang: str, game: str, code: dict[int, bytes], text: dict[int, bytes],
                    characters: list[dict]) -> dict[int, tuple[bytes, bytes]]:
    """The chapters' scripts with the characters: (commands, texts) by number, not compressed."""

    def line(t) -> bytes:
        t = t if isinstance(t, str) else t.get(lang) or t["en"]
        return encode(t.replace("\n", "\\n").replace("\f", "\\f"))

    low, high = CHAPTERS[game]
    out = {}
    for key, d in code.items():
        if low <= key < high and d and text.get(key):
            s = Script(unpacked(d), unpacked(text[key]))
            if not {ON_MAP, ON_TALK} <= {event for _, event in s.functions()}:
                continue  # not a chapter's
            s.back = int(game == "ie1")
            for c in characters:
                add_character(s, c, line)
            out[key] = s.files()
    return out


def add(image: Path, characters: list[dict], out: Path) -> list[Path]:
    world = ie_world.World(image)
    if world.lang == "ja":
        raise SystemExit("error: European cartridges only")
    code_name, text_name = packs(world)
    code, text = world.pack(code_name), dict(world.pack(text_name))
    made = with_characters(world.lang, world.game, dict(code), text, characters)
    new_code = [(key, lz10.compress(made[key][0]) if key in made else d) for key, d in code]
    new_text = text | {key: lz10.compress(t) for key, (_, t) in made.items()}
    print(f"{len(made)} chapters: {', '.join(map(str, made))}")
    written = []
    for name, entries in ((code_name, new_code), (text_name, [(k, new_text[k]) for k, _ in world.pack(text_name)])):
        for ext, data in zip((".pkh", ".pkb"), write_pack(world.get(name + ".pkh"), entries)):
            path = out / "files" / (name + ext)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            written.append(path)
    return written


def show(image: Path, keys: list[int]) -> None:
    world = ie_world.World(image)
    code_name, text_name = packs(world)
    code, text = dict(world.pack(code_name)), dict(world.pack(text_name))
    marks = {INT: "", FIXED: "", STRING: "s", RESULT: "R", VARIABLE: "v", 6: "V"}
    for key in keys:
        lines = text_records(unpacked(text[key])) if text.get(key) else []
        for i, op, args in ie_world.records(unpacked(code[key])):
            said = [t.decode("latin1") for step, _, _, t in lines if step == i]
            print(f"{key} {i:5} {op:04x} " + " ".join(f"{marks.get(t, '?')}{v}" for t, v in args) + (f"  {said}" if said else ""))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("add", help="the files with the characters of a description")
    a.add_argument("image", type=Path)
    a.add_argument("json", type=Path)
    a.add_argument("out", type=Path)
    p = sub.add_parser("show", help="scripts as text")
    p.add_argument("image", type=Path)
    p.add_argument("key", type=int, nargs="+")
    args = ap.parse_args()
    if args.cmd == "show":
        show(args.image, args.key)
        return 0
    data = json.loads(args.json.read_text(encoding="utf-8"))
    for path in add(args.image, data if isinstance(data, list) else [data], args.out):
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
