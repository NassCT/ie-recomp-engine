"""Writes the 3D of a map from nothing: a Nitro model (NSBMD), its textures (NSBTX) and the collisions (BCD).

What is written follows the maps of Inazuma Eleven 2: one node, one material and one shape per texture, colours on the
vertices and no light. nitro3d.py reads and changes the files of the game; this one never needs them.
"""
import collections
import math
import struct
from dataclasses import dataclass, field

from ntr.nitro3d import Nitro3dError, few_colours

TEXTURE_SIZES = [8 << i for i in range(8)]
_NO_BIT = 127


@dataclass
class Picture:
    """A texture: its pixels as (r, g, b, a), from the top left."""
    name: str
    width: int
    height: int
    pixels: list[tuple[int, int, int, int]]


@dataclass
class Part:
    """The triangles drawn with one texture. A corner: (x, y, z), (u, v) from the top left (1 is a whole texture), (r, g, b)."""
    texture: str
    triangles: list[tuple] = field(default_factory=list)


# --- the dictionaries of names --------------------------------------------------------------------


def _bit(name: bytes, at: int) -> int:
    return name[at >> 3] >> (at & 7) & 1 if at >= 0 else 0


def _tree(names: list[bytes]) -> bytes:
    """The Patricia tree the console finds a name with: (bit looked at, left, right, entry) a node."""
    nodes = [[_NO_BIT, 0, 0, 0]]
    keys = [bytes(16)]

    def find(key: bytes) -> int:
        last, at = 0, nodes[0][1]
        while nodes[last][0] > nodes[at][0]:
            last, at = at, nodes[at][1 + _bit(key, nodes[at][0])]
        return at

    for entry, key in enumerate(names):
        other = keys[find(key)]
        if entry and other == key:
            raise Nitro3dError(f"two are named {key.rstrip(bytes(1)).decode()}")
        bit = next(b for b in range(_NO_BIT, -1, -1) if _bit(key, b) != _bit(other, b))
        last, at = 0, nodes[0][1]
        while nodes[last][0] > nodes[at][0] and nodes[at][0] > bit:
            last, at = at, nodes[at][1 + _bit(key, nodes[at][0])]
        new = len(nodes)
        nodes.append([bit, new if not _bit(key, bit) else at, new if _bit(key, bit) else at, entry])
        keys.append(key)
        nodes[last][1 if last == 0 else 1 + _bit(key, nodes[last][0])] = new
    # In the order they are met from the top, left first.
    order, stack, seen = [], [(0, _NO_BIT + 1)], set()
    while stack:
        at, above = stack.pop()
        if at in seen or nodes[at][0] >= above:
            continue
        seen.add(at)
        order.append(at)
        stack += [(nodes[at][1], nodes[at][0])] if at == 0 else [(nodes[at][2], nodes[at][0]), (nodes[at][1], nodes[at][0])]
    place = {at: i for i, at in enumerate(order)}
    return b"".join(struct.pack("<4B", nodes[at][0], place[nodes[at][1]], place[nodes[at][2]], nodes[at][3]) for at in order)


def dictionary(entries: list[tuple[str, bytes]]) -> bytes:
    """The names of a resource with the data of each (all of one size)."""
    if not 1 <= len(entries) <= 255:
        raise Nitro3dError(f"{len(entries)} names: the console takes 1 to 255")
    names = [n.encode("ascii") for n, _ in entries]
    if any(not n or len(n) > 16 for n in names):
        raise Nitro3dError("a name has 1 to 16 letters without accents: " + ", ".join(n for n, _ in entries))
    names = [n.ljust(16, b"\0") for n in names]
    unit = len(entries[0][1])
    tree = _tree(names)
    data = struct.pack("<HH", unit, 4 + unit * len(entries)) + b"".join(d for _, d in entries) + b"".join(names)
    return struct.pack("<BBHHH", 0, len(entries), 8 + len(tree) + len(data), 8, 8 + len(tree)) + tree + data


def dictionary_size(count: int, unit: int) -> int:
    return 8 + 4 * (count + 1) + 4 + (unit + 16) * count


# --- textures -------------------------------------------------------------------------------------


def _rgb555(c) -> int:
    return c[0] >> 3 | c[1] >> 3 << 5 | c[2] >> 3 << 10


def _nearest(colours: list[tuple], colour: tuple, first: int = 0) -> int:
    return min(range(first, len(colours)), key=lambda i: sum((a - b) ** 2 for a, b in zip(colours[i], colour)))


