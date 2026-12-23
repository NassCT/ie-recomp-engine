"""Two games at once, frame by frame, joined by the wireless link (NTR_WM_LINK, docs/online/VERSUS.md).

Server:  python3 pair.py serve EXE WORKDIR SAV_A SAV_B [extra env K=V ...]
  Starts games A and B headless in WORKDIR/a and WORKDIR/b (each plays its own copy of its save) and
  steps them together: both finish frame N before either starts N+1, so a run is the same every time.
  A variable named A:K or B:K goes to one game only (A:PAK=other.pak).
Client:  python3 pair.py c WORKDIR CMD [; CMD...]
  Each command is a command of drive.py for one game or both, played at the same time:
    a k A 4 20 | b t 128 96 4 40      A presses A while B touches; the shorter one waits
    ab k A 4 20                       both
  k, t, drag, path, w and shot take frames; r and poke act at once. "f" prints the frame, "quit" ends.
  "bot N" lets ie2_match.Bot play both games for N frames ("a bot N": only A).

FREE=60 (extra env): the games are not joined by the script. Each runs on its own at 60 frames a
second, as two players' computers do: for two games on a server (a game may wait for the other one).
"""
import os
import shutil
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive


def frames(cmd):
    """The inputs of a drive.py command, one per frame; None when it is not made of inputs."""
    a = cmd.split()
    n = [int(x) for x in a[1:] if x.lstrip("-").isdigit()]
    idle = ("-", -1, -1)
    if a[0] == "k":
        return [(a[1], -1, -1)] * n[0] + [idle] * (n[1] if len(n) > 1 else 20)
    if a[0] == "t":
        return [("-", n[0], n[1])] * (n[2] if len(n) > 2 else 4) + [idle] * (n[3] if len(n) > 3 else 20)
    if a[0] == "drag":
        x0, y0, x1, y1, k, w = n
        return [("-", x0 + (x1 - x0) * i // k, y0 + (y1 - y0) * i // k) for i in range(k + 1)] + [idle] * w
    if a[0] == "w":
        return [idle] * n[0]
    return None


class Pair:
    def __init__(self, exe, d, sav_a, sav_b, extra):
        port = 20000 + os.getpid() % 20000
        self.games = {}
        extra = dict(extra)
        self.free = int(extra.pop("FREE", 0))
        for name, sav, mine, theirs in (("a", sav_a, port, port + 1), ("b", sav_b, port + 1, port)):
            g = f"{d}/{name}"
            os.makedirs(g, exist_ok=True)
            shutil.copyfile(sav, f"{g}/game.sav")
            env = {k: v for k, v in extra.items() if ":" not in k}
            env.update({k[2:]: v for k, v in extra.items() if k.startswith(name.upper() + ":")})
            link = {} if self.free else {"NTR_WM_LINK": f"{mine}:{theirs}"}
            self.games[name] = drive.Game(exe, g, f"{g}/game.sav", {**link, **env})
        self.d = d
        self.bots = {}
        self.idle = {}
        self.ended = set()

    def step(self, inputs):
        """One frame of both games; inputs: {"a": (keys, x, y), "b": ...}."""
        for name, g in self.games.items():
            keys, x, y = inputs.get(name, ("-", -1, -1))
            g.send(f"input {keys} {x} {y}")
        for g in self.games.values():
            g.next()

    def run(self, cmd):
        plan, out = {}, []
        idle = ("-", -1, -1)
        for part in cmd.split("|"):
            who, _, what = part.strip().partition(" ")
            if who not in ("a", "b", "ab"):
                who, what = "ab", part.strip()
            for name in who:
                g, a = self.games[name], what.split()
                if a[0] == "shot":
                    g.send(f"shot {g.d}/shots/{a[1]}.bmp")
                    plan[name] = [("-", -1, -1)]
                elif a[0] == "bot":
                    plan[name] = int(a[1])
                elif a[0] in ("ss", "sl"):
                    g.send(f"state {'save' if a[0] == 'ss' else 'load'} {a[1]}")
                    plan[name] = [("-", -1, -1)]
                elif a[0] in ("r", "poke"):
                    out.append(f"{name}: {g.run(what)}")
                elif a[0] != "f":
                    plan[name] = frames(what)
                    if plan[name] is None: return f"error: {what}"
        length = max((p if isinstance(p, int) else len(p) for p in plan.values()), default=0)
        def one(name, i):
            p = plan.get(name, 0)
            if isinstance(p, int): return self.bot(name) if i < p else idle
            return p[i] if i < len(p) else idle

        if self.free:
            self.run_free(one, length)
        else:
            for i in range(length):
                self.step({name: one(name, i) for name in self.games})
        return "\n".join(out + [f"frame {self.games['a'].frame}"])

    def run_free(self, one, length):
        # A game that is ahead goes on with no input until the other has played its frames too: stopped,
        # it would be a lost connection for the slower one.
        busy = {name for name in self.games if name not in self.ended}

        def play(name, g):
            due = time.monotonic()
            i = -1
            while busy:
                i += 1
                if i >= length: busy.discard(name)
                try:
                    g.send("input %s %d %d" % one(name, i))
                    g.next()
                except (EOFError, OSError, struct.error):  # this game has ended: the other goes on
                    busy.discard(name)
                    return self.ended.add(name)
                due = max(due + 1 / self.free, time.monotonic() - 0.1)
                time.sleep(max(0, due - time.monotonic()))

        threads = [threading.Thread(target=play, args=x) for x in self.games.items() if x[0] not in self.ended]
        for t in threads: t.start()
        for t in threads: t.join()

    def bot(self, name):
        import ie2_match
        g = self.games[name]
        if name not in self.bots:
            class IO:
                dir = g.d
                def read(_, addr, n): return g.read(addr, n)
                def shot(_, path): g.send(f"shot {path}")
            self.bots[name] = (ie2_match.Bot(open(f"{g.d}/botlog", "a")), IO())
        b, io = self.bots[name]
        keys, x, y = b(io, g.frame)
        # Against a person the kicker of a set piece may be on either side, and the bot does not always
        # see that the game waits for it: after four idle seconds, a touch somewhere on the field.
        still = self.idle.get(name, 0) + 1 if (keys, x) == ("-", -1) else 0
        self.idle[name] = still
        if still >= 240:
            if still >= 246: self.idle[name] = 0
            n = g.frame // 250
            return "-", 48 + n * 37 % 160, 56 + n * 23 % 96
        return keys, x, y


class Server(Pair):
    def run(self, cmd):
        if cmd.strip() == "quit":
            for g in self.games.values(): g.send("quit")
            return "bye"
        return super().run(cmd)


if __name__ == "__main__":
    if sys.argv[1] == "serve":
        drive.listen(Server(*sys.argv[2:6], dict(x.split("=", 1) for x in sys.argv[6:])))
    else:
        drive.client(sys.argv[2], " ".join(sys.argv[3:]))
