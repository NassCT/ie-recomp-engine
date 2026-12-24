"""Plays the French IE2's story from Raimon's ruins (chapter 1) to Nara (chapter 2), looking at the game as it goes.

  python3 tools/bot/story.py EXE PAK WORKDIR STATE [STAGE]     # STATE: a savestate of the end of test_ie2_chapter1.py's
                                                               # route (the same build of EXE); STAGE: where to stop

A route of keys written down in advance (NTR_INPUT) is lost as soon as a random match comes one step earlier or later.
Here each stage is played until the game says it is done: the progress of the story (world.py, "flag"), the map, the
players who joined. A random match on the way is fled, and the step is tried again. As in world.py, the leader is put
near the places instead of walking there; the scenes, the characters, the city map and the story match are the game's.

  umbrella  the city map, the closed gate, the hole in the fence, the pitch: the match against "Tempete des Gemeaux"
  station   the match (Axel joins at half time) to its scripted end, the hospital, the caravan, the station's square
  team      Erik, Bobby, then Edmonds at Umbrella: "L'equipe est au complet!"
  nara      Axel at the hospital, the new coach, the caravan, Nara, the agents at the park's stairs
"""
import os
import shutil
import sys
import threading
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import drive  # noqa: E402
import ie_world  # noqa: E402
import world as walk  # noqa: E402

# Places on the city map of Tokyo, on Japan's map or on Nara's (bottom screen).
RAIMON, UMBRELLA, STATION, NARA_TOWN = (128, 88), (80, 184), (80, 50), (150, 146)
MATCH, MEMBER, VIDEO = 1, 50, 95  # overlays: a match, "Ajout de membre", a video
LIMIT = 7200  # seconds: a game that hangs is stopped, and the stage fails
STAGES = ("umbrella", "station", "team", "nara")


class Lost(Exception):
    """The game is not where the story should be."""


