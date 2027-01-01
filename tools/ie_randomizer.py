#!/usr/bin/env python3
"""A randomizer for Inazuma Eleven 2 and Inazuma Eleven: a seed, a few options, and a normal data mod (roadmap 4.3).

  python3 tools/ie_randomizer.py build/ie2fr.pak mods/Randomizer --seed hello
  python3 tools/ie_randomizer.py build/ie1.pak mods/Rando --seed 42 --no-shops --chaos-elements
  python3 tools/ie_randomizer.py build/ie2fr.pak mods/Rando --seed hello --spoiler spoiler.txt
  python3 tools/ie_randomizer.py --list-options

It reads the game's tables with tools/ie2_data.py (tools/ie1_data.py for an IE1 cartridge), changes them
with randomize() below, and writes the mod with the same tool's `apply`: .bps patches in files/, a mod.ini
and randomizer.json (the seed, the options and this tool's version; nothing of the game). The same
cartridge, seed and options always give the same mod, so players share a seed, not a mod; each section
draws from its own generator (seed + section name), so turning one option off leaves the others as they were.

The rules that keep the game finishable (docs/modding/RANDOMIZER.md has the details):
  - only single-player special techniques move; techniques of several players, the ones another
    technique needs on a partner, and those learnt by an event (level 100) stay where they are;
  - a technique is replaced by one of the same kind (shoot, block, dribble, catch, skill) and the same
    power tier, at the same learning level: a goalkeeper keeps catches, the curve of the game stays;
  - Raimon's players keep what they know at the start (level 1: the story's first scenes use it), their
    stats and their team; the story's matches keep their opponent, level, rule and script;
  - an opponent's player is replaced by a player of the same position and of about the same strength
    (rank among the players of that position), taken from those who already play in a team of the game;
    the captain stays (the talks before and after a match may name him);
  - formations are taken from the game's 11-a-side ones, those that leave at most one more player out of his
    position than the team's own; kits from the game's teams; shop items move
    between shops of the same kind (boots with boots, manuals with manuals); keys and story items stay.
The chaos options (off by default) drop some of these rules.
"""

import argparse
import json
import random
import re
import secrets
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

VERSION = 2  # randomizer.json "version": bump when the same seed and options give another result
SPECIAL = ("shoot", "block", "dribble", "catch", "skill")  # command.dat types a technique shuffle moves
EVENT_LEVEL = 100  # unitstat.dat: a technique learnt by an event or a manual, not by level
POSITIONS = ("GK", "DF", "MF", "FW")
RAIMON = 1  # unitbase.dat 0x41 and team.pkb 0x20: the player's team
NOT_RECRUITABLE = 255  # usearch.dat 0x2C: the line (1, 1) of the story's own players
NO_SHUFFLE_KINDS = ("key", "story", 0)  # item.dat kinds that never leave their shop
FOUR_A_SIDE_RULES = 80  # gamerule.dat: records 0 to 52 are the 11-a-side rules, 80 to 124 the 4 against 4 ones
STATS = ("kick", "body", "control", "guard", "speed", "stamina", "guts")

# name: (default, help). The command line has --<name> / --no-<name> for each.
OPTIONS = {
    "techniques": (True, "shuffle the special techniques players learn (same kind, same power tier, same level)"),
    "same_element": (False, "a technique is replaced by one of its own element (wind, wood, fire, earth)"),
    "raimon_techniques": (True, "Raimon's players get shuffled techniques too (not those they know at level 1)"),
    "opponents": (True, "replace the players of the opponents' teams by players of the same position and strength"),
    "keep_captains": (True, "the opponents' captains stay in their team"),
    "formations": (True, "give the opponents another 11-a-side formation of the game"),
    "kits": (True, "give the opponents the kit of another team of the game"),
    "shops": (True, "move the shops' items between shops, an item with one of its kind"),
    "recruits": (True, "shuffle the stats of the players you can recruit, between players of the same position"),
    "recruit_costs": (True, "recruiting costs from half to one and a half times the game's (levels unchanged)"),
    "chaos_techniques": (False, "chaos: any special technique anywhere (goalkeepers still get catches)"),
    "chaos_opponents": (False, "chaos: opponents' players of any strength"),
    "chaos_elements": (False, "chaos: every player but Raimon's gets a random element"),
    "chaos_levels": (False, "chaos: every match's opponent level from 0.7 to 1.3 times the game's"),
    "chaos_kits": (False, "chaos: Raimon's kit too"),
}


def defaults() -> dict:
    return {name: default for name, (default, _) in OPTIONS.items()}


