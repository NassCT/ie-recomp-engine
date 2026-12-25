"""android/compiler/prepare.cpp: a whole game prepared in one call, as the Android app does.

Built here for this PC, with its own Clang in place of the phone's
and a made-up cartridge: no game data.
"""
import contextlib
import ctypes
import hashlib
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import android  # noqa: E402
import phone  # noqa: E402
from ntr.pak import write_pak  # noqa: E402
from ntr.rom import Rom  # noqa: E402

DONE, FAILED, STOPPED, UNKNOWN, NO_ROOM = range(5)
READ, TRANSLATE, COMPILE, LINK, FINISH = range(5)
CODE, ROUTINES = 0x4000, 300  # `bx lr`, enough of them for several files of C
STUB = r'''
#include "compiler.h"
#include <cstdio>
#include <cstdlib>
#include <string>
static int run(const char *const *args, int count, char *message, size_t size) {
    std::string line = "clang";
    for (int i = 0; i < count; i++) line += std::string(" '") + args[i] + "'";
    if (const char *log = std::getenv("STUB_LOG")) line = "echo x >> '" + std::string(log) + "'; " + line;
    const int code = std::system((line + " 2>/dev/null").c_str());
    if (code) std::snprintf(message, size, "the stub failed");
    return code ? 1 : 0;
}
int ie_cc_compile(const char *const *a, int n, char *m, size_t s) { return run(a, n, m, s); }
int ie_cc_link(const char *const *a, int n, char *m, size_t s) { return run(a, n, m, s); }
'''


def cartridge(code: bytes = b"YEEF", size: int = 0x240000) -> bytes:
    b = bytearray(size)
    b[0:12] = b"INAZUMA11\0\0\0"
    b[0x0C:0x12] = code + b"01"
    struct.pack_into("<H", b, 0x15C, 0xCF56)
    fields = {0x20: CODE, 0x24: 0x02000000, 0x28: 0x02000000, 0x2C: 0x2000, 0x30: 0x8000, 0x34: 0x02380000,
              0x38: 0x02380000, 0x3C: 0x400, 0x40: 0x9000, 0x44: 0x100, 0x48: 0x9200, 0x4C: 24, 0x68: 0x23F800}
    for at, value in fields.items():
        struct.pack_into("<I", b, at, value)
    for i in range(0x8000, size):
        b[i] = (i * 7 + (i >> 9)) & 0xFF
    # Files across the 1 MiB blocks, close together, inside one another, and past the end.
    struct.pack_into("<6I", b, 0x9200, 0xFFF00, 0x100010, 0x100800, 0x210001, 0x180000, 0x180010)
    for i in range(ROUTINES):
        struct.pack_into("<I", b, CODE + 4 * i, 0xE12FFF1E)
    end = 0x02001900  # the SDK's block: nothing else to unpack in this program
    struct.pack_into("<9I", b, CODE + 0x1800, end, end, end, 0, 0, 0, 0, 0xDEC00621, 0x2106C0DE)
    return bytes(b)


class What(ctypes.Structure):
    PROGRESS = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_int, ctypes.c_int)
    _fields_ = [("pack", ctypes.c_char_p), ("cartridge", ctypes.c_char_p), ("fd", ctypes.c_int),
                ("work", ctypes.c_char_p), ("jobs", ctypes.c_int), ("progress", PROGRESS), ("user", ctypes.c_void_p)]


