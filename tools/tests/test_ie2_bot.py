"""The match bot's screen reading and manual mode (tools/bot/ie2_match.py, roadmap 1.5.c).

Without the game: the screens are drawn here, made-up pictures with only the pixels the bot looks
at. Open play is told by the orange outline of the hand icon at the top right of the bottom
screen, wherever it sits in that corner (in the friendly matches it is drawn a few pixels left of
where the story's first match has it). The red "Choisir un tir!" of the friendly matches is a shot choice,
not our keeper's duel: the bot touches Tir, or with a file WORKDIR/tech the first technique it can use. With a
file WORKDIR/manual the bot stops on the shot, duel
and defence choices and leaves them to the driver, for the screens the file names.
"""
import io
import os
import struct
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

try:
    from PIL import Image
except ImportError:  # Pillow is not installed (the GitHub runners): the bot's tools need it
    raise unittest.SkipTest("Pillow (PIL) is not installed")

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bot"))
import ie2_match  # noqa: E402

ORANGE = (239, 74, 0)


def screen(draw):
    """A 256x384 picture (both screens), grass green, with draw(put) adding bottom-screen pixels."""
    im = Image.new("RGB", (256, 384), (90, 160, 60))
    draw(lambda x, y, c: im.putpixel((x, 192 + y), c))
    return im


def hand(x0):
    """The outline of the hand icon: a box from x0 to x0 + 12, rows 5 to 17."""
    def draw(put):
        for x in range(x0, x0 + 13):
            put(x, 5, ORANGE); put(x, 17, ORANGE)
        for y in range(5, 18):
            put(x0, y, ORANGE); put(x0 + 12, y, ORANGE)
    return draw


def duel(put):
    for x in range(0, 256):
        for y in range(166, 186): put(x, y, (214, 82, 99))  # red: our shot (or our keeper)


def label(x0, x1):
    """White letters on a command button, from x0 to x1."""
    def draw(put):
        for x in range(x0, x1 + 1, 3):
            for y in range(172, 182): put(x, y, (255, 255, 255))
    return draw


def shot_choice(put):
    """The friendly matches' "Choisir un tir!": red "Tir" and "Lob", the technique button between them."""
    duel(put); label(7, 25)(put); label(151, 172)(put)
    for x in range(116, 141):
        for y in range(166, 188): put(x, y, (66, 66, 66))
    put(128, 176, (123, 0, 0))  # the red lightning


def power_gauge(put):
    """After Tir: "Définir la puissance du tir!", a wide red "Tir", the gauge, a small red "OK" (x 204 to 244)."""
    for x in range(4, 108):
        for y in range(164, 186): put(x, y, (214, 82, 99))
    for x in range(204, 245):
        for y in range(164, 186): put(x, y, (214, 82, 99))
    label(212, 234)(put)


def keeper_duel(put):
    """Our keeper's duel: red "Arrêt" and "Coup de poing" (a longer label)."""
    duel(put); label(7, 39)(put); label(151, 220)(put)


def technique_list(left, right, more=False):
    """The shot techniques, two a page: one box each side, blue when it can be used, grey when not; between them a
    red lightning when there is another page, else the return arrow (grey)."""
    def draw(put):
        for x in range(0, 256):
            for y in range(166, 188): put(x, y, (66, 66, 66))
        for x in range(0, 110):
            for y in range(168, 186): put(x, y, left); put(255 - x, y, right)
        put(128, 176, (123, 0, 0) if more else (123, 123, 123))
    return draw


