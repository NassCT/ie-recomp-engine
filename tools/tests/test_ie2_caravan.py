"""The end of chapter 1 and the start of chapter 2: from a full team to Nara (roadmap 1.7.b, 1.9.b).

The city map, Axel and his sister at the hospital, Raimon, the new coach's scene and the caravan's departure; Mr Veteran:
"On peut y aller?"; the map of Japan, Nara; the street to Nara - Ouest and the agents at the park's stairs:
"Trouvez comment acceder au parc Deerfield!"
Played by tools/bot/story.py, which looks at the game (ie2_story.py): a random match on the way is fled whenever it comes.
Integration test, skipped without build/cmake-rel-ie2fr/game/ie2, its ie2firestorm.pak or Pillow, and on
Windows. The four tests umbrella, station, team and caravan together take about forty minutes; each one alone plays all that comes before it.
"""
import unittest

from . import ie2_story


@ie2_story.needs_game
class Ie2CaravanTest(ie2_story.StageTest):
    STAGE = "nara"

    def test_nara(self):
        self.assertEqual((self.end["map"], self.end["story"]), ("mr09b04", 20300))

    def test_the_departure_videos(self):
        self.assertGreater(self.end["videos"], self.play.ends["team"]["videos"])


if __name__ == "__main__":
    unittest.main()
