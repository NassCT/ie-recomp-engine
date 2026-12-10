"""Game text: its byte encoding, the containers that hold it, and how much room a line has.

Overview of the formats (IE2's text, read and written by tools/ie2_text.py, is described in
docs/modding/IE2-TEXT.md):

Pack index and body (.pkh + .pkb)
    The .pkh starts with the magic "PackNum 20080626". At 0x10 a u32 gives the size of the
    .pkh, at 0x16 a u16 the number of entries, at 0x18 a u32 the alignment (16) and at 0x1C a
    u32 the size of the biggest stored entry, rounded up. Entries of 12 bytes start at 0x30:
    u32 key, u32 offset in the .pkb, u32 size. The key is the event number taken from the file
    name (eve31010000.ssd has key 31010000). eve.pkb stores its entries LZ10-compressed, evet.pkb
    and mcht.pkb store them raw.

SSD event scripts (inside eve.pkb)
    A 32-byte header (eight u32 words; word 4 = size of the code, word 5 = size of the data)
    followed by the code and the data. The data is a run of records
    [u16 id][u8 index][u8 size][payload]; string payloads are NUL-terminated, and a payload
    "@offset,length" refers to a line of the evet entry that has the same key. The code is a run
    of instructions [u16 id][u16 size][u16 opcode][u8][u8 args]...; an instruction owns the data
    records whose id matches its own (see ssd_opcodes). Notable opcodes: 0x3070 writes its string
    to the debug log only; 0x3019 names the speaker (record 2); 0x2019, 0x201A, 0x201C, 0x201D and
    0x2024 set the objective shown on the top screen (record 3). The objective is rendered into
    four sprites 64 px wide placed 60 px apart (see objective_layout): a glyph moves to the next
    sprite only once it no longer fits inside the current 64 px, so the 4 rightmost pixels of a
    sprite overlap the start of the following one. Japanese text (five 12 px glyphs per sprite)
    never reaches that overlap.

Text lists (evet.pkb, mcht.pkb)
    Records [u32 big-endian size][text, NUL, padding]. Every %nF marker inside a line consumes the
    following record as its furigana. A translated line may occupy the whole span named by its
    "@offset,length" pointer (its own record plus those furigana records), because the game reads
    until the NUL.

Tables (data_iz/logic)
    A .STR file stores strings on a 32-byte grid; a record of the matching .dat file selects one
    as index * 32, and the game never reads more than 128 bytes of it ([kanji/kana] marks
    furigana, a real newline starts a new row). item.dat has 1024 scrambled records of 0x2C bytes
    (see unscramble/scramble): name in 0x00-0x1F, description index at 0x2A. command.dat (the
    techniques) has 512 unscrambled records of 0x24 bytes with the name index into command.STR at
    0x18; the fan translation wrote those names in full-width characters (WIDE).
    movie_view_f.dat (the movie gallery) has 58 records of 0x74 bytes: u16 id, file name at 0x02,
    number ("ＮＯ．１") at 0x0C, and the title with furigana from 0x1B to the end of the record.
    The gallery's furigana parser (func_ov016_020f24e8) treats bytes as signed chars: any byte
    from 0x80 up is copied together with the byte after it and lone ASCII is dropped. A Latin
    title must therefore be PAIRED (every one-byte character next to SPACER); the gallery leaves
    no pixel between glyphs.

The translations write Latin text: ASCII, the extra letters of the language as single bytes (in
the slots of the half-width kana, with a redrawn font; see set_charset), and \\n / \\f as two
literal characters each.
"""

import functools
import re
import struct

# --- character set -------------------------------------------------------------------------

