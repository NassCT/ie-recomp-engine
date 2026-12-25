#!/usr/bin/env python3
"""How much the picture moves from one refresh of the display to the next ([video] interpolate_3d;
runtime/src/smooth_clock.h, frame_between.h).

  python3 tools/smooth_check.py EXE SAVE INPUTS FIRST-LAST OUT [--hz 120] [--scale 3] [--rtc "2026-12-08 01:00:00"]

Plays the same inputs three times in a window without a screen (SDL's offscreen driver), dumps every picture
the window shows during the frames FIRST to LAST (NTR_PRESENT_DUMP) and puts each one on the refresh it is
shown at, a refresh with nothing new repeating the last: "game" (no pictures in between), "60" (the picture
halfway, as on a 60 Hz display) and "every" (one per refresh). Then measures how far patches of the
picture move at each refresh, in DS pixels, how much later the motion is shown (when both ways end at the same
place), and writes OUT/strip.png: the same line of pixels, refresh after refresh, a moving edge drawing its own
way down (steps: the picture stutters; a slope: it does not).

SAVE is copied, never changed. INPUTS: an inputs.txt of tools/bot/drive.py ("frame keys x y" lines), or a
recording of the game (NTR_RECORD). OUT holds pictures of the game: never in a repository.
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

try:
    import numpy as np
    from PIL import Image, ImageDraw
except ImportError:  # video_clip.py only takes recording() and DS_HZ, which do without
    np = Image = ImageDraw = None

DS_HZ = 33513982 / (263 * 2130)
MODES = {"game": ("0", 0), "60": ("1", 60), "every": ("1", 1)}  # NTR_INTERPOLATE, the display's rate (1: --hz)


def recording(inputs: Path, out: Path, rtc: str) -> None:
    """drive.py's inputs, one line per frame, as a recording (NTR_REPLAY)."""
    text = inputs.read_text(encoding="utf-8")
    if ":" in text.split("\n", 1)[0]:
        out.write_text(text, encoding="utf-8")
        return
    spans: list[list] = []
    for line in text.splitlines():
        frame, keys, x, y = line.split()
        held = [] if keys == "-" else keys.split("+")
        if int(x) >= 0:
            held.append(f"TOUCH@{x},{y}")
        name, frame = "+".join(held), int(frame)
        if name and spans and spans[-1][2] == name and spans[-1][1] == frame - 1:
            spans[-1][1] = frame
        elif name:
            spans.append([frame, frame, name])
    out.write_text(f"# rtc {rtc}\n" + "".join(f"{a}-{b}:{k}\n" for a, b, k in spans), encoding="utf-8")


def play(args, mode: str, folder: Path) -> str:
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "shown").mkdir(parents=True)
    shutil.copyfile(args.save, folder / "game.sav")
    recording(args.inputs, folder / "inputs.rec", args.rtc)
    (folder / "game.ini").write_text(
        f"[video]\nlayout = stacked\nwindow_scale = {args.scale}\nfullscreen = false\nwidescreen = off\n"
        f"filter = nearest\napi = opengl\n[ui]\nachievement_popups = false\n", encoding="utf-8")
    interpolate, hz = MODES[mode]
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", NTR_FAST="1", NTR_MUTE="1", NTR_MODS="",
               NTR_CONFIG=str(folder / "game.ini"), NTR_SAVE=str(folder / "game.sav"), NTR_DATA_DIR=str(folder),
               NTR_REPLAY=str(folder / "inputs.rec"), NTR_3D_SCALE=str(args.scale), NTR_INTERPOLATE=interpolate,
               NTR_DISPLAY_HZ=str(args.hz if hz == 1 else hz or 60), NTR_PRESENT_DUMP=str(folder / "shown"),
               NTR_PRESENT_FRAMES=f"{args.first}-{args.last}", NTR_EXIT_FRAME=str(args.last + 1))
    env.pop("NTR_HEADLESS", None)
    run = subprocess.run([str(args.exe)], cwd=args.exe.parent, env=env, capture_output=True, text=True, errors="replace")
    (folder / "log").write_text(run.stdout + run.stderr, encoding="utf-8")
    return run.stdout + run.stderr


