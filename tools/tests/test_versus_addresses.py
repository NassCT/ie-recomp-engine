"""The addresses of the match between two players (runtime/src/versus.cpp) on the other cartridges.

versus.cpp has the French addresses and takes one constant off them for each IE1 cartridge. tools/port_addresses.py finds
each address again through the code that uses it: this checks that it gives the same, from the committed configs only.
"""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import port_addresses  # noqa: E402

APP = {"ie1": 0x020C4B00, "ie2fr": 0x020C44C0}
SHIFTS = {"ie1": {"ie1en": 0x560, "ie1es": 0x120, "ie1it": 0x200}, "ie2fr": {"ie2en": 0x620, "ie2es": 0x1E0, "ie2it": 0x3C0}}
# Reached through a field of a larger object: no code names them alone.
FIELDS = {"ie1": {"after_match", "over", "period", "consoles", "shootout"},
          "ie2fr": {"after_match", "title_multiplayer", "over", "period", "consoles", "shootout", "saved_team_choice"}}


def table(function: str) -> dict[str, tuple[int, bool]]:
    """field -> (French address, whether the cartridge's constant is taken off it)"""
    source = (ROOT / "runtime/src/versus.cpp").read_text(encoding="utf-8")
    body = source[source.index(f"LobbyAddresses {function}("):]
    body = body[:body.index("\n}")]
    return {m[1]: (int(m[2], 16), "- shift" in m[3]) for m in re.finditer(r"a\.(\w+) = (0x02[0-9A-Fa-f]{6})([^;]*);", body)}


class VersusAddressesTest(unittest.TestCase):
    def check(self, source: str, function: str):
        french = table(function)
        self.assertGreater(len(french), 25)
        for game, shift in SHIFTS[source].items():
            porter = port_addresses.Porter(source, game)
            self.assertEqual(list(porter.votes(APP[source])), [APP[source] - shift])
            lost = set()
            for field, (address, moves) in french.items():
                with self.subTest(game=game, field=field):
                    votes = porter.votes(address)
                    if not votes:
                        lost.add(field)
                        continue
                    if source == "ie1":
                        self.assertEqual(list(votes), [address - shift if moves else address])
                    else:  # the online game has no other IE2 cartridge yet: only that one constant would do
                        self.assertEqual(list(votes), [address - shift if address >= 0x020BAF60 else address])
            self.assertEqual(lost, FIELDS[source], game)

    def test_ie1(self):
        engine = (ROOT / "runtime/src/ie1_online_hooks.cpp").read_text(encoding="utf-8")
        used = {m[1]: int(m[2], 16) for m in re.finditer(r"kYee(\w)BssShift = -(0x[0-9A-Fa-f]+)", engine)}
        self.assertEqual(used, {"p": 0x560, "s": 0x120, "i": 0x200})
        self.check("ie1", "ie1_lobby_addresses")

    def test_ie2(self):
        self.check("ie2fr", "lobby_addresses")


if __name__ == "__main__":
    unittest.main()
