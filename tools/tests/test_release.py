"""tools/release.py: which llvm-mingw builds the Windows kit, by host (roadmap 2.3.c), and the
universal macOS kit (roadmap 2.7.c)."""
import os
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import release


class LlvmMingwHostTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.tools = Path(self.tmp.name)
        patches = [mock.patch.object(release, "TOOLS", self.tools),
                   mock.patch.dict(os.environ, {}, clear=False)]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        os.environ.pop("LLVM_MINGW", None)
        os.environ.pop("CMAKE_GENERATOR", None)

    def test_override_wins_on_both_hosts(self):
        os.environ["LLVM_MINGW"] = "/opt/llvm-mingw"
        with mock.patch.object(release, "fetch") as fetch:
            for host in ("posix", "nt"):
                self.assertEqual(release.llvm_mingw_host(host), Path("/opt/llvm-mingw"))
            fetch.assert_not_called()

    def test_linux_host_keeps_the_linux_tarball(self):
        archive = self.tools / release.LLVM_MINGW_LINUX_URL.rsplit("/", 1)[1]
        unpacked = self.tools / archive.name.removesuffix(".tar.xz")
        unpacked.mkdir()  # already unpacked: no extraction
        with mock.patch.object(release, "fetch", return_value=archive) as fetch:
            self.assertEqual(release.llvm_mingw_host("posix"), unpacked)
        fetch.assert_called_once_with(release.LLVM_MINGW_LINUX_URL, release.LLVM_MINGW_LINUX_SHA256)

    def test_windows_host_uses_the_windows_zip(self):
        archive = self.tools / "llvm-mingw.zip"
        with zipfile.ZipFile(archive, "w") as zf:
            zf.writestr(f"{release.LLVM_MINGW_WINDOWS_DIR}/bin/x86_64-w64-mingw32-clang.exe", b"MZ")
        with mock.patch.object(release, "fetch", return_value=archive) as fetch:
            got = release.llvm_mingw_host("nt")
            self.assertEqual(got, self.tools / release.LLVM_MINGW_WINDOWS_DIR)
            self.assertTrue((got / "bin" / "x86_64-w64-mingw32-clang.exe").is_file())
            self.assertFalse((self.tools / (release.LLVM_MINGW_WINDOWS_DIR + ".tmp")).exists())
            # Unpacked once: the next build neither downloads nor extracts again.
            self.assertEqual(release.llvm_mingw_host("nt"), got)
        fetch.assert_called_once_with(release.LLVM_MINGW_WINDOWS_URL, release.LLVM_MINGW_WINDOWS_SHA256)

    def test_generator(self):
        self.assertEqual(release.generator_options("posix"), [])
        self.assertEqual(release.generator_options("nt"), ["-G", "Ninja"])
        os.environ["CMAKE_GENERATOR"] = "Ninja Multi-Config"
        self.assertEqual(release.generator_options("nt"), [])


class MacosKitTest(unittest.TestCase):
    """The macOS kit is universal: dsd joined by lipo on a Mac, arm64 alone elsewhere."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        self.arm64 = self.dir / "dsd-macos-arm64"
        self.x86_64 = self.dir / "dsd-macos-x86_64"
        self.arm64.write_bytes(b"arm64")
        self.x86_64.write_bytes(b"x86_64")
        self.fetched = {release.DSD_BINARIES["macos"][0]: self.arm64, release.DSD_BINARIES["macos-x86_64"][0]: self.x86_64}

    def fetch(self, url, digest):
        return self.fetched[url]

    def test_lipo_joins_both(self):
        target = self.dir / "dsd"
        with mock.patch.object(release, "fetch", side_effect=self.fetch), \
                mock.patch.object(release.shutil, "which", return_value="/usr/bin/lipo"), \
                mock.patch.object(release, "run") as run:
            release.macos_dsd(target)
        run.assert_called_once_with(["lipo", "-create", self.arm64, self.x86_64, "-output", target])

    def test_without_lipo_arm64_only(self):
        target = self.dir / "dsd"
        with mock.patch.object(release, "fetch", side_effect=self.fetch), \
                mock.patch.object(release.shutil, "which", return_value=None):
            release.macos_dsd(target)
        self.assertEqual(target.read_bytes(), b"arm64")

    def test_both_architectures_pinned(self):
        self.assertEqual(release.MACOS_ARCHITECTURES, "arm64;x86_64")
        for key in ("macos", "macos-x86_64"):
            url, digest = release.DSD_BINARIES[key]
            self.assertIn(release._DSD_TAG, url)
            self.assertEqual(len(digest), 64)


class BuiltinModsTest(unittest.TestCase):
    def test_every_game_has_its_own_mod_ids(self):
        # The launcher copies the mods of every game of the kit into one mods/ folder.
        owners = release.builtin_mod_owners(["ie2fr", "ie2en", "ie2it", "ie2es", "ie1", "ie1en", "ie1it", "ie1es", "ie1jp"])
        self.assertEqual(owners.get("textehd"), "ie2fr")
        self.assertEqual(owners.get("textehd-en"), "ie2en")
        self.assertEqual(owners.get("textehd-it"), "ie2it")
        self.assertEqual(owners.get("textehd-es"), "ie2es")


class StageLicensesTest(unittest.TestCase):
    def test_root_license_is_staged_into_kit_licenses(self):
        self.assertIn(("LICENSE", "ie-recomp-engine.txt"), release.LICENSES)
        for src, _name in release.LICENSES:
            if src is not None:
                self.assertTrue((release.ROOT / src).is_file(), f"Missing licence file {src}")

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            top = tmp_path / "ie-recomp-kit"
            top.mkdir()
            imgui = tmp_path / "imgui"
            imgui.mkdir()
            (imgui / "LICENSE.txt").write_text("Dear ImGui MIT", encoding="utf-8")
            sdl_parent = tmp_path / "sdl3_mingw-src"
            sdl = sdl_parent / "x86_64-w64-mingw32"
            sdl.mkdir(parents=True)
            (sdl_parent / "LICENSE.txt").write_text("SDL3 zlib", encoding="utf-8")
            dsd_lic = tmp_path / "dsd-LICENSE"
            dsd_lic.write_text("ds-decomp MIT", encoding="utf-8")

            with mock.patch.object(release, "fetch", return_value=dsd_lic):
                release.stage_licenses(top, imgui, sdl)

            licenses_dir = top / "licenses"
            root_lic = (release.ROOT / "LICENSE").read_text(encoding="utf-8")
            self.assertEqual((licenses_dir / "ie-recomp-engine.txt").read_text(encoding="utf-8"), root_lic)
            for _src, name in release.LICENSES:
                self.assertTrue((licenses_dir / name).is_file(), f"Missing staged licence {name}")
            self.assertTrue((licenses_dir / "dsd.txt").is_file())
            self.assertTrue((licenses_dir / "SDL3.txt").is_file())


if __name__ == "__main__":
    unittest.main()