def refreshes(folder: Path, hz: float) -> list[tuple[Path, int, int]]:
    """The picture on the display at each refresh: (file, its DS frame, how far between two 3D frames, %)."""
    shown = []
    for path in sorted((folder / "shown").glob("*.bmp")):
        frame, offset, way = map(int, re.fullmatch(r"(\d+)-(\d+)-(\d+)", path.stem).groups())
        shown.append((frame + offset / 10000, path, frame, way))
    if not shown:
        raise SystemExit(f"{folder}: nothing was shown (see its log)")
    per_frame = round(hz / DS_HZ) if abs(hz / DS_HZ / round(hz / DS_HZ) - 1) < 0.005 else hz / DS_HZ
    out, at, i = [], shown[0][0], 0
    while at <= shown[-1][0] + 1e-3:
        while i + 1 < len(shown) and shown[i + 1][0] <= at + 1e-3:
            i += 1
        out.append(shown[i][1:])
        at += 1 / per_frame
    return out


def grey(path: Path, scale: int, screen: int) -> np.ndarray:
    im = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    h = im.shape[0] // 2
    return im[h * screen:h * (screen + 1)]


def best_shift(a: np.ndarray, b: np.ndarray, reach: int, at: tuple[int, int] = (0, 0)) -> tuple[float, int, int]:
    """The whole shift that fits best, `reach` around `at`: (mean difference, x, y); the shortest of equals."""
    r = reach + max(map(abs, at))
    inner, best = a[r:-r, r:-r], None
    for dy in range(at[1] - reach, at[1] + reach + 1):
        for dx in range(at[0] - reach, at[0] + reach + 1):
            d = float(np.abs(b[r + dy:b.shape[0] - r + dy, r + dx:b.shape[1] - r + dx] - inner).mean())
            if best is None or (round(d, 5), abs(dx) + abs(dy)) < (round(best[0], 5), abs(best[1]) + abs(best[2])):
                best = (d, dx, dy)
    return best


def smaller(a: np.ndarray, by: int) -> np.ndarray:
    h, w = a.shape[0] // by, a.shape[1] // by
    return a[:h * by, :w * by].reshape(h, by, w, by).mean((1, 3))


def shift(a: np.ndarray, b: np.ndarray, scale: int, reach: int) -> tuple[float, float] | None:
    """How far what `a` shows has moved in `b` (x, y, in pixels), to a fraction of a pixel: the best whole
    shift (`reach` in DS pixels), refined by the gradients. None when the patch is plain or nothing fits."""
    if a.std() < 6:
        return None
    _, x, y = best_shift(smaller(a, scale), smaller(b, scale), reach)
    if abs(x) == reach or abs(y) == reach:
        return None
    d, dx, dy = best_shift(a, b, scale, (x * scale, y * scale))
    if d > 12:
        return None
    r = scale + max(abs(x), abs(y)) * scale + 1
    inner = a[r:-r, r:-r]
    if d < 0.05:
        return float(dx), float(dy)
    moved = b[r + dy - 1:b.shape[0] - r + dy + 1, r + dx - 1:b.shape[1] - r + dx + 1]
    gx, gy = (moved[1:-1, 2:] - moved[1:-1, :-2]) / 2, (moved[2:, 1:-1] - moved[:-2, 1:-1]) / 2
    diff = inner - moved[1:-1, 1:-1]
    m = np.array([[(gx * gx).sum(), (gx * gy).sum()], [(gx * gy).sum(), (gy * gy).sum()]])
    if np.linalg.cond(m) > 1e4:
        return float(dx), float(dy)
    fx, fy = np.linalg.solve(m, [(gx * diff).sum(), (gy * diff).sum()])
    return dx + float(np.clip(fx, -1, 1)), dy + float(np.clip(fy, -1, 1))


def motion(pictures: list[np.ndarray], scale: int, reach: int) -> list[tuple[float, float]]:
    """At each refresh, how far the picture moved (DS pixels): the median of a grid of patches."""
    out = []
    size = 40 * scale
    for a, b in zip(pictures, pictures[1:]):
        if a is b or np.array_equal(a, b):
            out.append((0.0, 0.0))
            continue
        found = []
        for y in range(8 * scale, a.shape[0] - size, 44 * scale):
            for x in range(8 * scale, a.shape[1] - size, 50 * scale):
                s = shift(a[y:y + size, x:x + size], b[y:y + size, x:x + size], scale, reach)
                if s:
                    found.append(s)
        out.append(tuple(np.median(np.array(found), axis=0) / scale) if found else (float("nan"),) * 2)
    return out


