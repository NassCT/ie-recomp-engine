#!/usr/bin/env python3
"""Plays the story of IE1 (French cartridge) on its own, from a chapter's save to that chapter's tournament match.

  python3 tools/bot/ie1_story.py --saves FOLDER 6            # chapter 6, from its save in FOLDER (chapters.py)
  python3 tools/bot/ie1_story.py --saves FOLDER 6 --work DIR --from DIR/ie1-ch06/g/savestates:2   # goes on from a state
  python3 tools/bot/ie1_story.py --list 6                    # what moves the story on, without playing (needs build/ie1.pak)

What to do next is read in the cartridge, not written here. Each chapter has an event script, data_iz/script/eve
91CC0000 (CC the chapter): a list of events, each with its kind (a map entered, an area walked into, somebody spoken
to), its conditions and what it runs. The conditions compare the story flag (variable 65540, "flag" in world.RAM) and
other variables, all read in the running game: the event whose conditions hold is the next step of the story, and the
flag moves on once it is played. On the day of a match the ticket machine of the bus stop takes over (script 97000004).

On the way the bot flees the random matches, plays the story's short ones and puts on the team pages whoever the game
asks for. It is a way to reach a place, not a check of the matches: a match that must be won is played twice as is, then
its score is forced ("forced" in the output), and the training centre of chapter 4 is counted as passed after one room.

States of the run in the work folder (savestates): 1 the start, 2 the last step, 3 the last match, 4 before the town map.
"""
import argparse, shutil, struct, sys, tempfile, time
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import chapters, ie_world  # noqa: E402
import world as walk  # noqa: E402

FLAG = 65540  # the story flag; variable v is at the flag's address + 4 * (v - FLAG)
ROOM_RESULT = 65545  # the training centre: 1 once a section is passed, 3 once thrown out
KINDS = {4119: "enter", 4118: "area", 4116: "talk"}
TICKET_SCRIPT, TICKET_MAP, TICKET_AREA = 97000004, "mr02b07", 119
# from this flag the ticket is on sale, the flag of the tournament match it leads to
TICKETS = {3: (3140, 3160), 4: (4170, 4180), 5: (5100, 5110), 6: (6200, 6210), 7: (7235, 7240), 8: (8160, 8170),
           9: (9180, 9200), 10: (10135, 10270)}  # (chapter 10: the match of 10190 is cut short by the story)
# an area behind a shop counter's script (61010001), which the event script does not name: flag -> area
COUNTERS = {4060: ("mr02i04", (8, 126), 92040600)}
CENTRE = "mr05d00"  # the reception of the training centre
# "Composition": the player the game asks for: row of who leaves the four, row of who comes (page 2 of the list; it is
# the list of our own saves: another team may have him on another row)
ASKED = {(3100, "mr01b07"): (2, 4), (3123, "mr01b04"): (2, 2), (3125, "mr02b04"): (2, 1),  # Axel, Jack, Axel
         (6150, "mr02b02"): (3, 4), (8140, "mr01i27"): (2, 5)}  # Bobby, Axel
FILL = {(3125, "mr02b04"): (2, 3, 4)}  # then who takes the empty places: Wild's match wants eleven players
SUBSTITUTE = (8160, 9180)  # "Formation": the one on the bench must be on the field (Jude, Jack)
COMPARE = {0x7003: lambda a, b: a == b, 0x7004: lambda a, b: a != b, 0x7005: lambda a, b: a < b,
           0x7006: lambda a, b: a <= b, 0x7007: lambda a, b: a > b, 0x7008: lambda a, b: a >= b}
IS_KIND = {0x4027: "map", 0x401D: "area", 0x4015: "talk"}  # what the event's subject is compared with


# --- the event script -----------------------------------------------------------------------------