def rng(seed: str, section: str) -> random.Random:
    """A generator of its own for each section: turning an option off leaves the others' results alone."""
    return random.Random(f"ie-randomizer/{VERSION}/{seed}/{section}")


def rating(p: dict) -> int:
    """A player's strength: the sum of his 7 stats at level 99 (unitstat.dat, the second byte of each)."""
    return sum(p[s][1] for s in STATS if s in p)


def tiers(techs: list[dict], count: int = 3) -> dict[int, int]:
    """Power tier (0 to count - 1) of each technique, by rank of power within its kind; skills are one tier."""
    out = {}
    for kind in SPECIAL:
        group = sorted((t for t in techs if t["type"] == kind), key=lambda t: (t["power"], t["id"]))
        for rank, t in enumerate(group):
            out[t["id"]] = 0 if kind == "skill" else rank * count // max(1, len(group))
    return out


def movable_techniques(doc: dict) -> dict[int, dict]:
    """Single-player special techniques that no other technique needs on a partner."""
    needed = {t["partner"]["technique"] for t in doc["techniques"]
              if isinstance(t.get("partner"), dict) and "technique" in t["partner"]}
    return {t["id"]: t for t in doc["techniques"]
            if t["type"] in SPECIAL and t.get("players", 1) == 1 and not t.get("partner") and t["id"] not in needed}


def field_players(doc: dict) -> list[dict]:
    return [p for p in doc["players"] if p.get("position") in POSITIONS]


def shuffle_techniques(doc: dict, opt: dict, r: random.Random, log: list[str]) -> list[dict]:
    """Shuffles the technique slots of every player inside groups of the same kind and power tier (and element
    with same_element), so the game keeps as many shoots of each tier as before; then undoes duplicates."""
    movable = movable_techniques(doc)
    tier = tiers(list(movable.values()))
    slots = []  # (player, slot index, group)
    for p in field_players(doc):
        for i, (tech, level) in enumerate(p["techniques"]):
            if tech not in movable or level == EVENT_LEVEL:
                continue
            if p["team"] == RAIMON and (level <= 1 or not opt["raimon_techniques"]):
                continue
            t = movable[tech]
            if opt["chaos_techniques"]:
                group = ("catch",) if t["type"] == "catch" else ("any",)  # catches stay with the goalkeepers
            else:
                group = (t["type"], tier[tech]) + ((t["element"],) if opt["same_element"] else ())
            slots.append((p, i, group))
    by_group = defaultdict(list)
    for slot in slots:
        by_group[slot[2]].append(slot)
    new = {}
    for group in sorted(by_group, key=str):
        members = by_group[group]
        ids = [m[0]["techniques"][m[1]][0] for m in members]
        r.shuffle(ids)
        for (p, i, _), tech in zip(members, ids):
            new[(p["id"], i)] = tech
    # A player must not learn the same technique twice: swap with another slot of the group.
    for group in sorted(by_group, key=str):
        members = by_group[group]
        for p, i, _ in members:
            def has(q, j, tech):
                return any(new.get((q["id"], k), q["techniques"][k][0]) == tech for k in range(len(q["techniques"])) if k != j)
            tech = new[(p["id"], i)]
            if not has(p, i, tech):
                continue
            for q, j, _ in r.sample(members, len(members)):
                other = new[(q["id"], j)]
                if q is not p and not has(p, i, other) and not has(q, j, tech):
                    new[(p["id"], i)], new[(q["id"], j)] = other, tech
                    break
    names = {t["id"]: t["name"] for t in doc["techniques"]}
    edits = []
    for p in field_players(doc):
        moves = [[new.get((p["id"], i), tech), level] for i, (tech, level) in enumerate(p["techniques"])]
        if moves != p["techniques"]:
            edits.append({"id": p["id"], "techniques": moves})
            log.append(f"{p['name']}: " + ", ".join(f"{names.get(t, t)} (lv {lv})" for t, lv in moves if t))
    return edits


def opponent_teams(doc: dict) -> list[dict]:
    """The teams the matches are played against (team.pkb records), Raimon left out."""
    numbers = {m["opponent"] for m in doc["matches"]} - {RAIMON}
    return [t for t in doc["teams"] if t.get("number") in numbers]


