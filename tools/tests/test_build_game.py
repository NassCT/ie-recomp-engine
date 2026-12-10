"""Tests for tools/build.py's per-game command list (--game)."""

import unittest

import build

ROOT = build.ROOT


def find(cmds, *prefix):
    """The first command that starts with the given words."""
    prefix = [str(p) for p in prefix]
    for cmd in cmds:
        if cmd[:len(prefix)] == prefix:
            return cmd
    raise AssertionError(f"no command starts with {prefix}: {cmds}")


class BuildCommandsTest(unittest.TestCase):
    def test_default_game_is_ie2fr(self):
        self.assertEqual(build.DEFAULT_GAME, "ie2fr")
        cmds = build.build_commands(build.DEFAULT_GAME, windows_host=False)
        configure = find(cmds, "cmake", "-S", ROOT, "-B", ROOT / "build" / "cmake-rel-ie2fr")
        self.assertNotIn("Ninja", configure)
        # The game's target is its file name (game/CMakeLists.txt): ie2.
        self.assertEqual(cmds[-1][3:6], ["--target", "ie2", "-j"])

    def test_every_game_has_its_own_folders(self):
        self.assertEqual(build.per_game("cmake-rel", "ie2fr"), ROOT / "build" / "cmake-rel-ie2fr")
        self.assertEqual(build.per_game("recomp", "other"), ROOT / "build" / "recomp-other")

    def test_game_passed_to_cmake(self):
        cmds = build.build_commands("ie2fr", windows_host=False)
        configure = find(cmds, "cmake", "-S", ROOT, "-B", ROOT / "build" / "cmake-rel-ie2fr")
        self.assertIn("-DNTR_GAME=ie2fr", configure)
        self.assertIn("-DNTR_GENERATED_DIR=" + str(ROOT / "build" / "recomp-ie2fr" / "gen"), configure)
        manifest = find(cmds, build.sys.executable, "-I", ROOT / "tools" / "analyze.py")
        self.assertEqual(manifest[-3:], ["--game", "ie2fr", "manifest"])

    def test_manifest_ignores_ntr_game_env(self):
        # analyze.py falls back to NTR_GAME: build.py must say which game it builds.
        import os
        from unittest import mock
        with mock.patch.dict(os.environ, {"NTR_GAME": "xyz"}):
            cmds = build.build_commands("ie2fr", windows_host=False)
        manifest = find(cmds, build.sys.executable, "-I", ROOT / "tools" / "analyze.py")
        self.assertEqual(manifest[-3:], ["--game", "ie2fr", "manifest"])

    def test_release_manifest_is_the_given_game(self):
        # The game is release.py's --game (ie2fr unless told otherwise), never NTR_GAME.
        source = (ROOT / "tools" / "release.py").read_text(encoding="utf-8")
        self.assertIn('ap.add_argument("--game", default=DEFAULT_GAME', source)
        self.assertIn('"analyze.py", "--game", game, "manifest"', source.replace('ROOT / "tools" / ', ""))
        self.assertNotIn("NTR_GAME\"", source.replace('"-DNTR_GAME="', ""))

    def test_windows_host_picks_ninja_clang(self):
        configure = find(build.build_commands("ie2fr", windows_host=True),
                         "cmake", "-S", ROOT, "-B", ROOT / "build" / "cmake-rel-ie2fr")
        self.assertEqual(configure[configure.index("-G") + 1], "Ninja")
        self.assertIn("-DCMAKE_CXX_COMPILER=clang++", configure)
        self.assertIn("-DCMAKE_C_COMPILER=clang", configure)
        # As cmake/toolchains/llvm-mingw-x86_64.cmake: libc++ and libunwind linked in, or the
        # executable exits with 0xC0000135 (libc++.dll not found).
        self.assertIn("-DCMAKE_EXE_LINKER_FLAGS=-static", configure)

    def test_recomp_output_per_game(self):
        cmds = build.build_commands("ie2fr", windows_host=False)
        recomp = find(cmds, ROOT / "build" / "cmake-rel-ie2fr" / "recompiler" / "ntr-recomp")
        self.assertEqual(recomp[1:], [str(ROOT / "build" / "recomp-ie2fr" / "manifest.tsv"),
                                      str(ROOT / "build" / "recomp-ie2fr" / "gen")])


class SdlDllTest(unittest.TestCase):
    def make_build(self, tmp):
        from pathlib import Path
        dll = Path(tmp) / "_deps" / "sdl3_mingw-src" / "x86_64-w64-mingw32" / "bin" / "SDL3.dll"
        dll.parent.mkdir(parents=True)
        dll.write_bytes(b"")
        return Path(tmp), dll

    def test_windows_executable_ships_sdl3_dll(self):
        # A native Windows build needs SDL3.dll next to ie2.exe too, or it exits with 0xC0000135.
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            game_build, dll = self.make_build(tmp)
            self.assertEqual(build.sdl_dlls(game_build, windows_exe=True), [dll])

    def test_no_dll_for_other_platforms(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            game_build, _ = self.make_build(tmp)
            self.assertEqual(build.sdl_dlls(game_build, windows_exe=False), [])


if __name__ == "__main__":
    unittest.main()
