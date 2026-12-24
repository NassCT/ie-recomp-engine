"""Finds the words written in the games' pictures (« Retour » on a button) for runtime/src/word_pictures.inc.

    python3 tools/image.py export GAME.nds WORK PICTURES --retail     the pictures of a game
    python3 tools/word_pictures.py sheet PICTURES OUT.png [START]     what may be words, not in the table: numbered,
                                                                      the game's over the engine's
    python3 tools/word_pictures.py add PICTURES 3,7-12                those are

The table only has a number per word, made of its shape: nothing of the games. Look at each before adding it, and keep
PICTURES and OUT.png out of the repository."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "runtime" / "src"
TABLE = SRC / "word_pictures.inc"
ZOOM = 8
HEAD = struct.Struct("<6iQ")  # x, y, w, h, known, colour; key


def light(colour):
    return (colour & 31) * 3 + (colour >> 5 & 31) * 6 + (colour >> 10 & 31)


def engine(mode, images):
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "word_pictures"
        subprocess.run(["c++", "-std=c++20", "-O2", "-I", SRC, ROOT / "tools" / "word_pictures.cpp", SRC / "word_picture.cpp",
                        SRC / "traced_letter.cpp", "-o", exe], check=True)
        data = b"".join(struct.pack("<2i", *i.size) + i.tobytes() for i in images)
        out = subprocess.run([exe, mode], input=data, stdout=subprocess.PIPE, check=True).stdout
    at, found = 0, []
    for image in images:
        count, = struct.unpack_from("<i", out, at)
        at += 4
        words = [HEAD.unpack_from(out, at + i * HEAD.size) for i in range(count)]
        at += count * HEAD.size
        big = None
        if mode != "find":
            size = image.width * ZOOM * image.height * ZOOM * 4
            big = out[at:at + size]
            at += size
        found.append((words, big))
    return found


def shared(a, b):
    w = min(a[0] + a[2], b[0] + b[2]) - max(a[0], b[0])
    h = min(a[1] + a[3], b[1] + b[3]) - max(a[1], b[1])
    return max(w, 0) * max(h, 0)


def candidates(folder):
    """The lightest of the shapes at each place (the others are its shadow or its outline), once each."""
    from PIL import Image
    files = sorted(Path(folder).rglob("*.png"))
    images = [Image.open(f).convert("RGBA") for f in files]
    out = {}
    for image, (words, _) in zip(images, engine("find", images)):
        groups = []
        for word in sorted(words, key=lambda w: -w[2] * w[3]):
            for group in groups:
                first = group[0]
                if shared(word, first) > min(word[2] * word[3], first[2] * first[3]) / 2:
                    group.append(word)
                    break
            else:
                groups.append([word])
        for group in groups:
            if any(w[4] for w in group):
                continue
            largest = group[0][2] * group[0][3]
            best = max((w for w in group if w[2] * w[3] > largest * 0.45), key=lambda w: light(w[5]))
            out.setdefault(best[6], (image, best))
    return sorted(out.items(), key=lambda item: (item[1][1][3], item[1][1][2], item[0]))


def sheet(folder, out, start):
    from PIL import Image, ImageDraw
    room, zoom, width, height = 3, 2, 1500, 1500
    page = Image.new("RGB", (width, height), (90, 0, 90))
    pen = ImageDraw.Draw(page)
    x = y = row = 0
    found = candidates(folder)
    crops = [image.crop((left - room, top - room, left + w + room, top + h + room))
             for _, (image, (left, top, w, h, *_)) in found[start:start + 400]]
    for n, (crop, (_, big)) in enumerate(zip(crops, engine("all", crops)), start):
        ours = bytearray()
        for i in range(0, len(big), 4):
            ours += bytes((big[i] << 3, big[i + 1] << 3, big[i + 2] << 3, 255 if big[i + 3] else 0))
        size = (crop.width * zoom, crop.height * zoom)
        if x + size[0] > width:
            x, y, row = 0, y + row + 4, 0
        if y + size[1] * 2 + 12 > height:
            print(f"next: {n} of {len(found)}")
            break
        pen.text((x, y), str(n), fill="yellow")
        page.paste(crop.resize(size, 0), (x, y + 11), crop.resize(size, 0))
        drawn = Image.frombytes("RGBA", (crop.width * ZOOM, crop.height * ZOOM), bytes(ours)).resize(size, Image.BOX)
        page.paste(drawn, (x, y + 12 + size[1]), drawn)
        x += max(size[0], 22) + 4
        row = max(row, size[1] * 2 + 12)
    page.save(out)


def add(folder, which):
    chosen = set()
    for part in which.split(","):
        first, _, last = part.partition("-")
        chosen |= set(range(int(first), int(last or first) + 1))
    keys = {int(line.strip().rstrip("ul,"), 16) for line in TABLE.read_text(encoding="utf-8").splitlines() if line.strip()}
    keys |= {key for n, (key, _) in enumerate(candidates(folder)) if n in chosen}
    TABLE.write_text("".join(f"0x{key:016X}ull,\n" for key in sorted(keys)), encoding="utf-8")
    print(f"{len(keys)} words")


if __name__ == "__main__":
    if len(sys.argv) >= 4 and sys.argv[1] == "sheet":
        sheet(sys.argv[2], sys.argv[3], int(sys.argv[4]) if len(sys.argv) > 4 else 0)
    elif len(sys.argv) == 4 and sys.argv[1] == "add":
        add(sys.argv[2], sys.argv[3])
    else:
        sys.exit(__doc__)
