"""Our own save files in the running game (runtime/game/save_vault.h), against the imitated save chip.

With the game's own menu, from a new game: the same script played with our files and with
NTR_SAVE_FORMAT=chip gives the same .sav, byte for byte; the .iesave holds the same save (read here by
tools/ie_save.py, a second writing of the format); the copied blocks are what the game's memory holds.

IE_RECOMP_SAVES=<folder> also continues every .sav of a folder (IE1 YEEF, IE2 BEEF) both ways: loaded as
« Continuer » does, saved again by the game a few seconds later (the online start's test mode), quit. The save
must be the same with our files and with the chip, but for the play time (the chip makes the game wait a frame or
two) and the people walking about; and hold the same bag, team, points and story as before. A save made in the
middle of a scene is played on with A until the game lets go. None of these saves is in the repository.

Integration test: skipped without build/cmake-rel-<game>/game/<exe> and its .pak (tools/build.py)."""
from __future__ import annotations

import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

import ie_save

from .test_ie1_regions import new_game_and_save
from .test_ie2_save import SAVE_EXIT, save_route

ROOT = Path(__file__).resolve().parents[2]
GAMES = {"ie1": ("ie1", "ie1.pak", 9520), "ie2fr": ("ie2", "ie2firestorm.pak", SAVE_EXIT)}
CODES = {b"YEEF": "ie1", b"BEEF": "ie2fr"}
# What playing on for a few seconds does not change. Not in the list: play time, places, counters.
MOVING = ("actors", "map_objects")
KEPT = ("items", "players", "guest_players", "team", "lineup", "players_met", "players_joined", "players_listed",
        "options", "record", "story", "save_id", "link", "events")


def game_dir(game: str) -> Path:
    return ROOT / "build" / f"cmake-rel-{game}" / "game"


def built(game: str) -> bool:
    exe, pak, _ = GAMES[game]
    return (game_dir(game) / exe).exists() and (game_dir(game) / pak).exists()


def play(game: str, data: Path, exit_frame: int, **env: str) -> str:
    exe = game_dir(game) / GAMES[game][0]
    full = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(exit_frame),
                NTR_RTC="2026-12-08 01:00:00", NTR_SAVE=str(data / "saves" / "test.sav"), NTR_DATA_DIR=str(data), **env)
    full.pop("IE_RECOMP_SAVES", None)
    done = subprocess.run([str(exe)], capture_output=True, text=True, encoding="utf-8", errors="replace", env=full,
                          timeout=1800, cwd=game_dir(game))
    return f"exit {done.returncode}\n" + done.stdout + done.stderr


def differences(a: bytes, b: bytes) -> set[str]:
    """What two saves do not have in common: "profile.play_frames", "players", "unread:shop"..."""
    one, two = ie_save.encode(a), ie_save.encode(b)
    out = set()
    for group in one["state"].keys() | two["state"].keys():
        x, y = one["state"].get(group), two["state"].get(group)
        if isinstance(x, dict) and isinstance(y, dict):
            out |= {f"{group}.{k}" for k in x.keys() | y.keys() if x.get(k) != y.get(k)}
        elif x != y:
            out.add(group)
    unread = [{(e["at"], str(e)): e.get("in") for e in root["unread"]} for root in (one, two)]
    return out | {f"unread:{(unread[0] | unread[1])[k]}" for k in unread[0].keys() ^ unread[1].keys()}


def ours(data: Path) -> bytes:
    return ie_save.decode(json.loads((data / "saves" / "test.iesave").read_text(encoding="utf-8")))


class NewGameTest(unittest.TestCase):
    def _both_ways(self, game: str, route: str) -> None:
        if not built(game):
            self.skipTest(f"build/cmake-rel-{game} missing")
        saves = {}
        for mode in ("native", "chip"):
            with tempfile.TemporaryDirectory() as tmp:
                data = Path(tmp)
                log = play(game, data, GAMES[game][2], NTR_INPUT=route, NTR_SAVE_FORMAT=mode, NTR_LOG_CARD="1")
                self.assertTrue(log.startswith("exit 0"), log[-3000:])
                self.assertIn("[save] game save complete (commit 1)", log)
                saves[mode] = (data / "saves" / "test.sav").read_bytes()
                chip_writes = log.count("[card] request 8 ")
                if mode == "native":
                    self.assertEqual(chip_writes, 0, "nothing of the save goes through the chip")
                    self.assertEqual(ours(data), saves[mode])
                    self.assertFalse((data / "saves" / "test.iesave.part").exists())
                    line = next(x for x in log.splitlines() if "save compared with the game's memory" in x)
                    self.assertRegex(line, r"memory: \d{4,} bytes the same, 0 not$")
                    copies = sorted((data / "saves" / "history" / "test.sav").glob("*.iesave"))
                    self.assertTrue(copies)
                else:
                    self.assertGreater(chip_writes, 100)
                    self.assertFalse((data / "saves" / "test.iesave").exists())
        self.assertEqual(saves["native"], saves["chip"], "the same save, byte for byte")

    def test_ie1(self) -> None:
        self._both_ways("ie1", new_game_and_save("ie1"))

    def test_ie2(self) -> None:
        self._both_ways("ie2fr", save_route())


