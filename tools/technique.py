#!/usr/bin/env python3
"""A new special technique for Inazuma Eleven 2, with its own scene, as a mod (docs/modding/TECHNIQUES.md).

  python3 tools/technique.py list GAME [--free]                       # techniques, or the free rows
  python3 tools/technique.py export GAME 143 build/frost              # a folder to edit, from technique 143
  python3 tools/technique.py build GAME build/frost mods/frost        # the mod, or what changed in it

GAME is your own cartridge (.nds) or its package (.pak). `export` copies a technique of the game into a folder of
files anybody can edit; `build` compares the folder with the game and writes a mod that only holds what you
changed: the new technique is one more, the one it started from stays as it was, and other mods can add theirs.

In the folder:
  technique.json    its name, description, type, power, cost, element..., its number ("row") and its scene's
                    number ("animation"): both have to be free in the game and in the other mods
  title.png         the name shown over the scene (up to 160 x 32, see-through around the letters); as long as it is
                    the game's, a new one is drawn from the new name (needs Pillow)
  script.txt        the scene step by step: which part of which motion, when, the sounds
  motion/bodyN.json the player's motion for each of the 3 builds of player (22 bones); camera.json; ball.json;
  effectN.json      the effects' motion. In each, "parts" says which frames play in which part and how fast,
                    and "bones" where each bone is: a list of one value, or of one a frame
  effects/N/*.png   the effects' textures

The folder is made of the game's files: keep it to yourself and share the mod.
"""

import argparse
import json
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie2_data  # noqa: E402
import mod as modtool  # noqa: E402
from ie2_text import Game, encode, unpacked  # noqa: E402
from ntr import bps, image, nitro3d, png  # noqa: E402
from ntr.games import mod_games  # noqa: E402
from ntr.text import read_pack  # noqa: E402

COMMAND, NAMES = "data_iz/logic/fr/command.dat", "data_iz/logic/fr/command.STR"
SCRIPT, TITLES = "data_iz/script/act", "data_iz/pic3d/script/fr/mbv_c"
MOTIONS, CAMERAS = "data_iz/model/char/pcm", "data_iz/model/pac/cmr"
BALLS, EFFECTS = "data_iz/model/pac/bal_pac", "data_iz/effect3d/fr/eff"
FIRST_ANIMATION, LAST_ANIMATION = 190000, 199990  # free in the game, for new scenes
FIRST_ROW = 314  # the rows before are among the first techniques of the game: they are given last
ELEMENTS = {v: k for k, v in ie2_data.ELEMENTS.items()}
TYPES = {v: k for k, v in ie2_data.TYPES.items()}
BONES = ("root body waist chest arm1L arm2L arm3L arm1R arm2R arm3R head hairL hairR hair_back cape1 cape2 leg1L leg2L "
         "leg3L leg1R leg2R leg3R").split()
CAMERA = "camera eye roll lookat".split()
TITLE = (160, 32)


class TechniqueError(Exception):
    pass


# --- the script, as text ------------------------------------------------------------------------------------

ARGUMENTS = {1: "", 4: "@", 5: "$", 6: "&"}  # number, step, value of the scene, ...


