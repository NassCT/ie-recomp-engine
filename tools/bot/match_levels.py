"""Two levels of the match difficulty against each other, whole matches (docs/modding/MATCH-AI.md, "Legend").

  python3 tools/bot/match_levels.py EXE SAVES WORKDIR CHAPTER RIVALS OURS [--seed N] [--own] [--log]
  python3 tools/bot/match_levels.py --table WORKDIR...

EXE is a game built from your own cartridge (French IE1 or IE2 Firestorm), SAVES the folder of tools/bot/chapters.py,
whose chapters.json leads to CHAPTER's story match (ie2-ch05...). RIVALS and OURS are levels (normal, hard, expert,
legend): both teams are played by the game, ours moved and its commands chosen as that level does (NTR_MATCH_OURS).

The teams are made even at the kick-off: each rival gets the level, the stats, the techniques, the FP and the TP of our player
at the same place, the keeper those of our keeper, and the levels add nothing to the stats. --own leaves both teams
as they are, with the stats of the levels: what a player meets. The bot only answers the menus.
--seed N gives the match's two random number generators another start: without it every run is the same match.
One line of JSON per match in WORKDIR/result.json: goals, shots, expected goals, passes, frames.
"""
import json
import os
import random
import re
import shutil
import signal
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import chapters  # noqa: E402
import drive  # noqa: E402
import ie2_match  # noqa: E402

# roster, real goals (ours, theirs), clock, ball, scene manager, class of the play screen, our command, the bot's word
GAMES = {"ie2": (0x020E0300, 0x020CA408, 0x020CA380, 0x020C4940, 0x0219B920, 0x0212A908, 0x021319C8, ""),
         "ie1": (0x020E09E0, 0x020CACC6, 0x020CAC40, 0x020C4E80, 0x02197960, 0x02129AF4, 0x02130BC8, " ie1")}
ENTRY, STATS, FLAGS, SLOT = 0xFC, 0xD0, 0xF0, 0xF4
EVEN = "2,4,18,2,2,100,0,0"  # expert's orders without its stats
PLAYED, KEEPER = 0x40, 0x80
COMMANDS = ("duel", "shot", "power", "defense", "right", "greyed")  # the bot's names of the choices of a duel
HALF = 54000
LIMIT = 120000  # frames
STUCK = int(os.environ.get("MATCH_STUCK", "9000"))  # frames without play: the longest story scenes take less


class Match:
    def __init__(self, g, game: str):
        self.g = g
        self.roster, self.goals, self.clock, self.ball, self.scenes, self.cls, self.choice, self.bot = GAMES[game]
        self.look, ie2_match.screen_state = ie2_match.screen_state, self.screen_state

    def screen_state(self, path: str):
        """What the bot sees, but the command the level chose for our player stands: no touch over it."""
        state, image = self.look(path)
        if state in COMMANDS and struct.unpack("<H", self.g.read(self.choice, 2))[0]:
            state = "wait"
        return state, image

    def u32(self, a: int) -> int:
        return struct.unpack("<I", self.g.read(a, 4))[0]

    def state(self) -> int:
        p = self.u32(self.scenes + 0x80)
        return self.u32(p + 8) if 0x02000000 <= p < 0x023F0000 and self.u32(p) == self.cls else -1

    def playing(self) -> bool:
        p = self.u32(self.scenes + 0x80)
        return 0x02000000 <= p < 0x023F0000 and self.u32(p) == self.cls and self.g.read(p + 0x20, 1)[0] == 1

    def entries(self) -> dict[int, tuple[int, bytes]]:
        """slot: (address, entry) of the players on the pitch. Several matches in a game move the rivals' entries."""
        found = {}
        for block in range(3):
            data = self.g.read(self.roster + block * 11 * ENTRY, 11 * ENTRY)
            for i in range(11):
                e = data[i * ENTRY:(i + 1) * ENTRY]
                slot, place = struct.unpack_from("<h", e, SLOT)[0], struct.unpack_from("<I", e, 0xE8)[0]
                if 0 <= slot < 32 and 0x02000000 <= place < 0x02400000:
                    found[slot] = (self.roster + (block * 11 + i) * ENTRY, e)
        return found

    def poke(self, a: int, b: bytes) -> None:
        self.g.run(f"poke {a:x} {b.hex()}")

    def ours_played(self) -> None:
        for slot, (a, e) in self.entries().items():
            f = struct.unpack_from("<H", e, FLAGS)[0]
            if slot < 16 and not f & PLAYED:
                self.poke(a + FLAGS, struct.pack("<H", f | PLAYED))

    def even(self) -> None:
        men = self.entries()
        keeper = lambda e: bool(struct.unpack_from("<H", e, FLAGS)[0] & KEEPER)  # noqa: E731
        side = lambda ours: sorted(((not keeper(e), s, a, e) for s, (a, e) in men.items() if (s < 16) == ours))  # noqa: E731
        for (_, _, _, mine), (_, _, a, _) in zip(side(True), side(False)):
            self.poke(a + 0x94, mine[0x94:0xAB])  # FP, TP, techniques, his level
            # both copies of the stats are his base ones: no bonus, no gear
            self.poke(a + STATS + 8, mine[STATS + 15:STATS + 22] * 2)
        for s, (a, e) in men.items():
            if s < 16:
                self.poke(a + STATS + 8, e[STATS + 15:STATS + 22] * 2)

    def dice(self, seed: int) -> int:
        """Other random numbers: the match seeds its two generators with the same value at every run."""
        step = struct.pack("<QQ", 0x5D588B656C078965, 0x269EC3)
        ram = b"".join(self.g.read(0x02000000 + i, 0x1000) for i in range(0, 0x3E0000, 0x1000))
        found, at = 0, ram.find(step)
        while at >= 0:
            if at >= 8 and at % 4 == 0:
                self.poke(0x02000000 + at - 8, random.Random(seed * 100 + found).randbytes(8))
                found += 1
            at = ram.find(step, at + 1)
        return found

    def score(self) -> tuple[int, int]:
        return tuple(self.g.read(self.goals, 2))


