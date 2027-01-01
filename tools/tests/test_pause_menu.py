"""The pause menu (runtime/ui/ui.cpp): every page opens and draws something of its own.

NTR_MENU_SHOT opens the menu over the title screen and saves it as a PNG; NTR_UI_PAGE picks the
page (states-load and states-delete: the Savestates page with the confirmation of loading or
erasing slot 1, saved at frame 250 by NTR_STATE_SAVE); NTR_UI_SCROLL scrolls it (the touch screen
section of the gamepad's controls). Checked: each page is written, differs from the others, and
the window is not left empty.
Then, in a window on Xvfb, with xdotool's keys: Esc opens the menu on the confirmation, Enter
confirms (the default button), and the slot is loaded, or erased with its picture.
Then the whole menu with a gamepad (SDL's virtual gamepad, NTR_VIRTUAL_PAD with presses counted
in frames of the menu): the D-pad moves, left/right change a value, A/Cross confirms, B/Circle
closes, RB goes to the next page with the focus on its first item; a PlayStation and an Xbox pad.
Last, the outline of Restart and Quit is whole in small windows, its bottom edge included, and the
yellow focus outline keeps its width where its slanted side meets its bottom (bottom left).
Integration test: skipped without build/cmake-rel-ie2fr/game/ie2(.exe), its ie2firestorm.pak or
SDL's offscreen video driver (Xvfb and xdotool for the second part). About ten seconds a page.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_ie2_mouse import WINDOW_TOOLS, play_in_window
from .test_ie2_newgame import EXE, GAME

PAGES = ["states", "states-load", "states-delete", "achievements", "display", "sound", "controls",
         "controls-gamepad", "controls-gamepad@50", "game", "accessibility", "mods"]


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class PauseMenuTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.shots = {}
        for page in PAGES:
            out = tmp / f"{page}.png"
            name, _, scroll = page.partition("@")
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                       NTR_CONFIG=str(tmp / "test.ini"), NTR_UI_PAGE=name, NTR_MENU_SHOT=f"300:{out}",
                       NTR_STATE_SAVE="250")
            if scroll:
                env["NTR_UI_SCROLL"] = scroll
            subprocess.run([str(EXE)], capture_output=True, env=env, timeout=300, cwd=GAME)
            cls.shots[page] = out.read_bytes() if out.exists() else b""

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_every_page_is_drawn(self):
        for page, data in self.shots.items():
            self.assertTrue(data.startswith(b"\x89PNG"), f"{page}: no picture")
            self.assertGreater(len(data), 20000, f"{page}: nearly empty")

    def test_pages_differ(self):
        seen = {}
        for page, data in self.shots.items():
            self.assertNotIn(data, seen, f"{page} looks like {seen.get(data)}")
            seen[data] = page


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(WINDOW_TOOLS, "needs Linux, Xvfb and xdotool")
class PauseMenuConfirmTest(unittest.TestCase):
    """Loading and erasing a savestate from the menu, each after its confirmation."""

    def confirm(self, page: str, close: bool) -> tuple[list, Path]:
        tmp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        log = []
        # Esc at frame 400 opens the menu (on the confirmation, NTR_UI_PAGE); Enter confirms it,
        # then, with `close`, Esc resumes (erasing keeps the menu open; loading closes it).
        def keys(window):
            press = lambda key: ["keydown", key, "sleep", "0.15", "keyup", key, "sleep", "1.5"]
            # Right shows the menu's focus (on the confirmation's own button, the rightmost one).
            return ["windowfocus", "--sync", window, *press("Escape"), *press("Right"), *press("Return"),
                    *(press("Escape") if close else [])]
        code, done, _ = play_in_window(tmp, "", [(400, keys)], extra_env={
            "NTR_STATE_SAVE": "250", "NTR_UI_PAGE": page, "NTR_DATA_DIR": str(tmp), "NTR_EXIT_FRAME": "700"}, log=log)
        self.assertEqual(code, 0, "".join(log[-20:]))
        self.assertTrue(done, "".join(log[-20:]))
        return log, tmp / "savestates"

    def test_load_after_confirmation(self):
        log, states = self.confirm("states-load", False)
        self.assertTrue(any("[state] slot 1 saved" in line for line in log), "".join(log[-20:]))
        self.assertTrue(any("[state] slot 1 loaded" in line for line in log), "".join(log[-20:]))
        self.assertTrue(list(states.glob("*-slot1.state")))

    def test_erase_after_confirmation(self):
        log, states = self.confirm("states-delete", True)
        self.assertTrue(any("[state] slot 1 saved" in line for line in log), "".join(log[-20:]))
        self.assertTrue(any("[state] slot 1 deleted" in line for line in log), "".join(log[-20:]))
        self.assertFalse([p.name for p in states.glob("*slot1*")])
        self.assertFalse(any(re.search(r"slot 1 loaded", line) for line in log))


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class PauseMenuGamepadTest(unittest.TestCase):
    """The pause menu with a gamepad only (owner's Linux test: with a DualSense, LB / RB changed
    the page but the D-pad, Cross and Circle did nothing on it). The guide button opens the menu
    (the default [gamepad] menu binding); the settings it changes are read back from the file.
    Each press lasts one frame of the menu: held longer, ImGui's key repeat could add a step."""

    def play(self, page: str, pad: str) -> str:
        tmp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        ini = tmp / "test.ini"
        ini.write_text("[audio]\nvolume = 35\n")
        env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                   NTR_CONFIG=str(ini), NTR_UI_PAGE=page, NTR_EXIT_FRAME="500", NTR_VIRTUAL_PAD=pad,
                   NTR_LOG_FILE=str(tmp / "log.txt"))
        run = subprocess.run([str(EXE)], capture_output=True, env=env, timeout=300, cwd=GAME)
        log = (tmp / "log.txt").read_text(errors="replace")
        self.assertEqual(run.returncode, 0, log[-2000:])
        self.assertIn("pause menu opened", log)
        self.assertIn("game resumed", log)  # B / Circle closed it
        return ini.read_text()

    def test_view_and_menu_together(self):
        # Steam keeps the Xbox / PS / Home button: both orders open the menu, and both close it (pad_holds.h).
        for first, second in (("back", "start"), ("start", "back")):
            self.play("sound", f"xboxone,300-312:{first};302-312:{second};m30-36:{first};m32-36:{second}")

    def test_playstation_pad(self):
        # Sound page; right: from Resume into the page, on its first item (the mute button); Cross: on, Cross: off;
        # right: the volume; right, right, left: 40; Circle: back to the Sound tab; Circle: resume.
        text = self.play("sound", "ps5,300-300:guide;m20-20:dpright;m30-30:south;m36-36:south;m40-40:dpright;m50-50:dpright;"
                                  "m60-60:dpright;m70-70:dpleft;m100-100:east;m115-115:east")
        self.assertRegex(text, r"(?m)^volume = 40$")
        self.assertRegex(text, r"(?m)^mute = false$")

    def test_xbox_pad_and_next_page(self):
        # Display page; RB: the Sound page, focus on the mute button; down (Music, Effects, Sound quality; the greyed
        # rows are passed, Audio output comes with a save) to the last row: Mute in the background; A: on;
        # B: back to the Sound tab; B: back to the game.
        text = self.play("display", "xboxone,300-300:guide;m20-20:rightshoulder;m40-40:dpdown;m48-48:dpdown;"
                                    "m56-56:dpdown;m64-64:dpdown;m72-72:dpdown;m80-80:south;m92-92:east;m104-104:east")
        self.assertRegex(text, r"(?m)^mute = false$")
        self.assertRegex(text, r"(?m)^mute_unfocused = true$")

    def test_a_list(self):
        # Sound page, Sound quality (under Music and Effects): Cross opens the list, down and Cross take High quality; Cross and down
        # again, Circle: the list alone closes; Circle: the tab; Circle: resume.
        text = self.play("sound", "ps5,300-300:guide;m20-20:dpright;m28-28:dpdown;m36-36:dpdown;m44-44:dpdown;m52-52:south;"
                                  "m60-60:dpdown;m68-68:south;m76-76:south;m84-84:dpdown;m92-92:east;m104-104:east;m116-116:east")
        self.assertRegex(text, r"(?m)^native_sound = true$")

    def test_back_to_the_page_from_the_tabs(self):
        # Owner's test of 0.1.32: once back in the page names with left, right often did not go
        # into the page again (ImGui only takes items inside the move's cone, and the page's
        # items were far above or below the page name). Sound page: into the page (the mute button),
        # down to Sound quality (on the sliders above it, left changes the level), left: back to the Sound tab, down twice (another name, far from the
        # page's items); right: into the page again, on the mute button; right: the volume; right: 40; Circle -> tab;
        # Circle -> resume.
        text = self.play("sound", "ps5,300-300:guide;m20-20:dpright;m24-24:dpdown;m28-28:dpdown;m32-32:dpdown;m40-40:dpleft;m50-50:dpdown;"
                                  "m60-60:dpdown;m70-70:dpright;m76-76:dpright;m84-84:dpright;m100-100:east;m115-115:east")
        self.assertRegex(text, r"(?m)^volume = 40$")
        self.assertRegex(text, r"(?m)^mute_unfocused = false$")

    def test_back_button_returns_to_tabs_before_resuming(self):
        # 0.1.33: pressing B / Circle inside a page returns focus to the active sidebar tab
        # instead of closing the menu; from the sidebar tab, Right enters again and B resumes.
        text = self.play("sound", "ps5,300-300:guide;m20-20:dpright;m35-35:east;m50-50:dpright;"
                                  "m58-58:dpright;m66-66:dpright;m80-80:east;m95-95:east")
        self.assertRegex(text, r"(?m)^volume = 40$")


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class PauseMenuRestartTest(unittest.TestCase):
    """Restart, started by the launcher (owner's Linux test of 0.1.32): the game used to start
    itself again as a new process the launcher did not know (its music came back, no game log).
    With NTR_RESTART_EXIT_CODE it exits with that code instead, and the launcher starts it again
    (launcher: process.rs, Game::follow). Down from Resume to Restart, 9 times (past the eight pages); Cross opens its question, right goes to its confirmation, Cross
    confirms."""

    def test_restart_exits_with_the_launchers_code(self):
        downs = 9
        tmp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (tmp / "test.ini").write_text("[audio]\nvolume = 35\n")
        pad = "ps5,300-300:guide;" + ";".join(f"m{10 * i}-{10 * i}:dpdown" for i in range(1, downs + 1))
        pad += ";m130-130:south;m150-150:dpright;m170-170:south"
        env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=str(tmp),
                   NTR_CONFIG=str(tmp / "test.ini"), NTR_EXIT_FRAME="900", NTR_VIRTUAL_PAD=pad,
                   NTR_RESTART_EXIT_CODE="75", NTR_LOG_FILE=str(tmp / "log.txt"))
        run = subprocess.run([str(EXE)], capture_output=True, env=env, timeout=300, cwd=GAME)
        log = (tmp / "log.txt").read_text(errors="replace")
        self.assertIn("restarted from the menu", log, log[-2000:])
        self.assertEqual(run.returncode, 75, log[-2000:])


