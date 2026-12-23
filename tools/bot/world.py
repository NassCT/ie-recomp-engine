"""Walks a game driven by drive.py from map to map: exits, doors, the travel map, characters, chests, friendly matches.

  python3 tools/bot/drive.py serve EXE WORKDIR SAV &        # the game, a save loaded ("Continue") to a field
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak goto mr16b40       # through the exits, map by map
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak travel hokkaido 185 137   # the travel map: a region, a place on it
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak talk 24.6 8.4      # next to a character, A until the dialogue opens
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak chest 2            # a chest of this map, what it gave
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak match TAG [ahead]  # after "talk": A until the match, the bot plays it
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak friendly PracticeGame3F mr15b01 0 -5.8 19 20
                                                          # an organiser's matches, node by node (two attempts each)
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak starts PracticeGame3F mr15b01 0 -5.8 19 20
                                                          # does each of these matches start? (nothing is kept)
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak where              # map, place, progress of the story

The French cartridges (IE1, IE2); the Japanese IE1 for goto, talk and where. To save time the leader is put next to each exit instead of walking there: what is
checked is the exits, the characters, the scenes and the matches, not the steps between them. "ahead" (and the second
attempt of "friendly") puts Raimon one goal ahead in the second half when it is level or behind, and says so: note it
in the journal. The places are in docs/modding/WORLD.md, the maps come from the player's own game (ie_world.py).
"""
import collections
import struct
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import drive  # noqa: E402
import ie_world  # noqa: E402

# map: the map's name; pos: the leader, x y z in 1/4096 (a copy 12 bytes before); flag: the progress of the story;
# field: code of the overlay loaded when one walks about (its first 16 bytes); inventory: counts by item number;
# target: where the camera looks, needed in IE1 after the credits, when the leader is no longer the first object.
# goals: Raimon's and theirs, shown: the same on the scoreboard; roster: 252 bytes a player.
RAM = {
    "ie2": {"map": 0x020D44B8, "pos": 0x02187944, "flag": 0x020DBED0, "area": 0x020FCE40,
            "field": bytes.fromhex("08402de96a76fceb1c209fe5a01fa0e1"), "inventory": 0x020CA430,
            "goals": 0x020CA408, "shown": 0x020FA078,
            # IE2's friendly routes: 2 bytes a node (0 not played), 0x54 bytes a route, then its "seen" bits.
            "routes": 0x020CAD8C, "roster": 0x020E0360},
    "ie1": {"map": 0x020D4BD8, "pos": 0x02183994, "flag": 0x020DC5E8, "area": 0x020FCD40,
            "field": bytes.fromhex("10402de90040b0e10000000a34ff2fe1"), "inventory": 0x020CACEC,
            "goals": 0x020CACC6, "shown": 0x020FA68C, "target": 0x02182BC0},
    # The Japanese IE1: walking about only (goto, talk, where).
    "ie1jp": {"map": 0x020D07C0, "pos": 0x021642B0, "area": 0x020FE6C0,
              "field": bytes.fromhex("10402de90040a0e154019fe538f8fceb")},
}
CODES = {"YEEF": "ie1", "YEEJ": "ie1jp", "BEEF": "ie2", "BEBF": "ie2"}
# The regions of IE2's travel map, on the bottom screen.
REGIONS = {"okinawa": (55, 53), "hokkaido": (200, 37), "kyoto": (124, 122), "osaka": (116, 146), "nara": (124, 170),
           "fuji": (165, 146), "tokyo": (205, 153), "ehime": (77, 162), "fukuoka": (28, 154)}
OBJECT, OBJECTS = 0x848, 40  # bytes of an object of the map (its place first, at "pos" for object 0), how many
PLACEHOLDER = [1.5, 1.5, 1.5]  # an exit of this size is never used
LABEL = (30, 173)  # the red "Objectif" label of the top screen: there when one walks about, gone in a scene
PANEL, PANEL_AT = (33, 49, 66), ((128, 362), (200, 367))  # the dialogue's panel
ACROSS = {"UP": (0, 1), "DOWN": (0, -1), "LEFT": (1, 0), "RIGHT": (-1, 0)}  # where to stand to walk that way


