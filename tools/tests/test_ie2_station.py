"""Chapter 1 from the story match at Umbrella school to the station (roadmap 1.7.b, 1.9.b).

The match against "Tempete des Gemeaux" played by the bot (Axel joins the team at half time) to its scripted end, the
hospital ("Rendez-vous au terrain de foot de Raimon!"), Raimon: the Inazuma caravan, the new coach ("Trouvez d'autres
joueurs! Encore trois!"), then the station's square.
Played by tools/bot/story.py, which looks at the game (ie2_story.py): a random match on the way is fled whenever it comes.
Integration test, skipped without build/cmake-rel-ie2fr/game/ie2, its ie2firestorm.pak or Pillow, and on
Windows. The four tests umbrella, station, team and caravan together take about forty minutes; each one alone plays all that comes before it.
"""
import unittest

from . import ie2_story


@ie2_story.needs_game
class Ie2StationTest(ie2_story.StageTest):
    STAGE = "station"

    def test_the_match_is_lost_as_the_story_wants(self):
        ours, theirs = self.end["score"]
        self.assertGreater(theirs, ours)

    def test_the_videos(self):
        self.assertGreaterEqual(self.end["videos"], 3)  # the end of the match, the caravan's

    def test_the_station(self):
        self.assertEqual((self.end["map"], self.end["story"]), ("mr02b07", 11500))


if __name__ == "__main__":
    unittest.main()
