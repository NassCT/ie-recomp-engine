"""The games and their versions, from config/<game>/dumps.json, for the tools.

A game may come in several versions with the same code and their own data (IE2: Tempête de Feu,
BEEF, and Tempête de Glace, BEBF; see tools/gen_known_dumps.py). The files the tools change
(texts, fonts, the players' tables, textures) are the same in both, so the mods they write are
for every version of the game: mod.ini says "game = BEEF, BEBF".
"""

from __future__ import annotations

import json
import re
from functools import cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_GAME = "ie2fr"


@cache
def catalog(game: str = DEFAULT_GAME) -> dict:
    return json.loads((ROOT / "config" / game / "dumps.json").read_text(encoding="utf-8"))


def game_codes(game: str = DEFAULT_GAME) -> list[str]:
    """Every version's game code, the canonical one first."""
    cat = catalog(game)
    codes = [cat["game_code"]]
    for dump in cat["dumps"]:
        code = dump.get("game_code", cat["game_code"])
        if code not in codes:
            codes.append(code)
    return codes


def mod_games(game: str = DEFAULT_GAME) -> str:
    """The "game" line of a mod.ini for every version: "BEEF, BEBF"."""
    return ", ".join(game_codes(game))


def game_of_code(code: str) -> str | None:
    """The config folder (ie2fr) of the game that has a version with this game code; None if none."""
    for path in sorted((ROOT / "config").glob("*/dumps.json")):
        if code in game_codes(path.parent.name):
            return path.parent.name
    return None


def game_of_rom(code: str) -> str:
    """The config folder of a cartridge's game code (ie2en for BEEP), DEFAULT_GAME when unknown."""
    return game_of_code(code) or DEFAULT_GAME


def language(code: str) -> str:
    """The language of the text on the cartridge with this game code: the first of its dump's
    "languages" in dumps.json ("fr" for BEEF, "en" for BEEP); "fr" when the code is unknown.
    IE2 keeps its text in folders named after it (data_iz/logic/fr, data_iz/logic/en)."""
    game = game_of_code(code)
    if game is None:
        return "fr"
    for dump in catalog(game)["dumps"]:
        if dump.get("game_code", catalog(game)["game_code"]) == code and dump.get("languages"):
            return dump["languages"][0]
    return "fr"


_LANGUAGE_FOLDER = re.compile(r"(?<=/)fr(?=/|$)")
# NitroFS folder name when it differs from the ISO 639-1 code (Spanish cartridges use data_iz/*/sp).
_DATA_FOLDERS = {"es": "sp"}


def localize(rel: str, lang: str) -> str:
    """A path of the French cartridges' text ("data_iz/logic/fr/item.dat") in the folder of another
    language ("data_iz/logic/en/item.dat", "data_iz/logic/sp/item.dat" for es); paths without a
    "fr" folder are returned as they are."""
    folder = _DATA_FOLDERS.get(lang, lang)
    return rel if folder == "fr" else _LANGUAGE_FOLDER.sub(folder, rel)
