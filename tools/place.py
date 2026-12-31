#!/usr/bin/env python3
"""Changes a place of Inazuma Eleven 1 or 2: takes a building away, puts another there, opens a shop with its seller.

  python3 tools/place.py plan GAME mr02b05 plan.png            # the place from above, squared, to read x and z
  python3 tools/place.py build GAME FOLDER MOD                 # the mod

GAME is the cartridge (.nds) or its .pak. FOLDER has a place.json and the models it names, drawn like a map's
(docs/modding/MAPS.md); docs/modding/PLACES.md says what goes in place.json. The mod holds what you made and patches:
nothing of the game.
"""
import argparse
import json
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import event_script  # noqa: E402
import ie_world  # noqa: E402
import map as maptool  # noqa: E402
import mod as modtool  # noqa: E402
from ie2_text import encode, unpacked  # noqa: E402
from map import COLLISIONS, EVENT_TEXTS, EVENTS, MODELS, PLACES, SCENERY, TEXTURES, TOP_SCREEN, MapError  # noqa: E402
from ntr import bps, cut3d, lz10, nitro3d, nsbmd, ssd  # noqa: E402
from ntr.games import mod_games  # noqa: E402
from ntr.png import write_png_rgba  # noqa: E402

SHOPS = "data_iz/logic/fr/shop.dat"
SHOP_NAMES = {"ie1": "data_iz/logic/fr/ShopName.dat", "ie2": "data_iz/logic/fr/shopname.dat"}
# What IE2 keeps in packs, IE1 has in a file for each map.
FILES = {PLACES: "data_iz/script/fr/{}.mbld", SCENERY: "data_iz/script/fr/{}.mdjd", COLLISIONS: "data_iz/model/obj/fr/{}a.bcd",
         TOP_SCREEN: "data_iz/map2d/{}_mn.pac_"}
IE1_EVENTS = "data_iz/script/eve"
IE1_ARRIVALS = range(83000000, 84000000)  # the scripts played when one comes to a map, IE1's
SHOP_SIZE, SHOP_ITEMS = 64, 32
FREE_SHOPS = {"ie1": 15, "ie2": 36}  # the first of the rows left empty at the end of the table
WALL_LOW, WALL_HIGH = -2.0, 3.0  # as the walls of the game's streets
MODEL_COUNT, MODEL, PUT_COUNT, PUT = 0x4014, 0x4016, 0x4017, 0x4019


class Source(maptool.Source):
    """The game's files of a map, whichever of the two games it is."""

    def __init__(self, image: Path):
        self.image = maptool.Game(image)
        self.game = "ie1" if self.image.game == "ie1" else "ie2"
        if not self.image.game.startswith(("ie1", "ie2")) or self.image.lang == "ja":
            raise MapError("the European cartridges of Inazuma Eleven 1 and 2 only")
        self.events = IE1_EVENTS if self.game == "ie1" else EVENTS

    def path(self, kind: str, name: str) -> str | None:
        """The file of a map in IE1, None when it has none."""
        path = self.image.local(FILES[kind].format(name))
        for p in (path, path.replace("map2d/", f"map2d/{self.image.lang}/")):
            if modtool.original(self.image.rom, "files/" + p) is not None:
                return p
        return None

    def of_map(self, kind: str, name: str) -> bytes | None:
        """One of FILES, not compressed."""
        if self.game == "ie1":
            path = self.path(kind, name)
            raw = path and self.image.retail(path)
        else:
            number = maptool.number_of(name)
            raw = self.pack(kind).get(36 * number + 10 if kind == COLLISIONS else number)
        return plain(raw) if raw else None


def plain(raw: bytes) -> bytes:
    return raw if raw[:4] in (b"SSD\0", b"BCD\0") else unpacked(raw)


def area(about: dict) -> cut3d.Area:
    corners = about.get("area")
    if not isinstance(corners, list) or not all(isinstance(c, list) and len(c) == 2 for c in corners):
        raise MapError("\"area\" is the corners of a piece of ground: [[x, z], [x, z], [x, z]...]")
    return cut3d.Area(tuple((float(x), float(z)) for x, z in corners), float(about.get("above", 0.05)), float(about.get("below", 1e6)))