def way(maps: dict, start: str, end: str) -> list[str]:
    """The shortest list of maps from one to another, [] when there is none."""
    queue, seen = collections.deque([[start]]), {start}
    while queue:
        path = queue.popleft()
        if path[-1] == end:
            return path
        for e in maps.get(path[-1], {"exits": []})["exits"]:
            if e["to"] not in seen and e["size"] != PLACEHOLDER:
                seen.add(e["to"])
                queue.append(path + [e["to"]])
    return []


def approaches(e: dict) -> list[tuple[float, float, str]]:
    """Where to put the leader (x, z) and which way to walk to go through an exit: from the map's centre first."""
    (x, _, z), (sx, _, sz) = e["at"], e["size"]
    if e.get("door"):
        return [(x + dx * (sx / 2 + 1.8), z + dz * (sz / 2 + 1.8), k) for k, (dx, dz) in ACROSS.items()]
    first = ("UP" if z < 0 else "DOWN") if sx > sz else ("LEFT" if x < 0 else "RIGHT")
    other = {"UP": "DOWN", "DOWN": "UP", "LEFT": "RIGHT", "RIGHT": "LEFT"}[first]
    return [(x + ACROSS[k][0] * (sx + 1), z + ACROSS[k][1] * (sz + 1), k) for k in (first, other)] \
        + [(x, z, k) for k in ACROSS]


