"""Checks the shape and the identity of config/ie2fr, the IE2 game config."""

import json
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IE2 = ROOT / "config" / "ie2fr"
PLACEHOLDER = "A_REMPLIR"


def load(path: Path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def column_header(path: Path) -> str:
    """The column header is the first commented line that contains a tab, e.g. '# name\\thle_id\\treason'."""
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") and "\t" in line:
                return line.rstrip("\r\n")
    return ""


# The keys every config/<game>/dumps.json has (tools/extract.py, tools/gen_known_dumps.py), and
# the columns of the .tsv files (tools/analyze.py, tools/port_names.py, ntr-recomp).
DUMPS_KEYS = {"game_code", "maker_code", "canonical", "dumps"}
DUMP_KEYS = {"variant", "region", "languages", "name", "size", "sha1", "notes"}
TSV_HEADERS = {"hle.tsv": "# name\thle_id\treason",
               "names.tsv": "# module\taddress\tname\tevidence",
               "code_blobs.tsv": "# module\taddress\tsize\tmode\tname\tevidence"}


class Ie2ConfigTest(unittest.TestCase):
    def test_dumps_json_schema(self):
        from gen_known_dumps import IDENTITY_KEYS, VERSION_FIELDS, is_supported
        ie2 = load(IE2 / "dumps.json")
        # "title" and the identity keys are optional (tools/gen_known_dumps.py); IE2 gives them all.
        self.assertEqual(set(ie2) - {"title", *IDENTITY_KEYS}, DUMPS_KEYS)
        self.assertEqual(set(IDENTITY_KEYS) - set(ie2), set())
        self.assertEqual(ie2["canonical"], "retail")
        # Each dump may name its version (Tempête de Feu, Tempête de Glace).
        for dump in ie2["dumps"]:
            self.assertLessEqual(DUMP_KEYS, set(dump))
            self.assertLessEqual(set(dump) - DUMP_KEYS, {"supported", *VERSION_FIELDS})
        codes = {d.get("game_code", ie2["game_code"]) for d in ie2["dumps"] if is_supported(ie2, d)}
        self.assertEqual(codes, {"BEEF", "BEBF"})

    def test_every_dump_has_region_and_languages(self):
        # The launcher shows each cartridge's region and languages (tools/gen_known_dumps.py).
        from gen_known_dumps import check_dumps
        for path in sorted((ROOT / "config").glob("*/dumps.json")):
            with self.subTest(game=path.parent.name):
                check_dumps(load(path))
        for dump in load(IE2 / "dumps.json")["dumps"]:
            self.assertEqual((dump["region"], dump["languages"]), ("FRA", ["fr"]))

    def test_no_update_repository_yet(self):
        # The launcher would otherwise offer the releases of that repository as updates (2.3.f-1).
        self.assertEqual(load(IE2 / "dumps.json")["update_repo"], "")
        header = (ROOT / "runtime" / "src" / "known_dumps_ie2fr.h").read_text(encoding="utf-8")
        self.assertIn('#define NTR_UPDATE_REPO ""', header)

    def test_discord_presence_is_not_ie3s(self):
        # Never the base project's IE3 application: the profile would say "Playing IE3 ... Recomp".
        header = (ROOT / "runtime" / "src" / "known_dumps_ie2fr.h").read_text(encoding="utf-8")
        self.assertIn("#define NTR_DISCORD_APP ", header)
        self.assertNotIn("1565817315625533561", header)
        self.assertIn('#define NTR_DISCORD_APP "1579259552942260304"', header)

    def test_identity_is_ie2_firestorm_fr(self):
        # Values read with tools/rom_info.py on the owner's dump (2026-12-05).
        ie2 = load(IE2 / "dumps.json")
        self.assertNotIn(PLACEHOLDER, json.dumps(ie2))
        self.assertEqual(ie2["game_code"], "BEEF")
        self.assertEqual(ie2["maker_code"], "01")
        retail = ie2["dumps"][0]
        self.assertEqual(retail["variant"], "retail")
        self.assertEqual(retail["size"], 268435456)
        self.assertEqual(retail["sha1"], "233487cc3526194a40cc0f83e6b69b771c48eb31")

    def test_tsv_headers(self):
        for name, header in TSV_HEADERS.items():
            with self.subTest(name=name):
                self.assertEqual(column_header(IE2 / name), header)


def tsv_rows(path: Path) -> list[list[str]]:
    return [line.split("\t") for line in path.read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.startswith("#")]


def defines(path: Path) -> dict[str, str]:
    out = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0] == "#define":
            out[parts[1]] = parts[2]
    return out


class Ie2HleTest(unittest.TestCase):
    """config/ie2fr/hle.tsv: the NitroSDK and engine hooks the game cannot run without."""

    def setUp(self):
        self.hle = {row[0]: row[1] for row in tsv_rows(IE2 / "hle.tsv")}

    def test_os_card_fs_and_task_hooks(self):
        for name in ("OS_InitContext", "OS_SaveContext", "OS_LoadContext", "OS_IrqHandler", "OS_Halt",
                     "CARDi_ReadRomWithCPU", "CARDi_TryReadCardDma", "FS_StartOverlay",
                     "Task_RunAll", "Task_Yield", "Task_Exit"):
            with self.subTest(name=name):
                self.assertIn(name, self.hle)

    def test_no_hook_with_ie3_addresses(self):
        # These host functions use addresses of IE3's own code and data (runtime/src/hle.cpp).
        ie3_only = {"font_draw_string", "ruby_parse", "ruby_window_a", "ruby_window_b",
                    "name_initial", "name_list"}
        self.assertEqual(sorted(ie3_only & set(self.hle.values())), [])

    def test_mobiclip_decoder_blob(self):
        # The same 0x659C-byte decoder as IE3's ov127, in ov095; its hook interprets the blob
        # at NTR_MOBICLIP_BLOB (game_ie2fr.h).
        blobs = {row[4]: row[:4] for row in tsv_rows(IE2 / "code_blobs.tsv")}
        self.assertEqual(blobs.get("blob_ov095_0217e4d4"), ["ov095", "0x0217e4d4", "0x659c", "arm"])
        self.assertEqual(self.hle.get("blob_ov095_0217e4d4"), "mobiclip_decode")

    def test_every_hook_has_a_name_in_names_tsv_or_code_blobs(self):
        named = {row[2] for row in tsv_rows(IE2 / "names.tsv")} | {row[4] for row in tsv_rows(IE2 / "code_blobs.tsv")}
        self.assertEqual(sorted(set(self.hle) - named), [])


class GameHeaderTest(unittest.TestCase):
    """runtime/src/game_<game>.h: guest addresses of the engine's own data (runtime/src/task.cpp)."""

    def test_task_addresses(self):
        expected = {
            # Literal pool of IE2's Task_Exit (0x020a01f0): index at 0x020FC764, sp table right after.
            "ie2fr": {"NTR_TASK_CURRENT": "0x020FC764u", "NTR_TASK_SP": "0x020FC768u",
                      "NTR_MOBICLIP_BLOB": "0x0217E4D4u",
                      # Literal pool of OS_AllocFromHeap (0x02007284): OSi_HeapInfo.
                      "NTR_OS_HEAP_INFO": "0x020BB2B8u"},
        }
        for game, values in expected.items():
            with self.subTest(game=game):
                found = defines(ROOT / "runtime" / "src" / f"game_{game}.h")
                self.assertEqual({k: found.get(k) for k in values}, values)


if __name__ == "__main__":
    unittest.main()
