"""ntr-recomp: a hooked code blob is one function, equal to the interpreter (roadmap 4.9).

The Mobiclip decoder of IE1 and IE2 is hand-written ARM: tables of offsets, return addresses put in
lr by hand, jumps to addresses made in two steps. The blob below was written for this test (it is
not game code) and does all of that, plus one jump the translator cannot foresee, which must go on
in the interpreter. Each start state runs both ways: registers, flags, memory and the moments when
time advances (poll) must be the same, in C++ and in C (--emit-c).

Needs ntr-recomp built (any build directory), a C and a C++20 compiler; about 10 seconds.
"""
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_recomp_semantics import c_compiler, compiler
from .test_recomp_switch import find_recompiler

ROOT = Path(__file__).resolve().parents[2]
BASE = 0x02000000
HIDDEN = 0xB8  # reached only through a constant in a register
FAR = 0x1B4    # reached through "add r2, pc, #lo; add r2, r2, #hi"
WORDS = [
    0xEA000004,  # 00        b start
    0x00000050, 0x00000058, 0x00000060, 0x00000074, 0x0000008C,  # 04 table: offsets from here
    0xE92D4070,  # 18 start: push {r4, r5, r6, lr}
    0xE3A04000,  # 1c        mov r4, #0
    0xE1A06000,  # 20        mov r6, r0
    0xE2065007,  # 24 next:  and r5, r6, #7
    0xE3550005,  # 28        cmp r5, #5
    0xAA000004,  # 2c        bge skip
    0xE24F3034,  # 30        sub r3, pc, #0x34      ; the table
    0xE28FE004,  # 34        add lr, pc, #4         ; back
    0xE7932105,  # 38        ldr r2, [r3, r5, lsl #2]
    0xE082F003,  # 3c        add pc, r2, r3
    0xEB000016,  # 40 back:  bl mix
    0xE1B061A6,  # 44 skip:  lsrs r6, r6, #3
    0x1AFFFFF5,  # 48        bne next
    0xE1A00004,  # 4c        mov r0, r4
    0xE8BD8070,  # 50        pop {r4, r5, r6, pc}
    0xE0944001,  # 54 op 0:  adds r4, r4, r1
    0xE1A0F00E,  # 58        mov pc, lr
    0xE02443E1,  # 5c op 1:  eor r4, r4, r1, ror #7
    0xE12FFF1E,  # 60        bx lr
    0xE3A02006,  # 64 op 2:  mov r2, #6
    0xE0844182,  # 68        add r4, r4, r2, lsl #3
    0xE2522001,  # 6c        subs r2, r2, #1
    0x1AFFFFFC,  # 70        bne 68
    0x01A0F00E,  # 74        moveq pc, lr
    0xE28F2034,  # 78 op 3:  add r2, pc, #0x34
    0xE2822C01,  # 7c        add r2, r2, #0x100
    0xE3540000,  # 80        cmp r4, #0
    0xA1A0F002,  # 84        movge pc, r2           ; far
    0xE50D400C,  # 88        str r4, [sp, #-12]
    0xE1A0F00E,  # 8c        mov pc, lr
    0xE5132004,  # 90 op 4:  ldr r2, [r3, #-4]
    0xE3A02402,  # 94        mov r2, #0x02000000
    0xE38220B8,  # 98        orr r2, r2, #0xb8
    0xE12FFF12,  # 9c        bx r2                  ; hidden
    0xE92D4010,  # a0 mix:   push {r4, lr}
    0xE0020194,  # a4        mul r2, r4, r1
    0xE14D20B2,  # a8        strh r2, [sp, #-2]
    0xE15D20F2,  # ac        ldrsh r2, [sp, #-2]
    0xE0811002,  # b0        add r1, r1, r2
    0xE8BD8010,  # b4        pop {r4, pc}
    0xE1E04004,  # b8 hidden: mvn r4, r4
    0xE2444003,  # bc        sub r4, r4, #3
    0xE1A0F00E,  # c0        mov pc, lr
]
WORDS += [0] * (FAR // 4 - len(WORDS)) + [
    0xE264404D,  # 1b4 far:  rsb r4, r4, #77
    0xE1A0F00E,  # 1b8       mov pc, lr
]

