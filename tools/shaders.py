#!/usr/bin/env python3
"""Compile or verify the game window's post-processing shaders C++ header.

  python3 tools/shaders.py          # runtime/shaders/*.frag.hlsl -> runtime/src/shaders_embedded.h
  python3 tools/shaders.py --check  # verify runtime/src/shaders_embedded.h without modifying it

SDL's GPU renderer needs SPIR-V for Vulkan and DXIL for Direct3D 12, so every fragment
shader is compiled twice and embedded as byte arrays. The generated header is committed:
players build the game from the SDK and have no shader compiler.

Compilers:
  SPIR-V  glslc (shaderc, shipped with the Vulkan SDK) if present, otherwise dxc
  DXIL    dxc only (the DirectXShaderCompiler release package, which signs DXIL itself),
          searched in $DXC, then PATH, then ~/tools/dxc-*/bin/
Without dxc the header has no DXIL and the game disables these passes on Direct3D 12
(and logs why).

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
};

"""

_ARRAY_RE = re.compile(
    r"^inline const unsigned char (\w+)\[(\d+)\] = \{\n(.*?)^\};",
    re.M | re.S,
)
_SHADER_RE = re.compile(
    r"^inline constexpr EmbeddedShader k(\w+)Shader = \{([^,}]+),\s*([^,}]+),\s*([^,}]+),\s*([^}]+)\};",
    re.M,
)
_DIM_RE = re.compile(
    r"^inline constexpr int (\w+)Width = (\d+),\s*(\w+)Height = (\d+);",
    re.M,
)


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


def _shader_chunks(src: Path, workdir: Path, dxc: str | None) -> list[str]:
    name = ident(src.name[:-len(SUFFIX)])
    spirv_file = workdir / f"{name}.spv"
    compile_spirv(src, spirv_file, dxc)
    chunks = [array(f"k{name}Spirv", spirv_file.read_bytes())]
    dxil_ref = "nullptr, 0"
    if dxc:
        dxil_file = workdir / f"{name}.dxil"
        compile_dxil(src, dxil_file, dxc)
        chunks.append(array(f"k{name}Dxil", dxil_file.read_bytes()))
        dxil_ref = f"k{name}Dxil, sizeof k{name}Dxil"
    chunks.append(f"inline constexpr EmbeddedShader k{name}Shader = "
                  f"{{k{name}Spirv, sizeof k{name}Spirv, {dxil_ref}}};\n\n")
    print(f"{src.name}: {name}")
    return chunks


def parse_embedded_header(text: str) -> tuple[dict[str, bytes], dict[str, tuple[str, str, str, str]], dict[str, tuple[int, int]], list[str]]:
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

    shaders: dict[str, tuple[str, str, str, str]] = {}
    for m in _SHADER_RE.finditer(text):
        name = m.group(1)
        if name in shaders:
            errors.append(f"duplicate EmbeddedShader k{name}Shader")
            continue
        shaders[name] = tuple(m.group(i).strip() for i in range(2, 6))  # type: ignore[assignment]

    dims: dict[str, tuple[int, int]] = {}
    for m in _DIM_RE.finditer(text):
        w_name, w_val, h_name, h_val = m.group(1), int(m.group(2)), m.group(3), int(m.group(4))
        if w_name != h_name:
            errors.append(f"mismatched dimension names {w_name}Width / {h_name}Height")
            continue
        dims[w_name] = (w_val, h_val)

    return arrays, shaders, dims, errors


def check_embedded(header: Path = OUT, sources: Path = SOURCES, check_compilers: bool = True) -> tuple[list[str], dict[str, object]]:
    """Verify structural integrity, metadata, SMAA LUTs, and (when compilers exist) bytecodes."""
    errors: list[str] = []
    summary: dict[str, object] = {
        "shaders": 0,
        "dxil_present": 0,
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
    for name in sorted(expected_names & found_names):
        spirv_ptr, spirv_size, dxil_ptr, dxil_size = shaders[name]
        exp_spirv = f"k{name}Spirv"
        exp_dxil = f"k{name}Dxil"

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
    for stray in sorted(set(arrays) - allowed_arrays):
        errors.append(f"orphan byte array {stray} in {header.name}")

    summary["shaders"] = len(expected_names)
    summary["dxil_present"] = dxil_count
    summary["textures"] = tex_ok

    # When shader compilers are available, also recompile sources and verify bytecodes match.
    if check_compilers and not errors:
        dxc = find_dxc()
        glslc = shutil.which("glslc")
        compilers: list[str] = []
        if glslc or dxc:
            compilers.append("glslc" if glslc else "dxc(spirv)")
            if dxc:
                compilers.append("dxc(dxil)")
            summary["compilers"] = compilers
            with tempfile.TemporaryDirectory() as tmp:
                workdir = Path(tmp)
                for name, src in sorted(expected_by_name.items()):
                    spv_out = workdir / f"{name}.spv"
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

    return errors, summary


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument(
        "--check",
        action="store_true",
        help="verify runtime/src/shaders_embedded.h structural integrity, SMAA tables, and bytecodes without writing",
    )
    args = ap.parse_args(argv)
    if args.check:
        errors, summary = check_embedded()
        if errors:
            for err in errors:
                print(f"error: {err}", file=sys.stderr)
            return 1
        compilers = summary["compilers"]
        mode = ", ".join(compilers) if compilers else "structural check (no glslc/dxc)"
        print(
            f"ok: {summary['shaders']} shader(s) ({summary['dxil_present']} with DXIL), "
            f"{summary['textures']} SMAA LUT(s) verified [{mode}]"
        )
        return 0

    dxc = find_dxc()
    if dxc is None:
        print("shaders.py: dxc not found; the header gets no DXIL (Direct3D 12)")
    chunks = [PREAMBLE]
    with tempfile.TemporaryDirectory() as tmp:
        for src in sorted(SOURCES.glob("*" + SUFFIX)):
            chunks += _shader_chunks(src, Path(tmp), dxc)
    chunks += smaa_textures()
    OUT.write_text("".join(chunks).rstrip("\n") + "\n")
    print(f"wrote {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
