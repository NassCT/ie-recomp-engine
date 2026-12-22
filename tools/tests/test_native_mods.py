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
- The newer example mods, on the same build: Texte instantané fills the first page of a dialogue in
  one frame (its 89 letters shown 6 frames after A, against none or one without it); Gains ×2 doubles the
  experience a player gets from the game's own routine (a test helper, tools/tests/native_mods,
  calls it from a hook as the match bonus screen does: 100 points give the team's first player 200), and leaves it alone
  with its options off.
- Sans tactile — matchs, with a local French save in Raimon's club room before the friendly match
  against Occulte (IE1_MATCH_SAVE; no save is in the repository, so the test is skipped without
  one): the inputs of ROUTE_TO_KICKOFF lead to the kick-off, then A passes (the ball moves; it waits
  for a touch without the mod), the D-pad makes the holder run, and L picks the duel's left command.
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
NEW_MODS = ("texte-instantane", "gains-x2", "sans-tactile-matchs")
HELPERS = ROOT / "tools" / "tests" / "native_mods"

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
            for mod in MODS + NEW_MODS:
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
        # the count also holds the engine's own hooks (match difficulty), so the mods' hooks are counted in their lines
        self.assertRegex(self.with_mods, r"\[mods\] 3 native mods, \d+ hooks")
        self.assertEqual(len(re.findall(r"\[mod [a-z-]+\] (?:pre|post|replace) hook on ", self.with_mods)), 9)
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


# After the field is reached: down and right to the boy in front of the clubhouse, A talks to him.
TALK = "10100-10140:DOWN;10150-10175:RIGHT;10180-10190:DOWN;10200-10203:A;"
TEXT_FRAME = 10209  # 6 frames after A
# The message window (main program's data, French cartridge) and its count of letters shown.
LETTERS = 0x020DCA30 + 0x1E85


def build_helper(mods: Path):
    """tools/tests/native_mods/xp_caller.c as a mod folder in `mods`: it calls the experience routine."""
    out = mods / "xp-caller"
    (out / "native").mkdir(parents=True)
    subprocess.run(["cc", "-O1", "-shared", "-fPIC", "-I", ROOT / "runtime" / "include" / "ntr",
                    HELPERS / "xp_caller.c", "-o", out / "native" / "xp_caller.so"], check=True)
    (out / "mod.ini").write_text("[mod]\nname = xp-caller\nversion = 1.0.0\n", encoding="utf-8")
    (out / "mod.json").write_text('{"id": "xp-caller", "version": "1.0.0", "api_version": 1, '
                                  '"library": {"linux": "native/xp_caller.so"}, "hooks": ["FieldMenu_OnTouch"]}',
                                  encoding="utf-8")


def run_game(data: Path, mods, frames: int, inputs: str, settings: str = "", save: Path = None, env=None):
    """The game, headless, with the mods  enabled; the log and the value of NTR_PEEK by frame."""
    (data / "test.ini").write_text(settings, encoding="utf-8")
    e = dict(os.environ, NTR_HEADLESS="1", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(data),
             NTR_CONFIG=str(data / "test.ini"), NTR_INPUT=inputs, NTR_EXIT_FRAME=str(frames), NTR_MODS=",".join(mods),
             **(env or {}))
    if save:
        e["NTR_SAVE"] = str(save)
    done = subprocess.run([str(EXE)], capture_output=True, text=True, env=e, timeout=1800, cwd=GAME)
    out = done.stdout + done.stderr
    peek = {int(m[1]): bytes.fromhex(m[2].replace(" ", "")) for m in re.finditer(r"\[peek\] frame (\d+) [0-9A-F]+: ([0-9A-F ]+)", out)}
    return out, peek


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists() and shutil.which("cmake") and shutil.which("cc")
                     and os.name != "nt", f"{EXE} or its ie1.pak missing")
