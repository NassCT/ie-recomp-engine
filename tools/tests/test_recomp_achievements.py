"""Recomp Achievements integration (runtime/src/recomp_achievements.cpp, tools/recomp_achievements.py).

Verifies:
- The generated Recomp Achievements event lists (docs/recomp-achievements/*.json) match
  config/*/achievements/achievements.json and RecompLauncher's SPEC v1 schema.
- Runtime info logs in recomp_achievements.cpp and achievements_game.cpp never contain words
  that RecompLauncher's Troubleshoot page misreads as failures.
- The standalone C++ client passes unit tests (compact JSON, idle no-op, RL_ACH_TEST Test Mode)
  and end-to-end wire protocol tests against a fake RecompLauncher (Unix domain socket, Android
  loopback TCP with key handshake, connection drop + reconnect + slow-reader non-blocking queue).
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import recomp_achievements as ra_lists


def _compiler():
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


class EventListsTest(unittest.TestCase):
    def test_generated_lists_up_to_date_and_valid(self):
        self.assertEqual(ra_lists.main(["--check"]), 0)

    def test_blizzard_overrides_win_title(self):
        fire = json.loads((ROOT / "docs" / "recomp-achievements" / "ie2firestorm.json").read_text(encoding="utf-8"))
        ice = json.loads((ROOT / "docs" / "recomp-achievements" / "ie2blizzard.json").read_text(encoding="utf-8"))
        fire_win = next(a for a in fire["achievements"] if a["event"] == "story_finished")
        ice_win = next(a for a in ice["achievements"] if a["event"] == "story_finished")
        self.assertEqual(fire_win["title"], "Firestorm")
        self.assertEqual(ice_win["title"], "Blizzard")
        self.assertEqual(fire_win["type"], "win")
        self.assertEqual(ice_win["type"], "win")

    def test_ie1_has_beaten_win_achievement(self):
        ie1 = json.loads((ROOT / "docs" / "recomp-achievements" / "ie1.json").read_text(encoding="utf-8"))
        self.assertEqual(len(ie1["achievements"]), 22)
        wins = [a for a in ie1["achievements"] if a.get("type") == "win"]
        self.assertEqual([w["event"] for w in wins], ["chapter_10"])


class LogHygieneTest(unittest.TestCase):
    """Normal runtime NTR_LOG lines must not contain words RecompLauncher flags as errors."""

    def test_no_troubleshoot_trigger_words_in_normal_logs(self):
        banned = re.compile(r"\b(missing|not found|error|failed)\b", re.IGNORECASE)
        for rel in ("runtime/src/recomp_achievements.cpp", "runtime/src/achievements_game.cpp"):
            text = (ROOT / rel).read_text(encoding="utf-8")
            for match in re.finditer(r'NTR_LOG\s*\(\s*"([^"]*)"', text):
                msg = match.group(1)
                self.assertIsNone(banned.search(msg), f"{rel}: NTR_LOG contains banned word: {msg!r}")


@unittest.skipUnless(_compiler(), "no C++ compiler")
class RecompAchievementsCppTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        src = ROOT / "runtime" / "src"
        cls.exe = Path(cls.tmp.name) / ("recomp_achievements_test.exe" if os.name == "nt" else "recomp_achievements_test")
        cmd = [
            _compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror",
            "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
            str(src / "recomp_achievements.cpp"),
            str(src / "json.cpp"),
            str(ROOT / "tools" / "tests" / "cpp" / "recomp_achievements_test.cpp"),
            "-o", str(cls.exe),
        ]
        if os.name != "nt":
            cmd.append("-pthread")
        build = subprocess.run(cmd, capture_output=True, text=True)
        if build.returncode != 0:
            raise AssertionError(f"compile failed:\n{build.stderr}")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_unit_and_test_mode(self):
        list_path = ROOT / "docs" / "recomp-achievements" / "ie2firestorm.json"
        with tempfile.TemporaryDirectory() as work:
            run = subprocess.run([str(self.exe), "--unit", str(list_path), work], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("unit ok", run.stdout)

    def _run_fake_launcher(self, use_tcp: bool, pass_as_arg: bool = False):
        got = []
        key = os.urandom(16).hex() if use_tcp else ""
        key_ok = not use_tcp
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        if use_tcp:
            srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            srv.bind(("127.0.0.1", 0))
            srv.listen(1)
            session = f"tcp:{srv.getsockname()[1]}:{key}"
        else:
            session = str(Path(tmp.name) / "rl.sock")
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            srv.bind(session)
            srv.listen(1)
        self.addCleanup(srv.close)

        def serve():
            nonlocal key_ok
            conn, _ = srv.accept()
            with conn, conn.makefile("rwb") as f:
                if use_tcp:
                    first = f.readline().rstrip(b"\r\n").decode("utf-8", errors="replace")
                    key_ok = first == key
                    if not key_ok:
                        return
                for raw in f:
                    msg = json.loads(raw)
                    got.append(msg)
                    if msg["t"] == "hello":
                        f.write(b'{"t":"quiet"}\n')
                        f.write(b'{"t":"list","achievements":[]}\n')
                        f.flush()

        t = threading.Thread(target=serve, daemon=True)
        t.start()
        env = dict(os.environ)
        env.pop("RL_SESSION", None)
        env.pop("RL_ACH_TEST", None)
        args = [str(self.exe), "--channel"]
        if pass_as_arg:
            args.append(f"--session={session}")
        else:
            env["RL_SESSION"] = session
        run = subprocess.run(args, env=env, capture_output=True, text=True, timeout=30)
        t.join(5)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertTrue(key_ok, "TCP handshake key mismatch")
        self.assertIn("connected=1 quiet=1", run.stdout)
        return got

    @unittest.skipIf(os.name == "nt", "Unix socket channel test runs on POSIX")
    def test_unix_socket_channel(self):
        got = self._run_fake_launcher(use_tcp=False)
        self.assertEqual(got[0], {
            "t": "hello", "sdk": 1, "console": "nds", "memory": False,
            "game": "ie-recomp--ie2firestorm", "version": "0.1.33",
        })
        self.assertIn({"t": "list_ok", "rules": 0, "boards": 0, "presence": False}, got)
        self.assertTrue(any(m["t"] == "save_loaded" for m in got), got)
        self.assertTrue(any(m["t"] == "event" and m["name"] == "first_save" and m.get("earlier") is True for m in got), got)
        self.assertTrue(any(m["t"] == "event" and m["name"] == "chapter_02" and "earlier" not in m for m in got), got)
        casuals = [m["reason"] for m in got if m["t"] == "casual"]
        self.assertEqual(casuals, ["save_state", "debug"])
        self.assertTrue(any(m["t"] == "lboard" and m["id"] == 1 and m["value"] == 420 for m in got), got)
        presences = [m["text"] for m in got if m["t"] == "presence"]
        self.assertEqual(presences, ["Chapter 2 · Tokyo", "In a match · Raimon 2 - 1 Royal"])

    @unittest.skipIf(os.name == "nt", "TCP loopback channel test runs on POSIX")
    def test_tcp_loopback_channel_with_explicit_session(self):
        got = self._run_fake_launcher(use_tcp=True, pass_as_arg=True)
        self.assertEqual(got[0]["t"], "hello")
        self.assertEqual(got[0]["game"], "ie-recomp--ie2firestorm")
        self.assertTrue(any(m["t"] == "event" and m["name"] == "chapter_02" for m in got), got)

    @unittest.skipIf(os.name == "nt", "TCP bad-spec test runs on POSIX")
    def test_bad_tcp_specs(self):
        run = subprocess.run([str(self.exe), "--bad-tcp"], capture_output=True, text=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("bad_tcp ok", run.stdout)

    @unittest.skipIf(os.name == "nt", "Unix socket reconnect test runs on POSIX")
    def test_reconnect_and_nonblocking_queue(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        session = str(Path(tmp.name) / "rl.sock")
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(session)
        srv.listen(2)
        self.addCleanup(srv.close)
        conns = []

        def serve():
            for _ in range(2):
                conn, _ = srv.accept()
                received = []
                conns.append(received)
                with conn, conn.makefile("rwb") as f:
                    for raw in f:
                        msg = json.loads(raw)
                        received.append(msg)
                        if msg["t"] == "hello":
                            f.write(b'{"t":"quiet"}\n')
                            f.flush()
                        if msg.get("name") == "drop_me":
                            break
                        if msg.get("name") == "go_slow":
                            time.sleep(1.5)

        t = threading.Thread(target=serve, daemon=True)
        t.start()
        env = dict(os.environ, RL_SESSION=session)
        env.pop("RL_ACH_TEST", None)
        run = subprocess.run([str(self.exe), "--reconnect"], env=env, capture_output=True, text=True, timeout=60)
        t.join(5)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("connected_after_drop=0", run.stdout)
        self.assertIn("reconnected=1", run.stdout)
        slowest = float(run.stdout.split("slowest_ms=")[1].split()[0])
        self.assertLess(slowest, 50.0, run.stdout)
        self.assertEqual(len(conns), 2)

        first = [m.get("name", m["t"]) for m in conns[0]]
        second = [m.get("name", m["t"]) for m in conns[1]]
        self.assertEqual(first, ["hello", "drop_me"])
        self.assertEqual(second[:3], ["hello", "while_away", "go_slow"])
        # Live-only presence queued while disconnected must have been dropped.
        self.assertFalse(any(m["t"] == "presence" for m in conns[1]), conns[1][:10])
        # All 1500 large events plus the trailing "last" event arrived in exact order.
        slow = [name for name in second if name[:4].isdigit()]
        self.assertEqual(slow, [f"{i:04d}_" + "x" * 592 for i in range(1500)])
        self.assertEqual(second[-1], "last")


@unittest.skipUnless(_compiler(), "no C++ compiler")
class AchievementsGameIntegrationTest(unittest.TestCase):
    """End-to-end test of runtime/src/achievements_game.cpp + achievements.cpp + savedata.cpp."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        src = ROOT / "runtime" / "src"
        cls.exe = Path(cls.tmp.name) / ("achievements_game_test.exe" if os.name == "nt" else "achievements_game_test")
        cmd = [
            _compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror",
            "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
            str(src / "achievements_game.cpp"),
            str(src / "achievements.cpp"),
            str(src / "recomp_achievements.cpp"),
            str(src / "savedata.cpp"),
            str(src / "json.cpp"),
            str(src / "lang.cpp"),
            str(ROOT / "tools" / "tests" / "cpp" / "achievements_game_test.cpp"),
            "-o", str(cls.exe),
        ]
        if os.name != "nt":
            cmd.append("-pthread")
        build = subprocess.run(cmd, capture_output=True, text=True)
        if build.returncode != 0:
            raise AssertionError(f"compile failed:\n{build.stderr}")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    @unittest.skipIf(os.name == "nt", "Unix socket integration test runs on POSIX")
    def test_boot_earlier_vs_live_unlocks_and_shutdown_flush(self):
        with tempfile.TemporaryDirectory() as work:
            work_path = Path(work)
            base = work_path / "base"
            shutil.copytree(ROOT / "config" / "ie2fr" / "achievements", base / "achievements")
            saves = work_path / "saves"
            saves.mkdir()
            save_file = saves / "ie2firestorm.sav"
            # Pre-existing local state: first_save was unlocked in a prior session.
            (saves / "ie2firestorm.achievements.json").write_text(json.dumps({
                "save": "ie2firestorm.sav",
                "version": 1,
                "achievements": [{"id": "first_save", "unlocked": True, "unlocked_at": "2026-12-01T12:00:00+00:00"}],
            }), encoding="utf-8")

            session = str(work_path / "rl.sock")
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            srv.bind(session)
            srv.listen(1)
            self.addCleanup(srv.close)
            got = []

            def serve():
                conn, _ = srv.accept()
                with conn, conn.makefile("rwb") as f:
                    for raw in f:
                        msg = json.loads(raw)
                        got.append(msg)
                        if msg["t"] == "hello":
                            f.write(b'{"t":"quiet"}\n')
                            f.flush()

            t = threading.Thread(target=serve, daemon=True)
            t.start()
            env = dict(os.environ, RL_SESSION=session)
            env.pop("RL_ACH_TEST", None)
            run = subprocess.run([str(self.exe), str(base), str(save_file), "ie2firestorm-en"],
                                 env=env, capture_output=True, text=True, timeout=30)
            t.join(5)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

            # Check stdout summary (local achievements & popup queue still 100% intact).
            self.assertIn("boot=chapter_02,chapter_03,level_10,members_16", run.stdout)
            self.assertIn("live=chapter_04", run.stdout)
            self.assertIn("quiet=1", run.stdout)
            self.assertIn("discord=3", run.stdout)

            # Check persisted local .achievements.json updated with all unlocked items.
            state = json.loads((saves / "ie2firestorm.achievements.json").read_text(encoding="utf-8"))
            unlocked_local = {a["id"] for a in state["achievements"] if a["unlocked"]}
            self.assertIn("first_save", unlocked_local)
            self.assertIn("chapter_04", unlocked_local)
            self.assertIn("story_finished", unlocked_local)

            # Check wire protocol messages sent to RecompLauncher.
            self.assertEqual(got[0]["t"], "hello")
            self.assertEqual(got[0]["game"], "ie-recomp--ie2firestorm")
            self.assertEqual(got[0]["console"], "nds")
            self.assertEqual(got[0]["memory"], False)

            self.assertTrue(any(m["t"] == "save_loaded" for m in got), got)
            earlier = {m["name"] for m in got if m["t"] == "event" and m.get("earlier") is True}
            live = {m["name"] for m in got if m["t"] == "event" and not m.get("earlier")}

            # Everything from boot (already in JSON OR newly detected from the boot save) is earlier!
            self.assertEqual(earlier, {"first_save", "chapter_02", "chapter_03", "level_10", "members_16"})
            # Everything earned during play (including the pending save flushed on shutdown) is live!
            self.assertIn("chapter_04", live)
            self.assertIn("story_finished", live)
            self.assertIn("level_50", live)
            self.assertIn("members_30", live)
            self.assertTrue(earlier.isdisjoint(live), (earlier, live))
            self.assertTrue(any(m["t"] == "casual" and m["reason"] == "save_state" for m in got), got)
            self.assertTrue(any(m["t"] == "presence" and m["text"] == "Chapter 4 · Tokyo" for m in got), got)

    def test_standalone_without_recomplauncher(self):
        """Outside RecompLauncher, local achievements and in-game popups stay 100% intact."""
        with tempfile.TemporaryDirectory() as work:
            work_path = Path(work)
            base = work_path / "base"
            shutil.copytree(ROOT / "config" / "ie2fr" / "achievements", base / "achievements")
            saves = work_path / "saves"
            saves.mkdir()
            save_file = saves / "ie2firestorm.sav"
            env = dict(os.environ)
            env.pop("RL_SESSION", None)
            env.pop("RL_ACH_TEST", None)
            run = subprocess.run([str(self.exe), str(base), str(save_file), "ie2firestorm"],
                                 env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("quiet=0", run.stdout)
            self.assertIn("boot=first_save,chapter_02,chapter_03,level_10,members_16", run.stdout)
            self.assertIn("live=chapter_04", run.stdout)
            state = json.loads((saves / "ie2firestorm.achievements.json").read_text(encoding="utf-8"))
            unlocked = {a["id"] for a in state["achievements"] if a["unlocked"]}
            self.assertIn("chapter_04", unlocked)
            self.assertIn("story_finished", unlocked)

    @unittest.skipIf(os.name == "nt", "Unix socket integration test runs on POSIX")
    def test_regional_stems_map_to_canonical_game_ids(self):
        cases = (
            ("ie2firestorm-it", "ie2it", "ie-recomp--ie2firestorm"),
            ("ie2blizzard-it", "ie2it", "ie-recomp--ie2blizzard"),
            ("ie2firestorm-es", "ie2es", "ie-recomp--ie2firestorm"),
            ("ie2blizzard-es", "ie2es", "ie-recomp--ie2blizzard"),
            ("ie1es", "ie1es", "ie-recomp--ie1"),
            ("ie1jp", "ie1jp", "ie-recomp--ie1"),
        )
        for stem, cfg, expected_id in cases:
            with self.subTest(stem=stem), tempfile.TemporaryDirectory() as work:
                work_path = Path(work)
                base = work_path / "base"
                shutil.copytree(ROOT / "config" / cfg / "achievements", base / "achievements")
                saves = work_path / "saves"
                saves.mkdir()
                save_file = saves / f"{stem}.sav"
                session = str(work_path / "rl.sock")
                srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                srv.bind(session)
                srv.listen(1)
                self.addCleanup(srv.close)
                got = []

                def serve():
                    conn, _ = srv.accept()
                    with conn, conn.makefile("rwb") as f:
                        for raw in f:
                            got.append(json.loads(raw))

                t = threading.Thread(target=serve, daemon=True)
                t.start()
                env = dict(os.environ, RL_SESSION=session)
                env.pop("RL_ACH_TEST", None)
                run = subprocess.run([str(self.exe), str(base), str(save_file), stem],
                                     env=env, capture_output=True, text=True, timeout=30)
                t.join(5)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertTrue(got and got[0]["t"] == "hello", got)
                self.assertEqual(got[0]["game"], expected_id)


if __name__ == "__main__":
    unittest.main()
