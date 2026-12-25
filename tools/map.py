#!/usr/bin/env python3
"""A new map for Inazuma Eleven 2, made in any 3D program that writes OBJ files (Blender).

  python3 tools/map.py show GAME mr12b05                       # a map of the game: its size and its ways out
  python3 tools/map.py new GAME FOLDER --from mr12b05          # a small map to start from
  python3 tools/map.py build GAME FOLDER MOD                   # the mod

GAME is the cartridge (.nds) or its .pak. The map is entirely yours: nothing of the game goes in the folder or in the
mod, but the patch that opens the way from a map of the game. docs/modding/MAPS.md says how to draw one.
"""
import argparse
import json
import math
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie2_data  # noqa: E402
import ie_world  # noqa: E402
import mod as modtool  # noqa: E402
from ie2_text import Game, unpacked  # noqa: E402
from ntr import bps, nitro3d, nsbmd, ssd  # noqa: E402
from ntr.games import mod_games  # noqa: E402
from ntr.png import read_png  # noqa: E402
from ntr.text import read_pack  # noqa: E402

MODELS, COLLISIONS, TEXTURES = "data_iz/model/obj/fr/mr_nsbmd", "data_iz/model/obj/fr/mr_bcd", "data_iz/model/obj/fr/mr_nsbtx"
PLACES, SCENERY = "data_iz/script/fr/mr_mbld", "data_iz/script/fr/mr_mdjd"
TOP_SCREEN = "data_iz/map2d/fr/map2d"
INDEX = "data_iz/logic/mapidx.dat"  # the number of each map's events
EVENTS, EVENT_TEXTS = "data_iz/script/fr/eve", "data_iz/script/fr/evet"
ARRIVAL = 25040000  # the script played when one comes to a map, with the number above
MAP_SIDE = 256  # of the picture of the top screen; the console shows its middle 192 lines
SMOOTH, EXIT, EXIT_COUNT = 0x4022, 0x4027, 0x400D
EXAMPLE = Path(__file__).resolve().parents[1] / "docs/modding/examples/secret-pitch"
WALL_HEIGHT = 4.0  # of the walls put around the floor when the model has none
STEEPEST = 0.6  # a face that leans more is no floor


class MapError(ValueError):
    pass


def number_of(name: str) -> int:
    """The number of a map in the packs (mr12b05: 44305)."""
    m = re.fullmatch(r"mr(\d\d)([bi])(\d\d)", name)
    if not m:
        raise MapError(f"{name!r}: a map is called mr, its region, b outside or i inside, its number: mr12b07")
    return 1100 + 3600 * int(m[1]) + (700 if m[2] == "i" else 0) + int(m[3])


# --- the model ------------------------------------------------------------------------------------


def read_obj(path: Path) -> tuple[dict[str, list], dict[str, Path]]:
    """The faces of each object, as (material, corners), and the picture of each material. A corner is (x, y, z), (u, v)
    from the top left, (r, g, b) or None when the file has no colours."""
    places, colours, coords = [], [], []
    objects: dict[str, list] = {}
    pictures: dict[str, Path] = {}
    here, material = "", ""
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        words = line.split()
        if not words or words[0].startswith("#"):
            continue
        try:
            if words[0] == "v":
                v = [float(w) for w in words[1:]]
                places.append(tuple(v[:3]))
                colours.append(tuple(min(255, max(0, round(c * 255))) for c in v[3:6]) if len(v) >= 6 else None)
            elif words[0] == "vt":
                coords.append((float(words[1]), 1 - float(words[2])))
            elif words[0] in ("o", "g"):
                here = " ".join(words[1:])
            elif words[0] == "usemtl":
                material = " ".join(words[1:])
            elif words[0] == "mtllib":
                pictures |= _read_mtl(path.parent / line.split(None, 1)[1].strip())
            elif words[0] == "f":
                corners = []
                for w in words[1:]:
                    at, uv = (w.split("/") + [""])[:2]
                    i, j = int(at), int(uv or 0)
                    i, j = i - 1 if i > 0 else i, j - 1 if j > 0 else j
                    corners.append((places[i], coords[j] if uv else (0.0, 0.0), colours[i]))
                for k in range(1, len(corners) - 1):
                    objects.setdefault(here, []).append((material, (corners[0], corners[k], corners[k + 1])))
        except MapError:
            raise
        except (ValueError, IndexError):
            raise MapError(f"{path.name}, line {n}: not understood: {line.strip()[:60]}") from None
    if not objects:
        raise MapError(f"{path.name} has no faces")
    return objects, pictures