# Single-byte letters of PT-BR, as drawn in the fan translation's font. Another language passes
# its own table to set_charset; the free single-byte slots are 0xA1-0xDF (half-width kana).
LETTERS = {
    "à": 0xB1, "á": 0xB2, "â": 0xB3, "ã": 0xB4, "ç": 0xB8, "é": 0xBA, "ê": 0xBB, "í": 0xBE,
    "ó": 0xC4, "ô": 0xC5, "õ": 0xC6, "ú": 0xCA, "ü": 0xCC,
    "À": 0xD0, "Á": 0xD1, "Â": 0xD2, "Ã": 0xD3, "Ç": 0xD7, "É": 0xD9, "Ê": 0xDA,
    "Ó": 0xAB, "Ô": 0xAC, "Õ": 0xAD, "Ú": 0xA2,
}
# Zero-width blank (see fit_font). It pads objectives and is the partner byte in PAIRED text.
SPACER = " "
SPACER_BYTE = 0xDF
# Characters that encode() emits as one byte. set_charset rewrites this dict in place.
ACCENTS = {**LETTERS, SPACER: SPACER_BYTE}
ONE_BYTE = range(0xA1, 0xE0)
# 0xCF is the 4 px wide space of the fan translation's font: its subtitles, scripts and tables
# put it between letters, and fit_font restores its width.
FAN_SPACE = 0xCF
FAN_SPACE_WIDTHS = bytes((0, 0, 3))
# byte -> character for decode(); kept in step with ACCENTS and FAN_SPACE by set_charset
_FROM_BYTE = {code: ch for ch, code in ACCENTS.items()}
_FROM_BYTE[FAN_SPACE] = " "
# Typographic characters the font does not draw, and the ASCII written in their place.
PLAIN = {"…": "...", "“": '"', "”": '"', "‘": "'", "’": "'", "—": "-", "–": "-"}
_PLAIN = PLAIN.copy()  # the substitution table encode() uses (set_charset may replace it)

# --- layout constants ---------------------------------------------------------------------------

FURIGANA = re.compile(rb"%\d+F")
JAPANESE = re.compile(r"[ぁ-ヿ一-鿿]")
BOX_WIDTH = 226  # width in pixels a dialogue row may take before the game wraps it
BOX_ROWS = 3     # rows visible in a dialogue box; a fourth row is not drawn
OBJECTIVE_STEP = 60      # distance between the objective's sprites
OBJECTIVE_WIDTH = 64     # width of one objective sprite
OBJECTIVE_PARTS = 4      # number of objective sprites
STR_STEP = 32            # grid of the .STR strings
STR_READ = 0x80          # bytes the game reads of one .STR string
ITEM_SIZE, ITEM_NAME = 0x2C, 0x20
COMMAND_SIZE, COMMAND_NAME, COMMAND_DESC = 0x24, 0x18, 0x1A
MOVIE_SIZE, MOVIE_TITLE = 0x74, 0x1B  # one scene of movie_view_f.dat (the movie gallery)
MOVIE_WIDTH = 229  # pixels from x = 16 to the right edge of a gallery title box (no gap between glyphs)
# byte swaps of the item.dat scrambling, applied in this order: (distance, stride)
_SWAPS = ((2, 3), (4, 5), (6, 7), (1, 2))

# How a table writes Latin text (see table_bytes)
WIDE, PAIRED, SUBTITLED, BLOG = "wide", "paired", "subtitled", "blog"


class TextError(ValueError):
    pass


def check_charset(letters: dict[str, int], spacer: int = SPACER_BYTE, space: int = FAN_SPACE) -> None:
    """Raise TextError when a language's letters cannot be encoded (see set_charset)."""
    if spacer == space:
        raise TextError(f"the spacer and the space are both {spacer:#x}")
    taken = {spacer: "the spacer", space: "the space"}
    lo, hi = ONE_BYTE.start, ONE_BYTE.stop - 1
    for letter, code in letters.items():
        if len(letter) != 1 or ord(letter) < 0x80:
            raise TextError(f"{letter!r}: a letter of the charset is one character, not ASCII")
        if code not in ONE_BYTE:
            raise TextError(f"{letter}: byte {code:#x} is not one of the free bytes {lo:#x}-{hi:#x}")
        if code in taken:
            raise TextError(f"{letter}: byte {code:#x} is already {taken[code]}")
        taken[code] = letter


