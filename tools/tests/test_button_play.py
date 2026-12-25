"""Playing with the buttons and the dialogue text speed (runtime/src/button_play.cpp, docs/features/BUTTON-PLAY.md).

The engine turns the DS buttons into the game's actions on the screens and in the matches that only answer the
stylus on a DS. Recorded inputs (NTR_INPUT) are DS inputs, so the tests turn it on with NTR_BUTTON_PLAY=1; without
it the same inputs do what they did before (a check that recorded routes are not changed).

- Source checks (always): the module is in the runtime's sources, every IE1 and IE2 header names its
  table and shift, the host calls it before the native mods, and the text speed is a setting of the menu.
- IE1, French cartridge (build/cmake-rel-ie1/game/ie1 and its ie1.pak): a new game is played to the field with the
  buttons (the bag is checked in test_native_mods); the first dialogue of the field shows its whole
  first page at once with text_speed = instant, letter by letter as in the game.
- IE1 match (IE1_MATCH_SAVE, a local save before the friendly match against Occulte; skipped without it): the
  teams' pages and the placement with A, the kick-off pass with A, the player run by the D-pad through the game's
  own order, a duel's command under the cursor with A, the orders (L stops the match, a run is drawn, L starts it again), any player moved at the placement with R, a penalty (every foul
  is one with the helper mod all_penalties.c); R held reaches the game (its burning phase); without NTR_BUTTON_PLAY the kick-off still waits for a touch.
- IE2, French Tempête de Feu (IE2_MATCH_SAVE, a local save before the match against the fake emperors; skipped
  without it): the bag, a dialogue page at once, "Sortez votre stylet !", the teams, the placement, the kick-off,
  a run and a duel's command, with the buttons only.
- IE2 penalty (IE2_PENALTY_SAVE, a local save before the match of chapter 9; skipped without it): up held and A
  again and again while the kicker goes to the ball (every foul is one in the box with the helper mod box_fouls.c).
"""
import os
import re
import shutil
import struct
import tempfile
import unittest
from pathlib import Path

from .test_ie1_boot import EXE, GAME
from .test_ie2_boot import EXE as IE2_EXE, GAME as IE2_GAME
from .test_native_mods import (IE2_ROUTE, IE2_SAVE, LETTERS, MATCH_BUTTONS, MATCH_SAVE, ROUTE_BUTTONS,
                               ROUTE_TO_KICKOFF, TALK, TEXT_FRAME, TO_FIELD, BALL, build_helper_mod, run_game)

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"


ROSTER = 0x020E09E0  # IE1 (YEEF): the match's players, 0xFC bytes each; +0xE8 points to the place on the field
BURNING = 0x020FA5D4  # IE1 (YEEF): the burning phase ("Frénésie") asked for with L or R (R alone in the second way)
PLACES = 0x0212B0A8  # IE1 (YEEF): the places of the first 16 players on the field, 0x20 bytes each