def kill_restarted(work: Path) -> None:
    """After a lost story match the game may start itself again (drive.py): that one is not our child."""
    ours = b"NTR_DATA_DIR=" + os.fsencode(str(work))
    for env in Path("/proc").glob("[0-9]*/environ"):
        try:
            if ours in env.read_bytes().split(b"\0"):
                os.kill(int(env.parent.name), signal.SIGKILL)
        except OSError:
            pass


def play(exe: str, saves: Path, work: Path, chapter: str, rivals: str, ours: str, seed: int, own: bool, log: bool) -> dict:
    entry = json.loads((saves / "chapters.json").read_text(encoding="utf-8"))[chapter]
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    shutil.copy(saves / entry["match_save"], work / "run.sav")
    env = {"NTR_RTC": "2026-07-01 12:00:00", "NTR_INTERFACE": "original", "NTR_MATCH_DIFFICULTY": rivals,
           "NTR_MATCH_OURS": ours, "NTR_MATCH_LOG": "1"}
    if not own:
        env["NTR_MATCH_TUNING"] = EVEN
    g = drive.Game(exe, str(work), str(work / "run.sav"), env)
    m = Match(g, chapter[:3])
    try:
        for line in [chapters.BOOT, *entry["match"]]:
            for c in line.split(";"):
                g.run(c)
        turns, half, last, shown = 0, 1, 0, 0
        while not m.playing():
            g.run(f"bot 20 idle{m.bot}" + (" new" if turns == 0 else ""))
            turns += 1
            if turns > 600:
                g.run("shot no_match")
                raise SystemExit(f"{work}: no match reached")
        start = g.frame
        if not own:
            m.even()
        dice = m.dice(seed)
        score, passes, holder, held, still = (0, 0), [0, 0], -1, [0, 0], b""
        while g.frame - start < LIMIT:
            m.ours_played()
            place = g.read(m.ball, 8)
            if place == still and m.state() == 0x11:
                break  # a man of ours could block a shot: never answered while the game plays our team (not whole)
            # The bot reads the screen at every frame: only where nothing moves (a menu, a set piece).
            g.run("w 20" if m.playing() and place != still else f"bot 20 idle{m.bot}")
            still = place
            if m.playing():
                clock, score = m.u32(m.clock), m.score()
                if clock < last - 3000:
                    half += 1
                last = clock
                now = struct.unpack("<i", g.read(m.ball + 0x48, 4))[0]
                if 0 <= now < 32:
                    held[now >= 16] += 1
                    if holder >= 0 and now != holder and (now >= 16) == (holder >= 16):
                        passes[now >= 16] += 1
                    holder = now
                shown = g.frame
            elif half >= 2 and last > 0.97 * HALF and g.frame - shown > 1200:
                break  # the last whistle
            elif half >= 4 and last > 0.48 * HALF and g.frame - shown > 1200:
                break  # the end of the extra time
            elif g.frame - shown > STUCK:
                g.run("shot stuck")
                g.run("ss 1")
                break
        g.run("shot end")
    finally:
        g.p.kill()
        kill_restarted(work)
        g.log.close()
    text = (work / "log").read_text(errors="replace")
    shots, chances = [0, 0], [0.0, 0.0]
    for slot, xg in re.findall(r"\[xg\] (\d+) ([\d.]+)", text):
        shots[int(slot) >= 16] += 1
        chances[int(slot) >= 16] += float(xg)
    if not log:
        (work / "log").unlink()
    (work / "inputs.txt").unlink(missing_ok=True)
    return {"chapter": chapter, "rivals": rivals, "ours": ours, "seed": seed, "dice": dice, "own": own, "half": half, "clock": last,
            "goals": score, "shots": shots, "xg": [round(x, 2) for x in chances], "passes": passes, "held": held,
            "frames": g.frame - start}


