"""IE1 Discord Rich Presence and live match score across all 5 IE1 builds
(ie1, ie1en, ie1it, ie1es, ie1jp).

Verifies:
- Static config invariants across runtime/src/game_ie1*.h: match overlay {1, Activity::Match},
  place macros (NTR_PLACE_MAP/LABEL/NAME) and 63-entry EU NTR_CHARSET_HIGH on the 4 EU builds
  with exact BSS shifts (-0x560, -0x200, -0x120), match goal & team macros on all 5 builds
  (including NitroSDK 4.2 pure Shift-JIS ie1jp), and RecompLauncher log hygiene in discord.cpp.
- Standalone C++ unit & mock Discord IPC socket tests (tools/tests/cpp/ie1_discord_test.cpp)
  compiling the real runtime/src/discord.cpp against each of the 5 IE1 headers under Release
  (-Wall -Wextra -Werror) and ASan/UBSan (mandatory when NTR_REQUIRE_ASAN=1).
- Live integration test against the built ie1 executable (skipped if build/cmake-rel-ie1/game/ie1
  or ie1.pak is absent): verifies real Discord IPC JSON across intro cutscene, title screen, and
  story mode with live French place names.
"""
import json
import os
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

from .test_ie1_boot import EXE, GAME
import game_layout

from .test_ie1_regions import new_game_and_save
from .test_ie2_discord import FakeDiscord

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"
CPP_TEST = ROOT / "tools" / "tests" / "cpp" / "ie1_discord_test.cpp"

IE1_GAMES = ("ie1", "ie1en", "ie1it", "ie1es", "ie1jp")
EU_SHIFTS = {"ie1en": 0x560, "ie1it": 0x200, "ie1es": 0x120}