def turned(at, about: dict) -> tuple[float, float, float]:
    """A corner of a model where the place wants it: `turn` in degrees, then `at`."""
    a = math.radians(about.get("turn", 0))
    x, y, z = at
    dx, dy, dz = about.get("at", [0, 0, 0])
    return x * math.cos(a) + z * math.sin(a) + dx, y + dy, z * math.cos(a) - x * math.sin(a) + dz


def wall_faces(line: list) -> list[tuple]:
    """A wall along a line of (x, z): the player is on its left as one goes along it."""
    out = []
    for (ax, az), (bx, bz) in zip(line, line[1:]):
        low_a, low_b, high_a, high_b = (ax, WALL_LOW, az), (bx, WALL_LOW, bz), (ax, WALL_HIGH, az), (bx, WALL_HIGH, bz)
        out += [(low_a, high_b, low_b), (low_a, high_a, high_b)]
    return out


def free_letters(taken: set[str], stem: str):
    return (n for i in range(1, 100) if (n := f"{stem}{i:02d}") not in taken)


def add_models(source: Source, folder: Path, about: dict, number: int, btx: bytes) -> tuple[dict, bytes, bytes, list]:
    """The new models: their files by key, the textures and the scenery of the map with them, their walls."""
    name = about["map"]
    all_models, models, walls, pictures = source.pack(MODELS), {}, [], []
    steps = maptool.commands(scenery := source.of_map(SCENERY, name))
    if ssd.write(steps) != scenery:
        raise MapError(f"{name}: its list of models is not written as expected")
    names = free_letters({t.name for t in nitro3d.textures(btx)}, name + "n")
    keys = (k for i in range(1, 100) if (k := (36 * number + 22) * 100 + i) not in all_models)
    for new in about.get("add", []):
        objects, found = maptool.read_obj(folder / new.get("model", ""))
        if any(o.lower().startswith("floor") for o in objects):
            raise MapError(f"{new.get('model')}: an object called floor... is not done yet, the place keeps its own ground")
        drawn = [(m, t) for o, faces in objects.items() if not o.lower().startswith(("wall", "floor")) for m, t in faces]
        walls += [tuple(turned(c[0], new) for c in t) for o, faces in objects.items() if o.lower().startswith("wall") for _, t in faces]
        if not drawn:
            raise MapError(f"{new.get('model')}: nothing to draw")
        parts, mine = {}, []
        for material, t in drawn:
            if material not in parts:
                if material not in found:
                    raise MapError(f"{new.get('model')}: no picture for the material {material or 'of some faces'!r}")
                mine.append(maptool.picture(next(names), found[material]))
                parts[material] = nsbmd.Part(mine[-1].name)
            dark = maptool.shade(t)
            parts[material].triangles.append(tuple((turned(at, new), uv, rgb or dark) for at, uv, rgb in t))
        key = next(keys)
        imd = f"{name}m{key % 100:02d}"
        models[key] = nsbmd.write_model(imd, list(parts.values()), mine)
        pictures += mine
        # One more in the list of models, and one more put on the ground, like the map's own.
        i, j = (next(n for n, s in enumerate(steps) if s[0] == op) for op in (MODEL_COUNT, PUT_COUNT))
        count = steps[i][1]
        if steps[j][1] != count:
            raise MapError(f"{name} puts some of its models several times: not done yet")
        steps[i], steps[j] = (MODEL_COUNT, count + 1), (PUT_COUNT, count + 1)
        steps.insert(j + 1 + count, (PUT, count, count, 0.0, 0.0, 0.0, -1, "", 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 63))
        steps.insert(i + 1 + count, (MODEL, count, imd + ".imd", 0, 0))
    return models, cut3d.with_textures(btx, pictures) if pictures else btx, ssd.write(steps), walls


def top_screen_spot(source: Source, name: str) -> tuple[int, int, float, float] | None:
    """Where the picture of the top screen has the middle of the place, and how many pixels a step takes there."""
    if source.game == "ie1":
        texts, scripts = source.pack(EVENT_TEXTS), source.pack(source.events)
        wanted = name.encode() + b"_mn\0"
        return next((s for k, t in texts.items() if k in IE1_ARRIVALS and t and wanted in unpacked(t) and scripts.get(k)
                     and (s := spot_in(scripts[k]))), None)
    index = source.image.retail(maptool.INDEX)
    row = next((i for i in range(0, len(index) - 11, 12) if index[i:i + 8].rstrip(b"\0") == name.encode()), None)
    if row is None:
        return None
    arrival = source.pack(EVENTS).get(maptool.ARRIVAL + struct.unpack_from("<H", index, row + 8)[0])
    return spot_in(arrival) if arrival else None


