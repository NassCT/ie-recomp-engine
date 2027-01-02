#!/usr/bin/env python3
"""The whole story of Inazuma Eleven 1 or 2 played by the robot, from "New game" to the credits, in one go.

    python3 tools/bot/whole.py ie1|ie2 --work DIR [--build BUILD] [--until CHAPTER]
    python3 tools/bot/whole.py ie1 --work DIR2 --from DIR/state-ch04   # goes on from the start of chapter 4

It is ie1_story.py's player, who reads in the cartridge what moves the story on, without our chapter saves: the team is
the one the story gives. At the start of each chapter it saves from the game's menu, loads that save in a second game and
compares the two, and keeps a savestate (state-chNN); it buys one thing in the shop of the school when it passes by it. Every match of the story
is played by the bot; one that must be won and is lost is played again with its score forced: "forced" in the journal.
DIR/journal.txt says what was done; DIR/g/shots holds the screens.
"""

import argparse
import faulthandler
import shutil
import signal
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
from PIL import Image  # noqa: E402

import chapters  # noqa: E402
import ie1_story  # noqa: E402
import ie_world  # noqa: E402
import world as walk  # noqa: E402

LAST = 10
AFTER = 11  # IE2, after the credits: teams to beat all over Japan before its places open; saved, not played
TICKET, TICKET_TEAM = 97000004, {8: {1, 10, 1097}, 9: {1, 3, 5}}  # Mark, Axel, Jude; Mark, Jack, Tod
FILMS = {"ie1": "[ovl] overlay 88 active", "ie2": "[ovl] overlay 95 active"}  # the decoder of the films, loaded for each
ROSTER = {"ie1": 0x020E09E0, "ie2": 0x020E0300}  # (native_team.cpp)
# IE2, where the story waits for somebody found by the relations: flag -> who, the keys to them on the tree, where they wait.
RELATIONS = {20800: (2517, "k DOWN 4 60", "mr09b03")}  # Conwell
SWITCHES = dict.fromkeys((61050, 61300), ("mr13i05", (1.0, 0.0), "RIGHT"))  # the haunted house's machine, in Osaka
# IE2's training centres, where the story asks for one of its tests: flag -> the map, its machine, the rooms' map.
CENTRES = dict.fromkeys((61100, 61300), ("mr17d00", (6.5, -2.0), "mr17d01"))
GATES = {"UP": (0, -8), "LEFT": (-8.5, 0), "RIGHT": (8.5, 0), "DOWN": (0, 8)}  # the doors of a room
JOURNEYS = {21150: "tokyo", 100150: "tokyo"}  # IE2, where the story waits for a region of the map of Japan
CARAVAN, TERMINAL, FRIENDSHIP = "mr99i03", (3.3, 5.6), 0x020CA848
SHOPS = {"ie1": {"mr01i01": 120}, "ie2": {}}  # a shop: its map, its counter (the school's, in the hall)
SHOPS["ie2"] = {f"mr{city:02d}i{n:02d}": 405 + 3 * (city - 9) + n - 1 for city in range(9, 16) for n in (1, 2, 3)}  # Nara to Okinawa
# The title, the save file's name, its confirmation (test_ie1_regions.py, test_ie2_newgame.py).
NEW_GAME = {"ie1": "w 1000;t 128 96 4 600;t 128 98 4 150;k A 3 155;t 46 105 4 20;t 63 105 4 20;t 79 105 4 20;t 80 165 4 120;k A 3 120",
            "ie2": "w 2400;k A 10 690;k A 6 394;k A 6 94;k A 6 94;t 74 166 8 392"}
if ie1_story.THEMED:  # the port's keyboard: a letter, then START
    NEW_GAME = {"ie1": "w 1000;t 128 96 4 600;t 128 98 4 150;k A 3 155;k A 4 60;k A 4 60;k START 6 120;k A 3 120",
                "ie2": NEW_GAME["ie2"].replace("t 74 166 8 392", "k START 6 392")}

