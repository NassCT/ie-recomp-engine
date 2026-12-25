"""The parts of a special technique's 3D scene, read and written again (docs/modding/TECHNIQUES.md).

A technique's motions, camera, ball and effects are entries of packs, each a PAC (tools/ntr/image.py: sections)
that holds the console's standard 3D files and a CTB:
  CTB   the parts of the scene: a name ("00_at_s0"), its first and last frame, its speed (1 = 60 frames a second)
  BCA0  the animation of a skeleton (NSBCA): for each frame, where each bone is, how it is turned and scaled
  BMD0  a model with its textures (NSBMD)
  BMA0, BTA0, BTP0  its colours, the slide of its textures, their pictures, over time (left as they are)
"""

from __future__ import annotations

import struct
from dataclasses import dataclass

ONE = 4096  # 1.0 in the console's fixed point


class Nitro3dError(ValueError):
    pass


def _fx(v: float) -> int:
    return max(-0x80000000, min(0x7FFFFFFF, round(v * ONE)))


# --- PAC: the container -------------------------------------------------------------------------------------

def read_pac(pac: bytes) -> list[bytes]:
    count = struct.unpack_from("<I", pac, 0)[0]
    if count > 32 or 8 + 8 * count > len(pac):
        raise Nitro3dError("not a PAC")
    return [pac[at:at + size] for at, size in struct.iter_unpack("<II", pac[4:4 + 8 * count])]


def write_pac(parts: list[bytes]) -> bytes:
    """Each part starts at a multiple of 32; after the table, the size of what follows it."""
    first = 8 + 8 * len(parts)
    first += -first % 32
    table, body = bytearray(struct.pack("<I", len(parts))), bytearray()
    for part in parts:
        body += b"\xff" * (-len(body) % 32)
        table += struct.pack("<II", first + len(body), len(part))
        body += part
    table += struct.pack("<I", len(body))
    return bytes(table) + b"\xff" * (first - len(table)) + bytes(body)


# --- dictionaries (the names of a 3D file's items) ---------------------------------------------------------

def _dictionary(b: bytes, at: int) -> list[tuple[str, int, int]]:
    """(name, offset of its record, size of a record) of each item."""
    count = b[at + 1]
    records = at + struct.unpack_from("<H", b, at + 6)[0]
    size, names = struct.unpack_from("<HH", b, records)
    return [(b[records + names + 16 * i:][:16].split(b"\0")[0].decode("latin1"), records + 4 + size * i, size)
            for i in range(count)]


# --- CTB: the parts of a scene ------------------------------------------------------------------------------

def read_parts(ctb: bytes) -> list[dict]:
    """The parts of a scene, in order: {"name", "start", "end", "speed"} (frames of the animation)."""
    if ctb[:4] != b"CTB\0":
        raise Nitro3dError("not a CTB")
    pos, found = 0x20, []
    texts, end = 0x20 + struct.unpack_from("<I", ctb, 0x10)[0], struct.unpack_from("<I", ctb, 8)[0]
    while pos + 8 <= min(texts, end):
        _, size, op, _ = struct.unpack_from("<HHHH", ctb, pos)
        if size < 8:
            break
        if op == 0x3E9:
            name, start, last, speed = struct.unpack_from("<Iiii", ctb, pos + 8)
            found.append({"name": ctb[name:ctb.index(b"\0", name)].decode("latin1"), "start": start / ONE,
                          "end": last / ONE, "speed": speed / 1024})
        pos += size
    return found


def write_parts(ctb: bytes, parts: list[dict]) -> bytes:
    """The CTB with other frames and speeds for the same parts (their names are the script's: they do not change)."""
    out, pos, k = bytearray(ctb), 0x20, 0
    texts = 0x20 + struct.unpack_from("<I", ctb, 0x10)[0]
    if [p["name"] for p in parts] != [p["name"] for p in read_parts(ctb)]:
        raise Nitro3dError("the parts have to keep their names and their order")
    while pos + 8 <= texts and k < len(parts):
        _, size, op, _ = struct.unpack_from("<HHHH", ctb, pos)
        if op == 0x3E9:
            p = parts[k]
            struct.pack_into("<iii", out, pos + 12, _fx(p["start"]), _fx(p["end"]), round(p["speed"] * 1024))
            k += 1
        pos += max(size, 8)
    return bytes(out)