def script_text(d: bytes) -> str:
    """One line a step: its number, its instruction, its arguments (1.5f: a decimal number, "text")."""
    end = 0x20 + struct.unpack_from("<I", d, 0x10)[0]
    texts, pos = {}, end
    while pos + 8 <= len(d):
        step, place, size = struct.unpack_from("<HHH", d, pos)
        if size < 8:
            break
        texts[step, place] = d[pos + 8:pos + size].split(b"\0")[0].decode("latin1")
        pos += size
    lines, pos = [], 0x20
    while pos + 8 <= end:
        step, size, op, count, _ = struct.unpack_from("<HHHBB", d, pos)
        if size < 8:
            break
        kinds = [d[pos + 8 + k // 2] >> 4 * (k % 2) & 15 for k in range(count)]
        at, out = pos + 8 + ((count + 1) // 2 + 3) // 4 * 4, []
        for k, kind in enumerate(kinds, 1):
            v = struct.unpack_from("<i", d, at)[0]
            if kind == 2:
                out.append(f"{v / 4096:g}f")
            elif kind == 3:
                out.append(json.dumps(texts[step, k]) if (step, k) in texts else f"?{v}")
            else:
                out.append(ARGUMENTS.get(kind, f"{kind}:") + str(v))
            at += 4
        lines.append(f"{step:4}  {op:04x}  {' '.join(out)}".rstrip())
        pos += size
    return "\n".join(lines) + "\n"


def script_edit(d: bytes, text: str) -> bytes:
    """The script with the arguments of `text`; its steps stay."""
    before, after = script_text(d).splitlines(), [ln for ln in text.splitlines() if ln.strip() and ln.strip()[0] != "#"]
    if [ln.split()[:2] for ln in before] != [ln.split()[:2] for ln in after]:
        raise TechniqueError("script.txt: the steps and their instructions have to stay, only the arguments change")
    code_end = 0x20 + struct.unpack_from("<I", d, 0x10)[0]
    out, strings, pos = bytearray(d), {}, 0x20
    for old, new in zip(before, after):
        step, size, _, count, _ = struct.unpack_from("<HHHBB", d, pos)
        if old != new:
            a, b = _arguments(old), _arguments(new)
            if len(a) != len(b):
                raise TechniqueError(f"script.txt, step {step}: {len(a)} arguments are expected")
            at = pos + 8 + ((count + 1) // 2 + 3) // 4 * 4
            for k, (x, y) in enumerate(zip(a, b), 1):
                if x != y:
                    if x[0] != y[0]:
                        raise TechniqueError(f"script.txt, step {step}: {y[1]} is not of the same kind as {x[1]}")
                    if x[0] == '"':
                        strings[step, k] = y[1].encode("latin1")
                    else:
                        struct.pack_into("<i", out, at, round(float(y[1]) * 4096) if x[0] == "f" else int(y[1]))
                at += 4
        pos += size
    pos, tail = code_end, bytearray()
    while pos + 8 <= len(d):
        step, place, size, zero = struct.unpack_from("<HHHH", d, pos)
        if size < 8:
            break
        new = strings.get((step, place))
        if new is None:
            tail += d[pos:pos + size]
        else:
            body = new + b"\0"
            body += bytes(-len(body) % 4)
            tail += struct.pack("<HHHH", step, place, 8 + len(body), zero) + body
        pos += size
    tail += d[pos:]
    if len(tail) != len(d) - code_end:
        struct.pack_into("<I", out, 8, code_end + len(tail))
        struct.pack_into("<I", out, 0x14, struct.unpack_from("<I", d, 0x14)[0] + len(tail) - (len(d) - code_end))
    return bytes(out[:code_end] + tail)


def _arguments(line: str) -> list[tuple[str, str]]:
    """(kind, value) of each argument of a line."""
    rest, out = line.split(None, 2)[2] if len(line.split(None, 2)) > 2 else "", []
    decoder = json.JSONDecoder()
    while rest := rest.strip():
        if rest[0] == '"':
            try:
                value, used = decoder.raw_decode(rest)
            except json.JSONDecodeError as e:
                raise TechniqueError(f"script.txt: {line.strip()}: {e}") from None
            out.append(('"', value))
            rest = rest[used:]
            continue
        word, _, rest = rest.partition(" ")
        kind = "f" if word.endswith("f") else word[0] if not (word[0].isdigit() or word[0] == "-") else ""
        out.append((kind, word.strip("f@$&?")))
    return out


# --- motions, as JSON ---------------------------------------------------------------------------------------

def _turn_json(m) -> list[float]:
    """A rotation (3 columns) as w, x, y, z."""
    (a, b, c), (d, e, f), (g, h, i) = m[:3], m[3:6], m[6:9]
    # From the largest of the four, whose sign is free: the others follow, half turns (w = 0) included.
    rows = ((1 + a + e + i, f - h, g - c, b - d), (f - h, 1 + a - e - i, b + d, c + g),
            (g - c, b + d, 1 - a + e - i, f + h), (b - d, c + g, f + h, 1 - a - e + i))
    q = max(rows, key=lambda r: r[rows.index(r)])
    size = math.copysign(math.sqrt(sum(v * v for v in q)), q[0] or 1)
    return [round(v / size, 6) for v in q]


def _turn(q) -> tuple:
    w, x, y, z = q
    n = math.sqrt(w * w + x * x + y * y + z * z)
    if n < 1e-6:
        raise TechniqueError(f"{q} is not a rotation (w, x, y, z)")
    w, x, y, z = w / n, x / n, y / n, z / n
    return (1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y),
            2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x),
            2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y))


def _parts_of(pac: list[bytes]) -> tuple[int, int]:
    """Where the CTB and the BCA0 are."""
    ctb = next(i for i, p in enumerate(pac) if p[:4] == b"CTB\0")
    return ctb, next(i for i, p in enumerate(pac) if p[:4] == b"BCA0")


def motion_json(pac: list[bytes], names: list[str]) -> dict:
    ctb, bca = _parts_of(pac)
    anim = nitro3d.read_animation(pac[bca])
    bones = []
    for i, b in enumerate(anim.bones):
        bone: dict = {"name": names[i] if i < len(names) else str(i)}
        if b.move is not None:
            bone["move"] = [[round(v, 4) for v in p] for p in b.move]
        if b.turn is not None:
            bone["turn"] = [_turn_json(m) for m in b.turn]
        if b.scale is not None:
            bone["scale"] = [[round(v, 4) for v in p] for p in b.scale]
        for key in ("move", "turn", "scale"):
            if key in bone and all(v == bone[key][0] for v in bone[key]):
                bone[key] = bone[key][:1]
        bones.append(bone)
    return {"frames": anim.frames, "parts": nitro3d.read_parts(pac[ctb]), "bones": bones}


def motion_edit(pac: list[bytes], names: list[str], wanted: dict) -> list[bytes]:
    """The parts of the PAC with the motion of the JSON; untouched when it is the one exported."""
    shown = motion_json(pac, names)
    ctb, bca = _parts_of(pac)
    out = list(pac)
    if wanted["parts"] != shown["parts"]:
        out[ctb] = nitro3d.write_parts(pac[ctb], wanted["parts"])
    if wanted["bones"] != shown["bones"]:
        anim = nitro3d.read_animation(pac[bca])
        if len(wanted["bones"]) != len(anim.bones):
            raise TechniqueError(f"{len(anim.bones)} bones are expected")
        for bone, old, new in zip(anim.bones, shown["bones"], wanted["bones"]):
            for key in ("move", "turn", "scale"):
                if new.get(key) != old.get(key):
                    values = new.get(key)
                    if values is None:
                        raise TechniqueError(f"{old['name']}: \"{key}\" cannot be taken away")
                    setattr(bone, key, [_turn(q) for q in values] if key == "turn" else [tuple(v) for v in values])
        out[bca] = nitro3d.edit_animation(pac[bca], anim)
    return out


# --- the title ----------------------------------------------------------------------------------------------

def title_pixels(pac: bytes) -> list[list[tuple[int, int, int, int]]]:
    pic = image.Picture(pac, "3d")
    pal = image.colours(pic.pal)
    width = pic.frames[0][2]
    return [[(*pal[c], 255) if c else (0, 0, 0, 0) for c in row[:width]] for row in pic.rows]


def draw_title(name: str, font: str | None = None) -> list[list[tuple[int, int, int, int]]]:
    """White letters with a black line around, as the game's."""
    try:
        from PIL import Image, ImageDraw, ImageFont
    except ImportError:
        raise TechniqueError("title.png is still the old name: draw the new one, or install Pillow and it is drawn for you") from None
    path = font or str(Path(__file__).resolve().parent / "fonts" / "Rubik-Regular.ttf")
    for size in range(22, 9, -1):
        letters = ImageFont.truetype(path, size)
        left, top, right, bottom = letters.getbbox(name, stroke_width=3)
        if right - left <= TITLE[0] and bottom - top <= TITLE[1]:
            break
    else:
        raise TechniqueError(f"{name!r} is too long for a title")
    at = (3 - left, (TITLE[1] - (bottom - top)) // 2 - top)
    whole, inside = Image.new("L", TITLE), Image.new("L", TITLE)
    ImageDraw.Draw(whole).text(at, name, font=letters, fill=255, stroke_width=3)
    ImageDraw.Draw(inside).text(at, name, font=letters, fill=255, stroke_width=1)
    a, b = whole.load(), inside.load()
    return [[(b[x, y],) * 3 + (255,) if a[x, y] > 127 else (0, 0, 0, 0) for x in range(TITLE[0])] for y in range(TITLE[1])]


def title_pac(rows: list[list[tuple[int, int, int, int]]]) -> bytes:
    """A title of its own: 16 colours, the see-through one first, in a 256 x 32 texture."""
    height, width = len(rows), len(rows[0])
    if width > TITLE[0] or height > TITLE[1]:
        raise TechniqueError(f"title.png is {width} x {height}: at most {TITLE[0]} x {TITLE[1]}")
    shown = [p[:3] for row in rows for p in row if p[3] > 127] or [(255, 255, 255)]
    pal = [(82, 246, 65), *nitro3d.few_colours(shown, 15)]
    pal += [pal[-1]] * (16 - len(pal))
    near = {c: min(range(1, 16), key=lambda k: sum((x - y) ** 2 for x, y in zip(pal[k], c))) for c in set(shown)}
    texels = bytearray(256 * 32 // 2)
    for y, row in enumerate(rows):
        for x, p in enumerate(row):
            if p[3] > 127:
                texels[(y * 256 + x) // 2] |= near[p[:3]] << 4 * (x % 2)
    five = [r * 31 // 255 | g * 31 // 255 << 5 | b * 31 // 255 << 10 for r, g, b in pal]
    parameters = struct.pack("<H6B4H", 1, 5, 2, 3, 0, 0, 0, 0, 0, width, 32)
    return nitro3d.write_pac([bytes(texels), struct.pack("<16H", *five), parameters])


# --- the technique ------------------------------------------------------------------------------------------

class Source:
    """What the tool reads of the cartridge."""

    def __init__(self, image_path: Path):
        self.game = Game(image_path)
        if not self.game.game.startswith("ie2"):
            raise TechniqueError("this tool reads Inazuma Eleven 2 (the European cartridges)")
        self.rows, self.names = self.game.retail(COMMAND), self.game.retail(NAMES)
        self._packs: dict[str, dict[int, bytes]] = {}

    def pack(self, name: str) -> dict[int, bytes]:
        if name not in self._packs:
            self._packs[name] = {k: d for k, d in read_pack(self.game.retail(name + ".pkh"), self.game.retail(name + ".pkb")) if k != 0xFFFFFFFF}
        return self._packs[name]

    def entry(self, name: str, key: int) -> bytes:
        return unpacked(self.pack(name)[key])

    def titles(self) -> dict[str, bytes]:
        return dict(image.read_hashed(self.game.retail(TITLES + ".pkh"), self.game.retail(TITLES + ".pkb")))

    def row(self, k: int) -> bytes:
        return self.rows[k * 28:k * 28 + 28]

    def text(self, index: int) -> str:
        return ie2_data.decode(self.names[index * 32:index * 32 + 128])

    def scene(self, animation: int) -> list[tuple[str, int, str]]:
        """(pack, key, file) of everything the scene is made of."""
        found = []
        for name, label in ((MOTIONS, "motion/body{}"), (CAMERAS, "camera{}"), (BALLS, "ball{}"), (EFFECTS, "effect{}")):
            keys = sorted(k for k in self.pack(name) if k // 100 == animation)
            for i, key in enumerate(keys):
                found.append((name, key, label.format(i if len(keys) > 1 or name in (MOTIONS, EFFECTS) else "")))
        return found


def _animation(row: bytes) -> int:
    return struct.unpack_from("<I", row, 0x18)[0]


def _free_rows(source: Source) -> list[int]:
    out = []
    for k in range(1, len(source.rows) // 28):
        name, description = struct.unpack_from("<HH", source.row(k), 0x14)
        if not any(source.row(k)[:0x14]) and description == name + 1 and not source.text(name) and not source.text(description):
            out.append(k)
    return sorted(out, key=lambda k: (k < FIRST_ROW, k))


def _names_of(name: str) -> list[str]:
    return BONES if name == MOTIONS else CAMERA if name == CAMERAS else []


def _png_rows(path: Path) -> list[list[tuple[int, int, int, int]]]:
    try:
        return png.read_png(path.read_bytes())[2]
    except png.PngError as e:
        raise TechniqueError(f"{path.name}: {e}") from None


def _write_png(path: Path, rows: list[list[tuple[int, int, int, int]]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png.write_png_rgba(len(rows[0]), len(rows), [bytes(v for p in row for v in p) for row in rows]))


def _dump(value, level: int = 0) -> str:
    """JSON with one frame a line."""
    pad = " " * level
    if isinstance(value, dict):
        return "{\n" + ",\n".join(f"{pad} {json.dumps(k)}: {_dump(v, level + 1)}" for k, v in value.items()) + f"\n{pad}}}"
    if isinstance(value, list) and value and isinstance(value[0], (list, dict)):
        flat = isinstance(value[0], list) or "bones" not in value[0] and not any(isinstance(v, list) for v in value[0].values())
        return "[\n" + ",\n".join(f"{pad} {json.dumps(v) if flat else _dump(v, level + 1)}" for v in value) + f"\n{pad}]"
    return json.dumps(value, ensure_ascii=False)


def _textures(model: bytes) -> list[nitro3d.Texture]:
    return [t for t in nitro3d.textures(model) if t.format in nitro3d.BITS]


def _model_of(pac: list[bytes]) -> int | None:
    return next((i for i, p in enumerate(pac) if p[:4] == b"BMD0"), None)


def _texture_rows(model: bytes, t: nitro3d.Texture) -> list[list[tuple[int, int, int, int]]]:
    pixels = nitro3d.texture_pixels(model, t)
    return [pixels[y * t.width:(y + 1) * t.width] for y in range(t.height)]


def cmd_list(args) -> int:
    source = Source(args.game)
    if args.free:
        print(" ".join(map(str, _free_rows(source))))
        return 0
    for t in ie2_data.techniques(source.rows, source.names):
        print(f"{t['id']:4}  {str(t['type']):8} {str(t['element']):6} power {t['power']:3}  TP {t['tp']:3}  scene {_animation(source.row(t['id'])):6}  {t['name']}")
    return 0


def cmd_export(args) -> int:
    source, out = Source(args.game), args.folder
    if out.exists() and any(out.iterdir()):
        raise TechniqueError(f"{out} already exists and is not empty")
    row = source.row(args.technique) if 0 <= args.technique < len(source.rows) // 28 else b""
    if not row or TYPES.get(ie2_data.TYPES.get(row[0], "")) not in (5, 6, 7, 8) or _animation(row) not in source.pack(SCRIPT):
        raise TechniqueError(f"{args.technique} is not a technique with a scene (see the list)")
    free = _free_rows(source)
    number = args.row or free[0]
    if number not in free:
        raise TechniqueError(f"row {number} is a technique of the game (list --free gives the free ones)")
    animation = _animation(row)
    out.mkdir(parents=True, exist_ok=True)
    name, description = struct.unpack_from("<HH", row, 0x14)
    about = {"from": args.technique, "row": number, "animation": args.animation or FIRST_ANIMATION + 10 * number,
             "name": source.text(name), "description": source.text(description), "type": ie2_data.TYPES[row[0]],
             "element": ie2_data.ELEMENTS.get(row[8], row[8]), "power": row[6], "tp": struct.unpack_from("<H", row, 4)[0],
             "partners": row[0x0A]}
    (out / "technique.json").write_text(json.dumps(about, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (out / "script.txt").write_text(script_text(source.entry(SCRIPT, animation)), encoding="utf-8")
    title = source.titles().get(f"mbv_c{args.technique:03d}.pac_")
    if title:
        _write_png(out / "title.png", title_pixels(unpacked(title)))
    for pack, key, label in source.scene(animation):
        pac = nitro3d.read_pac(source.entry(pack, key))
        path = out / (label + ".json")
        path.parent.mkdir(exist_ok=True)
        path.write_text(_dump(motion_json(pac, _names_of(pack))) + "\n", encoding="utf-8")
        if pack == EFFECTS and (model := _model_of(pac)) is not None:
            for t in _textures(pac[model]):
                _write_png(out / "effects" / label.removeprefix("effect") / f"{t.name}.png", _texture_rows(pac[model], t))
    print(f"{about['name']!r} is in {out}: change technique.json first (its name), then build")
    return 0


def _number(about: dict, key: str, low: int, high: int) -> int:
    v = about.get(key)
    if not isinstance(v, int) or not low <= v <= high:
        raise TechniqueError(f"technique.json: \"{key}\" is a number from {low} to {high}")
    return v


def make(source: Source, folder: Path) -> tuple[dict, dict[str, bytes]]:
    """data.json's content and the files it names, for the technique of a folder."""
    try:
        about = json.loads((folder / "technique.json").read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as e:
        raise TechniqueError(f"technique.json: {e}") from None
    origin = _number(about, "from", 0, len(source.rows) // 28 - 1)
    row, animation = _number(about, "row", 1, 511), _number(about, "animation", 1, 9999999)
    old, was = source.row(origin), _animation(source.row(origin))
    if row not in _free_rows(source):
        raise TechniqueError(f"row {row} is a technique of the game (list --free gives the free ones)")
    if animation in source.pack(SCRIPT) or animation % 10:
        raise TechniqueError(f"animation {animation} is taken or does not end with 0 ({FIRST_ANIMATION} to {LAST_ANIMATION} are free)")
    if about.get("type") not in TYPES or about.get("element") not in ELEMENTS:
        raise TechniqueError(f"technique.json: the type is {', '.join(k for k, v in TYPES.items() if 5 <= v <= 8)}, the element {', '.join(ELEMENTS)}")
    files: dict[str, bytes] = {}
    changes = {"0x00:u8": TYPES[about["type"]], "0x04:u16": _number(about, "tp", 0, 999), "0x06:u8": _number(about, "power", 0, 255),
               "0x08:u8": ELEMENTS[about["element"]], "0x18:u32": animation}
    fields = {"0x00:u8": old[0], "0x04:u16": struct.unpack_from("<H", old, 4)[0], "0x06:u8": old[6], "0x08:u8": old[8]}
    names = struct.unpack_from("<HH", source.row(row), 0x14)
    changes = {k: v for k, v in changes.items() if fields.get(k) != v}
    for key, room in (("name", 31), ("description", 127)):
        if about.get(key) and ie2_data.own_letters(about[key]) is None:
            raise TechniqueError(f"technique.json: a letter of \"{key}\" is not among the game's")
        if not about.get(key) or len(encode(about[key])) > room:
            raise TechniqueError(f"technique.json: \"{key}\" has from 1 to {room} letters")
    if len(encode(about["description"])) > 31:  # its own line holds 31: a longer one goes after the game's last text
        names = names[0], len(source.names) // 32 + 4 * _free_rows(source).index(row)
    changes |= {"0x14:u16": names[0], "0x16:u16": names[1]}
    data = {"format": 2,
            "tables": {COMMAND.replace("/fr/", "/@/"): {"size": 28, "rows": {str(row): {"copy": origin, "set": changes}}}},
            "texts": {NAMES.replace("/fr/", "/@/"): {str(names[0]): about["name"], str(names[1]): about["description"]}},
            "packs": {}}

    def entry(pack: str, key: int | str, copy: int, before: bytes, after: bytes, name: str) -> None:
        spec: dict = {"copy": copy}
        if after != before:
            files[f"data/{name}.bps"] = bps.encode(before, after)
            spec["patch"] = f"data/{name}.bps"
        data["packs"].setdefault(pack.replace("/fr/", "/@/"), {})[str(key)] = spec

    base = f"{row}"
    script = source.entry(SCRIPT, was)
    text = (folder / "script.txt").read_text(encoding="utf-8") if (folder / "script.txt").exists() else script_text(script)
    lines = []
    for line in text.splitlines():  # the scene and the title are the new technique's
        words = line.split()
        if words[1:2] == ["304a"] and words[2:] == [str(was)]:
            line = line.replace(str(was), str(animation))
        lines.append(line.replace(f'"mbv_c{origin:03d}"', f'"mbv_c{row:03d}"'))
    entry(SCRIPT, animation, was, script, script_edit(script, "\n".join(lines)), f"{base}-script")
    for pack, key, label in source.scene(was):
        before = source.entry(pack, key)
        pac = nitro3d.read_pac(before)
        path = folder / (label + ".json")
        after = pac
        if path.exists():
            try:
                after = motion_edit(pac, _names_of(pack), json.loads(path.read_text(encoding="utf-8")))
            except (json.JSONDecodeError, nitro3d.Nitro3dError, TechniqueError, KeyError, TypeError) as e:
                raise TechniqueError(f"{label}.json: {e}") from None
        if pack == EFFECTS and (model := _model_of(pac)) is not None:
            after = list(after)
            after[model] = _textures_edit(pac[model], folder / "effects" / label.removeprefix("effect"))
        entry(pack, animation * 100 + key % 100, key, before, nitro3d.write_pac(after) if after != pac else before,
              f"{base}-{label.replace('/', '-')}")
    title = source.titles().get(f"mbv_c{origin:03d}.pac_")
    rows = _png_rows(folder / "title.png") if (folder / "title.png").exists() else None
    if rows is None or title and rows == title_pixels(unpacked(title)):
        rows = draw_title(about["name"]) if about["name"] != source.text(struct.unpack_from("<H", old, 0x14)[0]) else rows
    if rows is not None:
        files[f"data/{base}-title.pac"] = title_pac(rows)
        data["packs"][TITLES.replace("/fr/", "/@/")] = {f"mbv_c{row:03d}.pac_": {"file": f"data/{base}-title.pac"}}
    return data, files


def _textures_edit(model: bytes, folder: Path) -> bytes:
    """The model with the pictures of the folder that are no longer the game's."""
    out, found = model, _textures(model)
    changed = []
    for t in found:
        path = folder / f"{t.name}.png"
        if path.exists() and (rows := _png_rows(path)) != _texture_rows(model, t):
            changed.append((t, [p for row in rows for p in row]))
    done: set[int] = set()
    for t, pixels in changed:
        # a palette may serve several textures: made again for the first one that changed, if all of them did
        users = [u for u in found if u.palette_at == t.palette_at]
        shared = len(users) > 1
        if shared and all(any(c is u for c, _ in changed) for u in users):
            if t.palette_at not in done:
                together = [p for c, px in changed if any(c is u for u in users) for p in px if p[3]]
                out = _palette_over(out, users, together)
                done.update(u.palette_at for u in users)
        try:
            out = nitro3d.put_pixels(out, t, pixels, shared)
        except nitro3d.Nitro3dError as e:
            raise TechniqueError(f"{path.parent.name}/{e}") from None
    return out


def _palette_over(model: bytes, users: list[nitro3d.Texture], pixels: list[tuple[int, int, int, int]]) -> bytes:
    """The colours several textures share, made again from the pixels of all of them."""
    size = users[0].colours
    colours = nitro3d.few_colours([p[:3] for p in pixels] or [(0, 0, 0)], size)
    out = bytearray(model)
    for i in range(size):
        r, g, b = colours[min(i, len(colours) - 1)]
        struct.pack_into("<H", out, users[0].palette_at + 2 * i, r * 31 // 255 | g * 31 // 255 << 5 | b * 31 // 255 << 10)
    return bytes(out)


def cmd_build(args) -> int:
    source = Source(args.game)
    data, files = make(source, args.folder)
    mod = args.mod
    about = json.loads((args.folder / "technique.json").read_text(encoding="utf-8"))
    (mod / "data").mkdir(parents=True, exist_ok=True)
    if not (mod / "mod.ini").exists():
        modtool._write_ini(mod, about["name"], args.author, about["description"].replace("\n", " "), mod_games(source.game.game))
    modtool.merge_data(mod, data, files, f"data/{about['row']}-")  # a mod can hold several techniques
    print(f"{about['name']!r} (technique {about['row']}) is in {mod}: {len(files)} files, {sum(map(len, files.values()))} bytes")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("list", help="the techniques of the game")
    p.add_argument("game", type=Path)
    p.add_argument("--free", action="store_true", help="the rows a new technique can take")
    p.set_defaults(run=cmd_list)
    p = sub.add_parser("export", help="a technique of the game as a folder to edit")
    p.add_argument("game", type=Path)
    p.add_argument("technique", type=int)
    p.add_argument("folder", type=Path)
    p.add_argument("--row", type=int, help="its number in the game (the first free one)")
    p.add_argument("--animation", type=int, help="its scene's number")
    p.set_defaults(run=cmd_export)
    p = sub.add_parser("build", help="the mod of a folder")
    p.add_argument("game", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("mod", type=Path)
    p.add_argument("--author", default="")
    p.set_defaults(run=cmd_build)
    args = ap.parse_args(argv)
    try:
        return args.run(args)
    except (TechniqueError, nitro3d.Nitro3dError) as e:
        sys.exit(f"error: {e}")


if __name__ == "__main__":
    sys.exit(main())
