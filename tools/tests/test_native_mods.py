"""Native mods (docs/mods/NATIVE-MODS.md, roadmap 4.4): function hooks, mod.json, the example mods.

- tools/tests/cpp/mod_hooks_test.cpp (C++20, also under ASan/UBSan when available): a routine's
  entry runs its body while nothing hooks it; pre hooks see the arguments and may skip the
  routine, post hooks see its result and the arguments as they came, replacements chain and call
  the original, a hook turned off closes the gate again, overlays sharing an address are hooked
  apart, names and addresses resolve, nothing is added once the mods are loaded; mod.json is
  parsed and checked (paths inside the mod's folder, API version, cartridge codes, hooks by
  cartridge, dependencies).
- ntr-recomp writes the gate (NTR_HOOK_GATE) in front of every routine, with its slot, and the
  registry gives each routine its slot and name.
- The example mods (examples/native-mods) build as plain C against ie_mod_api.h alone.
- With build/cmake-rel-ie1/game/ie1 and its ie1.pak (IE1, French cartridge YEEF): the three
  example mods load from mods/ (enabled by NTR_MODS) and register their hooks; a new game is
  played with buttons only (about one minute): A types on the name keyboard, which needs a touch
  on a DS (Sans tactile reads the game's cursor and touches the key), then the field is reached
  and Select touches the bag icon found by the hook on FieldMenu_OnTouch. Without NTR_MODS the
  same A presses type nothing.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie1_boot import EXE, GAME

ROOT = Path(__file__).resolve().parents[2]
EXAMPLES = ROOT / "examples" / "native-mods"
MODS = ("sans-tactile", "marche-rapide", "debug-overlay")

# A new game up to the field of the first map, with buttons only (recorded with tools/bot/drive.py
# and the Sans tactile mod on): the video skipped with A, "Nouvelle partie", the name "3e" typed
# with the D-pad and A (frames 1960 and 2018), Start then A on OK, then A through the opening.
TO_FIELD = ("1000-1003:A;1604-1607:A;1758-1761:A;1912-1915:RIGHT;1936-1939:RIGHT;1960-1963:A;1994-1997:DOWN;"
            "2018-2021:A;2053-2056:START;2118-2121:A;"
            + "".join(f"{f}-{f + 2}:A;" for f in [*range(2243, 4781, 43), *range(4824, 9942, 43)]))
FIELD = 9986  # the leader stands in front of the clubhouse
BAG = f"{FIELD + 4}-{FIELD + 7}:SELECT"


def _compiler():
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _asan(compiler):
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "p.cpp", Path(tmp) / "p"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        return subprocess.run([compiler, "-std=c++20", "-fsanitize=address,undefined", src, "-o", exe],
                              capture_output=True).returncode == 0 and subprocess.run([exe]).returncode == 0


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ModHooksCppTest(unittest.TestCase):
    def _run(self, flags):
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("mod_hooks_test.exe" if os.name == "nt" else "mod_hooks_test")
            build = subprocess.run(
                [_compiler(), "-std=c++20", "-Wall", "-Wextra", "-Werror", *flags, "-I", ROOT / "runtime" / "include",
                 "-I", src, src / "mod_hooks.cpp", src / "mods_native_manifest.cpp", src / "json.cpp",
                 ROOT / "tools" / "tests" / "cpp" / "mod_hooks_test.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("mod hooks: ok", run.stdout)

    def test_hooks(self):
        self._run(["-O1"])

    def test_hooks_sanitized(self):
        if not _asan(_compiler()):
            self.skipTest("no ASan/UBSan")
        self._run(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"])


class GeneratedGateTest(unittest.TestCase):
    def test_recompiler_writes_the_gate(self):
        translate = (ROOT / "recompiler" / "src" / "translate.cpp").read_text(encoding="utf-8")
        main = (ROOT / "recompiler" / "src" / "main.cpp").read_text(encoding="utf-8")
        guest = (ROOT / "runtime" / "include" / "ntr" / "guest.h").read_text(encoding="utf-8")
        self.assertIn("NTR_HOOK_GATE({1}u, {2})", translate)
        self.assertIn("g_mod_hook_flags[", main)
        self.assertIn("kModHookSlots", main)
        self.assertIn("#define NTR_HOOK_GATE", guest)
        self.assertIn("NTR_NO_MOD_HOOKS", guest)


def build_examples(out: Path) -> Path:
    """Builds examples/native-mods into ; returns the folder holding the finished mods."""
    subprocess.run(["cmake", "-S", EXAMPLES, "-B", out], check=True, capture_output=True)
    subprocess.run(["cmake", "--build", out], check=True, capture_output=True)
    return out / "mods"


@unittest.skipUnless(shutil.which("cmake") and shutil.which("cc"), "cmake or a C compiler missing")
class ExampleModsBuildTest(unittest.TestCase):
    def test_examples_build_and_declare(self):
        import json
        with tempfile.TemporaryDirectory() as tmp:
            mods = build_examples(Path(tmp))
            for mod in MODS:
                manifest = json.loads((mods / mod / "mod.json").read_text(encoding="utf-8"))
                self.assertEqual(manifest["id"], mod)
                self.assertTrue((mods / mod / manifest["library"]["linux" if os.name != "nt" else "windows"]).is_file())
                self.assertTrue((mods / mod / "mod.ini").is_file())
                settings = json.loads((mods / mod / "settings.json").read_text(encoding="utf-8"))
                for s in settings["settings"]:
                    for key in ("label", "hint"):
                        self.assertEqual(set(s[key]), {"en", "fr", "it", "ja", "es", "de"}, (mod, s["id"], key))


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists() and shutil.which("cmake") and os.name != "nt",
                     f"{EXE} or its ie1.pak missing")
class Ie1NativeModsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        built = build_examples(tmp / "build")
        data = tmp / "data"
        shutil.copytree(built, data / "mods")

        def run(mods, frames, inputs):
            env = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(data),
                       NTR_CONFIG=str(data / "test.ini"), NTR_INPUT=inputs, NTR_EXIT_FRAME=str(frames))
            env.pop("NTR_MODS", None)
            if mods:
                env["NTR_MODS"] = ",".join(MODS)
            done = subprocess.run([str(EXE)], capture_output=True, text=True, env=env, timeout=900, cwd=GAME)
            return done.stdout + done.stderr

        cls.with_mods = run(True, FIELD + 40, TO_FIELD + BAG)
        cls.without = run(False, 2100, TO_FIELD)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_mods_load_with_their_hooks(self):
        for mod in MODS:
            self.assertIn(f"native mod {mod} 1.0.0 loaded", self.with_mods)
        self.assertIn("[mods] 3 native mods, 9 hooks", self.with_mods)
        self.assertIn("pre hook on FieldMenu_OnTouch (021058EC, overlay 0)", self.with_mods)
        self.assertIn("post hook on FS_OpenFileEx", self.with_mods)

    def test_keyboard_with_buttons(self):
        self.assertIn("A: touch key 2 of the keyboard at 74,71", self.with_mods)
        self.assertIn("A: touch key 14 of the keyboard at 82,87", self.with_mods)
        self.assertNotIn("touch key", self.without)
        self.assertNotIn("native mod", self.without)

    def test_field_and_bag(self):
        self.assertIn("[ovl] overlay 0 active", self.with_mods)
        found = re.search(r"Select: touch the bag icon at (\d+),(\d+)", self.with_mods)
        self.assertIsNotNone(found)
        self.assertEqual((int(found[1]), int(found[2])), (240, 17))  # the icon's place in a new game


if __name__ == "__main__":
    unittest.main()