def set_charset(letters: dict[str, int], spacer: int = SPACER_BYTE, space: int = FAN_SPACE,
                plain: dict[str, str] | None = None) -> None:
    """Switch the encoding to another language: its letters (character -> byte), the bytes of
    SPACER and of the 4 px space, and the substitutes for characters the font lacks (PLAIN when
    not given). The module's tables are updated in place so that every importer sees the change."""
    global FAN_SPACE
    check_charset(letters, spacer, space)
    ACCENTS.clear()
    ACCENTS.update(letters)
    ACCENTS[SPACER] = spacer
    FAN_SPACE = space
    reverse = {code: ch for ch, code in ACCENTS.items()}
    reverse[space] = " "
    _FROM_BYTE.clear()
    _FROM_BYTE.update(reverse)
    _PLAIN.clear()
    _PLAIN.update(PLAIN if plain is None else plain)


def is_lead(c: int) -> bool:
    """True for the first byte of a two-byte Shift-JIS character."""
    return 0x81 <= c <= 0x9F or 0xE0 <= c <= 0xFC


def codes(b: bytes):
    """Yield the character codes of game text: a single byte, or a 16-bit Shift-JIS pair."""
    n, pos = len(b), 0
    while pos < n:
        first = b[pos]
        if is_lead(first) and pos + 1 < n:
            yield (first << 8) | b[pos + 1]
            pos += 2
        else:
            yield first
            pos += 1


def _is_kana_or_kanji(code: int) -> bool:
    return (0x829F <= code <= 0x82F1 or 0x8340 <= code <= 0x8396 or 0x889F <= code <= 0x9FFC
            or 0xE040 <= code <= 0xEAFC or code == 0x815B)


def japanese_count(b: bytes) -> int:
    """Number of kana and kanji (two-byte Shift-JIS) in game text."""
    return sum(map(_is_kana_or_kanji, codes(b)))


def encode(s: str) -> bytes:
    """Game bytes of a string, using the active charset."""
    buf = bytearray()
    for ch in s:
        single = ACCENTS.get(ch)
        if single is not None:
            buf.append(single)
            continue
        substitute = _PLAIN.get(ch)
        if substitute is not None:
            buf.extend(substitute.encode())
        elif ord(ch) < 0x7F:
            buf.append(ord(ch))
        else:
            try:
                buf.extend(ch.encode("cp932"))
            except UnicodeEncodeError:
                raise TextError(f"{ch!r} is not in the font") from None
    return bytes(buf)


def decode(b: bytes) -> str:
    """Text of game bytes; an unknown single byte becomes <xx>."""
    parts = []
    n, pos = len(b), 0
    while pos < n:
        c = b[pos]
        if is_lead(c) and pos + 1 < n:
            parts.append(b[pos:pos + 2].decode("cp932", "replace"))
            pos += 2
            continue
        known = _FROM_BYTE.get(c)
        if known:
            parts.append(known)
        elif c < 0x80:
            parts.append(chr(c))
        else:
            parts.append(f"<{c:02x}>")
        pos += 1
    return "".join(parts)


# --- packs ------------------------------------------------------------------------------------

def read_pack(pkh: bytes, pkb: bytes) -> list[tuple[int, bytes]]:
    """The entries of a pack as (key, stored bytes), in index order."""
    if pkh[:7] != b"PackNum":
        raise TextError("not a PackNum index")
    entries = []
    for pos in range(0x30, len(pkh) - 11, 12):
        key, start, size = struct.unpack_from("<III", pkh, pos)
        entries.append((key, pkb[start:start + size]))
    return entries


