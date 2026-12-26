"""ntr-recomp: what translated code does, checked on random ARM and Thumb routines.

tools/tests/recomp/random_code.py writes a program of random routines (fixed seed),
ntr-recomp translates it, and tools/tests/recomp/harness.cpp runs every routine from six
start states with a stand-in runtime. The hash of all the results must not change: it was
taken when the translator was rewritten (roadmap 6.4) and is the same for the old
translator and the new one. A change to the generated code that changes what a routine
does changes the hash. If such a change is wanted, explain it in the commit and update
EXPECTED.

Needs ntr-recomp built (any build directory) and a C++20 compiler; about 15 seconds.
"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from .test_recomp_switch import find_recompiler

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent / "recomp"
SEED, ROUTINES = 2026, 300
# Updated after ARM decoder/translator fixes (roadmap 1.7.c):
# - op=8..11 with S=0 and BKPT decode as undefined instead of TST/TEQ/CMP/CMN
# - LDRD/STRD guard odd and r14/r15 registers
# - MRC to r15 updates N/Z/C/V flags
# - user-bank LDM^/STM^ with r13/r14 transfer through mode 0x1F
# - Wave 2 (ARM-08/09, CFG-04): Thumb empty PUSH/POP decode as undefined; exception returns
#   preserve NZCV before exception_return and dispatch non-LR targets via call_indirect;
#   CFG exploration stops on unconditional Undefined instead of translating dead trailing bytes.
# - Wave 3 (ARM-11/12, CFG-06): critical ARM/Thumb SBZ fields (MUL/SMUL/halfword/MOV/CMP/BX/BLX
#   and Thumb BLX odd target), isolated BL/BLX prefixes/suffixes, and Thumb/ARM mode mismatches
#   in direct branches/fall-throughs are now rejected instead of silently mis-translated.
EXPECTED = "5d4053370c5d962f4f6258131311bd671294891e7b43a7cace53461df102d8df"


def compiler():
    for name in (os.environ.get("CXX"), "c++", "g++", "clang++"):
        if name and shutil.which(name):
            return shutil.which(name)
    return None


def c_compiler():
    for name in (os.environ.get("CC"), "cc", "gcc", "clang"):
        if name and shutil.which(name):
            return shutil.which(name)
    return None


def generated_inputs(gen: Path, work: Path, *flags: str) -> list[str]:
    """What to give the C++ compiler for the code in `gen`: its C++ files, and the objects of its
    C files (ntr-recomp --emit-c). The test runtimes throw through the routines, which a C
    compiler allows with -fexceptions."""
    objects = []
    for c in sorted(gen.glob("*.c")):
        objects.append(work / f"{c.stem}.o")
        subprocess.run([c_compiler(), "-std=c11", "-fexceptions", *flags, f"-I{ROOT / 'runtime' / 'include'}",
                        "-c", str(c), "-o", str(objects[-1])], check=True, capture_output=True, text=True)
    return [str(p) for p in (*sorted(gen.glob("*.cpp")), *objects)]


def outcome(recomp: Path, cxx: str, work: Path, options: tuple[str, ...] = ()) -> str:
    sys.path.insert(0, str(HERE))
    try:
        import random_code
    finally:
        sys.path.pop(0)
    manifest = random_code.write(SEED, ROUTINES, work)
    gen = work / "gen"
    subprocess.run([str(recomp), *options, str(manifest), str(gen)], check=True, capture_output=True)
    exe = work / ("harness.exe" if os.name == "nt" else "harness")
    subprocess.run([cxx, "-std=c++20", "-O1", "-w", "-DNTR_TRACE", f"-I{ROOT / 'runtime' / 'include'}", f"-I{gen}",
                    "-o", str(exe), *generated_inputs(gen, work, "-O1", "-w", "-DNTR_TRACE"), str(HERE / "harness.cpp")],
                   check=True, capture_output=True)
    out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
    return hashlib.sha256(out.encode()).hexdigest()


def translate_words(recomp: Path, words: list[int], thumb: bool = False) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        fmt = "<H" if thumb else "<I"
        raw = b"".join(struct.pack(fmt, w) for w in words)
        (work / "code.bin").write_bytes(raw)
        end = 0x02000000 + len(raw)
        mode = "thumb" if thumb else "arm"
        (work / "manifest.tsv").write_text(
            f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
            f"section\t0x02000000\t{end:#x}\tcode\n"
            f"func\t0x02000000\t{len(raw):#x}\t{mode}\tfunc_02000000\n")
        gen = work / "gen"
        subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)], check=True, capture_output=True)
        return "".join(p.read_text() for p in sorted(gen.glob("main_*.cpp")))


class RecompSemanticsTest(unittest.TestCase):
    def _need_recompiler(self) -> Path:
        recomp = find_recompiler()
        if not recomp or not recomp.exists():
            self.skipTest("ntr-recomp is not built")
        return recomp

    def _need_compiler(self) -> str:
        cxx = compiler()
        if not cxx:
            self.skipTest("no C++ compiler")
        return cxx

    def test_random_routines_do_what_they_always_did(self):
        recomp, cxx = self._need_recompiler(), self._need_compiler()
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(outcome(recomp, cxx, Path(tmp)), EXPECTED)

    def test_bkpt_and_misc_s0_are_unhandled(self):
        recomp = self._need_recompiler()
        cases = (
            (0xE1200070, "arm bkpt"),
            (0xE1212374, "arm bkpt"),
            (0xE1000010, "arm misc undefined"),
            (0xE3000000, "arm misc undefined"),
            (0xE3400000, "arm misc undefined"),
        )
        for word, reason in cases:
            with self.subTest(word=f"{word:#010x}"):
                # CFG-04: unconditional Undefined stops exploration before the trailing MOV/BX.
                code = translate_words(recomp, [word, 0xE3A0002A, 0xE12FFF1E])
                self.assertIn(f'unhandled(c, 0x02000000u, "{reason}")', code)
                self.assertNotIn("0x0000002Au", code)
                self.assertNotIn("set_nz", code)
                self.assertNotIn("sub_flags", code)

        # Conditional Undefined in ARM still falls through when the condition is false.
        cond_code = translate_words(recomp, [0x01000010, 0xE3A0002A, 0xE12FFF1E])
        self.assertIn('if (c.z) unhandled(c, 0x02000000u, "arm misc undefined");', cond_code)
        self.assertIn("0x0000002Au", cond_code)

    def test_ldrd_strd_bounds_and_valid_even_regs(self):
        recomp = self._need_recompiler()
        valid = translate_words(recomp, [0xE1C020D0, 0xE1C020F0, 0xE12FFF1E])
        self.assertIn("c.r[2] = v0; c.r[3] = v1;", valid)
        self.assertIn("wr32(a, c.r[2]); wr32(a + 4, c.r[3]);", valid)
        for word in (0xE1C030D0, 0xE1C030F0, 0xE1C0E0D0, 0xE1C0E0F0):
            with self.subTest(word=f"{word:#010x}"):
                code = translate_words(recomp, [word, 0xE12FFF1E])
                self.assertIn('unhandled(c, 0x02000000u, "arm doubleword transfer with odd/r14")', code)
                self.assertNotIn("c.r[15] = v1;", code)

    def test_thumb_empty_push_pop_undefined_and_flow_stop(self):
        recomp = self._need_recompiler()
        # ARM-08 & CFG-04: Thumb PUSH {} (0xB400) and POP {} (0xBC00) decode as Undefined and stop CFG.
        for half in (0xB400, 0xBC00):
            with self.subTest(half=f"{half:#06x}"):
                code = translate_words(recomp, [half, 0x202A, 0x4770], thumb=True)
                self.assertIn('unhandled(c, 0x02000000u, "thumb push/pop with empty list")', code)
                self.assertNotIn("0x0000002Au", code)
        # Valid PUSH {lr} (0xB500), POP {pc} (0xBD00), PUSH {r0} (0xB401), POP {r0} (0xBC01) still translate.
        valid = translate_words(recomp, [0xB500, 0xB401, 0xBC01, 0xBD00], thumb=True)
        self.assertNotIn("unhandled", valid)
        self.assertIn("wr32(a, c.r[14]);", valid)
        self.assertIn("c.r[0] = rd32(a);", valid)

    def test_bx_pc_arm_and_thumb(self):
        recomp = self._need_recompiler()
        # ARM: BX PC at 0x02000000 jumps to 0x02000008 (skipping 0x02000004).
        arm_code = translate_words(recomp, [0xE12FFF1F, 0xE3A00001, 0xE3A0002A, 0xE12FFF1E])
        self.assertIn("goto L_02000008;", arm_code)
        self.assertIn("L_02000008:", arm_code)
        self.assertNotIn("c.r[15]", arm_code)

        # Thumb-to-ARM inline veneer: NOP at 0x02000000, BX PC (0x4778) at 0x02000002 ->
        # Align(0x02000006, 4) == 0x02000004, where ARM "mov r0, #7; bx lr" lives.
        thumb_inline = translate_words(recomp, [0x46C0, 0x4778, 0x0007, 0xE3A0, 0xFF1E, 0xE12F], thumb=True)
        self.assertIn("fn_main_02000004(c); return;", thumb_inline)
        self.assertIn("// sub_02000004 (arm)", thumb_inline)
        self.assertNotIn("0x02000006u", thumb_inline)

        # Thumb BX PC at function end targeting outside routine: aligned 0x02000004, not 0x02000006.
        thumb_ext = translate_words(recomp, [0x46C0, 0x4778], thumb=True)
        self.assertIn("call_indirect(c, 0x02000004u);", thumb_ext)
        self.assertNotIn("0x02000006u", thumb_ext)

    def test_mrc_r15_updates_flags(self):
        recomp = self._need_recompiler()
        # MRC p15, 0, r15, c0, c0, 0 ; BX LR
        code = translate_words(recomp, [0xEE10FF10, 0xE12FFF1E])
        self.assertIn("uint32_t v = mrc(c, 15, 0, 0, 0, 0);", code)
        self.assertIn("c.n = v >> 31; c.z = (v >> 30) & 1; c.c = (v >> 29) & 1; c.v = (v >> 28) & 1;", code)
        self.assertNotIn("unhandled", code)

    def test_ldr_pc_sp_respects_keeps_lr(self):
        recomp = self._need_recompiler()
        # Without saving LR (DS Protect gate pattern): LDR pc, [sp], #4 must jump indirectly.
        gate = translate_words(recomp, [0xE52D0004, 0xE49DF004])
        self.assertIn("call_indirect(c, v); return;", gate)
        # With STR lr, [sp, #-4]!: LDR pc, [sp], #4 is a normal function return.
        ret = translate_words(recomp, [0xE52DE004, 0xE49DF004])
        self.assertNotIn("call_indirect", ret)
        self.assertIn(" return; }", ret)

    def test_user_bank_ldm_stm_executes_against_cpu_banks(self):
        recomp, cxx = self._need_recompiler(), self._need_compiler()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # fn_main_02000000: STMIA r0, {r13, r14}^ ; LDMIA r1, {r13, r14}^ ; BX LR
            words = [0xE8C06000, 0xE8D16000, 0xE12FFF1E]
            (work / "code.bin").write_bytes(b"".join(struct.pack("<I", w) for w in words))
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "section\t0x02000000\t0x0200000c\tcode\n"
                "func\t0x02000000\t0xc\tarm\tfunc_02000000\n")
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)], check=True, capture_output=True)
            driver = work / "driver.cpp"
            driver.write_text(
                '#include "funcs.h"\n'
                '#include <cstdio>\n'
                '#include <cstring>\n'
                'namespace ntr {\n'
                'uint8_t* g_read_pages[1u << 20];\n'
                'uint8_t* g_write_pages[1u << 20];\n'
                'static uint8_t mem[256];\n'
                'uint32_t slow_read32(uint32_t a) { uint32_t v; std::memcpy(&v, mem + (a & 0xFCu), 4); return v; }\n'
                'uint16_t slow_read16(uint32_t) { return 0; }\n'
                'uint8_t slow_read8(uint32_t) { return 0; }\n'
                'void slow_write32(uint32_t a, uint32_t v) { std::memcpy(mem + (a & 0xFCu), &v, 4); }\n'
                'void slow_write16(uint32_t, uint16_t) {}\n'
                'void session_end(const char*) {}\n'
                'void slow_write8(uint32_t, uint8_t) {}\n'
                'void swi(Cpu&, uint32_t) {}\n'
                'void call_indirect(Cpu&, uint32_t) {}\n'
                'void poll(Cpu&) {}\n'
                'void log_printf(const char*, ...) {}\n'
                'uint8_t g_mod_hook_flags[64];\n'  # native mod hooks (NTR_HOOK_GATE): none here
                'void mod_hook_dispatch(Cpu& c, uint32_t, GuestFn inner) { inner(c); }\n'
                '}\n'
                'int main() {\n'
                '    using namespace ntr;\n'
                '    Cpu c{};\n'
                '    c.mode = 0x1Fu;\n'
                '    c.r[13] = 0x11111111u; c.r[14] = 0x22222222u;\n'
                '    cpsr_write(c, 0x12u, 0x1Fu);  // enter IRQ mode\n'
                '    c.r[13] = 0xAAAA0000u; c.r[14] = 0xBBBB0000u;\n'
                '    wr32(0x40u, 0x33333333u); wr32(0x44u, 0x44444444u);\n'
                '    c.r[0] = 0x20u; c.r[1] = 0x40u;\n'
                '    fn_main_02000000(c);\n'
                '    if (c.mode != 0x12u || c.r[13] != 0xAAAA0000u || c.r[14] != 0xBBBB0000u) return 1;\n'
                '    if (rd32(0x20u) != 0x11111111u || rd32(0x24u) != 0x22222222u) return 2;\n'
                '    cpsr_write(c, 0x1Fu, 0x1Fu);  // back to System mode\n'
                '    if (c.r[13] != 0x33333333u || c.r[14] != 0x44444444u) return 3;\n'
                '    std::printf("ok\\n");\n'
                '    return 0;\n'
                '}\n')
            exe = work / ("driver.exe" if os.name == "nt" else "driver")
            src = ROOT / "runtime" / "src"
            build = subprocess.run(
                [cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", f"-I{ROOT / 'runtime' / 'include'}", f"-I{src}",
                 f"-I{gen}", str(gen / "main_0.cpp"), str(src / "cpu.cpp"), str(driver), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_cross_module_callee_owner_and_overlay_isolation(self):
        recomp = self._need_recompiler()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # main at 0x02000000: two instructions; 0x02000004 is an inner target.
            (work / "main.bin").write_bytes(struct.pack("<II", 0xE3A00001, 0xE12FFF1E))
            # ov001 at 0x02100000: B 0x02000004 (offset = (0x02000004 - 0x02100008)/4 = -0x40001)
            off = ((0x02000004 - 0x02100008) >> 2) & 0xFFFFFF
            (work / "ov001.bin").write_bytes(struct.pack("<I", 0xEA000000 | off))
            # ov002 shares the exact same base 0x02100000!
            (work / "ov002.bin").write_bytes(struct.pack("<I", 0xE12FFF1E))
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'main.bin'}\n"
                "func\t0x02000000\t0x8\tarm\tmain_fn\n"
                f"module\tov001\t0x02100000\t{work / 'ov001.bin'}\n"
                "func\t0x02100000\t0x4\tarm\tov1_fn\n"
                f"module\tov002\t0x02100000\t{work / 'ov002.bin'}\n"
                "func\t0x02100000\t0x4\tarm\tov2_fn\n")
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)], check=True, capture_output=True)
            funcs_h = (gen / "funcs.h").read_text()
            ov1_cpp = (gen / "ov001_0.cpp").read_text()
            self.assertIn("void fn_ov001_02100000(ntr::Cpu& c);", funcs_h)
            self.assertIn("void fn_ov002_02100000(ntr::Cpu& c);", funcs_h)
            # Inner entry in main was discovered from ov001's branch and called via main's symbol.
            self.assertIn("void fn_main_02000004(ntr::Cpu& c);", funcs_h)
            self.assertIn("fn_main_02000004(c);", ov1_cpp)

    def test_arm_runtime_interp_guest_dispatch(self):
        cxx = self._need_compiler()
        src = ROOT / "runtime" / "src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("arm_runtime_test.exe" if os.name == "nt" else "arm_runtime_test")
            build = subprocess.run(
                [cxx, "-std=c++20", "-O2", "-fstrict-aliasing", "-Wall", "-Wextra",
                 f"-I{ROOT / 'runtime' / 'include'}", f"-I{src}",
                 str(src / "interp.cpp"), str(src / "dispatch.cpp"),
                 str(ROOT / "tools" / "tests" / "cpp" / "arm_runtime_test.cpp"),
                 "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_cpu_cpsr_write_thumb_and_exception_return_dispatch(self):
        # ARM-03, PERF-04, ARM-09: verify real runtime/src/cpu.cpp + dispatch.cpp + generated code.
        recomp, cxx = self._need_recompiler(), self._need_compiler()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # 0x02000000 (arm): MOVS pc, r0      (0xE1B0F000) -> dispatch to ARM/Thumb target with SPSR->CPSR
            # 0x02000004 (arm): SUBS pc, lr, #4  (0xE25EF004) -> dispatch to (lr-4) without corrupting NZCV
            # 0x02000008 (arm): MOVS pc, lr      (0xE1B0F00E) -> return to caller with SPSR->CPSR
            # 0x0200000C (arm): LDMIA r0, {r1, pc}^ (0xE8D08002) -> dispatch with SPSR->CPSR
            # 0x02000010 (arm): target_arm:   MOV r3, #0x41 ; BX LR
            # 0x02000018 (thumb): target_thumb: MOV r3, #0x54 ; BX LR
            raw = struct.pack("<IIIIIIHH",
                              0xE1B0F000, 0xE25EF004, 0xE1B0F00E, 0xE8D08002,
                              0xE3A03041, 0xE12FFF1E,
                              0x2354, 0x4770)
            (work / "code.bin").write_bytes(raw)
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                f"section\t0x02000000\t{0x02000000 + len(raw):#x}\tcode\n"
                "func\t0x02000000\t0x4\tarm\tmovs_r0\n"
                "func\t0x02000004\t0x4\tarm\tsubs_lr\n"
                "func\t0x02000008\t0x4\tarm\tmovs_lr\n"
                "func\t0x0200000c\t0x4\tarm\tldm_exc\n"
                "func\t0x02000010\t0x8\tarm\ttarget_arm\n"
                "func\t0x02000018\t0x4\tthumb\ttarget_thumb\n")
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)], check=True, capture_output=True)
            generated = (gen / "main_0.cpp").read_text()
            # ARM-09: no NZCV flag mutation (set_nz / sub_flags) before exception_return.
            self.assertNotIn("sub_flags", generated)
            self.assertNotIn("set_nz(c, res); exception_return", generated)
            driver = work / "driver.cpp"
            driver.write_text(
                '#include "funcs.h"\n'
                '#include "cpu_state.h"\n'
                '#include "runtime.h"\n'
                '#include <cstdio>\n'
                '#include <cstring>\n'
                'namespace ntr {\n'
                'uint8_t* g_read_pages[1u << 20];\n'
                'uint8_t* g_write_pages[1u << 20];\n'
                'static uint8_t mem[256];\n'
                'uint32_t slow_read32(uint32_t a) { uint32_t v; std::memcpy(&v, mem + (a & 0xFCu), 4); return v; }\n'
                'uint16_t slow_read16(uint32_t) { return 0; }\n'
                'uint8_t slow_read8(uint32_t) { return 0; }\n'
                'void slow_write32(uint32_t a, uint32_t v) { std::memcpy(mem + (a & 0xFCu), &v, 4); }\n'
                'void slow_write16(uint32_t, uint16_t) {}\n'
                'void session_end(const char*) {}\n'
                'void slow_write8(uint32_t, uint8_t) {}\n'
                'void swi(Cpu&, uint32_t) {}\n'
                'void poll(Cpu&) {}\n'
                'void log_printf(const char*, ...) {}\n'
                'void session_event(const char*, ...) {}\n'
                'void discord_overlay_loaded() {}\n'
                '}\n'
                'int main() {\n'
                '    using namespace ntr;\n'
                '    // ARM-03: cpsr_write updates c.thumb with and without mode switch.\n'
                '    cpu_reset(0x1Fu);\n'
                '    Cpu& c = cpu();\n'
                '    cpsr_write(c, 0x20u, 0x20u);\n'
                '    if (c.thumb != 1u || (cpsr_read(c) & 0x20u) != 0x20u) return 1;\n'
                '    cpsr_write(c, 0x00u, 0x20u);\n'
                '    if (c.thumb != 0u) return 2;\n'
                '    // PERF-04: clz32.\n'
                '    if (clz32(0u) != 32u || clz32(1u) != 31u || clz32(0x80000000u) != 0u) return 3;\n'
                '    // ARM-09: MOVS pc, r0 jumps to Thumb target with SPSR.T=1.\n'
                '    cpsr_write(c, 0x12u, 0x1Fu);\n'
                '    c.spsr = 0xA000003Fu;  // N=1, C=1, T=1, System\n'
                '    c.r[0] = 0x02000018u;  // target_thumb (even address, Thumb from SPSR.T!)\n'
                '    c.r[3] = 0;\n'
                '    fn_main_02000000(c);\n'
                '    if (c.mode != 0x1Fu || c.thumb != 1u || c.r[3] != 0x54u) return 4;\n'
                '    // ARM-09: SUBS pc, lr, #4 dispatches to target_arm with SPSR->CPSR.\n'
                '    cpsr_write(c, 0x12u, 0x3Fu);\n'
                '    c.spsr = 0x5000001Fu;  // Z=1, V=1, T=0, System\n'
                '    c.r[14] = 0x02000014u; // target_arm + 4\n'
                '    c.r[3] = 0;\n'
                '    fn_main_02000004(c);\n'
                '    if (c.mode != 0x1Fu || c.thumb != 0u || c.z != 1u || c.v != 1u || c.r[3] != 0x41u) return 5;\n'
                '    // ARM-09: MOVS pc, lr returns to caller with SPSR->CPSR.\n'
                '    cpsr_write(c, 0x12u, 0x3Fu);\n'
                '    c.spsr = 0x9000003Fu;  // N=1, V=1, T=1, System\n'
                '    c.r[14] = 0x02009998u;\n'
                '    fn_main_02000008(c);\n'
                '    if (c.mode != 0x1Fu || c.thumb != 1u || c.n != 1u || c.v != 1u) return 6;\n'
                '    // ARM-09: LDMIA r0, {r1, pc}^ dispatches to target_arm with SPSR->CPSR.\n'
                '    wr32(0x40u, 0xBEEFu); wr32(0x44u, 0x02000010u);\n'
                '    cpsr_write(c, 0x12u, 0x3Fu);\n'
                '    c.spsr = 0x6000001Fu;  // Z=1, C=1, T=0, System\n'
                '    c.r[0] = 0x40u; c.r[1] = 0; c.r[3] = 0;\n'
                '    fn_main_0200000c(c);\n'
                '    if (c.mode != 0x1Fu || c.thumb != 0u || c.r[1] != 0xBEEFu || c.r[3] != 0x41u) return 7;\n'
                '    std::printf("ok\\n");\n'
                '    return 0;\n'
                '}\n')
            exe = work / ("driver.exe" if os.name == "nt" else "driver")
            src = ROOT / "runtime" / "src"
            build = subprocess.run(
                [cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                 f"-I{ROOT / 'runtime' / 'include'}", f"-I{src}", f"-I{gen}",
                 str(gen / "main_0.cpp"), str(gen / "registry.cpp"),
                 str(src / "cpu.cpp"), str(src / "dispatch.cpp"), str(driver), "-o", str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)

    def test_mutable_data_bss_blocks_pc_relative_folding(self):
        # PIP-01: PC-relative loads into data/bss must read live RAM, while rodata/code still fold.
        recomp = self._need_recompiler()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # Layout at 0x02000000:
            # 0x00..0x18 (code):
            #   0x00 (arm):   ldr r0, [pc, #0x18] -> 0x20 (rodata) => FOLDED (0x11111111)
            #   0x04 (arm):   ldr r1, [pc, #0x18] -> 0x24 (data)   => NOT folded (ldr32)
            #   0x08 (arm):   ldr r2, [pc, #0x18] -> 0x28 (bss)    => NOT folded (ldr32)
            #   0x0C (arm):   bx lr
            #   0x10 (thumb): ldr r0, [pc, #0x0C] -> (0x14 & ~3)+0x0C = 0x20 (rodata) => FOLDED
            #   0x12 (thumb): ldr r1, [pc, #0x10] -> (0x14 & ~3)+0x10 = 0x24 (data)   => rd32(0x02000024u)
            #   0x14 (thumb): ldr r2, [pc, #0x10] -> (0x18 & ~3)+0x10 = 0x28 (bss)    => rd32(0x02000028u)
            #   0x16 (thumb): bx lr
            #   0x18..0x1F: padding
            # 0x20 (rodata): 0x11111111
            # 0x24 (data):   0x22222222
            # 0x28 (bss):    0x33333333 (nonzero bytes in binary to prove it is NOT folded!)
            raw = struct.pack("<IIIIHHHHIIIII",
                              0xE59F0018, 0xE59F1018, 0xE59F2018, 0xE12FFF1E,
                              0x4803, 0x4904, 0x4A04, 0x4770,
                              0, 0,
                              0x11111111, 0x22222222, 0x33333333)
            (work / "code.bin").write_bytes(raw)
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "section\t0x02000000\t0x02000020\tcode\n"
                "section\t0x02000020\t0x02000024\trodata\n"
                "section\t0x02000024\t0x02000028\tdata\n"
                "section\t0x02000028\t0x0200002c\tbss\n"
                "func\t0x02000000\t0x10\tarm\tarm_loads\n"
                "func\t0x02000010\t0x8\tthumb\tthumb_loads\n")
            gen = work / "gen"
            subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)], check=True, capture_output=True)
            code = (gen / "main_0.cpp").read_text()
            registry = (gen / "registry.cpp").read_text()
            self.assertIn("c.r[0] = 0x11111111u;", code)
            self.assertNotIn("0x22222222u", code)
            self.assertNotIn("0x33333333u", code)
            self.assertIn("ldr32(a)", code)
            self.assertIn("c.r[1] = rd32(0x02000024u);", code)
            self.assertIn("c.r[2] = rd32(0x02000028u);", code)
            # Mutable data/bss words must not be pulled into kCode_main spans.
            self.assertNotIn("0x02000028u", registry)

    def test_sort_routines_strictly_deterministic(self):
        # PIP-03: scrambled manifest order and same-address func/entry ties yield identical output.
        recomp = self._need_recompiler()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            raw = struct.pack("<IIII", 0xE3A00001, 0xE12FFF1E, 0xE3A00002, 0xE12FFF1E)
            (work / "code.bin").write_bytes(raw)
            rows_a = [
                f"module\tmain\t0x02000000\t{work / 'code.bin'}",
                "func\t0x02000008\t0x8\tarm\tfn_b",
                "entry\t0x02000000\tarm\talias_a",
                "func\t0x02000000\t0x8\tarm\tfn_a",
            ]
            rows_b = [
                f"module\tmain\t0x02000000\t{work / 'code.bin'}",
                "func\t0x02000000\t0x8\tarm\tfn_a",
                "entry\t0x02000000\tarm\talias_a",
                "func\t0x02000008\t0x8\tarm\tfn_b",
            ]
            outputs = []
            for idx, rows in enumerate((rows_a, rows_b)):
                m = work / f"m{idx}.tsv"
                g = work / f"gen{idx}"
                m.write_text("\n".join(rows) + "\n")
                subprocess.run([str(recomp), str(m), str(g)], check=True, capture_output=True)
                outputs.append({p.name: p.read_text() for p in sorted(g.iterdir())})
            self.assertEqual(outputs[0], outputs[1])
            # Outer func must precede inner entry at 0x02000000 so alias_a inherits end=0x02000008.
            self.assertNotIn("entry outside any function", outputs[0]["main_0.cpp"])

    def test_save_io_error_fails_explicitly(self):
        # PIP-04: unwritable target path fails explicitly without silent truncation or stray .tmp.
        recomp = self._need_recompiler()
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            (work / "code.bin").write_bytes(struct.pack("<I", 0xE12FFF1E))
            (work / "manifest.tsv").write_text(
                f"module\tmain\t0x02000000\t{work / 'code.bin'}\n"
                "func\t0x02000000\t0x4\tarm\tfn_a\n")
            gen = work / "gen"
            (gen / "funcs.h").mkdir(parents=True)  # directory blocks writing funcs.h
            proc = subprocess.run([str(recomp), str(work / "manifest.tsv"), str(gen)],
                                  capture_output=True, text=True)
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn("error:", proc.stderr)
            self.assertFalse((gen / "funcs.h.tmp").exists())


if __name__ == "__main__":  # print the hash for a given ntr-recomp: test_recomp_semantics.py <ntr-recomp>
    with tempfile.TemporaryDirectory() as tmp:
        print(outcome(Path(sys.argv[1]), compiler(), Path(tmp)))
