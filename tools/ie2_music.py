#!/usr/bin/env python3
"""The names of the music of IE1 and IE2, for music mods (music/<name>.wav, docs/modding/MODS.md "Music").

  python3 tools/ie2_music.py list build/ie2firestorm.pak        # or the .nds: IE1, IE2 Fire or IE2 Ice
  python3 tools/ie2_music.py compare fire.nds ice.nds           # what differs between two cartridges

Lists each track a music mod can replace, from the player's own game:
  sequence  a track played note by note by the game's sequencer: a sequence ("smdl", <name>.SMD)
            and its wave bank ("swdl", <name>.SWD) of the same name. IE2 keeps them in
            data_iz/sound/fr/sound.pkb (16-byte index records in sound.pkh: hash, offset, size,
            0; each entry a bundle: 16-byte header, the sequence, its bank); IE1 in
            data_iz/sound/fr/sound.pb (32-byte index records in sound.ph: the file name, 24
            bytes, offset and size; each entry one file: M01.SMD, M01.SWD, 2D_000.SED...)
  stream    a .SAD file of data_iz/sound/fr/ ("sadl" header): its loop flag (0x31), channels
            (0x32), rate (0x33: 4 for 32728 Hz, 2 for 16364 Hz) and its length, from its size
            (IMA-ADPCM, or Procyon ADPCM when 0x33 & 0xF0 is 0xB0: 30 samples per 16 bytes)
with the title IE2's music player (Collection) gives it, from data_iz/logic/fr/bgm_collection.bin
(144 bytes a track: the name, then the title at 16; IE1 has no music player, so no titles).
European cartridges keep the same files in data_iz/sound/en/ and data_iz/logic/en/.

The game finds a track by the name of its wave bank or stream file, so a mod's music/M207.wav
plays wherever a cartridge plays M207, whatever its version. `compare` lists the tracks only one
of two cartridges has, and those whose data differ. The lists are made from the player's own
game: keep them to yourself.
"""

import argparse
import hashlib
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod as modtool  # noqa: E402

SOUND = "data_iz/sound/fr"
RATES = {4: 32728, 2: 16364}
GAMES = {"YEE": "IE1", "BEE": "IE2 Fire", "BEB": "IE2 Ice"}  # the game code's first three letters


def sequence_data(pkh: bytes, pkb: bytes) -> dict[str, bytes]:
    """IE2's sequenced tracks: name -> the bytes of its sound.pkb bundle (sequence and bank)."""
    out = {}
    for pos in range(0, len(pkh) - 15, 16):
        _, offset, size, _ = struct.unpack_from("<4I", pkh, pos)
        entry = pkb[offset:offset + size]
        if len(entry) < 0x40:
            continue
        first = struct.unpack_from("<I", entry, 0)[0]
        if first + 0x30 > len(entry) or entry[first:first + 4] != b"smdl":
            continue
        name = entry[first + 0x20:first + 0x30].split(b"\0")[0].decode("ascii", "replace")
        out.setdefault(name.rsplit(".", 1)[0], entry)
    return out


def sequences(pkh: bytes, pkb: bytes) -> list[str]:
    """Names of the sequenced tracks of IE2's sound.pkb."""
    return sorted(sequence_data(pkh, pkb))


def ph_files(ph: bytes, pb: bytes) -> dict[str, bytes]:
    """IE1's sound.pb files by name (sound.ph: 32-byte records, the name in 24 bytes, offset, size)."""
    out = {}
    for pos in range(0, len(ph) - 31, 32):
        name = ph[pos:pos + 24].split(b"\0")[0].decode("ascii", "replace")
        offset, size = struct.unpack_from("<II", ph, pos + 24)
        if name and offset + size <= len(pb):
            out[name] = pb[offset:offset + size]
    return out


def ph_sequences(ph: bytes, pb: bytes) -> dict[str, bytes]:
    """IE1's sequenced tracks: a "smdl" <name>.SMD with a "swdl" <name>.SWD -> the bytes of both."""
    files = ph_files(ph, pb)
    out = {}
    for name, data in files.items():
        stem, _, ext = name.rpartition(".")
        bank = files.get(stem + ".SWD")
        if ext.upper() == "SMD" and data[:4] == b"smdl" and bank and bank[:4] == b"swdl":
            out[stem] = data + bank
    return out


def stream(sad: bytes) -> dict | None:
    """What the header of a .SAD file says: loop, channels, rate, length in seconds."""
    if len(sad) < 0x100 or sad[:4] != b"sadl":
        return None
    channels = max(1, sad[0x32])
    rate = RATES.get(sad[0x33] & 6, 32728)
    data = len(sad) - 0x100
    per_channel = data // channels
    samples = per_channel // 16 * 30 if sad[0x33] & 0xF0 == 0xB0 else per_channel * 2
    return {"loops": sad[0x31] != 0, "channels": channels, "rate": rate, "seconds": samples / rate}