def write_pack(pkh: bytes, entries: list[tuple[int, bytes]]) -> tuple[bytes, bytes]:
    """Index and body for new entry contents under the same keys: each entry starts on a 16-byte
    boundary and the "largest entry" field grows if needed."""
    index = bytearray(pkh)
    body = bytearray()
    (largest,) = struct.unpack_from("<I", pkh, 0x1C)
    for slot, (key, payload) in enumerate(entries):
        struct.pack_into("<III", index, 0x30 + 12 * slot, key, len(body), len(payload))
        body.extend(payload)
        body.extend(bytes(-len(body) % 16))
        largest = max(largest, -(-len(payload) // 16) * 16)
    struct.pack_into("<I", index, 0x1C, largest)
    return bytes(index), bytes(body)


# --- tables -------------------------------------------------------------------------------------

def str_strings(d: bytes) -> list[tuple[int, int]]:
    """For each string of a .STR table: (offset, bytes available including the NUL)."""
    starts = [pos for pos in range(0, len(d), STR_STEP) if d[pos] and (pos == 0 or d[pos - 1] == 0)]
    bounds = starts[1:] + [len(d)]
    return [(start, min(nxt, start + STR_READ) - start) for start, nxt in zip(starts, bounds)]


def wide(text: str) -> str:
    """Printable ASCII turned into full-width forms; a space becomes the ideographic space."""
    def widen(c: str) -> str:
        if "!" <= c <= "~":
            return chr(ord(c) + 0xFEE0)
        return "　" if c == " " else c
    return "".join(map(widen, text))


def paired(data: bytes) -> bytes:
    """Encoded text rewritten for a reader that consumes every byte from 0x80 up together with
    the next byte and discards other ASCII (the message-box furigana parser,
    func_ov016_020f24e8). A one-byte character that would be read on its own is given SPACER
    (no ink) as a partner; an accent takes the following character as its partner, since the
    parser copies that second byte unchanged."""
    spacer = ACCENTS[SPACER]
    seq = list(codes(data))
    buf = bytearray()
    pos, n = 0, len(seq)
    while pos < n:
        c = seq[pos]
        nxt = seq[pos + 1] if pos + 1 < n else None
        pos += 1
        if c > 0xFF:
            buf += bytes((c >> 8, c & 0xFF))
        elif c == 0x0A:
            buf.append(c)  # newlines survive the parser on their own
        elif c == 0x25 and nxt is not None and 0x61 <= nxt <= 0x7A:
            buf += bytes((c, nxt))  # keep %s intact: sprintf runs before the parser
            pos += 1
        elif c < 0x80:
            buf += bytes((spacer, c))
        elif nxt is not None and nxt <= 0xFF:
            buf += bytes((c, nxt))
            pos += 1
        else:
            buf += bytes((c, spacer))
    return bytes(buf)


def subtitled(text: str, blog: bool = False) -> bytes:
    """A subtitle (movie/txt) for the furigana parser, written without SPACER.

    Subtitles add one pixel after every glyph (SPACER included) but centre the row without
    counting those pixels, as observed in the game, so SPACER would shift the row to the right.
    The fan translation's scheme is followed: a space is FAN_SPACE and takes the next one-byte
    character (half-width) as its partner; an accent takes the next one-byte character; every
    other letter is written full-width (two bytes). A space right after an accent stays a plain
    0x20, as the fan translation has it ("está no" is B2 20): writing FAN_SPACE there made a blog
    post lose its comment in the game, and keeping 0x20 reproduces the fan subtitles byte for byte.
    With blog=True, real newlines split rows and %s stays as two plain bytes, because the
    automatic posts substitute a name there (func_ov018_0211b288 copies a byte from 0x80 up
    together with the next, so a space or accent just before %s is paired with SPACER). A
    subtitle has a single row."""
    space = FAN_SPACE
    spacer = ACCENTS[SPACER]
    seq = [space if c == 0x20 else c for c in codes(encode(text))]
    n = len(seq)

    def name_at(j: int) -> bool:  # a blog "%s" placeholder starts at seq[j]
        return blog and j + 1 < n and seq[j] == 0x25 and seq[j + 1] == 0x73

    buf = bytearray()
    pos = 0
    while pos < n:
        c = seq[pos]
        if blog and c == 0x0A:
            buf.append(c)
            pos += 1
        elif name_at(pos):
            buf += b"%s"
            pos += 2
        elif c > 0xFF:
            buf += bytes((c >> 8, c & 0xFF))
            pos += 1
        elif c >= 0x80:
            # a space or an accent: the following one-byte character becomes its partner
            pos += 1
            partner = seq[pos] if pos < n else None
            if (partner is not None and partner <= 0xFF and not (blog and partner == 0x0A)
                    and not name_at(pos)):
                buf += bytes((c, 0x20 if (partner == space and c != space) else partner))
                pos += 1
            else:
                buf += bytes((c, spacer))
        else:
            full = encode(wide(chr(c)))
            if len(full) != 2:
                raise TextError(f"{chr(c)!r} has no full-width form")
            buf += full
            pos += 1
    return bytes(buf)


def table_bytes(text: str, form: str | None = None) -> bytes:
    """Bytes of a table string; the translation's \\n becomes a real newline."""
    text = text.replace("\\n", "\n")
    if form == WIDE:
        return encode(wide(text))
    if form == SUBTITLED or form == BLOG:
        return subtitled(text, form == BLOG)
    if form == PAIRED:
        return paired(encode(text))
    return encode(text)


def _rotate_right2(x: int) -> int:
    return ((x >> 2) | (x << 6)) & 0xFF


def _rotate_left2(x: int) -> int:
    return ((x << 2) | (x >> 6)) & 0xFF


def _swap_pass(buf: bytearray, dist: int, positions) -> None:
    for i in positions:
        buf[i], buf[i + dist] = buf[i + dist], buf[i]


def unscramble(rec: bytes) -> bytes:
    """An item.dat record in the form the game uses after loading it (func_020748c8)."""
    buf = bytearray(_rotate_right2(x ^ 0xAD) for x in rec)
    for dist, step in _SWAPS:
        _swap_pass(buf, dist, range(0, len(buf) - dist, step))
    return bytes(buf)


def scramble(rec: bytes) -> bytes:
    """Inverse of unscramble."""
    buf = bytearray(rec)
    for dist, step in _SWAPS[::-1]:
        _swap_pass(buf, dist, reversed(range(0, len(buf) - dist, step)))
    return bytes(_rotate_left2(x) ^ 0xAD for x in buf)


# --- event scripts ----------------------------------------------------------------------------

def ssd_records(d: bytes) -> list[tuple[int, int]]:
    """(offset, size) of every record in the data section of an SSD script."""
    if d[:4] != b"SSD\0":
        return []
    header = struct.unpack_from("<8I", d, 0)
    pos = 0x20 + header[4]
    stop = min(len(d), pos + header[5])
    found = []
    while pos + 4 <= stop:
        size = d[pos + 3]
        if size < 4:
            break
        found.append((pos, size))
        pos += size
    return found


def ssd_rewrite(d: bytes, new: dict[int, bytes]) -> bytes:
    """The script with new strings for some records (record offset -> string without NUL).

    A string longer than its record enlarges the record (4-byte aligned, at most 252 bytes) and
    shifts the records that follow. The code addresses records by id rather than position, so the
    only header fields to update are word 2 (file size) and word 5 (data size), which is also
    what the fan translation did."""
    header = list(struct.unpack_from("<8I", d, 0))
    data_start = 0x20 + header[4]
    records = ssd_records(d)
    data_end = sum(records[-1]) if records else data_start
    rebuilt = bytearray()
    for pos, size in records:
        if pos not in new:
            rebuilt += d[pos:pos + size]
            continue
        payload = new[pos] + b"\0"
        grown = max(size, (len(payload) + 4 + 3) // 4 * 4)
        if grown > 252:
            raise TextError(f"a string of {len(new[pos])} bytes does not fit in a record of the script")
        rebuilt += d[pos:pos + 3]
        rebuilt.append(grown)
        rebuilt += payload
        rebuilt += bytes(grown - 4 - len(payload))
    header[5] += len(rebuilt) - (data_end - data_start)
    body = d[:data_start] + bytes(rebuilt) + d[data_end:]
    header[2] = len(body)
    return struct.pack("<8I", *header) + body[0x20:]


def ssd_string(d: bytes, at: int, size: int) -> bytes:
    """The string payload of a record, without its NUL."""
    payload = d[at + 4:at + size]
    end = payload.find(b"\0")
    return payload if end < 0 else payload[:end]


_POINTER = re.compile(rb"@(\d+),(\d+)")


def ssd_refs(d: bytes) -> dict[int, int]:
    """The "@offset,length" pointers of a script: line offset in its evet entry -> length."""
    refs = {}
    for pos, size in ssd_records(d):
        m = _POINTER.fullmatch(ssd_string(d, pos, size))
        if m is not None:
            refs[int(m.group(1))] = int(m.group(2))
    return refs


DEBUG_PRINT = 0x3070  # opcode whose string only reaches the debug log ("■試合終了")


def ssd_opcodes(d: bytes) -> dict[bytes, int]:
    """Instruction id (first 2 bytes of its records) -> opcode, for an SSD script."""
    if d[:4] != b"SSD\0":
        return {}
    (code_size,) = struct.unpack_from("<I", d, 16)
    code = d[0x20:0x20 + code_size]
    table: dict[bytes, int] = {}
    pos = 0
    while pos + 6 <= len(code):
        size, op = struct.unpack_from("<HH", code, pos + 2)
        if size < 4:
            break
        ident = code[pos:pos + 2]
        if ident not in table:
            table[ident] = op
        pos += size
    return table


OBJECTIVE_OPS = {0x2019, 0x201A, 0x201C, 0x201D, 0x2024}  # their record 3 holds the objective


def ssd_objectives(d: bytes) -> set[int]:
    """Offsets of the records holding an objective (record 3 of one of OBJECTIVE_OPS)."""
    idents = {ident for ident, op in ssd_opcodes(d).items() if op in OBJECTIVE_OPS}
    return {pos for pos, _ in ssd_records(d) if d[pos + 2] == 3 and d[pos:pos + 2] in idents}


def objective_layout(text: str, font: "Font") -> list[tuple[int, int, int]]:
    """Where the game puts each character of an objective: (sprite, x, width). A character that
    does not open a sprite is preceded by a 1 px gap; one that would overflow the 64 px of its
    sprite opens the next sprite instead."""
    placed = []
    sprite, end = 0, 0
    for ch in text:
        width = font.measure(ch) - 1
        x = end + 1 if end else 0
        if x + width > OBJECTIVE_WIDTH:
            sprite, x = sprite + 1, 0
        placed.append((sprite, x, width))
        end = x + width
    return placed


def objective_scan(text: str, font: "Font") -> tuple[int | None, int]:
    """Check an objective's layout: (index of the first misplaced character or None, number of
    touching letters inside words). Misplaced means overlapping glyphs on screen, less than 4 px
    between two words, or a fifth sprite."""
    touching = 0
    last_end = None  # right edge of the previous glyph, in screen pixels
    after_space = False
    for idx, (ch, (sprite, x, width)) in enumerate(zip(text, objective_layout(text, font))):
        if sprite >= OBJECTIVE_PARTS:
            return idx, touching
        if ch in (" ", SPACER, "　"):
            if ch != SPACER:
                after_space = True
            continue
        left = sprite * OBJECTIVE_STEP + x
        if last_end is not None:
            gap = left - last_end
            if gap < 0 or (after_space and gap < 4):
                return idx, touching
            if gap == 0:
                touching += 1
        last_end = left + width
        after_space = False
    return None, touching


def objective_cost(text: str, font: "Font") -> int | None:
    """How many letters touch in an objective's layout, or None when the layout is wrong."""
    bad, touching = objective_scan(text, font)
    if bad is not None or not text:
        return None
    return touching


@functools.lru_cache(maxsize=None)
def _objective_fit(text: str, font: "Font") -> str | None:
    def progress(candidate: str) -> tuple[int, int]:
        # (visible characters laid out before the first error, plus one if there is none; touching)
        bad, touching = objective_scan(candidate, font)
        good = candidate if bad is None else candidate[:bad]
        return len(good.replace(SPACER, "")) + (1 if bad is None else 0), touching

    goal = len(text) + 1
    while True:
        reached = progress(text)[0]
        if reached >= goal:
            return text
        spots = sorted({i + d for i, ch in enumerate(text) if ch == " " for d in (0, 1)})
        choice = None
        for spot in spots:
            if len(text[:spot].replace(SPACER, "")) > reached:
                break
            for count in range(1, 2 * OBJECTIVE_STEP):
                candidate = text[:spot] + SPACER * count + text[spot:]
                got, touching = progress(candidate)
                if got <= reached:
                    continue
                rank = (-min(got, reached + 12), count + 4 * touching)
                if choice is None or rank < choice[0]:
                    choice = (rank, candidate)
                break
        if choice is None:
            return None
        text = choice[1]


def objective_fit(text: str, font: "Font") -> str | None:
    """The objective with SPACER blanks (1 px each) inserted next to its spaces wherever
    objective_scan needs them, using the fewest pixels (touching letters weigh 4); None when no
    placement works. Blanks inserted before a space may push that space to the start of the next
    sprite, where it still separates words (a SPACER there does not)."""
    return _objective_fit(text.replace(SPACER, ""), font)


def _font_blocks(nftr: bytes, first_offset: int, tail: str):
    """Walk a chain of NFTR blocks (CWDH or CMAP): yield (block offset - 8, unpacked header)."""
    pos = first_offset - 8
    while pos:
        fields = struct.unpack_from(tail, nftr, pos + 8)
        yield pos, fields
        nxt = fields[-1]
        pos = nxt - 8 if nxt else 0


def fit_font(nftr: bytes) -> bytes:
    """The font with SPACER made zero-width (no ink; the game draws 1 px after each glyph) and
    the fan translation's space restored to its original metrics (version 1.3 had zeroed it,
    which removed the spaces from its subtitles)."""
    font = Font(nftr)
    patched = bytearray(nftr)
    metrics = {font.glyph[ACCENTS[SPACER]]: bytes(3), font.glyph[FAN_SPACE]: FAN_SPACE_WIDTHS}
    (finf,) = struct.unpack_from("<H", nftr, 0x0C)
    (cwdh,) = struct.unpack_from("<I", nftr, finf + 0x14)
    for pos, (first, last, _) in _font_blocks(nftr, cwdh, "<HHI"):
        for glyph, value in metrics.items():
            if first <= glyph <= last:
                at = pos + 0x10 + 3 * (glyph - first)
                patched[at:at + 3] = value
    return bytes(patched)


# --- text lists -----------------------------------------------------------------------------

def text_records(d: bytes) -> list[tuple[int, int]]:
    """(offset, size) of the [u32 BE size][text] records of a text list."""
    found = []
    pos = 0
    while pos + 4 <= len(d):
        (size,) = struct.unpack_from(">I", d, pos)
        if size < 4 or size % 4 or pos + size > len(d):
            break
        found.append((pos, size))
        pos += size
    return found


def subtitle_records(d: bytes) -> list[tuple[int, int, int]]:
    """The subtitles of a movie (movie/txt/*.dat): records [u32 first frame][u32 last frame]
    [u32 size][text, NUL, padding to 4] until a first frame of 0xFFFFFFFF.
    Returns (record offset, record size, text offset) for each."""
    found = []
    pos = 0
    while pos + 12 <= len(d):
        first, _, size = struct.unpack_from("<III", d, pos)
        if first == 0xFFFFFFFF:
            break
        if size % 4 or pos + 12 + size > len(d):
            raise TextError(f"subtitle record at {pos:#x} runs past the file")
        found.append((pos, 12 + size, pos + 12))
        pos += 12 + size
    return found


def subtitle_file(d: bytes, texts: dict[int, bytes]) -> bytes:
    """The subtitle file with some texts replaced (record number -> bytes without NUL); frame
    numbers and the terminator are kept."""
    records = subtitle_records(d)
    out = bytearray()
    for number, (pos, size, _) in enumerate(records):
        if number in texts:
            payload = texts[number] + b"\0"
            payload += bytes(-len(payload) % 4)
            out += d[pos:pos + 8] + struct.pack("<I", len(payload)) + payload
        else:
            out += d[pos:pos + size]
    tail = records[-1][0] + records[-1][1] if records else 0
    return bytes(out + d[tail:])


def lines(d: bytes) -> list[tuple[int, int, bytes]]:
    """The lines of a text list: (text offset, end of its span, raw text with its markers)."""
    records = text_records(d)
    found = []
    k = 0
    while k < len(records):
        pos, size = records[k]
        raw = d[pos + 4:pos + size].split(b"\0", 1)[0]
        following = k + 1 + len(FURIGANA.findall(raw))
        span_end = records[following][0] if following < len(records) else len(d)
        found.append((pos + 4, span_end, raw))
        k = following
    return found


# --- font and dialogue box ---------------------------------------------------------------------

class Font:
    """Advance widths of an NFTR font: glyph width plus the 1 px the game adds after it."""

    def __init__(self, nftr: bytes):
        if nftr[:4] not in (b"RTFN", b"NFTR"):
            raise TextError("not an NFTR font")
        (finf,) = struct.unpack_from("<H", nftr, 0x0C)
        _, cwdh, cmap = struct.unpack_from("<III", nftr, finf + 0x10)
        self.glyph: dict[int, int] = {}
        for pos, (first, last, kind, _, _) in _font_blocks(nftr, cmap, "<HHHHI"):
            self._read_cmap(nftr, pos + 0x14, first, last, kind)
        self.width: dict[int, int] = {}
        for pos, (first, last, _) in _font_blocks(nftr, cwdh, "<HHI"):
            for k in range(last - first + 1):
                self.width[first + k] = nftr[pos + 0x10 + 3 * k + 2]

    def _read_cmap(self, nftr: bytes, data: int, first: int, last: int, kind: int) -> None:
        if kind == 0:
            (base,) = struct.unpack_from("<H", nftr, data)
            for code in range(first, last + 1):
                self.glyph[code] = base + code - first
        elif kind == 1:
            for k in range(last - first + 1):
                (g,) = struct.unpack_from("<H", nftr, data + 2 * k)
                if g != 0xFFFF:
                    self.glyph[first + k] = g
        else:
            (count,) = struct.unpack_from("<H", nftr, data)
            for k in range(count):
                code, g = struct.unpack_from("<HH", nftr, data + 2 + 4 * k)
                self.glyph[code] = g

    def advance(self, code: int) -> int:
        """Pixels the game moves after drawing a character (12 for an unmapped one)."""
        g = self.glyph.get(code)
        if g is None:
            return 12
        return self.width.get(g, 11) + 1

    def measure(self, s: str, gap: int = 1) -> int:
        """Width of a row in pixels, gap being the spacing the drawer adds after each glyph
        (advance() already counts 1)."""
        return sum(self.advance(c) - 1 + gap for c in codes(encode(s)))

    def wrap(self, row: str) -> list[str]:
        """The game's word wrap: a word that overflows moves, with its space, to a new row."""
        rows = [""]
        for idx, word in enumerate(row.split(" ")):
            joined = rows[-1] + " " + word if idx else rows[-1] + word
            if rows[-1] and self.measure(joined) > BOX_WIDTH:
                rows.append(" " + word)
            else:
                rows[-1] = joined
        return rows


def problems(source: bytes, text: str, capacity: int, font: Font, table: tuple | None = None) -> list[str]:
    """Reasons a translated line does not fit where the original was. For a table string,
    table = (rows, width[, form[, gap between letters]]); the game does not wrap those, so each
    row has to fit as written."""
    found = []
    if JAPANESE.search(text):
        found.append("still has Japanese")
    form = table[2] if table and len(table) > 2 else None
    try:
        data = table_bytes(text, form) if table else encode(text)
    except TextError as e:
        found.append(str(e))
        return found
    if len(data) > capacity:
        found.append(f"{len(data)} bytes, room for {capacity}")
    if table:
        max_rows, max_width = table[0], table[1]
        rows = text.split("\\n")
        if len(rows) > max_rows:
            found.append(f"{len(rows)} rows (the table's strings have up to {max_rows})")
        if "\\f" in text or "[" in text:
            found.append("\\f or [ (furigana) in a table string")
        if len(table) > 3:
            gap = table[3]
        else:
            gap = 0 if form == PAIRED else 1
        for row in rows:
            if form in (SUBTITLED, BLOG):  # measure what is drawn: full-width letters, FAN_SPACE
                drawn = list(codes(subtitled(row, form == BLOG)))
                px = sum(font.advance(c) - 1 + gap for c in drawn)
                absent = {decode(c.to_bytes(2 if c > 0xFF else 1, "big")) for c in drawn if c not in font.glyph}
                if absent:
                    found.append(f"not in the font: {' '.join(sorted(absent))}")
            else:
                px = font.measure(wide(row) if form == WIDE else row, gap)
            if px > max_width:
                found.append(f"row of {px} px (the table's widest is {max_width}): {row[:40]}")
    else:
        for page in text.split("\\f"):
            rows_needed = sum(len(font.wrap(row)) for row in page.split("\\n"))
            if rows_needed > BOX_ROWS:
                found.append(f"{rows_needed} rows in a box (the game shows {BOX_ROWS})")
    if source.count(b"%s") != data.count(b"%s"):
        found.append("%s missing or extra")
    return found
