"""Every address the native screens take from the French cartridges, found again in the other languages' code: what
runtime/src/game_address.h computes is where tools/port_addresses.py finds it (the committed dsd configs only)."""

import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "runtime" / "src"
sys.path.insert(0, str(ROOT / "tools"))

import port_addresses  # noqa: E402

FILES = ("native_game.h", "native_game.cpp", "native_match.cpp", "native_team.cpp", "native_items.cpp", "native_equipment.cpp",
         "native_formation.cpp", "native_prematch.cpp", "native_stats.cpp", "native_order.cpp", "native_gains.cpp", "native_techniques.cpp", "native_shop.cpp", "native_train.cpp", "native_pass.cpp", "native_scout.cpp", "native_search.cpp", "native_index.cpp", "native_blog.cpp", "native_records.cpp", "native_tally.cpp", "native_help.cpp", "native_name.cpp", "native_title.cpp", "native_travel.cpp", "native_gallery.cpp", "native_extras.cpp", "native_osaka.cpp", "native_binder.cpp", "native_bracket.cpp", "native_save.cpp", "native_relations.cpp", "native_emblem.cpp", "native_shirts.cpp", "native_friendly.cpp", "native_join.cpp", "game_settings.cpp",
         "field_menu.cpp", "dialogue_view.cpp", "match_chain.cpp")
GAMES = {1: ("ie1", ("ie1en", "ie1es", "ie1it")), 2: ("ie2fr", ("ie2en", "ie2es", "ie2it"))}
ADDRESS = r"0x0[12][0-9A-Fa-f]{6}"
# No code of theirs names these: a place inside an object found by reading memory.
UNSEEN = {0x02197960, 0x0219B920, 0x020D48C4, 0x020D41A4, 0x020CBEC1, 0x020CB7B1, 0x020C456F}
LIMITS = {0x02000000, 0x023F0000, 0x02400000, 0x02800000,
          0x027FFE0C}  # the console's own: the game code of the card in place


def addresses() -> dict[int, set[int]]:
    found = {1: set(), 2: set()}
    for name in FILES:
        game = None
        for line in (SRC / name).read_text(encoding="utf-8").splitlines():
            code = line.split("//")[0]
            if code.startswith("#if NTR_BP_GAME == 1"):
                game = 1
            elif code.startswith("#else") and game == 1:
                game = 2
            elif code.startswith("#endif"):
                game = None
            alone = {int(a, 16) for a in re.findall(rf"moved\(({ADDRESS})u?\)", code)}
            if not game: found[2] |= alone  # the few that only IE2's screens have
            for one, two in re.findall(rf"per_game\(({ADDRESS})u?, ({ADDRESS})u?\)", code):
                found[1].add(int(one, 16))
                found[2].add(int(two, 16))
            if game:
                found[game] |= {int(a, 16) for a in re.findall(ADDRESS, code)}
    return {game: found[game] - LIMITS for game in found}


def define(game: str, name: str) -> int:
    text = (SRC / f"game_{game}.h").read_text(encoding="utf-8")
    return int(re.search(rf"#define {name} \(?(0x[0-9A-Fa-f]+|0)u?\)?", text)[1], 16)


class GameAddress(unittest.TestCase):
    def test_the_other_languages(self):
        moved_from = int(re.search(rf"kMovedFrom = ({ADDRESS})u", (SRC / "game_address.h").read_text(encoding="utf-8"))[1], 16)
        for game, (french, others) in GAMES.items():
            wanted = addresses()[game]
            self.assertGreater(len(wanted), 80)
            for other in others:
                porter = port_addresses.Porter(french, other)
                shift = define(other, "NTR_BP_SHIFT")
                for address in sorted(wanted - UNSEEN):
                    with self.subTest(game=other, address=hex(address)):
                        moved = address - shift if address >= moved_from else address
                        self.assertEqual(set(porter.votes(address)), {moved})
                words = porter.votes(define(french, "NTR_MENU_WORDS"))
                self.assertEqual(set(words), {define(other, "NTR_MENU_WORDS")}, other)

    def test_the_files(self):
        """The folder of a cartridge's texts, as the extraction knows it (Spanish: sp)."""
        for french, others in GAMES.values():
            for game in (french, *others):
                text = (SRC / f"game_{game}.h").read_text(encoding="utf-8")
                folder = re.search(r'#define NTR_LANGUAGE "(\w+)"', text)[1]
                language = game[3:] if game != "ie1" else "fr"
                self.assertEqual(folder, {"es": "sp"}.get(language, language), game)

    def test_none_forgotten(self):
        """An address written alone, without per_game, says moved(): the compiler cannot see that it is missing."""
        for name in FILES:
            for number, line in enumerate((SRC / name).read_text(encoding="utf-8").splitlines(), 1):
                code = re.sub(r"per_game\([^)]*\)|moved\([^)]*\)", "", line.split("//")[0])
                for address in re.findall(ADDRESS, code):
                    if int(address, 16) >= 0x020B8000 and int(address, 16) not in LIMITS: self.fail(f"{name}:{number}: {address}")


if __name__ == "__main__":
    unittest.main()
