#!/usr/bin/env python3
"""Analysis of a game's code: function map, recompiler manifest, Ghidra project.

  python3 tools/analyze.py dsd <retail.nds>           function map from ds-decomp -> config/<game>/dsd
  python3 tools/analyze.py manifest [ovNNN ...]       recompiler input -> build/recomp[-<game>]/manifest.tsv
  python3 tools/analyze.py manifest --template OUT    the same with {modules}/... paths, for the kit
  python3 tools/analyze.py names                      put config/<game>/names.tsv into the dsd symbols
  python3 tools/analyze.py ghidra                     headless Ghidra project -> build/ghidra[-<game>]
  python3 tools/analyze.py decompile 0x02000c8c ov132:0x0213acc0 FS_LoadOverlay
  python3 tools/analyze.py asm 0x0201f7a4
  python3 tools/analyze.py export ram itcm            whole blocks -> build/ghidra[-<game>]/export/<block>.c

The function map (functions, labels, sections of the ARM9, ITCM, DTCM and every overlay)
comes from ds-decomp ("dsd init") once, and is committed under config/<game>/dsd: it is the
source of truth for symbol names. The code itself is read from build/extract[-<game>]
(tools/extract.py) and from the overlays extracted by dsd or by "ntr-recomp extract".

--game <name> (or NTR_GAME) picks config/<name>; without it, ie2fr. Each game works in its
own build folders, build/<dir>-<game>.

Tools are found through DSD, GHIDRA_INSTALL_DIR and JAVA_HOME, else under ~/tools.
"""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
HOME_TOOLS = Path.home() / "tools"
DSD_VERSION = "0.12.1"
DEFAULT_GAME = "ie2fr"

# The selected game, set by main().
GAME = DEFAULT_GAME
CONFIG = ROOT / "config" / DEFAULT_GAME


# ---- game and folders --------------------------------------------------------------------

def game_dir(game: str) -> Path:
    """config/<game>, or exit listing the games that have a dumps.json."""
    folder = ROOT / "config" / game
    if (folder / "dumps.json").is_file():
        return folder
    games = sorted(p.name for p in (ROOT / "config").iterdir() if (p / "dumps.json").is_file())
    sys.exit(f"error: unknown game '{game}' (available: {', '.join(games)})")


def parse_game(argv: list[str]) -> str:
    """The game named by --game in argv, else NTR_GAME, else ie2fr."""
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--game", default=os.environ.get("NTR_GAME") or DEFAULT_GAME)
    known, _ = parser.parse_known_args(argv)
    return known.game


def work_dir(name: str, game: str | None = None) -> Path:
    """build/<name>-<game>: each game has its own folders."""
    game = game or GAME
    return BUILD / f"{name}-{game}"


def tool_path(env: str, default: Path) -> Path:
    """A tool from the environment variable env, else default (with .exe on Windows)."""
    path = Path(os.environ.get(env, default))
    if not path.exists() and os.name == "nt":
        exe = path.with_name(path.name + ".exe")
        if exe.exists():
            path = exe
    if not path.exists():
        sys.exit(f"error: {path} not found (set {env})")
    return path


def run(cmd: list, **kw):
    print("+", " ".join(map(str, cmd)), flush=True)
    subprocess.run([str(part) for part in cmd], check=True, **kw)


# ---- dsd: the function map ---------------------------------------------------------------

def cmd_dsd(args):
    dsd = tool_path("DSD", HOME_TOOLS / f"ds-decomp-{DSD_VERSION}" / "bin" / "dsd")
    answer = subprocess.run([dsd, "--version"], capture_output=True, text=True, check=True)
    found = answer.stdout.split()[-1]
    if found != DSD_VERSION:
        sys.exit(f"error: dsd {found} found, this pipeline is pinned to {DSD_VERSION}")

    catalog = json.loads((CONFIG / "dumps.json").read_text(encoding="utf-8"))
    retail = next(d for d in catalog["dumps"] if d["variant"] == catalog["canonical"])
    with open(args.rom, "rb") as f:
        sha1 = hashlib.file_digest(f, "sha1").hexdigest()
    if sha1 != retail["sha1"]:
        sys.exit(f"error: analysis runs on the {retail['variant']} dump only (SHA-1 {retail['sha1']}), got {sha1}")

    target = CONFIG / "dsd"
    if target.exists() and not args.force:
        sys.exit(f"error: {target} exists; it may hold manual renames. Pass --force to regenerate it")
    work = work_dir("dsd")
    extract = work / "extract"
    for old in (extract, target):
        shutil.rmtree(old, ignore_errors=True)
    run([dsd, "rom", "extract", "-r", args.rom, "-o", extract])
    run([dsd, "init", "-r", extract / "config.yaml", "-o", target, "-b", work / "build"])


