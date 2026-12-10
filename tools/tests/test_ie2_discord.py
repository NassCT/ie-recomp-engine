"""The Discord presence follows what the player does (runtime/src/discord.cpp): the title
screen, then the story after a new game, and the place (Mark's room). A fake Discord listens on the socket discord-ipc-0
of a temporary XDG_RUNTIME_DIR and keeps each SET_ACTIVITY; NTR_DISCORD_TEST turns the
presence on in this scripted run. What it shows comes from the overlay loaded in the main area
(NTR_PRESENCE_SCREENS in runtime/src/game_ie2fr.h); the match ("En match") is on the route of
test_ie2_match1.py, checked by hand on 2026-12-06.
Integration test: Unix only (a socket), skipped without build/cmake-rel-ie2fr/game/ie2 and its
ie2firestorm.pak. About a minute.
"""
import json
import os
import socket
import struct
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

from .test_ie2_newgame import EXE, GAME, route

EXIT_FRAME = 9000  # the new game's first story scene is reached at about 3 750


class FakeDiscord(threading.Thread):
    def __init__(self, path: Path):
        super().__init__(daemon=True)
        self.server = socket.socket(socket.AF_UNIX)
        self.server.bind(str(path))
        self.server.listen(1)
        self.hello = None
        self.activities = []

    def read(self, conn):
        head = b""
        while len(head) < 8:
            part = conn.recv(8 - len(head))
            if not part:
                return None, None
            head += part
        op, n = struct.unpack("<II", head)
        body = b""
        while len(body) < n:
            body += conn.recv(n - len(body))
        return op, json.loads(body)

    def write(self, conn, body):
        data = json.dumps(body).encode()
        conn.sendall(struct.pack("<II", 1, len(data)) + data)

    def run(self):
        conn, _ = self.server.accept()
        _, self.hello = self.read(conn)
        self.write(conn, {"cmd": "DISPATCH", "evt": "READY", "data": {"user": {"username": "test"}}})
        while True:
            op, body = self.read(conn)
            if op is None:
                return
            if body.get("cmd") == "SET_ACTIVITY":
                self.activities.append(body["args"]["activity"])
                self.write(conn, {"cmd": "SET_ACTIVITY", "nonce": body.get("nonce"), "data": {}})


@unittest.skipUnless(os.name != "nt" and EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class Ie2DiscordTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.discord = FakeDiscord(tmp / "discord-ipc-0")
        cls.discord.start()
        # The presence speaks the interface's language, English by default: French here.
        (tmp / "test.ini").write_text("[ui]\nlanguage = fr\n", encoding="utf-8")
        env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_EXIT_FRAME=str(EXIT_FRAME),
                   NTR_INPUT=route(), NTR_SAVE=str(tmp / "test.sav"), NTR_DISCORD_TEST="1",
                   XDG_RUNTIME_DIR=str(tmp), NTR_CONFIG=str(tmp / "test.ini"))
        run = subprocess.run([str(EXE)], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", env=env, timeout=900, cwd=GAME)
        cls.code, cls.out = run.returncode, run.stdout + run.stderr
        cls.discord.join(timeout=10)

    @classmethod
    def tearDownClass(cls):
        cls.discord.server.close()
        cls.tmp.cleanup()

    def test_our_application(self):
        self.assertEqual(self.code, 0, self.out[-2000:])
        self.assertEqual(self.discord.hello["client_id"], "1579259552942260304")

    def test_title_screen_then_story(self):
        states = [a.get("state") for a in self.discord.activities]
        self.assertIn("Écran titre", states, states)
        self.assertIn("En mode histoire", states, states)
        self.assertLess(states.index("Écran titre"), states.index("En mode histoire"))

    def test_cutscene(self):
        # The intro video (overlay 95 at 0x02178740) plays before the title screen.
        states = [a.get("state") for a in self.discord.activities]
        self.assertIn("Regarde une cinématique", states, states)
        self.assertLess(states.index("Regarde une cinématique"), states.index("Écran titre"))

    def test_the_place(self):
        # The new game starts in Mark's room (map mr07i02), named on the top screen.
        details = [a.get("details", "") for a in self.discord.activities]
        self.assertTrue(any(d.endswith(" · Tokyo · Chambre de Mark") for d in details), details)

    def test_logo_badge_and_invite(self):
        last = self.discord.activities[-1]
        self.assertTrue(last["assets"]["large_image"].endswith("/logo.png"))
        self.assertTrue(last["assets"]["small_image"].endswith("/ie2firestorm.png"))
        self.assertEqual(last["party"]["size"], [1, 4])
        # "Invite to play": a join secret, and so no custom buttons (Discord refuses both).
        self.assertTrue(last["secrets"]["join"].startswith("ier-"))
        self.assertEqual(last["party"]["id"], last["secrets"]["join"] + "-party")
        self.assertNotIn("buttons", last)


if __name__ == "__main__":
    unittest.main()
