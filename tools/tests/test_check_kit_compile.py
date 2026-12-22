"""tools/check_kit_compile.py: the flags of the launcher and the sources it reads (roadmap 2.7.d)."""
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_kit_compile  # noqa: E402


class CheckKitCompileTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.kit = Path(tmp.name)
        for name in ("runtime/b.cpp", "runtime/a.cpp", "runtime/a.h", "ui/ui.cpp", "imgui/imgui.cpp"):
            (self.kit / name).parent.mkdir(exist_ok=True)
            (self.kit / name).write_text("", encoding="utf-8")

    def test_sources(self):
        names = [f.relative_to(self.kit).as_posix() for f in check_kit_compile.sources(self.kit)]
        self.assertEqual(names, ["runtime/a.cpp", "runtime/b.cpp", "ui/ui.cpp", "imgui/imgui.cpp"])

    def test_command_names_the_game(self):
        args = check_kit_compile.command(Path("clang++"), self.kit, "ie1", self.kit / "runtime/a.cpp")
        self.assertIn('-DNTR_GAME_HEADER="game_ie1.h"', args)
        self.assertIn("-std=c++20", args)
        self.assertIn("-fsyntax-only", args)

    def test_the_build_runs_it(self):
        workflow = (ROOT / ".github/workflows/build.yml").read_text(encoding="utf-8")
        self.assertIn("tools/check_kit_compile.py build/release/ie-recomp-kit-*-windows.zip", workflow)


if __name__ == "__main__":
    unittest.main()
