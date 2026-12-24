"""Shows the match's own display in the real game (docs/features/NATIVE-SCREENS.md, "The match"), beside what the DS
shows at the same moments. Needs a game built from your own cartridge.

  python3 tools/bot/match_display.py EXE SAVES WORKDIR [CHAPTER]

SAVES is the folder of tools/bot/chapters.py, whose chapters.json leads to a story match of French Firestorm (CHAPTER,
ie2-ch05 by default) or of the French IE1 (ie1-ch11); the saves are copied, never changed. First the bot plays the match without a window and keeps a
savestate of the open play and of each kind of choice it meets. Then the game, in a window (on DISPLAY, or without one
SDL_VIDEODRIVER=dummy), loads each and takes a picture with the display, moves the cursor and takes the command.
WORKDIR/ds is kept and used again: remove it to play another match. The pictures: WORKDIR/ds/shots and WORKDIR/pc/shots. Exit status: 0 every choice answered with the display.
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import chapters  # noqa: E402
import drive  # noqa: E402
import ie2_match  # noqa: E402
import team_compare  # noqa: E402

# Of each game: its scenes, the class of the play screen, its settings file, the bot's word for it.
GAMES = {"ie1": (0x02197960, 0x02129AF4, "ie1.ini", " ie1"), "ie2": (0x0219B920, 0x0212A908, "ie2firestorm.ini", "")}
SCENES, PLAY_CLASS, SETTINGS, BOT = GAMES["ie2"]
CHOICES = {0xB: "duel", 0xD: "shot", 0x11: "block", 0x13: "save"}  # runtime/src/match_choice.h
SLOTS = {"play": 1, "duel": 2, "shot": 3, "block": 4, "save": 5}
RTC = "2026-07-01 12:00:00"  # the same clock each time: the match then goes the same way
TURNS = 60  # of 300 frames: about the first half


def u32(g, address: int) -> int:
    return struct.unpack("<I", g.read(address, 4))[0]


def state(g) -> int:
    """The state of the match's play screen, -1 when another screen is up."""
    play = u32(g, SCENES + 0x80)
    return u32(g, play + 8) if 0x02000000 <= play < 0x023F0000 and u32(g, play) == PLAY_CLASS else -1


def stamp(exe: str) -> str:
    return hashlib.sha256(Path(exe).read_bytes()).hexdigest()


def fresh(folder: Path) -> None:
    """A run starts from the save alone: not the progress the game kept beside it, nor the inputs of an older run."""
    for old in [*folder.glob("run.*"), folder / "inputs.txt"]:
        old.unlink(missing_ok=True)


def start(exe: str, sav: Path, folder: Path, extra: dict):
    folder.mkdir(parents=True, exist_ok=True)
    shutil.copy(sav, folder / "run.sav")
    return drive.Game(exe, str(folder), str(folder / "run.sav"),
                      {"NTR_RTC": RTC, **extra})


def stop(g) -> None:
    g.p.terminate()
    try:
        g.p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        g.p.kill()


def run_all(g, commands: str) -> None:
    for command in commands.split(";"):
        g.run(command)


def again(exe: str, sav: Path, moments: dict, folder: Path, first: Path) -> None:
    """The savestates of the moments for this build of the game (another build's are refused): the inputs of the
    first run, played again as they were."""
    lines = (first / "inputs.txt").read_text().splitlines()
    due = {frame: name for name, (_, frame) in moments.items()}
    fresh(folder)
    g = start(exe, sav, folder, {"NTR_INTERFACE": "original"})
    try:
        for line in lines[:max(due) + 1]:
            frame, keys, x, y = line.split()
            name = due.get(int(frame))
            if name:
                if state(g) != moments[name][0]:
                    sys.exit(f"{name}: state {state(g):#x}, the match did not go as the first time; remove {first} and start again")
                g.send(f"state save {SLOTS[name]}")
            g.step(keys, int(x), int(y))
    finally:
        stop(g)


