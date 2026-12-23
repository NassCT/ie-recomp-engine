#!/usr/bin/env python3
"""IE1's and IE2's places as JSON: maps, exits, chests, training spots, characters, friendly match routes.

  python3 tools/ie_world.py export build/ie2fr.pak world.json      # or the .nds; IE1: build/ie1.pak
  python3 tools/ie_world.py path build/ie2fr.pak mr16b01 mr16b40   # the maps to cross, exit by exit

Read from the player's own game (docs/modding/WORLD.md has the formats); nothing is written to it. The JSON
holds the game's item and character names: keep it to yourself, as the other exports. tools/bot/world.py uses the
same reader to walk the bot from map to map. Checked in the game (French cartridges): the exits, the chests'
places and items, the characters' places.
"""
import argparse
import collections
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie1_data  # noqa: E402
import ie2_data  # noqa: E402
import mod as modtool  # noqa: E402
from ie2_text import unpacked  # noqa: E402
from ntr.games import language, localize  # noqa: E402
from ntr.text import read_pack  # noqa: E402

FIXED = 2  # an argument of a script record that is a 20.12 number
MAP_NAME, EXIT, AREA, AREA_USE, PLACE_CHARACTER = 0x400A, 0x4027, 0x4020, 0x4021, 0x305A
CHEST, DOOR, TRAVEL, TRAINING = 4, 6, 10, 16  # the first argument of AREA_USE
CHARACTER_LAYER = {"ie1": (91000000, 98000000), "ie2": (21000000, 26000000)}  # story chapters, side events, map layers
# clearcondition.dat, by its line: who may play a friendly match ("" anybody)
CONDITIONS = ("", "wind", "wood", "fire", "earth", "girls", "boys", "level<=35", "level<=50", "no shoot technique",
              "no keeper technique", "two consoles")