def _read_mtl(path: Path) -> dict[str, Path]:
    out, material = {}, ""
    if not path.exists():
        raise MapError(f"{path.name} is missing: export the materials with the model")
    for line in path.read_text(encoding="utf-8").splitlines():
        words = line.split(None, 1)
        if len(words) == 2 and words[0] == "newmtl":
            material = words[1].strip()
        elif len(words) == 2 and words[0] == "map_Kd":
            out[material] = path.parent / words[1].strip().replace("\\", "/")
    return out


def _up(triangle) -> tuple[float, float]:
    """The height of a face's normal (1: flat, seen from above), and twice its area."""
    a, b, c = triangle
    u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
    n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    size = math.sqrt(sum(x * x for x in n))
    return (n[1] / size if size else 0.0), size


def walls_around(floor: list[tuple]) -> list[tuple]:
    """Walls on the edges of the floor that no other face shares, seen from the inside."""
    def key(at):
        return tuple(round(v * 256) for v in at)

    edges: dict[tuple, tuple | None] = {}
    for t in floor:
        for i in range(3):
            a, b = t[i], t[(i + 1) % 3]
            if (key(b), key(a)) in edges:
                edges[key(b), key(a)] = None
            else:
                edges[key(a), key(b)] = (a, b)
    walls = []
    for edge in edges.values():
        if edge:
            a, b = edge
            high_a, high_b = (a[0], a[1] + WALL_HEIGHT, a[2]), (b[0], b[1] + WALL_HEIGHT, b[2])
            low_a, low_b = (a[0], a[1] - 1, a[2]), (b[0], b[1] - 1, b[2])
            walls += [(low_a, high_b, low_b), (low_a, high_a, high_b)]
    return walls


def shade(triangle) -> tuple[int, int, int]:
    """The colour of a face when the model brings none: a little darker on the sides, as if lit from above."""
    up, _ = _up([c[0] for c in triangle])
    v = round(255 * (0.72 + 0.28 * max(0.0, up)))
    return v, v, v


def split(objects: dict[str, list]) -> tuple[list, list, list]:
    """(what is drawn, walls, floor) of a model: the objects called wall... and floor... are not drawn."""
    drawn, walls, floor = [], [], []
    for name, faces in objects.items():
        bare = [tuple(c[0] for c in t) for _, t in faces]
        if name.lower().startswith("wall"):
            walls += bare
        elif name.lower().startswith("floor"):
            floor += bare
        else:
            drawn += faces
    if not floor:
        raise MapError("the model has no object called \"floor\": it is what one walks on")
    for i, t in enumerate(floor):
        up, size = _up(t)
        if size and up < 0:
            floor[i], up = (t[0], t[2], t[1]), -up
        if size and up < STEEPEST:
            raise MapError(f"floor: the face around {tuple(round(v, 1) for v in t[0])} is too steep to walk on")
    return drawn, walls + ([] if walls else walls_around(floor)), floor


def picture(name: str, path: Path) -> nsbmd.Picture:
    if not path.exists():
        raise MapError(f"{path.name}, the picture of the material {name}, is missing")
    width, height, rows = read_png(path.read_bytes())
    return nsbmd.Picture(name, width, height, [p for row in rows for p in row])


# --- the scripts ----------------------------------------------------------------------------------


