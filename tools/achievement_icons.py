#!/usr/bin/env python3
"""The achievements' icons (config/<game>/achievements/icons/*.png), drawn with ImageMagick.

Usage:

  python3 tools/achievement_icons.py                # draw IE2's icons that do not exist yet
  python3 tools/achievement_icons.py --force        # redraw every icon, replacing existing files

Each icon is a 64x64 PNG with 8 bits per channel, the format SDL_LoadPNG reads. They contain
only shapes and text, no game graphics, so they can ship with the release. Text is set in
Liberation Sans Bold (SIL OFL). An icon already present may be a hand-made replacement, so it
is left alone unless --force is given. Every IE2 icon (ie2fr) is drawn here, in a fire palette
of oranges and reds.
"""

import math
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

_ARGS = sys.argv[1:]
# "--game <name>" (a trailing "--game" with no value is ignored).
GAME = _ARGS[_ARGS.index("--game") + 1] if "--game" in _ARGS[:-1] else "ie2fr"
FORCE = "--force" in _ARGS
ICONS = ROOT / "config" / GAME / "achievements" / "icons"

_FONT_CANDIDATES = ("/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
                    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf")
FONT = next((path for path in _FONT_CANDIDATES if Path(path).exists()), _FONT_CANDIDATES[0])
# ImageMagick 7 installs "magick"; version 6 only has "convert".
MAGICK = ["magick"] if shutil.which("magick") else ["convert"]

# Shared shapes, as ImageMagick -draw primitives.
BOOK_PAGES = ("polygon 14,14 31,18 31,40 14,36", "polygon 50,14 33,18 33,40 50,36")
HEADS = ("circle 20,18 20,24", "circle 44,18 44,24", "circle 32,15 32,22")
SIDE_BODIES = ("roundrectangle 13,25 27,36 5,5", "roundrectangle 37,25 51,36 5,5")
MIDDLE_BODY = "roundrectangle 24,23 40,38 6,6"

LEVELS = (10, 25, 50, 75, 99)
MEMBER_COUNTS = (16, 30, 50, 100)
PLAY_HOURS = (10, 50, 100)


def magick(*args: str, out: Path):
    """Draw args on a transparent 64x64 canvas into out, unless it exists and --force is absent."""
    if out.exists() and not FORCE:
        return
    command = [*MAGICK, "-size", "64x64", "xc:none", *args, "-depth", "8", f"PNG32:{out}"]
    subprocess.run(command, check=True)


def draw(*primitives: str) -> list[str]:
    """One -draw option per primitive."""
    options = []
    for primitive in primitives:
        options += ["-draw", primitive]
    return options


def frame(fill: str, border: str) -> list[str]:
    """The rounded tile every icon sits on: a border colour around a fill colour."""
    return ["-fill", border, *draw("roundrectangle 1,1 62,62 10,10"),
            "-fill", fill, *draw("roundrectangle 4,4 59,59 8,8")]


def text(value: str, size: int, color: str, y: int) -> list[str]:
    """value centred horizontally, y pixels below the centre."""
    return ["-font", FONT, "-pointsize", str(size), "-fill", color,
            "-gravity", "center", "-annotate", f"+0{y:+d}", value,
            "-gravity", "northwest"]


def star(x: float, y: float, r: float) -> str:
    """A -draw polygon for a five-pointed star of outer radius r centred on (x, y)."""
    points = []
    for k in range(10):
        radius = r * 0.42 if k % 2 else r
        angle = math.pi * k / 5 - math.pi / 2
        points.append(f"{x + radius * math.cos(angle):.1f},{y + radius * math.sin(angle):.1f}")
    return "polygon " + " ".join(points)


def chapter_icon(n: int, fill: str, border: str, page: str) -> list[str]:
    """A chapter: an open book with the chapter number under it."""
    return [*frame(fill, border), "-fill", page, *draw(*BOOK_PAGES),
            *text(str(n), 20 if n >= 10 else 22, page, 17)]


def level_icon(n: int, fill: str, border: str, star_fill: str) -> list[str]:
    """A team level: a star with the level under it."""
    return [*frame(fill, border), "-fill", star_fill, *draw(star(32, 20, 14)),
            *text(str(n), 20, "#ffffff", 18)]


def members_icon(n: int, fill: str, border: str, side: str, middle: str) -> list[str]:
    """A team size: three people with the count under them."""
    return [*frame(fill, border), "-fill", side, *draw(*HEADS, *SIDE_BODIES),
            "-fill", middle, *draw(MIDDLE_BODY),
            *text(str(n), 16 if n >= 100 else 18, "#ffffff", 18)]


def draw_ie2():
    """IE2's icons (config/ie2fr/achievements/achievements.json)."""
    # First save: a football.
    spokes = (("32,24", "32,13"), ("39,29", "50,26"), ("36,37", "43,47"), ("28,37", "21,47"), ("25,29", "14,26"))
    football = ["-fill", "#ffffff", "-stroke", "#1c1917", "-strokewidth", "2", *draw("circle 32,32 32,12"),
                "-fill", "#1c1917", "-stroke", "none", *draw("polygon 32,24 39,29 36,37 28,37 25,29"),
                "-strokewidth", "2", "-stroke", "#1c1917",
                *draw(*(f"line {start} {end}" for start, end in spokes))]
    magick(*frame("#ea580c", "#7c2d12"), *football, out=ICONS / "first_save.png")

    for n in range(2, 11):
        magick(*chapter_icon(n, "#dc2626", "#7f1d1d", "#fff7ed"), out=ICONS / f"chapter_{n:02d}.png")

    # Story finished: a lightning bolt.
    magick(*frame("#1c1917", "#f97316"), "-fill", "#facc15",
           *draw("polygon 36,8 16,36 30,36 24,56 48,26 34,26 42,8"), out=ICONS / "story_finished.png")

    for n in LEVELS:
        magick(*level_icon(n, "#f59e0b", "#78350f", "#fef3c7"), out=ICONS / f"level_{n}.png")
    for n in MEMBER_COUNTS:
        magick(*members_icon(n, "#c2410c", "#431407", "#fed7aa", "#ffedd5"), out=ICONS / f"members_{n}.png")

    # Play time: a clock with the hours under it.
    for n in PLAY_HOURS:
        magick(*frame("#b45309", "#451a03"), "-fill", "#fffbeb", *draw("circle 32,21 32,8"),
               "-stroke", "#451a03", "-strokewidth", "3", *draw("line 32,21 32,12", "line 32,21 39,24"),
               "-stroke", "none", *text(f"{n}h", 14 if n >= 100 else 16, "#ffffff", 18),
               out=ICONS / f"play_{n}h.png")


def main() -> int:
    if not shutil.which(MAGICK[0]):
        sys.exit("error: ImageMagick (magick or convert) not found")
    if not Path(FONT).exists():
        sys.exit(f"error: {FONT} not found (Liberation fonts)")
    ICONS.mkdir(parents=True, exist_ok=True)
    draw_ie2()
    print(f"icons in {ICONS}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
