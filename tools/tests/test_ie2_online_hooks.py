"""Tests for the IE2 online hooks (roadmap 5.2, private test, docs/online/IE2-HOOKS.md).

Compiles runtime/src/online_bridge.cpp + ie1_online_hooks.cpp + ie2_online_hooks.cpp with
tools/tests/cpp/ie2_online_hooks_test.cpp (C++20, -Wall -Wextra -Werror) and checks: the French
IE2 cartridges only behind NTR_ONLINE_IE2=1, IE2's address table (CharacterManager header moved
by 0x10, event manager offsets, g_app, title cursor +0xC2, NNS_G3dGlb), the IE1 reader on IE2's
memory layout (position, facing, walk, the field's two scene IDs, menu and dialogue busy), the
leader picked out of a stacked party, and the host wiring guards (Solo untouched).
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


class Ie2OnlineHooksTest(unittest.TestCase):
    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_cpp_suite(self) -> None:
        compiler = _compiler()
        assert compiler is not None
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("ie2_online_hooks_test.exe" if os.name == "nt" else "ie2_online_hooks_test")
            src = ROOT / "runtime" / "src"
            cmd = [compiler, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                   "-DNTR_ENGINE_VERSION=\"0.1.62-test\"", "-I", str(ROOT / "runtime" / "include"),
                   str(src / "online_bridge.cpp"), str(src / "ie1_online_hooks.cpp"), str(src / "ie2_online_hooks.cpp"),
                   str(src / "ie1_sprite_sheet.cpp"), str(ROOT / "tools" / "tests" / "cpp" / "ie2_online_hooks_test.cpp")]
            cmd += ["-lws2_32", "-lbcrypt"] if os.name == "nt" else ["-pthread"]
            cmd += ["-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            env = {k: v for k, v in os.environ.items() if k != "NTR_ONLINE_IE2"}
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60, env=env)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_flag_and_host_wiring(self) -> None:
        ie2 = (ROOT / "runtime" / "src" / "ie2_online_hooks.cpp").read_text(encoding="utf-8")
        # The flag is exactly "1", read once, and only for an IE2 code.
        self.assertIn('std::getenv("NTR_ONLINE_IE2")', ie2)
        self.assertEqual(ie2.count("getenv("), 1)
        hooks = (ROOT / "runtime" / "src" / "ie1_online_hooks.cpp").read_text(encoding="utf-8")
        self.assertEqual(hooks.count("is_online_cartridge(game_code_or_id, cart)"), 2)
        self.assertNotIn("is_ie1_online_cartridge(game_code_or_id, cart)", hooks)
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertNotIn("is_ie1_online_cartridge", host)
        self.assertIn("online::online_game_of(st.cartridge) == online::online_game_of(cart)", host)
        # The automatic save and the looks are not gated to IE1 any more (IE2-HOOKS.md, section 6).
        start = host[host.index("void start_online_autosave(online::Cartridge cart)"):]
        start = start[:start.index("\n}\n")]
        self.assertNotIn("online_game_of", start)
        self.assertIn("addrs.mapped()", start)
        looks = host[host.index("struct RemoteLooks {"):]
        looks = looks[:looks.index("} g_looks;")]
        self.assertNotIn("online_game_of", looks)
        self.assertNotIn("online::kIe1SaveGameFn", host)
        self.assertNotIn("online::kIe1SavePollFn", host)
        # Log lines never carry RecompLauncher's failure words.
        online_lines = [l for l in re.findall(r'NTR_LOG\("([^"]*)"', host) if l.startswith("[online]")]
        for line in re.findall(r'NTR_LOG\("([^"]*)"', ie2) + online_lines:
            for word in ("missing", "not found", "error", "failed"):
                self.assertNotIn(word, line.lower())
        # No game data: addresses only (no byte arrays copied from the cartridge).
        self.assertNotRegex(ie2, r"\{\s*0x[0-9A-Fa-f]{2}\s*,\s*0x[0-9A-Fa-f]{2}\s*,\s*0x[0-9A-Fa-f]{2}")


if __name__ == "__main__":
    unittest.main()
