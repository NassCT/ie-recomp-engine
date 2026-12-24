"""Chapter 1 from the station to a full team (roadmap 1.7.b, 1.9.b).

Erik and Bobby join at the station, then Edmonds at Umbrella's ruined grounds; Mark's house:
"L'equipe est au complet! Retournez a Raimon!"
Played by tools/bot/story.py, which looks at the game (ie2_story.py): a random match on the way is fled whenever it comes.
Integration test, skipped without build/cmake-rel-ie2fr/game/ie2, its ie2firestorm.pak or Pillow, and on
Windows. The four tests umbrella, station, team and caravan together take about forty minutes; each one alone plays all that comes before it.
"""
import unittest

from . import ie2_story


@ie2_story.needs_game
class Ie2TeamTest(ie2_story.StageTest):
    STAGE = "team"

    def test_erik_bobby_and_edmonds_join(self):
        self.assertGreaterEqual(self.end["members"] - self.play.ends["station"]["members"], 3)

    def test_the_team_is_full(self):
        self.assertEqual(self.end["story"], 11900)


if __name__ == "__main__":
    unittest.main()
