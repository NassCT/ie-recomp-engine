#!/usr/bin/env python3
"""Compile the game window's post-processing shaders into a C++ header.

  python3 tools/shaders.py        # runtime/shaders/*.frag.hlsl -> runtime/src/shaders_embedded.h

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
        _fail(f"no {name} in {header}")
    return bytes(int(token, 16) for token in re.findall(r"0x[0-9a-fA-F]+", body.group(1)))


def smaa_textures() -> list[str]:
    chunks = []
    for filename, array_name, cpp_name, width, height, channels in SMAA_TEXTURES:
        data = texture_bytes(SOURCES / "smaa" / filename, array_name)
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


def main() -> None:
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


if __name__ == "__main__":
    main()