class SourceTest(unittest.TestCase):
    def test_module_is_built_and_called(self):
        self.assertIn("src/button_play.cpp", (ROOT / "runtime" / "CMakeLists.txt").read_text(encoding="utf-8"))
        host = (SRC / "host.cpp").read_text(encoding="utf-8")
        self.assertIn("button_play_input(", host)
        self.assertLess(host.index("button_play_input("), host.index("mods_native_input(buttons"))
        self.assertIn("text_speed_set(", host)
        self.assertIn("button_play_install_hooks();", (SRC / "mods.cpp").read_text(encoding="utf-8"))

    def test_every_cartridge_has_its_table(self):
        # (the shift in parentheses: the address checks of test_ie2en.py read every "NTR_x 0x...u" as an address)
        shifts = {"ie1": ("1", "0"), "ie1en": ("1", "(0x560u)"), "ie1it": ("1", "(0x200u)"), "ie1es": ("1", "(0x120u)"),
                  "ie1jp": ("3", "0"),  # the 2008 build: a table of its own
                  "ie2fr": ("2", "0"), "ie2en": ("2", "(0x620u)"), "ie2it": ("2", "(0x3C0u)"), "ie2es": ("2", "(0x1E0u)")}
        for game, (table, shift) in shifts.items():
            text = (SRC / f"game_{game}.h").read_text(encoding="utf-8")
            self.assertIn(f"#define NTR_BP_GAME {table}\n", text, game)
            self.assertIn(f"#define NTR_BP_SHIFT {shift}\n", text, game)

    def test_after_a_goal_a_goes_back_to_the_match(self):
        # The game lists the replay first: seen in both European games, A showed it again and again.
        text = (SRC / "button_play.cpp").read_text(encoding="utf-8")
        self.assertIn("kAreaGoalReplay = 0x15, kAreaGoalBack = 0x16", text)
        self.assertIn("kAreaGoalBack = 0xF, kAreaGoalReplay = 0xE", text)

    def test_the_placement_starts_on_begin(self):
        # A small match has « Fuite » first: A ran away from it.
        self.assertIn("find_area(list, n, match ? kAreaOk : kAreaGo)", (SRC / "button_play.cpp").read_text(encoding="utf-8"))

    def test_players_are_found_by_slot(self):
        # The ball names a slot. By rank in the roster, the rivals were lost after two matches without leaving the
        # game (each match puts them further): no shot, and a free kick that never left.
        text = (SRC / "button_play.cpp").read_text(encoding="utf-8")
        self.assertIn("uint32_t player_at(int i) { return rd32(at(kFrench.roster) + kPlayersAt + 4 * uint32_t(i)); }", text)
        self.assertIn("kPlaces = kRoster + 0x81F0u", (SRC / "native_match.cpp").read_text(encoding="utf-8"))

    def test_text_speed_setting(self):
        self.assertIn("text_speed = game", (SRC / "config.cpp").read_text(encoding="utf-8"))
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn('"game", "text_speed", {"game", "fast", "instant"}', ui)


def _game(exe: Path, pak: str):
    return exe.exists() and (exe.parent / pak).exists() and os.name != "nt"


@unittest.skipUnless(_game(EXE, "ie1.pak"), f"{EXE} or its ie1.pak missing")
class Ie1ButtonsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.runs = {}
        for name, frames, inputs, env in (
                ("instant", TEXT_FRAME + 1, TO_FIELD + TALK, {"NTR_BUTTON_PLAY": "1", "NTR_TEXT_SPEED": "instant"}),
                ("game", TEXT_FRAME + 1, TO_FIELD + TALK, {"NTR_BUTTON_PLAY": "1"}),
                ("recorded", 2100, TO_FIELD, {})):
            data = tmp / name
            data.mkdir()
            cls.runs[name] = run_game(data, (), frames, inputs, env={**env, "NTR_PEEK": f"{LETTERS:X}:1"})

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_no_simulated_touch(self):
        # Every action is one of the game's own: the module has no way to touch the screen for the player.
        self.assertIn("bool button_play_input(uint16_t& buttons, bool pen, float stick_x, float stick_y);", (SRC / "button_play.h").read_text(encoding="utf-8"))
        self.assertNotIn("[buttons]", self.runs["recorded"][0])  # recorded inputs stay DS inputs

    def test_field(self):
        self.assertIn("[ovl] overlay 0 active", self.runs["instant"][0])  # the bag: test_native_mods.Ie1NativeModsTest

    def test_text_speed(self):
        self.assertEqual(self.runs["instant"][1][TEXT_FRAME][0], 89)  # the whole first page: three lines
        self.assertLess(self.runs["game"][1][TEXT_FRAME][0], 8)  # letter by letter, as in the game


@unittest.skipUnless(_game(EXE, "ie1.pak") and MATCH_SAVE and Path(MATCH_SAVE).is_file(),
                     "IE1_MATCH_SAVE (a local test save) or the game missing")
