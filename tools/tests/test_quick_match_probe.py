"""Private quick-friendly prototype: pure policy and wiring, no socket or game build."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class QuickMatchProbe(unittest.TestCase):
    def test_pure_two_client_policy(self):
        compiler = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
        if not compiler:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "quick-fixture"
            result = subprocess.run([compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime/include"),
                                     str(ROOT / "tools/tests/cpp/quick_match_probe_test.cpp"), "-o", str(binary)],
                                    text=True, capture_output=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(binary)], text=True, capture_output=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("five quick-friendly policy scenarios passed", result.stdout)

    def test_real_gate_and_ack_wiring(self):
        host = (ROOT / "runtime/src/host.cpp").read_text()
        session = (ROOT / "runtime/src/ie1_online_hooks.cpp").read_text()
        bridge = (ROOT / "runtime/src/online_bridge.cpp").read_text()
        self.assertIn("test && online::local_versus_test_requested(test) && !g_online.is_active()", host)
        self.assertIn("test && online::quick_match_test_requested(test)", host)
        self.assertIn("world.calm && !versus_on() && versus_team_complete()", host)
        probe = session.split("void OnlineSessionController::quick_match_test_tick(", 1)[1].split("bool OnlineSessionController::leave_matchmaking", 1)[0]
        for gate in ('std::getenv("NTR_VERSUS")', "!quick_match_test_requested(mode)", "!welcomed_", "!dev_tools_", "!player_match_", "!team_and_world_ready", "parsed.is_loopback && !parsed.use_tls", "!match_client_.has_active_match()", "!match_client_.latest_challenge().has_value()", "!challenge_sent_"):
            self.assertIn(gate, probe)
        self.assertIn("join_matchmaking(MatchMode::Friendly)", probe)
        self.assertNotIn("MatchMode::Ranked", probe)
        self.assertNotIn("set_notice_text", probe)
        receipt = session.split("std::get_if<ServerMatchmakingQueued>(&msg)", 1)[1].split("std::get_if<ServerMatchFound>(&msg)", 1)[0]
        self.assertIn("quick_match_probe_.confirm_queue(queued->mode == MatchMode::Friendly, queued->queue_size)", receipt)
        self.assertIn('set_notice_text(L("Friendly match: %s in queue")', receipt)
        self.assertIn("quick_match_probe_.finish();", session)
        driver = (ROOT / "tools/bot/versus_local/duel.py").read_text()
        self.assertIn("if 'quick' in O and ('manual' in O or os.path.exists(R)):", driver)
        self.assertIn("if 'quick' in O: x+=['A:NTR_VERSUS=quick','B:NTR_VERSUS=quick']", driver)
        self.assertIn("if 'quick' in O: os.makedirs(R)  # fresh run only", driver)
        self.assertIn("state() != OnlineState::Connected", bridge.split("bool OnlineBridge::send_join_matchmaking(", 1)[1].split("bool OnlineBridge::send_leave_matchmaking(", 1)[0])


if __name__ == "__main__":
    unittest.main()
