#!/usr/bin/env python3
"""IE2's text as JSON, and a translation back into a mod (roadmap 4.2.a).

  python3 tools/ie2_text.py export build/ie2fr.pak build/text/fr.json     # or the .nds; --mod MOD: over a mod
  python3 tools/ie2_text.py apply build/ie2fr.pak my-language.json mods/MyLanguage --language en
  python3 tools/ie2_text.py check build/ie2fr.pak my-language.json

What is read (formats in docs/modding/IE2-TEXT.md):
  script/fr/evet.pkb, mcht.pkb  the lines of the event and match scripts: a PackNum pack of LZ10 files,
                                each [u32 size] then records [u16 script step][u16 kind][u16 size][u16 ?]
                                [text, NUL, NUL, padding to 4]; kind 1 is a line, 3 a place or a goal,
                                2 a file name (not text). Place: "evet:<file>:<record>".
  movie/txt/fr/*.dat            the subtitles of the movies. Place: "movie:<name>:<record>".
  logic/fr/*.str                the tables (technique names and descriptions, items, profiles...), a
                                string every 32 bytes. Place: "command.str:<offset>"; a string keeps
                                the room it has (up to the next one).

`export` writes every place and its text ("\\n" is a new row, as the game writes it). Translate a copy,
keep only what you change if you like, and `apply` writes the places that differ from the game as
.bps patches in the mod (no game data in it). The game finds a line by its script step, so a line can
be longer or shorter than the original; `check` tells the letters the font does not have, the table
strings that do not fit and the lines with more than 3 rows.

The JSON of `export` is the game's text: keep it to yourself, share the mod.
"""

import argparse
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie2_data  # noqa: E402  (the game's letters)
import mod as modtool  # noqa: E402
from ntr import letters, lz10  # noqa: E402
from ntr.games import game_of_rom, language, localize, mod_games  # noqa: E402
from ntr.font import Nftr  # noqa: E402
from ntr.text import Font, STR_READ, STR_STEP, read_pack, str_strings, subtitle_file, subtitle_records, write_pack  # noqa: E402

SCRIPT = "data_iz/script/fr"
MOVIE = "data_iz/movie/txt/fr"
LOGIC = "data_iz/logic/fr"
PACKS = ("evet", "mcht")
TABLES = ("command.str", "item.str", "unitbase.str", "sp_binder.str", "rpgtitle.str")
# Tables of fixed records with a string in a field: file -> (folder, record size, ((offset, room with the NUL), ...),
# records with text or None for all). The room is up to the first byte of data of any record.
RECORDS = {
    "teamtitle.dat": (LOGIC, 32, ((0, 26),), None),          # the titles of a team ("Onze sans nom")
    "item.dat": (LOGIC, 48, ((0, 33),), None),               # the names of the items
    "clearcondition.dat": (LOGIC, 81, ((1, 80),), None),     # what wins a match
    "schinfo.dat": (LOGIC, 48, ((0, 39),), None),            # the schools
    "clubinfo.dat": (LOGIC, 32, ((0, 31),), None),           # the regions of the clubs
    "livetalk.dat": (LOGIC, 16, ((0, 12),), 32),             # what the players shout in a match
    "movie_view.dat": (LOGIC, 114, ((18, 48), (66, 48)), None),  # the movies to watch again: number, title
    **{f"binderdata{x}.dat": (LOGIC, 48, ((4, 40),), None) for x in ("", "_area", "_b", "_f")},  # the binder's lists
    "gmapbase.dat": (LOGIC, 32, ((0, 32),), None),           # the places of the map
    **{f"gmapbase_{n:02d}.dat": (LOGIC, 18, ((0, 18),), None) for n in range(1, 11)},
    "blogpost.dat": (SCRIPT, 584, ((2, 66), (68, 514)), None),  # the club's blog: title and post
    "blogres.dat": (SCRIPT, 264, ((3, 261),), None),         # the comments under a post
    "bgm_collection.bin": (LOGIC, 144, ((16, 128),), None),  # the titles of the music
}
# Files of records of several sizes, where a string follows its length (u16, with the NUL): the
# messages of the contacts' network ("Jimmy Mach a rejoint votre équipe!"). A string keeps its length.
SIZED = {"jinmyakudata.dat": LOGIC}
LINE_FILES = {"shopname.dat": LOGIC}  # one string a line (CR LF), read whole: a line can be longer
TEXT_KINDS = (1, 3)  # 2: a file name
ROWS = 3  # rows of a page of the dialogue box ("\\f" starts a page)
WIDTH = 237  # pixels of a row: the widest of the game's French lines
FONT = "data_iz/font/FONT12.NFTR"
FONTS = [FONT] + [f"data_iz/font/{name}.NFTR" for name in ("FONT12T", "FONT12N", "FONT8")]
FORMATS = re.compile(r"%[sd]")  # what the game fills in (a name, a number): kept as they are
FIXED = TABLES + tuple(RECORDS) + tuple(SIZED)
PLACE = re.compile(r"(evet|mcht):(\d+):(\d+)|movie:(\w+):(\d+)|(" + "|".join(map(re.escape, FIXED)) + r"):(\d+)"
                   r"|(" + "|".join(map(re.escape, LINE_FILES)) + r"):(\d+)")


