#!/usr/bin/env python3
"""What can go wrong around IE1 or IE2 while it runs. Linux, in an X11 window (Xvfb will do), with the SDL3 headers.

usage: faults.py <game executable> <save> [case ...]   (the save must offer Continue, on the field; the .pak beside the
                                                        game; CFLAGS: where SDL3 is)

  pad       the gamepad in use is unplugged: the menu opens and says it; one that only lies there changes nothing;
  display   the window goes to a 144 Hz display, then to a 30 Hz one: the game goes on;
  sleep     the computer sleeps for 12 s: said in the log, and not taken for a stuck game;
  settings  the settings file is full of zeros: the last good copy, then, when that one is too, the defaults;
  full      the disk is full when the game saves: said, and written by itself once there is room;
  locked    nothing may be written from the start: the game runs, and says that it cannot save;
  cut       the card is lost at the moment the game writes its save: that save is whole, and the game goes on;
  sound     the sound's device is unplugged, or there is none at the start (only with a PulseAudio server to play with:
            PULSE=1, and an SDL built with it).
With KEEP=<folder>, pictures of the window go there. faults.c does all this to the game.
"""
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from card_loss import HERE, ROUTE, press, until

CASES = ("pad", "display", "sleep", "settings", "full", "locked", "cut", "sound")


def saving(down):
    """The field menu's Save line, from frame 1800 on."""
    keys, at = [], 1800
    for key, wait in [("X", 90)] + [("DOWN", 24)] * down + [("A", 194)] * 6 + [("B", 90)] * 4:
        keys.append(f"{at}-{at + 6}:{key}")
        at += 6 + wait
    return ";".join(keys)


class Game:
    def __init__(self, engine, save, shims, **env):
        self.folder = tempfile.TemporaryDirectory()
        self.at = Path(self.folder.name)
        self.faults, self.data, self.ini = self.at / "faults", self.at / "data", self.at / "data/game.ini"
        self.save, self.lose = self.data / "game.sav", self.at / "lose"
        self.faults.mkdir(), self.data.mkdir()
        shutil.copy(save, self.save)
        self.ini.write_text("[video]\nrenderer = software\nwidescreen = off\n[game]\nsuspend_state = false\n")
        # the save line of the field menu: IE1's menu has one line less above it
        self.route = ROUTE + ";" + saving(5 if Path(engine).name == "ie1" else 6)
        self.env = dict(os.environ, LD_PRELOAD=f"{shims}/faults.so", IE_FAULTS=str(self.faults), IE_FAULTS_ONLY=str(self.data),
                        SDL_AUDIO_DRIVER="dummy", SDL_VULKAN_LIBRARY=f"{shims}/lost_card.so", NTR_LOSE_CARD=str(self.lose),
                        NTR_GPU_API="vulkan", NTR_SCALE="1", NTR_DATA_DIR=str(self.data), NTR_CONFIG=str(self.ini),
                        NTR_SAVE=str(self.save), NTR_PRESENCE="0") | env
        self.engine, self.run, self.began = engine, None, 0

    def start(self, *route):
        env = self.env | ({"NTR_INPUT": route[0]} if route else {})
        self.out = open(self.at / "out", "a")
        self.run = subprocess.Popen([self.engine], env=env, cwd=self.at, stdout=self.out, stderr=self.out)
        self.began = time.time()

    def stop(self):
        self.run.terminate()
        self.run.wait()

    def text(self):
        """Every start's log; nothing can be written in one on a locked disk, so what was printed then."""
        logs = "".join(f.read_text(errors="replace") for f in sorted((self.data / "logs/sessions").glob("*.log")))
        return logs or (self.at / "out").read_text(errors="replace")

    def says(self, line, times=1, seconds=90):
        until(lambda: self.text().count(line) >= times or self.run.poll() is not None, seconds)
        assert self.run.poll() is None, "it stopped"

    def put(self, name, text=""):
        fresh = self.faults / (name + ".new")
        fresh.write_text(text)
        fresh.rename(self.faults / name)
        time.sleep(0.5)

    def goes_on(self):
        time.sleep(1)
        assert self.run.poll() is None and "fatal" not in self.text(), "it stopped"

    def picture(self, name):
        if keep := os.environ.get("KEEP"):
            time.sleep(1)
            subprocess.run(["import", "-window", "root", str(Path(keep) / f"{name}.png")], check=False)

    def running(self):
        self.says("[host] renderer: ")
        time.sleep(8)


def pad(g):
    g.start()
    g.running()
    g.put("pad")
    g.says("gamepad: Test gamepad")
    (g.faults / "pad").unlink()
    g.says("gamepad unplugged")
    time.sleep(1)
    assert "pause menu opened" not in g.text(), "nobody was playing with it"
    for held in ("", "12", ""):
        g.put("pad", held)
    (g.faults / "pad").unlink()
    g.says("unplugged, the one in use")
    g.says("pause menu opened")
    g.picture("pad")
    press(0xFF1B)
    g.says("game resumed")