HARNESS = r"""
#include <ntr/registry.h>

#include <cstdio>
#include <cstring>

namespace ntr {
void interpret_arm(Cpu& c, uint32_t entry);

uint8_t* g_read_pages[1u << 20];  // all null: every access takes the slow path below
uint8_t* g_write_pages[1u << 20];
static uint8_t g_mem[0x10000];
static uint64_t g_hash;
static int g_polls;
static bool g_native;

static void mix(uint64_t v) { g_hash = (g_hash ^ v) * 0x100000001B3ull; }
static void mix_state(const Cpu& c) {
    for (int i = 0; i < 15; i++) mix(c.r[i]);
    mix(c.n | c.z << 1 | c.c << 2 | c.v << 3 | c.q << 4);
    mix(uint32_t(c.budget));
}
uint32_t slow_read32(uint32_t a) { uint32_t v; std::memcpy(&v, g_mem + (a & 0xFFFC), 4); return v; }
uint16_t slow_read16(uint32_t a) { uint16_t v; std::memcpy(&v, g_mem + (a & 0xFFFE), 2); return v; }
uint8_t slow_read8(uint32_t a) { return g_mem[a & 0xFFFF]; }
void slow_write32(uint32_t a, uint32_t v) { mix(a); mix(v); std::memcpy(g_mem + (a & 0xFFFC), &v, 4); }
void slow_write16(uint32_t a, uint16_t v) { mix(a); mix(v); std::memcpy(g_mem + (a & 0xFFFE), &v, 2); }
void slow_write8(uint32_t a, uint8_t v) { mix(a); mix(v); g_mem[a & 0xFFFF] = v; }
uint32_t cpsr_read(const Cpu&) { return 0; }
void cpsr_write(Cpu&, uint32_t, uint32_t) {}
uint32_t spsr_read(const Cpu&) { return 0; }
void spsr_write(Cpu&, uint32_t, uint32_t) {}
void swi(Cpu&, uint32_t) {}
void mcr(Cpu&, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
uint32_t mrc(Cpu&, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }
void call_indirect(Cpu& c, uint32_t t) { unhandled(c, t, "call_indirect"); }
void mod_hook_dispatch(Cpu& c, uint32_t, GuestFn inner) { inner(c); }
void trace_enter(uint32_t) {}
// An interrupt sees the registers, and may change them.
void poll(Cpu& c) { g_polls++; mix(19); mix_state(c); c.budget = 5; c.r[12] += 3; }
void exception_return(Cpu&) {}
[[noreturn]] void unhandled(Cpu&, uint32_t pc, const char* what) {
    std::printf("unhandled %08x %s\n", pc, what);
    std::exit(1);
}
void hle_blob(Cpu& c, GuestFn orig) {
    if (g_native) orig(c);
    else interpret_arm(c, 0x02000000u);
}
}  // namespace ntr

int main(int, char** argv) {
    using namespace ntr;
    uint8_t code[0x1000];
    std::FILE* f = std::fopen(argv[1], "rb");
    const size_t size = std::fread(code, 1, sizeof code, f);
    std::fclose(f);
    int runs = 0, polls = 0;
    uint32_t seed = 12345;
    auto next = [&] { return seed = seed * 1664525u + 1013904223u; };
    // The return address: ARM, Thumb, and one inside the blob (which the interpreter must then run whole).
    const uint32_t stops[] = {0x02008000u, 0x02008001u, 0x02000050u};
    for (int k = 0; k < 3000; k++) {
        Cpu start{};
        for (uint32_t& r : start.r) r = next();
        start.r[0] = next() >> (k % 24);
        start.r[13] = 0x0200F000u;
        start.r[14] = stops[k % 16 == 15 ? 2 : k % 2];
        start.n = k & 1; start.z = k >> 1 & 1; start.c = k >> 2 & 1; start.v = k >> 3 & 1;
        start.budget = k % 7;
        uint64_t hash[2];
        for (int way = 0; way < 2; way++) {
            std::memset(g_mem, 0, sizeof g_mem);
            std::memcpy(g_mem, code, size);
            g_hash = 0xCBF29CE484222325ull;
            g_native = way == 1;
            Cpu c = start;
            kRecompModules[0].funcs[0].fn(c);
            mix_state(c);
            for (uint8_t b : g_mem) mix(b);
            hash[way] = g_hash;
        }
        if (hash[0] != hash[1]) { std::printf("run %d differs (r0 %08x)\n", k, start.r[0]); return 1; }
        runs++;
    }
    polls = g_polls;
    std::printf("%d runs the same, %s\n", runs, polls > 1000 ? "time advanced" : "time stood still");
    return 0;
}
"""