class TextError(Exception):
    pass


def encode(s: str) -> bytes:
    _, back = ie2_data.letters()
    out = bytearray()
    for ch in s:
        if ord(ch) < 0x80:
            out.append(ord(ch))
        elif ch in back:
            out.append(back[ch])
        elif ch in letters.CODES:  # a letter apply adds to the fonts
            out += letters.CODES[ch].to_bytes(2, "big")
        else:
            try:
                out += ch.encode("cp932")
            except UnicodeEncodeError:
                raise TextError(f"{ch!r} is not in the game's font") from None
    return bytes(out)


def decode(b: bytes) -> str:
    return ie2_data.decode(b)


# ---------- the text files of the scripts ----------

def records(d: bytes) -> list[list]:
    """[script step, kind, ?, text without the NULs] of a text file of evet/mcht."""
    if len(d) < 4 or struct.unpack_from("<I", d)[0] != len(d) - 4:
        raise TextError("not a text file of the scripts")
    out, i = [], 4
    while i < len(d):
        step, kind, size, extra = struct.unpack_from("<HHHH", d, i)
        if size < 8 or i + size > len(d):
            raise TextError(f"record at {i:#x} runs past the file")
        out.append([step, kind, extra, d[i + 8:i + size].split(b"\0")[0]])
        i += size
    return out


def text_file(recs: list[list]) -> bytes:
    """The text file back: each record padded as the game does (two NULs, then to 4 bytes)."""
    body = bytearray()
    for step, kind, extra, text in recs:
        size = (8 + len(text) + 2 + 3) // 4 * 4
        if size > 0xFFFF:
            raise TextError("a line is too long")
        body += struct.pack("<HHHH", step, kind, size, extra) + text + bytes(size - 8 - len(text))
    return struct.pack("<I", len(body)) + bytes(body)


class Game:
    """The game's files, with a mod's over them (for export --mod)."""

    def __init__(self, image: Path, base: Path | None = None):
        self.image = image
        self.rom = modtool.load_image(image)
        self.base = base
        # The paths below name the French cartridges' folders (data_iz/script/fr); a European
        # cartridge (BEEP) has the same files in data_iz/script/en (config/<game>/dumps.json).
        self.game = game_of_rom(self.rom.header.game_code)
        self.lang = language(self.rom.header.game_code)

    def local(self, rel: str) -> str:
        """rel in this cartridge's language folder."""
        return localize(rel, self.lang)

    def retail(self, rel: str) -> bytes:
        rel = self.local(rel)
        data = modtool.original(self.rom, "files/" + rel)
        if data is None:
            raise SystemExit(f"error: {rel} is not in the game (IE2?)")
        return data

    def get(self, rel: str) -> bytes:
        rel = self.local(rel)
        if self.base:
            whole, patch = self.base / "files" / rel, self.base / "files" / (rel + modtool.PATCH)
            if whole.exists():
                return whole.read_bytes()
            if patch.exists():
                from ntr import bps
                return bps.apply(patch.read_bytes(), self.retail(rel))
        return self.retail(rel)

    def pack(self, name: str, retail: bool = False) -> list[tuple[int, bytes]]:
        get = self.retail if retail else self.get
        return read_pack(get(f"{SCRIPT}/{name}.pkh"), get(f"{SCRIPT}/{name}.pkb"))

    def movies(self) -> list[str]:
        return sorted(n.split("/")[-1][:-4] for n in modtool.file_ids(self.rom) if n.startswith(self.local(MOVIE) + "/") and n.endswith(".dat"))