def write_textures(pictures: list[Picture]) -> bytes:
    """An NSBTX: each picture in 16 colours when that is enough, in 256 otherwise; below half seen, a pixel is a hole.
    A picture partly seen over more than an eighth of it, a shadow or a window, is in 32 colours and 8 degrees of that."""
    data, palettes, infos, looks = bytearray(), bytearray(), [], []
    for p in pictures:
        if p.width not in TEXTURE_SIZES or p.height not in TEXTURE_SIZES:
            raise Nitro3dError(f"{p.name}: {p.width}x{p.height}, a texture is 8, 16, 32, 64, 128, 256, 512 or 1024 wide and high")
        if 8 * sum(24 <= px[3] < 232 for px in p.pixels) > len(p.pixels):
            seen = [tuple(v >> 3 << 3 for v in px[:3]) for px in p.pixels if px[3] >= 24]
            colours = sorted(set(few_colours(seen, 32)))
            near = {c: _nearest(colours, c) for c in {tuple(v >> 3 << 3 for v in px[:3]) for px in p.pixels}}
            info = len(data) >> 3 | TEXTURE_SIZES.index(p.width) << 20 | TEXTURE_SIZES.index(p.height) << 23 | 1 << 26
            infos.append((p.name, struct.pack("<II", info, p.width | p.height << 11 | 1 << 31)))
            looks.append((p.name + "_pl", struct.pack("<HH", len(palettes) >> 3, 0)))
            data += bytes(near[tuple(v >> 3 << 3 for v in px[:3])] | (px[3] * 7 + 127) // 255 << 5 for px in p.pixels)
            palettes += struct.pack("<32H", *([_rgb555(c) for c in colours] + [0] * (32 - len(colours))))
            continue
        holes = any(px[3] < 128 for px in p.pixels)
        solid = [tuple(v >> 3 << 3 for v in px[:3]) for px in p.pixels if px[3] >= 128]
        distinct = sorted(set(solid)) or [(0, 0, 0)]
        room = 16 if len(distinct) + holes <= 16 else 256
        colours = distinct if len(distinct) + holes <= room else sorted(set(few_colours(solid, room - holes)))
        if holes:
            colours.insert(0, (0, 0, 0))
        near = {}
        for c in distinct:
            near[c] = _nearest(colours, c, int(holes))
        indices = [0 if px[3] < 128 else near[tuple(v >> 3 << 3 for v in px[:3])] for px in p.pixels]
        info = (len(data) >> 3 | TEXTURE_SIZES.index(p.width) << 20 | TEXTURE_SIZES.index(p.height) << 23
                | (3 if room == 16 else 4) << 26 | int(holes) << 29)
        infos.append((p.name, struct.pack("<II", info, p.width | p.height << 11 | 1 << 31)))
        looks.append((p.name + "_pl", struct.pack("<HH", len(palettes) >> 3, 0)))
        data += bytes(indices) if room == 256 else bytes(a | b << 4 for a, b in zip(indices[::2], indices[1::2]))
        palettes += struct.pack(f"<{room}H", *([_rgb555(c) for c in colours] + [0] * (room - len(colours))))
    if len(data) >> 3 > 0xFFFF:
        raise Nitro3dError("the textures are larger than 512 KiB")
    first = 0x3C
    names, looks_names = dictionary(infos), dictionary(looks)
    texels = first + len(names) + len(looks_names)
    end = texels + len(data)
    size = end + len(palettes)
    tex0 = struct.pack("<4sIIHHIIIHHIIIIHHII", b"TEX0", size, 0, len(data) >> 3, first, 0, texels, 0, 0, first, 0, end, end,
                       0, len(palettes) >> 3, 0, first + len(names), end)
    tex0 += names + looks_names + data + palettes
    return struct.pack("<4sHHIHHI", b"BTX0", 0xFEFF, 1, 0x14 + len(tex0), 0x10, 1, 0x14) + tex0


# --- the model ------------------------------------------------------------------------------------

_COLOR, _TEXCOORD, _VTX_16, _BEGIN, _END = 0x20, 0x22, 0x23, 0x40, 0x41


def _commands(steps: list[tuple[int, list[int]]]) -> bytes:
    steps = steps + [(0, [])] * (-len(steps) % 4)
    out = bytearray()
    for i in range(0, len(steps), 4):
        out += bytes(op for op, _ in steps[i:i + 4])
        for _, words in steps[i:i + 4]:
            out += struct.pack(f"<{len(words)}I", *words)
    return bytes(out)


def _quad(one: tuple, two: tuple) -> tuple | None:
    """The four corners of two triangles that are the halves (a, b, c) and (a, c, d) of a flat face without a hollow."""
    if one[0] != two[0] or one[2] != two[1]:
        return None
    corners = (*one, two[2])
    at = [c[0] for c in corners]
    turns = []
    for i in range(4):
        u, v = ([at[(i + j + 1) % 4][k] - at[(i + j) % 4][k] for k in range(3)] for j in (0, 1))
        turns.append((u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]))
    sizes = [math.hypot(*t) for t in turns]
    if min(sizes) < 1e-6:
        return None
    first = [v / sizes[0] for v in turns[0]]
    if any(sum(a * b for a, b in zip(first, t)) < 0.9999 * s for t, s in zip(turns, sizes)):
        return None
    return corners


