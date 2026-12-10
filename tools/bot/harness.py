"""Closed-loop bot harness for NTR_BOT_TO / NTR_BOT_FROM (see runtime/src/host.cpp, bot_step).

run(exe, workdir, frames, decide, state=None, sav=None) starts the game headless in workdir,
calls decide(io, frame) -> (keys, x, y) every `every` frames and returns workdir.
io.read(addr, n) reads guest memory (read only); io.shot(path) asks for a BMP of both screens,
written at the end of the frame. A savestate saved at `frames` is left in workdir/savestates.
"""
import os, shutil, subprocess


class IO:
    def __init__(self, to, frm, d):
        self.to, self.frm, self.dir = to, frm, d

    def read(self, addr, n):
        self.frm.write(f"read {addr:x} {n}\n"); self.frm.flush()
        line = self.to.readline()
        assert line.startswith("data "), line
        return bytes.fromhex(line[5:].strip())

    def shot(self, path):
        self.frm.write(f"shot {path}\n"); self.frm.flush()


def run(exe, d, frames, decide, state=None, sav=None, every=1, env_extra=None):
    shutil.rmtree(d, ignore_errors=True); os.makedirs(f"{d}/savestates")
    if state: shutil.copy(state, f"{d}/savestates/ie2firestorm-slot1.state")
    if sav: shutil.copy(sav, f"{d}/run.sav")
    to, frm = f"{d}/to", f"{d}/from"; os.mkfifo(to); os.mkfifo(frm)
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(frames + 1),
               NTR_SAVE=f"{d}/run.sav", NTR_DATA_DIR=d, NTR_STATE_SAVE=str(frames), NTR_BOT_TO=to,
               NTR_BOT_FROM=frm, NTR_BOT_EVERY=str(every), **(env_extra or {}))
    if state: env["NTR_STATE_LOAD"] = "2"
    with open(f"{d}/log", "w") as log:
        p = subprocess.Popen([exe], cwd=os.path.dirname(os.path.abspath(exe)), env=env, stdout=log, stderr=subprocess.STDOUT)
        tof = open(to, "r"); fromf = open(frm, "w")
        io = IO(tof, fromf, d)
        try:
            while True:
                line = tof.readline()
                if not line: break
                f = int(line.split()[1])
                keys, x, y = ("-", -1, -1) if f < 3 else decide(io, f)
                fromf.write(f"input {keys} {x} {y}\n"); fromf.flush()
        except BrokenPipeError:
            pass
        p.wait()
    return d
