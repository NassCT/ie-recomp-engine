#!/usr/bin/env python3
"""A video (MP4) of a moment of a recorded session, played again at any resolution.

  python3 tools/video_clip.py EXE SESSION.txt SAVE.sav FIRST-LAST OUT.mp4 [--scale 4] [--screen both|top|bottom]
                              [--set NTR_SMOOTH_MODELS=1 ...] [--against NTR_SMOOTH_MODELS=0 ...]

The game records each session: logs/replays/<session>.txt (the buttons) and <session>.sav (the save it began with).
This plays it again in a window without a screen (SDL's offscreen driver) and films the frames FIRST to LAST (60 a
second), pictures in between and sound included. Nothing is filmed while playing, so a slow PC gives the same video.
--set: variables for the game. --against: a second pass with these ones, shown on the left of the first.

SAVE is copied, never changed. Needs ffmpeg. The video shows the game: never in a repository.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from smooth_check import DS_HZ, recording  # noqa: E402

RATE = 60
NAME = re.compile(r"(\d+)-(\d+)-(\d+)\.bmp")


def place(name: str, first: int) -> int:
    """The number of the video's picture that the file of NTR_PRESENT_DUMP is first seen on."""
    frame, offset, _ = map(int, NAME.fullmatch(name).groups())
    return round((frame - first + offset / 10000) * RATE / DS_HZ)


def film(args, folder: Path, extra: dict[str, str]) -> tuple[Path, Path]:
    """Plays the session; (the video without sound, the sound of the whole session)."""
    shown = folder / "shown"
    shown.mkdir(parents=True)
    shutil.copyfile(args.save, folder / "game.sav")
    recording(args.session, folder / "inputs.rec", args.rtc)
    (folder / "game.ini").write_text(
        f"[video]\nlayout = stacked\nwindow_scale = {args.scale}\nfullscreen = false\nwidescreen = off\n"
        f"filter = nearest\napi = opengl\nrenderer = software\nresolution_3d = {args.scale}\n"
        f"[ui]\nachievement_popups = false\n", encoding="utf-8")
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", NTR_FAST="1", NTR_MODS="",
               NTR_CONFIG=str(folder / "game.ini"), NTR_SAVE=str(folder / "game.sav"), NTR_DATA_DIR=str(folder),
               NTR_REPLAY=str(folder / "inputs.rec"), NTR_WAV=str(folder / "sound.wav"), NTR_INTERPOLATE="1",
               NTR_DISPLAY_HZ=str(RATE), NTR_PRESENT_DUMP=str(shown), NTR_EXIT_FRAME=str(args.last + 1),
               NTR_PRESENT_FRAMES=f"{args.first}-{args.last}", **extra)
    env.pop("NTR_HEADLESS", None)
    if args.first > 90:
        env["NTR_LIGHT_FRAMES"] = f"1-{args.first - 90}"  # not filmed: drawn small, to get there sooner
    count = round((args.last + 1 - args.first) * RATE / DS_HZ)
    video, encoder, last, at = folder / "video.mp4", None, None, 0
    with open(folder / "log", "w", encoding="utf-8") as log:
        game = subprocess.Popen([str(args.exe)], cwd=args.exe.parent, env=env, stdout=log, stderr=log)
        # The pictures are large: each goes to ffmpeg as soon as the next one exists, and is deleted.
        while True:
            over = game.poll() is not None
            names = sorted(p.name for p in shown.glob("*.bmp"))
            for name in names if over else names[:-1]:
                if encoder is None:
                    encoder = subprocess.Popen(
                        ["ffmpeg", "-y", "-loglevel", "error", "-f", "image2pipe", "-framerate", str(RATE), "-c:v", "bmp",
                         "-i", "-", "-c:v", "libx264", "-crf", "12", "-preset", "veryfast", str(video)], stdin=subprocess.PIPE)
                until = min(place(name, args.first), count)
                while last is not None and at < until:
                    encoder.stdin.write(last)
                    at += 1
                last = (shown / name).read_bytes()
                (shown / name).unlink()
            if over:
                break
            time.sleep(0.05)
    if last is None:
        raise SystemExit(f"nothing was shown: does the session reach frame {args.first}?\n" + (folder / "log").read_text(errors="replace")[-800:])
    while at < count:
        encoder.stdin.write(last)
        at += 1
    encoder.stdin.close()
    if encoder.wait():
        raise SystemExit("ffmpeg failed")
    return video, folder / "sound.wav"


def variables(pairs: list[str]) -> dict[str, str]:
    wrong = [p for p in pairs if "=" not in p]
    if wrong:
        raise SystemExit(f"NAME=VALUE expected: {wrong[0]}")
    return dict(p.split("=", 1) for p in pairs)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("exe", type=lambda p: Path(p).resolve())
    ap.add_argument("session", type=Path)
    ap.add_argument("save", type=Path)
    ap.add_argument("frames", help="FIRST-LAST")
    ap.add_argument("out", type=Path)
    ap.add_argument("--scale", type=int, default=4)
    ap.add_argument("--screen", choices=("both", "top", "bottom"), default="both")
    ap.add_argument("--set", nargs="*", default=[], metavar="NAME=VALUE")
    ap.add_argument("--against", nargs="*", metavar="NAME=VALUE")
    ap.add_argument("--rtc", default="2026-12-08 01:00:00", help="the clock, for the inputs of tools/bot/drive.py")
    args = ap.parse_args()
    args.first, args.last = map(int, args.frames.split("-"))
    if not shutil.which("ffmpeg"):
        raise SystemExit("ffmpeg is needed (https://ffmpeg.org)")
    with tempfile.TemporaryDirectory() as tmp:
        ways = [variables(args.set)] if args.against is None else [variables(args.against), variables(args.set)]
        made = [film(args, Path(tmp) / str(i), way) for i, way in enumerate(ways)]
        cut = {"both": "null", "top": "crop=iw:ih/2:0:0", "bottom": "crop=iw:ih/2:0:ih/2"}[args.screen]
        graph = ";".join(f"[{i}:v]{cut}[v{i}]" for i in range(len(made)))
        graph += ";" + "".join(f"[v{i}]" for i in range(len(made))) + (f"hstack={len(made)}[v]" if len(made) > 1 else "null[v]")
        start = (args.first - 1) / DS_HZ
        args.out.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", *(a for video, _ in made for a in ("-i", str(video))),
                        "-ss", f"{start:.4f}", "-i", str(made[-1][1]), "-filter_complex", graph, "-map", "[v]", "-map", f"{len(made)}:a",
                        "-c:v", "libx264", "-crf", "20", "-preset", "slow", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "160k",
                        "-shortest", "-movflags", "+faststart", str(args.out)], check=True)
    print(args.out)


if __name__ == "__main__":
    main()