def _faces(part: Part) -> tuple[list[tuple], list[tuple]]:
    """Its quads, then the triangles left: two halves drawn apart show a line of wrong pixels where they meet."""
    quads, alone, i = [], [], 0
    while i < len(part.triangles):
        quad = _quad(*part.triangles[i:i + 2]) if i + 1 < len(part.triangles) else None
        (quads if quad else alone).append(quad or part.triangles[i])
        i += 2 if quad else 1
    return quads, alone


def _shape(part: Part, picture: Picture, scale: float) -> bytes:
    quads, alone = _faces(part)
    return _commands([s for kind, faces in ((1, quads), (0, alone)) if faces for s in _run(kind, faces, part.texture, picture, scale)])


def _run(kind: int, faces: list[tuple], texture: str, picture: Picture, scale: float) -> list[tuple]:
    steps, last_colour, last_uv = [(_BEGIN, [kind])], None, None
    for corners in faces:
        # A texture coordinate goes up to 2047 pixels: a face is brought near 0 by whole textures.
        shift = [math.floor(min(c[1][k] for c in corners)) for k in (0, 1)]
        for at, uv, rgb in corners:
            st = [round((uv[k] - shift[k]) * (picture.width, picture.height)[k] * 16) for k in (0, 1)]
            if max(st) > 0x7FFF:
                raise Nitro3dError(f"{texture}: repeated too many times over one face; cut it in smaller ones")
            colour = _rgb555(rgb)
            if colour != last_colour:
                steps.append((_COLOR, [colour]))
            if st != last_uv:
                steps.append((_TEXCOORD, [st[0] | st[1] << 16]))
            last_colour, last_uv = colour, st
            x, y, z = (min(0x7FFF, max(-0x8000, round(v / scale * 4096))) & 0xFFFF for v in at)
            steps.append((_VTX_16, [x | y << 16, z]))
    steps.append((_END, []))
    return steps


