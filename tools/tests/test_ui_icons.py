"""The pause menu's icons: each outline turns the way Dear ImGui expects, or its edge is drawn too thick."""
import re
import unittest
from pathlib import Path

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


if __name__ == "__main__":
    unittest.main()
