"""Native saves (runtime/src/save_store.cpp, roadmap 4.4): the game's own save routine decides
when a save is complete. Compiles and runs tools/tests/cpp/save_store_test.cpp (standard and,
on Linux, ASan/UBSan): the transaction around SaveFile_Write / SaveFile_Update, the history of
complete saves (byte-for-byte .sav copies, the newest kept), index.json and NTR_SAVE_HISTORY.
Also checks that every IE1 (European) and IE2 config hooks both save routines.
"""
from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SAVE_GAMES = ("ie1", "ie1en", "ie1it", "ie1es", "ie2fr", "ie2en", "ie2it", "ie2es")


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _asan_works(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "probe.cpp", Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run([compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
                               capture_output=True, text=True)
        return build.returncode == 0 and subprocess.run([str(exe)], capture_output=True).returncode == 0


@unittest.skipUnless(_compiler(), "no C++ compiler")
class SaveStoreTest(unittest.TestCase):
    def _run(self, flags: list[str], label: str) -> None:
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"save_store_{label}.exe" if os.name == "nt" else f"save_store_{label}")
            cmd = [_compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *flags,
                   "-I", str(ROOT / "runtime" / "include"), "-I", str(src),
                   str(src / "save_store.cpp"), str(src / "savedata.cpp"), str(src / "json.cpp"),
                   str(ROOT / "tools" / "tests" / "cpp" / "save_store_test.cpp"), "-o", str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            work = Path(tmp) / "work"
            work.mkdir()
            run = subprocess.run([str(exe), str(work)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")

    def test_unit_suite(self) -> None:
        self._run([], "std")

    def test_unit_suite_asan_ubsan(self) -> None:
        compiler = _compiler()
        if not compiler or not _asan_works(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan unavailable")
            self.skipTest("ASan/UBSan unavailable")
        self._run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan")


class SaveRoutineHooksTest(unittest.TestCase):
    def test_every_ie1_ie2_config_hooks_both_save_routines(self) -> None:
        for game in SAVE_GAMES:
            with self.subTest(game=game):
                rows = [line.split("\t") for line in
                        (ROOT / "config" / game / "hle.tsv").read_text(encoding="utf-8").splitlines()
                        if line and not line.startswith("#")]
                hooks = {r[0]: r[1] for r in rows if len(r) >= 2}
                self.assertEqual(hooks.get("SaveFile_Write"), "save_commit")
                self.assertEqual(hooks.get("SaveFile_Update"), "save_commit_update")
                names = (ROOT / "config" / game / "names.tsv").read_text(encoding="utf-8")
                symbols = (ROOT / "config" / game / "dsd" / "arm9" / "symbols.txt").read_text(encoding="utf-8")
                for name in ("SaveFile_Write", "SaveFile_Update"):
                    self.assertIn(f"\t{name}\t", names)
                    self.assertIn(f"\n{name} kind:function", symbols)

    def test_hooks_are_defined_in_the_runtime(self) -> None:
        card = (ROOT / "runtime" / "src" / "arm7_card.cpp").read_text(encoding="utf-8")
        self.assertIn("void hle_save_commit(Cpu& c, GuestFn orig)", card)
        self.assertIn("void hle_save_commit_update(Cpu& c, GuestFn orig)", card)


if __name__ == "__main__":
    unittest.main()