# IE2's page "Formation" of a match, with the formation "Basique": where each place is, 1 to 11 then the bench.
PLACES = {1: (80, 143), 2: (32, 105), 3: (64, 120), 4: (96, 120), 5: (128, 105), 6: (32, 65), 7: (64, 80), 8: (128, 65),
          9: (96, 80), 10: (96, 50), 11: (64, 50), 12: (176, 66), 13: (206, 66), 14: (235, 66), 15: (190, 100), 16: (221, 100)}
SHAWN = 2329, 2337, 2338  # the defender, the striker, both at once
DUAL = {31500: 2329}  # at half-time: Shawn is to become the striker (L or R once chosen; his number is then 2337)
KEYBOARD = {(40, 232): (239, 148, 0), (1, 300): (49, 156, 189), (100, 328): (239, 148, 0), (6, 375): (49, 156, 189)}
JOUEURS = {(3, 300): (132, 214, 239), (253, 300): (49, 165, 189), (3, 192): (16, 41, 82), (128, 300): (16, 57, 66)}  # its look
WANTS = {61300: {2450}}  # who a match of ours asks for where no event of the chapter says it: Sue, at the centre's last room
KEEPERS = 2381,  # Darren, when a scene wants him (ch. 9)


def wanted_by(records) -> set[int]:
    """Who a scene wants among the four: the players it looks for there (0x4041; a variable there is a check all of them have)."""
    return {args[0][1] for _, op, args in records if op == 0x4041 and args and args[0][0] == 1}


def keyboard_shown(image: Image.Image) -> bool:
    """The port's keyboard in a picture of the window at 1280x720, in any theme: its keys have one colour, and not that
    of the gaps between them."""
    if image.size != (1280, 720):
        return False
    keys = {image.getpixel((182 + 78 * i, 238 + 78 * j)) for i in range(9) for j in range(4)}
    gaps = {image.getpixel((172 + 78 * i, 238 + 78 * j)) for i in range(1, 9) for j in range(4)}
    return len(keys) == 1 and len(gaps) == 1 and keys != gaps


def page_shown(image: Image.Image) -> bool:
    """A page of the port in a picture of the window: both its edges are plain from top to bottom, and not black."""
    if image.size != (1280, 720):
        return False
    for x in (3, 1276):
        edge = [image.getpixel((x, y)) for y in range(150, 651, 50)]
        if max(map(sum, edge)) < 24 or any(abs(a - b) > 8 for up, low in zip(edge, edge[1:]) for a, b in zip(up, low)):
            return False
    return True


# The same on the port's page, by the arrows, from the goalkeeper: each of them, then a place of the bench.
BENCH_KEYS = {20500: "RIGHT UP UP A RIGHT RIGHT RIGHT A LEFT LEFT LEFT LEFT LEFT LEFT UP A RIGHT RIGHT RIGHT DOWN RIGHT A "
                     "LEFT LEFT LEFT LEFT LEFT LEFT RIGHT RIGHT A RIGHT RIGHT DOWN A"}


def grid(mine: list[int], others: list[int], wanted: set[int]) -> list[str]:
    """The keys on the port's own page of the team: four a row, the reserve in a column on the right, the cursor on the
    first. Somebody wanted changes places with one of the four; the first, locked, stays."""
    missing = [u for u in mine[4:] + others if u in wanted]
    if not missing or len(mine) < 4:
        return []
    place = next((i for i in (2, 3, 1) if mine[i] not in wanted), 2)
    keys = ["RIGHT"] * place + ["A"]
    if missing[0] in others:
        return keys + ["RIGHT"] * (4 - place) + ["DOWN"] * others.index(missing[0]) + ["A"]
    row, column = divmod(mine.index(missing[0]), 4)
    return keys + ["DOWN"] * row + (["RIGHT"] * (column - place) or ["LEFT"] * (place - column)) + ["A"]