def table(folders: list[str]) -> None:
    """Each pair of levels: the first one's numbers against the second's, whichever side it played."""
    sums: dict = {}
    for f in folders:
        for path in Path(f).rglob("result.json"):
            r = json.loads(path.read_text())
            # A draw goes on with two halves more (their goals count), then penalties (they do not).
            if r["half"] < 2 or r["half"] == 2 and r["clock"] < 0.97 * HALF:
                print("not whole:", path)
                continue
            order = ["legend", "expert", "hard", "normal"]
            first = 1 if order.index(r["rivals"]) <= order.index(r["ours"]) else 0
            pair = (r["rivals"], r["ours"]) if first else (r["ours"], r["rivals"])
            for key in ((*pair, "all", r["own"]), (*pair, r["chapter"], r["own"])):
                s = sums.setdefault(key, {"n": 0, "won": 0, "lost": 0, "diff": [], **{k: [0, 0] for k in ("goals", "shots", "xg", "passes")}})
                s["n"] += 1
                a, b = r["goals"][first], r["goals"][1 - first]
                s["won"] += a > b
                s["lost"] += a < b
                s["diff"].append(a - b)
                for k in ("goals", "shots", "xg", "passes"):
                    s[k][0] += r[k][first]
                    s[k][1] += r[k][1 - first]
    print("| Levels | Match | Matches | Won, drawn, lost | Goals | Shots | Expected goals | Passes | Goals ahead a match |\n|---|---|---|---|---|---|---|---|---|")
    for (a, b, chapter, own), s in sorted(sums.items()):
        n, mean = s["n"], sum(s["diff"]) / s["n"]
        error = (sum((d - mean) ** 2 for d in s["diff"]) / max(1, n - 1) / n) ** 0.5
        print(f"| {a} against {b}{', own stats' if own else ''} | {chapter} | {n} | {s['won']}, {n - s['won'] - s['lost']}, {s['lost']} | "
              + " | ".join(f"{s[k][0]:.4g}-{s[k][1]:.4g}" for k in ("goals", "shots", "xg", "passes")) + f" | {mean:+.2f} ± {error:.2f} |")


def main() -> int:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))  # `timeout`: the game is stopped too
    args = sys.argv[1:]
    if args[:1] == ["--table"]:
        table(args[1:])
        return 0
    seed = 0
    if "--seed" in args:
        k = args.index("--seed")
        seed = int(args[k + 1])
        del args[k:k + 2]
    own, log = "--own" in args, "--log" in args
    args = [a for a in args if not a.startswith("--")]
    if len(args) != 6:
        print(__doc__)
        return 2
    exe, saves, work, chapter, rivals, ours = args
    folder = Path(work).resolve()
    result = play(exe, Path(saves), folder, chapter, rivals, ours, seed, own, log)
    (folder / "result.json").write_text(json.dumps(result))
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    sys.exit(main())