# --- BCA0: animations ---------------------------------------------------------------------------------------

@dataclass
class Bone:
    """How one bone moves. A channel is None (the model's own pose), or a list of one value (it does not move) or
    of one value a frame: `move` x, y, z; `turn` a 3 x 3 matrix by columns; `scale` x, y, z."""
    move: list[tuple[float, float, float]] | None = None
    turn: list[tuple] | None = None
    scale: list[tuple[float, float, float]] | None = None


@dataclass
class Animation:
    name: str
    frames: int
    bones: list[Bone]
    head: bytes = b""  # the file up to the animation


def _samples(first_last_rate: int, frames: int) -> list[int]:
    """Which sample of a curve each frame reads."""
    last, rate = first_last_rate >> 16 & 0xFFF, first_last_rate >> 30
    out = []
    for f in range(frames):
        if rate and f > last:
            out.append((last >> rate) + f - last)
        else:
            out.append(f >> rate)
    return out


def read_animation(bca: bytes) -> Animation:
    if bca[:4] != b"BCA0":
        raise Nitro3dError("not a BCA0")
    jnt = struct.unpack_from("<I", bca, 0x10)[0]
    items = _dictionary(bca, jnt + 8)
    if len(items) != 1:
        raise Nitro3dError(f"{len(items)} animations in the file, 1 is known")
    name, record, _ = items[0]
    a = jnt + struct.unpack_from("<I", bca, record)[0]
    if bca[a:a + 1] != b"J":
        raise Nitro3dError("not a skeleton's animation")
    frames, count, _, pivots, bases = struct.unpack_from("<HHIII", bca, a + 4)

    def matrix(index: int) -> tuple:
        if index & 0x8000:
            choice, x, y = struct.unpack_from("<Hhh", bca, a + pivots + 6 * (index & 0x7FFF))
            select, neg = choice & 15, choice >> 4
            x, y = x / ONE, y / ONE
            o, c, d = (-1.0 if neg & 1 else 1.0), (-y if neg & 2 else y), (-x if neg & 4 else x)
            m = [0.0] * 9
            row, column = divmod(select, 3)
            rows = [r for r in range(3) if r != row]
            cols = [k for k in range(3) if k != column]
            m[row * 3 + column] = o
            m[rows[0] * 3 + cols[0]], m[rows[0] * 3 + cols[1]] = x, y
            m[rows[1] * 3 + cols[0]], m[rows[1] * 3 + cols[1]] = c, d
            return tuple(m)
        v = struct.unpack_from("<5h", bca, a + bases + 10 * index)
        n = 0
        for k in (4, 0, 1, 2, 3):
            n = n << 3 | v[k] & 7
        n -= (n & 0x1000) << 1
        p, q = [v[0] >> 3, v[1] >> 3, v[2] >> 3], [v[3] >> 3, v[4] >> 3, n]
        p, q = [k / ONE for k in p], [k / ONE for k in q]
        r = [p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]]
        return tuple(p + q + r)

    def curve(at: int, values: int) -> list:
        info, start = struct.unpack_from("<II", bca, at)
        wide = not info >> 28 & 3
        form, size = ("<%di" % values, 4) if wide else ("<%dh" % values, 2)
        return [tuple(v / ONE for v in struct.unpack_from(form, bca, a + start + k * size * values))
                for k in _samples(info, frames)]

    bones = []
    for i in range(count):
        at = a + struct.unpack_from("<H", bca, a + 0x14 + 2 * i)[0]
        flags = struct.unpack_from("<I", bca, at)[0] & 0xFFFF
        at += 4
        bone = Bone()
        bones.append(bone)
        if flags & 1:
            continue
        if not flags & 6:
            axes = []
            for k in range(3):
                if flags >> (3 + k) & 1:
                    axes.append([(struct.unpack_from("<i", bca, at)[0] / ONE,)])
                    at += 4
                else:
                    axes.append(curve(at, 1))
                    at += 8
            n = max(map(len, axes))
            bone.move = [tuple(axis[min(f, len(axis) - 1)][0] for axis in axes) for f in range(n)]
        if not flags & 0xC0:
            if flags & 0x100:
                bone.turn = [matrix(struct.unpack_from("<H", bca, at)[0])]
                at += 4
            else:
                info, start = struct.unpack_from("<II", bca, at)
                bone.turn = [matrix(struct.unpack_from("<H", bca, a + start + 2 * k)[0]) for k in _samples(info, frames)]
                at += 8
        if not flags & 0x600:
            axes = []
            for k in range(3):
                if flags >> (11 + k) & 1:
                    axes.append([tuple(v / ONE for v in struct.unpack_from("<2i", bca, at))])
                    at += 8
                else:
                    axes.append(curve(at, 2))
                    at += 8
            n = max(map(len, axes))
            bone.scale = [tuple(axis[min(f, len(axis) - 1)][0] for axis in axes) for f in range(n)]
    return Animation(name, frames, bones, bca[:a])