class RecompBlobTest(unittest.TestCase):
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
        size = 4 * len(WORDS)
        (self.work / "code.bin").write_bytes(struct.pack(f"<{len(WORDS)}I", *WORDS))
        (self.work / "manifest.tsv").write_text(
            f"module\tmain\t{BASE:#x}\t{self.work / 'code.bin'}\n"
            f"section\t{BASE:#x}\t{BASE + size:#x}\tcode\n"
            f"func\t{BASE:#x}\t{size:#x}\tarm\tblob_main_02000000\n"
            "hle\tblob_main_02000000\tblob\n")

    def _run(self, *cmd) -> subprocess.CompletedProcess:
        done = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, f"{cmd}\n{done.stdout}\n{done.stderr}")
        return done

    def _translate(self, *options) -> str:
        self._run(self.recomp, *options, self.work / "manifest.tsv", self.work / "gen")
        return "".join(p.read_text() for p in sorted((self.work / "gen").glob("main_*.c*")))

    def test_one_function_with_every_place_a_jump_may_reach(self):
        code = self._translate()
        self.assertEqual((self.work / "gen" / "stats.txt").read_text().splitlines()[0], "functions 1")
        for place in (0x40, 0x44, 0x54, 0x5C, 0x64, 0x78, 0x90, FAR):  # returns, the five operations, far
            self.assertIn(f"case {place // 4}: goto L_{BASE + place:08x};", code)
        self.assertNotIn(f"case {HIDDEN // 4}:", code)
        self.assertNotIn("call_indirect", code)

    def _compare(self, *options):
        self._translate(*options)
        (self.work / "main.cpp").write_text("#include <cstdlib>\n" + HARNESS)
        objects = []
        flags = ["-O1", "-w", "-fno-strict-aliasing", f"-I{ROOT / 'runtime' / 'include'}"]
        for src in [*sorted((self.work / "gen").glob("*.c*")), self.work / "main.cpp",
                    ROOT / "runtime" / "src" / "interp.cpp"]:
            tool = [self.cc, "-std=c11"] if src.suffix == ".c" else [self.cxx, "-std=c++20"]
            objects.append(self.work / (src.name + ".o"))
            self._run(*tool, *flags, "-c", src, "-o", objects[-1])
        self._run(self.cxx, *objects, "-o", self.work / "blob")
        done = self._run(self.work / "blob", self.work / "code.bin")
        self.assertEqual(done.stdout.strip(), "3000 runs the same, time advanced")
        # Told once, not at each of the jumps there; the return address inside the blob runs it from its start.
        self.assertEqual(sorted(done.stderr.split("\n")), sorted([
            "", f"[blob] no translation at {BASE + HIDDEN:08x}: interpreted from there",
            f"[blob] no translation at {BASE:08x}: interpreted from there"]))

    def test_same_as_the_interpreter(self):
        self._compare()

    def test_same_as_the_interpreter_in_c(self):
        self._compare("--emit-c")


if __name__ == "__main__":
    unittest.main()
