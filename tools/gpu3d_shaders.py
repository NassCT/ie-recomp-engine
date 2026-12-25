#!/usr/bin/env python3
"""Compile or verify the compute shaders of the native 3D renderer.

  python3 tools/gpu3d_shaders.py          # runtime/shaders/gpu3d/*.comp.hlsl -> runtime/src/gpu3d_shaders_embedded.h
  python3 tools/gpu3d_shaders.py --check  # verify the header without a shader compiler

Like tools/shaders.py, the header is committed: the game is built without a shader compiler.
SPIR-V (Vulkan) and DXIL (Direct3D 12) come from dxc, found as tools/shaders.py finds it ($DXC,
PATH, ~/tools/dxc-*/bin; the pinned release is in .github/workflows/shaders.yml); MSL 2.3 (Metal)
comes from spirv-cross. All three are required. The header records a hash of the sources, so
--check fails when a shader was changed without compiling it again.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import shaders  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / "runtime" / "shaders" / "gpu3d"
OUT = ROOT / "runtime" / "src" / "gpu3d_shaders_embedded.h"
SUFFIX = ".comp.hlsl"

# SDL_GPU binds Metal buffers in one row (uniforms, read-only, read-write) and textures in
# another, while SPIR-V numbers each descriptor set from 0: for the MSL, dxc renumbers them.
# (register, its space, binding, set)
MSL_BINDINGS = {
    "raster": (("b0", 2, 0), ("t0", 0, 1), ("t1", 0, 2), ("u0", 1, 3)),
    "corners": (("b0", 2, 0), ("u0", 1, 1), ("u1", 1, 2)),
    "sky": (("b0", 2, 0), ("t0", 0, 1), ("t1", 0, 2), ("u0", 1, 3), ("u1", 1, 4)),
    "post": (("b0", 2, 0), ("t0", 0, 1), ("u0", 1, 2)),
    "compose": (("b0", 2, 0), ("t0", 0, 1), ("t1", 0, 2), ("u0", 1, 0)),
}
EXPECTED_MSL = {  # (buffers, textures)
    "raster": ((0, 1, 2, 3), ()),
    "corners": ((0, 1, 2), ()),
    "sky": ((0, 1, 2, 3, 4), ()),
    "post": ((0, 1, 2), ()),
    "compose": ((0, 1, 2), (0,)),
}


def source_hash() -> str:
    h = hashlib.sha256()
    for path in sorted(SOURCES.glob("*.hlsl*")):
        h.update(path.name.encode() + b"\0" + path.read_bytes().replace(b"\r\n", b"\n"))
    return h.hexdigest()


def compile_all(dxc: str, spirv_cross: str) -> str:
    chunks = [
        "// Made by tools/gpu3d_shaders.py from runtime/shaders/gpu3d/. Do not edit.\n",
        f"// Sources: {source_hash()}\n#pragma once\n\n#include \"shaders_embedded.h\"\n\n",
    ]
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for name, bindings in MSL_BINDINGS.items():
            src = SOURCES / (name + SUFFIX)
            base = [dxc, "-T", "cs_6_0", "-E", "main", "-O3", "-WX", str(src)]
            files = {ext: work / f"{name}.{ext}" for ext in ("dxil", "spv", "msl.spv", "metal")}
            subprocess.run([*base, "-Fo", str(files["dxil"])], check=True)
            subprocess.run([*base, "-spirv", "-Fo", str(files["spv"])], check=True)
            remap = [arg for reg, space, binding in bindings
                     for arg in ("-fvk-bind-register", reg, str(space), str(binding), "0")]
            subprocess.run([*base, "-spirv", *remap, "-Fo", str(files["msl.spv"])], check=True)
            shaders.compile_msl(files["msl.spv"], files["metal"], spirv_cross)
            chunks += shaders._format_shader_chunks("Gpu3d" + name.capitalize(), files["spv"].read_bytes(),
                                                    files["dxil"].read_bytes(), files["metal"].read_bytes())
    return "".join(chunks)


def check(text: str) -> list[str]:
    errors = []
    if f"// Sources: {source_hash()}\n" not in text:
        errors.append("the header was not made from the current shaders: run tools/gpu3d_shaders.py")
    arrays, found, _, parse_errors = shaders.parse_embedded_header(text)
    errors += parse_errors
    for name, (buffers, textures) in EXPECTED_MSL.items():
        ident = "Gpu3d" + name.capitalize()
        if ident not in found:
            errors.append(f"k{ident}Shader is not in the header")
            continue
        spirv, dxil, msl = (arrays.get(f"k{ident}{kind}", b"") for kind in ("Spirv", "Dxil", "Msl"))
        if spirv[:4] != shaders.SPIRV_MAGIC:
            errors.append(f"k{ident}Spirv: not SPIR-V")
        if dxil[:4] != shaders.DXBC_MAGIC:
            errors.append(f"k{ident}Dxil: not DXIL")
        kernel = re.search(rb"kernel void main0\((.*?)\)\n\{", msl, re.S)
        if not kernel:
            errors.append(f"k{ident}Msl: no kernel main0")
            continue
        for kind, expected in (("buffer", buffers), ("texture", textures)):
            got = tuple(sorted(int(n) for n in re.findall(rb"\[\[" + kind.encode() + rb"\((\d+)\)\]\]", kernel.group(1))))
            if got != expected:
                errors.append(f"k{ident}Msl: [[{kind}]] {got}, expected {expected}")
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="verify the header, without a compiler")
    args = ap.parse_args()
    if not args.check:
        dxc, spirv_cross = shaders.find_dxc(), shaders.find_spirv_cross()
        if not dxc or not spirv_cross:
            sys.exit("gpu3d_shaders.py: dxc and spirv-cross are both needed")
        OUT.write_text(compile_all(os.path.abspath(dxc), spirv_cross), encoding="utf-8", newline="\n")
    errors = check(OUT.read_text(encoding="utf-8"))
    for error in errors:
        print(f"gpu3d_shaders.py: {error}", file=sys.stderr)
    if not errors:
        print("gpu3d_shaders_embedded.h: ok")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