class Walker:
    def __init__(self, workdir: str, world, send=None):
        self.dir, self.world, self.ram = workdir, world, RAM[CODES[world.code]]
        self.send = send or (lambda c: drive.ask(workdir, c))

    def read(self, addr: int, n: int) -> bytes:
        return bytes.fromhex(self.send(f"r {addr:x} {n}").strip())

    def map(self) -> str:
        return self.read(self.ram["map"], 7).split(b"\0")[0].decode("latin1")

    def flag(self) -> int:
        return struct.unpack("<i", self.read(self.ram["flag"], 4))[0] if "flag" in self.ram else -1

    def leader(self) -> int:
        """Address of the leader's place: the object the camera looks at, else the first one."""
        first = self.ram["pos"]
        if "target" in self.ram:
            target = self.read(self.ram["target"], 12)
            for i in range(OBJECTS):
                if self.read(first + i * OBJECT, 12) == target:
                    return first + i * OBJECT
        return first

    def place(self) -> tuple[float, ...]:
        return tuple(v / 4096 for v in struct.unpack("<3i", self.read(self.leader(), 12)))

    def on_field(self) -> bool:
        return self.read(self.ram["area"], 16) == self.ram["field"]

    def put(self, x: float, z: float, y: float | None = None) -> None:
        at = self.leader()
        old = struct.unpack("<3i", self.read(at, 12))[1]
        b = struct.pack("<3i", int(x * 4096), old if y is None else int(y * 4096), int(z * 4096)).hex()
        self.send(f"poke {at:x} {b};poke {at - 12:x} {b};w 3")

    def pixel(self, *at: tuple[int, int]) -> list[tuple[int, int, int]]:
        from PIL import Image
        self.send("shot _walk;w 1")
        with Image.open(f"{self.dir}/shots/_walk.bmp") as im:
            rgb = im.convert("RGB")
            return [rgb.getpixel(p) for p in at]

    def dialogue(self) -> bool:
        return PANEL in self.pixel(*PANEL_AT)

    def walking(self) -> bool:
        r, g, b = self.pixel(LABEL)[0]
        return self.on_field() and r > 140 and g < 90 and b < 90

    def flee(self) -> None:
        """A random match on the way: "Fuite"."""
        for _ in range(8):
            if self.on_field():
                return
            self.send("w 40;t 40 175 6 140;k A 3 20")

    def leave_menus(self) -> bool:
        """Back to walking about from any menu: B, then A for "Do you want to leave?"."""
        for _ in range(12):
            if self.walking():
                return True
            self.send("k B 4 70")
            if not self.walking():
                self.send("k A 4 110")
        return False

    def cross(self, e: dict) -> bool:
        before, door = self.map(), e.get("door")
        ways = approaches(e)
        # (at the exit's own height first; some, up a flight of steps, are only reached from the ground)
        for x, z, key, y in [(*w, e["at"][1]) for w in ways] + [(x, z + (6 if k == "UP" else 0), k, None) for x, z, k in ways[:1]]:
            self.put(x, z, y)
            self.send(f"w 4;k {key} 30 10;k A 4 90" if door else f"k {key} {40 if y is not None else 90} 30")
            if self.map() != before:
                self.send("w 120")
                return True
        return False

    def goto(self, end: str) -> bool:
        while (here := self.map()) != end:
            path = way(self.world.maps, here, end)
            if not path:
                print(f"no way from {here} to {end} on foot: use travel")
                return False
            if not any(self.cross(e) for e in self.world.maps[here]["exits"] if e["to"] == path[1]):
                if not self.on_field():  # a random match started
                    self.flee()
                    continue
                print(f"could not go from {here} to {path[1]}")
                return False
            print(self.map(), self.place(), flush=True)
            self.flee()
        return True

    def talk(self, x: float, z: float) -> bool:
        """Next to a character (each side in turn), a step into contact, A twice (the first may close a banner)."""
        for key in ("RIGHT", "LEFT", "UP", "DOWN"):
            dx, dz = ACROSS[key]
            self.put(x + dx * 2.4, z + dz * 2.4)
            self.send(f"w 6;k {key} 28 6")
            for _ in range(2):
                self.send("k A 5 40")
                if self.dialogue():
                    return True
        return False

    def travel_map(self) -> bool:
        for a in self.world.maps[self.map()]["areas"]:
            if a["use"][0] != ie_world.TRAVEL:
                continue
            (x, y, z), (sx, _, sz) = a["at"], a["size"]
            key = ("DOWN" if z > 0 else "UP") if sx > sz else ("RIGHT" if x > 0 else "LEFT")
            dx, dz = ACROSS[key]
            self.put(x + dx * (sx + 1.5), z + dz * (sz + 1.5), max(y, 0.2))
            self.send(f"k {key} 40 90;k A 4 120")
            if self.pixel((128, 96), (20, 60)) == [(0, 0, 0)] * 2:
                self.send("w 60")
                return True
            self.send("k B 4 60;k B 4 40")
        return False

    def travel(self, region: str, x: int, y: int) -> bool:
        """IE2: the travel map from an outside map, the region, then a place touched at x, y."""
        if not self.travel_map():
            print(f"no travel map from {self.map()}: go outside first")
            return False
        rx, ry = REGIONS[region]
        self.send(f"k B 4 90;t {rx} {ry} 6 40;t {rx} {ry} 6 120;t {x} {y} 6 40;t {x} {y} 6 500;w 60")
        self.flee()
        print(self.map(), self.place())
        return True

    def chest(self, number: int) -> dict[int, int] | None:
        """Opens a chest: what changed in the inventory (item number: count), None when it would not open."""
        a = next((a for a in self.world.maps[self.map()]["areas"] if a["use"][:2] == [ie_world.CHEST, number]), None)
        if a is None:
            print("no such chest on this map")
            return None
        before = self.read(self.ram["inventory"], 1024)
        for key, (dx, dz) in ACROSS.items():
            self.put(a["at"][0] + dx * 2.9, a["at"][2] + dz * 2.9)
            self.send(f"w 8;k {key} 30 6;k A 4 140")
            opened = self.dialogue()
            if opened:
                self.send(";".join(["k A 3 27"] * 6))
            after = self.read(self.ram["inventory"], 1024)
            if opened or after != before:
                return {i: after[i] - before[i] for i in range(1024) if after[i] != before[i]}
        return None

    def match(self, tag: str, ahead: bool = False, turns: int = 90) -> tuple[int, int] | None:
        """A until a match loads, then the bot until it is over; the score, Raimon's goals first."""
        for _ in range(24):
            if not self.on_field():
                break
            self.send("k A 4 60")
        else:
            print(f"{tag}: no match started")
            return None
        self.send("w 200")
        ie1, half, score = " ie1" if self.world.game == "ie1" else "", 0, (0, 0)
        log = Path(self.dir) / "botlog"
        start = log.stat().st_size if log.exists() else 0
        for turn in range(turns):
            self.send(f"bot 600{ie1}" + (" new" if turn == 0 else ""))
            if self.on_field():
                break
            score = tuple(self.read(self.ram["goals"], 2))
            if ahead and log.exists():
                with log.open(encoding="utf-8", errors="replace") as f:
                    f.seek(start)
                    half += "statistics" in f.read()  # the half-time page
                if half >= 4 and score[0] <= score[1]:
                    n = score[1] + 1
                    self.send(f"poke {self.ram['goals']:x} {n:02x};poke {self.ram['shown']:x} {n:02x}{score[1]:02x}")
                    print(f"{tag}: score set, Raimon {score[0]} -> {n} (they have {score[1]}), second half")
                    score = (n, score[1])
        print(f"{tag}: {score[0]}-{score[1]}", flush=True)
        return score

    def friendly(self, route: str, x: float, z: float, nodes: list[int]) -> None:
        """An organiser's matches: the node touched on his page, "OK", the team as it is; stops at the first not won."""
        size = 92 if self.world.game == "ie1" else 72
        data = self.world.get(f"data_iz/logic/fr/{route}.dat")
        for k in nodes:
            kind, _, nx, ny = struct.unpack_from("<4h", data, size * k)
            for attempt in (1, 2):
                self.flee()
                self.leave_menus()
                if not self.talk(x, z):
                    print("nobody answers there")
                    return
                self.send("w 60;k A 4 90;k A 4 120" + (";t 247 95 4 60" if kind >> 8 else "")  # the second page
                          + f";t {nx + 21} {ny + 20} 4 60;k A 4 90;k A 4 120;k A 4 120;k A 4 260")
                score = self.match(f"{route} {k}, attempt {attempt}", ahead=attempt == 2)
                if score is None:
                    return
                self.send(";".join(["k A 3 27"] * 14))
                if score[0] > score[1]:
                    break
            else:
                return

    def starts(self, route: str, x: float, z: float, nodes: list[int]) -> dict[int, bool]:
        """IE2: does each match of an organiser's route start? Every node is marked as won, so all are open, levels
        are capped for the matches that ask for it, and a savestate (slot 6) is reloaded before each match and at the
        end: nothing is kept. A screenshot (shots/ROUTE_NODE.bmp) shows the match or the refusal."""
        data = self.world.get(f"data_iz/logic/fr/{route}.dat")
        results = self.ram["routes"] + 0x54 * int(route[12])
        for k in range(1, len(data) // 72):
            if self.read(results + 2 * k, 2) == bytes(2):
                self.send(f"poke {results + 2 * k:x} 2400")
        self.send(f"poke {results + 0x40:x} {'ff' * 16};w 2;ss 6")
        started = {}
        for k in nodes:
            kind, _, nx, ny = struct.unpack_from("<4h", data, 72 * k)
            cap = {7: 35, 8: 50}.get(data[72 * k + 71])
            self.send("sl 6;w 30")
            if cap:
                self.send(";".join(f"poke {self.ram['roster'] + i * 0xFC + 0x4A:x} {cap:02x}" for i in range(18)))
            started[k] = False
            if self.talk(x, z):
                self.send("w 60;k A 4 90;k A 4 120" + (";t 247 95 4 60" if kind >> 8 else "")
                          + f";t {nx + 21} {ny + 20} 4 60;k A 4 90;k A 4 120;k A 4 120;k A 4 260")
                for _ in range(12):
                    if not self.on_field():
                        started[k] = True
                        break
                    self.send("k A 4 60")
                self.send("w 900" if started[k] else "w 10")
                self.send(f"shot {route}_{k:02d};w 1")
            print(f"{route} {k}: {'starts' if started[k] else 'does not start'}", flush=True)
        self.send("sl 6;w 30")
        return started


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    world = ie_world.World(Path(sys.argv[2]))
    if world.code not in CODES:
        print(f"error: {world.code}: the addresses are known for the French cartridges and the Japanese IE1 only", file=sys.stderr)
        return 1
    w, cmd, args = Walker(sys.argv[1], world), sys.argv[3], sys.argv[4:]
    if cmd == "goto":
        return 0 if w.goto(args[0]) else 1
    if cmd == "travel":
        return 0 if w.travel(args[0], int(args[1]), int(args[2])) else 1
    if cmd == "talk":
        return 0 if w.talk(float(args[0]), float(args[1])) else 1
    if cmd == "chest":
        got = w.chest(int(args[0]))
        print(got)
        return 0 if got is not None else 1
    if cmd == "match":
        return 0 if w.match(args[0], ahead="ahead" in args[1:]) else 1
    if cmd == "friendly":
        if w.map() != args[1] and not w.goto(args[1]):
            return 1
        w.friendly(args[0], float(args[2]), float(args[3]), [int(k) for k in args[4:]])
        return 0
    if cmd == "starts":
        if w.map() != args[1] and not w.goto(args[1]):
            return 1
        w.starts(args[0], float(args[2]), float(args[3]), [int(k) for k in args[4:]])
        return 0
    if cmd == "where":
        print(w.map(), w.place(), "story", w.flag())
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