def exit_command(way: dict, to: str) -> tuple:
    """What takes the player elsewhere: a box on the ground, the map it leads to and where one arrives there."""
    def three(key, least=None):
        v = way.get(key)
        if not isinstance(v, list) or len(v) != 3 or not all(isinstance(x, (int, float)) for x in v):
            raise MapError(f"\"{key}\" of the way to {to} is three numbers: x, y, z")
        if least is not None and min(v) < least:
            raise MapError(f"\"{key}\" of the way to {to}: at least {least}")
        return [float(x) for x in v]

    return (EXIT, *three("at"), *three("size", .5), float(way.get("turn", 0)), 0, to, 0, 0, *three("arrive"),
            float(way.get("facing", 0)), -1, *[0.0] * 9)


def places_script(name: str, ways: list[tuple[dict, str]], sky: tuple[int, int, int]) -> bytes:
    return ssd.write([(SMOOTH, 0.0, 0.0, 0.0, 0.0), (0x4024, *sky), (0x4011, name + "dt1", ""), (0x4009, 1),
                      (0x400A, 0, 0.0, 0.0, 0.0, name), (0x400B, 0), (EXIT_COUNT, len(ways)),
                      *(exit_command(way, to) for way, to in ways), (0x400F, 0), (0x4029, 0)])


def scenery_script(name: str) -> bytes:
    """The model of the map and its collisions, each put at the middle."""
    def put(i: int) -> tuple:
        return (0x4019, i, i, 0.0, 0.0, 0.0, i - 1, "", 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 63)

    return ssd.write([(0x4028, 4915 / 4096), (0x4014, 2), (0x4016, 0, name + "m01.imd", 0, 0), (0x4016, 1, name + "a.imd", 0, 0),
                      (0x4015,), (0x4017, 2), put(0), put(1), (0x4018,)])