class ScreenTest(unittest.TestCase):
    def state(self, im):
        with tempfile.TemporaryDirectory() as d:
            im.save(f"{d}/cur.bmp")
            return ie2_match.screen_state(f"{d}/cur.bmp")[0]

    def test_hand_where_the_story_has_it(self):
        self.assertEqual(self.state(screen(lambda put: (hand(233)(put), put(241, 12, ORANGE)))), "play")

    def test_hand_a_few_pixels_left(self):
        im = screen(hand(237))
        self.assertNotEqual(im.getpixel((241, 192 + 12)), ORANGE)
        self.assertEqual(self.state(im), "play")

    def test_the_buttons_of_a_set_piece_over_sand(self):
        """The river ground is as pale as the page of the line-up: its "Continuer" would be looked for elsewhere."""
        def sand(put):
            for x in range(256):
                for y in range(192): put(x, y, (248, 222, 120))
        def placing(put):
            sand(put)
            for x in range(40, 102):
                for y in range(163, 189): put(x, y, (107, 181, 230))
            for x in range(149, 212):
                for y in range(163, 189): put(x, y, (230, 120, 120))
        self.assertEqual(self.state(screen(placing)), "buttons")
        self.assertEqual(self.state(screen(sand)), "next")

    def test_the_player_too_near_the_ball_is_known_by_memory(self):
        bot = ie2_match.Bot(None)
        pos = {0: (300, 690), 3: (522, 440), 7: (300, 530), 20: (540, 430)}
        with mock.patch.object(ie2_match, "R", [0, 3, 7]):
            self.assertEqual(bot.nearest_ours(pos, (300, 384), (538, 446)), (222, 48))
            self.assertIsNone(bot.nearest_ours(pos, (0, 0), (538, 446)))  # off the screen
            self.assertEqual(bot.nearest_ours(pos, (300, 384), (538, 446), 1), bot.nearest_ours(pos | {3: (900, 900)}, (300, 384), (538, 446)))
        with mock.patch.object(ie2_match, "R", []):
            self.assertIsNone(bot.nearest_ours(pos, (300, 384), (538, 446)))

    def test_no_hand(self):
        self.assertEqual(self.state(screen(lambda put: None)), "other")

    def test_red_duel(self):
        self.assertEqual(self.state(screen(duel)), "duel")

    def test_shot_choice_with_lob_greyed(self):
        def draw(put):
            put(5, 176, ie2_match.RED); put(128, 176, (239, 0, 0)); put(250, 176, (66, 66, 66))
        self.assertEqual(self.state(screen(draw)), "shot")

    def test_shot_choice_is_not_a_duel(self):
        self.assertEqual(self.state(screen(shot_choice)), "shot")
        self.assertEqual(self.state(screen(keeper_duel)), "duel")
        self.assertEqual(self.state(screen(power_gauge)), "power")


    def test_greyed_techniques_are_not_a_kick_prompt(self):
        """Too few TP for either technique, "Choisir un tir!" over the field: measured in a friendly match."""
        def draw(put):
            for x in range(256):
                for y in range(166, 188): put(x, y, (66, 66, 66) if 110 < x < 146 else (74, 74, 74))
            for x in range(80, 177, 4):
                for y in range(5, 9): put(x, y, (255, 255, 255))
        im = screen(draw)
        self.assertEqual(self.state(im), "greyed")
        im.putpixel((128, 192 + 176), (247, 8, 8))  # another page of techniques behind the middle button
        self.assertEqual(self.state(im), "greyed")
        im.putpixel((128, 192 + 176), (66, 66, 66))
        for y in range(166, 188): im.putpixel((250, 192 + y), (99, 189, 66))  # the last page: one technique only
        self.assertEqual(self.state(im), "greyed")
        with tempfile.TemporaryDirectory() as d:
            im.save(f"{d}/cur.bmp")
            bot = ie2_match.Bot(io.StringIO()); bot.stop = None
            bot(FakeIO(d), 1000)
            self.assertEqual(bot.plan[0], ("s", 128, 176))  # the middle button: back to Tir / Lob


class FakeIO:
    def __init__(self, d): self.dir = d
    def read(self, addr, n): return bytes(n)  # nobody on the field
    def shot(self, path): pass


class TwoGamesTest(unittest.TestCase):
    """The whole suite plays IE1 and IE2 in one process: the bot of one never reads the other's memory."""

    def test_ie2_after_ie1(self):
        import ie1_match
        self.addCleanup(ie2_match.use_ie2)
        names = ("snap", "STYLUS", "PLAY", "MANAGER_PTR", "DEFEND", "KEEPER_PLAYS", "PLAYERS", "BALL")
        ie2_match.use_ie2()
        own = [getattr(ie2_match, n) for n in names]
        ie1_match.install()
        self.assertNotEqual([getattr(ie2_match, n) for n in names], own)
        ie2_match.use_ie2()
        self.assertEqual([getattr(ie2_match, n) for n in names], own)
        ie2_match.use_ie2en()
        ie2_match.use_ie2()
        self.assertEqual([getattr(ie2_match, n) for n in names], own)