def titles(collection: bytes, decode) -> dict[str, str]:
    """The music player's title of each track name (lower case)."""
    out = {}
    for pos in range(0, len(collection) - 143, 144):
        name = collection[pos:pos + 16].split(b"\0")[0].decode("ascii", "replace").lower()
        if name:
            out[name] = decode(collection[pos + 16:pos + 144])
    return out


def tracks(image: Path) -> tuple[str, list[dict]]:
    """The cartridge ("IE2 Ice (BEBF)") and its tracks: name, kind, what, title, digest (of the data)."""
    rom = modtool.load_image(image)
    ids = modtool.file_ids(rom)

    def get(path: str) -> bytes | None:
        fid = ids.get(path.lower())
        return rom.file_data(fid) if fid is not None else None

    code = rom.header.game_code
    game = f"{GAMES.get(code[:3], '?')} ({code})"
    found = sorted(path for path in ids if path.startswith("data_iz/sound/") and path.endswith(("/sound.pkh", "/sound.ph")))
    sound = found[0].rsplit("/", 1)[0] if found else SOUND  # data_iz/sound/fr, en on European cartridges...
    collection = get(f"data_iz/logic/{sound.rsplit('/', 1)[1]}/bgm_collection.bin")
    pkh, pkb = get(f"{sound}/sound.pkh"), get(f"{sound}/sound.pkb")
    ph, pb = get(f"{sound}/sound.ph"), get(f"{sound}/sound.pb")
    if pkh is not None and pkb is not None:
        seqs = sequence_data(pkh, pkb)
    elif ph is not None and pb is not None:
        seqs = ph_sequences(ph, pb)
    else:
        raise SystemExit(f"error: no data_iz/sound/<language>/sound.pkh (IE2) or sound.ph (IE1) in {image}")
    try:
        import ie2_data
        decode = ie2_data.decode
    except Exception:  # the titles in plain ASCII then
        def decode(b: bytes) -> str:
            return b.split(b"\0")[0].decode("latin-1")
    named = titles(collection, decode) if collection else {}

    def digest(b: bytes) -> str:
        return hashlib.sha1(b).hexdigest()[:12]
    rows = [{"name": name, "kind": "sequence", "what": "", "title": named.get(name.lower(), ""), "digest": digest(data)}
            for name, data in sorted(seqs.items())]
    prefix = sound + "/"
    for path, fid in sorted(rom.files()):
        if path.lower().startswith(prefix) and path.lower().endswith(".sad"):
            data = rom.file_data(fid)
            info = stream(data)
            if info is None:
                continue
            what = (f"{info['seconds']:.1f} s, {info['channels']} ch, {info['rate']} Hz"
                    + (", loops" if info["loops"] else ""))
            name = path.rsplit("/", 1)[1][:-4]
            rows.append({"name": name, "kind": "stream", "what": what, "title": named.get(name.lower(), ""),
                         "digest": digest(data)})
    return game, rows


def compare(a: list[dict], b: list[dict]) -> dict[str, list[str]]:
    """Track names only in a, only in b, and in both with other data (in lower case, as mods name them)."""
    da = {r["name"].lower(): r for r in a}
    db = {r["name"].lower(): r for r in b}
    return {"only_first": sorted(da[k]["name"] for k in da.keys() - db.keys()),
            "only_second": sorted(db[k]["name"] for k in db.keys() - da.keys()),
            "different": sorted(da[k]["name"] for k in da.keys() & db.keys() if da[k]["digest"] != db[k]["digest"])}


def cmd_list(args) -> int:
    game, rows = tracks(args.image)
    print(f"# {game}")
    for r in rows:
        print(f"{r['name']:12} {r['kind']:8} {r['what']:34} {r['title']}".rstrip())
    print(f"{sum(r['kind'] == 'sequence' for r in rows)} sequenced tracks, {sum(r['kind'] == 'stream' for r in rows)}"
          " streams: a mod replaces one with music/<name>.wav")
    return 0


def cmd_compare(args) -> int:
    (ga, a), (gb, b) = tracks(args.first), tracks(args.second)
    diff = compare(a, b)
    print(f"{ga}: {len(a)} tracks; {gb}: {len(b)} tracks")
    for key, label in (("only_first", f"only in {ga}"), ("only_second", f"only in {gb}"),
                       ("different", "in both, other data")):
        names = diff[key]
        print(f"{label}: {len(names)}" + (": " + " ".join(names) if names else ""))
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    lst = sub.add_parser("list", help="the tracks a music mod can replace, with their names")
    lst.add_argument("image", type=Path, help="the game: ie2firestorm.pak or the .nds")
    cmp = sub.add_parser("compare", help="the tracks only one of two cartridges has, or with other data")
    cmp.add_argument("first", type=Path)
    cmp.add_argument("second", type=Path)
    args = ap.parse_args()
    return cmd_list(args) if args.cmd == "list" else cmd_compare(args)


if __name__ == "__main__":
    sys.exit(main())
