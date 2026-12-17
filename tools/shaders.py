#!/usr/bin/env python3
"""Compile or verify the game window's post-processing shaders C++ header.

  python3 tools/shaders.py              # runtime/shaders/*.frag.hlsl -> runtime/src/shaders_embedded.h
  python3 tools/shaders.py --update-msl # keep existing SPIR-V/DXIL byte-for-byte, regenerate MSL only
  python3 tools/shaders.py --check      # verify runtime/src/shaders_embedded.h without modifying it

SDL's GPU renderer needs SPIR-V for Vulkan, DXIL for Direct3D 12, and MSL for Metal, so every
fragment shader is embedded for each backend. The generated header is committed: players build
the game from the SDK and have no shader compiler.

Compilers:
  SPIR-V  glslc (shaderc, shipped with the Vulkan SDK) if present, otherwise dxc
  DXIL    dxc only (the DirectXShaderCompiler release package, which signs DXIL itself),
          searched in $DXC, then PATH, then ~/tools/dxc-*/bin/
  MSL     spirv-cross (--msl --msl-version 20300 --msl-decoration-binding), searched in
          $SPIRV_CROSS then PATH, translating each shader's SPIR-V to MSL 2.3 for SDL3 Metal.
Without dxc the header has no DXIL; without spirv-cross it has no MSL.

The SMAA lookup textures (runtime/shaders/smaa/AreaTex.h and SearchTex.h, unmodified
upstream files) are embedded too, as raw R8G8 and R8 bytes that host.cpp uploads.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / "runtime" / "shaders"
OUT = ROOT / "runtime" / "src" / "shaders_embedded.h"

SUFFIX = ".frag.hlsl"
BYTES_PER_ROW = 24
SPIRV_MAGIC = b"\x03\x02\x23\x07"  # 0x07230203 little-endian
DXBC_MAGIC = b"DXBC"
MSL_VERSION = "20300"

# Exact SDL3 SDL_GPURenderState Metal (MSL 2.3) fragment shader ABI per shader:
# (buffers, textures, samplers, required_stage_in_locs).
# SDL3's tri_texture.vert.msl outputs [[user(locn0)]] (color) and [[user(locn1)]] (uv),
# binds source texture/sampler at index 0 and extra bindings at 1..N, and pushes fragment
# uniform slot 0 to [[buffer(0)]]. Rcas only calls Load() -> read(), so it binds no sampler.
EXPECTED_MSL_BINDINGS: dict[str, tuple[tuple[int, ...], tuple[int, ...], tuple[int, ...], tuple[int, ...]]] = {
    "Easu": ((0,), (0,), (0,), (1,)),
    "Fxaa": ((0,), (0,), (0,), (1,)),
    "Rcas": ((0,), (0,), (), (1,)),
    "SmaaBlend": ((0,), (0, 1), (0, 1), (1,)),
    "SmaaEdges": ((0,), (0,), (0,), (1,)),
    "SmaaWeights": ((0,), (0, 1, 2), (0, 1, 2), (1,)),
}

# (header file, array in it, C++ name, width, height, bytes per pixel)
SMAA_TEXTURES = (
    ("AreaTex.h", "areaTexBytes", "kSmaaAreaTex", 160, 560, 2),
    ("SearchTex.h", "searchTexBytes", "kSmaaSearchTex", 64, 16, 1),
)

PREAMBLE = """\
// Made by tools/shaders.py from runtime/shaders/. Do not edit.
#pragma once

#include <cstddef>

struct EmbeddedShader {
    const unsigned char* spirv;
    size_t spirv_size;
    const unsigned char* dxil;  // null without dxc when the header was made
    size_t dxil_size;
    const unsigned char* msl;   // null without spirv-cross when the header was made
    size_t msl_size;
};

