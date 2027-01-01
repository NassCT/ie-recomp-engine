"""Interactive driver for the recompiled game's bot mode (NTR_BOT_TO / NTR_BOT_FROM).

Server:  python3 drive.py serve EXE WORKDIR SAV [extra env K=V ...]
  Starts the game headless with NTR_BOT_EVERY=1; the game waits on the bot every frame, so it is
  paused between commands. NTR_WINDOW=1 among the extra variables opens the game's window instead
  (on DISPLAY, e.g. an Xvfb): with NTR_VIRTUAL_PAD, a gamepad's input (the gamepad stylus) then
  reaches the game alongside the bot's, on the frames that variable names. PAK=<file> plays another
  data package than the one beside EXE (another version: PAK=build/cmake-rel-ie2fr/game/ie2blizzard.pak). Commands come over a Unix socket WORKDIR/ctl, one per connection:
    k KEYS HOLD WAIT      hold KEYS ('A', 'A+B', ...) HOLD frames then release for WAIT frames
    t X Y HOLD WAIT       touch bottom screen at X,Y
    drag X0 Y0 X1 Y1 N W  touch dragged over N frames, then WAIT
    path N W X0 Y0 X1 Y1 ...  touch held on X0,Y0 for 3 frames, then dragged through every point,
                          N frames per segment, then released for W frames (a stylus path in a match)
    w N                   wait N frames with nothing held
    shot NAME             BMP of both screens -> WORKDIR/shots/NAME.bmp (end of this frame); with NTR_WINDOW=1, of the
                          page that replaces them when one is open (docs/features/NATIVE-SCREENS.md)
    window NAME           BMP of the whole window as the player sees it (NTR_WINDOW=1), overlays and our dialogue box included
    r ADDR N              read memory (hex address)
    poke ADDR HEX         write bytes to memory (hex address, hex bytes: "poke 20fa078 0a00")
    ss N / sl N           save to / load from savestate slot N (1-6; files in NTR_DATA_DIR/savestates;
                          any other N replies "error: no savestate slot N ...")
    rewind N              hold the rewind for N frames (the game started with NTR_REWIND=1-2, which turns it on)
    f                     current frame
    bot N [idle] [ie1] [ie2en] [new] [star=N]  let ie2_match.Bot play N frames; "idle": menus only, the ball is never played;
                          "ie1": Inazuma Eleven 1 (ie1_match.py reads IE1's memory), "ie2en": IE2's European cartridges,
                          "new": a new match,
                          "star=N": the striker is slot N (passes go to him, he shoots; default: anyone).
                          Files in WORKDIR change it while it runs: "idle" (the same), "tech" (duels and the shot choice take a technique),
                          "defend" (IE2; always on for IE1: without the ball, our nearest player is dragged onto it),
                          "manual" (it stops on a shot, duel or defence choice and replies "stopped STATE frame N",
                          so the driver picks the technique by hand; the same screen does not stop it again for 200 frames;
                          words in the file, "shot duel defense", keep only those screens; "kick" also stops
                          on a set piece's wait for the kick target, only when the file names it)
                          The stylus screens are read from memory: "Sortez votre stylet !" gets a touch in the middle,
                          and a set piece (kick-off, corner, free kick) a touch on a teammate ahead (ie2_match.PLAY).
    quit
  When the game restarts itself (a system reset, e.g. "Continue" after a lost match), the new process
  takes over the same pipes and the session carries on with it (Game.after_restart).
  Every frame's input is appended to WORKDIR/inputs.txt ("frame keys x y"), every command to
  WORKDIR/commands.txt, so a session can be replayed: python3 drive.py replay EXE WORKDIR SAV CMDFILE.
Client:  python3 drive.py c WORKDIR CMD...   (prints the reply; an "error" line also goes to stderr, status 1)
"""
import os, socket, subprocess, sys, threading, time

RESTART_LINE = "[host] restarting the game"  # host.cpp relaunch(): a new process takes over the pipes
STATE_SLOTS = 6  # the engine's savestate slots (kStateSlots in runtime/src/runtime.h)