def fixed_path(name: str) -> str:
    return f"{RECORDS[name][0] if name in RECORDS else SIZED.get(name, LOGIC)}/{name}"


def sized_strings(d: bytes) -> list[tuple[int, int]]:
    """(offset, room with the NUL) of the strings that follow their length (u16: the length of the
    string, rounded up to even). A translation keeps within the original's bytes."""
    out, i = [], 0
    while i + 4 <= len(d):
        n = struct.unpack_from("<H", d, i)[0]
        end = d.find(b"\0", i + 2)
        text = d[i + 2:end]
        if end > 0 and 4 <= n <= 0x200 and n == (len(text) + 1) // 2 * 2 \
                and all(c >= 0x20 or c == 0x0A for c in text) and re.search(rb"[A-Za-z]{2}", text):
            out.append((i + 2, len(text) + 1))
            i = end + 1
        else:
            i += 1
    return out


def fixed_slots(name: str, d: bytes) -> list[tuple[int, int]]:
    """(offset, room with the NUL) of the strings of a .str table or a table of records."""
    if name in SIZED:
        return sized_strings(d)
    if name not in RECORDS:
        return str_strings(d)
    _, size, fields, count = RECORDS[name]
    n = len(d) // size if count is None else count
    return [(r * size + at, room) for r in range(n) for at, room in fields]


def split_lines(d: bytes) -> list[bytes]:
    return d.split(b"\r\n")


def unpacked(d: bytes) -> bytes:
    return (lz10.try_decompress(d) if d[:1] == b"\x10" else None) or d


def texts(game: Game) -> dict[str, str]:
    """Every place and its text."""
    out = {}
    for name in PACKS:
        for key, d in game.pack(name):
            if not d:
                continue
            for n, (_, kind, _, text) in enumerate(records(unpacked(d))):
                if kind in TEXT_KINDS and text:
                    out[f"{name}:{key}:{n}"] = decode(text)
    for movie in game.movies():
        d = game.get(f"{MOVIE}/{movie}.dat")
        for n, (_, _, at) in enumerate(subtitle_records(d)):
            out[f"movie:{movie}:{n}"] = decode(d[at:].split(b"\0")[0])
    for table in FIXED:
        d = game.get(fixed_path(table))  # the places are the game's, the text may be the mod's
        for at, room in fixed_slots(table, game.retail(fixed_path(table))):
            text = d[at:at + min(room, STR_READ)].split(b"\0")[0]
            if text or table in TABLES:
                out[f"{table}:{at}"] = decode(text)
    for name, folder in LINE_FILES.items():
        for n, line in enumerate(split_lines(game.get(f"{folder}/{name}"))):
            if line:
                out[f"{name}:{n}"] = decode(line)
    return out


def added_letters(wanted: dict[str, str]) -> set[str]:
    """The letters of a translation that the game's fonts lack and apply draws."""
    _, back = ie2_data.letters()
    return {ch for text in wanted.values() for ch in text if ch in letters.CODES and ch not in back}


def with_letters(font: bytes, added: set[str]) -> bytes:
    _, back = ie2_data.letters()
    nftr = Nftr.read(font)
    letters.add(nftr, added, lambda ch: back.get(ch, ord(ch)))
    return nftr.write()


def codes(row: str) -> list[int]:
    """The codes of a row, one or two bytes each."""
    b, i, out = encode(row), 0, []
    while i < len(b):
        one = b[i] < 0x80 or 0xA1 <= b[i] <= 0xDF
        out.append(b[i] if one else b[i] << 8 | b[i + 1])
        i += 1 if one else 2
    return out


