"""Changes the 3D of a map of the game: takes away what stands on a piece of ground, adds textures, reads its walls.

A map is a Nitro model (NSBMD) whose drawing lists hold its triangles, and a BCD with its collisions. Only the lists
that lose something are written again; the materials, the bones and the other lists stay as they are. nsbmd.py writes
these files from nothing, nitro3d.py reads the ones of the techniques.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass

from ntr.nitro3d import Nitro3dError, _dictionary
from ntr.nsbmd import Picture, _commands, dictionary, write_textures

Matrix = list[list[float]]  # 4 rows of 3: three axes, then the place; a point is a row, on the left
STILL: Matrix = [[1., 0., 0.], [0., 1., 0.], [0., 0., 1.], [0., 0., 0.]]
_BEGIN, _END, _RESTORE, _COLOUR, _NORMAL, _TEXCOORD, _VTX_16 = 0x40, 0x41, 0x14, 0x20, 0x21, 0x22, 0x23
_WORDS = {0x00: 0, _RESTORE: 1, _COLOUR: 1, _NORMAL: 1, _TEXCOORD: 1, _VTX_16: 2, 0x24: 1, 0x25: 1, 0x26: 1, 0x27: 1,
          0x28: 1, _BEGIN: 1, _END: 0}


@dataclass(frozen=True)
class Area:
    """A piece of ground, with what stands on it from `above` up to `below`: its corners (x, z) go around it, without
    any hollow."""
    corners: tuple[tuple[float, float], ...]
    above: float = 0.05
    below: float = 1e6

    def sides(self) -> list[tuple[float, float, float]]:
        """(a, b, c) of each side: a x + b z + c is over 0 outside."""
        c = self.corners
        turn = sum(c[i - 1][0] * c[i][1] - c[i][0] * c[i - 1][1] for i in range(len(c)))
        if len(c) < 3 or abs(turn) < 1e-6:
            raise Nitro3dError("an area has three corners or more")
        out = []
        for i in range(len(c)):
            (x0, z0), (x1, z1) = (c[i - 1], c[i]) if turn > 0 else (c[i], c[i - 1])
            a, b = z1 - z0, x0 - x1
            out.append((a, b, -a * x0 - b * z0))
        if any(a * x + b * z + d > 1e-3 * (abs(a) + abs(b)) for a, b, d in out for x, z in c):
            raise Nitro3dError("an area has no hollow: cut it in two")
        return out


def _mix(p: tuple, q: tuple, t: float) -> tuple:
    return tuple(a + (b - a) * t for a, b in zip(p, q))


def cut(triangle: list[tuple], area: Area) -> list[list[tuple]] | None:
    """What stays of a triangle outside an area; None: all of it. A corner starts with its place x, y, z; the numbers
    after it are shared out along the sides."""
    if max(p[1] for p in triangle) <= area.above or max(p[1] for p in triangle) > area.below:
        return None
    left, kept = list(triangle), []
    for a, b, c in area.sides():
        far = [a * p[0] + b * p[2] + c for p in left]
        size = abs(a) + abs(b)
        if min(far) >= -1e-4 * size:
            return None  # all on the other side of this one
        if max(far) <= 1e-4 * size:
            continue
        inside, outside = [], []
        for i, p in enumerate(left):
            q, f, g = left[(i + 1) % len(left)], far[i], far[(i + 1) % len(left)]
            (outside if f > 0 else inside).append(p)
            if (f > 0) != (g > 0):
                at = _mix(p, q, f / (f - g))
                outside.append(at)
                inside.append(at)
        kept += [[outside[0], outside[i], outside[i + 1]] for i in range(1, len(outside) - 1)]
        left = inside
    return kept


def without(triangle: list[tuple], areas: list[Area]) -> list[list[tuple]]:
    """What stays of a triangle outside every area: itself alone when nothing goes."""
    parts = [triangle]
    for area in areas:
        cuts = [(p, cut(p, area)) for p in parts]
        parts = [q for p, left in cuts for q in ([p] if left is None else left)]
    return parts


# --- the model ------------------------------------------------------------------------------------


def _then(a: Matrix, b: Matrix) -> Matrix:
    out = [[sum(row[k] * b[k][j] for k in range(3)) for j in range(3)] for row in a]
    out[3] = [v + w for v, w in zip(out[3], b[3])]
    return out


def _grown(m: Matrix, k: float) -> Matrix:
    return [[v * k for v in row] for row in m[:3]] + [m[3]]


def _moved(p, m: Matrix) -> tuple:
    return tuple(p[0] * m[0][j] + p[1] * m[1][j] + p[2] * m[2][j] + m[3][j] for j in range(3))


def _back(m: Matrix) -> Matrix:
    """The matrix that undoes another."""
    (a, b, c), (d, e, f), (g, h, i) = m[:3]
    size = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    if abs(size) < 1e-12:
        raise Nitro3dError("a part of the model is flat: it cannot be cut")
    turn = [[(e * i - f * h) / size, (c * h - b * i) / size, (b * f - c * e) / size],
            [(f * g - d * i) / size, (a * i - c * g) / size, (c * d - a * f) / size],
            [(d * h - e * g) / size, (b * g - a * h) / size, (a * e - b * d) / size]]
    return turn + [[-sum(m[3][k] * turn[k][j] for k in range(3)) for j in range(3)]]


def _rest(d: bytes, at: int) -> Matrix:
    """Where a node stands from the one above it."""
    flags, first = struct.unpack_from("<Hh", d, at)
    p, place, turn, scale = at + 4, [0.] * 3, [row[:] for row in STILL[:3]], [1.] * 3
    if not flags & 1:
        place = [v / 4096 for v in struct.unpack_from("<3i", d, p)]
        p += 12
    if not flags & 2:
        if flags & 8:
            a, b = (v / 4096 for v in struct.unpack_from("<2h", d, p))
            p += 4
            row, col = divmod(flags >> 4 & 15, 3)
            rows, cols = [i for i in range(3) if i != row], [i for i in range(3) if i != col]
            turn = [[0.] * 3 for _ in range(3)]
            turn[row][col] = -1. if flags & 0x100 else 1.
            turn[rows[0]][cols[0]], turn[rows[0]][cols[1]] = a, b
            turn[rows[1]][cols[0]] = -b if flags & 0x200 else b
            turn[rows[1]][cols[1]] = -a if flags & 0x400 else a
        else:
            v = [first / 4096, *(v / 4096 for v in struct.unpack_from("<8h", d, p))]
            turn = [v[0:3], v[3:6], v[6:9]]
            p += 16
    if not flags & 4:
        scale = [v / 4096 for v in struct.unpack_from("<3i", d, p)]
    return [[v * s for v in row] for row, s in zip(turn, scale)] + [place]


@dataclass
class _Shape:
    name: str
    record: int  # its place in the file
    at: int  # its drawing list
    size: int
    stands: list[tuple[Matrix, list[Matrix]]]  # where it is drawn: now, and the places kept aside


class MapModel:
    """The shapes of a map's model and where they stand."""

    def __init__(self, data: bytes):
        self.data = data
        offsets = struct.unpack_from(f"<{struct.unpack_from('<H', data, 14)[0]}I", data, 16) if data[:4] == b"BMD0" else ()
        self.mdl = next((o for o in offsets if data[o:o + 4] == b"MDL0"), None)
        if self.mdl is None:
            raise Nitro3dError("not a model")
        if len(offsets) != 1:
            raise Nitro3dError("a model with its own textures: not a map's")
        models = _dictionary(data, self.mdl + 8)
        if len(models) != 1:
            raise Nitro3dError(f"{len(models)} models in one file: a map has one")
        self.model = self.mdl + struct.unpack_from("<I", data, models[0][1])[0]
        script, _, shapes, _ = (self.model + v for v in struct.unpack_from("<4I", data, self.model + 4))
        self.grow = struct.unpack_from("<i", data, self.model + 0x1C)[0] / 4096
        nodes = self.model + 0x40
        self.nodes = [nodes + struct.unpack_from("<I", data, r)[0] for _, r, _ in _dictionary(data, nodes)]
        self.shapes = []
        for name, r, _ in _dictionary(data, shapes):
            record = shapes + struct.unpack_from("<I", data, r)[0]
            at, size = struct.unpack_from("<II", data, record + 8)
            self.shapes.append(_Shape(name, record, record + at, size, []))
        self._follow(script)

    def painted(self) -> list[tuple[str, list[tuple]]]:
        """(texture, three places) of all there is to see."""
        d, materials = self.data, self.model + struct.unpack_from("<I", self.data, self.model + 8)[0]
        texture = {}
        for name, r, _ in _dictionary(d, materials + struct.unpack_from("<H", d, materials)[0]):
            at, count = struct.unpack_from("<HB", d, r)
            texture.update(dict.fromkeys(d[materials + at:materials + at + count], name))
        out = []
        for i, shape in enumerate(self.shapes):
            for kind, run in self._blocks(shape) if shape.stands else ():
                places = [_moved([v / 4096 for v in c["at"]], self._stand(shape, c)) for c in run]
                out += [(texture.get(self.paints.get(i), ""), [places[j] for j in t]) for t in self._triangles(kind, len(run))]
        return out

    def _follow(self, p: int) -> None:
        """The script that draws the model."""
        d, now, kept, paint = self.data, STILL, [STILL] * 32, 0
        self.paints = {}  # the material of each shape
        while True:
            op, option = d[p] & 31, d[p] >> 5
            if op == 1:
                return
            if op == 3:
                now = kept[d[p + 1] & 31]
            elif op == 4:
                paint = d[p + 1]
            elif op == 5:
                self.paints[d[p + 1]] = paint
                self.shapes[d[p + 1]].stands.append((now, list(kept)))
            elif op == 6:
                if option & 2:
                    now = kept[d[p + 3 + (option & 1) + 1] & 31]
                now = _then(_rest(d, self.nodes[d[p + 1]]), now)
                if option & 1:
                    kept[d[p + 4] & 31] = now
            elif op in (7, 8):  # faces the camera: it stands where it stands
                if option & 2:
                    now = kept[d[p + 2 + (option & 1)] & 31]
                if option & 1:
                    kept[d[p + 2] & 31] = now
            elif op == 11:
                now = _grown(now, 1 / self.grow if option else self.grow)
            elif op not in (0, 2, 10, 12, 13):
                raise Nitro3dError(f"this model is moved by its bones (command {op}): not a map's")
            p += {0: 1, 2: 3, 3: 2, 4: 2, 5: 2, 6: (4, 5, 5, 6)[option & 3], 7: (2, 3, 3, 4)[option & 3],
                  8: (2, 3, 3, 4)[option & 3], 10: 9, 11: 1, 12: 3, 13: 3}[op]

    def _blocks(self, shape: _Shape) -> list[tuple[int, list[dict]]]:
        """(kind, corners) of each run of a shape's list. A corner has everything it is drawn with, and in "steps" the
        commands of the list that bring it."""
        d, p, out = self.data, shape.at, []
        now = {"stand": None, "colour": None, "normal": None, "uv": (0, 0), "at": (0, 0, 0)}
        kind, run, steps = 0, [], []

        def ten(w: int, i: int) -> int:
            return ((w >> 10 * i & 1023) ^ 512) - 512

        while p < shape.at + shape.size:
            ops = d[p:p + 4]
            p += 4
            for op in ops:
                if op not in _WORDS:
                    raise Nitro3dError(f"{shape.name}: command {op:#x} in a map's list")
                w = struct.unpack_from(f"<{_WORDS[op]}I", d, p)
                h = struct.unpack_from(f"<{2 * _WORDS[op]}h", d, p)
                p += 4 * _WORDS[op]
                x, y, z = now["at"]
                if op not in (0, _BEGIN, _END):
                    steps.append((op, list(w)))
                if op == _RESTORE:
                    now["stand"] = w[0] & 31
                elif op == _COLOUR:
                    now["colour"], now["normal"] = w[0], None
                elif op == _NORMAL:
                    now["normal"], now["colour"] = w[0], None
                elif op == _TEXCOORD:
                    now["uv"] = h
                elif op == _BEGIN:
                    kind, run = w[0], []
                elif op == _END:
                    out.append((kind, run))
                elif op:
                    now["at"] = {0x23: lambda: h[:3], 0x24: lambda: tuple(ten(w[0], i) * 64 for i in range(3)),
                                 0x25: lambda: (h[0], h[1], z), 0x26: lambda: (h[0], y, h[1]), 0x27: lambda: (x, h[0], h[1]),
                                 0x28: lambda: tuple(v + ten(w[0], i) for i, v in enumerate((x, y, z)))}[op]()
                    run.append(now | {"steps": steps, "before": (x, y, z)})
                    steps = []
        return out

    @staticmethod
    def _triangles(kind: int, n: int) -> list[tuple[int, int, int]]:
        if kind & 3 == 0:
            return [(i, i + 1, i + 2) for i in range(0, n - 2, 3)]
        if kind & 3 == 1:
            return [t for i in range(0, n - 3, 4) for t in ((i, i + 1, i + 2), (i, i + 2, i + 3))]
        if kind & 3 == 2:
            return [(i, i + 1, i + 2) if i % 2 == 0 else (i + 1, i, i + 2) for i in range(n - 2)]
        return [t for i in range(0, n - 3, 2) for t in ((i, i + 1, i + 3), (i, i + 3, i + 2))]

    def _stand(self, shape: _Shape, corner: dict) -> Matrix:
        now, kept = shape.stands[0]
        return now if corner["stand"] is None else _grown(kept[corner["stand"]], self.grow)

    def triangles(self) -> list[tuple[str, list[tuple]]]:
        """(shape, three places) of all there is to see."""
        out = []
        for shape in self.shapes:
            for kind, run in self._blocks(shape) if shape.stands else ():
                places = [_moved([v / 4096 for v in c["at"]], self._stand(shape, c)) for c in run]
                out += [(shape.name, [places[i] for i in t]) for t in self._triangles(kind, len(run))]
        return out

    def without(self, areas: list[Area]) -> tuple[bytes, int]:
        """The file without what stands on the areas, and how many triangles went or were cut."""
        lists, count = {}, 0
        for n, shape in enumerate(self.shapes):
            if not shape.stands:
                continue
            blocks, changed = [], 0
            for kind, run in self._blocks(shape):
                # Separate triangles or squares: those that lose nothing stay as they were written.
                each = {0: 3, 1: 4}.get(kind & 3, max(1, len(run)))
                for at in range(0, len(run), each):
                    some = run[at:at + each]
                    kept, touched = self._cut_run(shape, kind, some, areas)
                    changed += touched
                    if touched:
                        blocks.append((0, kept))
                    elif blocks and at and blocks[-1][0] == kind and blocks[-1][1] and blocks[-1][1][-1] is run[at - 1]:
                        blocks[-1][1].extend(some)
                    else:
                        blocks.append((kind, some))
            if changed:
                if len(shape.stands) > 1:
                    raise Nitro3dError(f"{shape.name} is drawn several times: it cannot be cut")
                lists[n], count = self._list(blocks), count + changed
        return self._with_lists(lists), count

    def _cut_run(self, shape: _Shape, kind: int, run: list[dict], areas: list[Area]) -> tuple[list[dict], int]:
        """What stays of a run, as triangles, and how many of its own went or were cut."""
        stands = [self._stand(shape, c) for c in run]
        kept, touched = [], 0
        for t in self._triangles(kind, len(run)):
            # The place, then what is shared out along a cut: the texture, the colour.
            whole = []
            for i in t:
                c = run[i]
                tint = c["colour"] or 0
                whole.append((*_moved([v / 4096 for v in c["at"]], stands[i]), *c["uv"], *(tint >> s & 31 for s in (0, 5, 10))))
            parts = without(whole, areas)
            if parts == [whole]:
                kept += [run[i] | {"steps": None} for i in t]
                continue
            touched += 1
            first, back = run[t[0]], _back(stands[t[0]])
            if len({run[i]["stand"] for i in t}) > 1:
                raise Nitro3dError(f"{shape.name}: a face hangs on two parts of the model, it cannot be cut")
            for part in parts:
                for p in part:
                    tint = None if first["colour"] is None else sum(round(v) << s for v, s in zip(p[5:8], (0, 5, 10)))
                    at = tuple(max(-0x8000, min(0x7FFF, round(v * 4096))) for v in _moved(p[:3], back))
                    kept.append(first | {"steps": None, "at": at, "uv": (round(p[3]), round(p[4])), "colour": tint})
        return kept, touched

    @staticmethod
    def _list(blocks: list[tuple[int, list[dict]]]) -> bytes:
        """A drawing list. The runs that lost nothing keep the commands they had."""
        steps, last = [], {"stand": None, "colour": None, "normal": None, "uv": None, "at": None}
        for kind, run in blocks:
            if not run:
                continue
            steps.append((_BEGIN, [kind]))
            for c in run:
                own = c["steps"]
                said = {_RESTORE: "stand", _COLOUR: "colour", _NORMAL: "normal", _TEXCOORD: "uv"}
                brought = {said.get(op) for op, _ in own or ()}
                for key, op in (("stand", _RESTORE), ("colour", _COLOUR), ("normal", _NORMAL)):
                    if c[key] is not None and c[key] != last[key] and key not in brought:
                        steps.append((op, [c[key]]))
                if c["uv"] != last["uv"] and "uv" not in brought:
                    steps.append((_TEXCOORD, [c["uv"][0] & 0xFFFF | (c["uv"][1] & 0xFFFF) << 16]))
                x, y, z = (v & 0xFFFF for v in c["at"])
                whole = (_VTX_16, [x | y << 16, z])
                # A corner told from the one before it needs that one.
                keeps = own and (own[-1][0] in (_VTX_16, 0x24) or c["before"] == last["at"])
                steps += (own if keeps else [*own[:-1], whole]) if own else [whole]
                last = {key: c[key] for key in last}
            steps.append((_END, []))
        return _commands(steps or [(0, [])])

    def _with_lists(self, lists: dict[int, bytes]) -> bytes:
        """The file with other drawing lists: they keep their order, what follows them moves."""
        if not lists:
            return self.data
        order = sorted(range(len(self.shapes)), key=lambda n: self.shapes[n].at)
        first, end = self.shapes[order[0]].at, max(s.at + s.size for s in self.shapes)
        if any(self.shapes[a].at + self.shapes[a].size != self.shapes[b].at for a, b in zip(order, order[1:])):
            raise Nitro3dError("the lists of this model do not follow each other")
        out, body = bytearray(self.data[:first]), bytearray()
        for n in order:
            s = self.shapes[n]
            made = lists.get(n, self.data[s.at:s.at + s.size])
            struct.pack_into("<II", out, s.record + 8, first + len(body) - s.record, len(made))
            body += made
        out += body + self.data[end:]
        more = len(out) - len(self.data)
        size, *_, envelopes = struct.unpack_from("<5I", out, self.model)
        struct.pack_into("<I", out, self.model, size + more)
        if self.model + envelopes >= end:
            struct.pack_into("<I", out, self.model + 16, envelopes + more)
        for at in (self.mdl + 4, 8):  # the section's size, the file's
            struct.pack_into("<I", out, at, struct.unpack_from("<I", out, at)[0] + more)
        return bytes(out)