class Ie1NewExampleModsTest(unittest.TestCase):
    """Texte instantané and Gains ×2 on a new game (the name typed with Sans tactile)."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        built = build_examples(tmp / "build")
        runs = {}
        for name, mods, settings in (
                ("with", ("sans-tactile", "texte-instantane", "gains-x2", "xp-caller"),
                 "[mod_settings]\ngains-x2 / experience = x2\n"),
                ("off", ("sans-tactile", "gains-x2", "xp-caller"), ""),
                ("without", ("sans-tactile", "xp-caller"), "")):
            data = tmp / name
            shutil.copytree(built, data / "mods")
            build_helper(data / "mods")
            runs[name] = run_game(data, mods, TEXT_FRAME + 1, TO_FIELD + TALK, settings,
                                  env={"XP_CALLER_AT": str(FIELD), "NTR_PEEK": f"{LETTERS:X}:1"})
        cls.runs = runs

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_mods_load(self):
        out = self.runs["with"][0]
        self.assertIn("native mod texte-instantane 1.0.0 loaded", out)
        self.assertIn("replace hook on 0x02057e80", out)
        self.assertIn("native mod gains-x2 1.0.0 loaded", out)
        self.assertIn("pre hook on 0x02082150", out)
        self.assertIn("pre hook on ov059:0x021675e4", out)

    def test_instant_text(self):
        out, peek = self.runs["with"]
        self.assertIn("page 1 shown at once (41 steps)", out)
        self.assertEqual(peek[TEXT_FRAME][0], 89)  # the whole first page: three lines, 89 letters
        self.assertLess(self.runs["without"][1][TEXT_FRAME][0], 8)  # letter by letter

    def test_experience_doubled(self):
        self.assertIn("first player experience 0 -> 200", self.runs["with"][0])
        self.assertIn("experience of player", self.runs["with"][0])
        self.assertIn("first player experience 0 -> 100", self.runs["off"][0])  # options off by default
        self.assertIn("first player experience 0 -> 100", self.runs["without"][0])


# From IE1_MATCH_SAVE (Raimon's club room, before the friendly match against Occulte that Silvia sets up) to the
# kick-off of that match, waiting for the kick target ("Toucher l'endroit où envoyer le ballon !"); recorded with
# tools/bot/drive.py and the match bot.
ROUTE_TO_KICKOFF = (
    "601-604:START;725-728:A;929-932:TOUCH@128,287;1133-1136:A;1437-1440:TOUCH@128,60;1741-1744:A;"
    "2145-2148:TOUCH@185,126;2349-2352:TOUCH@63,88;2553-2556:A;2677-2680:A;2801-2804:A;3015-3018:A;"
    "3169-3172:TOUCH@148,44;3293-3296:TOUCH@148,44;3417-3420:TOUCH@198,83;3821-3824:A;4225-4228:A;4829-4832:A;"
    "5735-5738:A;5889-5892:A;6043-6046:A;6197-6200:A;6351-6354:A;6505-6508:A;6659-6662:TOUCH@128,96;"
    "6964-6966:TOUCH@128,96;6972-6973:A;6990-6991:A;7003-7004:A;7016-7017:A;7029-7030:A;7054-7056:TOUCH@128,96;"
    "7085-7086:A;7206-7207:A;7327-7328:A;7448-7449:A;7532-7534:TOUCH@228,170;7600-7602:TOUCH@228,170;"
    "7668-7670:TOUCH@228,170;7736-7738:TOUCH@228,170;7804-7806:TOUCH@228,170;7872-7874:TOUCH@228,170;"
    "7940-7942:TOUCH@228,170;8008-8009:A;8129-8130:A;8250-8251:A;8354-8356:TOUCH@72,170;")
# Then: A (kick-off pass), up held (the holder runs), L on the duel that follows.
MATCH_BUTTONS = "8410-8412:A;8520-8580:UP;8650-8652:L;"
BALL = 0x020C4E80
MATCH_SAVE = os.environ.get("IE1_MATCH_SAVE", "")


@unittest.skipUnless(EXE.exists() and (GAME / "ie1.pak").exists() and MATCH_SAVE and Path(MATCH_SAVE).is_file()
                     and shutil.which("cmake") and os.name != "nt", "IE1_MATCH_SAVE (a local test save) or the game missing")
class Ie1MatchButtonsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        built = build_examples(tmp / "build")
        cls.runs = {}
        for name, mods in (("with", ("sans-tactile-matchs",)), ("without", ())):
            data = tmp / name
            shutil.copytree(built, data / "mods")
            save = tmp / f"{name}.sav"
            shutil.copyfile(MATCH_SAVE, save)
            cls.runs[name] = run_game(data, mods, 8700, ROUTE_TO_KICKOFF + MATCH_BUTTONS, save=save,
                                      env={"NTR_PEEK": f"{BALL:X}:8"})

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_buttons_play_the_match(self):
        out, ball = self.runs["with"]
        self.assertIn("pre hook on ov001:0x02106f64", out)
        self.assertRegex(out, r"f84\d\d A: pass 1->10")
        self.assertRegex(out, r"f85\d\d D-pad: 10 runs \+0,-48")
        self.assertRegex(out, r"command at 55,176 \(state 11\)")  # the duel
        self.assertNotEqual(ball[8405], ball[8440])  # the kick-off was taken

    def test_kickoff_waits_without_the_mod(self):
        ball = self.runs["without"][1]
        self.assertEqual(ball[8405], ball[8440])


if __name__ == "__main__":
    unittest.main()