def composition(mine: list[int], others: list[int], wanted: set[int]) -> list[str]:
    """The keys on the page "Composition", its cursor on the first of the team: somebody wanted takes the place of one of
    the four who is not, and the team is filled up to eleven. None when there is nothing to do."""
    everyone, team, keys = mine + others, list(mine), []  # the list on the right, 8 a page, keeps its order
    page = row = 0
    left = True  # the side of the cursor

    def go(uid: int) -> list[str]:
        nonlocal page, row
        before, (page, row) = (page, row), divmod(everyone.index(uid), 8)
        return (["R"] * (page - before[0]) + ["L"] * (before[0] - page)
                + ["DOWN"] * (row - before[1]) + ["UP"] * (before[1] - row) + ["A"])

    missing = [u for u in everyone if u in wanted and u not in mine[:4]]
    if missing:
        place = next((i for i in (2, 3, 1) if mine[i] not in wanted), 2)
        page = everyone.index(missing[0]) // 8
        keys = ["DOWN"] * place + ["R"] * page + ["A"] + go(missing[0])
        left = False
        if missing[0] in team:
            team[team.index(missing[0])] = team[place]
        team[place] = missing[0]
    for uid in [u for u in everyone if u not in team][:max(0, 11 - len(team))]:
        keys += ["RIGHT"] * left + go(uid) + ["A"]  # taken on the right, A again puts him on the first empty place
        team.append(uid)
        left, row = True, min(len(team) - 1, 7)  # the cursor is now on the left, and comes back at the same height
    return keys


