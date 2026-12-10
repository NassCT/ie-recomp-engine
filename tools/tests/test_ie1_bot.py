"""The IE1 match bot (tools/bot/ie1_match.py): IE1's memory read by the IE2 bot's policy.

Without the game: a made-up memory with only what the bot reads. Players at 0x0225E860 + 0x40*slot,
ball at 0x020C4E80, camera at 0x020C4D98 (y, then x). A 4 against 4 mini-match leaves the slots of
an earlier 11-a-side match where they were: those players are not on the field. Before anyone has
moved, a slot counts when it stands between the two keepers; once players move, the ones that moved
(and the keepers) count. The goal we attack is in front of the opponents' keeper. When the
opponents have the ball, the bot drags our nearest field player onto it.

Before "Début" the slots may still hold the last match: the kick-off then puts each keeper in his goal
at once, and the bot learns the field again from there. The kick-off prompt ("Toucher l'endroit où
envoyer le ballon !") is read on grass and on the grey floor of the computer room (the Otaku players'
challenge, chapter 5); the pre-match screen of a random encounter has three buttons (Fuite, Début,
Menu) and the bot touches Début, the middle one. The screens are made-up pictures with only the
pixels the bot looks at.
"""
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path

try:
    from PIL import Image
except ImportError:  # Pillow is not installed (the GitHub runners): the bot's tools need it
    raise unittest.SkipTest("Pillow (PIL) is not installed")

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bot"))
import ie1_match  # noqa: E402
import ie2_match  # noqa: E402


class Mem:
    def __init__(self, players, ball, cam, code="YEEF", d="/nonexistent"):
        self.dir = d
        self.players, self.ball, self.cam, self.code = players, ball, cam, code

    def read(self, addr, n):
        if addr == ie1_match.GAME_CODE:
            return self.code.encode()[:n]
        if addr == ie1_match.PLAYERS:
            raw = bytearray(32 * 0x40)
            for i, (x, y) in self.players.items():
                struct.pack_into('<2i', raw, i * 0x40, int(x * 4096), int(y * 4096))
            return bytes(raw[:n])
        if addr == ie1_match.BALL:
            return struct.pack('<3i', *(int(v * 4096) for v in self.ball))
        if addr == ie1_match.CAMERA:
            return struct.pack('<2i', self.cam[1], self.cam[0])
        raise AssertionError(hex(addr))

    def shot(self, path): pass


GRASS, FLOOR = (90, 160, 60), (181, 165, 156)  # the computer room's grey floor (YEEF, measured)
BLUE_BUTTON, RED_BUTTON, GAP = (107, 181, 222), (231, 123, 123), (247, 181, 66)


def screen(floor, draw=None):
    """Both screens (256x384): the top one black, the bottom one the field's floor, with draw(put) on it."""
    im = Image.new("RGB", (256, 384), (0, 0, 0))
    for x in range(256):
        for y in range(192): im.putpixel((x, 192 + y), floor)
    if draw: draw(lambda x, y, c: im.putpixel((x, 192 + y), c))
    return im


def kick_prompt(put):
    """One centred line of white letters at the top: "Toucher l'endroit où envoyer le ballon !"."""
    for x in range(44, 213, 4):
        for y in range(5, 9): put(x, y, (255, 255, 255))


def buttons(*spans):
    """Command buttons along the bottom, (x0, x1, colour) each; the gaps between them are yellow."""
    def draw(put):
        for x in range(256):
            for y in range(163, 190): put(x, y, GAP)
        for x0, x1, c in spans:
            for x in range(x0, x1 + 1):
                for y in range(165, 188): put(x, y, c)
    return draw


ENCOUNTER = buttons((8, 70, BLUE_BUTTON), (97, 160, BLUE_BUTTON), (185, 247, RED_BUTTON))  # Fuite, Début, Menu
CHALLENGE = buttons((8, 135, BLUE_BUTTON), (150, 247, RED_BUTTON))  # Début, Menu


def state(im):
    with tempfile.TemporaryDirectory() as d:
        im.save(f"{d}/cur.bmp")
        return ie2_match.screen_state(f"{d}/cur.bmp")[0]


# A mini-match: our keeper (0), Jack (1), Kevin (2), Axel (10) against 16-19; 5 and 20 are left over
# from an earlier match (one far below the field, one inside it).
KICKOFF = {0: (256, 333), 1: (175, 207), 2: (326, 207), 10: (255, 224), 5: (164, 516),
           16: (256, 33), 17: (256, 125), 18: (329, 125), 19: (179, 125), 20: (385, 311)}


