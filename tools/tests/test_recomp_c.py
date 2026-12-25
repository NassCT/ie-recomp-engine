"""ntr-recomp --emit-c: the same routines in C, for a compiler that runs on a phone.

The behaviour of the C code is checked against the C++ code's own reference
(test_recomp_semantics.py), and against the interpreter in test_recomp_diff.py. Here also: the
layout both headers must share, native hooks, and what the command writes.

Needs ntr-recomp built (any build directory), a C and a C++20 compiler; about 15 seconds.
"""
import os
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_recomp_semantics import EXPECTED, c_compiler, compiler, outcome
from .test_recomp_switch import find_recompiler

ROOT = Path(__file__).resolve().parents[2]
INCLUDE = ROOT / "runtime" / "include"


class RecompCTest(unittest.TestCase):
    def setUp(self):
        self.recomp = find_recompiler()
        if not self.recomp or not self.recomp.exists():
            self.skipTest("ntr-recomp is not built")
        self.cc, self.cxx = c_compiler(), compiler()
        if not self.cc or not self.cxx:
            self.skipTest("no C or C++ compiler")
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)

    def _run(self, *cmd) -> str:
        done = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, f"{cmd}\n{done.stdout}\n{done.stderr}")
        return done.stdout

    def _program(self, routines: int = 5, hook: str = "") -> Path:
        """A manifest of `routines` ARM routines: each calls the next, the last one returns 42."""
        words = []
        for k in range(routines - 1):  # push {lr}; bl next; pop {pc}
            words += [0xE92D4000, 0xEB000000, 0xE8BD8000]
        words += [0xE3A0002A, 0xE12FFF1E, 0]  # mov r0, #42; bx lr
        (self.work / "code.bin").write_bytes(b"".join(struct.pack("<I", w) for w in words))
        lines = [f"module\tmain\t0x02000000\t{self.work / 'code.bin'}",
                 f"section\t0x02000000\t{0x02000000 + 4 * len(words):#x}\tcode"]
        lines += [f"func\t{0x02000000 + 12 * k:#x}\t0xc\tarm\tfunc_{0x02000000 + 12 * k:08x}" for k in range(routines)]
        if hook:
            lines.append(f"hle\tfunc_02000000\t{hook}")
        manifest = self.work / "manifest.tsv"
        manifest.write_text("\n".join(lines) + "\n")
        return manifest

    def test_same_behaviour_as_the_cpp_code(self):
        self.assertEqual(outcome(self.recomp, self.cxx, self.work, ("--emit-c", "--routines-per-file", "40")), EXPECTED)

    def test_same_layouts_as_guest_h(self):
        fields = [("Cpu", f) for f in "r n z c v q mode thumb irq_off fiq_off spsr budget".split()]
        fields += [("FuncEntry", f) for f in "addr thumb fn slot name".split()]
        fields += [("ModuleEntry", f) for f in "name base size funcs count code code_count".split()]
        out = {}
        for kind, cc, std, include, ns in (("c", self.cc, "-std=c11", "guest_c.h", ""),
                                           ("cpp", self.cxx, "-std=c++20", "registry.h", "ntr::")):
            body = "".join(f'    printf("{t}.{f} %d\\n", (int)__builtin_offsetof({ns}{t}, {f}));\n' for t, f in fields)
            body += "".join(f'    printf("{t} %d\\n", (int)sizeof({ns}{t}));\n' for t in ("Cpu", "FuncEntry", "ModuleEntry"))
            src = self.work / f"layout.{kind}"
            src.write_text(f"#include <stdio.h>\n#include <ntr/{include}>\nint main(void) {{\n{body}    return 0;\n}}\n")
            self._run(cc, std, f"-I{INCLUDE}", src, "-o", self.work / f"layout_{kind}")
            out[kind] = self._run(self.work / f"layout_{kind}")
        self.assertEqual(out["c"], out["cpp"])

    def test_every_field_and_service_of_guest_h_is_there(self):
        """A function added to guest.h for the generated code must get its C twin."""
        def functions(text: str) -> set[str]:
            text = re.sub(r"//.*", "", text)
            return set(re.findall(r"^(?:\[\[noreturn\]\] |inline |static |_Noreturn )*(?:void|u?int\d+_t) (\w+)\(", text, re.M))
        cpp = functions((INCLUDE / "ntr" / "guest.h").read_text(encoding="utf-8")) - {"saturate"}
        text = (INCLUDE / "ntr" / "guest_c.h").read_text(encoding="utf-8")
        c = functions(text) | set(re.findall(r"^#define (\w+)\(", text, re.M))
        self.assertIn("rd32", cpp)
        self.assertEqual(cpp - c, set())

    def test_a_native_hook_gets_the_original(self):
        manifest = self._program(hook="answer")
        gen = self.work / "gen"
        self._run(self.recomp, "--emit-c", "--routines-per-file", "2", manifest, gen)
        self.assertEqual(sorted(p.name for p in gen.iterdir()),
                         ["main_0.c", "main_1.c", "main_2.c", "registry.c", "stats.txt"])
        unit = (gen / "main_1.c").read_text()
        # Only what the file names is declared: its own routines, and the one its last calls.
        self.assertEqual(re.findall(r"^void (\w+)\(Cpu\* c\);", unit, re.M),
                         ["body_fn_main_02000018", "body_fn_main_02000024",
                          "fn_main_02000018", "fn_main_02000024", "fn_main_02000030"])
        main = self.work / "main.cpp"
        main.write_text("""#include <ntr/registry.h>
#include <cstdio>
namespace ntr {
uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t g_word;
uint32_t slow_read32(uint32_t) { return g_word; }
void slow_write32(uint32_t, uint32_t v) { g_word = v; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void mod_hook_dispatch(Cpu& c, uint32_t slot, GuestFn inner) { std::printf("mod %u\\n", slot); inner(c); }
void hle_answer(Cpu& c, GuestFn orig) { orig(c); std::printf("orig %u\\n", c.r[0]); c.r[0]++; }
}
int main() {
    ntr::Cpu c{};
    ntr::g_mod_hook_flags[4] = 1;
    const ntr::ModuleEntry& m = ntr::kRecompModules[0];
    m.funcs[0].fn(c);
    std::printf("%s %u %u %u r0 %u\\n", m.name, ntr::kRecompModuleCount, m.count, ntr::kModHookSlots, c.r[0]);
}
""")
        objects = []
        for c in gen.glob("*.c"):
            objects.append(self.work / f"{c.stem}.o")
            self._run(self.cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", f"-I{INCLUDE}", "-c", c, "-o", objects[-1])
        exe = self.work / ("hook.exe" if os.name == "nt" else "hook")
        self._run(self.cxx, "-std=c++20", f"-I{INCLUDE}", main, *objects, "-o", exe)
        self.assertEqual(self._run(exe).split("\n"), ["mod 4", "orig 42", "main 1 5 5 r0 43", ""])

    def test_changing_language_leaves_nothing_of_the_other(self):
        manifest, gen = self._program(), self.work / "gen"
        self._run(self.recomp, "--emit-c", manifest, gen)
        (gen / "notes.h").write_text("not ours\n")
        self._run(self.recomp, manifest, gen)
        cpp = {"funcs.h", "main_0.cpp", "registry.cpp", "stats.txt", "notes.h"}
        self.assertEqual({p.name for p in gen.iterdir()}, cpp)
        self._run(self.recomp, "--emit-c", manifest, gen)
        self.assertEqual({p.name for p in gen.iterdir()}, {"main_0.c", "registry.c", "stats.txt", "notes.h"})

    def test_an_option_after_the_manifest_is_refused(self):
        done = subprocess.run([str(self.recomp), str(self._program()), "--emit-c"], cwd=self.work, capture_output=True)
        self.assertEqual(done.returncode, 2)
        self.assertFalse((self.work / "--emit-c").exists())

    def test_bad_routines_per_file(self):
        manifest = self._program()
        for bad in ("0", "-1", "x", "", "9999999"):
            with self.subTest(bad=bad):
                done = subprocess.run([str(self.recomp), "--routines-per-file", bad, str(manifest), str(self.work / "g")],
                                      capture_output=True, text=True)
                self.assertEqual(done.returncode, 2)
                self.assertFalse((self.work / "g").exists())


if __name__ == "__main__":
    unittest.main()