class Ie1MatchButtonsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.runs = {}
        # The route's own A presses take "Sortez votre stylet !", the teams and the placement, then the kick-off (at
        # frame 8008): up held while the receiver has the ball, then A for the duels.
        play = "8020-8120:UP;" + "".join(f"{f}-{f + 2}:A;" for f in range(8300, 9000, 30))
        for name, frames, inputs, env in (("with", 9000, ROUTE_BUTTONS + play, {"NTR_BUTTON_PLAY": "1"}),
                                          ("without", 8700, ROUTE_TO_KICKOFF + MATCH_BUTTONS, {})):
            data = tmp / name
            data.mkdir()
            save = tmp / f"{name}.sav"
            shutil.copyfile(MATCH_SAVE, save)
            cls.runs[name] = run_game(data, (), frames, inputs, save=save, env={**env, "NTR_PEEK": f"{BALL:X}:8"})
        # L held for two seconds (the game counts 60 of its updates), and every foul as a penalty.
        for name, mods, frames, inputs in (
                ("burning", (), 8260, ROUTE_BUTTONS + "8060-8230:R;"),
                ("penalties", ("all-penalties",), 9300,
                 ROUTE_BUTTONS + "".join(f"{f}-{f + 2}:A;" for f in range(8060, 9300, 30)))):
            data = tmp / name
            (data / "mods").mkdir(parents=True)
            if mods:
                build_helper_mod(data / "mods", "all-penalties", "all_penalties.c", '["0x0206c80c"]')
            save = tmp / f"{name}.sav"
            shutil.copyfile(MATCH_SAVE, save)
            cls.runs[name] = run_game(data, mods, frames, inputs, save=save,
                                      env={"NTR_BUTTON_PLAY": "1", "NTR_PEEK": f"{BURNING:X}:1"})

        # The orders: a tap on L, another player to the left, a run drawn up the field with A held, a tap on L.
        data = tmp / "orders"
        data.mkdir()
        save = tmp / "orders.sav"
        shutil.copyfile(MATCH_SAVE, save)
        cls.runs["orders"] = run_game(data, (), 8300, ROUTE_BUTTONS + "8090-8092:L;8100-8102:LEFT;8110-8160:A+UP;8180-8182:L;",
                                      save=save, env={"NTR_BUTTON_PLAY": "1", "NTR_PEEK": f"{PLACES:X}:200"})

        # The placement: R held, X takes the player at the left (roster index 4), left moves him. His place is found
        # through the roster, then read in a second run.
        address = ROSTER + 0xFC * 4 + 0xE8
        for name in ("place", "moved"):
            data = tmp / name
            data.mkdir()
            save = tmp / f"{name}.sav"
            shutil.copyfile(MATCH_SAVE, save)
            peek = run_game(data, (), 7440, ROUTE_BUTTONS + "7350-7375:R;7376-7377:R+X;7378-7380:R;7381-7400:R+LEFT;",
                            save=save, env={"NTR_BUTTON_PLAY": "1", "NTR_PEEK": f"{address:X}:8"})[1]
            address = int.from_bytes(peek[7430][:4], "little")
        cls.moved = [struct.unpack("<ii", peek[f]) for f in (7379, 7430)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_any_player_moved_at_the_placement(self):
        (x0, y0), (x1, y1) = self.moved
        self.assertTrue(15 <= (x0 - x1) / 4096 <= 45, self.moved)
        self.assertLess(abs(y0 - y1), 4096)

    def test_before_the_kickoff(self):
        out = self.runs["with"][0]
        self.assertIn("A: the stylus screen", out)
        self.assertGreaterEqual(out.count("A: Suite (the teams)"), 5)  # the pages of both teams
        self.assertRegex(out, r"command [0-9a-f]+ \(state [0-9a-f]+\)")  # Début, under the cursor

    def test_play(self):
        out = self.runs["with"][0]
        self.assertRegex(out, r"f80\d\d A: pass 1->\d+")  # the kick-off
        self.assertRegex(out, r"run \d+ \+0\.00,-1\.00")  # up held: the game's order for a run
        delay = re.search(r"run answered after (\d+) frames", out)  # the player turns that way
        self.assertIsNotNone(delay)
        self.assertLess(int(delay[1]), 40)
        self.assertRegex(out, r"command [0-9a-f]+ \(state b\)")  # a duel

    def test_penalties(self):
        out = self.runs["penalties"][0]  # A takes the cell under the cursor, and the match goes on to the next foul
        self.assertGreaterEqual(len(re.findall(r"penalty cell [0-9a-f]+ \(state f\)", out)), 2)

    def test_orders_stop_the_match(self):
        out, places = self.runs["orders"]
        self.assertIn("L: orders, the match waits", out)
        self.assertRegex(out, r"run of \d+ drawn: [4-9] places")
        self.assertIn("L: the match goes on", out)
        self.assertEqual(places[8096], places[8178])
        self.assertNotEqual(places[8190], places[8290])

    def test_burning_phase(self):
        flag = self.runs["burning"][1]  # R stays the game's: held, they start its burning phase
        self.assertEqual((flag[8100][0], flag[8259][0]), (0, 1))

    def test_kickoff_waits_without_buttons(self):
        ball = self.runs["without"][1]
        self.assertEqual(ball[8405], ball[8440])


@unittest.skipUnless(_game(IE2_EXE, "ie2firestorm.pak") and IE2_SAVE and Path(IE2_SAVE).is_file(),
                     "IE2_MATCH_SAVE (a local test save) or the game missing")
class Ie2ButtonsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        data = Path(cls.tmp.name) / "data"
        data.mkdir()
        save = Path(cls.tmp.name) / "run.sav"
        shutil.copyfile(IE2_SAVE, save)
        # the route's A presses take the kick-off at frame 3919: up held after it, then A every 40 frames
        route = ";".join(e for e in IE2_ROUTE.split(";") if e and not 3930 < int(e.split("-")[0]) < 4200) + ";"
        cls.out, cls.peek = run_game(data, (), 4800, route + "3923-3990:UP;"
                                     + "".join(f"{f}-{f + 1}:A;" for f in range(4500, 4800, 40)),
                                     save=save, exe=IE2_EXE,
                                     env={"NTR_BUTTON_PLAY": "1", "NTR_TEXT_SPEED": "instant",
                                          "NTR_PEEK": f"{0x020DC314 + 0x1E81:X}:1"})

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_field_and_text(self):
        self.assertIn("Select: the bag", self.out)
        shown = min(f for f in self.peek if f > 2239 and self.peek[f][0])
        self.assertEqual(self.peek[shown][0], 63)  # a page at once

    def test_match(self):
        out = self.out
        self.assertIn("A: the stylus screen", out)
        self.assertIn("A: Suite (the teams)", out)
        self.assertRegex(out, r"command [0-9a-f]+ \(state [0-9a-f]+\)")  # the placement
        self.assertRegex(out, r"A: pass \d+->\d+")
        self.assertRegex(out, r"run \d+ \+0\.00,-1\.00")
        delay = re.search(r"run answered after (\d+) frames", out)
        self.assertIsNotNone(delay)
        self.assertLess(int(delay[1]), 40)


PENALTY_SAVE = os.environ.get("IE2_PENALTY_SAVE", "")


@unittest.skipUnless(_game(IE2_EXE, "ie2firestorm.pak") and PENALTY_SAVE and Path(PENALTY_SAVE).is_file(),
                     "IE2_PENALTY_SAVE (a local test save) or the game missing")
class Ie2PenaltyTest(unittest.TestCase):
    def test_the_kicker_is_left_alone(self):
        # A run asked for while he goes to the ball took his kick away: the match stayed there for good.
        with tempfile.TemporaryDirectory() as tmp:
            data = Path(tmp) / "data"
            (data / "mods").mkdir(parents=True)
            build_helper_mod(data / "mods", "box-fouls", "box_fouls.c", '["0x01ff85cc"]')
            save = Path(tmp) / "run.sav"
            shutil.copyfile(PENALTY_SAVE, save)
            route = ";".join(e for e in IE2_ROUTE.split(";") if e and not 3930 < int(e.split("-")[0]) < 4200) + ";"
            play = "".join(f"{f}-{f + 20}:UP;{f + 21}-{f + 23}:UP+A;{f + 24}-{f + 29}:UP;" for f in range(3960, 5200, 30))
            out = run_game(data, ("box-fouls",), 5200, route + play, save=save, exe=IE2_EXE,
                           env={"NTR_BUTTON_PLAY": "1", "NTR_TEXT_SPEED": "instant"})[0]
        self.assertRegex(out, r"penalty cell [0-9a-f]+ \(state f\)")


if __name__ == "__main__":
    unittest.main()