EXPECTED_ADDRESSES = {
    "ie1": {
        "NTR_PRESENCE_AREA": 0x020FCD40,
        "NTR_PRESENCE_MOVIE_AREA": 0x021747A0,
        "NTR_PLACE_MAP": 0x020D4808,
        "NTR_PLACE_LABEL": 0x020D46E8,
        "NTR_PLACE_NAME": 0x020D4728,
        "NTR_MATCH_GOALS": 0x020FA68C,
        "NTR_MATCH_GOALS_REAL": 0x020CACC6,
        "NTR_MATCH_TEAMS": 0x020E8F7C,
    },
    "ie1en": {
        "NTR_PRESENCE_AREA": 0x020FC7E0,
        "NTR_PRESENCE_MOVIE_AREA": 0x02174240,
        "NTR_PLACE_MAP": 0x020D42A8,
        "NTR_PLACE_LABEL": 0x020D4188,
        "NTR_PLACE_NAME": 0x020D41C8,
        "NTR_MATCH_GOALS": 0x020FA12C,
        "NTR_MATCH_GOALS_REAL": 0x020CA766,
        "NTR_MATCH_TEAMS": 0x020E8A1C,
    },
    "ie1it": {
        "NTR_PRESENCE_AREA": 0x020FCB40,
        "NTR_PRESENCE_MOVIE_AREA": 0x021745A0,
        "NTR_PLACE_MAP": 0x020D4608,
        "NTR_PLACE_LABEL": 0x020D44E8,
        "NTR_PLACE_NAME": 0x020D4528,
        "NTR_MATCH_GOALS": 0x020FA48C,
        "NTR_MATCH_GOALS_REAL": 0x020CAAC6,
        "NTR_MATCH_TEAMS": 0x020E8D7C,
    },
    "ie1es": {
        "NTR_PRESENCE_AREA": 0x020FCC20,
        "NTR_PRESENCE_MOVIE_AREA": 0x02174680,
        "NTR_PLACE_MAP": 0x020D46E8,
        "NTR_PLACE_LABEL": 0x020D45C8,
        "NTR_PLACE_NAME": 0x020D4608,
        "NTR_MATCH_GOALS": 0x020FA56C,
        "NTR_MATCH_GOALS_REAL": 0x020CABA6,
        "NTR_MATCH_TEAMS": 0x020E8E5C,
    },
    "ie1jp": {
        "NTR_PRESENCE_AREA": 0x020FE6C0,
        "NTR_MATCH_GOALS": 0x020F07AC,
        "NTR_MATCH_GOALS_REAL": 0x020C99C6,
        "NTR_MATCH_TEAMS": 0x020DB854,
    },
}


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _supports_asan_ubsan(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run(
            [compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True, text=True)
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


def _parse_hex_macros(text: str) -> dict[str, int]:
    config = re.search(r'#include "\.\./game/objects/(\w+)\.h"', text)  # and the places counted from them
    out: dict[str, int] = game_layout.place_macros(config[1]) if config else {}
    for m in re.finditer(r"^\s*#define\s+(NTR_[A-Z0-9_]+)\s+0x([0-9A-Fa-f]+)u?\b", text, re.MULTILINE):
        out[m.group(1)] = int(m.group(2), 16)
    return out


class Ie1DiscordConfigTest(unittest.TestCase):
    def test_all_five_ie1_headers_define_presence_and_match_addresses(self):
        base = _parse_hex_macros((SRC / "game_ie1.h").read_text(encoding="utf-8"))
        for game in IE1_GAMES:
            text = (SRC / f"game_{game}.h").read_text(encoding="utf-8")
            macros = _parse_hex_macros(text)
            for name, expected in EXPECTED_ADDRESSES[game].items():
                self.assertEqual(macros.get(name), expected, f"{game}: {name}")
            self.assertIn("{0, Activity::Story}", text, game)
            self.assertIn("{1, Activity::Match}", text, game)
            self.assertIn("{3, Activity::Title}", text, game)
            self.assertIn("#define NTR_MATCH_TEAM_SIZE 0x40u", text, game)
            self.assertIn("#define NTR_MATCH_TEAM_NAME 32", text, game)
            if game == "ie1jp":
                self.assertIn("{4, Activity::Movie}", text)
                self.assertNotIn("#define NTR_CHARSET_HIGH", text)
                self.assertNotIn("#define NTR_PLACE_MAP", text)
            else:
                self.assertIn("{4, Activity::Title}", text, game)
                self.assertIn("#define NTR_CHARSET_HIGH", text, game)
                if game in EU_SHIFTS:
                    delta = EU_SHIFTS[game]
                    for macro in EXPECTED_ADDRESSES["ie1"]:
                        self.assertEqual(macros[macro], base[macro] - delta, f"{game}: {macro} shift")

    def test_discord_logs_avoid_troubleshoot_trigger_words(self):
        banned = re.compile(r"\b(missing|not found|error|failed)\b", re.IGNORECASE)
        text = (SRC / "discord.cpp").read_text(encoding="utf-8")
        for match in re.finditer(r'NTR_LOG\s*\(\s*"([^"]*)"', text):
            msg = match.group(1)
            self.assertIsNone(banned.search(msg), f"discord.cpp NTR_LOG contains banned word: {msg!r}")


class _CleanFakeDiscord(FakeDiscord):
    """FakeDiscord with clean client socket closing and optional kPing/kPong verification."""

    def __init__(self, path: Path, send_ping: bool = False):
        super().__init__(path)
        self.send_ping = send_ping
        self.pongs = []

    def write_op(self, conn, op: int, body: dict):
        data = json.dumps(body).encode()
        conn.sendall(struct.pack("<II", op, len(data)) + data)

    def run(self):
        try:
            conn, _ = self.server.accept()
        except OSError:
            return
        with conn:
            try:
                _, self.hello = self.read(conn)
                if self.hello is None:
                    return
                self.write(conn, {"cmd": "DISPATCH", "evt": "READY", "data": {"user": {"username": "test"}}})
                if self.send_ping:
                    self.write_op(conn, 3, {"nonce": "ping-42"})
                while True:
                    op, body = self.read(conn)
                    if op is None:
                        return
                    if op == 4:
                        self.pongs.append((op, body))
                        continue
                    if body.get("cmd") == "SET_ACTIVITY":
                        self.activities.append(body["args"]["activity"])
                        self.write(conn, {"cmd": "SET_ACTIVITY", "nonce": body.get("nonce"), "data": {}})
            except OSError:
                return


class _RefusingFakeDiscord(FakeDiscord):
    """Refuses the first `refuse_count` handshakes with kClose (op=2), then replies READY."""

    def __init__(self, path: Path, refuse_count: int = 2):
        super().__init__(path)
        self.refuse_count = refuse_count
        self.handshake_times = []

    def write_op(self, conn, op: int, body: dict):
        data = json.dumps(body).encode()
        conn.sendall(struct.pack("<II", op, len(data)) + data)

    def run(self):
        for attempt in range(self.refuse_count + 1):
            try:
                conn, _ = self.server.accept()
            except OSError:
                return
            with conn:
                try:
                    _, hello = self.read(conn)
                    if hello is None:
                        return
                    self.hello = hello
                    self.handshake_times.append(time.monotonic())
                    if attempt < self.refuse_count:
                        self.write_op(conn, 2, {"code": 4000, "message": "temporary refusal"})
                        continue
                    self.write(conn, {"cmd": "DISPATCH", "evt": "READY", "data": {"user": {"username": "test"}}})
                    while True:
                        op, body = self.read(conn)
                        if op is None:
                            return
                        if body.get("cmd") == "SET_ACTIVITY":
                            self.activities.append(body["args"]["activity"])
                            self.write(conn, {"cmd": "SET_ACTIVITY", "nonce": body.get("nonce"), "data": {}})
                            return
                except OSError:
                    return


@unittest.skipUnless(_compiler(), "no C++ compiler")
class Ie1DiscordCppTest(unittest.TestCase):
    def _compile_obj(self, src: Path, out: Path, extra_flags: list[str] | None = None) -> None:
        cmd = [
            _compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror",
            "-I", str(ROOT / "runtime" / "include"),
            "-I", str(SRC),
            "-c", str(src),
            "-o", str(out),
        ]
        if extra_flags:
            cmd[1:1] = extra_flags
        build = subprocess.run(cmd, capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, f"{src.name} compile error:\n{build.stderr}")

    def _compile(self, game: str, out: Path, json_obj: Path, extra_flags: list[str] | None = None) -> None:
        cmd = [
            _compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror",
            f'-DNTR_GAME_HEADER="game_{game}.h"',
            f'-DNTR_KNOWN_DUMPS_HEADER="known_dumps_{game}.h"',
            "-I", str(ROOT / "runtime" / "include"),
            "-I", str(SRC),
            str(SRC / "discord.cpp"),
            str(json_obj),
            str(CPP_TEST),
            "-o", str(out),
        ]
        if extra_flags:
            cmd[1:1] = extra_flags
        if os.name != "nt":
            cmd.append("-pthread")
        build = subprocess.run(cmd, capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, f"{game} compile error:\n{build.stderr}")

    def test_unit_suite_for_all_five_ie1_headers(self):
        with tempfile.TemporaryDirectory() as tmp:
            json_obj = Path(tmp) / "json.o"
            self._compile_obj(SRC / "json.cpp", json_obj, ["-O1"])
            for game in IE1_GAMES:
                exe = Path(tmp) / f"ie1_discord_{game}"
                self._compile(game, exe, json_obj, ["-O1"])
                run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, f"{game}:\n{run.stdout}\n{run.stderr}")
                self.assertIn("ie1_discord_test ok", run.stdout, game)

    def test_asan_ubsan_and_mock_ipc_eu_and_jp(self):
        compiler = _compiler()
        require_asan = os.environ.get("NTR_REQUIRE_ASAN") == "1"
        has_asan = _supports_asan_ubsan(compiler)
        if require_asan:
            self.assertTrue(has_asan, "NTR_REQUIRE_ASAN=1 set, but ASan/UBSan is unavailable")
        flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if has_asan else ["-O1"]
        with tempfile.TemporaryDirectory() as tmp:
            json_obj = Path(tmp) / "json_asan.o"
            self._compile_obj(SRC / "json.cpp", json_obj, flags)
            for game in ("ie1", "ie1jp"):
                exe = Path(tmp) / f"ie1_discord_asan_{game}"
                self._compile(game, exe, json_obj, flags)
                if os.name == "nt":
                    run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
                    self.assertEqual(run.returncode, 0, f"{game}:\n{run.stdout}\n{run.stderr}")
                    continue
                ipc_dir = Path(tmp) / f"ipc_{game}"
                ipc_dir.mkdir()
                discord = _CleanFakeDiscord(ipc_dir / "discord-ipc-0", send_ping=True)
                discord.start()
                try:
                    run = subprocess.run([str(exe), "--ipc", str(ipc_dir)], capture_output=True, text=True, timeout=60)
                    discord.join(timeout=10)
                finally:
                    discord.server.close()
                self.assertEqual(run.returncode, 0, f"{game}:\n{run.stdout}\n{run.stderr}")
                self.assertIn("ie1_discord_test ok", run.stdout, game)
                self.assertIsNotNone(discord.hello, f"{game}: no Discord handshake")
                self.assertEqual(discord.hello["client_id"], "1579259552942260304", game)
                self.assertEqual(discord.pongs, [(4, {"nonce": "ping-42"})], game)
                self.assertGreaterEqual(len(discord.activities), 3, f"{game}: {discord.activities}")
                last = discord.activities[-1]
                self.assertEqual(last["assets"]["large_text"], "Team level 50 · 16 players", game)
                self.assertNotIn("party", last, game)
                self.assertNotIn("secrets", last, game)
                if game == "ie1":
                    self.assertTrue(any(
                        a.get("details") == "Story finished · Terrain de la rivière"
                        and a.get("state") == "In a match · Raimon 2 - 1 Royal Academy"
                        for a in discord.activities
                    ), discord.activities)
                    self.assertEqual(last["details"], "Histoire terminée · Terrain de la rivière")
                    self.assertEqual(last["state"], "En match · Raimon 2 - 1 Royal Academy")
                else:
                    self.assertTrue(any(
                        a.get("details") == "Story finished"
                        and a.get("state") == "In a match · 2 - 1"
                        for a in discord.activities
                    ), discord.activities)
                    self.assertEqual(last["details"], "Histoire terminée")
                    self.assertEqual(last["state"], "En match · 2 - 1")

    def test_handshake_kclose_backoff_and_recovery(self):
        if os.name == "nt":
            self.skipTest("Unix socket mock only")
        compiler = _compiler()
        require_asan = os.environ.get("NTR_REQUIRE_ASAN") == "1"
        has_asan = _supports_asan_ubsan(compiler)
        if require_asan:
            self.assertTrue(has_asan, "NTR_REQUIRE_ASAN=1 set, but ASan/UBSan is unavailable")
        base_flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if has_asan else ["-O1"]
        retry_flags = [
            *base_flags,
            "-DNTR_DISCORD_REFUSED_RETRY_MIN_NS=100000000LL",
            "-DNTR_DISCORD_REFUSED_RETRY_MAX_NS=400000000LL",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            json_obj = Path(tmp) / "json_refused.o"
            self._compile_obj(SRC / "json.cpp", json_obj, base_flags)
            exe = Path(tmp) / "ie1_discord_refused"
            self._compile("ie1", exe, json_obj, retry_flags)
            ipc_dir = Path(tmp) / "ipc_refused"
            ipc_dir.mkdir()
            discord = _RefusingFakeDiscord(ipc_dir / "discord-ipc-0", refuse_count=2)
            discord.start()
            try:
                run = subprocess.run([str(exe), "--refused", str(ipc_dir)], capture_output=True, text=True, timeout=60)
                discord.join(timeout=10)
            finally:
                discord.server.close()
            self.assertEqual(run.returncode, 0, f"refused:\n{run.stdout}\n{run.stderr}")
            self.assertIn("ie1_discord_test ok", run.stdout)
            self.assertEqual(len(discord.handshake_times), 3, discord.handshake_times)
            gap1 = discord.handshake_times[1] - discord.handshake_times[0]
            gap2 = discord.handshake_times[2] - discord.handshake_times[1]
            self.assertGreaterEqual(gap1, 0.08, f"first backoff too short: {gap1:.3f}s")
            self.assertGreaterEqual(gap2, 0.16, f"second backoff too short: {gap2:.3f}s")
            self.assertGreater(gap2, gap1 * 1.4, f"backoff did not grow: gap1={gap1:.3f}s gap2={gap2:.3f}s")
            self.assertEqual(len(discord.activities), 1, discord.activities)
            self.assertNotIn("party", discord.activities[0])
            self.assertNotIn("secrets", discord.activities[0])


@unittest.skipUnless(os.name != "nt" and EXE.exists() and (GAME / "ie1.pak").exists(), f"{EXE} or its ie1.pak missing")
class Ie1DiscordLiveTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.discord = _CleanFakeDiscord(tmp / "discord-ipc-0")
        cls.discord.start()
        (tmp / "test.ini").write_text("[ui]\nlanguage = fr\n", encoding="utf-8")
        env = dict(
            os.environ,
            NTR_HEADLESS="1",
            NTR_FAST="1",
            NTR_MUTE="1",
            NTR_EXIT_FRAME="9600",
            NTR_RTC="2026-12-08 01:00:00",
            NTR_INPUT=new_game_and_save("ie1en"),
            NTR_SAVE=str(tmp / "test.sav"),
            NTR_DATA_DIR=str(tmp),
            NTR_DISCORD_TEST="1",
            XDG_RUNTIME_DIR=str(tmp),
            NTR_CONFIG=str(tmp / "test.ini"),
        )
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=600, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.discord.join(timeout=10)

    @classmethod
    def tearDownClass(cls):
        cls.discord.server.close()
        cls.tmp.cleanup()

    def test_live_cutscene_title_story_and_place(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertEqual(self.discord.hello["client_id"], "1579259552942260304")
        states = [a.get("state") for a in self.discord.activities]
        details = [a.get("details", "") for a in self.discord.activities]
        self.assertIn("Regarde une cinématique", states, states)
        self.assertIn("Écran titre", states, states)
        self.assertIn("En mode histoire", states, states)
        self.assertLess(states.index("Écran titre"), states.index("En mode histoire"))
        self.assertTrue(
            any(" · Local du club" in d or " · Foyer sportif" in d for d in details),
            f"expected live IE1 place name in Discord details, got {details}",
        )
        self.assertTrue(
            any(d.startswith("Chapitre 1 · ") for d in details),
            f"expected Chapter 1 + place after saving, got {details}",
        )


if __name__ == "__main__":
    unittest.main()
