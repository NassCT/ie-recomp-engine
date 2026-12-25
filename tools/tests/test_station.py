"""The station (runtime/src/station.cpp, station_script.cpp): the agent in the chapters' scripts, and where it must not be."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime" / "src"


def _compiler() -> str | None:
    return next((n for n in ("g++", "clang++") if shutil.which(n)), None)


class StationTest(unittest.TestCase):
    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_unit_suite(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("station.exe" if os.name == "nt" else "station")
            cmd = [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"),
                   str(ROOT / "tools" / "tests" / "cpp" / "station_test.cpp"), str(SRC / "station_script.cpp"),
                   str(SRC / "ie1_sprite_sheet.cpp"), "-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")

    def test_off_by_default_and_never_online(self) -> None:
        config = (SRC / "config.cpp").read_text(encoding="utf-8")
        self.assertEqual(config.count("\nstation = false\n"), 2)  # the two default files, English and French
        self.assertNotIn("station = true", config)
        station = (SRC / "station.cpp").read_text(encoding="utf-8")
        install = station[station.index("void station_install_hooks()"):]
        self.assertLess(install.index("host_online_session()"), install.index("find_other()"))
        self.assertIn('env_on("NTR_STATION")', install)

    def test_a_settings_file_without_a_save_line(self) -> None:
        # Its missing lines come from this game's defaults: its own save would be read as the other game's.
        station = (SRC / "station.cpp").read_text(encoding="utf-8")
        save_of = station[station.index("std::string save_of("):station.index("std::vector<uint8_t> read_save(")]
        self.assertIn('settings.entries.find("game.save")', save_of)
        self.assertIn("->second.line", save_of)

    def test_the_agent_comes_after_the_mods(self) -> None:
        mods = (SRC / "mods.cpp").read_text(encoding="utf-8")
        apply = mods[mods.index("void mods_apply() {"):]
        self.assertLess(apply.index("apply_mods()"), apply.index("station_put_agent();"))
        self.assertLess(apply.index("station_put_agent();"), apply.index("game_files_commit();"))


if __name__ == "__main__":
    unittest.main()
