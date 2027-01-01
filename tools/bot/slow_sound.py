#!/usr/bin/env python3
"""The sound of IE1 or IE2 on a machine too slow for the game: what the device gets is written to a file, and its holes are
counted. Linux, in an X11 window (Xvfb will do).

usage: slow_sound.py <game executable> <save> [stall ...]      (the save must offer Continue, on a field with music; the
                                                                .pak beside the game)
Each stall is NTR_STALL's: "1:12" waits 12 ms more at each frame, "90:100" 100 ms every 90 frames, "0" not at all.
Fails on a hole. The pacing alone, on a chord: tools/tests/cpp/sound_stretch_test.cpp.
"""
import array
import itertools
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from card_loss import ROUTE

STALLS = ("0", "1:7", "1:10", "1:15", "1:23", "90:100")
SECONDS = 16


def holes(samples, rate, least=0.003):
    """The stretches of silence of `least` seconds or more, in seconds."""
    loud = (abs(a) > 3 or abs(b) > 3 for a, b in zip(samples[::2], samples[1::2]))
    lengths = (sum(1 for _ in run) / rate for is_loud, run in itertools.groupby(loud) if not is_loud)
    return [s for s in lengths if s >= least]


def listen(engine, save, stall):
    with tempfile.TemporaryDirectory() as folder:
        at = Path(folder)
        shutil.copy(save, at / "game.sav")
        (at / "game.ini").write_text("[video]\nrenderer = software\nwidescreen = off\n[game]\nsuspend_state = false\n")
        env = dict(os.environ, SDL_AUDIO_DRIVER="disk", SDL_AUDIO_DISK_OUTPUT_FILE=str(at / "sound"), NTR_DATA_DIR=folder,
                   NTR_CONFIG=str(at / "game.ini"), NTR_SAVE=str(at / "game.sav"), NTR_INPUT=ROUTE, NTR_PRESENCE="0",
                   NTR_PACING_LOG="1", NTR_SCALE="1")
        if stall != "0":
            env["NTR_STALL"] = f"1500-999999/{stall}"
        with open(at / "log", "w") as out:
            run = subprocess.Popen([engine], env=env, cwd=folder, stdout=out, stderr=out)
        time.sleep(30 + SECONDS)
        run.terminate()
        run.wait()
        log = (at / "log").read_text(errors="replace")
        rate = int(re.search(r"(\d+) Hz, 2 channels", log)[1])
        samples = array.array("h", (at / "sound").read_bytes()[-rate * 4 * SECONDS:])
        assert max(samples) > 300, "no music there"
        pace = [float(x) for x in re.findall(r"([\d.]+) fps", log)][-10:]
        return holes(samples, rate), sum(pace) / len(pace)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    failed = False
    for stall in sys.argv[3:] or STALLS:
        found, pace = listen(str(Path(sys.argv[1]).resolve()), sys.argv[2], stall)
        failed |= bool(found)
        print(f"{stall}: {pace:.0f} frames a second, {len(found) / SECONDS:.1f} holes a second, "
              f"{1000 * sum(found) / SECONDS:.0f} ms of sound lost in each", flush=True)
    sys.exit(failed)


if __name__ == "__main__":
    main()