@unittest.skipUnless(sys.platform.startswith("linux") and shutil.which("clang++"), "Linux with Clang")
class PhonePrepare(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        base = Path(cls.folder.name)
        (base / "stub.cpp").write_text(STUB)
        sources = [p for p in sorted((ROOT / "recompiler/src").glob("*.cpp")) if p.name != "main.cpp"]
        headers = next(Path("/usr/lib/jvm").glob("*/include/jni.h"), None)
        java = [str(ROOT / "android/compiler/jni.cpp"), f"-I{headers.parent}", f"-I{headers.parent / 'linux'}"] if headers else []
        cls.java = bool(java and shutil.which("javac"))
        done = subprocess.run(
            ["clang++", *java, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared", "-pthread",
             "-ffunction-sections", "-Wl,--gc-sections", "-Wl,-z,defs", "-fuse-ld=lld", "-fvisibility=hidden",
             f"-I{ROOT / 'android/compiler'}", f"-I{ROOT / 'recompiler/src'}", f"-I{ROOT / 'runtime/include'}",
             str(base / "stub.cpp"), str(ROOT / "android/compiler/prepare.cpp"), str(ROOT / "android/compiler/pak.cpp"),
             str(ROOT / "runtime/src/hash.cpp"), *map(str, sources), "-o", str(base / "prepare.so")],
            capture_output=True, text=True)
        assert done.returncode == 0, done.stderr
        cls.library = ctypes.CDLL(str(base / "prepare.so"))
        cls.built = base

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.pack, self.work, self.rom = self.tmp / "pack", self.tmp / "work", self.tmp / "game.nds"
        self.rom.write_bytes(cartridge())
        self.log = self.tmp / "log"
        os.environ["STUB_LOG"] = str(self.log)
        self.addCleanup(os.environ.pop, "STUB_LOG")
        self.make_pack([self.rom])

    def make_pack(self, roms, name="one"):
        shutil.rmtree(self.pack, ignore_errors=True)
        (self.pack / "include/ntr").mkdir(parents=True)
        shutil.copy(ROOT / "runtime/include/ntr/guest_c.h", self.pack / "include/ntr")
        (self.pack / "achievements/icons").mkdir(parents=True)
        (self.pack / "achievements/icons/a.png").write_bytes(b"png")
        rows = []
        for i, rom in enumerate(roms):
            data = rom.read_bytes()
            rows.append(f"{hashlib.sha1(data).hexdigest()}\t{data[12:16].decode()}\tgame{i}")
            (self.pack / f"module-game{i}.json").write_text(json.dumps({
                "title": "é", "library": "lib/arm64-v8a/libgame.so", "library_sha256": "{library_sha256}",
                "pak": f"game/game{i}.pak", "pak_sha256": "{pak_sha256}"}, indent=2, ensure_ascii=False), encoding="utf-8")
        (self.pack / "dumps.tsv").write_text("\n".join(rows) + "\n")
        (self.pack / "dsprot.tsv").write_text("# none\n")
        (self.pack / "manifest.tsv").write_text(
            "module\tmain\t0x02000000\t{modules}/arm9/arm9.bin\n"
            f"section\t0x02000000\t{0x02000000 + 4 * ROUTINES:#010x}\tcode\n"
            + "".join(f"func\t{0x02000000 + 4 * i:#010x}\t0x4\tarm\tf{i}\n" for i in range(ROUTINES)))
        (self.pack / "compile.txt").write_text("-O0\n-w\n-fPIC\n-nostdinc\n-I{pack}/include\n")
        (self.pack / "link.txt").write_text("-shared\n-nostdlib\n-o\n{out}\n@{objects}\n")
        (self.pack / "pack-id").write_text(name)

    def prepare(self, rom=None, stop=None, jobs=2, fd=None):
        """(code, message, [(step, done)]); `stop(step, done)` true: the player stops."""
        seen, message = [], ctypes.create_string_buffer(500)

        def progress(_, step, done):
            seen.append((step, done))
            return int(bool(stop and stop(step, done)))
        what = What(bytes(self.pack), None if fd is not None else bytes(rom or self.rom), -1 if fd is None else fd,
                    bytes(self.work), jobs, What.PROGRESS(progress), None)
        code = self.library.ie_prepare(ctypes.byref(what), message, len(message))
        return code, message.value.decode(), seen

    def calls(self):
        """How many times the compiler or the linker was called since the last time."""
        n = len(self.log.read_text().split()) if self.log.exists() else 0
        self.log.unlink(missing_ok=True)
        return n

    def check_module(self, number=0, rom=None):
        module = self.work / f"module-game{number}"
        about = json.loads((module / "module.json").read_text(encoding="utf-8"))
        library, pak = module / about["library"], module / about["pak"]
        self.assertEqual(about["title"], "é")
        self.assertEqual(about["library_sha256"], hashlib.sha256(library.read_bytes()).hexdigest())
        self.assertEqual(about["pak_sha256"], hashlib.sha256(pak.read_bytes()).hexdigest())
        self.assertEqual(library.read_bytes()[:4], b"\x7fELF")
        self.assertEqual((module / "game/achievements/icons/a.png").read_bytes(), b"png")
        self.assertEqual(pak.name, f"game{number}.pak")
        data = (rom or self.rom).read_bytes()
        write_pak(Rom(data), hashlib.sha1(data).hexdigest(), self.tmp / "expected.pak")
        self.assertEqual(pak.read_bytes(), (self.tmp / "expected.pak").read_bytes())
        self.assertFalse([p.name for p in self.work.iterdir() if not re.match("(module|stamp)-game", p.name)])

    def test_the_whole_game(self):
        code, said, seen = self.prepare()
        self.assertEqual((code, said), (DONE, ""))
        self.check_module()
        self.assertEqual(seen, sorted(seen))  # never backwards
        self.assertEqual({s for s, _ in seen}, {READ, TRANSLATE, COMPILE, LINK, FINISH})
        self.assertEqual(seen[-1], (FINISH, 1000))
        self.assertGreater(self.calls(), 3)
        # Asked again before the app has taken it: nothing is made twice.
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 0)
        self.check_module()

    def test_from_an_open_file(self):
        fd = os.open(self.rom, os.O_RDONLY)
        try:
            os.lseek(fd, 100, os.SEEK_SET)
            self.assertEqual(self.prepare(fd=fd)[0], DONE)
            os.fstat(fd)  # still the caller's
        finally:
            os.close(fd)
        self.check_module()

    def test_stopped_at_each_step_then_resumed(self):
        self.assertEqual(self.prepare()[0], DONE)
        whole = self.calls()
        for step in range(5):
            with self.subTest(step=step):
                shutil.rmtree(self.work)
                self.assertEqual(self.prepare(jobs=1, stop=lambda s, d: s == step)[0], STOPPED)
                self.assertFalse(list(self.work.glob("module*-*")))
                before = self.calls()
                self.assertEqual(self.prepare(jobs=1)[0], DONE)
                self.check_module()
                after = self.calls()
                self.assertLessEqual(before + after, whole + 1)  # only the link again, at the last step

    def test_an_empty_object_is_made_again(self):
        self.prepare(stop=lambda s, d: s == LINK)
        next((self.work / "obj").glob("*.o")).write_bytes(b"")  # a phone that went out
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 2)

    def test_a_damaged_object_does_not_last(self):
        self.prepare(stop=lambda s, d: s == LINK)
        next((self.work / "obj").glob("*.o")).write_bytes(b"damaged")
        code, said, _ = self.prepare()
        self.assertEqual(code, FAILED)
        self.assertIn("link", said)
        self.assertEqual(self.prepare()[0], DONE)
        self.check_module()

    def test_another_pack_starts_again(self):
        self.prepare(stop=lambda s, d: s == LINK)
        first = self.calls()
        self.make_pack([self.rom], "two")
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), first + 1)

    def test_the_other_version_of_the_game(self):
        other = self.tmp / "other.nds"
        other.write_bytes(cartridge(b"YEEJ"))
        self.make_pack([self.rom, other])
        self.prepare(stop=lambda s, d: s == LINK)
        self.assertEqual(self.prepare(other)[0], DONE)
        self.check_module(1, other)
        self.assertEqual(self.prepare()[0], DONE)
        self.check_module()
        self.check_module(1, other)  # not taken by the app yet, and still there
        self.calls()
        self.assertEqual(self.prepare(other)[0], DONE)
        self.assertEqual(self.calls(), 0)
        # The first one kept, the work of the second begun, then back to the first.
        shutil.rmtree(self.work / "module-game1")
        self.prepare(other, stop=lambda s, d: s == LINK)
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 0)
        self.assertEqual(self.prepare(other)[0], DONE)
        self.assertEqual(self.calls(), 1)  # the link: the rest had been done
        self.check_module(1, other)

    def test_the_package_of_another_file_is_not_used(self):
        self.prepare(stop=lambda s, d: s == LINK)
        pak = self.work / "game.pak"
        data = bytearray(pak.read_bytes())
        data[0x10] ^= 1  # its name for the cartridge
        for bad in (data, b"", b"torn"):
            pak.write_bytes(bad)
            self.assertEqual(self.prepare(stop=lambda s, d: s == LINK)[0], STOPPED)
        self.assertEqual(self.prepare()[0], DONE)
        self.check_module()

    def test_what_a_killed_run_leaves(self):
        self.prepare(stop=lambda s, d: s == LINK)
        (self.work / "game.pak.part").write_bytes(b"x")
        (self.work / "library.so").write_bytes(b"x")
        (self.work / "module.part/lib").mkdir(parents=True)
        self.assertEqual(self.prepare(stop=lambda s, d: s == READ)[0], STOPPED)
        self.assertEqual(self.prepare(stop=lambda s, d: s == TRANSLATE)[0], STOPPED)
        self.assertFalse({"game.pak.part", "library.so", "module.part"} & {p.name for p in self.work.iterdir()})
        self.assertEqual(self.prepare()[0], DONE)
        self.check_module()

    def test_another_translator_starts_again(self):
        """The kit's library may change without the packs."""
        self.prepare(stop=lambda s, d: s == LINK)
        first = self.calls()
        stamp = self.work / "stamp"
        lines = stamp.read_text().split("\n")
        self.assertEqual(lines[1], hashlib.sha256((self.built / "prepare.so").read_bytes()).hexdigest())
        stamp.write_text("\n".join([lines[0], "0" * 64, *lines[2:]]))
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), first + 1)

    def test_cartridges_it_does_not_know(self):
        wrong = self.tmp / "wrong.nds"
        data = bytearray(cartridge())
        data[-1] ^= 1  # a modified copy
        table = bytearray(cartridge())
        struct.pack_into("<I", table, 0x48, 0x7FFFFFFF)  # the file table, outside the file
        for bad in (bytes(data), bytes(table), cartridge()[:0x9210], cartridge(b"ABCD"), b"", b"not a cartridge", bytes(0x400)):
            wrong.write_bytes(bad)
            self.assertEqual(self.prepare(wrong)[0], UNKNOWN, len(bad))
            self.assertFalse((self.work / "game.pak").exists())
        self.prepare(stop=lambda s, d: s == LINK)
        self.calls()
        wrong.write_bytes(data)
        self.assertEqual(self.prepare(wrong)[0], UNKNOWN)
        self.assertEqual(self.prepare()[0], DONE)  # the work of the right one was kept
        self.assertEqual(self.calls(), 1)

    def test_failures_have_a_reason(self):
        code, said, _ = self.prepare(self.tmp / "absent.nds")
        self.assertEqual(code, FAILED)
        self.assertIn("absent.nds", said)
        self.assertEqual(self.prepare(self.tmp)[0], FAILED)  # a folder
        self.assertEqual(self.prepare(fd=999)[0], FAILED)
        (self.pack / "compile.txt").write_text("-no-such-option\n")
        code, said, _ = self.prepare()
        self.assertEqual(code, FAILED)
        self.assertIn("the stub failed", said)

    def test_from_the_app(self):
        """Its own classes, down to the installed game."""
        if not self.java:
            self.skipTest("no JDK")
        other, files = self.tmp / "other.nds", self.tmp / "files"
        other.write_bytes(cartridge(b"ABCD"))
        about = android.build_module_manifest("ie1", None, achievements_rel="game/achievements/icons/a.png")
        (self.pack / "module-game0.json").write_text(json.dumps(about, indent=2, ensure_ascii=False), encoding="utf-8")
        kit = self.tmp / "one.iekit"
        with contextlib.redirect_stdout(io.StringIO()):
            phone.kit([self.pack], self.built / "prepare.so", kit)
        files.mkdir()
        sources = ROOT / "android/app/src/main/java/io/github/nassct/ierecomp"
        done = subprocess.run(
            ["javac", "-encoding", "UTF-8", "-d", str(self.tmp / "classes"),
             *(str(sources / f"{name}.java") for name in ("ModuleManifest", "ModuleStore", "GameLaunchConfig", "PhonePreparer", "PrepareKit", "ModuleError")),
             str(ROOT / "tools/tests/java/AndroidPrepareTest.java")], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        done = subprocess.run(
            ["java", "-Xcheck:jni", "--add-opens", "java.base/java.io=ALL-UNNAMED", "-cp", str(self.tmp / "classes"),
             "io.github.nassct.ierecomp.AndroidPrepareTest", str(files), str(self.rom), str(other), android.engine_version(),
             str(kit), android.sha256(kit)],
            capture_output=True, text=True, timeout=120)
        self.assertEqual((done.returncode, done.stdout), (0, "ok\n"), done.stderr)
        self.assertNotIn("WARNING in native", done.stdout + done.stderr)

    def test_no_room(self):
        if os.geteuid() != 0 or not shutil.which("mount"):
            self.skipTest("needs to mount a small disk")
        self.work.mkdir()
        if subprocess.run(["mount", "-t", "tmpfs", "-o", "size=1m", "none", str(self.work)], capture_output=True).returncode:
            self.skipTest("cannot mount")
        self.addCleanup(subprocess.run, ["umount", str(self.work)])
        code, said, _ = self.prepare()
        self.assertEqual(code, NO_ROOM)
        self.assertGreater(int(said), 200)


if __name__ == "__main__":
    unittest.main()