@unittest.skipUnless(os.environ.get("IE_RECOMP_SAVES"), "IE_RECOMP_SAVES not set")
class ContinueRealSavesTest(unittest.TestCase):
    def test_loaded_saved_again_and_quit(self) -> None:
        done = same = 0
        waiting = []
        for path in sorted(Path(os.environ["IE_RECOMP_SAVES"]).rglob("*.sav")):
            before = path.read_bytes()
            game = CODES.get(before[0x14:0x18])
            if len(before) != 0x10000 or not game or not before[0x24] or not built(game):
                continue
            with self.subTest(save=path.name):
                after = self._continue(game, before, "")  # no button: the player stands where he saved
                in_a_scene = "game save complete" not in after["native log"]
                if in_a_scene:
                    after = self._continue(game, before, ";".join(f"{f}-{f + 3}:A" for f in range(200, 4500, 40)), 6000)
                if "game save complete" not in after["native log"]:  # a long scene or a match: no save to compare
                    self.assertNotIn("game save complete", after["chip log"])
                    self.assertEqual(after["native"], after["chip"])
                    waiting.append(path.name)
                    continue
                self.assertNotRegex(after["native log"], r"save compared with the game's memory: .*, [1-9]\d* not")
                self.assertNotEqual(after["native"], before)
                allowed = {"profile.play_frames", "summary.play_frames", *MOVING, *(f"unread:{m}" for m in MOVING)}
                self.assertEqual(differences(after["native"], after["chip"]) - allowed, set())
                old, new = (ie_save.encode(x)["state"] for x in (before, after["native"]))
                self.assertGreater(new["summary"]["saves"], old["summary"]["saves"])
                for key in () if in_a_scene else KEPT:
                    self.assertEqual(old.get(key), new.get(key), key)
                self.assertEqual(old["profile"]["money"], new["profile"]["money"])
                self.assertEqual(old["profile"]["name"], new["profile"]["name"])
                done += 1
                same += after["native"] == after["chip"]
        self.assertGreater(done, 0, "no save of a game that is built here")
        print(f"\n{done} saves continued and saved again both ways, {same} of them the same byte for byte; "
              f"still in a scene: {waiting}")

    def test_the_next_sessions(self) -> None:
        """One save per game: played, quit, continued from our file, continued again after the .sav was cut."""
        seen = set()
        for path in sorted(Path(os.environ["IE_RECOMP_SAVES"]).rglob("*.sav")):
            before = path.read_bytes()
            game = CODES.get(before[0x14:0x18])
            if len(before) != 0x10000 or not game or game in seen or not before[0x24] or not built(game):
                continue
            with self.subTest(save=path.name), tempfile.TemporaryDirectory() as tmp:
                data, sav = Path(tmp), Path(tmp) / "saves" / "test.sav"
                sav.parent.mkdir()
                sav.write_bytes(before)
                states = [ie_save.encode(before)["state"]]
                for expected in ("taken from the .sav", "our file", "a good copy"):
                    if expected == "a good copy":
                        sav.write_bytes(sav.read_bytes()[:20000])
                    log = play(game, data, 1000, NTR_ONLINE_BOOT_TEST="1", NTR_ONLINE_AUTOSAVE_SECS="10",
                               NTR_ONLINE_IE2="1")
                    if expected == "taken from the .sav" and "game save complete" not in log:
                        break  # in the middle of a scene: another one
                    self.assertIn(f"test.sav: {expected}\n", log)
                    self.assertIn("[save] game save complete", log)
                    self.assertEqual(ours(data), sav.read_bytes())
                    states.append(ie_save.encode(sav.read_bytes())["state"])
                else:
                    seen.add(game)
                for old, new in zip(states, states[1:]):
                    self.assertGreater(new["profile"]["play_frames"], old["profile"]["play_frames"])
                    for key in KEPT:
                        self.assertEqual(old.get(key), new.get(key), key)
        self.assertTrue(seen, "no save of a game that is built here")

    def _continue(self, game: str, before: bytes, inputs: str, exit_frame: int = 1000) -> dict:
        after = {}
        for mode in ("native", "chip"):
            with tempfile.TemporaryDirectory() as tmp:
                data = Path(tmp)
                (data / "saves").mkdir()
                (data / "saves" / "test.sav").write_bytes(before)  # an old save: nothing else to do
                log = play(game, data, exit_frame, NTR_ONLINE_BOOT_TEST="1", NTR_ONLINE_AUTOSAVE_SECS="10",
                           NTR_ONLINE_IE2="1", NTR_SAVE_FORMAT=mode, NTR_INPUT=inputs)
                self.assertTrue(log.startswith("exit 0"), log[-2000:])
                after[mode], after[f"{mode} log"] = (data / "saves" / "test.sav").read_bytes(), log
                if mode == "native":
                    self.assertEqual(ours(data), after[mode])
        return after


if __name__ == "__main__":
    unittest.main()