class Script:
    """The events of a chapter. records: {index: (opcode, [(type, value)])} in order; texts: {index: string}.
    A value of type 4 refers to another record, one of type 5 to a variable (variable() reads it)."""

    def __init__(self, records: dict, texts: dict, idle=lambda scene: False):
        self.records, self.texts, self.idle = records, texts, idle  # idle(n): scene n leaves the story where it is

    @classmethod
    def of(cls, world, chapter: int) -> "Script":
        number, scripts = 91000000 + chapter * 10000, dict(world.pack("data_iz/script/eve"))

        def idle(scene: int) -> bool:
            if scene not in scripts:
                return False
            return not any(op == 0x4046 or op == 0x7001 and args[0][1] == FLAG
                           for _, op, args in ie_world.records(world.script(scripts[scene])) if args)

        d = world.script(scripts[number])
        return cls({i: (op, args) for i, op, args in ie_world.records(d)}, cls.strings(d, world.script(
            dict(world.pack("data_iz/script/fr/evet"))[number])), idle)

    @staticmethod
    def strings(script: bytes, texts: bytes) -> dict[int, str]:
        """The first string of each record, from the script itself and from its French texts (the names of the maps are
        among them): "SSD", then (record, argument, size, 0) and the string."""
        out = {}
        for (r, _), text in ie_world.strings(script).items():
            out.setdefault(r, text)
        pos = 4
        while pos + 8 <= len(texts):
            r, _, size, _ = struct.unpack_from("<4H", texts, pos)
            if size < 8:
                break
            out.setdefault(r, texts[pos + 8:pos + size].split(b"\0")[0].decode("latin1"))
            pos += size
        return out

    def value(self, ref, variable, event: dict):
        """True, False, a number, None when it cannot be told; ("map",)... for the event's own subject.
        What the subject must be is written in event (map, area, talk, or areas lo to hi)."""
        kind, v = ref
        if kind != 4:
            return variable(v) if kind == 5 else v
        op, args = self.records[v]
        if op in IS_KIND:
            return (IS_KIND[op],)
        if op == 0x7011:
            event["map"] = self.texts.get(v)
            return True
        x = [self.value(a, variable, event) for a in args]
        if op == 0x700E:  # any
            return True if any(i is True for i in x) else None if None in x else False
        if op == 0x700F:  # all, or a mask when both are numbers
            if len(x) == 2 and all(type(i) is int for i in x):
                return bool(x[0] & x[1])
            return False if any(i is False for i in x) else None if None in x else True
        if op == 0x7002:
            return None if x[0] is None or isinstance(x[0], tuple) else not x[0]
        if op in COMPARE and len(x) == 2:
            for subject, other in (x, x[::-1]):
                if op == 0x7003 and subject in (("area",), ("talk",)):
                    event[subject[0]] = other
                    return True
            if op == 0x7006 and ("area",) in x:
                event["hi" if x[0] == ("area",) else "lo"] = x[1] if x[0] == ("area",) else x[0]
                return True
            if all(type(i) in (int, float) for i in x):
                return COMPARE[op](*x)
        return None

    def events(self):
        """(kind number, conditions, body) of each event: from its head 0x3001 to the next one."""
        order = list(self.records)
        heads = [k for k, i in enumerate(order) if self.records[i][0] == 0x3001] + [len(order)]
        for a, b in zip(heads, heads[1:]):
            body = [self.records[i] for i in order[a:b]]
            head = [v for _, v in body[0][1]]
            yield head[1] if len(head) > 1 else 0, next((args for op, args in body if op == 0x6012), []), body

    def runs(self, body, variable) -> tuple[list[int], bool]:
        """The scenes a body runs with these variables, and whether it moves the story on by itself."""
        scenes, moves, skip, guard, last = [], False, None, None, {}  # last: level of nesting -> its last condition
        for op, args in body:
            a = [v for _, v in args]
            if skip is not None:  # inside a block that is not played
                skip = None if op == 0x6002 and a[0] == skip else skip
            elif op == 0x6008:  # if
                guard = self.value((4, a[0]), variable, {})
            elif op == 0x600C:  # else
                guard = None if last.get(a[0]) is None else not last[a[0]]
            elif op == 0x6001:  # {
                if guard is False:
                    skip = a[0]
                last[a[0]], guard = guard, None
            elif op == 0x4047 and len(a) > 1 and (92000000 <= a[1] < 93000000 or a[1] == 97000005):
                scenes.append(a[1])
            elif op == 0x7001 and a[0] == FLAG or op == 0x4046:
                moves = True
        return scenes, moves

    def active(self, variable) -> list[dict]:
        """The events that would move the story on now, those to try first at the front."""
        out, flag = [], variable(FLAG)
        if flag in COUNTERS:
            name, area, scene = COUNTERS[flag]
            out.append({"kind": "area", "map": name, "area": area, "runs": [scene]})
        for number, conditions, body in self.events():
            event = {}
            if number not in KINDS or any(self.value(c, variable, event) is False for c in conditions):
                continue
            scenes, moves = self.runs(body, variable)
            if (scenes or moves) and (KINDS[number] != "talk" or "talk" in event):
                out.append({"kind": KINDS[number], "runs": scenes} | event)
        if any(lo <= flag < chapter * 1000 + 1000 for chapter, (lo, _) in TICKETS.items() if chapter == flag // 1000):
            out.append({"kind": "area", "map": TICKET_MAP, "area": TICKET_AREA, "runs": [TICKET_SCRIPT]})
        idle = lambda e: bool(e["runs"]) and all(self.idle(n) for n in e["runs"])  # noqa: E731
        return sorted(out, key=lambda e: (TICKET_SCRIPT in e["runs"], idle(e), ("enter", "talk", "area").index(e["kind"])))


def in_area(event: dict, use: list) -> bool:
    """Is it one of the areas the event wants: its number, (8, n) for a counter, or lo to hi."""
    if "area" in event:
        return use[0] == event["area"] or tuple(use[:2]) == event["area"]
    return event.get("lo", 1) <= use[0] <= event.get("hi", 0)


# --- the player -----------------------------------------------------------------------------------

class Tournament(Exception):
    """The chapter's match of the tournament has begun."""


class Lost(Exception):
    """A match of the story could not be won, even with the score forced."""


class Player:
    def __init__(self, run: "chapters.Run", script: Script, chapter: int):
        self.run, self.w, self.script, self.chapter = run, run.walker, script, chapter
        self.start, self.matches = time.time(), 0

    def say(self, *words) -> None:
        print(f"{time.time() - self.start:5.0f}", *words, flush=True)

    def variable(self, v: int):
        return struct.unpack("<i", self.w.read(self.w.ram["flag"] + 4 * (v - FLAG), 4))[0] if 65536 <= v < 66000 else None

    def flag(self) -> int:
        return self.variable(FLAG)

    def log(self) -> str:
        return (self.run.dir / "log").read_text(errors="replace")

    def goals(self) -> tuple[int, int]:
        return tuple(self.w.read(self.w.ram["goals"], 2))

    def scene(self, presses: int = 500) -> bool:
        """A until one walks about: the scenes, the matches and the team pages on the way."""
        w, calm = self.w, 0  # calm: turns in a row where one walks (above 0) or where nothing is asked (below 0)
        if w.on_field():  # (the matches fled by the walker itself are no longer to be played)
            self.matches = self.log().count("[stats] match started")
        for turn in range(presses):
            if not w.on_field():
                log = self.log()
                if log.count("[stats] match started") > self.matches and log.rfind("match over") < log.rfind("match started"):
                    self.match()
                    calm = 0
                    continue
                calm = 0
                w.send("k A 6 54" if turn % 7 else "k B 6 54;t 128 96 4 40")
            elif w.dialogue():
                calm = 0
                w.send("k A 6 54")
            elif w.walking():
                calm = max(calm, 0) + 1
                if calm == 3:
                    return True
                w.send("w 90")
            else:  # a silent scene, or a page of the DS over the field: B leaves the page, A would swap players there
                calm = min(calm, 0) - 1
                if calm <= -14 and self.film():
                    calm = -5
                elif calm <= -14:
                    return True  # (one may walk without an objective on the screen, as on top of the tower)
                if calm == -4 and self.team():
                    continue
                w.send("w 90" if calm % 4 else "k B 4 160;k A 4 90;k A 4 90")
        return False

    def film(self) -> bool:
        """A film: the top screen all black, or a picture that moves by itself. (Writing the player's place during one
        stops the game.)"""
        shots = []
        for name in ("film-a", "film-b"):
            self.run.shot(name)
            shots.append((self.run.dir / "shots" / f"{name}.bmp").read_bytes()[54:])
            self.w.send("w 90")
        half = len(shots[0]) // 2  # (a picture is written from the bottom: its second half is the top screen)
        return not any(shots[0][half:]) or sum(a != b for a, b in zip(*shots)) > half / 10

    def team(self) -> bool:
        """The page of the four or of the eleven, when the game asks for somebody on it."""
        rows, flag = ASKED.get((self.flag(), self.w.map())), self.flag()
        if rows:
            self.say("team page")
            self.w.send("k B 4 100;k B 4 100;k A 4 100;k A 4 100;w 200;k A 4 300" + ";k DOWN 4 60" * rows[0]
                        + ";k R 4 100;k A 4 100" + ";k DOWN 4 60" * rows[1] + ";k A 4 100")
            for n, row in enumerate(FILL.get((flag, self.w.map()), ())):  # taken from the list, he goes to the first one
                self.w.send(";".join(["k RIGHT 4 60"] * (n > 0) + ["k UP 4 60"] * ((7 - row) if n else 0)
                                     + ["k DOWN 4 60"] * (0 if n else row - rows[1]) + ["k A 4 100"] * 2))
            self.run.shot("team")
            self.w.send("k B 4 200")
            return True
        if flag in SUBSTITUTE:
            self.say("formation page")
            self.w.send("t 174 66 6 60;k A 4 60;k LEFT 4 60;k A 4 60")
        return False

    def match(self) -> None:
        w = self.w
        self.matches = self.log().count("[stats] match started")
        w.send("w 200;ss 3")
        w.flee()
        if w.on_field():
            return self.say("fled a match on the way")
        w.send("sl 3;w 5")
        flag, words = self.flag(), w.bot()
        if flag >= TICKETS[self.chapter][1]:
            raise Tournament
        self.say("a match of the story at", flag)
        for attempt in range(4):
            if attempt:
                w.send(f"sl 3;w {9 + 31 * attempt}")
            for turn in range(600):
                if w.on_field():
                    break
                us, them = self.goals()
                if attempt >= 2 and turn >= 6 and us <= them:
                    w.send(f"poke {w.ram['goals']:x} {them + 1:02x};poke {w.ram['shown']:x} {them + 1:02x}{them:02x}")
                w.send(f"bot 300{words}" + ("" if turn else " new"))
            us, them = self.goals()
            self.matches = self.log().count("[stats] match started")
            self.say(f"  try {attempt + 1}: {us}-{them}" + (", forced" if attempt >= 2 else ""))
            if us > them or w.on_field() and us == them == 0:  # (0-0: the story cut it short, as at Zeus's)
                return
        raise Lost

    def reach(self, name: str) -> bool:
        """To a map, on foot or by the town map, the scenes of the way played. True too when the story moved on."""
        w, flag, closed = self.w, self.flag(), set()
        for _ in range(25):
            here = w.map()
            if here == name or self.flag() != flag:
                return True
            path = walk.way(w.world.maps, here, name, closed)
            if not path:
                self.say("by the town map", here, "->", name)
                self.run.send("ss 4")
                w.visit(name)
                self.scene()
                return w.map() == name or self.flag() != flag
            crossed = any(w.cross(e) for e in w.world.maps[here]["exits"] if e["to"] == path[1])
            self.scene()
            if w.map() == here or crossed and w.map() != path[1]:
                closed.add((here, path[1]))
        return False

    def step(self, event: dict) -> bool:
        """One event of the script; True when the story moved on."""
        w, flag = self.w, self.flag()
        name = event.get("map") or w.map()
        if not self.reach(name):
            return False
        moved = lambda: self.flag() != flag  # noqa: E731
        if moved():
            return True
        if event["kind"] == "enter":
            for _ in range(3):  # a long scene has silences: walking off in one of them would break it
                self.scene(60)
                if moved():
                    return True
                w.send("w 300;k A 4 90")  # (A: an explanation of the DS may cover the field)
            for e in [] if moved() else w.world.maps[name]["exits"]:  # out and in again
                if e["to"] != name and w.goto(e["to"]) and w.goto(name):
                    break
            self.scene()
        elif event["kind"] == "area":
            for a in w.world.maps[name]["areas"]:
                if in_area(event, a["use"]) and self.cross(a, name, moved):
                    break
        else:
            places = [tuple(v / 4096 for v in struct.unpack("<3i", p)) for h, p in w.everyone() if h >> 8 == event["talk"]]
            for x, _, z in places * 2:  # (several things may have that number)
                if w.talk(x, z):
                    self.scene()
                if moved():
                    return True
            for x, _, z in places:  # somebody else answers in his place: every side in turn
                for key, (dx, dz) in walk.ACROSS.items():
                    w.put(x + dx * 2.4, z + dz * 2.4)
                    w.send(f"w 6;k {key} 28 6;k A 5 60")
                    self.scene()
                    if moved():
                        return True
        return moved()

    def cross(self, area: dict, name: str, moved) -> bool:
        """Into an area from each side, then A in its middle. True once done with it."""
        (x, y, z), (sx, _, sz) = area["at"], area["size"]
        for height in (None, y + 0.2):
            for key, (dx, dz) in walk.ACROSS.items():
                for far, hold in ((1, 30), (0, 10)):
                    self.w.put(x + far * dx * (sx / 2 + 1), z + far * dz * (sz / 2 + 1), height)
                    self.w.send(f"k {key} {hold} 10;k A 4 30")
                    self.scene()
                    if moved() or self.w.map() != name:
                        return True
        return False

    def centre(self) -> bool:
        """Chapter 4, "Réussir une des épreuves du centre": into the first section, one room played, and the section
        counted as passed (memory) when its loss brings back to the reception; a win only opens the next room."""
        w, flag = self.w, self.flag()
        if not self.reach(CENTRE):
            return False
        self.say("the training centre: one room, the rest of the section is taken as passed")
        w.put(0.0, 1.7, 0.25)
        w.send("w 6;k RIGHT 20 6;k A 5 160")
        for _ in range(25):
            if w.map() != CENTRE:
                break
            w.send("k A 4 150")
        w.send("w 300")
        party = {h >> 8 for h in w.party()}
        rivals = [p for u, p in w.characters().items() if u not in party]
        if w.map() == CENTRE or not rivals or not w.talk(rivals[0][0], rivals[0][2]):
            return False
        for _ in range(20):
            if not w.on_field():
                break
            w.send("k A 4 70")
        w.send("w 200;ss 3")
        words, fresh = w.bot(), " new"
        for turn in range(600):
            if w.map() == CENTRE:
                break
            if w.on_field() and w.walking() and not w.dialogue():  # won: again, until it is lost
                w.send(f"sl 3;w {20 + turn}")
                fresh = " new"
            elif w.on_field() or any(self.goals()):
                w.send("k A 4 20")
            else:
                w.send(f"bot 300{words}{fresh}")
                fresh = ""
        for _ in range(100):  # before the reception reads how it went
            w.send(f"poke {w.ram['flag'] + 4 * (ROOM_RESULT - FLAG):x} 01000000;w 2")
            if w.dialogue():
                break
        for _ in range(30):
            if self.flag() not in (flag, 4131):
                break
            w.send("k A 4 200")
        w.send("w 300" + ";k B 4 60" * 9)  # (A would speak to the reception again)
        w.put(0.0, 5.0, 0.25)
        self.matches = self.log().count("[stats] match started")
        return self.flag() not in (flag, 4131)

    def play(self) -> str:
        """Until the tournament's match ("match"), the next chapter ("chapter") or a dead end ("stuck")."""
        try:
            self.scene()
            for turn in range(200):
                flag = self.flag()
                self.run.shot("step")
                self.run.send("ss 2")
                if flag // 1000 != self.chapter:
                    return "chapter"
                events = self.script.active(self.variable)
                self.say("story", flag, self.w.map(), [(e["kind"], e.get("map"), e.get("area", e.get("talk"))) for e in events])
                if flag in (4130, 4131):
                    done = self.centre()
                else:
                    done = any(self.step(e) for e in events) or any(self.step(e) for e in events)
                if not done:
                    self.run.shot("stuck")
                    return "stuck"
            return "stuck"
        except Tournament:
            self.w.send("w 300")
            self.run.shot("match")
            return "match"
        except Lost:
            self.run.shot("stuck")
            return "stuck"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("chapter", type=int, choices=sorted(TICKETS))
    ap.add_argument("--saves", type=Path, help="folder of in-game saves (chapters.py)")
    ap.add_argument("--work", type=Path, help="work folder (default: a new one under the system's temporary folder)")
    ap.add_argument("--build", type=Path, default=Path(__file__).resolve().parents[2] / "build")
    ap.add_argument("--from", dest="state", help="FOLDER:SLOT, a savestate of an earlier run to go on from")
    ap.add_argument("--list", action="store_true", help="the events of the chapter, flag by flag")
    args = ap.parse_args()
    if args.list:
        script = Script.of(ie_world.World(args.build / "ie1.pak"), args.chapter)
        for flag in range(args.chapter * 1000, args.chapter * 1000 + 1000):
            for e in script.active(lambda v: flag if v == FLAG else None):
                if e["runs"] != [TICKET_SCRIPT]:
                    print(flag, e)
        return 0
    if not args.saves:
        ap.error("--saves is needed to play")
    exe, pak = chapters.game_of(args.build.resolve(), "ie1")
    name = f"ie1-ch{args.chapter:02d}"
    save = chapters.choose(args.saves).get(name)
    if not save:
        print(f"no save of chapter {args.chapter} in {args.saves}")
        return 2
    folder = (args.work.resolve() if args.work else Path(tempfile.mkdtemp(prefix="ie1-story-"))) / name
    states = None
    if args.state:
        where, slot = args.state.rsplit(":", 1)
        states = {p.name: p.read_bytes() for p in Path(where).iterdir()}  # (read first: it may be in this very folder)
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    shutil.copyfile(save["path"], folder / "game.sav")
    chapters.TIMEOUT = 6000
    world = ie_world.World(pak)
    run = chapters.Run(exe, folder / "g", folder / "game.sav", world)
    try:
        chapters.load(run, save)
        if states:
            (folder / "g/savestates").mkdir(exist_ok=True)
            for file, data in states.items():
                (folder / "g/savestates" / file).write_bytes(data)
            run.send(f"sl {slot};w 30")
        run.send("ss 1")
        player = Player(run, Script.of(world, args.chapter), args.chapter)
        end = player.play()
        player.say({"match": "the match of the tournament begins", "chapter": "next chapter, without that match", "stuck": "STUCK"}[end], player.flag())
        return 0 if end == "match" else 1
    finally:
        run.close()


if __name__ == "__main__":
    sys.exit(main())