def commands(script: bytes) -> list[tuple]:
    """A script of the game as ssd.write takes it."""
    texts = ie_world.strings(script)
    return [(op, *[texts.get((i, (len(a) + 7) // 8 + j), "") if t == 3 else float(v) if t == 2 else v
                   for j, (t, v) in enumerate(a)]) for i, op, a in ie_world.records(script)]


def with_exits(script: bytes, ways: list[tuple[dict, str]]) -> bytes:
    """The script of a map of the game with more ways out."""
    steps = commands(script)
    if ssd.write(steps) != script:
        raise MapError("the map of the game to come from is not written as expected")
    at = next(i for i, s in enumerate(steps) if s[0] == EXIT_COUNT)
    count = steps[at][1]
    if count + len(ways) > 8:
        raise MapError("the map of the game to come from has too many ways out already")
    steps[at] = (EXIT_COUNT, count + len(ways))
    steps[at + 1 + count:at + 1 + count] = [exit_command(way, to) for way, to in ways]
    return ssd.write(steps)


def without_exits(script: bytes, to: str) -> bytes:
    """The script of a map of the game without the ways out that lead to a new map."""
    steps = [s for s in commands(script) if not (s[0] == EXIT and to in s[1:])]
    at = next(i for i, s in enumerate(steps) if s[0] == EXIT_COUNT)
    steps[at] = (EXIT_COUNT, sum(s[0] == EXIT for s in steps))
    return ssd.write(steps)


def events_number(number: int) -> int:
    """The number of a new map's events: over those of the game's maps (up to 3360), under 10000."""
    region, n = divmod(number - 1100, 3600)
    if region > 49 or n % 700 > 59:
        raise MapError("a new map is in a region from 00 to 49, with a number from 00 to 59")
    return 4000 + 120 * (region % 50) + (60 if n >= 700 else 0) + n % 100 % 60


def arrival_script(name: str, title: str, music: tuple[str, int] | None, tilt: float, scale: float,
                   spot: tuple[int, int]) -> tuple[bytes, bytes]:
    """What the game does when one comes in: the music, the picture and the name on the top screen, the camera."""
    steps: list[tuple] = [(0x3001, 1, 0x2000), (0x6001, 0, 0)]

    def unless(flag: int, *then: tuple) -> None:
        """Not when the scene that brings the player here takes care of it."""
        at = len(steps) + 1
        steps.extend([(0x6008, ssd.Result(at + 1)), (0x7002, ssd.Result(at + 2)), (0x700F, ssd.Variable(65592), flag)])
        block = len(steps) + 1
        steps.extend([(0x6001, 1, block + len(then) + 1), *then, (0x6002, 1, block)])

    if music:
        unless(128, (0x3011, 0, music[0], music[1], 1))
    unless(64, (0x4037, 1, name + "_mn", ie2_data.own_letters(title), *spot, scale, scale, 0), (0x40BB, 0), (0x3004, 2))
    steps += [(0x4064, 0), (0x4065, 0), (0x407D, 0), (0x40BC, 0), (0x40BF, 0), (0x4094, tilt)]
    steps += [(0x3063, 2, tilt, ssd.Result(len(steps) + 2), 0.0, 0, 0.0), (0x407B,), (0x40BB, 0)]
    if music:
        unless(128, (0x3012, 0, 0, 0, 1))
    unless(256, (0x3004, 0))
    steps.append((0x6002, 0, 2))
    steps[1] = (0x6001, 0, len(steps))
    return ssd.write_event(steps)


def music_of(script: bytes, texts: bytes) -> tuple[str, int] | None:
    """The music a map of the game starts, with its volume."""
    names, at = {}, 4
    while at + 8 <= len(texts):
        i, j, size, _ = struct.unpack_from("<4H", texts, at)
        names[i, j] = texts[at + 8:at + size].split(b"\0")[0].decode("latin1")
        at += max(8, size)
    for i, op, a in ie_world.records(script):
        if op == 0x3011 and len(a) == 4 and (i, 2) in names:
            return names[i, 2], a[2][1]
    return None


# --- the picture of the top screen ----------------------------------------------------------------


def top_screen(rows: list[list[tuple[int, int, int]]]) -> bytes:
    """A map2d entry from 256x256 pixels: 16 colours, tiles of 8x8."""
    flat = [p for row in rows for p in row]
    colours = sorted({tuple(v >> 3 << 3 for v in p) for p in flat})
    if len(colours) > 16:
        colours = sorted(set(nitro3d.few_colours(flat, 16)))
    near: dict[tuple, int] = {}

    def index(p) -> int:
        if p not in near:
            near[p] = min(range(len(colours)), key=lambda i: sum((a - b) ** 2 for a, b in zip(colours[i], p)))
        return near[p]

    tiles: dict[bytes, int] = {}
    cells = []
    for y in range(32):
        for x in range(32):
            tile = bytearray()
            for row in rows[8 * y:8 * y + 8]:
                line = [index(p) for p in row[8 * x:8 * x + 8]]
                tile += bytes(a | b << 4 for a, b in zip(line[::2], line[1::2]))
            cells.append(tiles.setdefault(bytes(tile), len(tiles)))
    palette = struct.pack("<16H", *(c[0] >> 3 | c[1] >> 3 << 5 | c[2] >> 3 << 10 for c in colours + [(0, 0, 0)] * (16 - len(colours))))
    body = b"".join(tiles)
    head = struct.pack("<8I", 3, 32, 32, 64, 2048, 2112, len(body), 2080 + len(body))
    return head + palette + struct.pack("<1024H", *cells) + body


def drawn_from_above(drawn: list, pictures: dict[str, nsbmd.Picture]) -> tuple[list[list[tuple[int, int, int]]], float, tuple[int, int]]:
    """The map seen from the top, north up, to fill the screen; how many pixels a step takes, and where the middle is."""
    width = height = MAP_SIDE
    xs = [c[0][0] for _, t in drawn for c in t]
    zs = [c[0][2] for _, t in drawn for c in t]
    scale = min((width - 16) / max(1e-3, max(xs) - min(xs)), (192 - 40) / max(1e-3, max(zs) - min(zs)))
    mid_x, mid_z = (min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2
    rows = [[(24, 32, 48)] * width for _ in range(height)]
    depth = [[-1e9] * width for _ in range(height)]
    for material, t in drawn:
        pic = pictures[material]
        p = [((c[0][0] - mid_x) * scale + width / 2, (c[0][2] - mid_z) * scale + height / 2, c[0][1]) for c in t]
        area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1])
        if abs(area) < 1e-6:
            continue
        colours = [c[2] or shade(t) for c in t]
        for y in range(max(0, math.floor(min(q[1] for q in p))), min(height, math.ceil(max(q[1] for q in p)) + 1)):
            for x in range(max(0, math.floor(min(q[0] for q in p))), min(width, math.ceil(max(q[0] for q in p)) + 1)):
                b = ((x - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (y - p[0][1])) / area
                c = ((p[1][0] - p[0][0]) * (y - p[0][1]) - (x - p[0][0]) * (p[1][1] - p[0][1])) / area
                share = (1 - b - c, b, c)
                if min(share) < -1e-6:
                    continue
                up = sum(s * q[2] for s, q in zip(share, p))
                if up <= depth[y][x]:
                    continue
                u, v = (sum(s * q[1][k] for s, q in zip(share, t)) for k in (0, 1))
                px = pic.pixels[int(v % 1 * pic.height) % pic.height * pic.width + int(u % 1 * pic.width) % pic.width]
                if px[3] < 128:
                    continue
                depth[y][x] = up
                rows[y][x] = tuple(round(px[k] * sum(s * c[k] for s, c in zip(share, colours)) / 255) for k in range(3))
    return rows, scale, (round(width / 2 - mid_x * scale), round(height / 2 - mid_z * scale))


# --- the commands ---------------------------------------------------------------------------------


class Source:
    def __init__(self, image: Path):
        self.image = Game(image)
        self.game = self.image.game
        if not self.game.startswith("ie2"):
            raise MapError("the maps of Inazuma Eleven 2 only (the European cartridges)")

    def pack(self, path: str) -> dict[int, bytes]:
        return dict(read_pack(self.image.retail(path + ".pkh"), self.image.retail(path + ".pkb")))


def make(source: Source, folder: Path, mod: Path | None = None) -> tuple[dict, dict[str, bytes], dict]:
    """The data.json of the map, the files it names, and what is said about it; `mod`: the mod it joins."""
    try:
        about = json.loads((folder / "map.json").read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as e:
        raise MapError(f"map.json: {e}") from None
    name = about.get("map", "")
    number, places = number_of(name), source.pack(PLACES)
    if number in places:
        raise MapError(f"{name} is a map of the game: take a number of its region that is free")
    objects, found = read_obj(folder / about.get("model", "map.obj"))
    drawn, walls, floor = split(objects)
    if not drawn:
        raise MapError("nothing to draw: every object is called wall... or floor...")
    materials = sorted({m for m, _ in drawn})
    if missing := [m for m in materials if m not in found]:
        raise MapError(f"no picture for the material {missing[0] or 'of some faces'!r}: give it an image texture")
    # The names of the textures are short, and the map's own.
    pictures = {m: picture(f"{name}t{i:02d}", found[m]) for i, m in enumerate(materials, 1)}
    parts = [nsbmd.Part(pictures[m].name) for m in materials]
    for material, t in drawn:
        dark = shade(t)
        parts[materials.index(material)].triangles.append(tuple((at, uv, rgb or dark) for at, uv, rgb in t))
    ways = [(way, way.get("to", "")) for way in about.get("exits", [])]
    for _, to in ways:
        if number_of(to) not in places and to != name and to not in about.get("others", []):
            raise MapError(f"the way out to {to}: the game has no such map (say it in \"others\" if it is in another mod)")
    sky = about.get("sky", [15, 15, 15])
    index = source.image.retail(INDEX)
    rows = {index[12 * i:12 * i + 8].rstrip(b"\0").decode("latin1"): i for i in range(len(index) // 12)}
    seen, scale, spot = drawn_from_above(drawn, pictures)
    title, events = about.get("title") or name, events_number(number)
    if (own := ie2_data.own_letters(title)) is None or len(own) > 31:
        raise MapError("map.json: \"title\" has 31 letters at most, of those of the game")
    # What is not said is as in the map one comes from.
    near = next((way.get("from", "") for way in about.get("entrances", [])), "")
    event_scripts = source.pack(EVENTS)
    try:
        there = ARRIVAL + struct.unpack_from("<H", index, 12 * rows[near] + 8)[0]
        music = music_of(unpacked(event_scripts[there]), unpacked(source.pack(EVENT_TEXTS)[there]))
    except KeyError:
        music = None
    if about.get("music"):
        music = about["music"], 802
    code, texts = arrival_script(name, title, music, float(about.get("camera", -38)), scale, spot)
    made = {
        EVENTS: {ARRIVAL + events: code}, EVENT_TEXTS: {ARRIVAL + events: texts},
        TEXTURES: {number: nsbmd.write_textures(list(pictures.values()))},
        MODELS: {(36 * number + 22) * 100 + 1: nsbmd.write_model(name + "m01", parts, list(pictures.values()))},
        COLLISIONS: {36 * number + 10: nsbmd.write_collisions(walls, floor)},
        PLACES: {number: places_script(name, ways, tuple(sky))},
        SCENERY: {number: scenery_script(name)},
        TOP_SCREEN: {number: top_screen(seen)},
    }
    files, packs = {}, {}
    labels = {TEXTURES: "textures", MODELS: "model", COLLISIONS: "collisions", PLACES: "places", SCENERY: "scenery",
              TOP_SCREEN: "top-screen", EVENTS: "arrival", EVENT_TEXTS: "arrival-texts"}
    for pack, entries in made.items():
        for key, content in entries.items():
            file = f"data/{name}-{labels[pack]}.bin"
            files[file] = content
            packs.setdefault(pack.replace("/fr/", "/@/"), {})[str(key)] = {"file": file}
    data = json.loads((mod / "data.json").read_text(encoding="utf-8")) if mod and (mod / "data.json").exists() else {}
    comings: dict[str, list] = {}
    for way in about.get("entrances", []):
        comings.setdefault(way.get("from", ""), []).append((way, name))
    # The maps of a mod may open their ways in from the same map of the game: one patch, with all of them.
    opened = {f.stem.removeprefix("from-"): f for f in sorted((mod / "data").glob("from-*.bps"))} if mod else {}
    for origin in sorted(comings.keys() | opened.keys()):
        key = number_of(origin)
        if key not in places:
            raise MapError(f"the way in from {origin}: the game has no such map")
        before = unpacked(places[key])
        after = without_exits(bps.apply(opened[origin].read_bytes(), before), name) if origin in opened else before
        after = with_exits(after, comings.get(origin, []))
        if after != before:
            file = f"data/from-{origin}.bps"
            files[file] = bps.encode(before, after)
            packs[PLACES.replace("/fr/", "/@/")][str(key)] = {"copy": key, "patch": file}
    # Its row of the table of maps: the one it had in this mod, or one no other map of the mod has.
    label, table = name.encode().ljust(8, b"\0").hex(" "), INDEX
    taken = {r: v.get("set", {}).get("0x00:hex") for r, v in data.get("tables", {}).get(table, {}).get("rows", {}).items()}
    row = next(r for i in range(319) if taken.get(r := str(193 + (number + i) % 319)) in (None, label))
    beside = rows[near] if near in rows else 1
    tables = {INDEX: {"size": 12, "rows": {row: {"set": {
        "0x00:hex": label, "0x08:u16": events,
        "0x0A:u16": struct.unpack_from("<H", index, 12 * beside + 10)[0]}}}}}
    about["count"] = sum(len(p.triangles) for p in parts), len(floor), len(walls)
    return {"format": 2, "tables": tables, "packs": packs}, files, about


def floor_box(collisions: bytes) -> tuple[list[float], list[float]]:
    """From where to where one walks, x and z, in a map of the game."""
    count, scale = struct.unpack_from("<I12xI", collisions, 12)
    at, box = 0x20, None
    for _ in range(count):
        *corners, kind, _, _, _, _, faces, _, triangles = struct.unpack_from("<6i8I", collisions, at)
        if kind == nsbmd.FLOOR:
            box = [v * scale / 4096 for v in corners]
        at = (at + triangles + 16 * faces + 15) & ~15
    if box is None:
        raise MapError("this map has no floor")
    return [box[0], box[3]], [box[2], box[5]]


def _place_of(source: Source, name: str) -> tuple[int, bytes, tuple[list[float], list[float]]]:
    number, places = number_of(name), source.pack(PLACES)
    if number not in places:
        raise MapError(f"the game has no map {name}")
    return number, unpacked(places[number]), floor_box(unpacked(source.pack(COLLISIONS)[36 * number + 10]))


def cmd_show(args) -> int:
    _, script, (x, z) = _place_of(Source(args.game), args.map)
    print(f"{args.map}: one walks from x {x[0]:.1f} to {x[1]:.1f}, z {z[0]:.1f} to {z[1]:.1f}")
    for e in ie_world.read_map(script)[1]["exits"]:
        print(f"  {'door' if e.get('door') else 'way out'} to {e['to']}: at {e['at']}, size {e['size']}, one arrives at {e['arrive']}")
    return 0


def cmd_new(args) -> int:
    source = Source(args.game)
    number, _, (x, z) = _place_of(source, args.origin)
    name = args.name
    if not name:
        places = source.pack(PLACES)
        name = next(n for i in range(1, 60) if number_of(n := f"{args.origin[:5]}{i:02d}") not in places)
    number_of(name)
    if (args.folder / "map.json").exists():
        raise MapError(f"{args.folder} already has a map.json")
    args.folder.mkdir(parents=True, exist_ok=True)
    for path in sorted(EXAMPLE.iterdir()):
        if path.suffix != ".json":
            (args.folder / path.name).write_bytes(path.read_bytes())
    about = json.loads((EXAMPLE / "map.json").read_text(encoding="utf-8"))
    about |= {"map": name, "title": name, "description": ""}
    middle = [round((x[0] + x[1]) / 2, 1), 0, round((z[0] + z[1]) / 2, 1)]
    about["exits"][0] |= {"to": args.origin, "arrive": middle}
    about["entrances"][0] |= {"from": args.origin, "at": [round(x[1] - 1, 1), 0, middle[2]]}
    (args.folder / "map.json").write_text(json.dumps(about, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"{args.folder}: {name}, a small pitch to change. Say in map.json where one comes in from {args.origin} "
          f"(python3 tools/map.py show GAME {args.origin}), then build it")
    return 0


def cmd_build(args) -> int:
    source = Source(args.game)
    mod: Path = args.mod
    data, files, about = make(source, args.folder, mod)
    (mod / "data").mkdir(parents=True, exist_ok=True)
    title = about.get("title") or about["map"]
    if not (mod / "mod.ini").exists():
        modtool._write_ini(mod, title, args.author, about.get("description", "").replace("\n", " "), mod_games(source.game))
    for old in (mod / "data").glob("from-*.bps"):
        modtool.merge_data(mod, {}, {}, f"data/{old.name}")  # made again above, with this map's
    modtool.merge_data(mod, data, files, f"data/{about['map']}-")  # a mod can hold several maps, and techniques
    faces, floor, walls = about["count"]
    print(f"{title!r} ({about['map']}) is in {mod}: {faces} triangles drawn, {floor} of floor, {walls} of walls, "
          f"{sum(map(len, files.values()))} bytes")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("show", help="a map of the game: its size and its ways out")
    p.add_argument("game", type=Path)
    p.add_argument("map")
    p.set_defaults(run=cmd_show)
    p = sub.add_parser("new", help="a small map to start from")
    p.add_argument("game", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--from", dest="origin", required=True, help="the map of the game one comes from")
    p.add_argument("--name", help="its number in the game (the first free one of the region)")
    p.set_defaults(run=cmd_new)
    p = sub.add_parser("build", help="the mod of a folder")
    p.add_argument("game", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("mod", type=Path)
    p.add_argument("--author", default="")
    p.set_defaults(run=cmd_build)
    args = ap.parse_args(argv)
    try:
        return args.run(args)
    except (MapError, nitro3d.Nitro3dError) as e:
        sys.exit(f"error: {e}")


if __name__ == "__main__":
    sys.exit(main())