def width(font: Font, row: str) -> int:
    """Pixels of a row in the game's font (each letter's advance)."""
    return sum(font.advance(c) for c in codes(row))


WARNING = "(warning) "


def problems(game: Game, wanted: dict[str, str]) -> list[str]:
    """What cannot be written (errors), and what may not show well (starting with WARNING)."""
    found = []
    retail = texts(Game(game.image))
    rooms = {}
    for table in FIXED:
        for at, room in fixed_slots(table, game.retail(fixed_path(table))):
            rooms[f"{table}:{at}"] = room
    font = Font(with_letters(game.retail(FONT), added_letters(wanted)))
    for place, text in wanted.items():
        m = PLACE.fullmatch(place)
        if not m or place not in retail:
            found.append(f"{place}: not a place of the game's text")
            continue
        try:
            b = encode(text)
        except TextError as e:
            found.append(f"{place}: {e}")
            continue
        lost = [ch for ch in dict.fromkeys(text) if ord(ch) >= 0x80 and codes(ch)[0] not in font.glyph]
        if lost and text != retail[place]:
            found.append(f"{place}: {' '.join(lost)} is not in the game's font")
        if sorted(FORMATS.findall(text)) != sorted(FORMATS.findall(retail[place])):
            found.append(f"{place}: keep {' '.join(FORMATS.findall(retail[place])) or 'no %s or %d'} (the game fills them in)")
        if m[8] and ("\r" in text or "\n" in text):
            found.append(f"{place}: one line, without a new row")
        if m[6]:
            if len(b) >= rooms[place]:
                found.append(f"{place}: {len(b)} bytes, the room is {rooms[place] - 1}")
        elif m[1]:
            for page in text.split("\\f"):
                rows = page.split("\\n")
                if len(rows) > ROWS:
                    found.append(f"{WARNING}{place}: {len(rows)} rows on a page, the box has {ROWS}")
                for row in rows:
                    if width(font, FORMATS.sub("", row)) > WIDTH:
                        found.append(f"{WARNING}{place}: “{row}” is {width(font, FORMATS.sub('', row))} pixels, the box has {WIDTH}")
    return found