def records(d: bytes):
    """(index, opcode, [(type, value)]) for every record of an SSD script; FIXED values as numbers."""
    if d[:4] != b"SSD\0":
        raise ValueError("not a script")
    pos, end = 0x20, 0x20 + struct.unpack_from("<I", d, 0x10)[0]
    while pos + 8 <= min(end, len(d)):
        index, size, op, n, _ = struct.unpack_from("<HHHBB", d, pos)
        if size < 8 or pos + size > len(d):
            raise ValueError(f"bad record at 0x{pos:x}")
        types = [(d[pos + 8 + j // 2] >> (4 * (j % 2))) & 15 for j in range(n)]
        at = pos + 8 + ((n + 1) // 2 + 3) // 4 * 4
        args = []
        for t in types:
            if at + 4 > pos + size:
                break
            v = struct.unpack_from("<i", d, at)[0]
            args.append((t, v / 4096 if t == FIXED else v))
            at += 4
        yield index, op, args
        pos += size


def strings(d: bytes) -> dict[tuple[int, int], str]:
    """The strings after the records: (record index, place of the argument in the record / 4) -> text."""
    start, best = 0x20 + struct.unpack_from("<I", d, 0x10)[0], {}
    for head, form in ((8, "<HHHH"), (4, "<HBB")):  # (the Japanese IE1 of 2008 has the shorter header)
        pos, out = start, {}
        while pos + head <= len(d):
            index, arg, size = struct.unpack_from(form, d, pos)[:3]
            if size < head or pos + size > len(d):
                break
            out[index, arg] = d[pos + head:pos + size].split(b"\0")[0].decode("latin1")
            pos += size
        if pos == len(d):
            return out
        best = best or out
    return best


def map_name(number: int) -> str:
    """The name of a map from its number in IE2's packs (8302: mr02b02, 9001: mr02i01)."""
    region, k = divmod(number - 1100, 3600)
    return f"mr{region:02d}{'b' if k < 700 else 'i'}{k % 700:02d}"


def read_map(d: bytes) -> tuple[str, dict]:
    """A .mbld script: its map's name, exits and areas."""
    names, name, exits, areas, box = strings(d), "", [], [], None
    text = lambda i: next((s for (k, _), s in names.items() if k == i), "")  # noqa: E731
    r1 = lambda *v: [round(x, 2) for x in v]  # noqa: E731
    for i, op, args in records(d):
        v = [x for _, x in args]
        if op == MAP_NAME:
            name = text(i)
        elif op == EXIT:
            exits.append({"to": text(i), "at": r1(*v[0:3]), "size": r1(*v[3:6]), "arrive": r1(*v[11:14])})
        elif op == AREA:
            box = v
        elif op == AREA_USE and box:
            if v[0] == DOOR and text(i):
                exits.append({"to": text(i), "at": r1(*box[1:4]), "size": r1(*box[4:7]), "arrive": r1(*v[7:10]), "door": True})
            areas.append({"use": v, "at": r1(*box[1:4]), "size": r1(*box[4:7])})
            box = None
    return name, {"exits": exits, "areas": areas}


def chests(objects: bytes, table: bytes) -> list[dict]:
    """The chests of a map's object file: number in the map, id in treasurebox.dat, item and count."""
    out = []
    for i in range(struct.unpack_from("<I", objects, 0)[0]):
        r = objects[16 + 56 * i:72 + 56 * i]
        if len(r) == 56 and r[1] == 3:
            box = struct.unpack_from("<I", r, 40)[0]
            item, count = struct.unpack_from("<2H", table, 16 * box)  # numbered from 1, after a 16-byte header
            out.append({"n": r[0], "id": box, "item": item, "count": count})
    return out


def route(d: bytes, size: int) -> list[dict]:
    """A PracticeGame*.dat: the friendly matches of one organiser and the chests at the ends, with their links."""
    out = []
    for o in range(0, len(d) - size + 1, size):
        r = d[o:o + size]
        kind, ident, x, y, _, ref = struct.unpack_from("<6h", r, 0)
        if kind == -1:
            continue
        match, *links = struct.unpack_from("<5h", r, size - 12)
        what = {0: "start", 1: "match", 2: "chest"}.get(kind & 255, "?")
        node = {"n": o // size, "kind": what, "links": [k for k in links if k >= 0]}
        if what == "match":
            node |= {"team": ref, "match": match, "condition": r[-1]}
        elif what == "chest":
            node["reward"] = ref
        out.append(node)
    return out


class World:
    def __init__(self, image: Path):
        self.rom = modtool.load_image(image)
        self.code = self.rom.header.game_code
        self.game = "ie1" if self.code.startswith("YEE") else "ie2"
        self.lang = language(self.code)
        self.files = modtool.file_ids(self.rom)
        self.maps = dict(read_map(d) for d in self.map_scripts())
        self.maps.pop("", None)

    def get(self, rel: str) -> bytes:
        data = modtool.original(self.rom, "files/" + localize(rel, self.lang))
        if data is None:
            raise SystemExit(f"error: {rel} is not in the game")
        return data

    def pack(self, rel: str) -> list[tuple[int, bytes]]:
        return read_pack(self.get(rel + ".pkh"), self.get(rel + ".pkb"))

    def script(self, d: bytes) -> bytes:
        return d if d[:4] == b"SSD\0" else unpacked(d)

    def map_scripts(self) -> list[bytes]:
        if self.game == "ie1":
            folder = "files/" + ("data_iz/script" if self.lang == "ja" else localize("data_iz/script/fr", self.lang))
            names = sorted(f for f in self.files if f.startswith((folder + "/mr", folder[6:] + "/mr")) and f.endswith(".mbld"))
            scripts = [self.get(n.removeprefix("files/")) for n in names]
            return [d for d in scripts if d[:4] == b"SSD\0"]  # (the Japanese cartridge keeps a few empty ones)
        return [self.script(d) for _, d in self.pack("data_iz/script/fr/mr_mbld")]

    def objects(self) -> dict[str, bytes]:
        if self.game == "ie1":
            names = [f for f in self.files if f.endswith("obj.dat") and "/script/mr" in f]
            return {n.split("/")[-1][:7]: self.get(n.removeprefix("files/")) for n in names}
        return {map_name(k): self.script_or_raw(d) for k, d in self.pack("data_iz/script/mrobj")}

    @staticmethod
    def script_or_raw(d: bytes) -> bytes:
        return d if len(d) % 56 == 16 else unpacked(d)

    def path(self, start: str, end: str) -> list[str]:
        """The shortest list of maps from start to end through the exits, [] when there is none."""
        queue, seen = collections.deque([[start]]), {start}
        while queue:
            way = queue.popleft()
            if way[-1] == end:
                return way
            for e in self.maps.get(way[-1], {"exits": []})["exits"]:
                if e["to"] not in seen:
                    seen.add(e["to"])
                    queue.append(way + [e["to"]])
        return []

    def characters(self) -> list[dict]:
        """Where the scripts place characters (uid, script, x, z); the conditions are in the script."""
        low, high = CHARACTER_LAYER[self.game]
        out, seen = [], set()
        for k, d in self.pack("data_iz/script/" + ("eve" if self.game == "ie1" else "fr/eve")):
            if not low <= k < high:
                continue
            for _, op, a in records(self.script(d)):
                if op == PLACE_CHARACTER and len(a) >= 5 and a[0][0] == 1 and [t for t, _ in a[2:5]] == [FIXED] * 3:
                    key = (k, a[0][1], round(a[2][1], 1), round(a[4][1], 1))
                    if key not in seen:
                        seen.add(key)
                        out.append(dict(zip(("script", "uid", "x", "z"), key)))
        return out

    def routes(self) -> dict[str, list[dict]]:
        folder = "data_iz/logic/fr/"
        if self.game == "ie1":
            return {f"PracticeGame{i}": route(self.get(f"{folder}PracticeGame{i}.dat"), 92) for i in range(2)}
        return {f"PracticeGame{i}{v}": route(self.get(f"{folder}PracticeGame{i}{v}.dat"), 72) for i in range(5) for v in "FB"}

    def export(self, image: Path) -> dict:
        tool = ie1_data if self.game == "ie1" else ie2_data
        tables = tool.export(tool.read(image, None)[0])
        items = {i["id"]: i["name"] for i in tables["items"]}
        players = {p["uid"]: p["name"] for p in tables["players"]}
        teams = {t["number"]: t["name"] for t in tables["teams"]}
        levels = {m["id"]: m["level"] for m in tables["matches"]}
        table, objects = self.get("data_iz/script/treasurebox.dat"), self.objects()
        maps = {}
        for name, m in sorted(self.maps.items()):
            at = lambda n: next((a["at"] for a in m["areas"] if a["use"][:2] == [CHEST, n]), None)  # noqa: E731, B023
            maps[name] = {
                "exits": m["exits"],
                "travel": [{"at": a["at"], "size": a["size"]} for a in m["areas"] if a["use"][0] == TRAVEL],
                "training": [{"at": a["at"], "id": a["use"][1]} for a in m["areas"] if a["use"][0] == TRAINING and len(a["use"]) > 1],
                "chests": [c | {"name": items.get(c["item"], "") if c["item"] else "", "at": at(c["n"])}
                           for c in (chests(objects[name], table) if name in objects else [])]}
        routes = self.routes()
        for nodes in routes.values():
            for n in nodes:
                if n["kind"] == "match":
                    n |= {"name": teams.get(n["team"], ""), "level": levels.get(n["match"]),
                          "condition": CONDITIONS[n["condition"]] if n["condition"] < len(CONDITIONS) else n["condition"]}
                elif n["kind"] == "chest":
                    n["name"] = items.get(n["reward"]) or players.get(n["reward"], "")
        return {"game": self.game, "code": self.code, "maps": maps, "routes": routes,
                "characters": [c | {"name": players[c["uid"]]} for c in self.characters() if players.get(c["uid"])]}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("export", help="the world as JSON")
    e.add_argument("image", type=Path)
    e.add_argument("out", type=Path)
    p = sub.add_parser("path", help="the maps from one to another")
    p.add_argument("image", type=Path)
    p.add_argument("start")
    p.add_argument("end")
    args = ap.parse_args()
    world = World(args.image)
    if args.cmd == "path":
        way = world.path(args.start, args.end)
        print(" > ".join(way) or "no way")
        return 0 if way else 1
    data = world.export(args.image)
    args.out.write_text(json.dumps(data, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    print(f"{len(data['maps'])} maps, {sum(len(m['chests']) for m in data['maps'].values())} chests, "
          f"{len(data['characters'])} places of characters in {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