# ---- symbols -----------------------------------------------------------------------------

def symbols_file(module: str) -> Path:
    arm9 = CONFIG / "dsd" / "arm9"
    if module == "main":
        return arm9 / "symbols.txt"
    if module in ("itcm", "dtcm"):
        return arm9 / module / "symbols.txt"
    return arm9 / "overlays" / module / "symbols.txt"


def symbol_address(fields: list[str]) -> int | None:
    for field in fields:
        if field.startswith("addr:"):
            return int(field[5:], 16)
    return None


def load_names() -> dict[str, dict[int, str]]:
    """config/<game>/names.tsv as {module: {address: name}}; a name or address used twice is an error."""
    path = CONFIG / "names.tsv"
    by_module: dict[str, dict[int, str]] = {}
    first_use: dict[str, str] = {}
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        module, address, name, *_ = line.split("\t")
        where = f"{path.name}:{number}"
        if name in first_use:
            sys.exit(f"error: {where}: {name} already used at {first_use[name]}")
        table = by_module.setdefault(module, {})
        value = int(address, 16)
        if value in table:
            sys.exit(f"error: {where}: {address} already named {table[value]}")
        table[value] = name
        first_use[name] = where
    return by_module


def cmd_names(args):
    applied = 0
    for module, table in load_names().items():
        path = symbols_file(module)
        lines = path.read_text(encoding="utf-8").splitlines()
        named = set()
        for index, line in enumerate(lines):
            fields = line.split(" ")
            if len(fields) < 2:
                continue
            address = symbol_address(fields)
            # Labels are the extra entry points inside a function (e.g. _ll_sdiv).
            if address in table and fields[1].startswith(("kind:function", "kind:label")):
                fields[0] = table[address]
                lines[index] = " ".join(fields)
                named.add(address)
        missing = sorted(set(table) - named)
        if missing:
            sys.exit(f"error: {module}: no dsd function or label at " + ", ".join(f"{a:#010x}" for a in missing))
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        applied += len(named)
        print(f"{module}: {len(named)} names")
    print(f"applied {applied} names; rebuild with 'tools/analyze.py ghidra'")


def read_sections(path: Path) -> list[tuple[int, int, str]]:
    """(start, end, kind) of every section line of a dsd delinks.txt."""
    sections = []
    for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        fields = dict(f.split(":", 1) for f in line.split()[1:] if ":" in f)
        if "start" in fields and "end" in fields and "kind" in fields:
            start, end = int(fields["start"], 16), int(fields["end"], 16)
            if end < start:
                sys.exit(f"error: {path}:{lineno}: inverted section range {start:#x}..{end:#x}")
            sections.append((start, end, fields["kind"]))
    return sections


# ---- manifest ----------------------------------------------------------------------------

def _parse_mode(mode: str, where: str) -> str:
    if mode not in ("arm", "thumb"):
        sys.exit(f"error: {where}: invalid routine mode '{mode}' (expected 'arm' or 'thumb')")
    return mode


def module_rows(name: str, base: str, data, symbols: Path) -> list[str]:
    rows = [f"module\t{name}\t{base}\t{data}"]
    rows += [f"section\t{start:#010x}\t{end:#010x}\t{kind}" for start, end, kind in
             read_sections(symbols.parent / "delinks.txt")]
    for lineno, line in enumerate(symbols.read_text(encoding="utf-8").splitlines(), 1):
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        fields = stripped.split()
        if len(fields) < 3:
            continue
        kind = fields[1]
        addr_field = next((f[len("addr:"):] for f in fields[2:] if f.startswith("addr:")), None)
        if addr_field is None:
            sys.exit(f"error: {symbols}:{lineno}: missing addr field")
        where = f"{symbols}:{lineno}"
        if kind.startswith("kind:function(") and kind.endswith(")"):
            params = kind[len("kind:function("):-1].split(",")
            mode = _parse_mode(params[0], where)
            size = next((p[len("size="):] for p in params if p.startswith("size=")), None)
            if size is None:
                sys.exit(f"error: {where}: function missing size parameter")
            int(addr_field, 16)
            int(size, 0)
            rows.append(f"func\t{addr_field}\t{size}\t{mode}\t{fields[0]}")
        elif kind.startswith("kind:label(") and kind.endswith(")"):
            mode = _parse_mode(kind[len("kind:label("):-1].split(",")[0], where)
            int(addr_field, 16)
            rows.append(f"entry\t{addr_field}\t{mode}\t{fields[0]}")
    return rows