"""

_ARRAY_RE = re.compile(
    r"^inline const unsigned char (\w+)\[(\d+)\] = \{\n(.*?)^\};",
    re.M | re.S,
)
_SHADER_RE = re.compile(
    r"^inline constexpr EmbeddedShader k(\w+)Shader = \{"
    r"([^,}]+),\s*([^,}]+),\s*([^,}]+),\s*([^,}]+),\s*([^,}]+),\s*([^}]+)\};",
    re.M,
)
_DIM_RE = re.compile(
    r"^inline constexpr int (\w+)Width = (\d+),\s*(\w+)Height = (\d+);",
    re.M,
)
_MSL_FRAG_MAIN0_RE = re.compile(r"\bfragment\s+\w+\s+main0\s*\((.*?)\)\s*\{", re.S)


def _fail(message: str):
    sys.exit(f"shaders.py: {message}")


def find_dxc() -> str | None:
    """Path of dxc: $DXC, PATH, or the newest ~/tools/dxc-*/bin/dxc."""
    if env := os.environ.get("DXC"):
        return env
    if on_path := shutil.which("dxc"):
        return on_path
    unpacked = sorted(str(p) for p in (Path.home() / "tools").glob("dxc-*/bin/dxc"))
    return unpacked[-1] if unpacked else None


def find_spirv_cross() -> str | None:
    """Path of spirv-cross: $SPIRV_CROSS or PATH."""
    if env := os.environ.get("SPIRV_CROSS"):
        return env
    return shutil.which("spirv-cross")


def compile_spirv(src: Path, out: Path, dxc: str | None) -> None:
    if glslc := shutil.which("glslc"):
        cmd = [glslc, "-fshader-stage=frag", "-x", "hlsl", "-fentry-point=main", "-O", str(src), "-o", str(out)]
    elif dxc:
        cmd = [dxc, "-spirv", "-T", "ps_6_0", "-E", "main", "-O3", str(src), "-Fo", str(out)]
    else:
        _fail("neither glslc nor dxc found")
    subprocess.run(cmd, check=True)


def compile_dxil(src: Path, out: Path, dxc: str) -> None:
    subprocess.run([dxc, "-T", "ps_6_0", "-E", "main", "-O3", str(src), "-Fo", str(out)], check=True)


def compile_msl(spirv_file: Path, out: Path, spirv_cross: str) -> None:
    """Cross-compile a SPIR-V fragment shader to MSL 2.3 with explicit decoration bindings."""
    subprocess.run(
        [
            spirv_cross,
            "--msl",
            "--msl-version",
            MSL_VERSION,
            "--msl-decoration-binding",
            str(spirv_file),
            "--output",
            str(out),
        ],
        check=True,
    )
    data = out.read_bytes()
    if not data or b"\x00" in data:
        _fail(f"{spirv_file.name}: spirv-cross emitted empty or NUL-containing MSL")
    try:
        data.decode("utf-8")
    except UnicodeDecodeError as exc:
        _fail(f"{spirv_file.name}: spirv-cross emitted invalid UTF-8 MSL: {exc}")


def check_msl_abi(name: str, data: bytes) -> list[str]:
    """Validate MSL source bytes against SDL3's SDL_GPURenderState Metal fragment ABI."""
    label = f"k{name}Msl"
    if not data:
        return [f"{label}: empty MSL source"]
    if b"\x00" in data:
        return [f"{label}: MSL source must not contain NUL bytes (SDL_gpu_metal.m uses initWithBytes:length:)"]
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as exc:
        return [f"{label}: invalid UTF-8 MSL source ({exc})"]

    errors: list[str] = []
    if "#include <metal_stdlib>" not in text:
        errors.append(f"{label}: missing #include <metal_stdlib>")
    m_main = _MSL_FRAG_MAIN0_RE.search(text)
    if not m_main:
        errors.append(f"{label}: missing fragment entrypoint main0(")
        return errors

    params = m_main.group(1)
    buffers = tuple(sorted(int(v) for v in re.findall(r"\[\[buffer\((\d+)\)\]\]", params)))
    textures = tuple(sorted(int(v) for v in re.findall(r"\[\[texture\((\d+)\)\]\]", params)))
    samplers = tuple(sorted(int(v) for v in re.findall(r"\[\[sampler\((\d+)\)\]\]", params)))
    locs = tuple(sorted(set(int(v) for v in re.findall(r"\[\[user\(locn(\d+)\)\]\]", text))))

    bad_locs = [loc for loc in locs if loc not in (0, 1)]
    if bad_locs:
        errors.append(f"{label}: unexpected stage_in [[user(locn...)]] indices {bad_locs} (SDL3 emits locn0, locn1)")

    if name in EXPECTED_MSL_BINDINGS:
        exp_buf, exp_tex, exp_smp, exp_locs = EXPECTED_MSL_BINDINGS[name]
        if buffers != exp_buf:
            errors.append(f"{label}: expected [[buffer(...)]] {exp_buf}, got {buffers}")
        if textures != exp_tex:
            errors.append(f"{label}: expected [[texture(...)]] {exp_tex}, got {textures}")
        if samplers != exp_smp:
            errors.append(f"{label}: expected [[sampler(...)]] {exp_smp}, got {samplers}")
        if any(loc not in locs for loc in exp_locs):
            errors.append(f"{label}: missing required stage_in [[user(locn...)]] {exp_locs} (got {locs})")
    else:
        if 0 not in buffers:
            errors.append(f"{label}: missing [[buffer(0)]]")
        if 0 not in textures:
            errors.append(f"{label}: missing [[texture(0)]]")
        if 1 not in locs:
            errors.append(f"{label}: missing [[user(locn1)]]")

    return errors