class Story:
    def __init__(self, exe: Path, pak: Path, folder: Path, state: Path):
        self.dir = folder
        (folder / "savestates").mkdir(parents=True, exist_ok=True)
        shutil.copy(state, folder / "savestates" / "ie2firestorm-slot1.state")
        self.game = drive.Game(str(exe), str(folder), str(folder / "story.sav"),
                               {"NTR_RTC": "2026-12-08 01:00:00", "NTR_LIGHT_FRAMES": "20-999999999"})
        self.watchdog = threading.Timer(LIMIT, self.game.p.kill)
        self.watchdog.daemon = True
        self.watchdog.start()
        self.w = walk.Walker(str(folder), ie_world.World(pak), self.send)
        self.score: tuple[int, int] | None = None
        self.done: list[str] = []
        self.lost = ""
        self.ends: dict[str, dict] = {}  # what each stage left: map, story, score, videos, members, matches
        self.send("w 5;sl 1;w 5")

    def send(self, commands: str) -> str:
        out = ""
        for c in commands.split(";"):
            out = self.game.run(c.strip())
        return out

    def close(self) -> None:
        self.watchdog.cancel()
        g = self.game
        try:
            g.send("quit")
            g.p.wait(timeout=30)
        except Exception:  # already gone, or hung: it is ours, by its own handle
            g.p.kill()
            g.p.wait()
        for f in (g.fr, g.to, g.log, g.inp):
            try:
                f.close()
            except OSError:
                pass

    def log(self) -> str:
        self.game.log.flush()
        return (self.dir / "log").read_text(encoding="utf-8", errors="replace")

    def seen(self, overlay: int) -> int:
        """How many times an overlay was loaded so far."""
        return self.log().count(f"[ovl] overlay {overlay} active")

    # --- steps --------------------------------------------------------------------------------

    def scene(self, presses: int = 600) -> None:
        """A until one walks about and nothing is said for a while, or until a match."""
        quiet = 0
        for _ in range(presses):
            if not self.w.on_field():
                return
            if self.w.walking() and not self.w.dialogue():
                quiet += 1
                if quiet == 3:
                    return
                self.send("w 100")
            else:
                quiet = 0
                self.send("k A 6 54")
        raise Lost("a scene never ends")

    def until(self, what: str, done, step, tries: int = 6) -> None:
        for _ in range(tries):
            if done():
                return
            step()
        if not done():
            self.send("shot lost;w 1")
            raise Lost(f"{what}: map {self.w.map()}, place {self.w.place()}, story {self.w.flag()} (shots/lost.bmp)")

    def go(self, x: float, z: float, keys: str, y: float | None = None) -> None:
        """From a place, a few steps, a random match fled, A, then what is said."""
        self.w.flee()
        self.w.put(x, z, y)
        self.send(f"w 5;{keys}")
        self.w.flee()
        self.send("k A 6 60")
        self.w.flee()
        self.scene()

    def outside(self) -> None:
        """On foot to the nearest map from which the city map opens."""
        maps, here = self.w.world.maps, self.w.map()
        opens = [m for m, v in maps.items() if any(a["use"][0] == ie_world.TRAVEL for a in v["areas"])]
        ways = [p for p in (walk.way(maps, here, m) for m in opens) if p]
        if here not in opens and not (ways and self.w.goto(min(ways, key=len)[-1])):
            raise Lost(f"no way out of {here}")

    def city(self, place: tuple[int, int]) -> None:
        """The map's edge, "Afficher la carte de la ville?" - "Oui", a place touched twice."""
        self.outside()
        for a in self.w.world.maps[self.w.map()]["areas"]:
            if a["use"][0] != ie_world.TRAVEL:
                continue
            (x, y, z), (sx, _, sz) = a["at"], a["size"]
            key = ("DOWN" if z > 0 else "UP") if sx > sz else ("RIGHT" if x > 0 else "LEFT")
            dx, dz = walk.ACROSS[key]
            self.w.put(x + dx * (sx / 2 + 2.5), z + dz * (sz / 2 + 2.5), max(y, 0.2))
            self.send(f"k {key} 70 70")
            if not self.w.on_field():
                self.w.flee()
                return
            self.send("k A 4 120")
            if self.w.pixel((128, 96), (20, 60)) == [(0, 0, 0)] * 2:
                self.send("w 60;t {0} {1} 6 60;t {0} {1} 6 400".format(*place))
                return
            self.send("k B 4 60")

    def match(self, turns: int = 200) -> None:
        """The bot until the match gives the field back (half time and its scene do, too)."""
        self.send("w 200;t 128 96 6 200")  # "Sortez votre stylet!"
        for turn in range(turns):
            self.send("bot 600" + (" new" if turn == 0 else ""))
            if self.w.on_field():
                return
            self.score = tuple(self.w.read(self.w.ram["goals"], 2))
        raise Lost(f"the match never ends: {self.score}")

    # --- the stages ---------------------------------------------------------------------------

    def umbrella(self) -> None:
        w = self.w
        self.until("Umbrella", lambda: w.map() == "mr08b01", lambda: self.city(UMBRELLA))
        self.until("the closed gate", lambda: w.flag() >= 11200, self.scene)
        self.until("the hole in the fence", lambda: w.place()[0] < -15 and w.place()[2] < 17.5,
                   lambda: self.go(-18, 19, "k LEFT 30 3;k A 6 40;k LEFT 45 3;k UP 60 3"))
        # (the scene leaves the leader further on the pitch than the steps do: a random match does not)
        self.until("the match", lambda: not w.on_field() and w.place()[0] > 6,
                   lambda: self.go(2, -1, "k RIGHT 60 30", 0.2))

    def station(self) -> None:
        w = self.w

        def play() -> None:
            if not w.on_field():
                self.match()
            self.scene()

        self.until("the end of the match", lambda: w.flag() >= 11300 and w.on_field(), play)
        self.until("Raimon", lambda: w.map() == "mr07b04", lambda: self.city(RAIMON))
        self.until("the new coach", lambda: w.flag() >= 11500, lambda: self.go(3.1, 17, "k UP 60 20"))
        self.until("the station", lambda: w.map() == "mr02b07", lambda: self.city(STATION))

    def team(self) -> None:
        w, joined = self.w, self.seen(MEMBER)
        self.until("Erik and Bobby", lambda: self.seen(MEMBER) >= joined + 2,
                   lambda: self.go(0.3, -16.5, "k UP 80 10"))
        self.until("Umbrella again", lambda: w.map() == "mr08b03", lambda: self.city(UMBRELLA))
        self.until("Edmonds", lambda: w.flag() >= 11900, lambda: self.go(-0.2, -4, "k UP 80 10"))

    def nara(self) -> None:
        w = self.w
        self.until("Raimon again", lambda: w.flag() >= 12100, lambda: (self.city(RAIMON), self.scene()))
        self.until("the caravan", lambda: w.flag() >= 20130, lambda: self.go(3.3, 8, "k UP 60 10"))
        self.until("Mr Veteran", lambda: w.flag() >= 20150, lambda: self.go(0, 3, "k DOWN 100 14"))

        def leave() -> None:  # by the caravan's door: B to the map of Japan, Nara, then "Ville"
            w.put(1.5, 3.3, 0.2)
            self.send("w 5;k RIGHT 60 120;k B 4 90;t {0} {1} 6 40;t {0} {1} 6 120".format(*walk.REGIONS["nara"]))
            self.send("shot nara;t {0} {1} 6 60;t {0} {1} 6 400".format(*NARA_TOWN))
            self.scene()

        self.until("Nara", lambda: w.flag() >= 20200, leave)
        self.until("the street", lambda: w.map() == "mr09b04", lambda: w.goto("mr09b04"))
        self.until("the park's stairs", lambda: w.flag() >= 20300, lambda: self.go(-6, -3.5, "k UP 90 60", 6.2))

    def reach(self, stage: str) -> None:
        """Plays on, from where the game is, to the end of a stage."""
        if stage in self.done:
            return
        if self.lost:
            raise Lost(self.lost)
        for name in STAGES[len(self.done):STAGES.index(stage) + 1]:
            try:
                getattr(self, name)()
            except Exception as e:  # lost, or the game is gone: the next stages are lost, too, said at once
                self.lost = f"{name}: {e or type(e).__name__}"
                raise Lost(self.lost) from e
            self.done.append(name)
            self.send(f"ss {len(self.done) + 1}")  # slots 2-5: the end of each stage, to look at it again
            self.ends[name] = {"map": self.w.map(), "story": self.w.flag(), "score": self.score,
                               "videos": self.seen(VIDEO), "members": self.seen(MEMBER), "matches": self.seen(MATCH)}
            print(f"[story] {name}: map {self.w.map()}, story {self.w.flag()}, frame {self.game.frame}", flush=True)


def main() -> int:
    if len(sys.argv) not in (5, 6) or sys.argv[-1] not in STAGES and len(sys.argv) == 6:
        print(__doc__)
        return 2
    exe, pak, folder, state = (Path(os.path.abspath(p)) for p in sys.argv[1:5])
    s = Story(exe, pak, folder, state)
    try:
        s.reach(sys.argv[5] if len(sys.argv) == 6 else STAGES[-1])
        return 0
    except Lost as e:
        print(f"lost: {e}", file=sys.stderr)
        return 1
    finally:
        s.close()


if __name__ == "__main__":
    sys.exit(main())
