"""The addresses of the match between two players (runtime/src/versus.cpp) on the other cartridges, and IE2's of the online
world, save and start (ie2_online_hooks.cpp, ie1_online_hooks.cpp, online_start_state.cpp).

They hold the French addresses and take one constant off them for each cartridge. tools/port_addresses.py finds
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


# IE2's outside of versus.cpp: field or constant -> its French address, read in the sources.
IE2_ONLINE = {"runtime/src/ie2_online_hooks.cpp": r"constexpr uint32_t (kBeef\w+) = (0x02[0-9A-Fa-f]{6})u",
              "runtime/src/ie1_online_hooks.cpp": r"constexpr uint32_t (kIe2\w+Addr) = (0x02[0-9A-Fa-f]{6})u",
              "runtime/include/ntr/ie1_online_hooks.h": r"constexpr uint32_t (kIe2\w+Fn) = (0x02[0-9A-Fa-f]{6})u"}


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
                    self.assertEqual(list(votes), [address - shift if moves else address])
            self.assertEqual(lost, FIELDS[source], game)

    def test_ie1(self):
        engine = (ROOT / "runtime/src/ie1_online_hooks.cpp").read_text(encoding="utf-8")
        used = {m[1]: int(m[2], 16) for m in re.finditer(r"kYee(\w)BssShift = -(0x[0-9A-Fa-f]+)", engine)}
        self.assertEqual(used, {"p": 0x560, "s": 0x120, "i": 0x200})
        self.check("ie1", "ie1_lobby_addresses")

    def test_ie2(self):
        engine = (ROOT / "runtime/src/ie2_online_hooks.cpp").read_text(encoding="utf-8")
        used = {m[1].lower(): int(m[2], 16) for m in re.finditer(r"case Cartridge::Ie2(\w\w)Blizzard: return (0x[0-9A-Fa-f]+);", engine)}
        self.assertEqual({f"ie2{language}": shift for language, shift in used.items()}, SHIFTS["ie2fr"])
        self.check("ie2fr", "lobby_addresses")

    def test_ie2_online(self):
        found = {}
        for path, pattern in IE2_ONLINE.items():
            for m in re.finditer(pattern, (ROOT / path).read_text(encoding="utf-8")):
                found[m[1]] = (int(m[2], 16), int(m[2], 16) >= 0x020A0604)
        self.assertGreaterEqual(len(found), 10)
        start = (ROOT / "runtime/src/online_start_state.cpp").read_text(encoding="utf-8")
        start = start[start.index("a.ie2 = true;"):start.index("return a;")]
        rows = re.findall(r"a\.(\w+) = (0x0[12][0-9A-Fa-f]{6})( - shift)?;", start)
        self.assertGreater(len(rows), 25)
        found.update({name: (int(address, 16), bool(moves)) for name, address, moves in rows})
        for game, shift in SHIFTS["ie2fr"].items():
            porter = port_addresses.Porter("ie2fr", game)
            for name, (address, moves) in found.items():
                with self.subTest(game=game, name=name):
                    if name == "kBeefPlaceMapStrAddr":  # a field of the place (field_place_addr + 0x958)
                        self.assertEqual(address, found["field_place_addr"][0] + 0x958)
                        continue
                    self.assertEqual(list(porter.votes(address)), [address - shift if moves else address])
            self.assertEqual(list(porter.votes(0x020A0854)), [0x020A0858 if game == "ie2en" else 0x020A0854])  # text_fn


if __name__ == "__main__":
    unittest.main()
