"""Game-free cache identity and atomic object records, with no LLVM or ROM."""
import hashlib
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("c++") and __import__("sys").platform.startswith("linux"), "Linux C++ compiler required")
class PhoneCacheTest(unittest.TestCase):
    def test_cache_integrity(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            exe = base / "cache"
            result = subprocess.run(
                ["c++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-ffunction-sections", "-Wl,--gc-sections",
                 f"-I{ROOT / 'android/compiler'}", f"-I{ROOT / 'runtime/include'}",
                 str(ROOT / "tools/tests/cpp/phone_cache_test.cpp"),
                 str(ROOT / "android/compiler/prepare_cache.cpp"),
                 str(ROOT / "runtime/src/hash.cpp"), str(ROOT / "runtime/src/json.cpp"),
                 "-o", str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([exe, base / "work"], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("atomic records OK", result.stdout)

            # Confirm C++ matches pathlib.Path's component ordering, not
            # simply lexicographic joined path strings.
            pack = base / "pack"
            for name in ("include/a/x", "include/a-b", "a/x", "a-b", "runtime.o"):
                p = pack / name
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(name)
            digest = hashlib.sha256()
            for p in sorted(x for x in pack.rglob("*") if x.is_file()):
                digest.update(f"{p.relative_to(pack).as_posix()} {hashlib.sha256(p.read_bytes()).hexdigest()}\n".encode())
            expected = digest.hexdigest()
            (pack / "pack-id").write_text(expected)
            result = subprocess.run([exe, base, pack], capture_output=True, text=True, timeout=30)
            self.assertEqual((result.returncode, result.stdout.strip()), (0, expected), result.stderr)


if __name__ == "__main__":
    unittest.main()