class ManualTest(unittest.TestCase):
    def run_bot(self, manual):
        with tempfile.TemporaryDirectory() as d:
            screen(duel).save(f"{d}/cur.bmp")
            if manual is not None: Path(f"{d}/manual").write_text(manual)
            bot = ie2_match.Bot(io.StringIO()); bot.stop = None
            out = bot(FakeIO(d), 1000)
            return bot, out

    def test_stops_on_the_duel(self):
        bot, out = self.run_bot("")
        self.assertEqual((bot.stop, out), ("duel", ("-", -1, -1)))
        self.assertEqual(bot.plan, [])  # nothing touched: the choice is the driver's

    def test_only_the_screens_named(self):
        bot, _ = self.run_bot("shot defense")
        self.assertIsNone(bot.stop)
        self.assertTrue(bot.plan)  # it answered the duel itself

    def test_without_the_file(self):
        bot, _ = self.run_bot(None)
        self.assertIsNone(bot.stop)


class ShotChoiceTest(unittest.TestCase):
    """The friendly matches' shot choice: Tir, or with WORKDIR/tech the first technique that can be used."""
    def play(self, tech, *pages):
        with tempfile.TemporaryDirectory() as d:
            if tech: Path(f"{d}/tech").write_text("")
            screen(shot_choice).save(f"{d}/cur.bmp")
            bot = ie2_match.Bot(io.StringIO()); bot.stop = None
            touches, last, pages = [], None, list(pages)  # the separate touches (a touch lasts a few frames)
            for f in range(1000, 1300):
                if bot.plan and bot.plan[0] and bot.plan[0][0] == 'p' and pages:  # the list (its next page) is on the screen
                    screen(technique_list(*pages.pop(0), more=bool(pages))).save(f"{d}/cur.bmp")
                _, x, y = bot(FakeIO(d), f)
                if x >= 0 and last != (x, y): touches.append((x, y))
                last = (x, y)
                if not bot.plan and touches: break
            return touches

    def test_tir_without_the_file(self):
        self.assertEqual(self.play(False), [(55, 170)])

    def test_ok_under_the_power_gauge(self):
        with tempfile.TemporaryDirectory() as d:
            screen(power_gauge).save(f"{d}/cur.bmp")
            bot = ie2_match.Bot(io.StringIO()); bot.stop = None
            bot(FakeIO(d), 1000)
            self.assertEqual(bot.plan[0], ('s', 224, 176))

    def test_first_usable_technique(self):
        blue, grey = ie2_match.LIST_ON, (74, 74, 74)
        self.assertEqual(self.play(True, (blue, grey)), [(128, 170), (40, 170)])
        self.assertEqual(self.play(True, (grey, blue)), [(128, 170), (200, 170)])
        self.assertEqual(self.play(True, (grey, grey)), [(128, 170), (128, 170)])  # none: back to the choice
        self.assertEqual(self.play(True, (grey, grey), (blue, grey)), [(128, 170), (128, 170), (40, 170)])  # page 2
        self.assertEqual(self.play(True, (grey, grey), (grey, grey)), [(128, 170), (128, 170), (128, 170)])


class BlockIO(FakeIO):
    """Zeros, but for some blocks of memory (address: bytes)."""
    def __init__(self, d, blocks): super().__init__(d); self.blocks = blocks

    def read(self, addr, n):
        for a, b in self.blocks.items():
            if a <= addr and addr + n <= a + len(b): return b[addr - a:addr - a + n]
        return bytes(n)


class StylusTest(unittest.TestCase):
    """IE2's "Sortez votre stylet !" (ov071) read from memory: an object after the scene manager whose first words
    are its class and the manager; the class's first method lies in ov071's code while that overlay is loaded."""
    def blocks(self, first_method):
        mgr, cls, lo, hi = ie2_match.STYLUS
        heap = bytearray(ie2_match.SCENE_SCAN)
        struct.pack_into('<2I', heap, 0x3EE0, cls, mgr)
        return {mgr: bytes(heap), cls: struct.pack('<I', first_method)}

    def touches(self, first_method):
        with tempfile.TemporaryDirectory() as d:
            bot = ie2_match.Bot(io.StringIO())
            bot(BlockIO(d, self.blocks(first_method)), 1000)
            return [p for p in bot.plan if p]

    def test_touch_in_the_middle(self):
        self.assertEqual(self.touches(0x0216C1C4)[0], ('s', 128, 96))

    def test_another_overlay_loaded(self):
        self.assertEqual(self.touches(0x02160000), [])


if __name__ == "__main__":
    unittest.main()
