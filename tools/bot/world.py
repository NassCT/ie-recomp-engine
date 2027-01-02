"""Walks a game driven by drive.py from map to map: exits, doors, the travel map, characters, chests, friendly matches.

  python3 tools/bot/drive.py serve EXE WORKDIR SAV &        # the game, a save loaded ("Continue") to a field
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak goto mr16b40       # through the exits, map by map
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak travel hokkaido 185 137   # the travel map: a region, a place on it
  python3 tools/bot/world.py WORKDIR build/ie1.pak visit mr02i04        # anywhere, by the town or travel map when needed
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak talk 24.6 8.4      # next to a character, A until the dialogue opens
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak chest 2            # a chest of this map, what it gave
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak match TAG [ahead]  # after "talk": A until the match, the bot plays it
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak friendly PracticeGame3F mr15b01 0 -5.8 19 20
                                                          # an organiser's matches, node by node (two attempts each)
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak starts PracticeGame3F mr15b01 0 -5.8 19 20
                                                          # does each of these matches start? (nothing is kept)
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak who                # the characters of this map, by number, and where
  python3 tools/bot/world.py WORKDIR build/ie2fr.pak where              # map, place, progress of the story

The French cartridges (IE1, IE2); the Japanese IE1 for goto, talk and where. To save time the leader is put next to
each exit instead of walking there: what is checked is the exits, the characters, the scenes and the matches, not the
steps between them. "ahead" (and the second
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
# characters: the pointer to the 24 characters of the map, where the first one starts behind it, and the leader's handle.
RAM = {
    "ie2": {"map": 0x020D44B8, "pos": 0x02187944, "flag": 0x020DBED0, "area": 0x020FCE40,
            "field": bytes.fromhex("08402de96a76fceb1c209fe5a01fa0e1"), "inventory": 0x020CA430,
            "goals": 0x020CA408, "shown": 0x020FA078,
            # The friendly routes: 2 bytes a node (0 not played), 0x54 bytes a route, then its "seen" bits.
            "routes": 0x020CAD8C, "roster": 0x020E0360, "characters": (0x020C4614, 0x40, 0x28),
            "window": 0x020D97B8 + 0x2B5C + 0x10,  # the dialogue's window (event_manager): 1 shown (dialogue_view.cpp)
            "scenes": 0x020C44C0 + 0x30, "tree": 0x0216E6C4, "travel": 0x0216B448},  # as below
    "ie1": {"map": 0x020D4BD8, "pos": 0x02183994, "flag": 0x020DC5E8, "area": 0x020FCD40,
            "field": bytes.fromhex("10402de90040b0e10000000a34ff2fe1"), "inventory": 0x020CACEC,
            "goals": 0x020CACC6, "shown": 0x020FA68C, "target": 0x02182BC0,
            "routes": 0x020CB644, "roster": 0x020E0A40, "characters": (0x020C4C2C, 0x30, 0x18),
            "window": 0x020D9ED8 + 0x2B58 + 0x10,
            "scenes": 0x020C4B00 + 0x30, "tree": 0x0216B560,  # app's SceneManager; the friendly matches' tree (native_friendly.cpp)
            "travel": 0x02167BB0},  # the map to travel by (native_travel.cpp)
    # The Japanese IE1: walking about only (goto, talk, where).
    "ie1jp": {"map": 0x020D07C0, "pos": 0x021642B0, "area": 0x020FE6C0,
              "field": bytes.fromhex("10402de90040a0e154019fe538f8fceb")},
}
CODES = {"YEEF": "ie1", "YEEJ": "ie1jp", "BEEF": "ie2", "BEBF": "ie2"}
# The other European cartridges: the same memory, this much lower from MOVED_FROM on (runtime/src/game_address.h).
SHIFTS = {"YEEP": ("ie1", 0x560), "YEES": ("ie1", 0x120), "YEEI": ("ie1", 0x200),
          "BEEP": ("ie2", 0x620), "BEES": ("ie2", 0x1E0), "BEEI": ("ie2", 0x3C0)}
SHIFTS |= {code.replace("BEE", "BEB"): there for code, there in SHIFTS.items() if code.startswith("BEE")}  # Blizzard: the same
MOVED_FROM = 0x020B8000


def memory(code: str) -> dict:
    """RAM, for the cartridge with this game code."""
    if code not in SHIFTS:
        return RAM[CODES[code]]
    game, shift = SHIFTS[code]
    moved = lambda v: v - shift if isinstance(v, int) and v >= MOVED_FROM else v  # noqa: E731
    ram = {k: tuple(map(moved, v)) if isinstance(v, tuple) else moved(v) for k, v in RAM[game].items()}
    # The overlay calls the program's code, which has not moved: from lower, its calls (bl) go that much farther.
    words = struct.unpack("<4I", ram["field"])
    return ram | {"field": struct.pack("<4I", *(w + shift // 4 if w >> 24 == 0xEB else w for w in words))}


# The regions of IE2's travel map, on the bottom screen.
REGIONS = {"okinawa": (55, 53), "hokkaido": (200, 37), "kyoto": (124, 122), "osaka": (116, 146), "nara": (124, 170),
           "fuji": (165, 146), "tokyo": (205, 153), "ehime": (77, 162), "fukuoka": (28, 154)}
# The places of IE1's town map: where to touch it, and the map one arrives on.
TOWN = {"raimon": (121, 101, "mr01b01"), "tower": (221, 176, "mr02b02"), "river": (35, 171, "mr02b04"),
        "home": (35, 101, "mr02b05"), "station": (99, 57, "mr02b07"), "shops": (200, 100, "mr02b08"),
        "royal": (200, 20, "mr03b01")}
# The places of IE2's travel map, region first. After the credits "shops" is there once Cybertech is beaten in Hokkaido.
TRAVEL = {"okinawa marytimes": (187, 42, "mr15b01"), "okinawa city": (74, 137, "mr15b03"), "hokkaido alpin": (77, 58, "mr10b01"),
         "hokkaido peak": (46, 109, "mr10b05"), "hokkaido city": (183, 137, "mr10b03"), "kyoto cloister": (44, 58, "mr11b01"),
         "kyoto city": (165, 137, "mr11b03"), "osaka land": (133, 77, "mr13b01"), "osaka city": (168, 154, "mr13b04"),
         "nara deertv": (50, 60, "mr09b05"), "nara park": (183, 92, "mr09b01"), "nara city": (150, 146, "mr09b03"),
         "fuji forest": (105, 185, "mr16b01"), "fuji complex": (125, 68, "mr16i07"), "tokyo station": (80, 50, "mr02b07"), "tokyo royal": (192, 30, "mr03b01"),
         "tokyo homes": (52, 80, "mr02b05"), "tokyo hospital": (96, 74, "mr01b07"), "tokyo raimon": (128, 88, "mr07b03"),
         "tokyo tower": (228, 150, "mr02b02"), "tokyo river": (27, 179, "mr02b04"), "tokyo umbrella": (80, 186, "mr08b03"),
         "tokyo shops": (172, 107, "mr02b08"), "ehime quay": (173, 61, "mr12b06"), "ehime city": (51, 161, "mr12b03"),
         "fukuoka city": (92, 66, "mr14b02"), "fukuoka fauxshore": (164, 153, "mr14b01"),
         "caravan": (244, 180, "mr99i03")}
TRAVEL_ENTRY, TRAVEL_ENTRIES, TRAVEL_JAPAN = 0x10, 12, 10  # the places on the port's page of these maps (native_travel.h)
OBJECT, OBJECTS = 0x848, 40  # bytes of an object of the map (its place first, at "pos" for object 0), how many
# Exits of these sizes are not walked on: a script uses some of them (IE1) when one goes through the real door, which is
# where one arrives from the other side; the others lead nowhere.
PLACEHOLDERS = [1.5, 1.5, 1.5], [1.0, 1.0, 1.0]
LABEL = (30, 173)  # the red "Objectif" label of the top screen: there when one walks about, gone in a scene
PANEL, PANEL_AT = (33, 49, 66), ((128, 362), (200, 367))  # the dialogue's panel
ACROSS = {"UP": (0, 1), "DOWN": (0, -1), "LEFT": (1, 0), "RIGHT": (-1, 0)}  # where to stand to walk that way


def doors(maps: dict, here: str, e: dict) -> list[list[float]]:
    """The real doors behind an exit nobody walks on: where one arrives here from its other side."""
    if e["size"] not in PLACEHOLDERS:
        return []
    return [b["arrive"] for b in maps.get(e["to"], {"exits": []})["exits"] if b["to"] == here and b["size"] not in PLACEHOLDERS]


def way(maps: dict, start: str, end: str | set[str], closed: set = frozenset()) -> list[str]:
    """The shortest list of maps from one to another (or to one of several), [] when there is none; "closed" are the
    ways (from, to) that did not open."""
    ends = {end} if isinstance(end, str) else end
    queue, seen = collections.deque([[start]]), {start}
    while queue:
        path = queue.popleft()
        here = path[-1]
        if here in ends:
            return path
        for e in maps.get(here, {"exits": []})["exits"]:
            unused = e["size"] in PLACEHOLDERS and not doors(maps, here, e)
            if e["to"] in seen or (here, e["to"]) in closed or unused:
                continue
            seen.add(e["to"])
            queue.append([*path, e["to"]])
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
        self.dir, self.world, self.ram = workdir, world, memory(world.code)
        self.shift = SHIFTS.get(world.code, ("", 0))[1]
        self.send = send or (lambda c: drive.ask(workdir, c))

    def read(self, addr: int, n: int) -> bytes:
        return bytes.fromhex(self.send(f"r {addr:x} {n}").strip())

    def map(self) -> str:
        return self.read(self.ram["map"], 7).split(b"\0")[0].decode("latin1")

    def flag(self) -> int:
        return struct.unpack("<i", self.read(self.ram["flag"], 4))[0] if "flag" in self.ram else -1

    def leader(self) -> int:
        """Address of the leader's place: the object that stands where he does, else the one the camera looks at,
        else the first one."""
        first = self.ram["pos"]
        if "target" in self.ram:
            objects = [self.read(first + i * OBJECT, 12) for i in range(OBJECTS)]
            for place in (self.leader_place(), self.read(self.ram["target"], 12)):
                if place in objects:
                    return first + objects.index(place) * OBJECT
        return first

    def everyone(self) -> list[tuple[int, bytes]]:
        """The characters of the map: handle (number << 8, and which one of its kind), place."""
        pointer, first, _ = self.ram["characters"]
        manager = struct.unpack("<I", self.read(pointer, 4))[0]
        slots = [self.read(manager + first + i * 0xD4 + 0x5C, 0x34) for i in range(24)]
        return [(h, b[0x28:]) for b in slots if (h := struct.unpack_from("<I", b)[0])]

    def party(self) -> list[int]:
        """The handles of the leader and of those who follow."""
        pointer, _, party = self.ram["characters"]
        manager = struct.unpack("<I", self.read(pointer, 4))[0]
        return list(struct.unpack("<4I", self.read(manager + party, 16)))

    def leader_place(self) -> bytes:
        handle = self.party()[0]
        return next((p for h, p in self.everyone() if h == handle), b"")

    def place(self) -> tuple[float, ...]:
        return tuple(v / 4096 for v in struct.unpack("<3i", self.read(self.leader(), 12)))

    def characters(self) -> dict[int, tuple[float, ...]]:
        """Who stands on the map: the place of each character by its number (of unitbase.dat), the first of its kind."""
        found = {}
        for handle, place in self.everyone():
            found.setdefault(handle >> 8, tuple(v / 4096 for v in struct.unpack("<3i", place)))
        return found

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
            side = max(0, rgb.width - 256) // 2  # widescreen: as many columns more on each side
            return [rgb.getpixel((x + side, y)) for x, y in at]

    def dialogue(self) -> bool:
        """A dialogue is on: said by the game, for our own box is not in the DS's picture."""
        if "window" in self.ram:
            return self.on_field() and bool(self.read(self.ram["window"], 1)[0] & 1)
        return PANEL in self.pixel(*PANEL_AT)

    def walking(self) -> bool:
        if "window" not in self.ram:
            r, g, b = self.pixel(LABEL)[0]
            return self.on_field() and r > 140 and g < 90 and b < 90
        return self.on_field() and self.objective_shown()

    def objective_shown(self) -> bool:
        """The red "Objectif" label, by its sprites: the port leaves them out of the picture to write the words itself
        (gpu2d_map_words, whose rule this is). Not while the top screen fades, as the menu opens."""
        fade = self.read(0x0400106C, 2)
        if fade[1] >> 6 in (1, 2) and fade[0] & 31 > 4:
            return False
        sprites = struct.iter_unpack("<4H", self.read(0x07000400, 1024))
        return any(a & 0x300 != 0x200 and c >> 10 & 3 == 1 and 160 <= a & 0xFF < 192 for a, _, c, _ in sprites)

    def flee(self) -> None:
        """A random match on the way: "Fuite", then the message that says so."""
        if self.on_field():
            return
        for _ in range(8):
            self.send("w 40;t 40 175 6 140;k A 3 20")
            if self.on_field():
                self.send("w 60;k A 4 40;k A 4 40")
                return

    def leave_menus(self) -> bool:
        """Back to walking about from any menu: B, then A for "Do you want to leave?"."""
        for _ in range(12):
            if self.walking():
                return True
            self.send("k B 4 70")
            if not self.walking():
                self.send("k A 4 110")
        return False

    def ladder(self, e: dict) -> tuple[float, float, float, str] | None:
        """Where the ladder that leads to the exit E is taken, when one does (the tower of Raimon, from its square),
        and the way to face. Up it is an area (2) under the exit; down it is the exit itself."""
        maps, here = self.world.maps, self.map()

        def foot(name: str, up: dict) -> tuple[float, float, float] | None:
            for a in maps[name].get("areas", ()):
                (x, y, z), (sx, _, sz) = a["at"], a["size"]
                if a["use"][0] == 2 and y < up["at"][1] - 2 and abs(up["at"][0] - x) < sx and abs(up["at"][2] - z) < sz:
                    return x, y + 0.6, z + sz * 0.75
            return None

        if at := foot(here, e):
            return *at, "UP"
        if any(x["to"] == here and foot(e["to"], x) for x in maps.get(e["to"], {}).get("exits", ())):
            x, y, z = e["at"]
            return x, y + 0.1, z - e["size"][2], "DOWN"
        return None

    def cross(self, e: dict) -> bool:
        before, door = self.map(), e.get("door")
        ways = approaches(e)
        # (at the exit's own height first; some, up a flight of steps, are only reached from the ground)
        tries = [(*w, e["at"][1]) for w in ways] + [(x, z + (6 if k == "UP" else 0), k, None) for x, z, k in ways[:1]]
        # (then from a side of a wide one: something may stand in its middle, like the turnstile of Osaka Land)
        (sx, _, sz), y = e["size"], e["at"][1]
        x, z, k = ways[0]
        tries += [(x + s * sx, z, k, y) if k in ("UP", "DOWN") else (x, z + s * sz, k, y) for s in (-0.3, 0.3)]
        if e["size"] in PLACEHOLDERS:
            tries = [(x, z, k, y) for x, y, z in doors(self.world.maps, before, e) for k in ACROSS]
        if door:  # (and by the corners: some doors, like the lighthouse's, are on a slant)
            x, _, z = e["at"]
            tries += [(x + side * 1.6, z + dz * 1.7, f"{v}+{h}", y)
                      for v, (_, dz) in ACROSS.items() if dz for h, (ex, _) in ACROSS.items() if ex
                      for side in (ex, 0)]
            # (and from further, on the ground: a flight of steps before the door, as at Zeus's stadium)
            tries += [(x + dx * 3, z + dz * 3, k, None) for (x, z, k), (dx, dz) in zip(ways, ACROSS.values())]
        ladder = self.ladder(e)
        if ladder:  # (only A takes a ladder)
            x, y, z, key = ladder
            self.put(x, z, y)
            self.send(f"w 4;k {key} 60 10;k A 4 200")
            if self.map() == before and not self.walking():  # as below
                self.send("w 200")
            if self.map() != before:
                self.send("w 120")
                return True
        far = len(tries)
        if not door:  # (last, a run-up from above the ground: a long flight of steps, as in the Alius base)
            tries += [(x + ACROSS[k][0] * 5, z + ACROSS[k][1] * 3, k, y + 3) for x, z, k in ways[:2]]
        for i, (x, z, key, y) in enumerate(tries):
            self.put(x, z, y)
            self.send(f"w 4;k {key} {30 if y is not None else 60} 10;k A 4 90" if door
                      else f"k {key} {90 if y is None or i >= far or e['size'] in PLACEHOLDERS else 40} 30")
            if self.map() == before and not self.walking():  # the next map is being loaded: nothing may be written now
                self.send("w 200")
            if self.map() != before:
                self.send("w 120")
                return True
        return False

    def goto(self, end: str | set[str]) -> bool:
        """On foot to a map, or to the nearest of several. A way that does not open (another variant of the map is
        there at this point of the story, a key is missing) is left out and the next one is tried."""
        closed = set()
        while (here := self.map()) not in ({end} if isinstance(end, str) else end):
            path = way(self.world.maps, here, end, closed)
            if not path:
                print(f"no way from {here} to {end if isinstance(end, str) else 'the outside'} on foot")
                return False
            if not any(self.cross(e) for e in self.world.maps[here]["exits"] if e["to"] == path[1]):
                if not self.on_field():  # a random match started
                    self.flee()
                    continue
                print(f"could not go from {here} to {path[1]}")
                closed.add((here, path[1]))
                continue
            if (there := self.map()) != path[1]:  # another variant of that map
                closed.add((here, path[1]))
            print(there, self.place(), flush=True)
            self.flee()
        return True

    def talk(self, x: float, z: float) -> bool:
        """Next to a character (each side in turn), a step into contact, A twice (the first may close a banner)."""
        for y in (None, "his"):  # (then at his height: the leader keeps his own, the ground above or below a ledge)
            if y:
                near = [p for p in (self.characters().values() if "characters" in self.ram else ())
                        if abs(p[0] - x) + abs(p[2] - z) < 1 and p != self.place()]
                y = near[0][1] + 0.2 if near else None
                if y is None:
                    return False
            for key in ("RIGHT", "LEFT", "UP", "DOWN"):
                dx, dz = ACROSS[key]
                self.put(x + dx * 2.4, z + dz * 2.4, y)
                self.send(f"w 6;k {key} 28 6")
                for _ in range(2):
                    self.send("k A 5 40")
                    if self.dialogue():
                        return True
        return False

    def travel_map(self) -> bool:
        ways = [a for a in self.world.maps[self.map()]["areas"] if a["use"][0] == ie_world.TRAVEL]
        ie2 = self.world.game == "ie2"
        # (twice: coming down from a roof, the first try only brings the leader to the ground; then from the sides:
        # someone may stand in the middle of the way)
        for a, side in [(a, side) for side in (0, 0, 0.25, -0.25) for a in ways]:
            (x, y, z), (sx, _, sz) = a["at"], a["size"]
            key = ("DOWN" if z > 0 else "UP") if sx > sz else ("RIGHT" if x > 0 else "LEFT")
            dx, dz = ACROSS[key]
            x, z = x + dx * (sx + 1.5) + (side * sx if dz else 0), z + dz * (sz + 1.5) + (side * sz if dx else 0)
            self.put(x, z, max(y, 0.2))
            for _ in range(12):  # small steps: held once the question is there, the key would move its cursor to "Non"
                self.send(f"k {key} 8 8")
                if self.dialogue() or ie2 and not self.walking():  # (IE2 asks nothing: its map comes at once)
                    break
            self.send("w 90" if ie2 and not self.dialogue() else "w 60;k A 4 120")
            if self.dialogue():  # that A only wrote the end of the question
                self.send("k A 4 120")
            if not self.on_field():  # a random match instead
                self.flee()
            elif self.travel_scene():
                self.send("w 60")
                return True
            self.send("k B 4 60;k B 4 40")
        return False

    def scene(self, table: str, state: int) -> int:
        """The object of a scene of the whole screen while it takes the buttons, 0 else: said by the game, for the port
        may draw its own page over it."""
        word = lambda at: struct.unpack("<I", self.read(at, 4))[0]
        manager = word(self.ram["scenes"])
        scene = word(manager + 0x80) if 0x02000000 <= manager < 0x023FFF00 else 0
        there = 0x02000000 <= scene < 0x023FFF00 and word(scene) == self.ram[table] and word(scene + state) == 5
        return scene if there else 0

    def travel_scene(self) -> int:
        """The map to travel by (not known in the Japanese IE1: its screen is black above it)."""
        if "travel" not in self.ram:
            return int(self.pixel((128, 96), (20, 60)) == [(0, 0, 0)] * 2)
        return self.scene("travel", 4)

    def touch_place(self, x: int, y: int, wait: int) -> None:
        """A place of the map to travel by: clicked on the port's page of it; touched on the DS's when nothing heard that."""
        if (scene := self.travel_scene()) and "travel" in self.ram:
            region = self.read(scene + 0x2C, 1)
            opened = self.read(scene + 0x54, TRAVEL_ENTRIES)
            where = struct.unpack("<I", self.read(scene + 0x158, 4))[0]
            far = {}  # how far each open place is from there, in pixels: its edge, then its middle
            for i in (i for i in range(1, TRAVEL_ENTRIES) if opened[i]):
                left, top, wide, high = (8 * v for v in self.read(where + (i - 1) * 0x18, 4))
                middle = abs(left + wide / 2 - x), abs(top + high / 2 - y)
                far[i] = max(0, middle[0] - wide / 2, middle[1] - high / 2), max(middle)
            if far and far[near := min(far, key=far.get)][0] < 16:
                self.send(f"k PAGE@{TRAVEL_ENTRY + near} 1 60")
                if not self.travel_scene() or self.read(scene + 0x2C, 1) != region:  # it goes there
                    self.send(f"w {wait}")
                    return
        self.send(f"t {x} {y} 6 40;t {x} {y} 6 {wait}")

    def travel(self, region: str, x: int, y: int) -> bool:
        """IE2: the travel map from an outside map, the region, then a place touched at x, y."""
        if not self.travel_map():
            print(f"no travel map from {self.map()}: go outside first")
            return False
        rx, ry = REGIONS[region]
        scene = self.travel_scene()
        inside = scene and self.read(scene + 0x2C, 1)[0]  # a region; before the caravan there is no map of Japan
        if not inside or self.read(scene + 0x54 + TRAVEL_JAPAN, 1)[0]:
            if inside or not scene:  # B for the map of Japan, where B is "stay here"
                self.send("k B 4 90")
            self.touch_place(rx, ry, 120)
        self.touch_place(x, y, 560)
        self.flee()
        print(self.map(), self.place())
        return True

    def places(self) -> dict[str, tuple[int, int, str]]:
        return TOWN if self.world.game == "ie1" else TRAVEL

    def town(self, place: str) -> bool:
        """The town map (IE1) or the travel map (IE2) from an outside map, then one of its places."""
        x, y, end = self.places()[place]
        if self.world.game == "ie2" and place != "caravan":
            return self.travel(place.split()[0], x, y) and self.map() == end
        if not self.travel_map():
            print(f"no town map from {self.map()}: go outside first")
            return False
        self.touch_place(x, y, 420)
        self.flee()
        print(self.map(), self.place(), flush=True)
        return self.map() == end

    def visit(self, end: str) -> bool:
        """To any map, on foot when it can be, else by the town or travel map (from the nearest way out)."""
        if way(self.world.maps, self.map(), end) and self.goto(end):
            return True
        outside = {m for m, v in self.world.maps.items() if any(a["use"][0] == ie_world.TRAVEL for a in v["areas"])}
        there = [k for k, (_, _, m) in self.places().items() if m == end or way(self.world.maps, m, end)]
        there.sort(key=lambda k: len(way(self.world.maps, self.places()[k][2], end)))
        if not there:  # the same place leads to another of its variants at other points of the story (mr07b03, mr07b01)
            there = [k for k, (_, _, m) in self.places().items() if m[:4] == end[:4]]
        for place in there:  # (one may still be shut at this point of the story: the map then stays where it was)
            if self.goto(outside):
                self.town(place)  # (whatever it says: another variant of that map may lead there too)
                if self.goto(end):
                    return True
        if not there:
            print(f"no place of the map leads to {end}")
        return False

    def chest(self, number: int) -> dict[int, int] | None:
        """Opens a chest: what changed in the inventory (item number: count); None when nothing answered. Empty when
        something was said and nothing came in: points, which are not in the bag, or somebody standing there."""
        a = next((a for a in self.world.maps[self.map()]["areas"] if a["use"][:2] == [ie_world.CHEST, number]), None)
        if a is None:
            print("no such chest on this map")
            return None
        before, here = self.read(self.ram["inventory"], 1024), self.map()
        spoke = False
        for far in (2.9, 2.2, 1.6):
            for key, (dx, dz) in ACROSS.items():
                self.flee()
                self.put(a["at"][0] + dx * far, a["at"][2] + dz * far)
                self.send(f"w 8;k {key} 30 6;k A 4 140")
                if self.map() != here:  # that side of the chest was a way out
                    if not self.goto(here):
                        return None
                    continue
                if self.dialogue():
                    spoke = True
                    self.send(";".join(["k A 3 27"] * 6))
                after = self.read(self.ram["inventory"], 1024)
                if after != before:
                    return {i: after[i] - before[i] for i in range(1024) if after[i] != before[i]}
        return {} if spoke else None

    def bot(self) -> str:
        """The words of drive.py's "bot" for this cartridge's memory."""
        if self.world.game == "ie1":
            return " ie1"
        if self.shift:
            import ie2_match
            ie2_match.IE2EN_SHIFT = self.shift
        return " ie2en" if self.shift else ""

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
        words, half, score = self.bot(), 0, (0, 0)
        log = Path(self.dir) / "botlog"
        start = log.stat().st_size if log.exists() else 0
        for turn in range(turns):
            self.send(f"bot 600{words}" + (" new" if turn == 0 else ""))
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

    def route_page(self) -> bool:
        """The tree of friendly matches takes the buttons: said by the game, the port draws its own page over it."""
        return bool(self.scene("tree", 0x60))

    def open_matches(self, route: str) -> set[int]:
        """The nodes of a route one may choose: known, and open."""
        sets = self.read(self.ram["routes"] + 0x54 * int(route[12]) + 0x44, 16)
        both = struct.unpack("<2Q", sets)
        return {i for i in range(64) if (both[0] & both[1]) >> i & 1}

    def choose_match(self, kind: int, nx: int, ny: int) -> None:
        """The organiser just spoken to: his page, the node touched on it, "OK", the team as it is."""
        self.send("w 60")
        if self.world.game == "ie1":  # his words take a different number of A each time: until his page is there
            for _ in range(40):
                if self.route_page():
                    break
                self.send("k A 4 60")
        else:
            self.send("k A 4 90;k A 4 120")
        self.send(("t 247 95 4 60;" if kind >> 8 else "")  # the second page
                  + f"t {nx + 21} {ny + 20} 4 60;k A 4 90;k A 4 120;k A 4 120;k A 4 260")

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
                self.choose_match(kind, nx, ny)
                score = self.match(f"{route} {k}, attempt {attempt}", ahead=attempt == 2)
                if score is None:
                    return
                self.send(";".join(["k A 3 27"] * 14))
                if score[0] > score[1]:
                    break
            else:
                return

    def starts(self, route: str, x: float, z: float, nodes: list[int]) -> dict[int, bool]:
        """Does each match of an organiser's route start? Every node is marked as won, so all are open,
        the levels and elements are changed for the matches that ask for it, and a savestate (slot 6) is reloaded before
        each match, the one of before the changes (slot 5) at the end: nothing is kept. A screenshot
        (shots/ROUTE_NODE.bmp) shows the match or the refusal."""
        size = 92 if self.world.game == "ie1" else 72
        data = self.world.get(f"data_iz/logic/fr/{route}.dat")
        results = self.ram["routes"] + 0x54 * int(route[12])
        self.send("ss 5")
        for k in range(1, len(data) // size):
            if self.read(results + 2 * k, 2) == bytes(2):
                self.send(f"poke {results + 2 * k:x} 2400")
        self.send(f"poke {results + 0x40:x} {'ff' * 16};w 2;ss 6")
        started = {}
        for k in nodes:
            kind, _, nx, ny = struct.unpack_from("<4h", data, size * k)
            who = data[size * k + size - 1]  # ie_world.CONDITIONS
            cap = {7: 35, 8: 50}.get(who)
            self.send("sl 6;w 30")
            if cap:
                self.send(";".join(f"poke {self.ram['roster'] + i * 0xFC + 0x4A:x} {cap:02x}" for i in range(18)))
            if 1 <= who <= 4:  # one element only: every player gets it
                self.send(";".join(f"poke {self.ram['roster'] + i * 0xFC - 6:x} {who:02x}" for i in range(18)))
            started[k] = False
            if self.talk(x, z):
                self.choose_match(kind, nx, ny)
                for _ in range(12):
                    if not self.on_field():
                        started[k] = True
                        break
                    self.send("k A 4 60")
                self.send("w 900" if started[k] else "w 10")
                if started[k] and self.world.game == "ie1":
                    self.send("t 128 96 6 400")  # "Sortez votre stylet !": then the scoreboard, with the opponent's name
                self.send(f"shot {route}_{k:02d};w 1")
            print(f"{route} {k}: {'starts' if started[k] else 'does not start'}", flush=True)
        self.send("sl 5;w 30")
        return started


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    world = ie_world.World(Path(sys.argv[2]))
    if world.code not in CODES and world.code not in SHIFTS:
        print(f"error: {world.code}: the addresses are known for the European cartridges and the Japanese IE1 only", file=sys.stderr)
        return 1
    w, cmd, args = Walker(sys.argv[1], world), sys.argv[3], sys.argv[4:]
    if cmd == "goto":
        return 0 if w.goto(args[0]) else 1
    if cmd == "visit":
        return 0 if w.visit(args[0]) else 1
    if cmd == "who" and "characters" in w.ram:
        for number, place in w.characters().items():
            print(number, [round(v, 2) for v in place])
        return 0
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