def find_moments(exe: str, sav: Path, steps: list, folder: Path) -> dict:
    fresh(folder)
    g = start(exe, sav, folder, {"NTR_INTERFACE": "original"})
    found = {}
    try:
        run_all(g, chapters.BOOT)
        for line in steps:
            run_all(g, line)
        (folder / "manual").write_text("shot duel defense", encoding="utf-8")
        for turn in range(TURNS):
            g.run(f"bot 300{BOT}" + (" new" if turn == 0 else ""))
            now = state(g)
            name = CHOICES.get(now) or ("play" if now == 4 else None)
            if name and name not in found:
                g.run("w 40")
                if state(g) != now:
                    continue
                at = g.frame
                g.run(f"ss {SLOTS[name]}")
                g.run("w 4")
                g.run(f"shot {name}")
                found[name] = (now, at)
                print(f"{name}: kept at frame {g.frame}", flush=True)
            if len(found) == len(SLOTS):
                break
    finally:
        stop(g)
    return found


def show(exe: str, sav: Path, found: dict, ds: Path, folder: Path, size: str) -> dict:
    """For each moment, whether the command chosen on the display was taken by the game."""
    folder.mkdir(parents=True, exist_ok=True)
    settings = folder / SETTINGS
    settings.write_text("[video]\nwidescreen = 16:9\nfullscreen = false\n[ui]\nlanguage = " + team_compare.LANGUAGE + "\n", encoding="utf-8")  # the display is for widescreen
    shutil.copytree(ds / "savestates", folder / "savestates", dirs_exist_ok=True)
    g = start(exe, sav, folder, {"NTR_WINDOW": "1", "NTR_WINDOW_SIZE": size, "NTR_INTERFACE": "new", "NTR_BUTTON_PLAY": "1"})
    answers = {}
    try:
        g.run("w 60")
        for name, (before, _) in found.items():
            g.run(f"sl {SLOTS[name]}")
            g.run("w 20")
            g.run(f"shot {name}")
            if name == "play":
                continue
            g.run("k RIGHT 4 10")
            g.run(f"shot {name}-moved")
            log = folder / "log"
            seen = log.read_text(errors="replace").count("(the display)")
            g.run("k A 4 40")
            g.run(f"shot {name}-taken")
            took = log.read_text(errors="replace").count("(the display)") > seen
            answers[name] = took
            print(f"{name}: state {before:#x} -> {state(g):#x}, {'taken' if took else 'NOT taken'}", flush=True)
    finally:
        stop(g)
    return answers


def main() -> int:
    exe, saves, work = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]).resolve()
    chapter = sys.argv[4] if len(sys.argv) > 4 else "ie2-ch05"
    global SCENES, PLAY_CLASS, SETTINGS, BOT
    SCENES, PLAY_CLASS, SETTINGS, BOT = GAMES[chapter[:3]]
    team_compare.choose_game(exe)  # another language's cartridge: lower
    SCENES, PLAY_CLASS = SCENES - team_compare.SHIFT, PLAY_CLASS - team_compare.SHIFT
    if team_compare.SHIFT and BOT: SETTINGS = Path(exe).stem + ".ini"
    elif team_compare.SHIFT:  # IE2: the bot's other memory, and the settings named after the cartridge's stem
        SETTINGS, BOT, ie2_match.IE2EN_SHIFT = f"ie2firestorm-{team_compare.LANGUAGE}.ini", " ie2en", team_compare.SHIFT
    entry = json.loads((saves / "chapters.json").read_text(encoding="utf-8"))[chapter]
    sav = saves / entry["match_save"]
    kept = work / "ds" / "found.json"  # made once: the display can then be looked at again in seconds
    if kept.exists():
        found = json.loads(kept.read_text(encoding="utf-8"))
    else:
        found = find_moments(exe, sav, entry["match"], work / "ds")
        kept.write_text(json.dumps(found), encoding="utf-8")
        shutil.copy(work / "ds" / "inputs.txt", work / "inputs.txt")
        (work / "build").write_text(stamp(exe))
    if not found:
        print("no match reached")
        return 1
    if (work / "build").read_text() != stamp(exe):
        again(exe, sav, found, work / "ds", work)
        (work / "build").write_text(stamp(exe))
    answers = show(exe, sav, found, work / "ds", work / "pc", os.environ.get("NTR_WINDOW_SIZE", "1280x720"))
    return 0 if answers and all(answers.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
