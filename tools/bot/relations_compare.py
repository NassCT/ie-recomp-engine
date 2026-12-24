"""The "Relations" page against the cartridge's screen (runtime/src/native_relations.cpp): the same players asked to join
on both, then the game's memory compared as the screen closes. Needs a game built from your own cartridge and your own
saves; nothing of the game is written to the repository.

    python3 tools/bot/relations_compare.py EXE WORKDIR SAV TREE [--seeds 0-19]

The screen is opened from the field without its menu: the scene is written where the event's command writes it. Each seed
draws who joined once and the friendship points, opens the screen a first time to have the links it opens, draws one of
the nodes they lead to, the only ones the cartridge's cursor goes to, then opens it there and asks the player to join.
TREE is the cartridge's jinmyakudata.dat. The way back is not the menu's: only that the screen closes is checked.
"""
import argparse, os, random, shutil, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chapters, team_compare as team
from drive import Game

SCENE, OURS = 0x87, 0x100


class Ie1:  # on the French cartridge; from the save's data in memory: who joined, the links open, the last node
    joined, links, last, coming = 0x714, 0x9D4, 0x9F2, 0x020C4BA2
    events, flags = 0x020D9ED8, 0x020D4280
    points = (0x020CB100, 0x020CB104)


class Ie2:
    joined, links, last, coming = 0x71C, 0x9DC, 0x9FA, 0x020C4574
    events, flags = 0x020D97B8, 0x020D3B60
    points = (0x020CA844, 0x020CA848)


def read_links(path):
    """The two nodes of each link, as runtime/src/relations_rules.h reads them."""
    data = open(path, "rb").read()
    u16 = lambda at: int.from_bytes(data[at:at + 2], "little")
    at = 2
    for _ in range(u16(0)):
        kind, uid = data[at + 1], u16(at + 10)
        at += 12 if uid else 16
        at += 2
        if not uid and kind >= 0x32: at += 2 + u16(at)
    return [(data[at + 2 + 2 * i], data[at + 3 + 2 * i]) for i in range(u16(at))]


def play(args, name, native, seeds):
    links = read_links(args.tree)
    here = Ie1 if issubclass(team.GAME, team.Ie1) else Ie2
    work = os.path.join(args.workdir, name)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    shutil.copy(args.save, os.path.join(work, "run.sav"))
    env = {"NTR_INTERFACE": "new" if native else "original", "NTR_CONFIG": os.path.join(work, "none.ini")}
    g = Game(os.path.abspath(args.exe), work, os.path.join(work, "run.sav"), env)
    poke = lambda at, data: g.run(f"poke {at:x} {data.hex()}")
    state, size = team.GAME.memory["state"]
    out = {}
    try:
        for c in chapters.BOOT.split(";"): g.run(c)
        g.run("ss 1")
        for seed in seeds:
            node = None
            for again in (False, True):
                draw = random.Random(seed)
                g.run("sl 1")
                for _ in range(5): g.step()
                part = draw.choice((0, 0.1, 0.4, 0.8))
                bits = g.read(state + here.joined, 0x12C)
                poke(state + here.joined, bytes(b | sum(1 << i for i in range(8) if draw.random() < part) for b in bits))
                for at in here.points: poke(at - team.SHIFT, draw.choice((0, 30, 100, 5000)).to_bytes(4, "little"))
                if again: poke(state + here.last, bytes([node]))
                manager = team.GAME.scenes
                for screen in (0, 1):  # as SceneManager_Push
                    depth = team.u32(g, manager + 0x18 + 4 * screen)
                    poke(manager + 0x20 + (depth + 1) * 0x18 + screen * 12 + 8, (SCENE | (OURS if native else 0)).to_bytes(4, "little"))
                    poke(manager + 8 + 4 * screen, (1).to_bytes(4, "little"))
                    poke(manager + 4 + screen, b"\1")
                for _ in range(200): g.step()
                if again: break
                opened = g.read(state + here.links, (len(links) + 7) // 8)
                node = draw.choice(sorted({end for i, link in enumerate(links) if opened[i // 8] >> i % 8 & 1 for end in link} | {0}))
            shown = team.scene(g)
            if shown[0] & 0xFF != SCENE or bool(shown[0] & OURS) != native:
                out[seed] = (node, "did not open", shown)
                continue
            ended = None
            for button in "AA" + "BBBBBB" if native else "AABABABA":  # the DS asks one more question to leave, "yes" first
                for frame in range(70):
                    g.step(button if frame < 4 else "-")
                    if team.scene(g)[0] & 0xFF != SCENE or team.u32(g, manager + 4) & 0xFFFF:
                        ended = button
                        break
                if ended: break
            memory = bytearray(g.read(state, size))
            clock = team.GAME.play_frames - state
            memory[clock:clock + 4] = bytes(4)
            out[seed] = (node, bool(ended), bytes(memory), g.read(here.events - team.SHIFT, 0x400), g.read(here.flags - team.SHIFT, 0x400),
                         g.read(here.coming - team.SHIFT, 2), roster(g))
    finally:
        g.p.kill()
        g.p.wait(timeout=30)
    return out


def roster(g):
    """The uids of the live entries, but for the player put on the other side to be shown: the DS screen still has theirs
    as it starts to close, the page takes it back as soon as it is read."""
    data = g.read(team.GAME.memory["roster"][0], 0x81F0)
    uids = (int.from_bytes(data[i + 0x42:i + 0x44], "little") for i in range(0, len(data), 0xFC) if data[i + 0xF0] & 1)
    return tuple(sorted(uid for uid in uids if not uid & 0x8000))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("exe"), p.add_argument("workdir"), p.add_argument("save"), p.add_argument("tree"), p.add_argument("--seeds", default="0-19")
    args = p.parse_args()
    team.choose_game(args.exe)
    first, _, last = args.seeds.partition("-")
    seeds = range(int(first), int(last or first) + 1)
    ds, page = play(args, "ds", False, seeds), play(args, "page", True, seeds)
    names = ("node", "closed", "state", "events", "flags", "coming", "roster")
    bad = joined = 0
    for seed in seeds:
        a, b = ds[seed], page[seed]
        wrong = []
        if len(a) != len(names) or len(b) != len(names): wrong = [str(a[:3]), str(b[:3])]
        else:
            joined += a[5] != b"\0\0"
            for name, x, y in zip(names, a, b):
                if x == y: continue
                at = [i for i in range(len(x)) if x[i] != y[i]] if isinstance(x, bytes) else (x, y)
                wrong.append(f"{name} " + (" ".join(f"{i:x}:{x[i]:02x}/{y[i]:02x}" for i in at[:12]) if isinstance(x, bytes) else str(at)))
        bad += bool(wrong)
        if wrong: print(f"seed {seed}, node {a[0]}: {'; '.join(wrong)}", flush=True)
    print(f"{len(seeds)} seeds, {joined} players asked to join, {bad} differ")
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
