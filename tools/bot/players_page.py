"""Opens IE2's "Players" screen in the real game, as the cartridge has it and as the page of the window
(docs/features/NATIVE-SCREENS.md), and takes a picture of each. Needs a game built from your own cartridge.

  xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/bot/players_page.py EXE SAV WORKDIR

SAV is a save of French Firestorm; it is copied, never changed. The pictures are in WORKDIR/<ds|page>/shots.
Exit status: 0 the page opened in the place of the screen, with its sounds, and B goes back to the menu; 1 if not.
"""
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import chapters  # noqa: E402
import drive  # noqa: E402
import team_compare as team  # noqa: E402

PLAYERS = (0x71, 0x71)
FIELD_MENU = (0x83, 0x8D)
SOUND_ERROR = 0x020FA1EC  # the sound library's last error: a sound the page asks for wrongly is only silent


def run(exe: str, sav: str, folder: Path, native: bool) -> tuple:
    """The scene of each screen, the scene's object (0: no DS screen runs), what the page keeps, then the sound
    library's error after a move and the scenes after B."""
    folder.mkdir(parents=True, exist_ok=True)
    shutil.copy(sav, folder / "run.sav")
    g = drive.Game(exe, str(folder), str(folder / "run.sav"),
                   {"NTR_WINDOW": "1", "NTR_WINDOW_SIZE": "1280x720", "NTR_NATIVE_SCREENS": "1" if native else "0"})
    try:
        for command in chapters.BOOT.split(";"):
            g.run(command)
        g.run("shot field")
        team.press(g, "X", 90)
        g.run("shot menu")
        team.press(g, "A", 150)
        g.run("shot players")
        g.run("w 3")
        shown = team.scene(g), team.u32(g, team.SCENES + 0x80), team.held(g)
        g.run(f"poke {SOUND_ERROR:x} 00000000")
        team.press(g, "DOWN", 30)
        error = team.u32(g, SOUND_ERROR)
        team.press(g, "B", 200)
        g.run("shot left")
        g.run("w 3")
        return *shown, error, team.scene(g)
    finally:
        g.p.terminate()
        g.p.wait(timeout=30)


def main() -> int:
    exe, sav, work = sys.argv[1], sys.argv[2], Path(sys.argv[3]).resolve()
    opened = {}
    for name, native in (("ds", False), ("page", True)):
        scene, screen, held, error, left = run(exe, sav, work / name, native)
        print(f"{name}: scenes {[hex(s) for s in scene]}, DS screen {'running' if screen else 'not running'}, "
              f"{sum(1 for p in held[1] if p[0]) if held else 0} players, sound error {error:#x}, "
              f"B goes to {[hex(s) for s in left]}")
        opened[name] = scene == PLAYERS and bool(held) and bool(screen) != native and not error and left == FIELD_MENU
    print("the page opens in the place of the DS screen" if all(opened.values()) else "NOT right: look at the pictures")
    return 0 if all(opened.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