def randomize_opponents(doc: dict, opt: dict, r: random.Random, log: list[str]) -> dict[int, dict]:
    """New members for the opponents' teams; each replaced by a player of the same position whose strength
    is close in rank (within a tenth of the players of that position), or any with chaos_opponents."""
    by_uid = {p["uid"]: p for p in field_players(doc)}
    raimon_uids = {m["uid"] for t in doc["teams"] if t.get("number") == RAIMON for m in t["members"]}
    playing = {m["uid"] for t in doc["teams"] for m in t["members"]}
    pool = defaultdict(list)
    for uid in sorted(playing):
        p = by_uid.get(uid)
        if p and p["team"] != RAIMON and uid not in raimon_uids:
            pool[p["position"]].append(p)
    for pos in pool:
        pool[pos].sort(key=lambda p: (rating(p), p["id"]))
    rank = {p["uid"]: i for pos in pool for i, p in enumerate(pool[pos])}
    edits = {}
    for t in opponent_teams(doc):
        taken = {m["uid"] for m in t["members"]}
        members, captain = [], None
        for m in t["members"]:
            p = by_uid.get(m["uid"])
            if p is None or (opt["keep_captains"] and m["uid"] == t["captain"]) or not pool.get(p["position"]):
                members.append({"uid": m["uid"], "number": m["number"]})
                continue
            group = pool[p["position"]]
            here = rank.get(m["uid"])
            if here is None:  # a Raimon player in an opponent's team: by strength
                here = min(range(len(group)), key=lambda i: abs(rating(group[i]) - rating(p)))
            width = len(group) if opt["chaos_opponents"] else max(3, len(group) // 10)
            choices = [q for q in group[max(0, here - width):here + width + 1] if q["uid"] not in taken]
            if not choices:
                members.append({"uid": m["uid"], "number": m["number"]})
                continue
            q = r.choice(choices)
            taken.add(q["uid"])
            if m["uid"] == t["captain"]:
                captain = q["uid"]  # who takes his place leads the team
            members.append({"uid": q["uid"], "number": m["number"]})
        if members != [{"uid": m["uid"], "number": m["number"]} for m in t["members"]]:
            edits[t["id"]] = {"id": t["id"], "members": members} | ({"captain": captain} if captain else {})
            log.append(f"{t['name']} ({t['id']}): " + ", ".join(by_uid[m["uid"]]["name"] if m["uid"] in by_uid else str(m["uid"])
                                                                 for m in members))
    return edits


def eleven_a_side(doc: dict) -> list[int]:
    """The game's formations with 11 places, one goalkeeper, and a name of numbers whose first is the defenders."""
    out = []
    for f in doc["formations"]:
        roles = f["roles"]
        if not re.fullmatch(r"\d(-\d)+", f["name"]) or len(roles) != 11 or roles.count("GK") != 1:
            continue
        if any(x not in POSITIONS for x in roles) or roles.count("DF") != int(f["name"][0]):
            continue
        out.append(f["id"])
    return out


def in_position(team: dict, roles: list[str], position: dict[int, str]) -> int:
    """How many of the team's first 11 stand where they play: a member takes the place of his row."""
    return sum(position.get(m["uid"]) == role for m, role in zip(team["members"], roles))


def randomize(doc: dict, seed: str, options: dict | None = None) -> tuple[dict, list[str]]:
    """The edits (a JSON for ie2_data/ie1_data `apply`) and a spoiler log, for the exported tables doc."""
    opt = defaults()
    opt.update(options or {})
    unknown = set(opt) - set(OPTIONS)
    if unknown:
        raise SystemExit(f"error: unknown options: {', '.join(sorted(unknown))}")
    log: list[str] = []
    players: dict[int, dict] = {}
    teams: dict[int, dict] = {}

    def player(pid: int) -> dict:
        return players.setdefault(pid, {"id": pid})

    def team(tid: int) -> dict:
        return teams.setdefault(tid, {"id": tid})

    if opt["techniques"] or opt["chaos_techniques"]:
        log.append("[techniques]")
        for e in shuffle_techniques(doc, opt, rng(seed, "techniques"), log):
            player(e["id"])["techniques"] = e["techniques"]

    if opt["recruits"]:
        log.append("[recruits]")
        r = rng(seed, "recruits")
        groups = defaultdict(list)
        for p in field_players(doc):
            if p["team"] != RAIMON and p.get("price") not in (None, NOT_RECRUITABLE):
                groups[p["position"]].append(p)
        for pos in POSITIONS:
            group = groups[pos]
            sets = [{k: p[k] for k in ("fp", "tp") + STATS} for p in group]
            r.shuffle(sets)
            for p, s in zip(group, sets):
                if any(s[k] != p[k] for k in s):
                    player(p["id"]).update(s)
                    log.append(f"{p['name']} ({pos}): kick {s['kick'][1]}, guard {s['guard'][1]}, speed {s['speed'][1]} at 99")

    if opt["chaos_elements"]:
        log.append("[elements]")
        r = rng(seed, "elements")
        for p in field_players(doc):
            if p["team"] != RAIMON:
                e = r.choice(("wind", "wood", "fire", "earth"))
                if e != p["element"]:
                    player(p["id"])["element"] = e
                    log.append(f"{p['name']}: {e}")

    if opt["opponents"] or opt["chaos_opponents"]:
        log.append("[opponents]")
        for tid, e in randomize_opponents(doc, opt, rng(seed, "opponents"), log).items():
            team(tid).update(e)

    if opt["formations"]:
        log.append("[formations]")
        r = rng(seed, "formations")
        allowed = eleven_a_side(doc)
        names = {f["id"]: f["name"] for f in doc["formations"]}
        roles = {f["id"]: f["roles"] for f in doc["formations"]}
        position = {p["uid"]: p["position"] for p in field_players(doc)}
        rules = defaultdict(set)
        for m in doc["matches"]:
            rules[m["opponent"]].add(m["rule"])
        for t in opponent_teams(doc):
            # 4 against 4 matches take their formation from the rule (gamerule.dat 0x06), not the team
            if t["formation"] in allowed and all(x < FOUR_A_SIDE_RULES for x in rules[t["number"]]):
                here = in_position(t, roles[t["formation"]], position)
                f = r.choice([f for f in allowed if in_position(t, roles[f], position) >= here - 1])
                if f != t["formation"]:
                    team(t["id"])["formation"] = f
                    log.append(f"{t['name']} ({t['id']}): {names[f]} ({f})")

    if opt["kits"] or opt["chaos_kits"]:
        log.append("[kits]")
        r = rng(seed, "kits")
        raimon_kits = {t["kit"] for t in doc["teams"] if t.get("number") == RAIMON}
        kits = sorted({t["kit"] for t in doc["teams"] if t["kit"]} - raimon_kits)
        targets = [t for t in doc["teams"] if t.get("number") == RAIMON] if opt["chaos_kits"] else []
        targets += opponent_teams(doc) if opt["kits"] else []
        for t in targets:
            if t["kit"] and kits:
                k = r.choice(kits)
                if k != t["kit"]:
                    team(t["id"])["kit"] = k
                    log.append(f"{t['name']} ({t['id']}): kit {k}")

    out: dict = {}
    if opt["shops"]:
        log.append("[shops]")
        r = rng(seed, "shops")
        kind = {i["id"]: i["kind"] for i in doc["items"]}
        slots = defaultdict(list)  # kind -> (shop, index)
        for sh in doc["shops"]:
            for i, it in enumerate(sh["items"]):
                if kind.get(it["id"]) not in NO_SHUFFLE_KINDS:
                    slots[kind.get(it["id"])].append((sh["id"], i))
        content = {sh["id"]: [it["id"] for it in sh["items"]] for sh in doc["shops"]}
        for k in sorted(slots, key=str):
            ids = [content[s][i] for s, i in slots[k]]
            for _ in range(20):
                r.shuffle(ids)
                trial = {s: list(v) for s, v in content.items()}
                for (s, i), x in zip(slots[k], ids):
                    trial[s][i] = x
                # No shop sells the same item twice: swap with a slot of another shop.
                for s, i in slots[k]:
                    x = trial[s][i]
                    if trial[s].count(x) == 1:
                        continue
                    for q, j in r.sample(slots[k], len(slots[k])):
                        y = trial[q][j]
                        if q != s and y not in trial[s] and x not in trial[q]:
                            trial[s][i], trial[q][j] = y, x
                            break
                if all(len(set(v)) == len(v) for v in trial.values()):
                    content = trial
                    break
        names = {i["id"]: i["name"] for i in doc["items"]}
        out["shops"] = []
        for sh in doc["shops"]:
            if content[sh["id"]] != [it["id"] for it in sh["items"]]:
                out["shops"].append({"id": sh["id"], "items": content[sh["id"]]})
                log.append(f"{sh['name']} ({sh['id']}): " + ", ".join(names.get(i, str(i)) for i in content[sh["id"]]))

    if opt["recruit_costs"]:
        log.append("[recruit costs]")
        r = rng(seed, "recruit_costs")
        for key in ("transfer_prices", "search_prices"):
            out[key] = []
            for line in doc.get(key, []):
                if line["cost"] <= 1:  # the story's own players' line
                    continue
                cost = max(5, round(line["cost"] * r.uniform(0.5, 1.5) / 5) * 5)
                if cost != line["cost"]:
                    out[key].append({"id": line["id"], "cost": cost})
            log.append(f"{key}: {len(out[key])} lines")

    if opt["chaos_levels"]:
        log.append("[levels]")
        r = rng(seed, "levels")
        out["matches"] = []
        for m in doc["matches"]:
            level = min(99, max(1, round(m["level"] * r.uniform(0.7, 1.3))))
            if level != m["level"]:
                out["matches"].append({"id": m["id"], "level": level})
                log.append(f"match {m['id']} ({m['opponent_name']}): level {m['level']} -> {level}")

    if players:
        out["players"] = [players[k] for k in sorted(players)]
    if teams:
        out["teams"] = [teams[k] for k in sorted(teams)]
    return {k: v for k, v in out.items() if v}, log


def summary(seed: str, opt: dict) -> str:
    on = [k for k, (default, _) in OPTIONS.items() if opt[k] != default]
    return f"seed {seed}" + (f", {', '.join(('' if opt[k] else 'no ') + k for k in on)}" if on else ", default options")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("image", type=Path, nargs="?", help="the game: ie2fr.pak, ie1.pak or the .nds")
    ap.add_argument("out", type=Path, nargs="?", help="the mod folder to write")
    ap.add_argument("--seed", help="any text (a random one when not given)")
    ap.add_argument("--mod", type=Path, help="randomize this mod's tables instead of the game's")
    ap.add_argument("--spoiler", type=Path, help="write what changed to this file (keep it out of the mod: it names the game's players)")
    ap.add_argument("--options", type=Path, help="a JSON of options ({\"shops\": false}), before the switches below")
    ap.add_argument("--list-options", action="store_true", help="the options, their defaults, and stop")
    for name, (default, text) in OPTIONS.items():
        flag = name.replace("_", "-")
        ap.add_argument(f"--{flag}", dest=name, action="store_true", default=None, help=text + (" (default)" if default else ""))
        ap.add_argument(f"--no-{flag}", dest=name, action="store_false", help=argparse.SUPPRESS)
    args = ap.parse_args()
    if args.list_options:
        for name, (default, text) in OPTIONS.items():
            print(f"{name:20} {'on ' if default else 'off'}  {text}")
        return 0
    if not args.image or not args.out:
        ap.error("the game and the mod folder are needed")
    opt = defaults()
    if args.options:
        opt.update(json.loads(args.options.read_text(encoding="utf-8")))
    opt.update({k: getattr(args, k) for k in OPTIONS if getattr(args, k) is not None})
    seed = args.seed or secrets.token_hex(4)

    import mod as modtool
    from ntr.games import game_of_rom, mod_games
    code = modtool.load_image(args.image).header.game_code
    if code.startswith("YEE"):
        import ie1_data as data
        get, _ = data.read(args.image, args.mod)
        doc, game = data.export(get), mod_games(data.GAME)
    else:
        import ie2_data as data
        get, _ = data.read(args.image, args.mod)
        doc, game = data.export(get), mod_games(game_of_rom(code))
    edits, log = randomize(doc, seed, opt)
    if code.startswith("YEE"):
        edits["game"] = doc["game"]

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "mod.ini").write_text(
        f"[mod]\nname = Randomizer {seed}\nversion = {VERSION}.0\nauthor = ie_randomizer\n"
        f"description = Randomizer: {summary(seed, opt)}.\ngame = {game}\n", encoding="utf-8")
    with tempfile.TemporaryDirectory() as tmp:
        edit = Path(tmp) / "edits.json"  # names of the game's players: never kept in the mod
        edit.write_text(json.dumps(edits, ensure_ascii=False), encoding="utf-8")
        status = data.cmd_apply(argparse.Namespace(image=args.image, json=edit, out=args.out, mod=args.mod))
    manifest = {"tool": "ie_randomizer", "version": VERSION, "seed": seed, "options": opt, "game": code,
                "changed": {k: len(v) for k, v in edits.items() if isinstance(v, list)}}
    (args.out / "randomizer.json").write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8")
    if args.spoiler:
        args.spoiler.write_text(f"IE randomizer v{VERSION}, {code}, {summary(seed, opt)}\n" + "\n".join(log) + "\n", encoding="utf-8")
    print(f"{args.out}: randomizer {summary(seed, opt)}")
    return status


if __name__ == "__main__":
    sys.exit(main())