def _basis(m) -> bytes:
    """A rotation as the file stores a whole matrix: two columns in 13 bits a number, the third is their product."""
    p, q = ([max(-4096, min(4095, round(v * ONE))) for v in part] for part in (m[:3], m[3:6]))
    n = q[2] & 0x1FFF
    low = (n >> 9 & 7, n >> 6 & 7, n >> 3 & 7, n & 7, n >> 12 & 7)
    return struct.pack("<5h", *(v << 3 | k for v, k in zip((*p, *q[:2]), low)))


def _far(a: list | None, b: list | None, by: float) -> bool:
    """Whether two channels differ by more than `by` anywhere."""
    if a is None or b is None:
        return a is not b
    return any(abs(x - y) > by for f in range(max(len(a), len(b)))
               for x, y in zip(a[min(f, len(a) - 1)], b[min(f, len(b) - 1)]))


def _channel_sizes(flags: int) -> tuple[int, int, int]:
    """The bytes `move`, `turn` and `scale` take in a bone's record."""
    if flags & 1:
        return 0, 0, 0
    return (0 if flags & 6 else sum(4 if flags >> k & 1 else 8 for k in (3, 4, 5)),
            0 if flags & 0xC0 else 4 if flags & 0x100 else 8, 0 if flags & 0x600 else 24)


