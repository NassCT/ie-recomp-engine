"""tools/release.py: which llvm-mingw builds the Windows kit, by host (roadmap 2.3.c)."""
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


if __name__ == "__main__":
    unittest.main()
