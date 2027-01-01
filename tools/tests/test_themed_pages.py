#!/usr/bin/env python3
"""The pages of the "Modern" menus in the four looks of [video] theme (runtime/ui/themed_*.h, docs/features/NATIVE-SCREENS.md):
each page is listed, asks for its look and gives the same areas as the page it stands for; drawn offscreen when ntr-ui is built."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
UI = ROOT / "runtime" / "ui"
# page -> (where its look is drawn, the start of its areas, areas the DS's screen has no answer to)
PAGES = {"equipment": ("themed_equipment.h", "kEquip", {"kEquipBest", "kEquipYes", "kEquipNo"}), "techniques": ("themed_techniques.h", "kTech", set()),
         "formation": ("themed_formation.h", "kForm", set()), "shop": ("themed_shop.h", "kShop", set()),
         "save": ("themed_save.h", "kSave", set()), "blog": ("themed_infos.h", "kBlog", set()),
         "records": ("themed_infos.h", "kRecords", set()), "help": ("themed_help.h", "kHelp", set()),
         "index": ("themed_index.h", "kIndex", set()), "binder": ("themed_index.h", "kBinder", set()),
         "shirts": ("themed_shirts.h", "kShirts", set()),
         "tally": ("themed_tally.h", "kTally", set()), "travel": ("themed_travel.h", "kTravel", set()),
         "name": ("themed_name.h", "kName", set()), "join": ("themed_join.h", "kJoin", set()),
         "train": ("themed_train.h", "kTrain", set()), "osaka": ("themed_train.h", "kOsaka", set()),
         "pass": ("themed_pass.h", "kPass", set()), "scout": ("themed_scout.h", "kScout", set()),
         "search": ("themed_scout.h", "kSearch", set()), "relations": ("themed_relations.h", "kRelations", set()),
         "friendly": ("themed_friendly.h", "kFriendly", set()), "bracket": ("themed_friendly.h", "kBracket", set()),
         "gallery": ("themed_gallery.h", "kGallery", set())}
OVER_THE_SCENE = {"shirts", "travel", "name", "join", "osaka", "friendly", "gallery"}  # the cartridge's scene goes on under it: not in the list of those that take a scene's place
SHARED = {"kFormPick", "kFormOver", "kFormDrag", "kFormDrop", "kFormLetGo",  # form_drag, one function for both
          "kRelationsNode"}  # relations_tree, too


def text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


class ThemedPagesTest(unittest.TestCase):
    def test_each_page_is_wired(self):
        listed = re.search(r"kThemed\[\] = \{([^}]*)\}", text(ROOT / "runtime/src/native_game.cpp")).group(1)
        ui = text(UI / "ui.cpp")
        for page, (header, _, _) in PAGES.items():
            with self.subTest(page):
                if page not in OVER_THE_SCENE:
                    self.assertIn(f"&k{page.capitalize()}Page", listed)
                self.assertIn("v.theme = theme_on();", text(ROOT / f"runtime/src/native_{page}.cpp"))
                self.assertIn("PageTheme theme = PageTheme::None;", text(ROOT / f"runtime/include/ntr/native_{page}.h"))
                self.assertIn(f"if (v.theme != PageTheme::None) return themed_{page}_page(", text(UI / f"{page}_page.h"))
                self.assertIn(f"themed_{page}_page(", text(UI / header))
                self.assertIn(f'#include "{header}"', ui)

    def test_the_record_of_the_wireless_games(self):
        """It has no page without the themes: there the menu says it all, and its DS screen stays for what else opens it."""
        listed = re.search(r"kThemed\[\] = \{([^}]*)\}", text(ROOT / "runtime/src/native_game.cpp")).group(1)
        source = text(ROOT / "runtime/src/native_results.cpp")
        self.assertIn("&kResultsPage", listed)
        self.assertIn("return theme_on() != PageTheme::None && second_scene_now() == kMenuTop;", source)
        self.assertIn("v.theme = theme_on();", source)
        self.assertIn("int results_page(", text(UI / "themed_tally.h"))

    def test_screens_asked_for_alone(self):
        """The game asks for these on one screen only and leaves the other as it is: a page of two would wait for ever."""
        for page in ("tally", "results"):
            self.assertIn("frame, forget, off, true};", text(ROOT / f"runtime/src/native_{page}.cpp"))

    def test_same_areas_as_the_page_it_stands_for(self):
        for page, (header, start, without) in PAGES.items():
            areas = {a for a in re.findall(rf"\b({start}[A-Z]\w*) = -?\d+", text(ROOT / f"runtime/include/ntr/native_{page}.h"))
                     if not a.endswith(("Width", "Height", "Wide", "High", "Near", "Rows", "Sections"))}
            used = lambda source: {a for a in areas if re.search(rf"\b{a}\b", source)}
            with self.subTest(page):
                self.assertTrue(areas)
                self.assertEqual(used(text(UI / f"{page}_page.h")) - without - SHARED, used(text(UI / header)) - SHARED)
                self.assertFalse(used(text(UI / header)) & without, "more than the DS's screen offers")

    def test_drawn_and_clicked(self):
        compiler = next((c for c in ("c++", "g++", "clang++") if shutil.which(c)), None)
        if not compiler:
            self.skipTest("no C++ compiler")
        build = next((d for d in sorted((ROOT / "build").glob("cmake-*")) if all((d / "runtime" / f"libntr-{l}.a").exists() for l in ("ui", "common"))),
                     None) if (ROOT / "build").exists() else None
        if not build:
            self.skipTest("no built libntr-ui.a under build/cmake-*")
        built = min((build / "runtime" / f"libntr-{lib}.a").stat().st_mtime for lib in ("ui", "common"))
        newer = [p.name for d in ("runtime/include/ntr", "runtime/ui") for p in (ROOT / d).glob("*.[hc]*") if p.stat().st_mtime > built]
        if newer:
            self.skipTest(f"{build.name} is older than {newer[0]}: rebuild ntr-ui and ntr-common")
        prefixes = [Path(p) for p in os.environ.get("CMAKE_PREFIX_PATH", "").split(os.pathsep) if p]
        sdl = next((p for p in (*prefixes, Path.home() / ".local" / "sdl3", Path.home() / "sdl3", Path("/usr/local"), Path("/usr"))
                    if (p / "include" / "SDL3" / "SDL.h").exists()), None)
        if not sdl:
            self.skipTest("SDL3 headers not installed")
        imgui = next((p for p in (build / "_deps" / "imgui-src", ROOT / "build" / "imgui-src") if (p / "imgui.h").exists()), None)
        if not imgui:
            self.skipTest("no Dear ImGui headers")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "themed_pages_test"
            res = subprocess.run([compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "runtime" / "include"),
                                  "-I", str(sdl / "include"), "-isystem", str(imgui), str(ROOT / "tools/tests/cpp/themed_pages_test.cpp"),
                                  str(build / "runtime" / "libntr-ui.a"), str(build / "runtime" / "libntr-common.a"),
                                  "-L", str(sdl / "lib"), f"-Wl,-rpath,{sdl / 'lib'}", "-lSDL3", "-o", str(exe)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stderr)
            run = subprocess.run([str(exe), str(Path(tmp) / "test.ini")], env=dict(os.environ, SDL_VIDEO_DRIVER="offscreen"),
                                 capture_output=True, text=True, timeout=900)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