# --- the textures ---------------------------------------------------------------------------------


def with_textures(btx: bytes, pictures: list[Picture]) -> bytes:
    """An NSBTX with more textures, after those it has."""
    mine = write_textures(pictures)

    def parts(b: bytes) -> tuple:
        at = struct.unpack_from("<I", b, 16)[0]
        if b[:4] != b"BTX0" or b[at:at + 4] != b"TEX0":
            raise Nitro3dError("not a file of textures")
        if struct.unpack_from("<H", b, at + 0x1C)[0]:
            raise Nitro3dError("textures in blocks: not read")
        names, texels, looks, colours = (at + v for v in (struct.unpack_from("<H", b, at + 0xE)[0], struct.unpack_from("<I", b, at + 0x14)[0],
                                                          *struct.unpack_from("<II", b, at + 0x34)))
        room, palettes = 8 * struct.unpack_from("<H", b, at + 0xC)[0], 8 * struct.unpack_from("<H", b, at + 0x30)[0]
        return at, [(n, b[r:r + s]) for n, r, s in _dictionary(b, names)], [(n, b[r:r + s]) for n, r, s in _dictionary(b, looks)], \
            b[texels:texels + room], b[colours:colours + palettes]

    at, names, looks, texels, colours = parts(btx)
    _, new_names, new_looks, new_texels, new_colours = parts(mine)
    texels += bytes(-len(texels) % 8)
    colours += bytes(-len(colours) % 32)  # a palette of 16 colours starts on a multiple of 16 bytes, of 256 on 32 at most here
    names += [(n, struct.pack("<I", struct.unpack_from("<I", r)[0] + (len(texels) >> 3)) + r[4:]) for n, r in new_names]
    looks += [(n, struct.pack("<H", struct.unpack_from("<H", r)[0] + (len(colours) >> 3)) + r[2:]) for n, r in new_looks]
    texels, colours = texels + new_texels, colours + new_colours
    if len(texels) >> 3 > 0xFFFF:
        raise Nitro3dError("the textures of the map would be larger than 512 KiB")
    first, a, b = 0x3C, dictionary(names), dictionary(looks)
    data = first + len(a) + len(b)
    end = data + len(texels)
    size = end + len(colours)
    head = bytearray(btx[at:at + first])
    struct.pack_into("<I", head, 4, size)
    struct.pack_into("<HHII", head, 0xC, len(texels) >> 3, first, struct.unpack_from("<I", head, 0x10)[0], data)
    struct.pack_into("<H", head, 0x1E, first)
    struct.pack_into("<II", head, 0x24, end, end)
    struct.pack_into("<H", head, 0x30, len(colours) >> 3)
    struct.pack_into("<II", head, 0x34, first + len(a), end)
    out = bytearray(btx[:at]) + head + a + b + texels + colours
    struct.pack_into("<I", out, 8, len(out))
    return bytes(out)


# --- the collisions -------------------------------------------------------------------------------


def read_collisions(bcd: bytes) -> list[tuple[int, list[tuple]]]:
    """(kind, triangles) of each mesh of a BCD: nsbmd.WALL what stops the player, nsbmd.FLOOR what one walks on."""
    if bcd[:4] != b"BCD\0":
        raise Nitro3dError("not a map's collisions")
    count, scale = struct.unpack_from("<I12xI", bcd, 12)
    at, out = 0x20, []
    for _ in range(count):
        kind, _, _, _, places, faces, first, triangles = struct.unpack_from("<8I", bcd, at + 24)
        spots = [tuple(v * scale / 4096 for v in struct.unpack_from("<3h", bcd, at + first + 6 * i)) for i in range(places)]
        out.append((kind, [tuple(spots[j] for j in struct.unpack_from("<3h", bcd, at + triangles + 16 * i)) for i in range(faces)]))
        at = (at + triangles + 16 * faces + 15) & ~15
    return out