class Game:
    def __init__(self, exe, d, sav, extra):
        os.makedirs(f"{d}/shots", exist_ok=True)
        for p in ("to", "from"):
            if os.path.exists(f"{d}/{p}"): os.remove(f"{d}/{p}")
            os.mkfifo(f"{d}/{p}")
        extra = dict(extra)
        window = extra.pop("NTR_WINDOW", "") == "1"
        # PAK=<file>: the game data package to play (another version, e.g. ie2blizzard.pak), the
        # game's first argument; the default is the one beside the executable
        pak = extra.pop("PAK", "")
        exe = os.path.abspath(exe)  # the game is started in its own folder: a relative path would miss it
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_SAVE=sav, NTR_DATA_DIR=d,
                   NTR_BOT_TO=f"{d}/to", NTR_BOT_FROM=f"{d}/from", NTR_BOT_EVERY="1", **extra)
        if window:
            env.pop("NTR_HEADLESS")
        self.log = open(f"{d}/log", "w")
        self.d = d; self.frame = 0
        self.p = subprocess.Popen([exe] + ([os.path.abspath(pak)] if pak else []), cwd=os.path.dirname(exe), env=env,
                                  stdout=self.log, stderr=subprocess.STDOUT)
        opened = threading.Event()
        threading.Thread(target=self.unblock, args=(opened,), daemon=True).start()
        self.to = open(f"{d}/to"); self.fr = open(f"{d}/from", "w")
        opened.set()
        self.inp = open(f"{d}/inputs.txt", "a")
        self.next()

    def unblock(self, opened):
        """A pipe opens once both ends do: when the game ended before that (a missing library, no pak), the other ends
        are opened here, and the first exchange says that it exited."""
        while not opened.wait(0.2):
            if self.p.poll() is not None:
                ends = [os.open(f"{self.d}/{p}", os.O_RDWR) for p in ("to", "from")]
                opened.wait()
                for e in ends: os.close(e)

    def next(self):  # wait for "frame N"
        line = self.to.readline()
        if not line: line = self.after_restart()
        self.frame = int(line.split()[1])

    def restarts(self):
        """How many times the game restarted itself so far (its log, the game's stdout)."""
        try:
            with open(f"{self.d}/log", errors="replace") as f: return f.read().count(RESTART_LINE)
        except OSError: return 0

    def after_restart(self, timeout=60, grace=30):
        """The pipe from the game closed. When the game restarted itself (a system reset after
        a lost match or after the credits, "Restart the game" in the pause menu: host.cpp
        relaunch), the new process opens the same pipes and sends its first "frame N": wait for
        that line, so the next exchange is with the new game and the replies stay in step.
        Otherwise the game exited.
        The first game is ours and its stdout is our log: once it has ended without logging
        "restarting the game", it exited (it closes the pipes before its last log lines are
        flushed, so wait for its end). A restarted game is started in the background by the
        game itself and its stdout is not our log: when it closes the pipe, a new game has up
        to GRACE seconds to answer."""
        self.log.flush()
        start = time.monotonic()
        first = not getattr(self, "restarted", False)
        end = start + grace
        while True:
            line = self.to.readline()  # no writer yet: returns "" at once
            if line:
                self.restarted = True
                return line
            if first:
                if self.restarts():
                    end = start + timeout
                elif self.p.poll() is not None and not self.restarts():
                    raise EOFError("game exited")
            if time.monotonic() > end:
                raise EOFError("game exited" if not first or not self.restarts()
                               else "game exited (restarted, but the new game never answered)")
            time.sleep(0.05)

    def send(self, s):
        self.fr.write(s + "\n"); self.fr.flush()

    def step(self, keys="-", x=-1, y=-1):
        self.send(f"input {keys} {x} {y}")
        self.inp.write(f"{self.frame} {keys} {x} {y}\n")
        self.next()

    def read(self, addr, n):
        self.send(f"read {addr:x} {n}")
        line = self.to.readline()
        return bytes.fromhex(line[5:].strip())

    def run(self, cmd):
        a = cmd.split()
        if not a: return ""
        c = a[0]
        if c == "k":
            keys, hold, wait = a[1], int(a[2]), int(a[3]) if len(a) > 3 else 20
            for _ in range(hold): self.step(keys)
            for _ in range(wait): self.step()
        elif c == "t":
            x, y, hold, wait = int(a[1]), int(a[2]), int(a[3]) if len(a) > 3 else 4, int(a[4]) if len(a) > 4 else 20
            for _ in range(hold): self.step("-", x, y)
            for _ in range(wait): self.step()
        elif c == "drag":
            x0, y0, x1, y1, n, w = map(int, a[1:7])
            for i in range(n + 1): self.step("-", x0 + (x1 - x0) * i // n, y0 + (y1 - y0) * i // n)
            for _ in range(w): self.step()
        elif c == "path":
            n, w = int(a[1]), int(a[2])
            pts = [(int(a[i]), int(a[i + 1])) for i in range(3, len(a) - 1, 2)]
            for _ in range(3): self.step("-", *pts[0])
            for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
                for i in range(1, n + 1): self.step("-", x0 + (x1 - x0) * i // n, y0 + (y1 - y0) * i // n)
            for _ in range(w): self.step()
        elif c == "w":
            for _ in range(int(a[1])): self.step()
        elif c == "shot":
            self.send(f"shot {self.d}/shots/{a[1]}.bmp"); self.step()
        elif c == "window":
            self.send(f"window {self.d}/shots/{a[1]}.bmp"); self.step()
        elif c == "r":
            return self.read(int(a[1], 16), int(a[2])).hex()
        elif c == "poke":
            int(a[1], 16); bytes.fromhex(a[2])  # reject malformed commands here, not in the game
            for i in range(0, len(a[2]), 254):  # the game keeps 255 digits of a line, without a word
                self.send(f"poke {int(a[1], 16) + i // 2:x} {a[2][i:i + 254]}")
        elif c in ("ss", "sl"):  # ss N / sl N: save to / load from savestate slot N (1-6)
            n = int(a[1])
            if not 1 <= n <= STATE_SLOTS:  # the game would ignore it: say so instead of a bare "?"
                return f"error: no savestate slot {n} (the engine has slots 1-{STATE_SLOTS}); nothing {'saved' if c == 'ss' else 'loaded'}"
            self.send(f"state {'save' if c == 'ss' else 'load'} {n}"); self.step()
        elif c == "f":
            pass
        elif c == "bot":  # bot N [idle]: let tools/bot/ie2_match.Bot play N frames (STAR picked by the bot);
            import sys as _s  # "idle": it only answers the menus and never moves the ball (to lose a match)
            _s.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            import ie2_match
            ie2_match.STAR = next((int(w[5:]) for w in a[2:] if w.startswith("star=")), None)  # "star=N": the striker's slot
            ie2_match.IDLE = "idle" in a[2:]
            if not hasattr(self, "bot"):
                ie2_match.use_ie2()  # another game of this process may have left its own addresses
                Bot = ie2_match.Bot
                if "ie2en" in a[2:]:  # the European cartridges of IE2 (BEEP, BEBP): their memory is 0x620 lower
                    ie2_match.use_ie2en()
                if "ie1" in a[2:]:  # Inazuma Eleven 1: the same bot on IE1's memory (ie1_match.py)
                    import ie1_match
                    Bot = ie1_match.install()
                self.bot = Bot(open(f"{self.d}/botlog", "a"))
            elif "new" in a[2:]:  # nothing kept from the last match: its waits are frame numbers, which a restart puts back to 0
                self.bot = type(self.bot)(self.bot.log)
            if "new" in a[2:]:  # a new match: IE1's layout learns the field again from the kick-off
                import ie1_match
                ie1_match.LAY.__init__()
            g = self
            class IO:
                dir = g.d
                def read(s2, addr, n): return g.read(addr, n)
                def shot(s2, path): g.send(f"shot {path}")
            io = IO()
            self.bot.stop = None
            for _ in range(int(a[1])):
                keys, x, y = self.bot(io, self.frame)
                self.step(keys, x, y)
                if self.bot.stop: return f"stopped {self.bot.stop} frame {self.frame}"
        elif c == "rewind":
            n = int(a[1])
            self.send(f"rewind {n}")
            for _ in range(n + 1): self.step()
        elif c == "quit":
            self.send("quit"); return "bye"
        else:
            return "?"
        return f"frame {self.frame}"


def listen(g):
    """Serve commands for game g on the socket WORKDIR/ctl until "quit"."""
    path = f"{g.d}/ctl"
    if os.path.exists(path): os.remove(path)
    s = socket.socket(socket.AF_UNIX); s.bind(path); s.listen(1)
    cl = open(f"{g.d}/commands.txt", "a")
    while True:
        c, _ = s.accept()
        cmd = c.recv(4096).decode().strip()
        try:
            out = "\n".join(g.run(x) for x in cmd.split(";"))
        except Exception as e:
            out = f"error {e!r}"
        cl.write(cmd + "\n"); cl.flush()
        try: c.sendall(out.encode())
        except OSError: pass  # the client went away (killed while waiting): the game keeps being served
        c.close()
        if cmd == "quit": break


def serve(exe, d, sav, extra):
    listen(Game(exe, d, sav, extra))


def ask(d, cmd):
    """Sends commands to the driver of WORKDIR; its reply."""
    s = socket.socket(socket.AF_UNIX); s.connect(f"{d}/ctl")
    s.sendall(cmd.encode()); s.shutdown(socket.SHUT_WR)
    out = b""
    while True:
        b = s.recv(65536)
        if not b: break
        out += b
    return out.decode()


def client(d, cmd):
    out = ask(d, cmd)
    print(out)
    errors = [x for x in out.splitlines() if x.startswith("error")]
    if errors:  # also on stderr with a failing status, so a script that hides the reply still sees it
        print("\n".join(errors), file=sys.stderr)
        sys.exit(1)


def replay(exe, d, sav, cmdfile, extra):
    g = Game(exe, d, sav, extra)
    for line in open(cmdfile):
        line = line.strip()
        if not line or line.startswith("#"): continue
        for x in line.split(";"):
            if x.split()[0] == "quit": g.send("quit"); return
            g.run(x)
    print("replayed to frame", g.frame, flush=True)
    return g


if __name__ == "__main__":
    m = sys.argv[1]
    extra = lambda xs: dict(x.split("=", 1) for x in xs)
    if m == "serve": serve(sys.argv[2], sys.argv[3], sys.argv[4], extra(sys.argv[5:]))
    elif m == "c": client(sys.argv[2], " ".join(sys.argv[3:]))
    elif m == "replay":
        g = replay(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], extra(sys.argv[6:]))
        if g: listen(g)  # keep serving from there
