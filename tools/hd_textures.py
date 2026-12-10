#!/usr/bin/env python3
"""HD texture packs (roadmap 3.6): the start of a mod from the textures the game draws.

  NTR_TEXTURE_DUMP=dump NTR_3D_SCALE=2 ./ie2                  # play: each 3D texture -> dump/<name>.png
  python3 tools/hd_textures.py upscale dump mods/MyTextures --scale 4
  python3 tools/hd_textures.py check mods/MyTextures

The engine (runtime/src/gpu3d.cpp) names each texture by its size and a hash of its decoded
texels: "<w>x<h>_<16 hex digits>.png". A mod gives hd/textures/<name>.png, the same picture 1, 2,
4, 8 or 16 times larger, drawn in its place with the 3D resolution above 1x (docs/modding/MODS.md,
"HD textures"). `upscale` makes such a folder from a dump, each texture enlarged pixel by pixel
(the same picture: redraw them, or run them through an upscaler, keeping the names); `check`
reports the files whose name or size the engine would refuse.

The dump is the game's pictures: keep it, and a pack made from it, to yourself, unless the pictures
are your own.
"""

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ntr.png import PngError, read_png, write_png_rgba  # noqa: E402
from ntr.games import mod_games  # noqa: E402

NAME = re.compile(r"^(\d+)x(\d+)_[0-9a-f]{16}$")
SIZES = (8, 16, 32, 64, 128, 256, 512, 1024)
FACTORS = (1, 2, 4, 8, 16)


def upscale_png(data: bytes, k: int) -> bytes:
    w, h, rows = read_png(data)
    out = []
    for row in rows:
        line = b"".join(bytes(px) * k for px in row)
        out += [line] * k
    return write_png_rgba(w * k, h * k, out)


def upscale(dump: Path, mod: Path, k: int) -> int:
    if k not in FACTORS:
        print(f"--scale: one of {', '.join(map(str, FACTORS))}", file=sys.stderr)
        return 2
    out = mod / "hd" / "textures"
    out.mkdir(parents=True, exist_ok=True)
    ini = mod / "mod.ini"
    if not ini.exists():
        ini.write_text(f"[mod]\nname = {mod.name}\nversion = 1.0\ndescription = HD textures\ngame = {mod_games()}\n",
                       encoding="utf-8")
    n = 0
    for png in sorted(dump.glob("*.png")):
        if not NAME.match(png.stem):
            continue
        (out / png.name).write_bytes(upscale_png(png.read_bytes(), k))
        n += 1
    print(f"{n} textures, x{k}, in {out}")
    return 0


def problems(mod: Path) -> list[str]:
    found = []
    folder = mod / "hd" / "textures"
    if not folder.is_dir():
        return [f"{folder}: missing"]
    for f in sorted(folder.iterdir()):
        m = NAME.match(f.stem)
        if f.suffix.lower() != ".png" or not m:
            found.append(f"{f.name}: not <w>x<h>_<16 hex digits>.png (ignored)")
            continue
        w, h = int(m[1]), int(m[2])
        if w not in SIZES or h not in SIZES:
            found.append(f"{f.name}: no texture of the game is {w}x{h}")
            continue
        try:
            pw, ph, _ = read_png(f.read_bytes())
        except (PngError, ValueError) as e:
            found.append(f"{f.name}: {e}")
            continue
        if not any(pw == w * k and ph == h * k for k in FACTORS):
            found.append(f"{f.name}: {pw}x{ph}, not {w}x{h} times 1, 2, 4, 8 or 16")
    return found


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    u = sub.add_parser("upscale", help="a mod folder from a NTR_TEXTURE_DUMP folder")
    u.add_argument("dump", type=Path)
    u.add_argument("mod", type=Path)
    u.add_argument("--scale", type=int, default=2)
    c = sub.add_parser("check", help="the files the engine would refuse")
    c.add_argument("mod", type=Path)
    args = ap.parse_args()
    if args.cmd == "upscale":
        return upscale(args.dump, args.mod, args.scale)
    found = problems(args.mod)
    for p in found:
        print(p)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