def edge_evenness(png: Path) -> float:
    """Along the slanted left edge of Restart (bottom left of the menu), the brightest pixel of
    each row above the background: the weakest row over the strongest (1 = even; a 1 px stroke
    that breaks up into dashes on slanted sides gives about 0.55)."""
    from PIL import Image
    im = Image.open(png).convert("RGB")
    w, h = im.size
    x0, x1, y0, y1 = int(w * 0.08), int(w * 0.18), int(h * 0.80), int(h * 0.88)
    g = lambda x, y: im.getpixel((x, y))[1]
    bg = sorted(g(x, y0 + 2) for x in range(x0, x1))[(x1 - x0) // 2]
    lit = [y for y in range(y0, y1) if max(g(x, y) for x in range(x0, x1)) - bg > 8]
    runs = [[lit[0]]]
    for y in lit[1:]:
        runs[-1].append(y) if y == runs[-1][-1] + 1 else runs.append([y])
    button = max(runs, key=len)
    mid = button[len(button) // 2]
    edge = next(x for x in range(x0, x1) if g(x, mid) - bg > 8)
    peaks = []
    for y in button[len(button) // 5:-len(button) // 5]:
        ex = int(edge + (mid - y) * 0.3249)  # kSkew
        peaks.append(max(g(x, y) for x in range(ex - 2, ex + 3)) - bg)
    return min(peaks) / max(peaks)


def bottom_edge(png: Path) -> float:
    """The Quit button (the red one, bottom left): how strong its outline's bottom edge is,
    against its top edge (1 = the same; 0 = cut off, as the left column's clipping did in
    windows such as 1280x720). Per row, the median green of its red pixels (the text left out)."""
    from PIL import Image
    im = Image.open(png).convert("RGB")
    w, h = im.size
    px = im.load()
    rows = {}
    for y in range(int(h * 0.6), h):
        for x in range(int(w * 0.45)):
            r, g, b = px[x, y]
            # Red only: the selected tab's orange accent and the page's yellow section titles
            # (g about 210) now reach this low (Photo page, SPEEDRUN section) and joined runs.
            if r > 70 and r > g + 40 and r > b + 30 and g < 0.6 * r:
                rows.setdefault(y, []).append(g)
    ys = sorted(rows)
    runs = [[ys[0]]]
    for y in ys[1:]:
        runs[-1].append(y) if y == runs[-1][-1] + 1 else runs.append([y])
    button = max(runs, key=len)
    med = [sorted(rows[y])[len(rows[y]) // 2] for y in button]
    mid = sorted(med)[len(med) // 2]
    return (max(med[-3:]) - mid) / max(1, max(med[:3]) - mid)


def focus_bend(png: Path) -> float:
    """The yellow focus outline around Savestates (left column): per row, its left side's ink
    (yellow coverage summed over 12 px from its leftmost lit pixel). Returned: the weakest row of
    the bottom-left bend, from the side's middle down to the bottom edge, over the straight side's
    median (1 = as wide; about 0.1 when the column's clip rect cut the corner off, 0.1.32)."""
    from PIL import Image
    im = Image.open(png).convert("RGB")
    w, h = im.size
    px = im.load()
    x0, x1, y0, y1 = int(w * 0.05), int(w * 0.30), int(h * 0.27), int(h * 0.40)

    def cov(x, y):
        r, g, b = px[x, y]
        return max(0.0, min(r, g) - b - 40) / 160.0  # the yellow: about 1; the dark blue: 0

    rows = {y: [cov(x, y) for x in range(x0, x1)] for y in range(y0, y1)}
    lit = [y for y in rows if max(rows[y]) > 0.5]
    runs = [[lit[0]]]
    for y in lit[1:]:
        runs[-1].append(y) if y == runs[-1][-1] + 1 else runs.append([y])
    ring = max(runs, key=len)  # the outline, not the GAME label above it

    def left(y):
        r = rows[y]
        i = next(i for i, c in enumerate(r) if c > 0.05)
        return sum(r[i:i + 12])

    width = {y: left(y) for y in ring}
    side = sorted(width[y] for y in ring[len(ring) // 4:len(ring) // 2])
    ref = side[len(side) // 2]
    bend = [y for y in ring[len(ring) // 2:] if width[y] < 3 * ref]
    return min(width[y] for y in bend) / ref


@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
@unittest.skipUnless(shutil.which("xvfb-run"), "needs xvfb-run (SDL's offscreen screen is only 1024x768)")
class PauseMenuOutlineTest(unittest.TestCase):
    """The thin edges of the slanted buttons stay continuous in small windows (they looked
    dashed: a 1 px stroke falls on one pixel or across two at half strength, row by row)."""

    def shot(self, size: str, tmp: str) -> Path:
        out = Path(tmp) / "menu.png"
        env = dict(os.environ, NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=tmp, NTR_CONFIG=str(Path(tmp) / "test.ini"),
                   NTR_UI_PAGE="game", NTR_WINDOW_SIZE=size, NTR_MENU_SHOT=f"120:{out}")
        (Path(tmp) / "test.ini").write_text("[video]\nfullscreen = false\n")
        subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 2000x1200x24", str(EXE)], capture_output=True, env=env,
                       timeout=300, cwd=GAME)
        self.assertTrue(out.exists(), f"{size}: no picture")
        return out

    def test_bottom_edge_is_whole(self):
        from importlib.util import find_spec
        if find_spec("PIL") is None:
            self.skipTest("needs Pillow")
        for size in ("1280x720", "1152x648", "1000x600"):
            with tempfile.TemporaryDirectory() as tmp:
                self.assertGreater(bottom_edge(self.shot(size, tmp)), 0.7, size)

    def test_slanted_edges_are_even(self):
        from importlib.util import find_spec
        if find_spec("PIL") is None:
            self.skipTest("needs Pillow")
        for size in ("1366x768", "1920x1080"):
            with tempfile.TemporaryDirectory() as tmp:
                out = self.shot(size, tmp)
                self.assertGreater(edge_evenness(out), 0.8, size)

@unittest.skipUnless(EXE.exists() and (GAME / "ie2firestorm.pak").exists(), f"{EXE} or its ie2firestorm.pak missing")
class PauseMenuFocusOutlineTest(unittest.TestCase):
    """The yellow focus outline (gamepad: down from Resume, on Savestates) keeps its width at its
    bottom-left bend: the slant moves that corner past the left column's edge, whose clip rect
    cut it (« bitten » corner, owner's test of 0.1.32), and the stroke is a ring of even width."""

    def test_bottom_left_bend_is_whole(self):
        from importlib.util import find_spec
        if find_spec("PIL") is None:
            self.skipTest("needs Pillow")
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "menu.png"
            (Path(tmp) / "test.ini").write_text("[video]\nfullscreen = false\n")
            env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", NTR_FAST="1", NTR_MUTE="1", NTR_DATA_DIR=tmp,
                       NTR_CONFIG=str(Path(tmp) / "test.ini"), NTR_UI_PAGE="game", NTR_MENU_SHOT=f"120:{out}",
                       NTR_MENU_SHOT_AFTER="40", NTR_VIRTUAL_PAD="ps5,m10-10:dpdown")
            subprocess.run([str(EXE)], capture_output=True, env=env, timeout=300, cwd=GAME)
            self.assertTrue(out.exists(), "no picture")
            self.assertGreater(focus_bend(out), 0.6)


class PauseMenuNavCppTest(unittest.TestCase):
    """Offscreen SDL3 + Dear ImGui test of ui::pause_menu() gamepad navigation (roadmap 2.5.b):
    B / Circle returns from a page to the active sidebar tab (and resumes from the sidebar),
    Left reliably exits a page when no same-row item sits to the left, empty pages fall back
    to their tab, and confirmation popups consume B without closing the menu."""

    def test_gamepad_navigation_in_ui(self):
        root = Path(__file__).resolve().parents[2]
        compiler = next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)
        if not compiler:
            self.skipTest("no C++ compiler")
        # Locate a built libntr-ui.a + libntr-common.a and SDL3 headers/libs if present.
        build = next((d for d in sorted((root / "build").glob("cmake-*"))
                      if (d / "runtime" / "libntr-ui.a").exists() and (d / "runtime" / "libntr-common.a").exists()),
                     None) if (root / "build").exists() else None
        if not build:
            self.skipTest("no built libntr-ui.a under build/cmake-*")
        # An old library with today's headers crashes instead of testing anything.
        sources = [p for d in ("runtime/include/ntr", "runtime/ui") for p in (root / d).glob("*.[hc]*")]
        built = min((build / "runtime" / f"libntr-{lib}.a").stat().st_mtime for lib in ("ui", "common"))
        newer = [p.name for p in sources if p.stat().st_mtime > built]
        if newer:
            self.skipTest(f"{build.name} is older than {newer[0]}: rebuild ntr-ui and ntr-common")
        sdl_prefix = next((p for p in (Path.home() / ".local" / "sdl3", Path.home() / "sdl3", Path("/usr/local"), Path("/usr"))
                           if (p / "include" / "SDL3" / "SDL.h").exists()), None)
        if not sdl_prefix:
            self.skipTest("SDL3 headers not installed")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("pause_menu_nav_test.exe" if os.name == "nt" else "pause_menu_nav_test")
            lib_dir = sdl_prefix / "lib"
            cmd = [compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                   "-I", str(root / "runtime" / "include"), "-I", str(sdl_prefix / "include"),
                   "-isystem", str(build / "_deps" / "imgui-src"),
                   str(root / "tools" / "tests" / "cpp" / "pause_menu_nav_test.cpp"),
                   str(build / "runtime" / "libntr-ui.a"), str(build / "runtime" / "libntr-common.a"),
                   "-L", str(lib_dir), f"-Wl,-rpath,{lib_dir}", "-lSDL3", "-o", str(exe)]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stderr)
            run = subprocess.run([str(exe), str(Path(tmp) / "test.ini")],
                                 env=dict(os.environ, SDL_VIDEO_DRIVER="offscreen"),
                                 capture_output=True, text=True, timeout=180)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


class TextLinesTest(unittest.TestCase):
    """The lines of the menus' texts (runtime/ui/text_lines.h): French signs, Japanese without spaces."""

    def test_lines(self):
        root = Path(__file__).resolve().parents[2]
        compiler = next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)
        if not compiler:
            self.skipTest("no C++ compiler")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "text_lines_test.exe"
            res = subprocess.run([compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(root / "runtime" / "ui"),
                                  str(root / "tools" / "tests" / "cpp" / "text_lines_test.cpp"), "-o", str(exe)],
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class DsControlsDiagramTest(unittest.TestCase):
    """Pure geometry tests for the Nintendo DS controls diagram (runtime/ui/ds_diagram.h):
    all 12 DS buttons covered, zero hotspot/badge/shell overlaps, orthogonal leader lines
    clearing both screens, and automatic hiding on narrow windows and Android."""

    def test_ds_diagram_geometry(self):
        root = Path(__file__).resolve().parents[2]
        compiler = next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)
        if not compiler:
            self.skipTest("no C++ compiler")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("ds_diagram_test.exe" if os.name == "nt" else "ds_diagram_test")
            cmd = [compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                   "-I", str(root / "runtime" / "ui"),
                   str(root / "tools" / "tests" / "cpp" / "ds_diagram_test.cpp"),
                   "-o", str(exe)]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