def config_rows(file: str) -> list[list[str]]:
    """The tab-separated rows of config/<game>/<file>, without comments and blank lines."""
    text = (CONFIG / file).read_text(encoding="utf-8")
    return [line.split("\t") for line in text.splitlines() if line.strip() and not line.startswith("#")]


def cmd_manifest(args):
    """Modules, code sections, functions, labels, code blobs and HLE hooks for ntr-recomp.

    With --template, the modules are named {modules}/arm9/arm9.bin, ... (what the kit's
    extraction writes on the player's PC) and no game file is read.
    """
    layout = json.loads((CONFIG / "layout" / "retail.json").read_text(encoding="utf-8"))
    arm9 = layout["arm9"]
    overlays = layout["overlays"]
    autoloads = (("itcm", arm9["autoloads"][0]), ("dtcm", arm9["autoloads"][1]))
    out = work_dir("recomp")
    out.mkdir(parents=True, exist_ok=True)

    if args.template:
        data = {name: f"{{modules}}/arm9/{name}.bin" for name in ("itcm", "dtcm")}
        data["main"] = "{modules}/arm9/arm9.bin"
        overlay_dir = "{modules}/arm9_overlays"
    else:
        extract = work_dir("extract") / "retail"
        static = out / "arm9_static.bin"
        static_size = int(arm9["autoload_start"], 16) - int(arm9["ram_address"], 16)
        static.write_bytes((extract / "arm9.bin").read_bytes()[:static_size])
        data = {"main": static}
        for name, block in autoloads:
            data[name] = extract / "autoload" / f"{block['ram_address'][2:]}.bin"
        overlay_dir = work_dir("dsd") / "extract" / "arm9_overlays"  # DS Protect decrypted

    modules = [("main", arm9["ram_address"], data["main"])]
    modules += [(name, block["ram_address"], data[name]) for name, block in autoloads]
    known_overlays = {f"ov{ov['id']:03d}" for ov in overlays}
    only = set(args.overlays or ())
    unknown = sorted(only - known_overlays)
    if unknown:
        sys.exit("error: unknown overlay(s): " + ", ".join(unknown))
    for ov in overlays:
        name = f"ov{ov['id']:03d}"
        if not only or name in only:
            modules.append((name, ov["ram_address"], f"{overlay_dir}/{name}.bin"))

    blobs: dict[str, list[str]] = {}
    for row in config_rows("code_blobs.tsv"):
        if len(row) < 5:
            sys.exit(f"error: code_blobs.tsv: expected at least 5 columns, got {len(row)}")
        module, address, size, mode, name, *_ = row
        _parse_mode(mode, f"code_blobs.tsv ({name})")
        if int(size, 0) <= 0:
            sys.exit(f"error: code_blobs.tsv ({name}): non-positive blob size {size}")
        blobs.setdefault(module, []).append(f"func\t{int(address, 16):#010x}\t{size}\t{mode}\t{name}")

    rows = []
    for name, base, path in modules:
        rows += module_rows(name, base, path, symbols_file(name))
        rows += blobs.get(name, [])
    rows += [f"hle\t{name}\t{hle_id}" for name, hle_id, *_ in config_rows("hle.tsv")]
    manifest = args.template or out / "manifest.tsv"
    manifest.write_text("\n".join(rows) + "\n", encoding="utf-8")
    print(f"manifest: {manifest} ({len(modules)} modules)")


# ---- Ghidra ------------------------------------------------------------------------------

def ghidra_env() -> tuple[Path, dict]:
    ghidra = tool_path("GHIDRA_INSTALL_DIR", HOME_TOOLS / "ghidra_12.1.4_PUBLIC")
    env = dict(os.environ)
    if "JAVA_HOME" not in env:
        jdks = sorted(HOME_TOOLS.glob("jdk-21*"))
        if jdks:
            env["JAVA_HOME"] = str(jdks[-1])
            env["PATH"] = f"{jdks[-1] / 'bin'}{os.pathsep}{env['PATH']}"
    return ghidra, env


