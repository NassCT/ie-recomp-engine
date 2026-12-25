"""tools/phone.py: a game prepared with a C compiler and the engine compiled beforehand.

The real thing needs a cartridge and several minutes, and is run by hand
(docs/development/ANDROID.md). Here: what a pack is made of, and the tool's own checks.
"""
import contextlib
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import phone  # noqa: E402


class PhoneTest(unittest.TestCase):
    def test_the_c_header_needs_no_other(self):
        """guest_c.h is the only header of a pack: it includes nothing."""
        text = (ROOT / "runtime" / "include" / "ntr" / "guest_c.h").read_text(encoding="utf-8")
        self.assertIsNone(re.search(r"^\s*#\s*include", text, re.M))
        cc = shutil.which("clang") or shutil.which("gcc")
        if not cc:
            self.skipTest("no C compiler")
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "unit.c"
            flags = [f for f in phone.C_FLAGS if f != "-fPIC" or os.name != "nt"]  # refused for Windows
            src.write_text("#include <ntr/guest_c.h>\nvoid f(Cpu* c) { wr32(c->r[0], add_flags(c, 1, 2)); }\n")
            done = subprocess.run([cc, *flags, "-nostdinc", f"-I{ROOT / 'runtime' / 'include'}", "-c", str(src),
                                   "-o", str(Path(tmp) / "unit.o")], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)

    def test_same_flags_as_the_pc_game(self):
        cmake = (ROOT / "game" / "CMakeLists.txt").read_text(encoding="utf-8")
        for flag in ("-O1", "-w", "-fno-strict-aliasing"):
            self.assertIn(flag, phone.C_FLAGS)
            self.assertIn(flag, cmake)

    def test_only_a_former_pack_is_replaced(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "mine"
            phone.check_replaceable(folder)
            folder.mkdir()
            phone.check_replaceable(folder)
            (folder / "manifest.tsv").write_text("")
            with self.assertRaises(SystemExit):
                phone.check_replaceable(folder)
            (folder / "ie1-runtime.o").write_bytes(b"")
            phone.check_replaceable(folder)

    def test_target_and_toolchain_go_together(self):
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(SystemExit):
            phone.pack("ie1", "aarch64-linux-gnu", None, None, Path(tmp) / "pack")

    def test_a_failing_step_stops_with_its_name(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as stop:
            phone.measured([sys.executable, "-c", "import sys; sys.exit(3)"])
        self.assertIn("exit code 3", str(stop.exception))

    def test_every_game_has_what_a_pack_copies(self):
        for dumps in sorted((ROOT / "config").glob("*/dumps.json")):
            with self.subTest(game=dumps.parent.name):
                self.assertTrue(phone.stem_of(dumps.parent.name))
                self.assertTrue((dumps.parent / "dsprot.tsv").exists())

    def test_empty_libraries_hold_only_the_names_used(self):
        """What a phone links against: the engine's system functions, and none of Android's files."""
        bin_ = next((d for d in map(Path, ("/usr/lib/llvm-18/bin", "/usr/bin")) if (d / "llvm-nm").exists()), None)
        if not bin_ or not shutil.which("ld.lld"):
            self.skipTest("no LLVM")
        clang = str(bin_ / "clang")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "real").mkdir()
            aim = [clang, "--target=aarch64-linux-android24", "-fPIC", "-nostdlib", "-fuse-ld=lld"]
            for name in phone.SYSTEM_LIBRARIES:
                (tmp / "a.c").write_text(f"int {name}_used(void) {{ return 1; }} int {name}_other(void) {{ return 1; }}"
                                         + ("void *memcpy(void *a, const void *b, unsigned long n) { return a; }"
                                            "int stdout_like = 1;" if name == "c" else ""))
                subprocess.run([*aim, "-w", "-fno-builtin", "-shared", str(tmp / "a.c"), "-o",
                                str(tmp / "real" / f"lib{name}.so")], check=True, capture_output=True)
            calls = "+".join(f"{n}_used()" for n in phone.SYSTEM_LIBRARIES)
            (tmp / "r.c").write_text("extern int stdout_like;" + "".join(f"int {n}_used(void);" for n in phone.SYSTEM_LIBRARIES)
                                     + f"int ntr_module_run(void) {{ return stdout_like + {calls}; }}")
            subprocess.run([*aim, "-c", str(tmp / "r.c"), "-o", str(tmp / "r.o")], check=True, capture_output=True)
            phone.empty_libraries(tmp / "r.o", [tmp / "real"], bin_, tmp / "lib")
            kept = phone.symbols(str(bin_ / "llvm-nm"), tmp / "lib" / "libc.so", "-D", "--defined-only")
            self.assertEqual(set(kept), {"c_used", "stdout_like", "memcpy"})
            subprocess.run(["ld.lld", *phone.ANDROID_LINK, "-o", str(tmp / "game.so"), str(tmp / "r.o"),
                            f"-L{tmp / 'lib'}", *(f"-l{n}" for n in phone.SYSTEM_LIBRARIES)], check=True)
            said = subprocess.run([str(bin_ / "llvm-readelf"), "-dlW", str(tmp / "game.so")],
                                  capture_output=True, text=True, check=True).stdout
            for name in phone.SYSTEM_LIBRARIES:
                self.assertIn(f"[lib{name}.so]", said)
            self.assertIn("SYMBOLIC", said)
            self.assertRegex(said, r"LOAD .* 0x4000\n")
            (tmp / "r.c").write_text("void in_no_library(void); void f(void) { in_no_library(); }")
            subprocess.run([*aim, "-c", str(tmp / "r.c"), "-o", str(tmp / "r.o")], check=True, capture_output=True)
            with self.assertRaises(SystemExit) as stop:
                phone.empty_libraries(tmp / "r.o", [tmp / "real"], bin_, tmp / "lib2")
            self.assertIn("in_no_library", str(stop.exception))

    def test_the_phones_compiler(self):
        """tools/phone_compiler.py's result, when it was built. No failure may end the process: it is the app's."""
        built = ROOT / "build" / "phone" / "compiler" / "phone-cc"
        qemu = shutil.which("qemu-aarch64-static")
        if not built.exists() or not qemu:
            self.skipTest("phone-cc not built (tools/phone_compiler.py), or no qemu-aarch64-static")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "in").mkdir()
            (tmp / "out").mkdir()
            for i in range(6):  # several at once, in one process
                (tmp / "in" / f"u{i}.c").write_text(f"#include <ntr/guest_c.h>\nvoid f{i}(Cpu* c) {{ c->r[0] += {i}; }}\n")
            run = [qemu, str(built)]
            flags = ["--target=aarch64-linux-android24", *phone.C_FLAGS, "-nostdinc", f"-I{ROOT / 'runtime/include'}"]
            done = subprocess.run([*run, "compile", "-j", "3", str(tmp / "in"), str(tmp / "out"), *flags],
                                  capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            objects = sorted((tmp / "out").glob("*.o"))
            self.assertEqual(len(objects), 6)
            done = subprocess.run([*run, "link", "-shared", "-o", str(tmp / "a.so"), *map(str, objects)],
                                  capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertEqual((tmp / "a.so").read_bytes()[:4], b"\x7fELF")
            done = subprocess.run([*run, "link", "-shared", "-o", str(tmp / "b.so"), str(tmp / "missing.o")],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 1)
            self.assertIn("missing.o", done.stderr)
            # Damaged objects: every error comes back with its reason, never a silent exit.
            whole = objects[0].read_bytes()
            for i in range(40):
                torn = bytearray(whole)
                for k in range(8):
                    torn[(i * 7919 + k * 104729) % len(torn)] ^= 0xFF
                (tmp / "torn.o").write_bytes(torn[: len(torn) - i])
                done = subprocess.run([*run, "link", "-shared", "-o", str(tmp / "c.so"), str(tmp / "torn.o")],
                                      capture_output=True, text=True)
                self.assertTrue(done.returncode == 0 or done.stderr, f"silent end, damage {i}")
            # One file crashes the compiler: the others are made all the same.
            for old in objects:
                old.unlink()
            (tmp / "in" / "u0.c").write_text("#pragma clang __debug llvm_fatal_error\n")
            done = subprocess.run([*run, "compile", "-j", "3", str(tmp / "in"), str(tmp / "out"), *flags],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 1)
            self.assertIn("the compiler crashed", done.stderr)
            self.assertEqual(sorted(p.name for p in (tmp / "out").iterdir()), [f"u{i}.o" for i in range(1, 6)])
            # A full disk, played by a limit on the size of files.
            import resource
            import signal

            def full():
                signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
                resource.setrlimit(resource.RLIMIT_FSIZE, (300, 300))
            (tmp / "in" / "u0.c").write_text("int f0;\n")
            done = subprocess.run([*run, "compile", str(tmp / "in"), str(tmp / "out"), *flags],
                                  capture_output=True, text=True, preexec_fn=full)
            self.assertEqual(done.returncode, 1)
            self.assertIn("u0.o: ", done.stderr)
            self.assertFalse(list((tmp / "out").glob("*.part")))
            done = subprocess.run([*run, "link", "-shared", "-o", str(tmp / "d.so"), str(objects[1])],
                                  capture_output=True, text=True, preexec_fn=full)
            self.assertIn(done.returncode, (1, 2))
            self.assertTrue(done.stderr)
            # Deep enough to need Clang's usual stack.
            (tmp / "in" / "u0.c").write_text("int f0(int a) { return " + "+".join(["a"] * 5000) + "; }\n")
            done = subprocess.run([*run, "compile", str(tmp / "in"), str(tmp / "out"), *flags],
                                  capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            (tmp / "in" / "u0.c").write_text("int f(void) { return nothing; }")
            done = subprocess.run([*run, "compile", str(tmp / "in"), str(tmp / "out"), *flags],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 1)
            self.assertIn("nothing", done.stderr)


if __name__ == "__main__":
    unittest.main()