def delay(game: np.ndarray, shown: np.ndarray) -> float | None:
    """How much later, in refreshes, `shown` goes the way of `game` (positions at each refresh): what separates
    them along the way, for the way made."""
    n = min(len(game), len(shown))
    a, b = game[:n], shown[:n]
    made = np.hypot(*np.diff(a, axis=0).T).sum()
    if made < 10 or np.abs(a[-1] - b[-1]).max() > 1:  # still, or measured on other things
        return None
    around = a[np.minimum(np.arange(n) + 6, n - 1)] - a[np.maximum(np.arange(n) - 6, 0)]
    along = around / np.maximum(np.hypot(*around.T), 1e-9)[:, None]
    return float(((a - b) * along).sum() / made)


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("exe", type=Path), p.add_argument("save", type=Path), p.add_argument("inputs", type=Path)
    p.add_argument("frames"), p.add_argument("out", type=Path)
    p.add_argument("--hz", type=float, default=120), p.add_argument("--scale", type=int, default=3)
    p.add_argument("--rtc", default="2026-12-08 01:00:00")
    p.add_argument("--screen", type=int, default=1, help="0: top, 1: bottom")
    p.add_argument("--row", type=int, default=120, help="the line of DS pixels the strip follows")
    p.add_argument("--modes", default="game,60,every")
    p.add_argument("--keep", action="store_true", help="do not play: what an earlier run left in OUT")
    p.add_argument("--pictures", action="store_true", help="leave the pictures in OUT once measured")
    args = p.parse_args()
    args.exe, args.out = args.exe.resolve(), args.out.resolve()
    args.first, args.last = map(int, args.frames.split("-"))
    strips, ways = [], {}
    for mode in args.modes.split(","):
        folder = args.out / mode
        if not args.keep:
            log = play(args, mode, folder)
            for line in log.splitlines():
                if "frames in between:" in line or "every refresh" in line or "more pictures than" in line or "unhandled" in line:
                    print("   ", line)
        saved = args.out / f"{mode}.npz"
        if (folder / "shown").is_dir():
            shown = refreshes(folder, args.hz)
            cache = {f: grey(f, args.scale, args.screen) for f in {s[0] for s in shown}}
            pictures = [cache[s[0]] for s in shown]
            row = pictures[0].shape[0] * args.screen + args.row * args.scale
            np.savez_compressed(saved, moves=np.array(motion(pictures, args.scale, 8)), different=len(cache),
                                strip=np.stack([np.asarray(Image.open(s[0]).convert("RGB"))[row] for s in shown[:96]]))
            if not args.pictures:  # several MB each
                shutil.rmtree(folder / "shown")
        data = np.load(saved)
        moves = data["moves"]
        length = np.hypot(moves[:, 0], moves[:, 1])
        known = length[~np.isnan(length)]
        still = float((known < 0.02).mean()) if len(known) else 0
        print(f"{mode:>5}: {len(moves) + 1} refreshes, {data["different"]} different pictures; at each refresh the picture moves "
              f"{known.mean():.3f} DS px on average (from {known.min():.3f} to {known.max():.3f}, spread {known.std():.3f}), "
              f"not at all on {still:.0%}; {np.isnan(length).sum()} not measured")
        print("       " + " ".join("?" if np.isnan(v) else f"{v:.2f}" for v in length[:24]))
        ways[mode] = np.cumsum(np.nan_to_num(moves), axis=0)
        if mode != "game" and "game" in ways:  # both saw the same motion: how much later, on average
            late = delay(ways["game"], ways[mode])
            if late is not None:
                print(f"       later than the game's own pictures by {late / args.hz * 1000:.1f} ms on average")
        strips.append((mode, data["strip"]))
    width = strips[0][1].shape[1]
    im = Image.new("RGB", (width, sum(len(s) * 3 + 16 for _, s in strips)), "white")
    y = 0
    for mode, s in strips:
        text = {"game": "without: the game's own pictures", "60": "with, as on a 60 Hz display", "every": "with, one per refresh"}[mode]
        ImageDraw.Draw(im).text((4, y + 2), f"{text} ({args.hz:.0f} Hz, time goes down)", fill="black")
        im.paste(Image.fromarray(s).resize((width, len(s) * 3), Image.NEAREST), (0, y + 16))
        y += len(s) * 3 + 16
    im.save(args.out / "strip.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
