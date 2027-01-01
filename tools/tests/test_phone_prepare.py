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
LOCAL_FILE_REQUIRED = 6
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
const char *ie_cc_id(void) { const char *id = std::getenv("STUB_ID"); return id ? id : "stub 1"; }
int ie_cc_compile(const char *const *a, int n, char *m, size_t s) { return run(a, n, m, s); }
int ie_cc_link(const char *const *a, int n, char *m, size_t s) {
    if (const char *flag = std::getenv("STUB_FAIL_LINK_ONCE")) {
        if (std::remove(flag) == 0) {
            if (const char *log = std::getenv("STUB_LOG")) {
                if (FILE *f = std::fopen(log, "a")) { std::fputs("x\n", f); std::fclose(f); }
            }
            std::snprintf(m, s, "injected linker failure");
            return 1;
        }
    }
    return run(a, n, m, s);
}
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
    MEASURED = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_int, *([ctypes.c_uint64] * 5))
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
             str(base / "stub.cpp"), str(ROOT / "android/compiler/prepare.cpp"),
             str(ROOT / "android/compiler/prepare_cache.cpp"), str(ROOT / "android/compiler/pak.cpp"),
             str(ROOT / "runtime/src/hash.cpp"), str(ROOT / "runtime/src/json.cpp"), *map(str, sources), "-o", str(base / "prepare.so")],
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
                "title": "é", "format_version": 1, "abi_version": 1, "abi": "arm64-v8a",
                "module_id": f"game{i}", "game_id": "game", "game_code": data[12:16].decode(), "host_only": True,
                "library": "lib/arm64-v8a/libgame.so", "library_sha256": "{library_sha256}",
                "pak": f"game/game{i}.pak", "pak_sha256": "{pak_sha256}"}, indent=2, ensure_ascii=False), encoding="utf-8")
        (self.pack / "dumps.tsv").write_text("\n".join(rows) + "\n")
        (self.pack / "dsprot.tsv").write_text("# none\n")
        (self.pack / "manifest.tsv").write_text(
            "module\tmain\t0x02000000\t{modules}/arm9/arm9.bin\n"
            f"section\t0x02000000\t{0x02000000 + 4 * ROUTINES:#010x}\tcode\n"
            + "".join(f"func\t{0x02000000 + 4 * i:#010x}\t0x4\tarm\tf{i}\n" for i in range(ROUTINES)))
        (self.pack / "compile.txt").write_text("-O0\n-w\n-fPIC\n-nostdinc\n-I{pack}/include\n")
        # A tiny, game-free runtime distinguishes actual link-only updates.
        marker = 1 if name == "one" else 2
        runtime = self.tmp / "runtime.c"
        runtime.write_text(f"int runtime_marker_{marker}(void) {{ return {marker}; }}\n")
        made = subprocess.run(["clang", "-fPIC", "-c", str(runtime), "-o", str(self.pack / "runtime.o")],
                              capture_output=True, text=True)
        self.assertEqual(made.returncode, 0, made.stderr)
        (self.pack / "link.txt").write_text("-shared\n-nostdlib\n-o\n{out}\n{pack}/runtime.o\n@{objects}\n")
        self.seal_pack()

    def seal_pack(self):
        # Exactly tools/phone.py's inventory digest, including all actual files.
        digest = hashlib.sha256()
        for file in sorted(p for p in self.pack.rglob("*") if p.is_file() and p != self.pack / "pack-id"):
            digest.update(f"{file.relative_to(self.pack).as_posix()} {hashlib.sha256(file.read_bytes()).hexdigest()}\n".encode())
        (self.pack / "pack-id").write_text(digest.hexdigest())

    def prepare(self, rom=None, stop=None, jobs=2, fd=None, measured=None, stop_measured=None):
        """(code, message, [(step, done)]); `stop(step, done)` true: the player stops."""
        seen, message = [], ctypes.create_string_buffer(500)

        def progress(_, step, done):
            seen.append((step, done))
            return int(bool(stop and stop(step, done)))
        what = What(bytes(self.pack), None if fd is not None else bytes(rom or self.rom), -1 if fd is None else fd,
                    bytes(self.work), jobs, What.PROGRESS(progress), None)
        if measured is None:
            code = self.library.ie_prepare(ctypes.byref(what), message, len(message))
        else:
            def detail(_, attempt, completed, total, reused, bytes_done, bytes_total):
                event = (attempt, completed, total, reused, bytes_done, bytes_total)
                measured.append(event)
                return int(bool(stop_measured and stop_measured(event)))
            callback = What.MEASURED(detail)
            code = self.library.ie_prepare_measured(ctypes.byref(what), callback, message, len(message))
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
        self.assertFalse([p.name for p in self.work.iterdir() if not re.match("(module|stamp)-game|obj$", p.name)])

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

    def test_document_provider_pipe_requires_local_cartridge(self):
        fd, writer = os.pipe()
        try:
            os.write(writer, b"sample")
            code, said, seen = self.prepare(fd=fd)
            self.assertEqual((code, said, seen), (LOCAL_FILE_REQUIRED, "", []))
            self.assertEqual(self.calls(), 0)
            self.assertEqual(os.read(fd, 6), b"sample")  # neither consumed nor closed
        finally:
            os.close(fd)
            os.close(writer)
        self.assertEqual(self.prepare()[0], DONE)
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
        next((self.work / "obj/game0").glob("*.o")).write_bytes(b"")  # a phone that went out
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 2)

    def test_a_damaged_object_is_recompiled_before_link(self):
        self.assertEqual(self.prepare(stop=lambda s, d: s == LINK)[0], STOPPED)
        obj = next((self.work / "obj/game0").glob("*.o"))
        data = bytearray(obj.read_bytes())
        data[-1] ^= 1  # still an ELF of the same size, not merely an empty file
        obj.write_bytes(data)
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 2)  # only this object and the link
        self.check_module()

    def test_missing_or_torn_record_is_not_trusted(self):
        self.prepare(stop=lambda s, d: s == LINK)
        record = next((self.work / "obj/game0").glob("*.o.cache"))
        record.write_text("NTR-OBJECT-1\ntorn")
        (record.parent / (record.name + ".part")).write_text("crash")
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 2)
        self.check_module()

    def test_cached_object_symlink_does_not_touch_other_file(self):
        self.prepare(stop=lambda s, d: s == LINK)
        obj = next((self.work / "obj/game0").glob("*.o"))
        sentinel = self.tmp / "outside"
        sentinel.write_bytes(b"keep")
        obj.unlink()
        obj.symlink_to(sentinel)
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 2)
        self.assertEqual(sentinel.read_bytes(), b"keep")
        self.check_module()

    def test_extra_object_is_never_linked(self):
        self.prepare(stop=lambda s, d: s == LINK)
        (self.work / "obj/game0/unrelated.o").write_bytes(b"not an object")
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 1)
        self.check_module()

    def test_runtime_only_pack_relinks_verified_objects(self):
        self.assertEqual(self.prepare(stop=lambda s, d: s == LINK)[0], STOPPED)
        first = self.calls()
        self.assertGreater(first, 2)
        self.make_pack([self.rom], "two")
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 1)
        self.check_module()
        module = self.work / "module-game0/lib/arm64-v8a/libgame.so"
        # A synthetic module intentionally has undefined game dispatch
        # symbols, so inspect its linked marker, not load or run it.
        nm = shutil.which("llvm-nm") or shutil.which("nm")
        if not nm:
            self.skipTest("no ELF symbol reader")
        linked = subprocess.run([nm, "-D", str(module)], capture_output=True, text=True)
        self.assertEqual(linked.returncode, 0, linked.stderr)
        self.assertRegex(linked.stdout, r"\bT runtime_marker_2\b")
        self.assertNotIn("runtime_marker_1", linked.stdout)

    def installed(self, number=0):
        """The app took the module; a new kit then comes with a new version of the app."""
        self.check_module(number)
        shutil.rmtree(self.work / f"module-game{number}")

    def test_a_new_kit_links_the_prepared_game_again(self):
        self.assertEqual(self.prepare()[0], DONE)
        self.calls()
        self.installed()
        made = {p.name: p.read_bytes() for p in (self.work / "obj/game0").iterdir()}
        self.make_pack([self.rom], "two")
        measured = []
        self.assertEqual(self.prepare(measured=measured)[0], DONE)
        self.assertEqual(self.calls(), 1)
        self.assertEqual(measured[-1][3], measured[-1][2])
        self.check_module()
        self.assertEqual({p.name: p.read_bytes() for p in (self.work / "obj/game0").iterdir()}, made)
        # The same library as with nothing kept.
        library = (self.work / "module-game0/lib/arm64-v8a/libgame.so").read_bytes()
        shutil.rmtree(self.work)
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual((self.work / "module-game0/lib/arm64-v8a/libgame.so").read_bytes(), library)

    def test_a_new_kit_compiles_only_the_c_that_changed(self):
        self.assertEqual(self.prepare()[0], DONE)
        whole = self.calls()
        self.assertGreater(whole, 4)
        self.installed()
        kept = {p.name for p in (self.work / "obj/game0").iterdir()}
        (self.work / "obj/game0/main_99.o").write_bytes(b"of a file this kit no longer makes")
        manifest = self.pack / "manifest.tsv"
        last = ROUTINES - 1
        manifest.write_text(manifest.read_text().replace(f"\tarm\tf{last}\n", "\tarm\tfound_its_name\n"))
        self.seal_pack()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 3)  # its own C, the list of functions, the link
        self.check_module()
        self.assertEqual({p.name for p in (self.work / "obj/game0").iterdir()}, kept)

    def test_another_compiler_compiles_everything(self):
        self.addCleanup(os.environ.pop, "STUB_ID", None)
        self.assertEqual(self.prepare()[0], DONE)
        whole = self.calls()
        for name, calls in (("stub 2", whole), ("stub 2", 1), ("", whole), ("", 1)):  # untold: this very library
            self.installed()
            os.environ["STUB_ID"] = name
            self.assertEqual(self.prepare()[0], DONE)
            self.assertEqual(self.calls(), calls)

    def test_a_damaged_kept_object_is_made_again(self):
        self.assertEqual(self.prepare()[0], DONE)
        self.installed()
        kept = self.work / "obj/game0/main_0.o"
        data = bytearray(kept.read_bytes())
        data[len(data) // 2] ^= 1
        kept.write_bytes(data)
        self.calls()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 2)
        self.check_module()

    def test_each_version_keeps_its_objects(self):
        other = self.tmp / "other.nds"
        other.write_bytes(cartridge(b"YEEJ"))
        self.make_pack([self.rom, other])
        for rom in (self.rom, other):
            self.assertEqual(self.prepare(rom)[0], DONE)
        self.calls()
        self.make_pack([self.rom, other], "two")
        for number, rom in enumerate((self.rom, other)):
            shutil.rmtree(self.work / f"module-game{number}")
            self.assertEqual(self.prepare(rom)[0], DONE)
            self.assertEqual(self.calls(), 1)
            self.check_module(number, rom)

    def test_codegen_flag_change_starts_again(self):
        self.prepare(stop=lambda s, d: s == LINK)
        first = self.calls()
        flags = self.pack / "compile.txt"
        flags.write_text(flags.read_text() + "-O1\n")
        self.seal_pack()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), first + 1)

    def test_header_change_starts_again(self):
        self.prepare(stop=lambda s, d: s == LINK)
        first = self.calls()
        header = self.pack / "include/ntr/guest_c.h"
        header.write_text(header.read_text() + "\n/* changed ABI input */\n")
        self.seal_pack()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), first + 1)

    def test_a_new_description_links_again(self):
        self.prepare(stop=lambda s, d: s == LINK)
        self.calls()
        manifest = self.pack / "module-game0.json"
        desc = json.loads(manifest.read_text())
        desc["abi_version"] += 1
        manifest.write_text(json.dumps(desc, indent=2, ensure_ascii=False))
        self.seal_pack()
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 1)

    def test_kit_tamper_fails_without_losing_valid_cache(self):
        self.prepare(stop=lambda s, d: s == LINK)
        self.calls()
        runtime = self.pack / "runtime.o"
        original = runtime.read_bytes()
        runtime.write_bytes(original + b"bad")
        code, said, _ = self.prepare()
        self.assertEqual(code, FAILED)
        self.assertIn("pack-id", said)
        self.assertEqual(self.calls(), 0)
        runtime.write_bytes(original)
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 1)
        self.check_module()

    def test_measured_compile_units_and_verified_cache_retry(self):
        initial = []
        self.assertEqual(self.prepare(stop=lambda s, d: s == LINK, measured=initial)[0], STOPPED)
        self.assertTrue(initial)
        total = len(list((self.work / "gen").glob("*.c")))
        size = sum(p.stat().st_size for p in (self.work / "gen").glob("*.c"))
        self.assertGreater(total, 0)
        self.assertEqual(initial[0], (1, 0, total, 0, 0, size))
        self.assertEqual(initial[-1], (1, total, total, 0, size, size))
        self.assertTrue(all(a[1] <= b[1] and a[4] <= b[4] for a, b in zip(initial, initial[1:])))
        # Retried link starts a distinct measured attempt, not a fictional
        # continuation beyond the first attempt's denominator.
        flag = self.tmp / "measured-fail-link"
        flag.write_text("fail")
        os.environ["STUB_FAIL_LINK_ONCE"] = str(flag)
        self.addCleanup(os.environ.pop, "STUB_FAIL_LINK_ONCE")
        retry = []
        self.assertEqual(self.prepare(measured=retry)[0], DONE)
        first = [event for event in retry if event[0] == 1]
        second = [event for event in retry if event[0] == 2]
        self.assertEqual(first[-1], (1, total, total, total, size, size))
        self.assertEqual(second[0], (2, 0, total, 0, 0, size))
        self.assertEqual(second[-1], (2, total, total, 0, size, size))
        self.check_module()

    def test_measured_callback_can_stop_before_first_object(self):
        measured = []
        self.assertEqual(self.prepare(measured=measured, stop_measured=lambda event: event[1] == 0)[0], STOPPED)
        self.assertEqual(len(measured), 1)
        self.assertEqual(measured[0][1], 0)
        self.assertEqual(self.calls(), 0)
        self.assertFalse(list(self.work.glob("module*-*")))

    def test_link_failure_retries_once_with_fresh_objects(self):
        self.prepare(stop=lambda s, d: s == LINK)
        first = self.calls()
        flag = self.tmp / "fail-link"
        flag.write_text("fail")
        os.environ["STUB_FAIL_LINK_ONCE"] = str(flag)
        self.addCleanup(os.environ.pop, "STUB_FAIL_LINK_ONCE")
        code, said, seen = self.prepare()
        self.assertEqual((code, said), (DONE, ""))
        self.assertEqual(self.calls(), first + 2)
        self.assertEqual(seen, sorted(seen))
        self.check_module()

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
        contents = bytearray(pak.read_bytes())
        contents[-1] ^= 1  # damaged contents with an otherwise valid header/SHA-1
        for bad in (data, contents, b"", b"torn"):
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
        self.calls()
        stamp = self.work / "stamp"
        lines = stamp.read_text().split("\n")
        self.assertEqual(lines[3], hashlib.sha256((self.built / "prepare.so").read_bytes()).hexdigest())
        lines[3] = "0" * 64
        stamp.write_text("\n".join(lines))
        self.assertEqual(self.prepare()[0], DONE)
        self.assertEqual(self.calls(), 1)  # it wrote the same C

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
        self.seal_pack()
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
        about["module_id"] = "game0"  # as its file is named
        (self.pack / "module-game0.json").write_text(json.dumps(about, indent=2, ensure_ascii=False), encoding="utf-8")
        self.seal_pack()
        kit = self.tmp / "one.iekit"
        with contextlib.redirect_stdout(io.StringIO()):
            phone.kit([self.pack], self.built / "prepare.so", kit)
        files.mkdir()
        sources = ROOT / "android/app/src/main/java/io/github/nassct/ierecomp"
        done = subprocess.run(
            ["javac", "-encoding", "UTF-8", "-sourcepath", str(ROOT / "android/app/src/main/java"), "-d", str(self.tmp / "classes"),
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