def display(g):
    g.start()
    g.running()
    for hz in ("144 moved", "30", "60"):
        g.put("hz", hz)
        g.says(f"{hz.split()[0]}.000 Hz")
        g.goes_on()


def sleep(g):
    g.start()
    g.running()
    g.run.send_signal(signal.SIGSTOP)
    time.sleep(12)
    g.run.send_signal(signal.SIGCONT)
    g.says("the computer slept")
    time.sleep(3)
    g.goes_on()
    assert "may be stuck" not in g.text(), "taken for a stuck game"


def settings(g):
    chosen = g.ini.read_text() + "[ui]\nlanguage = it\n"
    g.ini.write_text(chosen)
    for start, damaged in enumerate(((), (g.ini,), (g.ini, Path(f"{g.ini}.bak")))):
        for file in damaged:
            file.write_bytes(bytes(len(chosen)))
        g.start()
        g.says("[host] renderer: ", start + 1)
        time.sleep(3)
        g.picture(f"settings-{start}")
        g.stop()
        assert ("language = it" in g.ini.read_text()) == (start < 2), "the player's choices"
    assert g.text().count(": the last good copy") == 1 and g.text().count(": the defaults") == 1


def full(g):
    was = g.save.read_bytes()
    g.start(g.route)
    time.sleep(27)
    g.put("disk", "full")
    g.says("could not write")
    g.picture("full")
    assert g.save.read_bytes() == was, "the old save"
    (g.faults / "disk").unlink()
    until(lambda: g.save.read_bytes() != was, 20)
    g.picture("full-written")
    g.goes_on()


def locked(g):
    was = g.save.read_bytes()
    g.put("disk", "locked")
    g.start(g.route)
    g.says("nothing can be written in the game's folder")
    g.picture("locked-start")
    g.says("could not write")
    g.picture("locked")
    assert g.save.read_bytes() == was, "the old save"
    g.goes_on()


def cut(g):
    was, part = g.save.read_bytes(), g.save.with_suffix(".iesave.part")
    g.start(g.route)
    until(lambda: part.exists() or g.save.read_bytes() != was)
    g.lose.touch()
    until(lambda: "savestate loaded at" in g.text())
    time.sleep(3)
    assert g.save.read_bytes() != was and not part.exists(), "the save"
    g.picture("cut")


def sinks(name=None, there=True):
    if there:
        return subprocess.run(["pactl", "load-module", "module-null-sink", f"sink_name={name}"], check=True, capture_output=True)
    for line in subprocess.run(["pactl", "list", "short", "modules"], capture_output=True, text=True).stdout.splitlines():
        if f"sink_name={name}" in line:
            subprocess.run(["pactl", "unload-module", line.split()[0]], check=True)


def sound(g):
    if not os.environ.get("PULSE"):
        return "left out"
    g.env["SDL_AUDIO_DRIVER"] = "nothing_like_it"
    g.start()
    g.says("audio output unavailable")
    g.running()
    g.goes_on()
    g.stop()
    g.env["SDL_AUDIO_DRIVER"] = "pulseaudio"
    playing = lambda: subprocess.run(["pactl", "list", "short", "sink-inputs"], capture_output=True, text=True).stdout.split()
    on = lambda name: playing() and f"{playing()[1]}\t{name}\t" in subprocess.run(
        ["pactl", "list", "short", "sinks"], capture_output=True, text=True).stdout
    sinks("speakers"), sinks("headset")
    try:
        subprocess.run(["pactl", "set-default-sink", "headset"], check=True)
        g.start()
        until(lambda: on("headset"))
        sinks("headset", False)
        until(lambda: on("speakers"), 10)
        g.goes_on()
    finally:
        sinks("headset", False), sinks("speakers", False)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as shims:
        for name in ("faults", "lost_card"):
            subprocess.run([os.environ.get("CC", "cc"), "-Wall", "-shared", "-fPIC", *os.environ.get("CFLAGS", "").split(),
                            "-o", f"{shims}/{name}.so", HERE / f"{name}.c", "-ldl"], check=True)
        for case in sys.argv[3:] or CASES:
            game = Game(str(Path(sys.argv[1]).resolve()), sys.argv[2], shims)
            try:
                print(case, globals()[case](game) or "ok", flush=True)
            except AssertionError:
                print(game.text()[-4000:])
                raise
            finally:
                for pid in subprocess.run(["pgrep", "-f", "^" + re.escape(game.engine)], capture_output=True, text=True).stdout.split():
                    if f"NTR_DATA_DIR={game.data}".encode() in Path(f"/proc/{pid}/environ").read_bytes():  # ours only
                        os.kill(int(pid), signal.SIGKILL)


if __name__ == "__main__":
    main()
