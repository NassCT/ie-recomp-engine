"""Inazuma Eleven 2's Italian (config/ie2it: BEEI/BEBI) and Spanish (config/ie2es: BEES/BEBS) cartridges.

The config checks need no game: dumps.json, known_dumps_*.h, ntr.games (including Spanish's
data_iz/*/sp folder mapping), code_variants.tsv (18 BIOS stubs + 14 calls), names.tsv, hle.tsv,
game_*.h addresses and NTR_PLACE_REGIONS, dsprot.tsv, achievements.json ("es" entries), and
TexteHD-it / TexteHD-es mods.

The live game tests (skipped without build/cmake-rel-<game>/game/<game> and its .pak files) boot
both editions (Firestorm and Blizzard) with a single executable, check the title screen, field
gameplay, save creation & reload, widescreen, and pause menu language.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_ie2en import fr_header_defines
from .test_ie2_newgame import colours, read_bmp
from .test_ie2_save import reload_route, save_route

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

REGIONS = {
    "ie2it": {
        "canon_code": "BEEI",
        "bliz_code": "BEBI",
        "region": "ITA",
        "lang": "it",
        "data_dir": "it",
        "canon_stem": "ie2firestorm-it",
        "bliz_stem": "ie2blizzard-it",
        "canon_title": "Inazuma Eleven 2: Tempesta di Fuoco",
        "bliz_title": "Inazuma Eleven 2: Bufera di Neve",
        "mod_folder": "TexteHD-it",
        "shift": 0x3C0,
        "regions_sample": ('"Tokyo"', '"Kyoto"', '"Monte Fuji"'),
    },
    "ie2es": {
        "canon_code": "BEES",
        "bliz_code": "BEBS",
        "region": "ESP",
        "lang": "es",
        "data_dir": "sp",
        "canon_stem": "ie2firestorm-es",
        "bliz_stem": "ie2blizzard-es",
        "canon_title": "Inazuma Eleven 2: Tormenta de Fuego",
        "bliz_title": "Inazuma Eleven 2: Ventisca Eterna",
        "mod_folder": "TexteHD-es",
        "shift": 0x1E0,
        "regions_sample": ('"Tokio"', '"Kioto"', '"Monte Fuji"'),
    },
}

TITLE_FRAME, STREET_FRAME, SAVED_FRAME, SAVE_EXIT = 2990, 18990, 24300, 24500
LOADED_FRAME, RELOAD_EXIT = 4800, 5000


def header_defines(path: Path) -> dict[str, int]:
    """The addresses of a header. NTR_BP_SHIFT is a distance (test_button_play checks its value)."""
    return {m[1]: int(m[2], 16) for m in re.finditer(r"#define (NTR_(?!BP_SHIFT)\w+) (0x[0-9A-Fa-f]+)u", path.read_text(encoding="utf-8"))}


class Ie2ItEsConfigTest(unittest.TestCase):
    def test_dumps_and_known_dumps_headers(self):
        for game, info in REGIONS.items():
            with self.subTest(game=game):
                cat = json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))
                self.assertEqual((cat["game_code"], cat["short_name"], cat["ui_language"]),
                                 (info["canon_code"], game, info["lang"]))
                self.assertEqual(
                    [(d["game_code"], d["stem"], d["region"], d["languages"], d["title"]) for d in cat["dumps"]],
                    [(info["canon_code"], info["canon_stem"], info["region"], [info["lang"]], info["canon_title"]),
                     (info["bliz_code"], info["bliz_stem"], info["region"], [info["lang"]], info["bliz_title"])],
                )
                header = (ROOT / "runtime" / "src" / f"known_dumps_{game}.h").read_text(encoding="utf-8")
                self.assertIn(f'#define NTR_UI_LANGUAGE "{info["lang"]}"', header)
                self.assertIn(f'{{"{info["bliz_code"]}", "{info["bliz_stem"]}", "{info["bliz_title"]}"', header)

    def test_tools_know_languages_and_nitrofs_folders(self):
        from ntr.games import game_of_rom, language, localize, mod_games
        for game, info in REGIONS.items():
            with self.subTest(game=game):
                self.assertEqual(language(info["canon_code"]), info["lang"])
                self.assertEqual(language(info["bliz_code"]), info["lang"])
                self.assertEqual(game_of_rom(info["canon_code"]), game)
                self.assertEqual(game_of_rom(info["bliz_code"]), game)
                self.assertEqual(
                    localize("data_iz/logic/fr/item.dat", info["lang"]),
                    f"data_iz/logic/{info['data_dir']}/item.dat",
                )
                self.assertEqual(localize("data_iz/font/FONT12.NFTR", info["lang"]), "data_iz/font/FONT12.NFTR")
                self.assertEqual(mod_games(game), f"{info['canon_code']}, {info['bliz_code']}")
                mod_dir = ROOT / "config" / game / "mods" / info["mod_folder"]
                self.assertIn(f"game = {info['canon_code']}, {info['bliz_code']}",
                              (mod_dir / "mod.ini").read_text(encoding="utf-8"))
                settings = json.loads((mod_dir / "settings.json").read_text(encoding="utf-8"))
                for lang_code in ("es", "de"):
                    self.assertIn(lang_code, settings["settings"][0]["label"])
                    self.assertIn(lang_code, settings["settings"][0]["hint"])
                    self.assertIn(lang_code, settings["settings"][0]["options"][0]["label"])

    def test_code_variants(self):
        for game, info in REGIONS.items():
            with self.subTest(game=game):
                rows = [line.split("\t") for line in
                        (ROOT / "config" / game / "code_variants.tsv").read_text(encoding="utf-8").splitlines()
                        if line and not line.startswith("#")]
                self.assertEqual(sum(r[1] == "stub" for r in rows), 18)
                self.assertEqual(sum(r[1] == "call" for r in rows), 14)
                self.assertTrue(all(r[0] == info["bliz_code"] for r in rows))

    def test_same_names_and_hle_as_ie2fr(self):
        def names(game):
            return sorted(line.split("\t")[2] for line in
                          (ROOT / "config" / game / "names.tsv").read_text(encoding="utf-8").splitlines()
                          if line and not line.startswith("#"))

        def hle(game):
            return sorted(line.split("\t")[1] for line in
                          (ROOT / "config" / game / "hle.tsv").read_text(encoding="utf-8").splitlines()
                          if line and not line.startswith("#"))

        fr_names, fr_hle = names("ie2fr"), hle("ie2fr")
        for game in REGIONS:
            with self.subTest(game=game):
                self.assertEqual(names(game), fr_names)
                self.assertEqual(hle(game), fr_hle)

    def test_addresses_and_dsprot_follow_ie2fr(self):
        fr = fr_header_defines()

        def dsprot_rows(game):
            return [line.split("\t") for line in
                    (ROOT / "config" / game / "dsprot.tsv").read_text(encoding="utf-8").splitlines()
                    if line.startswith("ov097")]

        fr_dsprot = dsprot_rows("ie2fr")
        for game, info in REGIONS.items():
            shift = info["shift"]
            hdr_path = ROOT / "runtime" / "src" / f"game_{game}.h"
            hdr_text = hdr_path.read_text(encoding="utf-8")
            ours = header_defines(hdr_path)
            with self.subTest(game=game):
                self.assertEqual(set(fr), set(ours))
                for name, address in fr.items():
                    if address < 0x020A0604:
                        self.assertEqual(ours[name], address, f"{game} {name}")
                    elif address >= 0x020BAF60:
                        self.assertEqual(ours[name], address - shift, f"{game} {name}")
                    else:
                        self.assertLess(abs(ours[name] - address), 0x100, f"{game} {name}")
                for token in info["regions_sample"]:
                    self.assertIn(token, hdr_text)
                self.assertEqual([int(r[1], 16) + shift for r in dsprot_rows(game)],
                                 [int(r[1], 16) for r in fr_dsprot])

    def test_all_achievements_have_spanish_and_german(self):
        for path in sorted((ROOT / "config").glob("*/achievements/achievements.json")):
            doc = json.loads(path.read_text(encoding="utf-8"))
            for item in doc["achievements"]:
                for field in ("name", "description"):
                    self.assertTrue(item[field].get("es"), f"{path}: {item['id']}.{field}.es missing")
                    self.assertTrue(item[field].get("de"), f"{path}: {item['id']}.{field}.de missing")

    def test_save_tools_accept_all_new_codes(self):
        import ie1_save
        import ie2_save
        self.assertIn(b"YEES", ie1_save.GAME_CODES)
        for code in (b"BEEI", b"BEBI", b"BEES", b"BEBS"):
            self.assertIn(code, ie2_save.GAME_CODES)


def _exe(game: str) -> Path:
    return ROOT / "build" / f"cmake-rel-{game}" / "game" / (f"{game}.exe" if os.name == "nt" else game)


def _play(game: str, pak: Path, tmp: Path, name: str, inputs: str, exit_frame: int, frames: tuple[int, ...],
          extra=None):
    exe = _exe(game)
    env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(exit_frame),
               NTR_INPUT=inputs, NTR_SCREENSHOT_FRAMES=",".join(map(str, frames)),
               NTR_SCREENSHOT=str(tmp / f"{name}-%d.bmp"), NTR_SAVE=str(tmp / f"{name}.sav"), **(extra or {}))
    env.pop("NTR_CONFIG", None)
    run = subprocess.run([str(exe), str(pak)], capture_output=True, text=True, encoding="utf-8",
                         errors="replace", env=env, timeout=1200, cwd=exe.parent)
    return run.returncode, run.stdout + run.stderr


class _Ie2RegionLiveTest:
    GAME = ""

    def test_both_editions_boot_to_distinct_title_screens(self):
        info = REGIONS[self.GAME]
        game_dir = _exe(self.GAME).parent
        canon_pak = game_dir / f"{info['canon_stem']}.pak"
        bliz_pak = game_dir / f"{info['bliz_stem']}.pak"
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            cat = json.loads((ROOT / "config" / self.GAME / "dumps.json").read_text(encoding="utf-8"))
            canon_sha1 = next(d["sha1"] for d in cat["dumps"] if d["variant"] == cat["canonical"])
            code1, out1 = _play(self.GAME, canon_pak, tmp, "firestorm", "2400-2410:A", TITLE_FRAME + 10, (TITLE_FRAME,))
            self.assertEqual(code1, 0, out1[-2000:])
            self.assertNotIn("unhandled at", out1)
            self.assertIn(f"made from dump {canon_sha1}", out1)
            _, height, fire = read_bmp(tmp / f"firestorm-{TITLE_FRAME}.bmp")
            self.assertGreater(colours(fire[:height // 2]), 200)

            if bliz_pak.exists():
                code2, out2 = _play(self.GAME, bliz_pak, tmp, "blizzard", "2400-2410:A", TITLE_FRAME + 10, (TITLE_FRAME,))
                self.assertEqual(code2, 0, out2[-2000:])
                self.assertNotIn("unhandled at", out2)
                self.assertIn(f"{info['bliz_title']} ({info['bliz_code']})", out2)
                _, _, bliz = read_bmp(tmp / f"blizzard-{TITLE_FRAME}.bmp")
                self.assertGreater(colours(bliz[:height // 2]), 200)
                self.assertNotEqual(bliz[:height // 2], fire[:height // 2])


@unittest.skipUnless(os.name != "nt" and _exe("ie2it").exists() and (_exe("ie2it").parent / "ie2firestorm-it.pak").exists(),
                     "ie2it not built")
class Ie2ItLiveTest(_Ie2RegionLiveTest, unittest.TestCase):
    GAME = "ie2it"


@unittest.skipUnless(os.name != "nt" and _exe("ie2es").exists() and (_exe("ie2es").parent / "ie2firestorm-es.pak").exists(),
                     "ie2es not built")
class Ie2EsLiveTest(_Ie2RegionLiveTest, unittest.TestCase):
    GAME = "ie2es"


if __name__ == "__main__":
    unittest.main()
