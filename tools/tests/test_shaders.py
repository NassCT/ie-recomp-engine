"""Tests for post-processing shaders (SPIR-V, DXIL, Metal MSL 2.3) and SDL_GPU backend selection.

Covers:
- tools/shaders.py --check (all 6 shaders with SPIR-V, DXIL, MSL + 2 SMAA LUTs).
- Exact SDL3 SDL_GPURenderState Metal ABI bindings on every embedded MSL shader.
- Negative MSL ABI validation (NUL byte, bad UTF-8, missing header/main0, wrong bindings/stage_in).
- --update-msl preserving existing SPIR-V, DXIL, and SMAA LUT bytes byte-for-byte.
- runtime/src/host.cpp and runtime/ui/ui.cpp Metal shader loading and UI unlock.
- Standalone C++20 unit test (tools/tests/cpp/shader_select_test.cpp, standard + ASan/UBSan)
  verifying select_embedded_shader() for all 6 embedded shaders.
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import shaders  # noqa: E402


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _supports_asan_ubsan(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run(
            [compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True, text=True,
        )
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


class ShadersMslAbiTest(unittest.TestCase):
    def test_embedded_header_has_all_six_msl_shaders_with_exact_sdl3_abi(self) -> None:
        header = ROOT / "runtime" / "src" / "shaders_embedded.h"
        arrays, descriptors, _, parse_errs = shaders.parse_embedded_header(header.read_text(encoding="utf-8"))
        self.assertEqual(parse_errs, [])
        expected = ("Easu", "Fxaa", "Rcas", "SmaaBlend", "SmaaEdges", "SmaaWeights")
        self.assertEqual(tuple(sorted(descriptors)), expected)
        for name in expected:
            with self.subTest(shader=name):
                msl_key = f"k{name}Msl"
                self.assertIn(msl_key, arrays)
                data = arrays[msl_key]
                self.assertNotIn(b"\x00", data)
                errs = shaders.check_msl_abi(name, data)
                self.assertEqual(errs, [], f"{name}: {errs}")

    def test_check_msl_abi_rejects_broken_shaders(self) -> None:
        valid_fxaa = (
            "#include <metal_stdlib>\n"
            "using namespace metal;\n"
            "struct main0_in { float2 uv [[user(locn1)]]; };\n"
            "struct main0_out { float4 col [[color(0)]]; };\n"
            "fragment main0_out main0(main0_in in [[stage_in]], constant float4& u [[buffer(0)]], "
            "texture2d<float> t0 [[texture(0)]], sampler s0 [[sampler(0)]]) { return {}; }\n"
        )
        self.assertEqual(shaders.check_msl_abi("Fxaa", valid_fxaa.encode("utf-8")), [])

        # Trailing NUL byte (breaks SDL_gpu_metal.m initWithBytes:length:).
        errs = shaders.check_msl_abi("Fxaa", valid_fxaa.encode("utf-8") + b"\x00")
        self.assertTrue(any("NUL" in e for e in errs), errs)

        # Invalid UTF-8.
        errs = shaders.check_msl_abi("Fxaa", b"\xff\xfe#include <metal_stdlib>")
        self.assertTrue(any("UTF-8" in e for e in errs), errs)

        # Missing #include <metal_stdlib>.
        errs = shaders.check_msl_abi("Fxaa", valid_fxaa.replace("#include <metal_stdlib>", "").encode("utf-8"))
        self.assertTrue(any("#include <metal_stdlib>" in e for e in errs), errs)

        # Missing main0 entrypoint.
        errs = shaders.check_msl_abi("Fxaa", valid_fxaa.replace("main0(", "main(").encode("utf-8"))
        self.assertTrue(any("main0(" in e for e in errs), errs)

        # Wrong buffer slot.
        errs = shaders.check_msl_abi("Fxaa", valid_fxaa.replace("[[buffer(0)]]", "[[buffer(1)]]").encode("utf-8"))
        self.assertTrue(any("[[buffer(...)]]" in e for e in errs), errs)

        # Wrong texture slot (catches missing --msl-decoration-binding on multi-texture shaders).
        errs = shaders.check_msl_abi("SmaaBlend", valid_fxaa.encode("utf-8"))
        self.assertTrue(any("[[texture(...)]]" in e for e in errs), errs)
        self.assertTrue(any("[[sampler(...)]]" in e for e in errs), errs)

        # Unexpected stage_in location outside SDL3's locn0/locn1.
        errs = shaders.check_msl_abi("Fxaa", valid_fxaa.replace("locn1", "locn2").encode("utf-8"))
        self.assertTrue(any("locn" in e for e in errs), errs)

    @unittest.skipUnless(shaders.find_spirv_cross(), "spirv-cross not installed")
    def test_update_msl_preserves_spirv_dxil_and_smaa_luts_byte_for_byte(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            header = Path(tmp) / "shaders_embedded.h"
            shutil.copy2(ROOT / "runtime" / "src" / "shaders_embedded.h", header)
            before_arrays, _, _, before_errs = shaders.parse_embedded_header(header.read_text(encoding="utf-8"))
            self.assertEqual(before_errs, [])

            shaders.update_msl_only(header=header, sources=ROOT / "runtime" / "shaders")
            after_arrays, _, _, after_errs = shaders.parse_embedded_header(header.read_text(encoding="utf-8"))
            self.assertEqual(after_errs, [])

            for key, raw in before_arrays.items():
                self.assertEqual(after_arrays.get(key), raw, f"{key} changed under --update-msl")

            errs, summary = shaders.check_embedded(header=header, sources=ROOT / "runtime" / "shaders")
            self.assertEqual(errs, [])
            self.assertEqual(summary["shaders"], 6)
            self.assertEqual(summary["dxil_present"], 6)
            self.assertEqual(summary["msl_present"], 6)
            self.assertEqual(summary["textures"], 2)


class HostAndUiMetalWiringTest(unittest.TestCase):
    def test_host_selects_msl_and_preserves_entrypoint(self) -> None:
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertIn('#include "shader_select.h"', host)
        self.assertIn("SDL_GPU_SHADERFORMAT_MSL", host)
        self.assertIn("select_embedded_shader(", host)
        self.assertIn("info.entrypoint = picked.entrypoint;", host)
        self.assertNotIn('info.entrypoint = "main";', host)

    def test_ui_unlocks_post_processing_on_metal(self) -> None:
        ui = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn('active_renderer.rfind("SDL_GPU", 0) == 0;', ui)
        self.assertIn("smoothing_row(on_sdl_gpu(), gpu_draws_3d(), scale == 1);", ui)
        self.assertNotIn('active.find("metal")', ui)


@unittest.skipUnless(_compiler(), "no C++ compiler")
class ShaderSelectCppTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str) -> None:
        compiler = _compiler()
        assert compiler is not None
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"shader_select_test_{label}.exe" if os.name == "nt" else f"shader_select_test_{label}")
            cmd = [
                compiler, "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                *extra_flags,
                "-I", str(ROOT / "runtime" / "src"),
                str(ROOT / "tools" / "tests" / "cpp" / "shader_select_test.cpp"),
                "-o", str(exe),
            ]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"build ({label}) failed:\n{build.stderr}")
            env = dict(os.environ)
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}\n{run.stderr}")
            self.assertIn("ok", run.stdout)

    def test_shader_select_cpp(self) -> None:
        self._build_and_run([], "std")

    def test_shader_select_cpp_asan_ubsan(self) -> None:
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan")


if __name__ == "__main__":
    unittest.main()
