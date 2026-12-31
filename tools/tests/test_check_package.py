"""tools/check_package.py: a kit with game data or game code is refused (roadmap 2.7.d)."""
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from check_package import _zip_entry_names, problems, problems_in  # noqa: E402

GOOD = ["ie-recomp-kit/version.txt", "ie-recomp-kit/bin/ntr-recomp.exe", "ie-recomp-kit/bin/dsd.exe",
        "ie-recomp-kit/SDL3.dll", "ie-recomp-kit/runtime/host.cpp", "ie-recomp-kit/achievements/icon.png",
        "ie-recomp-kit/games/ie1/achievements/icons/a.png", "ie-recomp-kit/games/ie1/manifest.tsv"]


def _write_raw_entries(z: zipfile.ZipFile, names) -> None:
    for name in names:
        zi = zipfile.ZipInfo("x")
        zi.filename = name
        z.writestr(zi, b"x")


class CheckPackageTest(unittest.TestCase):
    def check(self, names):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "p.zip"
            with zipfile.ZipFile(path, "w") as z:
                _write_raw_entries(z, names)
            return problems(str(path))

    def test_good_package(self):
        self.assertEqual(self.check(GOOD), [])

    def test_game_data_refused(self):
        for bad in ("ie-recomp-kit/ie2.nds", "ie-recomp-kit/boej.pak", "ie-recomp-kit/saves/a.sav",
                    "ie-recomp-kit/shot.png", "ie-recomp-kit/gen/funcs.h",
                    "ie-recomp-kit/c/registry.c", "ie-recomp-kit/c/registry.cpp", "ie-recomp-kit/boej.exe",
                    "ie-recomp-kit/savestates/boej-slot1.state", "ie-recomp-kit/ie2.exe", "ie-recomp-kit/ie2",
                    "ie-recomp-kit/ie2.pak", "ie-recomp-kit/ie1.exe", "ie-recomp-kit/games/ie1/shot.png",
                    "ie-recomp-kit/games/ie1/ie1.pak", "ie-recomp-kit/ie2firestorm.iemod",
                    "ie-recomp-kit/libie1.so", "ie-recomp-kit/libie2.so", "ie-recomp-kit/libmain.so"):
            with self.subTest(bad):
                self.assertTrue(self.check(GOOD + [bad]))

    def test_one_top_folder(self):
        self.assertTrue(self.check(GOOD + ["other/readme.txt"]))

    def test_tools_needed(self):
        """ntr-recomp and dsd must be in the kit."""
        for tool in ("ntr-recomp", "dsd"):
            with self.subTest(tool):
                self.assertTrue(self.check([n for n in GOOD if tool not in n]))

    def test_windows_normalized_orig_filename_refused(self):
        """Backslash paths sanitized by Windows ZipInfo.__init__ are still refused via orig_filename."""
        class _FakeZip:
            def __init__(self, infos):
                self._infos = infos

            def infolist(self):
                return self._infos

        infos = [zipfile.ZipInfo(name) for name in GOOD]
        evil = zipfile.ZipInfo("ie-recomp-kit/sub/evil.txt")
        evil.orig_filename = "ie-recomp-kit/sub\\evil.txt"
        infos.append(evil)
        errs = problems_in(_zip_entry_names(_FakeZip(infos)))
        self.assertTrue(any("unsafe path" in err for err in errs), errs)


GOOD_ANDROID_OUTER = [
    "ie-recomp-kit/version.txt",
    "ie-recomp-kit/android/ndk.txt",
    "ie-recomp-kit/android/ndk-license.txt",
    "ie-recomp-kit/android/sdl3/include/SDL3/SDL.h",
    "ie-recomp-kit/android/sdl3/lib/libSDL3.so",
    "ie-recomp-kit/licenses/SDL3.txt",
]
GOOD_RUNTIME_APK = [
    "AndroidManifest.xml",
    "classes.dex",
    "resources.arsc",
    "res/mipmap-xxxhdpi/ic_launcher.png",
    "lib/arm64-v8a/libSDL3.so",
    "lib/arm64-v8a/libie_recomp_host.so",
]


