"""The ARM7 services behind the wireless menus, on their own (roadmap 1.7.c-13 and 1.7.c-14).

tools/tests/cpp/wireless_test.cpp compiles runtime/src/arm7_wm.cpp (PXI tag 10), arm7_nvram.cpp
(tag 4) and arm7_pm.cpp (tag 8) with a fake main RAM and sends them requests as the NitroSDK
ARM9 libraries do. WM answers as a DS with nobody around: Initialize leaves it IDLE with channels
allowed, a parent starts and MP finds no child, Reset and End bring it back, scans (StartScan and
StartScanEx, whose parameters are copied into the buffer) report "parent not found" after their
scan time, connections fail, answers come at V-Blanks in request order. With a link the test plays
the other console, as a child then as a parent (docs/online/VERSUS.md). NVRAM serves an
unconfigured firmware flash (user settings from RAM with valid CRCs, access points erased, writes
only after WREN). PM answers every command. A few seconds; needs a C++20 compiler.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_sound_mixer import ROOT, _compiler


@unittest.skipUnless(_compiler(), "no C++ compiler")
class WirelessServicesTest(unittest.TestCase):
    def test_services(self):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("wireless_test.exe" if os.name == "nt" else "wireless_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", ROOT / "runtime" / "include",
                 "-I", src, src / "arm7_wm.cpp", src / "wm_link.cpp", src / "arm7_nvram.cpp", src / "arm7_pm.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "wireless_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_relay(self):
        """The same link over the online server's relay: packets lost, late, a connection cut for five seconds."""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("wm_relay_test.exe" if os.name == "nt" else "wm_relay_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", ROOT / "runtime" / "include",
                 ROOT / "runtime" / "src" / "wm_relay.cpp", ROOT / "tools" / "tests" / "cpp" / "wm_relay_test.cpp",
                 "-o", exe], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_connection_lost_for_good(self):
        """A match that waits for the other player ends when our own connection cannot come back."""
        src, cpp = ROOT / "runtime" / "src", ROOT / "tools" / "tests" / "cpp"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("versus_online_test.exe" if os.name == "nt" else "versus_online_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-I", cpp / "session_link",
                 "-I", ROOT / "runtime" / "include", "-I", src, src / "versus_online.cpp", src / "wm_relay.cpp",
                 cpp / "versus_online_test.cpp", "-o", exe], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"), run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