def edit_animation(bca: bytes, new: Animation) -> bytes:
    """The file with the motions of `new`: only the channels that differ are written, after the file's own data, so
    that a patch over the original holds nothing of the game."""
    old = read_animation(bca)
    if len(new.bones) != len(old.bones) or new.frames != old.frames:
        raise Nitro3dError(f"{old.name} has {len(old.bones)} bones and {old.frames} frames: an edit keeps both "
                           "(the speed and the frames of each part of the scene are in \"parts\")")
    a = len(old.head)
    count = len(old.bones)
    pivots, bases = struct.unpack_from("<II", bca, a + 12)
    places = [struct.unpack_from("<H", bca, a + 0x14 + 2 * i)[0] for i in range(count)]
    flags_of = [struct.unpack_from("<I", bca, a + at)[0] for at in places]
    records_end = max(at + 4 + sum(_channel_sizes(f)) for at, f in zip(places, flags_of))
    # the matrices: from their place to the first curve, or to the end
    curves = []
    for at, flags in zip(places, flags_of):
        at += 4
        for k in range(3):
            if not flags & 7 and not flags >> (3 + k) & 1:
                curves.append(at + 4)
            at += 0 if flags & 7 else 4 if flags >> (3 + k) & 1 else 8
        if not flags & 0xC1:
            curves += [] if flags & 0x100 else [at + 4]
            at += 4 if flags & 0x100 else 8
        if not flags & 0x601:
            curves += [at + 8 * k + 4 for k in range(3) if not flags >> (11 + k) & 1]
    starts = {struct.unpack_from("<I", bca, a + at)[0] for at in curves}
    bases_end = min([v for v in starts if v > bases] + [len(bca) - a])
    table, extra, tail = bytearray(bca[a + bases:a + bases_end]), {}, bytearray()
    table = table[:len(table) // 10 * 10]

    def basis(m) -> int:
        raw = _basis(m)
        if raw not in extra:
            extra[raw] = len(table) // 10
            table.extend(raw)
        if extra[raw] > 0x7FFF:
            raise Nitro3dError("too many different rotations")
        return extra[raw]

    def curve(values: list[tuple[int, ...]], unsigned: bool = False) -> tuple[int, int]:
        """Its info word and its place in `tail`; in 16 bits when the samples fit."""
        flat = [v for t in values for v in t]
        small = unsigned or all(-0x8000 <= v < 0x8000 for v in flat)
        tail.extend(bytes(-len(tail) % 4))
        at = len(tail)
        tail.extend(struct.pack(f"<{len(flat)}{'H' if unsigned else 'h' if small else 'i'}", *flat))
        return old.frames << 16 | (2 << 28 if small and not unsigned else 0), at

    records = []  # per bone: flags, words: bytes, or (info, place in the file or in tail, whether in tail)
    for i, (was, now) in enumerate(zip(old.bones, new.bones)):
        flags, at = flags_of[i], a + places[i] + 4
        words = []
        moved, turned, scaled = _channel_sizes(flags)

        def kept(at: int, still: list[bool], constant: int) -> list:
            out = []
            for k in still:
                out.append(bca[at:at + constant] if k else (*struct.unpack_from("<II", bca, at), False))
                at += constant if k else 8
            return out

        for channel, size, by in (("move", moved, .0006), ("turn", turned, .002), ("scale", scaled, .0006)):
            before, after = getattr(was, channel), getattr(now, channel)
            if after is not None and len(after) not in (1, old.frames):
                raise Nitro3dError(f"bone {i}, {channel}: {len(after)} values, 1 or {old.frames} are expected")
            if not _far(before, after, by):
                if channel == "turn":
                    words += kept(at, [bool(flags & 0x100)], 4) if size else []
                elif size:
                    first = 3 if channel == "move" else 11
                    words += kept(at, [bool(flags >> (first + k) & 1) for k in range(3)], 4 if channel == "move" else 8)
                at += size
                continue
            at += size
            if after is None:
                raise Nitro3dError(f"bone {i}: \"{channel}\" cannot be taken away")
            if flags & 1:
                flags = flags & ~0x3FFF | 0x3A00 | 0x38 | 0x40 | 0x2  # nothing of its own yet
            if channel == "turn":
                flags &= ~0x1C0
                turns = [basis(m) for m in after]
                if len(set(turns)) == 1:
                    flags |= 0x100
                    words.append(struct.pack("<I", turns[0]))
                else:
                    words.append((*curve([(t,) for t in turns], True), True))
                continue
            first = 3 if channel == "move" else 11
            flags &= ~(0x3E if channel == "move" else 0x3E00)
            for k in range(3):
                if channel == "move":
                    axis = [(_fx(v[k]),) for v in after]
                else:
                    axis = [(_fx(v[k]), _fx(1 / v[k]) if abs(v[k]) > 1e-4 else 0) for v in after]
                if len(set(axis)) == 1:
                    flags |= 1 << (first + k)
                    words.append(struct.pack(f"<{len(axis[0])}i", *axis[0]))
                else:
                    words.append((*curve(axis if len(axis) > 1 else axis * old.frames), True))
        records.append((flags, words))

    sizes = [4 + sum(len(w) if isinstance(w, bytes) else 8 for w in words) for _, words in records]
    shift = min(places) + sum(sizes) - records_end
    shift += -shift % 4
    body_end = len(bca) - a + shift
    body_end += -body_end % 4
    grown = bool(extra)
    tail_at = body_end + (len(table) + -len(table) % 4 if grown else 0)
    out = bytearray(bca[:a + min(places)])
    struct.pack_into("<II", out, a + 12, pivots + shift, body_end if grown else bases + shift)
    at = min(places)
    for i, size in enumerate(sizes):
        if at > 0xFFFF:
            raise Nitro3dError("too many bones")
        struct.pack_into("<H", out, a + 0x14 + 2 * i, at)
        at += size
    for flags, words in records:
        out += struct.pack("<I", flags)
        for w in words:
            out += w if isinstance(w, bytes) else struct.pack("<II", w[0], w[1] + (tail_at if w[2] else shift))
    out += bytes(a + records_end + shift - len(out)) + bca[a + records_end:]
    out += bytes(a + body_end - len(out))
    if grown:
        out += table + bytes(-len(table) % 4)
    out += tail
    out += bytes(-len(out) % 4)
    jnt = struct.unpack_from("<I", out, 0x10)[0]
    struct.pack_into("<I", out, 8, len(out))
    struct.pack_into("<I", out, jnt + 4, len(out) - jnt)
    return bytes(out)


# --- BMD0: textures -----------------------------------------------------------------------------------------

COLOURS = {1: 32, 2: 4, 3: 16, 4: 256, 6: 8}  # the most a format reads
BITS = {1: 8, 2: 2, 3: 4, 4: 8, 6: 8, 7: 16}  # by format; 5 (4 x 4 blocks) is not read


@dataclass
class Texture:
    name: str
    width: int
    height: int
    format: int
    at: int             # its texels in the file
    palette_at: int     # its palette in the file, -1 without
    clear: bool         # colour 0 is see-through
    colours: int        # how many colours its palette has


def textures(model: bytes) -> list[Texture]:
    """The textures of a model (BMD0) with the palette each goes with: the one of the same name, else of the same
    place in the list."""
    if model[:4] not in (b"BMD0", b"BTX0"):
        raise Nitro3dError("not a model")
    offsets = struct.unpack_from(f"<{struct.unpack_from('<H', model, 14)[0]}I", model, 0x10)
    at = next((o for o in offsets if model[o:o + 4] == b"TEX0"), None)
    if at is None:
        return []
    names, texels = struct.unpack_from("<H", model, at + 0xE)[0], struct.unpack_from("<I", model, at + 0x14)[0]
    palettes, colours = struct.unpack_from("<II", model, at + 0x34)
    found = _dictionary(model, at + palettes) if palettes else []
    starts = [at + colours + 8 * struct.unpack_from("<H", model, record)[0] for _, record, _ in found]
    ends = sorted(set(starts)) + [at + colours + 8 * struct.unpack_from("<H", model, at + 0x30)[0]]
    by_name = {name.removesuffix("_pl"): start for (name, _, _), start in zip(found, starts)}
    out = []
    for i, (name, record, _) in enumerate(_dictionary(model, at + names)):
        info = struct.unpack_from("<I", model, record)[0]
        start = by_name.get(name, starts[min(i, len(starts) - 1)] if starts else -1)
        room = min((e for e in ends if e > start), default=start) - start
        out.append(Texture(name, 8 << (info >> 20 & 7), 8 << (info >> 23 & 7), info >> 26 & 7,
                           at + texels + 8 * (info & 0xFFFF), start, bool(info >> 29 & 1),
                           min(COLOURS.get(info >> 26 & 7, 0), room // 2)))
    return out


def _rgb(c: int) -> tuple[int, int, int]:
    return tuple((c >> s & 31) * 255 // 31 for s in (0, 5, 10))


def texture_pixels(model: bytes, t: Texture) -> list[tuple[int, int, int, int]]:
    """The RGBA pixels, row by row."""
    if t.format not in BITS:
        raise Nitro3dError(f"{t.name}: format {t.format} is not read")
    area, bits = t.width * t.height, BITS[t.format]
    raw = model[t.at:t.at + area * bits // 8]
    if t.format == 7:
        return [(*_rgb(c), 255 if c >> 15 else 0) for c in struct.unpack(f"<{area}H", raw)]
    pal = [_rgb(c) for c in struct.unpack_from(f"<{t.colours}H", model, t.palette_at)]
    pal += [(0, 0, 0)] * (256 - len(pal))
    out = []
    for i in range(area):
        v = raw[i * bits // 8] >> (i * bits % 8) & (1 << bits) - 1
        if t.format == 1:
            out.append((*pal[v & 31], (v >> 5) * 255 // 7))
        elif t.format == 6:
            out.append((*pal[v & 7], (v >> 3) * 255 // 31))
        else:
            out.append((*pal[v], 0 if v == 0 and t.clear else 255))
    return out


def put_pixels(model: bytes, t: Texture, pixels: list[tuple[int, int, int, int]], shared: bool = False) -> bytes:
    """The model with other pixels in a texture of the same size. Its palette is made again from them, unless it is
    `shared` with another texture: the nearest of its colours are then taken."""
    if len(pixels) != t.width * t.height:
        raise Nitro3dError(f"{t.name}: {t.width} x {t.height} pixels are expected")
    out, five = bytearray(model), lambda v: round(v * 31 / 255)
    if t.format == 7:
        struct.pack_into(f"<{len(pixels)}H", out, t.at, *(five(r) | five(g) << 5 | five(b) << 10 | (a > 127) << 15 for r, g, b, a in pixels))
        return bytes(out)
    if t.format not in BITS:
        raise Nitro3dError(f"{t.name}: format {t.format} is not written")
    size, first = t.colours, 1 if t.clear and t.format in (2, 3, 4) else 0
    shown = [p for p in pixels if p[3] > 0] or [(0, 0, 0, 0)]
    if shared:
        pal = [_rgb(c) for c in struct.unpack_from(f"<{size}H", model, t.palette_at)]
    else:
        pal = few_colours([p[:3] for p in shown], size - first)
        pal = [(0, 0, 0)] * first + pal
        pal += [pal[-1]] * (size - len(pal))
        struct.pack_into(f"<{size}H", out, t.palette_at, *(five(r) | five(g) << 5 | five(b) << 10 for r, g, b in pal))
    near: dict = {}
    bits = BITS[t.format]
    for i in range(0, len(pixels) * bits // 8):
        out[t.at + i] = 0
    for i, (r, g, b, a) in enumerate(pixels):
        c = (r, g, b)
        if c not in near:
            near[c] = min(range(first, size), key=lambda k: sum((x - y) ** 2 for x, y in zip(pal[k], c)))
        v = near[c]
        if t.format == 1:
            v |= round(a * 7 / 255) << 5
        elif t.format == 6:
            v |= round(a * 31 / 255) << 3
        elif a < 128 and first:
            v = 0
        out[t.at + i * bits // 8] |= v << (i * bits % 8)
    return bytes(out)


def few_colours(colours: list[tuple[int, int, int]], size: int) -> list[tuple[int, int, int]]:
    """At most `size` colours for a picture (median cut)."""
    boxes = [sorted(set(colours))]
    while len(boxes) < size:
        spread = lambda box: max(max(c[k] for c in box) - min(c[k] for c in box) for k in range(3))
        box = max(boxes, key=spread)
        if len(box) < 2 or not spread(box):
            break
        axis = max(range(3), key=lambda k: max(c[k] for c in box) - min(c[k] for c in box))
        box.sort(key=lambda c: c[axis])
        boxes.remove(box)
        boxes += [box[:len(box) // 2], box[len(box) // 2:]]
    return [tuple(sum(c[k] for c in box) // len(box) for k in range(3)) for box in boxes]