def write_model(name: str, parts: list[Part], pictures: list[Picture]) -> bytes:
    """An NSBMD without its textures: they are found by their name in the map's NSBTX."""
    by_name = {p.name: p for p in pictures}
    parts = [p for p in parts if p.triangles]
    if not 1 <= len(parts) <= 64:
        raise Nitro3dError(f"{len(parts)} textures in one model: it takes 1 to 64")
    corners = [c[0] for p in parts for t in p.triangles for c in t]
    reach = max(abs(v) for at in corners for v in at)
    scale = 1
    while scale * 7.99 < reach:
        scale *= 2
    if scale > 64:
        raise Nitro3dError(f"the model goes as far as {reach:.0f} from its middle: 500 is the most")
    count = len(parts)
    node = dictionary([(name, struct.pack("<I", dictionary_size(1, 4)))]) + struct.pack("<HH", 0xF807, 0x1000)
    sbc = bytes([0x26, 0, 0, 0, 0, 0x02, 0, 1, 0x0B]) + b"".join(bytes([0x04, i, 0x05, i]) for i in range(count)) + bytes([0x2B, 0x01])
    sbc += bytes(-(len(node) + len(sbc)) % 4)
    # The materials: which use each texture and palette, then the materials themselves.
    materials = 4 + dictionary_size(count, 4)
    lists = materials + 2 * dictionary_size(count, 4)
    uses = [(p.texture, struct.pack("<HBB", lists + i, 1, 0)) for i, p in enumerate(parts)]
    looks = [(p.texture + "_pl", struct.pack("<HBB", lists + count + i, 1, 0)) for i, p in enumerate(parts)]
    first = (lists + 2 * count + 3) & ~3
    body = b""
    for p in parts:
        picture = by_name[p.texture]
        body += struct.pack("<HH6I4H2i", 0, 44, 0xFFFF, 0, 0x001F0080, 0x3F1FF8FF, 0x00030000, 0xFFFFFFFF, 0, 0x1FCE,
                            picture.width, picture.height, 0x1000, 0x1000)
    mat = struct.pack("<HH", materials, materials + dictionary_size(count, 4))
    mat += dictionary([(f"m{i}", struct.pack("<I", first + 44 * i)) for i in range(count)]) + dictionary(uses) + dictionary(looks)
    mat += bytes(range(count)) * 2
    mat += bytes(first - len(mat)) + body
    # The shapes: their lists of commands for the 3D hardware.
    lists_of = [_shape(p, by_name[p.texture], scale) for p in parts]
    heads = dictionary_size(count, 4)
    at, shapes = 16 * count, b""
    for i, commands in enumerate(lists_of):
        shapes += struct.pack("<HHIII", 0, 16, 6, at - 16 * i, len(commands))
        at += len(commands)
    shp = dictionary([(f"polygon{i}", struct.pack("<I", heads + 16 * i)) for i in range(count)]) + shapes + b"".join(lists_of)
    head = 0x40
    ofs_sbc = head + len(node)
    ofs_mat = ofs_sbc + len(sbc)
    ofs_shp = ofs_mat + len(mat)
    size = ofs_shp + len(shp)
    low = [min(v[k] for v in corners) for k in range(3)]
    high = [max(v[k] for v in corners) for k in range(3)]
    quads, triangles = (sum(map(len, kind)) for kind in zip(*(_faces(p) for p in parts)))
    box = [round(v / scale * 4096) for v in low + [h - b for h, b in zip(high, low)]]
    # The box is on the scale of the vertices; a side can be 16 long there, one more bit than a number has.
    more = 1
    while max(abs(v) for v in box) // more > 0x7FFF:
        more *= 2
    info = struct.pack("<8BiiHHHH6hii", 0, 2, 3, 1, count, count, 1, 0, scale * 4096, 4096 // scale, min(3 * triangles + 4 * quads, 0xFFFF),
                       min(triangles + quads, 0xFFFF), min(triangles, 0xFFFF), min(quads, 0xFFFF), *(v // more for v in box), scale * more * 4096, 4096 // (scale * more))
    model = struct.pack("<5I", size, ofs_sbc, ofs_mat, ofs_shp, size) + info + node + sbc + mat + shp
    names = dictionary([(name, struct.pack("<I", 8 + dictionary_size(1, 4)))])
    mdl0 = struct.pack("<4sI", b"MDL0", 8 + len(names) + len(model)) + names + model
    return struct.pack("<4sHHIHHI", b"BMD0", 0xFEFF, 2, 0x14 + len(mdl0), 0x10, 1, 0x14) + mdl0


# --- collisions -----------------------------------------------------------------------------------

WALL, FLOOR = 2, 1


def write_collisions(walls: list[tuple], floor: list[tuple]) -> bytes:
    """A BCD: what stops the player, then what he walks on; triangles of three (x, y, z)."""
    reach = max((abs(v) for t in walls + floor for at in t for v in at), default=0)
    scale = 1
    while scale * 7.99 < reach:
        scale *= 2
    if scale > 64:
        raise Nitro3dError(f"the collisions go as far as {reach:.0f} from the middle: 500 is the most")
    groups = [(kind, t) for kind, t in ((WALL, walls), (FLOOR, floor)) if t]
    out = bytearray(struct.pack("<4sHH6I", b"BCD", 2, 2, 0x20, len(groups), 0, 0, 0, scale))
    for kind, triangles in groups:
        out += bytes(-len(out) % 16)
        places: dict[tuple, int] = {}
        faces = []
        for t in triangles:
            face = [places.setdefault(tuple(round(v / scale * 4096) for v in at), len(places)) for at in t]
            if len(set(face)) == 3:
                faces.append(face)
        if len(places) > 0x7FFF or len(faces) > 0x7FFF:
            raise Nitro3dError("too many triangles in the collisions")
        beside = collections.defaultdict(list)
        for i, face in enumerate(faces):
            for e in range(3):
                beside[frozenset((face[e], face[(e + 1) % 3]))].append(i)
        spots = list(places)
        box = [f(s[k] for s in spots) for f in (min, max) for k in range(3)]
        vertices = b"".join(struct.pack("<3h", *s) for s in spots)
        out += struct.pack("<6i8I", *box, kind, 0, 0, 0, len(spots), len(faces), 56, 56 + len(vertices)) + vertices
        for i, face in enumerate(faces):
            next_to = [next((j for j in beside[frozenset((face[e], face[(e + 1) % 3]))] if j != i), -1) for e in range(3)]
            out += struct.pack("<6hI", *face, *next_to, 0)
    return bytes(out)
