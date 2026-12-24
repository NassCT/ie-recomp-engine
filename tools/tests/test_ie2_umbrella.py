"""Chapter 1 after the challenge match, up to the story match at Umbrella school (roadmap 1.7.b, 1.9.b).

The city map, "Umbrella", the closed gate ("Entrez a Umbrella via le passage secret!"), the hole in the fence, the
scene on the pitch, then the match against "Tempete des Gemeaux".
Played by tools/bot/story.py, which looks at the game (ie2_story.py): a random match on the way is fled whenever it comes.
Integration test, skipped without build/cmake-rel-ie2fr/game/ie2, its ie2firestorm.pak or Pillow, and on
Windows. The four tests umbrella, station, team and caravan together take about forty minutes; each one alone plays all that comes before it.
"""
import unittest

from . import ie2_story


@ie2_story.needs_game
class Ie2UmbrellaTest(ie2_story.StageTest):
    STAGE = "umbrella"

    def test_the_story_match_begins(self):
        self.assertEqual((self.end["map"], self.end["story"]), ("mr08b01", 11200))
        self.assertGreaterEqual(self.end["matches"], 1)


if __name__ == "__main__":
    unittest.main()
