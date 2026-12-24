"""The pause menu's icons: each outline turns the way Dear ImGui expects, or its edge is drawn too thick."""
import re
import unittest
from pathlib import Path

from ui_icons import ELEMENTS, shapes

HEADER = Path(__file__).resolve().parents[2] / "runtime" / "ui" / "icons_embedded.h"


class IconOutlinesTest(unittest.TestCase):
    def test_every_outline_turns_clockwise(self):
        outlines = re.findall(r"const float (k\w+)\[\] = \{([^}]*)\}", HEADER.read_text(encoding="utf-8"))
        self.assertGreater(len(outlines), 16)
        for name, numbers in outlines:
            v = [float(n.rstrip("f")) for n in numbers.split(", ")]
            points = list(zip(v[::2], v[1::2]))
            area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
            self.assertGreater(area, 0, name)

    def test_every_shape_of_an_icon_is_drawn(self):
        self.assertEqual([layer for layer, _ in shapes('<path d="M0 0H9V9z"/><ellipse fill="var(--i2)" cx="4" cy="4" rx="1" ry="2"/>')], [0, 1])
        with self.assertRaises(SystemExit):
            shapes('<polygon points="0,0 1,0 1,1"/>')
        self.assertIn('{"discord", kDiscord, 3}', HEADER.read_text(encoding="utf-8"))  # the face and its two eyes

    def test_the_elements_have_their_icons(self):
        header, page = HEADER.read_text(encoding="utf-8"), (HEADER.parent / "team_page.h").read_text(encoding="utf-8")
        self.assertEqual(list(ELEMENTS), ["wind", "wood", "fire", "earth"])  # the game's own order, from 1
        self.assertIn('{"", "wind", "wood", "fire", "earth"}', page)
        for name, body in ELEMENTS.items():
            self.assertIn('{"%s", k%s, %d}' % (name, name.capitalize(), len(shapes(body))), header)


if __name__ == "__main__":
    unittest.main()