def array(name: str, data: bytes) -> str:
    """A C++ inline byte array, BYTES_PER_ROW decimal values per line."""
    lines = [f"inline const unsigned char {name}[{len(data)}] = {{"]
    for at in range(0, len(data), BYTES_PER_ROW):
        lines.append("    " + ",".join(map(str, data[at:at + BYTES_PER_ROW])) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def texture_bytes(header: Path, name: str) -> bytes:
    """Bytes of the `name[] = {0x.., ...};` array in an SMAA texture header."""
    source = header.read_text(encoding="latin-1")
    body = re.search(re.escape(name) + r"\[\] = \{(.*?)\};", source, re.S)
    if body is None:
        raise ValueError(f"no {name} in {header}")
    return bytes(int(token, 16) for token in re.findall(r"0x[0-9a-fA-F]+", body.group(1)))


def smaa_textures(sources: Path = SOURCES) -> list[str]:
    chunks = []
    for filename, array_name, cpp_name, width, height, channels in SMAA_TEXTURES:
        data = texture_bytes(sources / "smaa" / filename, array_name)
        if len(data) != width * height * channels:
            _fail(f"{filename} has {len(data)} bytes, not {width}x{height}x{channels}")
        chunks += [
            f"// smaa/{filename}: {width}x{height}, {channels} byte(s) per pixel.\n",
            f"inline constexpr int {cpp_name}Width = {width}, {cpp_name}Height = {height};\n",
            array(cpp_name, data) + "\n",
        ]
    return chunks


def ident(stem: str) -> str:
    """CamelCase C++ name of a shader file stem ("smaa_edges" -> "SmaaEdges")."""
    return "".join(word.capitalize() for word in re.split(r"[._]", stem))


def _format_shader_chunks(name: str, spirv: bytes, dxil: bytes | None, msl: bytes | None) -> list[str]:
    chunks = [array(f"k{name}Spirv", spirv)]
    dxil_ref = "nullptr, 0"
    if dxil is not None:
        chunks.append(array(f"k{name}Dxil", dxil))
        dxil_ref = f"k{name}Dxil, sizeof k{name}Dxil"
    msl_ref = "nullptr, 0"
    if msl is not None:
        chunks.append(array(f"k{name}Msl", msl))
        msl_ref = f"k{name}Msl, sizeof k{name}Msl"
    chunks.append(
        f"inline constexpr EmbeddedShader k{name}Shader = "
        f"{{k{name}Spirv, sizeof k{name}Spirv, {dxil_ref}, {msl_ref}}};\n\n"
    )
    return chunks


def _shader_chunks(src: Path, workdir: Path, dxc: str | None, spirv_cross: str | None) -> list[str]:
    name = ident(src.name[:-len(SUFFIX)])
    spirv_file = workdir / f"{name}.spv"
    compile_spirv(src, spirv_file, dxc)
    spirv_bytes = spirv_file.read_bytes()
    dxil_bytes: bytes | None = None
    if dxc:
        dxil_file = workdir / f"{name}.dxil"
        compile_dxil(src, dxil_file, dxc)
        dxil_bytes = dxil_file.read_bytes()
    msl_bytes: bytes | None = None
    if spirv_cross:
        msl_file = workdir / f"{name}.metal"
        compile_msl(spirv_file, msl_file, spirv_cross)
        msl_bytes = msl_file.read_bytes()
    print(f"{src.name}: {name}")
    return _format_shader_chunks(name, spirv_bytes, dxil_bytes, msl_bytes)


def parse_embedded_header(
    text: str,
) -> tuple[dict[str, bytes], dict[str, tuple[str, str, str, str, str, str]], dict[str, tuple[int, int]], list[str]]:
    """Parse byte arrays, EmbeddedShader descriptors, and SMAA texture dimensions from shaders_embedded.h."""
    errors: list[str] = []
    arrays: dict[str, bytes] = {}
    for m in _ARRAY_RE.finditer(text):
        name = m.group(1)
        declared = int(m.group(2))
        if name in arrays:
            errors.append(f"duplicate byte array {name}")
            continue
        tokens = re.findall(r"-?\d+", m.group(3))
        if len(tokens) != declared:
            errors.append(f"{name}: declared {declared} bytes, parsed {len(tokens)}")
            continue
        values: list[int] = []
        bad = False
        for tok in tokens:
            v = int(tok)
            if v < 0 or v > 255:
                errors.append(f"{name}: byte value out of range ({v})")
                bad = True
                break
            values.append(v)
        if not bad:
            arrays[name] = bytes(values)

    shaders: dict[str, tuple[str, str, str, str, str, str]] = {}
    for m in _SHADER_RE.finditer(text):
        name = m.group(1)
        if name in shaders:
            errors.append(f"duplicate EmbeddedShader k{name}Shader")
            continue
        shaders[name] = tuple(m.group(i).strip() for i in range(2, 8))  # type: ignore[assignment]

    dims: dict[str, tuple[int, int]] = {}
    for m in _DIM_RE.finditer(text):
        w_name, w_val, h_name, h_val = m.group(1), int(m.group(2)), m.group(3), int(m.group(4))
        if w_name != h_name:
            errors.append(f"mismatched dimension names {w_name}Width / {h_name}Height")
            continue
        dims[w_name] = (w_val, h_val)

    return arrays, shaders, dims, errors


def check_embedded(header: Path = OUT, sources: Path = SOURCES, check_compilers: bool = True) -> tuple[list[str], dict[str, object]]:
    """Verify structural integrity, metadata, SMAA LUTs, MSL ABI, and (when compilers exist) bytecodes."""
    errors: list[str] = []
    summary: dict[str, object] = {
        "shaders": 0,
        "dxil_present": 0,
        "msl_present": 0,
        "textures": 0,
        "compilers": [],
    }
    if not header.is_file():
        return [f"{header}: file not found"], summary

    source_files = sorted(sources.glob("*" + SUFFIX))
    if not source_files:
        return [f"{sources}: no *{SUFFIX} shader sources found"], summary

    text = header.read_text(encoding="utf-8")
    if "#pragma once" not in text or "struct EmbeddedShader" not in text:
        errors.append(f"{header}: missing EmbeddedShader preamble")

    arrays, shaders, dims, parse_errors = parse_embedded_header(text)
    errors.extend(parse_errors)

    expected_by_name = {ident(src.name[:-len(SUFFIX)]): src for src in source_files}
    expected_names = set(expected_by_name)
    found_names = set(shaders)

    for missing in sorted(expected_names - found_names):
        errors.append(f"missing EmbeddedShader k{missing}Shader for {expected_by_name[missing].name}")
    for extra in sorted(found_names - expected_names):
        errors.append(f"orphan EmbeddedShader k{extra}Shader with no matching *{SUFFIX} source")

    dxil_count = 0
    msl_count = 0
    for name in sorted(expected_names & found_names):
        spirv_ptr, spirv_size, dxil_ptr, dxil_size, msl_ptr, msl_size = shaders[name]
        exp_spirv = f"k{name}Spirv"
        exp_dxil = f"k{name}Dxil"
        exp_msl = f"k{name}Msl"

        if spirv_ptr != exp_spirv or spirv_size != f"sizeof {exp_spirv}":
            errors.append(f"k{name}Shader: invalid SPIR-V fields ({spirv_ptr}, {spirv_size})")
        elif exp_spirv not in arrays:
            errors.append(f"k{name}Shader: missing array {exp_spirv}")
        else:
            spv = arrays[exp_spirv]
            if len(spv) < 20 or len(spv) % 4 != 0:
                errors.append(f"{exp_spirv}: invalid SPIR-V size {len(spv)}")
            elif spv[:4] != SPIRV_MAGIC:
                errors.append(f"{exp_spirv}: invalid SPIR-V magic {spv[:4]!r}")

        if dxil_ptr == "nullptr" and dxil_size == "0":
            if exp_dxil in arrays:
                errors.append(f"k{name}Shader: {exp_dxil} array defined but descriptor uses nullptr")
        elif dxil_ptr == exp_dxil and dxil_size == f"sizeof {exp_dxil}":
            if exp_dxil not in arrays:
                errors.append(f"k{name}Shader: missing array {exp_dxil}")
            else:
                dx = arrays[exp_dxil]
                if len(dx) < 32 or len(dx) % 4 != 0:
                    errors.append(f"{exp_dxil}: invalid DXIL size {len(dx)}")
                elif dx[:4] != DXBC_MAGIC:
                    errors.append(f"{exp_dxil}: invalid DXBC magic {dx[:4]!r}")
                else:
                    dxil_count += 1
        else:
            errors.append(f"k{name}Shader: invalid DXIL fields ({dxil_ptr}, {dxil_size})")

        if msl_ptr == "nullptr" and msl_size == "0":
            if exp_msl in arrays:
                errors.append(f"k{name}Shader: {exp_msl} array defined but descriptor uses nullptr")
        elif msl_ptr == exp_msl and msl_size == f"sizeof {exp_msl}":
            if exp_msl not in arrays:
                errors.append(f"k{name}Shader: missing array {exp_msl}")
            else:
                msl_errs = check_msl_abi(name, arrays[exp_msl])
                if msl_errs:
                    errors.extend(msl_errs)
                else:
                    msl_count += 1
        else:
            errors.append(f"k{name}Shader: invalid MSL fields ({msl_ptr}, {msl_size})")

    # Verify SMAA lookup tables against upstream headers in runtime/shaders/smaa/.
    tex_ok = 0
    for filename, array_name, cpp_name, width, height, channels in SMAA_TEXTURES:
        smaa_src = sources / "smaa" / filename
        if not smaa_src.is_file():
            errors.append(f"missing SMAA texture source {smaa_src}")
            continue
        if dims.get(cpp_name) != (width, height):
            errors.append(f"{cpp_name}: expected dimensions {width}x{height}, got {dims.get(cpp_name)}")
        if cpp_name not in arrays:
            errors.append(f"missing SMAA texture array {cpp_name}")
            continue
        try:
            expected_bytes = texture_bytes(smaa_src, array_name)
        except (OSError, ValueError) as exc:
            errors.append(f"{smaa_src}: {exc}")
            continue
        if len(expected_bytes) != width * height * channels:
            errors.append(f"{filename}: expected {width * height * channels} bytes, got {len(expected_bytes)}")
        elif arrays[cpp_name] != expected_bytes:
            errors.append(f"{cpp_name}: embedded bytes do not match smaa/{filename}")
        else:
            tex_ok += 1

    # Check for unexpected stray arrays not tied to any shader or SMAA texture.
    allowed_arrays = {cpp_name for _, _, cpp_name, _, _, _ in SMAA_TEXTURES}
    for name in expected_names:
        allowed_arrays.add(f"k{name}Spirv")
        allowed_arrays.add(f"k{name}Dxil")
        allowed_arrays.add(f"k{name}Msl")
    for stray in sorted(set(arrays) - allowed_arrays):
        errors.append(f"orphan byte array {stray} in {header.name}")

    summary["shaders"] = len(expected_names)
    summary["dxil_present"] = dxil_count
    summary["msl_present"] = msl_count
    summary["textures"] = tex_ok

    # When shader compilers are available, also recompile and verify bytecodes/MSL match.
    if check_compilers and not errors:
        dxc = find_dxc()
        glslc = shutil.which("glslc")
        spirv_cross = find_spirv_cross()
        compilers: list[str] = []
        if glslc or dxc:
            compilers.append("glslc" if glslc else "dxc(spirv)")
            if dxc:
                compilers.append("dxc(dxil)")
        if spirv_cross:
            compilers.append("spirv-cross(msl)")
        if compilers:
            summary["compilers"] = compilers
            with tempfile.TemporaryDirectory() as tmp:
                workdir = Path(tmp)
                for name, src in sorted(expected_by_name.items()):
                    spv_out = workdir / f"{name}.spv"
                    if glslc or dxc:
                        try:
                            compile_spirv(src, spv_out, dxc)
                        except (subprocess.CalledProcessError, OSError) as exc:
                            errors.append(f"{src.name}: SPIR-V compilation failed: {exc}")
                            continue
                        compiled_spv = spv_out.read_bytes()
                        if compiled_spv != arrays.get(f"k{name}Spirv"):
                            errors.append(
                                f"{src.name}: embedded k{name}Spirv is out of sync with compiler output "
                                f"({len(arrays.get(f'k{name}Spirv', b''))} vs {len(compiled_spv)} bytes)"
                            )
                        if dxc:
                            dxil_out = workdir / f"{name}.dxil"
                            try:
                                compile_dxil(src, dxil_out, dxc)
                            except (subprocess.CalledProcessError, OSError) as exc:
                                errors.append(f"{src.name}: DXIL compilation failed: {exc}")
                                continue
                            compiled_dxil = dxil_out.read_bytes()
                            if compiled_dxil != arrays.get(f"k{name}Dxil"):
                                errors.append(
                                    f"{src.name}: embedded k{name}Dxil is out of sync with dxc output "
                                    f"({len(arrays.get(f'k{name}Dxil', b''))} vs {len(compiled_dxil)} bytes)"
                                )
                    elif spirv_cross:
                        spv_out.write_bytes(arrays[f"k{name}Spirv"])

                    if spirv_cross:
                        msl_out = workdir / f"{name}.metal"
                        try:
                            compile_msl(spv_out, msl_out, spirv_cross)
                        except (subprocess.CalledProcessError, OSError) as exc:
                            errors.append(f"{src.name}: MSL cross-compilation failed: {exc}")
                            continue
                        compiled_msl = msl_out.read_bytes()
                        if compiled_msl != arrays.get(f"k{name}Msl"):
                            errors.append(
                                f"{src.name}: embedded k{name}Msl is out of sync with spirv-cross output "
                                f"({len(arrays.get(f'k{name}Msl', b''))} vs {len(compiled_msl)} bytes)"
                            )

    return errors, summary


def update_msl_only(header: Path = OUT, sources: Path = SOURCES) -> None:
    """Regenerate k*Msl arrays from existing embedded SPIR-V while keeping SPIR-V and DXIL intact."""
    spirv_cross = find_spirv_cross()
    if not spirv_cross:
        _fail("spirv-cross not found; cannot update MSL shaders")
    if not header.is_file():
        _fail(f"{header}: file not found")
    arrays, _, _, parse_errors = parse_embedded_header(header.read_text(encoding="utf-8"))
    if parse_errors:
        _fail(f"{header}: parse errors: {'; '.join(parse_errors)}")

    chunks = [PREAMBLE]
    with tempfile.TemporaryDirectory() as tmp:
        workdir = Path(tmp)
        for src in sorted(sources.glob("*" + SUFFIX)):
            name = ident(src.name[:-len(SUFFIX)])
            spirv_bytes = arrays.get(f"k{name}Spirv")
            if spirv_bytes is None:
                _fail(f"{header}: missing k{name}Spirv needed to regenerate k{name}Msl")
            dxil_bytes = arrays.get(f"k{name}Dxil")
            spv_file = workdir / f"{name}.spv"
            msl_file = workdir / f"{name}.metal"
            spv_file.write_bytes(spirv_bytes)
            compile_msl(spv_file, msl_file, spirv_cross)
            msl_bytes = msl_file.read_bytes()
            abi_errors = check_msl_abi(name, msl_bytes)
            if abi_errors:
                _fail("; ".join(abi_errors))
            chunks += _format_shader_chunks(name, spirv_bytes, dxil_bytes, msl_bytes)
            print(f"{src.name}: {name} (MSL {len(msl_bytes)} bytes, SPIR-V/DXIL preserved)")
    chunks += smaa_textures(sources)
    header.write_text("".join(chunks).rstrip("\n") + "\n", encoding="utf-8")
    print(f"wrote {header.relative_to(ROOT) if header.is_relative_to(ROOT) else header}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument(
        "--check",
        action="store_true",
        help="verify runtime/src/shaders_embedded.h structural integrity, SMAA tables, MSL ABI, and bytecodes without writing",
    )
    mode.add_argument(
        "--update-msl",
        action="store_true",
        help="preserve existing SPIR-V and DXIL byte-for-byte and regenerate MSL via spirv-cross",
    )
    args = ap.parse_args(argv)
    if args.check:
        errors, summary = check_embedded()
        if errors:
            for err in errors:
                print(f"error: {err}", file=sys.stderr)
            return 1
        compilers = summary["compilers"]
        mode_desc = ", ".join(compilers) if compilers else "structural check (no glslc/dxc/spirv-cross)"
        print(
            f"ok: {summary['shaders']} shader(s) ({summary['dxil_present']} with DXIL, {summary['msl_present']} with MSL), "
            f"{summary['textures']} SMAA LUT(s) verified [{mode_desc}]"
        )
        return 0

    if args.update_msl:
        update_msl_only()
        return 0

    dxc = find_dxc()
    spirv_cross = find_spirv_cross()
    if dxc is None:
        print("shaders.py: dxc not found; the header gets no DXIL (Direct3D 12)")
    if spirv_cross is None:
        print("shaders.py: spirv-cross not found; the header gets no MSL (Metal)")
    chunks = [PREAMBLE]
    with tempfile.TemporaryDirectory() as tmp:
        for src in sorted(SOURCES.glob("*" + SUFFIX)):
            chunks += _shader_chunks(src, Path(tmp), dxc, spirv_cross)
    chunks += smaa_textures()
    OUT.write_text("".join(chunks).rstrip("\n") + "\n", encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