def exchange(mine: list[int], others: list[int], wanted: set[int]) -> list[str]:
    """IE2's page "Joueurs", the sixteen on its first page (two columns of 8), the others from the second on: each of
    those wanted takes the place of one of the last who are not."""
    keys, at = [], (0, 0)  # page, and where on it

    def go(page: int, n: int) -> list[str]:
        nonlocal at
        (p, m), at = at, (page, n)
        return (["R"] * (page - p) + ["L"] * (p - page) + ["DOWN"] * (n % 8 - m % 8) + ["UP"] * (m % 8 - n % 8)
                + ["RIGHT"] * (n // 8 - m // 8) + ["LEFT"] * (m // 8 - n // 8) + ["A"])

    mine = list(mine)
    for uid in [u for u in others if u in wanted]:
        out = max(i for i, u in enumerate(mine[:11]) if u not in wanted)
        page, n = divmod(others.index(uid), 16)
        keys += go(page + 1, n) + go(0, out)
        mine[out] = uid
    return keys


def line_up(places: dict[int, int], wanted: set[int]) -> list[tuple[int, int]]:
    """The drags that put those wanted on the field: from a place to another, whose player takes the first. places: uid ->
    place (PLACES)."""
    places, out = dict(places), []

    def swap(uid, to):
        other = next((u for u, n in places.items() if n == to), None)
        out.append((places[uid], to))
        if other is not None:
            places[other] = places[uid]
        places[uid] = to

    for uid in [u for u in KEEPERS if u in wanted and places.get(u, 1) != 1]:
        swap(uid, 1)
    for uid in sorted(wanted & places.keys()):
        if places[uid] > 11:
            swap(uid, max(n for u, n in places.items() if 1 < n < 12 and u not in wanted))
    return out


class Script2(ie1_story.Script):
    """IE2's: the same language. One script a chapter (21 01 00 00...), whose events name a scene (22 04 03 00: the
    scene of flag 40300) and the function that plays it."""
    FLAG, UNIT = 65541, 10000
    widths = None  # event -> how many flags of the chapter it is there for

    @classmethod
    def of(cls, world, chapter: int) -> "Script2":
        number, folder = 21000000 + chapter * 10000, f"data_iz/script/{world.lang}/"
        d, texts = (world.script(dict(world.pack(folder + name))[number]) for name in ("eve", "evet"))
        return cls({i: (op, args) for i, op, args in ie_world.records(d)}, cls.strings(d, texts))

    def doors(self, maps: dict) -> None:
        """The exits the map files do not have: areas whose event takes the player to a map (the headmaster's shelter)."""
        for number, conditions, body in self.events():
            event = {}
            for c in conditions if number == 4118 else ():
                self.value(c, lambda v: None, event)
            ways = [(self.texts.get(i), args) for i, (op, args) in self.records.items() if op == 0x4090 and (op, args) in body]
            opens = {"door": True} if any(op == 0x3043 for op, _ in body) else {}  # (a door that opens, as the lighthouse's: with A)
            for m in maps.values() if ways and "area" in event else ():
                for a in m["areas"]:
                    if event["area"] in a["use"][:2]:
                        m["exits"] += [{"to": to, "at": a["at"], "size": a["size"], "arrive": [v for _, v in args[3:6]]} | opens
                                       for to, args in ways if to in maps and to not in [e["to"] for e in m["exits"]]]

    def active(self, variable) -> list[dict]:
        """Those of this very flag first: the side stories are told all along the chapter."""
        if (flag := variable(self.FLAG)) in JOURNEYS:  # (its event is no place: kind 4129, and 0x4053 the region chosen)
            return [{"kind": "travel", "map": CARAVAN, "runs": [flag]}]
        flags = sorted({v for _, args in self.records.values() for _, v in args if type(v) is int and v // self.UNIT == variable(self.FLAG) // self.UNIT})
        out = super().active(variable)
        if not self.widths:
            self.widths = {}
            for f in flags:
                for e in super().active(lambda v: f if v == self.FLAG else None):
                    self.widths[str(e)] = self.widths.get(str(e), 0) + 1
        return sorted(out, key=lambda e: self.widths.get(str(e), 0))

    @staticmethod
    def plays(op: int, a: list) -> bool:
        return op >> 12 == 2 and len(a) > 0 and type(a[-1]) is int and 22000000 <= a[-1] < 23000000


class Whole(ie1_story.Player):
    honest = 1
    pages = 0  # of the team, opened
    asked = {}
    benched = {20500: ((32, 107), (64, 120), (96, 79)), 51200: (11,), 81270: (2329,)}  # Nathan, Jack, Kevin; Kevin

    def __init__(self, run, world, folder: Path, exe: Path, pak: Path):
        super().__init__(run, None, 0)
        self.SCRIPT = ie1_story.Script if world.game == "ie1" else Script2
        self.world, self.folder, self.exe, self.pak, self.whole = world, folder, exe, pak, True
        self.shopped, self.fresh, self.switched = True, False, 0
        self.trained = set()
        self.journal = open(folder / "journal.txt", "a", encoding="utf-8")

    def say(self, *words) -> None:
        super().say(*words)
        print(f"{time.time() - self.start:5.0f}", *words, file=self.journal, flush=True)

    def team(self) -> bool:
        """IE1's page "Composition", when a scene asks for somebody among the four who walk: who it is, is read in the
        scene, and where they are on the page, in the roster. One of them a call: the game asks again."""
        if not self.script:  # (begun from a savestate in the middle of the credits)
            return False
        if self.world.game == "ie1" and self.naming():
            return True
        wanted = set()
        for scene in {n for e in self.script.active(self.variable) for n in e["runs"]}:
            if scene == TICKET:  # one scene for the whole tournament
                wanted |= TICKET_TEAM.get(self.chapter, set())
                continue
            d = dict(self.world.pack("data_iz/script/" + ("" if self.world.game == "ie1" else f"{self.world.lang}/") + "eve")).get(scene)
            wanted |= wanted_by(ie_world.records(self.world.script(d))) if d else set()
        if self.world.game == "ie2":
            wanted |= WANTS.get(self.flag(), set())
            self.formation()
            if not self.page_up and wanted and self.players_up():
                keys = exchange(*self.roster(), wanted)
                self.say("players page:", *sorted(wanted), "in the team", *keys)
                self.w.send(";".join(f"k {k} 4 {100 if k in 'ARL' else 60}" for k in keys) or "w 1")
                self.run.shot("team")
                self.w.send("k B 4 200")
                return bool(keys)
            if not self.page_up:
                return False
            moves = line_up(self.places(), wanted)
            self.say("formation page:", *sorted(wanted), "on the field", *moves)
            for a, b in moves:
                self.w.send("drag {} {} {} {} 20 60".format(*PLACES[a], *PLACES[b]))
            self.run.shot("team")
            self.w.send("k B 4 200")
            return bool(moves)
        if not wanted:
            return super().team()
        mine, others = self.roster()
        keys = (grid if ie1_story.THEMED else composition)(mine, others, wanted)
        if not keys:
            return super().team()
        self.say("team page:", *sorted(wanted), "among the four")
        # (on the port's page an A too many says that the first cannot move, and eats the keys: with it, then without)
        self.pages += 1
        last = "w 300;" if ie1_story.THEMED and self.pages % 2 else "k A 4 300;"
        self.w.send("k B 4 100;k B 4 100;k A 4 100;k A 4 100;w 200;" + last + ";".join(f"k {k} 4 {100 if k in 'ARL' else 60}" for k in keys))
        self.run.shot("team")
        self.w.send("k B 4 200")
        return True

    def roster(self) -> tuple[list[int], list[int]]:
        """Who is in the team and who is not, in the order of the page (native_team.cpp, open_page)."""
        places = struct.unpack("<132I", self.w.read(ROSTER[self.world.game] - self.w.shift + 0x81F0, 4 * 132))
        uid = lambda e: struct.unpack("<H", self.w.read(e + 0x42, 2))[0] if e else 0  # noqa: E731
        return [u for u in map(uid, places[:16]) if u], [u for u in map(uid, places[32:]) if u]

    def naming(self) -> bool:
        """IE1's keyboard, for the name of the team: "ear", for the game refuses one made of 1s only."""
        self.run.shot("keyboard")
        image = Image.open(self.run.dir / "shots" / "keyboard.bmp").convert("RGB")
        if not keyboard_shown(image) and [image.getpixel(at) for at in KEYBOARD if at[1] < image.height] != list(KEYBOARD.values()):
            return False
        self.w.send(f"k {'X' if ie1_story.THEMED else 'B'} 6 40;" * 12 + ("k DOWN 4 30;k RIGHT 4 30;k RIGHT 4 30;k A 4 30;k RIGHT 4 30;k A 4 30;k A 4 30;k START 6 60" if ie1_story.THEMED  # "err"
                                      else "t 86 88 4 20;t 54 104 4 20;t 102 88 4 20;t 136 166 6 60"))
        return True

    def bench(self, flag: int, still: int) -> bool:
        """At half-time on the port's page: the players the game wants out. Every other time nothing but what follows
        in match(), which leaves the page and opens it again, the cursor back on the goalkeeper."""
        if not ie1_story.THEMED or flag not in BENCH_KEYS or still % 8 != 4:
            return False
        self.run.shot("formation")
        if not page_shown(Image.open(self.run.dir / "shots" / "formation.bmp").convert("RGB")):
            return False
        self.say("formation page: the bench")
        self.w.send(";".join(f"k {k} 4 {80 if k == 'A' else 40}" for k in BENCH_KEYS[flag].split()))
        self.run.shot("bench")
        self.w.send("k B 4 120")
        return True

    def players_up(self) -> bool:
        """IE2's page "Joueurs", at the sixteen."""
        image = Image.open(self.run.dir / "shots" / "formation.bmp").convert("RGB")
        return [image.getpixel(at) for at in JOUEURS] == list(JOUEURS.values())

    def places(self) -> dict[int, int]:
        """IE2: who is at which place of the formation (PLACES), kept in their entries of the roster."""
        team = (e for e in struct.unpack("<16I", self.w.read(ROSTER["ie2"] - self.w.shift + 0x81F0, 64)) if e)
        return {struct.unpack("<H", self.w.read(e + 0x42, 2))[0]: self.w.read(e + 0xB7, 1)[0] for e in team}

    def spot(self, uid: int) -> tuple[int, int]:
        places = self.places()
        return PLACES[next(places[u] for u in SHAWN if u in places) if uid in SHAWN else places[uid]]

    def change(self, flag: int) -> None:
        if (uid := DUAL.get(flag)) in (places := self.places()):
            self.w.send("t {} {} 4 40;k R 4 120".format(*PLACES[places[uid]]))

    def recruit(self, uid: int, keys: str, place: str) -> bool:
        """Somebody asked to join at the caravan's terminal, then found where they wait. Points that are missing are
        written in the memory, and the journal says so."""
        w = self.w
        if w.map() != CARAVAN and not w.visit(CARAVAN):
            return False
        have, = struct.unpack("<I", w.read(FRIENDSHIP - w.shift, 4))
        if have < 100:
            w.send(f"poke {FRIENDSHIP - w.shift:x} 64000000")
        w.put(*TERMINAL)
        w.send(f"k RIGHT 40 10;k A 4 120;k A 4 110;k A 4 110;k A 4 110;{keys};k A 4 110;k A 4 110")
        self.scene()
        cost = max(have, 100) - struct.unpack("<I", w.read(FRIENDSHIP - w.shift, 4))[0]
        self.say("asked", uid, "to join for", cost, "points of", have, "" if have >= cost else "(forced)")
        if not w.visit(place):
            return False
        there = next((p for h, p in w.everyone() if h >> 8 == uid), None)
        if there is None:
            return False
        x, _, z = (v / 4096 for v in struct.unpack("<3i", there))
        w.talk(x, z)
        return self.scene() and uid in sum(self.roster(), [])

    def centre_of(self, place: str, machine: tuple[float, float], rooms: str) -> bool:
        """A test of a training centre: rooms drawn at random, whose doors open once its chest is open or its robot
        beaten; the last one is another map. Searched depth first."""
        w, flag = self.w, self.flag()
        if w.map() != place and not self.reach(place):
            return False
        w.put(*machine)
        w.send("k UP 40 20;k A 4 90")
        for _ in range(20):
            if w.map() != place:
                break
            w.send("k A 4 120")
        self.fleeing, back = False, {"UP": "DOWN", "DOWN": "UP", "LEFT": "RIGHT", "RIGHT": "LEFT"}
        way, seen, at = [], {(0, 0): set()}, (0, 0)
        self.middle("DOWN")
        for _ in range(200):
            if w.map() != rooms or self.flag() != flag:
                break
            rest = [k for k in GATES if k not in seen[at] and not (at == (0, 0) and k == "DOWN")]
            if not rest and not way:
                break
            key = rest[0] if rest else back[way[-1]]
            seen[at].add(key)
            dx, dz = ((GATES[key][i] > 0) - (GATES[key][i] < 0) for i in (0, 1))
            to = at[0] + dx, at[1] + dz
            open_ = not (rest and to in seen) and self.gate(key)
            self.run.shot(f"room-{at[0]}-{at[1]}-{key}")
            print("room", at, key, open_, w.map(), w.place(), flush=True)
            if not open_:
                if not rest:
                    break
                continue
            if rest:
                way.append(key)
                if w.map() == rooms:
                    seen[to] = {back[key]}
                self.middle(back[key])
            else:
                way.pop()
            at = to
        self.say("the test's rooms:", len(seen), "then", w.map())
        self.middle("DOWN")
        self.fleeing = True
        return self.flag() != flag

    def gate(self, key: str) -> bool:
        w, (x, z), here = self.w, GATES[key], self.w.map()
        w.put(x, z)
        w.send(f"k {key} 60 120")
        now = w.place()
        return w.map() != here or abs(now[0] - x) + abs(now[2] - z) > 6

    def middle(self, side: str) -> None:
        """What stands in the middle of a room, from one of its sides."""
        x, z = (v * 3 / 8 for v in GATES[side])
        self.w.put(x, z)
        self.w.send(f"k {({'UP': 'DOWN', 'DOWN': 'UP', 'LEFT': 'RIGHT', 'RIGHT': 'LEFT'})[side]} 80 20;k A 4 90")
        self.scene()

    def keep(self, name: str) -> None:
        """A savestate and the save beside it, to go on from there."""
        self.run.send("ss 5;w 2")
        to = self.folder / name
        to.mkdir(exist_ok=True)
        for p in (self.run.dir / "savestates").glob("*5*"):
            shutil.copy2(p, to)
        if (self.folder / "game.sav").exists():
            shutil.copy2(self.folder / "game.sav", to)

    def save(self) -> None:
        """Saved from the menu, then loaded by another game: the same place, money, chapter, bag and team."""
        sav = self.folder / "game.sav"
        if not sav.exists():
            sav.write_bytes(b"")
        new = chapters.save_game(self.w, self.run, sav, {"players": b"", "frames": -1}, True)
        copy = self.folder / f"ch{self.chapter:02d}.sav"
        shutil.copyfile(sav, copy)
        again = self.folder / "again"
        shutil.rmtree(again, ignore_errors=True)
        again.mkdir()
        shutil.copyfile(copy, again / "game.sav")
        other = chapters.Run(self.exe, again / "g", again / "game.sav", self.world, pak=self.pak)
        try:
            chapters.load(other, new)
            place, there = self.w.place(), other.walker.place()
            self.say("saved and loaded again:", self.w.map(), "the same place" if chapters.near(place, there) else f"{place} {there}")
        finally:
            other.close()

    def shop(self) -> None:
        """One thing bought at the school's shop, as soon as there is money for it."""
        w = self.w
        counter = next(a for a in self.world.maps[w.map()]["areas"] if a["use"][:2] == [8, SHOPS[self.world.game][w.map()]])
        before = chapters.ram_state(w)
        (x, y, z), (sx, _, sz) = counter["at"], counter["size"]
        for (dx, dz), key in {(0, 1): "UP", (1, 0): "LEFT", (-1, 0): "RIGHT", (0, -1): "DOWN", (1, 1): "LEFT+UP", (-1, 1): "RIGHT+UP"}.items():
            w.put(x + dx * (sx / 2 + 1), z + dz * (sz / 2 + 1))
            w.send(f"k {key} 30 10;k A 4 120")
            if not w.walking():
                break
        for turn in range(12):
            self.run.shot(f"shop-{self.chapter:02d}-{turn}")
            if chapters.ram_state(w)["money"] < before["money"]:
                break
            w.send("k A 4 90")
        for _ in range(8):  # out of it: B does not close "not enough points", only A does
            place = w.place()
            w.send(";".join(["k B 4 60"] * 6) + ";k DOWN 12 10")
            if w.place() != place:
                break
            w.send("k A 4 60")
        self.scene()
        now = chapters.ram_state(w)
        more = [i for i, (a, b) in enumerate(zip(before["items"], now["items"])) if b > a]
        self.say("shop:", before["money"], "->", now["money"], "items", more)

    def begin(self) -> None:
        """The start of a chapter: its savestate, its save. Its shop comes when the story passes by it."""
        self.say("== chapter", self.chapter)
        self.keep(f"state-ch{self.chapter:02d}")
        self.shopped = False
        self.check(self.save)

    def check(self, what) -> None:
        try:
            what()
        except (chapters.Failed, AssertionError) as e:
            self.run.shot(f"failed-{what.__name__}")
            self.say("FAILED:", what.__name__, e)

    def step(self, event: dict, last: bool = False) -> bool:
        if self.fresh and self.w.walking():
            self.fresh = False
            self.begin()
        if not self.shopped and self.w.walking() and chapters.ram_state(self.w)["money"] >= 10:
            maps, here = self.world.maps, self.w.map()
            near = [m for m in SHOPS[self.world.game] if m == here or self.world.game == "ie2" and 0 < len(walk.way(maps, here, m)) <= 4]
            if near:
                self.shopped = True
                flag = self.flag()
                if near[0] == here or self.w.goto(near[0]):
                    self.check(self.shop)
                if self.flag() != flag or near[0] != here:  # the story is looked at again from there
                    return True
        films = self.log().count(FILMS[self.world.game])
        done = self.take(event, last)
        if (seen := self.log().count(FILMS[self.world.game]) - films) > 0:
            self.say("films played:", seen)
        return done

    def take(self, event: dict, last: bool) -> bool:
        if event["kind"] == "travel":
            flag = self.flag()
            x, y, _ = self.w.places()[f"{JOURNEYS[flag]} raimon"]
            outside = {m for m, v in self.world.maps.items() if any(a["use"][0] == ie_world.TRAVEL for a in v["areas"])}
            if self.w.goto(outside):
                self.w.travel(JOURNEYS[flag], x, y)
                self.scene()
            return self.flag() != flag
        if self.world.game == "ie2" and self.flag() in SWITCHES and self.switched != self.flag():
            name, place, key = SWITCHES[self.flag()]  # what opens the way
            if self.w.map() == name or self.w.visit(name):
                self.w.put(*place)
                self.w.send(f"k {key} 30 20;k A 4 90")
                self.scene()
                self.switched = self.flag()
        if self.world.game == "ie2" and self.flag() in CENTRES and self.flag() not in self.trained:
            self.trained.add(self.flag())
            return self.centre_of(*CENTRES[self.flag()])
        if self.world.game == "ie2" and self.flag() in RELATIONS:
            return self.recruit(*RELATIONS[self.flag()])
        return super().step(event, last)

    def all(self, until: int) -> str:
        while True:
            self.scene()
            chapter = self.flag() // self.SCRIPT.UNIT
            if chapter == self.chapter:
                return "stuck"
            if chapter == AFTER:  # the credits have gone by
                self.chapter = chapter
                self.begin()
                return "the end"
            if chapter > until:
                return "done"
            self.chapter, self.script = chapter, self.SCRIPT.of(self.world, chapter)
            if self.world.game == "ie2":
                self.script.doors(self.world.maps)
            self.fresh = True
            end = self.play()
            if end != "chapter":
                return end


def cartridge(build: Path, game: str, language: str) -> tuple[Path, Path]:
    """The executable and the package of a game in a language, or of IE2's other version."""
    french = {"ie1": "YEEF", "ie2": "BEEF"}[game]
    if language and french not in chapters.LANGUAGES[language]:
        raise SystemExit(f"{game} has no cartridge {language}")
    code = chapters.LANGUAGES[language][french] if language else french
    exe, pak = chapters.game_of(build, (chapters.CARTRIDGES | chapters.OTHERS)[code][1])
    return exe, build / f"{chapters.PACKAGES[code]}.pak" if code in chapters.PACKAGES else pak


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", choices=("ie1", "ie2"))
    ap.add_argument("--work", type=Path, required=True, help="work folder, a new one")
    ap.add_argument("--build", type=Path, default=HERE.parents[1] / "build")
    ap.add_argument("--language", choices=sorted(chapters.LANGUAGES), default="", help="another cartridge: its language, or IE2's other version (fr-blizzard)")
    ap.add_argument("--save", type=Path, help="a save to continue instead of a new game: a French one is turned into the cartridge's")
    ap.add_argument("--from", dest="state", help="FOLDER[:SLOT], a folder of savestates of an earlier run (state-chNN)")
    ap.add_argument("--until", type=int, default=LAST, help="the last chapter to play")
    ap.add_argument("--honest", type=int, default=Whole.honest, help="tries of a match before its score is forced (1)")
    args = ap.parse_args()
    faulthandler.register(signal.SIGUSR1)  # kill -USR1: where the robot is, when it seems stuck
    exe, pak = cartridge(args.build.resolve(), args.game, args.language)
    folder = args.work.resolve()
    folder.mkdir(parents=True)
    where, _, slot = (args.state or "").partition(":")
    if where:
        shutil.copytree(where, folder / "g" / "savestates")
        if (Path(where) / "game.sav").exists():
            shutil.copyfile(Path(where) / "game.sav", folder / "game.sav")
    if args.save:
        chapters.copy_save(args.save, folder / "game.sav", args.language)
    chapters.TIMEOUT = 12 * 3600
    world = ie_world.World(pak)
    run = chapters.Run(exe, folder / "g", folder / "game.sav", world, pak=pak)
    try:
        player = Whole(run, world, folder, exe, pak)
        player.honest = args.honest
        run.send(f"w 600;sl {slot or 5};w 30" if args.state else chapters.BOOT if args.save else NEW_GAME[args.game])
        end = player.all(args.until)
        player.say("END:", end, player.flag())
        return 0 if end in ("done", "the end") else 1
    finally:
        chapters.check_log(run.close())


if __name__ == "__main__":
    sys.exit(main())