def spot_in(script: bytes) -> tuple[int, int, float, float] | None:
    for _, op, a in ie_world.records(plain(script)):
        if op == 0x4037 and len(a) >= 7 and [t for t, _ in a[3:7]] == [1, 1, 2, 2] and a[5][1] > 0 and a[6][1] > 0:
            return tuple(v for _, v in a[3:7])
    return None


def faces_from_above(model: cut3d.MapModel, btx: bytes) -> list[tuple[tuple, list]]:
    """(colour, three places) of the faces of a model: one colour for the whole face, the middle one of its texture."""
    middle = {}
    for t in nitro3d.textures(btx):
        try:
            seen = [p for p in nitro3d.texture_pixels(btx, t) if p[3] > 127]
        except nitro3d.Nitro3dError:
            continue
        if seen:
            middle[t.name] = tuple(sum(p[k] for p in seen) / len(seen) for k in range(3))
    return [(middle[texture], places) for texture, places in model.painted() if texture in middle]


def ground_from_above(all_models: dict, number: int, areas: list[cut3d.Area], btx: bytes) -> list[tuple[tuple, list]]:
    """What is left of the place once the areas are cleared."""
    out = []
    for key in sorted(k for k in all_models if k // 3600 == number) if areas else ():
        model = cut3d.MapModel(unpacked(all_models[key]))
        out += faces_from_above(cut3d.MapModel(model.without(areas)[0]), btx)
    return out


def inside(x: float, z: float, corners: list) -> bool:
    """In a piece of ground without any hollow."""
    side = [(b[0] - a[0]) * (z - a[1]) - (b[1] - a[1]) * (x - a[0]) for a, b in zip(corners, [*corners[1:], corners[0]])]
    return min(side) >= 0 or max(side) <= 0


def top_screen(picture: bytes, spot: tuple, clear: list, ground: list, new: list) -> bytes:
    """The picture of the top screen with the ground where `clear` says (corners in pixels), and the new models over
    it, outlined as the game's houses are. `ground` and `new`: (colour, three places). Its sixteen colours stay."""
    kind, wide, high, palette_at, _, tiles_at, size, _ = struct.unpack_from("<8I", picture)
    if kind != 3 or palette_at + 2 * wide * high != tiles_at or tiles_at + size != len(picture):
        raise MapError("the picture of the top screen is not made as expected: \"top_screen\": false leaves it as it is")
    cells_at, out = palette_at, bytearray(picture)
    colours = [tuple((c >> s & 31) * 8 for s in (0, 5, 10)) for c in struct.unpack_from("<16H", picture, 32)]

    def near(colour) -> int:
        return min(range(16), key=lambda i: sum((a - b) ** 2 for a, b in zip(colours[i], colour)))

    mid_x, mid_y, step_x, step_z = spot
    seen: dict[tuple[int, int], tuple[float, int]] = {}  # a pixel: how high, its colour

    def draw(faces: list, only: list | None) -> None:
        for colour, t in faces:
            p = [(mid_x + q[0] * step_x, mid_y + q[2] * step_z, q[1]) for q in t]
            whole = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1])
            if abs(whole) < 1e-3:
                continue
            index = near(colour)
            for y in range(max(0, math.floor(min(q[1] for q in p))), min(8 * high, math.ceil(max(q[1] for q in p)))):
                for x in range(max(0, math.floor(min(q[0] for q in p))), min(8 * wide, math.ceil(max(q[0] for q in p)))):
                    cx, cy = x + 0.5, y + 0.5
                    if only is not None and not any(inside(cx, cy, a) for a in only):
                        continue
                    b = ((cx - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (cy - p[0][1])) / whole
                    c = ((p[1][0] - p[0][0]) * (cy - p[0][1]) - (cx - p[0][0]) * (p[1][1] - p[0][1])) / whole
                    up = (1 - b - c) * p[0][2] + b * p[1][2] + c * p[2][2]
                    if min(b, c, 1 - b - c) >= -1e-6 and up >= seen.get((x, y), (-1e9, 0))[0]:
                        seen[x, y] = up, index

    draw(ground, clear)
    draw(new, None)
    # A line around what stands: where the next pixel is much lower.
    line = near((0, 0, 0))
    edge = [at for at, (up, _) in seen.items() if up > 0.5 and any(
        seen.get((at[0] + dx, at[1] + dy), (0, 0))[0] < up - 0.5 for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
    for at in edge:
        seen[at] = seen[at][0], line

    cells = list(struct.unpack_from(f"<{wide * high}H", picture, cells_at))
    changed: dict[int, dict] = {}
    for (x, y), (_, index) in seen.items():
        changed.setdefault(y // 8 * wide + x // 8, {})[x % 8, y % 8] = index
    for cell, pixels in sorted(changed.items()):
        value = cells[cell]
        tile, across, down = value & 1023, 7 * (value >> 10 & 1), 7 * (value >> 11 & 1)
        old = out[tiles_at + 32 * tile:tiles_at + 32 * tile + 32]
        points = [old[4 * (y ^ down) + (x ^ across) // 2] >> 4 * ((x ^ across) & 1) & 15 for y in range(8) for x in range(8)]
        for (x, y), index in pixels.items():
            points[8 * y + x] = index
        made = bytes(a | b << 4 for a, b in zip(points[::2], points[1::2]))
        # Its own tile when nothing else shows it, one more otherwise.
        if sum(v & 1023 == tile for v in cells) > 1:
            tile = (len(out) - tiles_at) // 32
            if tile > 1023:
                raise MapError("the picture of the top screen has no room left")
            out += bytes(32)
        out[tiles_at + 32 * tile:tiles_at + 32 * tile + 32] = made
        cells[cell] = value & 0xF000 | tile
    struct.pack_into(f"<{wide * high}H", out, cells_at, *cells)
    size = len(out) - tiles_at
    struct.pack_into("<2I", out, 24, size, tiles_at - 32 + size)
    return bytes(out)


def shop_changes(source: Source, shops: list[dict]) -> tuple[dict, bytes | None]:
    """The rows of the shops' table, and the patch of their names."""
    if not shops:
        return {}, None
    table, before = source.image.retail(SHOPS), source.image.retail(SHOP_NAMES[source.game])
    names, rows = before.split(b"\r\n"), {}
    for shop in shops:
        n, items = shop.get("number", 0), shop.get("items", [])
        if not 0 < n < len(table) // SHOP_SIZE or any(table[SHOP_SIZE * n:SHOP_SIZE * (n + 1)]):
            raise MapError(f"shop {n}: take a number the game leaves free ({FREE_SHOPS[source.game]} to 63)")
        if not 0 < len(items) <= SHOP_ITEMS or not all(isinstance(i, int) and 0 < i < 0x10000 for i in items):
            raise MapError(f"shop {n}: \"items\" is 1 to {SHOP_ITEMS} numbers of items")
        rows[str(n)] = {"set": {f"0x{2 * i:02x}:u16": v for i, v in enumerate(items)}}
        title = shop.get("name", "")
        names[n] = encode(title)
        if not title or len(names[n]) > 31:
            raise MapError(f"shop {n}: a name of 31 letters at most")
    return {SHOPS.replace("/fr/", "/@/"): {"size": SHOP_SIZE, "rows": rows}}, bps.encode(before, b"\r\n".join(names))


def make(source: Source, folder: Path) -> tuple[dict, dict[str, bytes], dict]:
    """The data.json of a changed place, the files it names, and what is said about it."""
    try:
        about = json.loads((folder / "place.json").read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as e:
        raise MapError(f"place.json: {e}") from None
    name = about.get("map", "")
    number = maptool.number_of(name)
    if not source.of_map(PLACES, name):
        raise MapError(f"the game has no map {name}")
    areas = [area(a) for a in about.get("remove", [])]
    files, packs, whole, said = {}, {}, {}, {"removed": 0, "models": 0, "walls": 0, "characters": 0}

    def patch(pack: str, key: int, before: bytes, after: bytes, label: str) -> None:
        if after != before:
            files[f"data/{name}-{label}.bps"] = bps.encode(before, after)
            packs.setdefault(pack.replace("/fr/", "/@/"), {})[str(key)] = {"copy": key, "patch": f"data/{name}-{label}.bps"}

    def patch_of_map(kind: str, key: int, before: bytes, after: bytes, label: str) -> None:
        if source.game == "ie2":
            patch(kind, key, before, after, label)
        elif after != before:
            path = source.path(kind, name)
            raw = source.image.retail(path)
            whole[path] = bps.encode(raw, after if raw == before else lz10.compress(after))

    all_models = source.pack(MODELS)
    for key in sorted(k for k in all_models if k // 3600 == number) if areas else ():
        after, count = cut3d.MapModel(before := unpacked(all_models[key])).without(areas)
        said["removed"] += count
        patch(MODELS, key, before, after, f"model{key % 100:02d}")

    if number not in source.pack(TEXTURES):
        raise MapError(f"{name} has no textures of its own: not done yet")
    btx = unpacked(source.pack(TEXTURES)[number])
    ground = ground_from_above(all_models, number, areas, btx)
    models, textures, scenery, walls = add_models(source, folder, about, number, btx)
    for key, model in models.items():
        files[f"data/{name}-new{key % 100:02d}.bin"] = model
        packs.setdefault(MODELS.replace("/fr/", "/@/"), {})[str(key)] = {"file": f"data/{name}-new{key % 100:02d}.bin"}
    said["models"] = len(models)
    patch(TEXTURES, number, btx, textures, "textures")
    patch_of_map(SCENERY, number, source.of_map(SCENERY, name), scenery, "scenery")

    picture, spot = source.of_map(TOP_SCREEN, name), top_screen_spot(source, name)
    if picture and spot and (areas or models) and about.get("top_screen") is not False:
        # The game's pictures are drawn by hand, a little beside the place: what to clear may be told in their pixels.
        clear = about.get("top_screen", [[(spot[0] + x * spot[2], spot[1] + z * spot[3]) for x, z in a.corners] for a in areas])
        new = [f for model in models.values() for f in faces_from_above(cut3d.MapModel(model), textures)]
        patch_of_map(TOP_SCREEN, number, picture, top_screen(picture, spot, clear, ground, new), "top-screen")
        said["top_screen"] = True

    for line in about.get("walls", []):
        walls += wall_faces(line)
    if areas or walls:
        key = 36 * number + 10
        before, meshes = source.of_map(COLLISIONS, name), {nsbmd.WALL: [], nsbmd.FLOOR: []}
        for kind, triangles in cut3d.read_collisions(before):
            if kind not in meshes:
                raise MapError(f"{name}: a kind of collision not known ({kind})")
            meshes[kind] += triangles
        # A wall has no thickness: only what stands inside an area goes, the ground stays.
        kept = []
        for t in meshes[nsbmd.WALL]:
            parts = cut3d.without(list(t), areas)
            kept += [tuple(p) for p in parts]
        patch_of_map(COLLISIONS, key, before, nsbmd.write_collisions(kept + walls, meshes[nsbmd.FLOOR]), "collisions")
        said["walls"] = len(walls)

    tables, shop_names = shop_changes(source, about.get("shops", []))
    if characters := about.get("characters", []):
        for c in characters:
            c.setdefault("map", name)
        eve, evet = source.pack(source.events), source.pack(EVENT_TEXTS)
        for key, (code, text) in event_script.with_characters(source.image.lang, source.game, eve, evet, characters).items():
            patch(source.events, key, plain(eve[key]), code, f"events{key}")
            patch(EVENT_TEXTS, key, unpacked(evet[key]), text, f"texts{key}")
        said["characters"] = len(characters)
    if shop_names:
        whole[source.image.local(SHOP_NAMES[source.game])] = shop_names
    about["said"], about["whole"] = said, whole
    return {"format": 2, "tables": tables, "packs": packs}, files, about


def start_again(mod: Path, name: str, names: str) -> None:
    """Before a place is made again in its mod: what it had said of the shops goes. Two places would write over each
    other's sellers and shop names."""
    path = mod / "data.json"
    if not path.exists():
        return
    alone = {p.name[:7]: p for kind in (SCENERY, PLACES) for p in (mod / "files").rglob("*" + Path(FILES[kind]).suffix + modtool.PATCH)}
    data = json.loads(path.read_text(encoding="utf-8"))
    used = {e.get("patch", "") for pack in data.get("packs", {}).values() for e in pack.values() if isinstance(e, dict)}
    others = {Path(f).name.split("-")[0] for f in used if Path(f).name.endswith("-scenery.bps") or "-events" in f} | set(alone)
    others -= {name}
    if others:
        raise MapError(f"{mod} already changes {', '.join(sorted(others))}: one place in a mod, make another one")
    for old in (mod / "files").rglob(name + "*" + modtool.PATCH):
        old.unlink()
    if not any(Path(f).name.startswith(name + "-") for f in used):
        return
    for table in [t for t in data.get("tables", {}) if t.endswith("/shop.dat")]:
        del data["tables"][table]
    path.write_text(json.dumps(data, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    (mod / "files" / (names + ".bps")).unlink(missing_ok=True)


def cmd_build(args) -> int:
    source = Source(args.game)
    mod: Path = args.mod
    data, files, about = make(source, args.folder)
    start_again(mod, about["map"], source.image.local(SHOP_NAMES[source.game]))
    (mod / "data").mkdir(parents=True, exist_ok=True)
    title = about.get("title") or about["map"]
    if not (mod / "mod.ini").exists():
        modtool._write_ini(mod, title, args.author, about.get("description", "").replace("\n", " "), mod_games(source.image.game))
    modtool.merge_data(mod, data, files, f"data/{about['map']}-")
    for path, change in about["whole"].items():
        to = mod / "files" / (path + modtool.PATCH)
        to.parent.mkdir(parents=True, exist_ok=True)
        to.write_bytes(change)
    s = about["said"]
    print(f"{title!r} ({about['map']}) is in {mod}: {s['removed']} triangles away or cut, {s['models']} models, {s['walls']} faces of "
          f"walls and {s['characters']} characters more, {sum(map(len, [*files.values(), *about['whole'].values()]))} bytes")
    return 0


def cmd_plan(args) -> int:
    """The place seen from above: 10 pixels a step, a line every 5 steps, red at 0; the walls in pink."""
    source = Source(args.game)
    number = maptool.number_of(args.map)
    if not source.of_map(PLACES, args.map):
        raise MapError(f"the game has no map {args.map}")
    faces = [t for key, d in sorted(source.pack(MODELS).items()) if key // 3600 == number for _, t in cut3d.MapModel(unpacked(d)).triangles()]
    walls = [t for kind, ts in cut3d.read_collisions(source.of_map(COLLISIONS, args.map)) if kind == nsbmd.WALL for t in ts]
    step, reach = 10, 5 * math.ceil(min(60, max(max(abs(p[0]), abs(p[2])) for t in faces for p in t)) / 5)
    side = 2 * reach * step + 1
    rows = [[(28, 30, 36)] * side for _ in range(side)]
    height = [[-1e9] * side for _ in range(side)]
    top = max(p[1] for t in faces for p in t) or 1
    for t in faces:
        p = [((q[0] + reach) * step, (q[2] + reach) * step, q[1]) for q in t]
        size = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1])
        if abs(size) < 1e-6:
            continue
        for y in range(max(0, math.ceil(min(q[1] for q in p))), min(side - 1, math.floor(max(q[1] for q in p))) + 1):
            for x in range(max(0, math.ceil(min(q[0] for q in p))), min(side - 1, math.floor(max(q[0] for q in p))) + 1):
                b = ((x - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (y - p[0][1])) / size
                c = ((p[1][0] - p[0][0]) * (y - p[0][1]) - (x - p[0][0]) * (p[1][1] - p[0][1])) / size
                up = (1 - b - c) * p[0][2] + b * p[1][2] + c * p[2][2]
                if min(b, c, 1 - b - c) >= -1e-6 and up > height[y][x]:
                    height[y][x] = up
                    v = round(70 + 150 * max(0, min(1, up / top)))
                    rows[y][x] = (v, v, v)
    for i in range(0, side, 5 * step):
        colour = (220, 60, 60) if i == reach * step else (70, 110, 160)
        for j in range(side):
            rows[i][j] = rows[j][i] = colour
    for t in walls:
        for a, b in zip(t, (*t[1:], t[0])):
            n = max(1, round(step * max(abs(b[0] - a[0]), abs(b[2] - a[2]))))
            for i in range(n + 1):
                x, y = (round((a[k] + (b[k] - a[k]) * i / n + reach) * step) for k in (0, 2))
                if 0 <= x < side and 0 <= y < side:
                    rows[y][x] = (255, 80, 220)
    args.png.write_bytes(write_png_rgba(side, side, [b"".join(bytes((*p, 255)) for p in row) for row in rows]))
    print(f"{args.png}: {args.map}, x and z from -{reach} to {reach}, a line every 5, {step} pixels each; the north is up")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("plan", help="a picture of the place from above")
    p.add_argument("game", type=Path)
    p.add_argument("map")
    p.add_argument("png", type=Path)
    p.set_defaults(run=cmd_plan)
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
