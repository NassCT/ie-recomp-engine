#!/usr/bin/env python3
"""The graphics card stops answering while IE1 or IE2 runs (runtime/src/card_loss.h). Linux, in an X11 window, with any
Vulkan driver, a software one too.

usage: card_loss.py <game executable> <save> [case ...]      (the save must offer Continue; the .pak beside the game)

lost_card.c stands between SDL and Vulkan and answers VK_ERROR_DEVICE_LOST from a given moment on. The cases:
  once      lost while the game runs: the program starts again and goes on from the same moment, with the card;
  card3d    the same, the card drawing the 3D too ([video] renderer = gpu);
  second    the same, with the second window;
  menu, pause, photo   lost while the game is stopped: the same, with the pause menu open;
  slow      lost in the slow motion of a goal replay: back to the match, not to the replay;
  launcher  as `once` when the launcher starts the game again (NTR_RESTART_EXIT_CODE);
  always    lost after each start: the second time, the game goes on without Vulkan.
With KEEP=<folder>, a picture of the window just before and just after goes there.
"""
import ctypes
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
CASES = ("once", "card3d", "second", "menu", "pause", "photo", "slow", "launcher", "always")
# Continue and the boxes after it
ROUTE = "600-606:START;806-812:A;1012-1018:TOUCH@128,96;1218-1224:A;1424-1430:A;1500-1530:LEFT;1530-1600:UP"
KEYS = {"menu": 0xFF1B, "pause": 0xFFBF, "photo": 0xFFC0}  # Escape; F2 and F3, bound below


def until(what, seconds=120):
    end = time.time() + seconds
    while time.time() < end:
        if what():
            return
        time.sleep(0.1)
    raise AssertionError("nothing came")


def press(keysym):
    x11, xtst = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6")
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    display = ctypes.c_void_p(x11.XOpenDisplay(None))
    for down in (1, 0):
        xtst.XTestFakeKeyEvent(display, x11.XKeysymToKeycode(display, keysym), down, 0)
        x11.XFlush(display)
        time.sleep(0.1)
    x11.XCloseDisplay(display)


def picture(how, when):
    if keep := os.environ.get("KEEP"):
        subprocess.run(["import", "-window", "root", str(Path(keep) / f"{how}-{when}.png")], check=False)


def game(how, engine, save, shim):
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        lose, data = folder / "lose", folder / "data"
        data.mkdir()
        shutil.copy(save, folder / "game.sav")
        config = folder / "game.ini"
        config.write_text("[video]\nrenderer = %s\nsecond_window = %s\n[keyboard]\npause = F2\nphoto_mode = F3\n[game]\nrewind = true\n"
                          "suspend_state = false\n" % ("gpu" if how == "card3d" else "software", "true" if how == "second" else "false"))
        env = dict(os.environ, SDL_VULKAN_LIBRARY=str(shim), SDL_AUDIO_DRIVER="dummy", NTR_SCALE="1", NTR_GPU_API="vulkan",
                   NTR_LOSE_CARD=str(lose), NTR_DATA_DIR=str(data), NTR_CONFIG=str(config), NTR_SAVE=str(folder / "game.sav"),
                   NTR_INPUT=ROUTE, NTR_PHOTO_REPLAY="1", NTR_PRESENCE="0")
        if how == "always":
            env["NTR_LOSE_CARD_ALWAYS"] = "1"
        if how == "slow":
            env.update(NTR_REPLAY_GOAL="1800", NTR_REPLAY_AT="1900")
        if how == "launcher":
            env["NTR_RESTART_EXIT_CODE"] = "75"
        out = folder / "out"

        def start():
            with open(out, "a") as to:
                return subprocess.Popen([engine], env=env, cwd=folder, stdout=to, stderr=to)

        def text():
            # one log for each start: nothing is printed by a game that started itself again
            return "".join(f.read_text(errors="replace") for f in sorted((data / "logs" / "sessions").glob("*.log")))

        began = time.time()
        run, child = start(), None
        try:
            until(lambda: "[host] renderer: " in text())
            if how != "always":
                if how == "slow":
                    until(lambda: "goal replay from" in text())
                    time.sleep(1)
                    press(0xFF54)  # Down: slower
                    time.sleep(2)
                else:
                    time.sleep(max(0, 32 - (time.time() - began)))  # the end of the route
                if how in KEYS:
                    press(KEYS[how])
                    time.sleep(3)
                picture(how, "before")
                lose.touch()
            if how == "launcher":
                assert run.wait(30) == 75, "the launcher is not asked"
                env.pop("NTR_INPUT")
                run = start()
            loads = 2 if how == "always" else 1
            until(lambda: text().count("savestate loaded at") >= loads, 60)
            time.sleep(4)
            picture(how, "after")
            said = text()
            assert said.count("started again after the graphics card was lost") == loads, "starts"
            assert ("(2 in a row)" in said) == (how == "always"), "in a row"
            names = re.findall(r"\[host\] renderer: (.*)", said)
            assert len(names) == loads + 1 and names[0] == names[1] and ("vulkan" in names[-1]) != (how == "always"), names
            if how == "slow":
                assert said.index("back to the match") < said.index("slot 0 saved"), "the past was kept"
            print(how, "ok", flush=True)
        except AssertionError:
            print(text()[-int(os.environ.get("TAIL", "5000")):])
            raise
        finally:
            for pid in subprocess.run(["pgrep", "-f", "^" + re.escape(str(engine))], capture_output=True, text=True).stdout.split():
                if f"NTR_DATA_DIR={data}".encode() in Path(f"/proc/{pid}/environ").read_bytes():  # ours only
                    os.kill(int(pid), 9)
            run.wait()


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as folder:
        shim = Path(folder) / "lost_card.so"
        subprocess.run([os.environ.get("CC", "cc"), "-Wall", "-shared", "-fPIC", "-o", shim, HERE / "lost_card.c", "-ldl"], check=True)
        for how in sys.argv[3:] or CASES:
            game(how, str(Path(sys.argv[1]).resolve()), sys.argv[2], shim)


if __name__ == "__main__":
    main()