class AndroidCheckPackageTest(unittest.TestCase):
    def check_android(self, outer, apk_entries=GOOD_RUNTIME_APK, *, include_apk=True):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            apk_path = tmp_path / "runtime.apk"
            with zipfile.ZipFile(apk_path, "w") as apk:
                _write_raw_entries(apk, apk_entries)
            kit_path = tmp_path / "ie-recomp-kit-0.1.62-android.zip"
            with zipfile.ZipFile(kit_path, "w") as kit:
                _write_raw_entries(kit, outer)
                if include_apk:
                    kit.writestr("ie-recomp-kit/android/runtime.apk", apk_path.read_bytes())
            return problems(str(kit_path), android=True)

    def test_good_android_addon(self):
        self.assertEqual(self.check_android(GOOD_ANDROID_OUTER), [])
        host = "lib/arm64-v8a/libie_recomp_3ds_host.so"
        self.assertEqual(self.check_android(GOOD_ANDROID_OUTER, GOOD_RUNTIME_APK + [host]), [])
        for bad in ("lib/arm64-v8a/libie3_eur.so", "lib/arm64-v8a/ie3_eur.so",
                    "assets/libie_recomp_3ds_host.so"):
            with self.subTest(bad=bad):
                self.assertTrue(self.check_android(GOOD_ANDROID_OUTER, GOOD_RUNTIME_APK + [bad]))

    def test_outer_game_data_refused(self):
        for bad in ("ie-recomp-kit/ie2.nds", "ie-recomp-kit/ie2firestorm.pak", "ie-recomp-kit/ie2firestorm.iemod",
                    "ie-recomp-kit/android/libmain.so", "ie-recomp-kit/android/libie2.so", "ie-recomp-kit/gen/funcs.h"):
            with self.subTest(bad):
                self.assertTrue(self.check_android(GOOD_ANDROID_OUTER + [bad]))

    def test_apk_game_data_refused(self):
        for bad in ("assets/game/ie2firestorm.pak", "lib/arm64-v8a/libmain.so", "lib/arm64-v8a/libie1.so",
                    "lib/arm64-v8a/libie2.so", "assets/ie1.iemod", "assets/shot.png", "gen/funcs.h"):
            with self.subTest(bad):
                self.assertTrue(self.check_android(GOOD_ANDROID_OUTER, GOOD_RUNTIME_APK + [bad]))

    def test_required_entries_enforced(self):
        self.assertTrue(self.check_android(GOOD_ANDROID_OUTER, include_apk=False))
        for needed in ("android/ndk.txt", "android/ndk-license.txt", "android/sdl3/lib/libSDL3.so"):
            with self.subTest(needed):
                self.assertTrue(self.check_android([n for n in GOOD_ANDROID_OUTER if not n.endswith(needed)]))
        for needed in ("AndroidManifest.xml", "classes.dex", "lib/arm64-v8a/libSDL3.so",
                       "lib/arm64-v8a/libie_recomp_host.so"):
            with self.subTest(needed):
                self.assertTrue(self.check_android(GOOD_ANDROID_OUTER, [n for n in GOOD_RUNTIME_APK if n != needed]))

    def test_unsafe_paths_refused(self):
        for bad in ("ie-recomp-kit/../escape.txt", "/abs/path.txt",
                    "ie-recomp-kit/sub\\evil.txt", "ie-recomp-kit/sub\x00evil.txt"):
            with self.subTest(outer=bad):
                errs = self.check_android(GOOD_ANDROID_OUTER + [bad])
                self.assertTrue(any("unsafe path" in err for err in errs), errs)
        for bad in ("../escape.txt", "/abs/lib.so", "assets\\evil.txt", "assets\\evil.bin", "assets/ok.txt\x00.nds"):
            with self.subTest(apk=bad):
                errs = self.check_android(GOOD_ANDROID_OUTER, GOOD_RUNTIME_APK + [bad])
                self.assertTrue(any("unsafe path" in err for err in errs), errs)


if __name__ == "__main__":
    unittest.main()
