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
        self.assertLess(install.index("on_the_line(cart)"), install.index("find_other("))
        self.assertIn('!station_forced() && !host_config().get_bool("game", "station")', install)
        line = station[station.index("bool on_the_line("):station.index("}  // namespace\n")]
        self.assertIn("!host_online_session()", line)
        self.assertIn("__ANDROID__", line)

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


    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_guest_unit_suite(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            stub_inc = Path(tmp) / "stub"
            (stub_inc / "SDL3").mkdir(parents=True)
            (stub_inc / "SDL3" / "SDL_stdinc.h").write_text(
                "#pragma once\n#include <cstdint>\n#include <cstdlib>\n#define SDL_getenv std::getenv\n",
                encoding="utf-8",
            )
            exe = Path(tmp) / ("station_guest.exe" if os.name == "nt" else "station_guest")
            game = ROOT / "runtime" / "game"
            cmd = [_compiler(), "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                   "-I", str(stub_inc), "-I", str(ROOT / "runtime" / "include"), "-I", str(SRC),
                   str(ROOT / "tools" / "tests" / "cpp" / "station_guest_test.cpp"),
                   str(SRC / "station_guest.cpp"), str(SRC / "station.cpp"), str(SRC / "station_script.cpp"),
                   str(SRC / "ie1_sprite_sheet.cpp"), str(SRC / "json.cpp"),
                   str(game / "save_file.cpp"), str(game / "layout.cpp"), "-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")

    def test_guest_remains_gated(self) -> None:
        station = (SRC / "station.cpp").read_text(encoding="utf-8")
        self.assertIn('bool station_guest_on() { return g.on && env_on("NTR_STATION_GUEST"); }', station)
        config = (SRC / "config.cpp").read_text(encoding="utf-8")
        self.assertNotIn("station_guest = true", config)

    def test_card_refuses_empty_guest_save(self) -> None:
        card = (SRC / "arm7_card.cpp").read_text(encoding="utf-8")
        frame = card[card.index("void card_frame()"):card.index("void card_flush()")]
        self.assertIn("station_guest_saved(g_backup)", frame)
        self.assertIn("if (to_write.empty())", frame)
        self.assertLess(frame.index("if (to_write.empty())"), frame.index("save_writer().submit("))
        self.assertIn("save_writer().cancel_pending();", frame)
        retry = card[card.index("void card_retry_save()"):card.index("void card_frame()")]
        self.assertIn("card_save_guest_refused()", retry)
        flush = card[card.index("void card_flush()"):card.index("}  // namespace ntr")]
        self.assertIn("card_save_guest_refused()", flush)
        self.assertLess(flush.index("if (card_save_guest_refused())"), flush.index("save_writer().retry();"))
        writer = card[card.index("struct SaveWriter"):card.index("SaveWriter& save_writer()")]
        self.assertIn("cancel_gen", writer)
        self.assertIn("if (my_cancel == cancel_gen)", writer)
        self.assertIn("g_guest_refused.store(false", writer)
        self.assertIn("g_guest_refused.store(true", writer)
        self.assertIn("g_guest_refused.load(", writer)
        mods = (SRC / "mods.cpp").read_text(encoding="utf-8")
        self.assertIn("station_guest_memory()", mods)  # quick savestates: not across his coming or his leaving
        host = (SRC / "host.cpp").read_text(encoding="utf-8")
        tick = host[host.index("void refused_save_tick()"):host.index("void finish_overlay_drag()")]
        self.assertIn("card_save_guest_refused()", tick)  # said to the player, with its own words
        self.assertIn("your guest could not be taken out of it", tick)


if __name__ == "__main__":
    unittest.main()