class Ie1BotTest(unittest.TestCase):
    def setUp(self):
        ie1_match.LAY.__init__()
        ie1_match.install()

    def tearDown(self):
        ie2_match.DEFEND = ie2_match.KEEPER_PLAYS = ie2_match.GREY_PANEL = False
        ie2_match.SHOT_RANGE, ie2_match.FIELD, ie2_match.GOAL = 150, (40, 576, 40, 700), (308, 22)

    def test_each_cartridge_has_its_addresses(self):
        for code, players in (("YEEP", 0x0225E300), ("YEEI", 0x0225E660), ("YEEF", 0x0225E860)):
            ie1_match.LAY.__init__()
            pos, cam, ball = ie2_match.snap(Mem(KICKOFF, (255, 224, 0), (127, 95), code))
            self.assertEqual(ie1_match.PLAYERS, players, code)
            self.assertEqual(round(ball[0]), 255)

    def test_kickoff_field_goal_and_camera(self):
        pos, cam, ball = ie2_match.snap(Mem(KICKOFF, (255, 224, 0), (127, 95)))
        self.assertEqual(sorted(ie2_match.R), [0, 1, 2, 10])  # 5 is below our keeper: not on this field
        self.assertEqual(sorted(ie2_match.G), [16, 17, 18, 19, 20])  # 20 is inside it: kept until players move
        self.assertEqual(cam, (127, 95))
        self.assertEqual(ball, (255, 224, 0))
        self.assertEqual(ie2_match.GOAL, (256, 33 - 14))  # in front of the opponents' keeper, up the screen
        self.assertEqual(ie2_match.holder(pos, ball), 10)

    def test_slots_that_moved_count(self):
        ie2_match.snap(Mem(KICKOFF, (255, 224, 0), (127, 95)))
        moved = dict(KICKOFF)
        for i in (1, 2, 10, 17, 18, 19):
            moved[i] = (moved[i][0] + 5, moved[i][1] - 9)
        ie2_match.snap(Mem(moved, (255, 200, 0), (127, 95)))
        self.assertEqual(sorted(ie2_match.R), [0, 1, 2, 10])
        self.assertEqual(sorted(ie2_match.G), [16, 17, 18, 19])  # 20 never moved: left over

    def test_defend_drags_the_nearest_player_to_the_ball(self):
        mem = Mem(KICKOFF, (255, 224, 0), (127, 95))
        ie2_match.snap(mem)
        moved = dict(KICKOFF)
        moved.update({17: (200, 180), 18: (330, 130), 19: (180, 130), 1: (180, 200), 2: (330, 200), 10: (260, 215)})
        mem = Mem(moved, (200, 186, 0), (127, 95))
        pos, cam, ball = ie2_match.snap(mem)
        with open("/dev/null", "w") as log:
            bot = ie2_match.Bot(log)
            bot.defend(0, pos, cam, ball)
        first = bot.plan[0]
        self.assertEqual(first[0], 's')  # touch Jack (slot 1, the nearest) where he stands on the screen
        self.assertEqual((first[1], first[2]), (180 - 127, 200 - 95 - 6))
        last = [p for p in bot.plan if p and p[0] == 'w'][-1]
        self.assertEqual((round(last[1]), round(last[2])), (200, 186 - 6))  # dragged onto the ball

    def test_stale_slots_before_the_kick_off(self):
        # the pre-match screen: the slots still hold an earlier 11-a-side match (keepers at y 712 and 309)
        stale = {0: (308, 712), 16: (418, 309), 1: (390, 207), 9: (326, 369), 10: (224, 255), 17: (310, 440)}
        ie2_match.snap(Mem(stale, (255, 223, 0), (95, 127)))
        self.assertEqual(round(ie2_match.GOAL[1]), 309 - 14)  # learnt from the wrong keepers
        pos, cam, ball = ie2_match.snap(Mem(KICKOFF, (255, 224, 0), (127, 95)))  # Début: the keepers jump to their goals
        self.assertEqual(ie2_match.GOAL, (256, 33 - 14))
        self.assertEqual(sorted(ie2_match.R), [0, 1, 2, 10])
        self.assertEqual(ie2_match.holder(pos, ball), 10)

    def test_a_keeper_running_does_not_start_again(self):
        ie2_match.snap(Mem(KICKOFF, (255, 224, 0), (127, 95)))
        moved = dict(KICKOFF)
        for i in (1, 2, 10, 17, 18, 19):
            moved[i] = (moved[i][0] + 5, moved[i][1] - 9)
        for k in range(1, 30):  # our keeper comes out, a few pixels a frame
            moved[0] = (256, 333 - 3 * k)
            ie2_match.snap(Mem(moved, (255, 200, 0), (127, 95)))
        self.assertEqual(sorted(ie2_match.G), [16, 17, 18, 19])  # 20 never moved: still left over
        self.assertEqual(ie2_match.GOAL, (256, 33 - 14))


class Ie1ScreenTest(unittest.TestCase):
    def setUp(self):
        ie1_match.LAY.__init__()
        ie1_match.install()

    def tearDown(self):
        ie2_match.DEFEND = ie2_match.KEEPER_PLAYS = ie2_match.GREY_PANEL = False
        ie2_match.SHOT_RANGE, ie2_match.FIELD, ie2_match.GOAL = 150, (40, 576, 40, 700), (308, 22)

    def test_kick_off_prompt_on_grass_and_on_the_floor(self):
        self.assertEqual(state(screen(GRASS, kick_prompt)), "kick")
        self.assertEqual(state(screen(FLOOR, kick_prompt)), "kick")
        self.assertEqual(state(screen(FLOOR)), "other")
        self.assertEqual(state(screen((16, 24, 40), kick_prompt)), "other")  # a dark band, not a field

    def test_the_bot_kicks_off_on_the_floor(self):
        with tempfile.TemporaryDirectory() as d:
            screen(FLOOR, kick_prompt).save(f"{d}/cur.bmp")
            bot = ie2_match.Bot(io.StringIO())
            bot(Mem(KICKOFF, (255, 224, 0), (127, 95), d=d), 1000)
            touches = [p for p in bot.plan if p]
            self.assertTrue(touches)  # it touches where the ball goes
            self.assertTrue(all(p[0] in "sw" for p in touches))

    def test_debut_among_three_buttons(self):
        for screen_, touch in ((ENCOUNTER, (128, 170)), (CHALLENGE, (72, 170))):
            im = screen(FLOOR, screen_)
            self.assertEqual(state(im), "buttons")
            with tempfile.TemporaryDirectory() as d:
                im.save(f"{d}/cur.bmp")
                bot = ie2_match.Bot(io.StringIO())
                bot(Mem(KICKOFF, (255, 224, 0), (127, 95), d=d), 1000)
                first = bot.plan[0]
                self.assertEqual(ie2_match.clamp(first[1], first[2]), touch)


if __name__ == "__main__":
    unittest.main()