def cmd_ghidra(args):
    ghidra, env = ghidra_env()
    layout = json.loads((CONFIG / "layout" / "retail.json").read_text(encoding="utf-8"))
    arm9 = layout["arm9"]
    extract = work_dir("extract") / "retail"
    dsd_arm9 = CONFIG / "dsd" / "arm9"
    overlays = work_dir("dsd") / "extract" / "arm9_overlays"
    for needed in (extract / "arm9.bin", dsd_arm9 / "symbols.txt", overlays):
        if not needed.exists():
            sys.exit(f"error: {needed} missing; run tools/extract.py and 'tools/analyze.py dsd' first")

    out = work_dir("ghidra")
    out.mkdir(parents=True, exist_ok=True)
    # The "ram" block holds the static ARM9 only; the autoloads are mapped at their own addresses.
    static = out / "arm9_static.bin"
    static_size = int(arm9["autoload_start"], 16) - int(arm9["ram_address"], 16)
    static.write_bytes((extract / "arm9.bin").read_bytes()[:static_size])

    rows = [f"main\t{dsd_arm9 / 'symbols.txt'}"]
    for name, block in (("itcm", arm9["autoloads"][0]), ("dtcm", arm9["autoloads"][1])):
        base = block["ram_address"]
        rows.append(f"block\t{name}\t{base}\t{extract / 'autoload' / (base[2:] + '.bin')}\t"
                    f"{dsd_arm9 / name / 'symbols.txt'}")
    for ov in layout["overlays"]:
        name = f"ov{ov['id']:03d}"
        rows.append(f"overlay\t{name}\t{ov['ram_address']}\t{overlays / (name + '.bin')}\t"
                    f"{dsd_arm9 / 'overlays' / name / 'symbols.txt'}")
    manifest = out / "manifest.tsv"
    manifest.write_text("\n".join(rows) + "\n", encoding="utf-8")

    run([ghidra / "support" / "analyzeHeadless", out, GAME,
         "-import", static, "-overwrite",
         "-loader", "BinaryLoader", "-loader-baseAddr", arm9["ram_address"],
         "-processor", "ARM:LE:32:v5t", "-cspec", "default",
         "-scriptPath", ROOT / "tools" / "ghidra",
         "-preScript", "ImportGame.java", manifest,
         "-log", out / "analyze.log"], env=env)
    print(f"project: {out / (GAME + '.gpr')}")


def ghidra_project() -> tuple[Path, Path, dict]:
    ghidra, env = ghidra_env()
    out = work_dir("ghidra")
    if not (out / f"{GAME}.gpr").exists():
        sys.exit("error: run 'tools/analyze.py ghidra' first")
    return ghidra, out, env


def run_post_script(script: str, *script_args) -> None:
    ghidra, out, env = ghidra_project()
    run([ghidra / "support" / "analyzeHeadless", out, GAME,
         "-process", "arm9_static.bin", "-noanalysis", "-readOnly",
         "-scriptPath", ROOT / "tools" / "ghidra",
         "-postScript", script, *script_args,
         "-log", out / ("export.log" if script == "ExportC.java" else "query.log")],
        env=env, stdout=subprocess.DEVNULL)


def run_query_script(script: str, result_name: str, targets: list[str]):
    result = work_dir("ghidra") / result_name
    run_post_script(script, result, *targets)
    print(result.read_text(encoding="utf-8"))


def cmd_decompile(args):
    run_query_script("Decompile.java", "decompile.c", args.targets)


def cmd_asm(args):
    run_query_script("Disasm.java", "disasm.s", args.targets)


def cmd_export(args):
    export = work_dir("ghidra") / "export"
    run_post_script("ExportC.java", export, *args.blocks)
    print(f"exported: {export}")


# ---- command line ------------------------------------------------------------------------

def main():
    global GAME, CONFIG
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", default=os.environ.get("NTR_GAME") or DEFAULT_GAME,
                    help="config/<game> to work on (default: NTR_GAME or ie2fr)")
    sub = ap.add_subparsers(required=True)

    def command(name, func, help_text):
        p = sub.add_parser(name, help=help_text)
        p.set_defaults(func=func)
        return p

    p = command("dsd", cmd_dsd, "run dsd extract + init on the retail dump")
    p.add_argument("rom", type=Path)
    p.add_argument("--force", action="store_true", help="overwrite config/<game>/dsd")
    p = command("manifest", cmd_manifest, "write build/recomp/manifest.tsv for ntr-recomp")
    p.add_argument("overlays", nargs="*", help="overlay names to include (default: all)")
    p.add_argument("--template", type=Path, help="write a {modules}/... template here instead (no dump needed)")
    command("names", cmd_names, "apply config/<game>/names.tsv to the dsd symbols")
    command("ghidra", cmd_ghidra, "build the headless Ghidra project")
    for name, func, what in (("decompile", cmd_decompile, "decompile"), ("asm", cmd_asm, "disassemble")):
        p = command(name, func, f"{what} functions from the Ghidra project")
        p.add_argument("targets", nargs="+", help="0xADDR, ovNNN:0xADDR or function name")
    p = command("export", cmd_export, "decompile whole memory blocks to build/ghidra/export/<block>.c")
    p.add_argument("blocks", nargs="+", help="block names: ram, itcm, ov000...")

    GAME = parse_game(sys.argv[1:])
    CONFIG = game_dir(GAME)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