def apply(game: Game, wanted: dict[str, str], out: Path, language: str = "") -> int:
    """Writes the places that differ from the game as patches in the mod; returns how many."""
    bad = [p for p in problems(game, wanted) if not p.startswith(WARNING)]
    if bad:
        raise SystemExit("error: " + "\n       ".join(bad))
    changed = 0
    by_pack: dict[str, dict[int, dict[int, bytes]]] = {}
    by_movie: dict[str, dict[int, bytes]] = {}
    by_table: dict[str, dict[int, bytes]] = {}
    by_lines: dict[str, dict[int, bytes]] = {}
    for place, text in wanted.items():
        m = PLACE.fullmatch(place)
        b = encode(text)
        if m[1]:
            by_pack.setdefault(m[1], {}).setdefault(int(m[2]), {})[int(m[3])] = b
        elif m[4]:
            by_movie.setdefault(m[4], {})[int(m[5])] = b
        elif m[6]:
            by_table.setdefault(m[6], {})[int(m[7])] = b
        else:
            by_lines.setdefault(m[8], {})[int(m[9])] = b
    for name, files in by_pack.items():
        entries = game.pack(name, retail=True)
        new, touched = [], False
        for key, d in entries:
            if key in files and d:
                recs = records(unpacked(d))
                for n, b in files[key].items():
                    if n >= len(recs) or recs[n][1] not in TEXT_KINDS:
                        raise SystemExit(f"error: {name}:{key}:{n} is not a line")
                    if recs[n][3] != b:
                        recs[n][3] = b
                        changed += 1
                        touched = True
                d = lz10.compress(text_file(recs)) if d[:1] == b"\x10" else text_file(recs)
            new.append((key, d))
        pkh = game.retail(f"{SCRIPT}/{name}.pkh")
        if touched:
            h, body = write_pack(pkh, new)
            modtool.write(out / "files" / game.local(SCRIPT) / f"{name}.pkh", pkh, h, True)
            modtool.write(out / "files" / game.local(SCRIPT) / f"{name}.pkb", game.retail(f"{SCRIPT}/{name}.pkb"), body, True)
    for movie, subs in by_movie.items():
        d = game.retail(f"{MOVIE}/{movie}.dat")
        recs = subtitle_records(d)
        keep = {n: b for n, b in subs.items() if n < len(recs) and d[recs[n][2]:].split(b"\0")[0] != b}
        if keep:
            changed += len(keep)
            modtool.write(out / "files" / game.local(MOVIE) / f"{movie}.dat", d, subtitle_file(d, keep), True)
    for table, strings in by_table.items():
        d = bytearray(game.retail(fixed_path(table)))
        rooms = dict(fixed_slots(table, bytes(d)))
        before = bytes(d)
        for at, b in strings.items():
            if d[at:at + min(rooms[at], STR_READ)].split(b"\0")[0] != b:
                d[at:at + rooms[at]] = b + bytes(rooms[at] - len(b))
                changed += 1
        if bytes(d) != before:
            modtool.write(out / "files" / game.local(fixed_path(table)), before, bytes(d), True)
    for name, lines in by_lines.items():
        rel = f"{LINE_FILES[name]}/{name}"
        before = game.retail(rel)
        rows = split_lines(before)
        for n, b in lines.items():
            if n < len(rows) and rows[n] != b:
                rows[n] = b
                changed += 1
        after = b"\r\n".join(rows)
        if after != before:
            modtool.write(out / "files" / game.local(rel), before, after, True)
    added = added_letters(wanted)
    for rel in FONTS if changed and added else ():
        before = game.retail(rel)
        modtool.write(out / "files" / game.local(rel), before, with_letters(before, added), True)
    if changed:
        out.mkdir(parents=True, exist_ok=True)
        ini = out / "mod.ini"
        if not ini.exists():
            # type and language: the launcher lists the translations in Settings, Language (one at a time)
            ini.write_text(f"[mod]\nname = {out.name}\nversion = 1\nauthor = \ngame = {mod_games(game.game)}\n"
                           "description = A translation of the game's text.\n"
                           + (f"type = translation\nlanguage = {language}\n" if language else ""), encoding="utf-8")
    return changed


def load(path: Path) -> dict[str, str]:
    """A JSON file, or a folder of them."""
    files = sorted(path.glob("*.json")) if path.is_dir() else [path]
    out = {}
    for f in files:
        out.update(json.loads(f.read_text(encoding="utf-8")))
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("export", help="the game's text as JSON")
    e.add_argument("image", type=Path)
    e.add_argument("out", type=Path)
    e.add_argument("--mod", type=Path, help="read the text with this mod over the game")
    a = sub.add_parser("apply", help="a translation into a mod (.bps patches)")
    a.add_argument("image", type=Path)
    a.add_argument("text", type=Path, help="a JSON file or a folder of them")
    a.add_argument("out", type=Path)
    a.add_argument("--language", default="", help="its language code (en, es...): the launcher offers it in Settings")
    c = sub.add_parser("check", help="what does not fit")
    c.add_argument("image", type=Path)
    c.add_argument("text", type=Path)
    args = ap.parse_args()
    if args.cmd == "export":
        found = texts(Game(args.image, args.mod))
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(found, ensure_ascii=False, indent=0), encoding="utf-8")
        print(f"{len(found)} places in {args.out}")
        return 0
    game = Game(args.image)
    wanted = load(args.text)
    if args.cmd == "check":
        found = problems(game, wanted)
        for p in found:
            print(p)
        print(f"{len(wanted)} places, {len(found)} problems")
        return 1 if any(not p.startswith(WARNING) for p in found) else 0
    if args.language and not re.fullmatch(r"[a-z]{2,3}(-[A-Za-z]{2,4})?", args.language):
        raise SystemExit(f"error: {args.language!r} is not a language code (en, es, pt-BR...)")
    n = apply(game, wanted, args.out, args.language)
    print(f"{n} places changed in {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
