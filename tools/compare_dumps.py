#!/usr/bin/env python3
"""Compare two dumps of the same game: ARM9/ARM7, overlays and NitroFS files.

Usage: python3 tools/compare_dumps.py <base.nds> <other.nds> [--json report.json]

Every overlay that differs is listed with its ranges of differing bytes, which shows
whether a modification changed code or only data such as strings and tables. Supported
dumps must share identical code, since the recompiler works from a single one.
"""

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from ntr.rom import Rom  # noqa: E402

_SCAN = 256  # bytes compared at once while skipping equal stretches


def _mismatches(a: bytes, b: bytes):
    """Offsets where a and b differ, in increasing order; the tail of the longer one counts."""
    shared = min(len(a), len(b))
    pos = 0
    while pos < shared:
        stop = min(pos + _SCAN, shared)
        if a[pos:stop] != b[pos:stop]:
            for k in range(pos, stop):
                if a[k] != b[k]:
                    yield k
        pos = stop
    yield from range(shared, max(len(a), len(b)))


def diff_runs(a: bytes, b: bytes, gap: int = 4) -> list[tuple[int, int]]:
    """(start, length) of each run of differing bytes; runs at most gap apart are joined.

    Bytes beyond the end of the shorter buffer count as differing.
    """
    runs: list[tuple[int, int]] = []
    first = prev = None
    for k in _mismatches(a, b):
        if first is not None and k - prev > gap:
            runs.append((first, prev - first + 1))
            first = None
        if first is None:
            first = k
        prev = k
    if first is not None:
        runs.append((first, prev - first + 1))
    return runs


def _overlay_entry(ov, ours: bytes, theirs: bytes) -> dict:
    runs = diff_runs(ours, theirs)
    return {
        "id": ov.id,
        "size": [f"{len(ours):#x}", f"{len(theirs):#x}"],
        "first_diff": f"{ov.ram_address + runs[0][0]:#010x}",
        "runs": [[f"{ov.ram_address + start:#010x}", length] for start, length in runs],
    }


def compare(base: Rom, other: Rom) -> dict:
    arm9_equal = base.arm9_decompressed() == other.arm9_decompressed()
    arm7_equal = base.arm7 == other.arm7
    changed_overlays = []
    for ov_base, ov_other in zip(base.overlays9(), other.overlays9(), strict=True):
        ours, theirs = base.overlay_decompressed(ov_base), other.overlay_decompressed(ov_other)
        if ours != theirs:
            changed_overlays.append(_overlay_entry(ov_base, ours, theirs))

    base_files, other_files = dict(base.files()), dict(other.files())
    common = base_files.keys() & other_files.keys()
    return {
        "arm9_equal": arm9_equal,
        "arm7_equal": arm7_equal,
        "overlays": changed_overlays,
        "files_only_in_base": sorted(base_files.keys() - other_files.keys()),
        "files_only_in_other": sorted(other_files.keys() - base_files.keys()),
        "files_changed": sorted(path for path in common
                                if base.file_data(base_files[path]) != other.file_data(other_files[path])),
    }


def _summary(report: dict) -> list[str]:
    lines = [
        f"arm9 equal: {report['arm9_equal']}",
        f"arm7 equal: {report['arm7_equal']}",
        f"overlays changed: {len(report['overlays'])}",
    ]
    for ov in report["overlays"]:
        old_size, new_size = ov["size"]
        lines.append(f"  ov{ov['id']:03d} size {old_size} -> {new_size}, "
                     f"{len(ov['runs'])} runs, first at {ov['first_diff']}")
    lines.append(f"files changed: {len(report['files_changed'])}, "
                 f"only in base: {len(report['files_only_in_base'])}, "
                 f"only in other: {len(report['files_only_in_other'])}")
    return lines


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("base", type=Path)
    parser.add_argument("other", type=Path)
    parser.add_argument("--json", type=Path, help="write the full report here")
    args = parser.parse_args()

    report = compare(Rom.load(args.base), Rom.load(args.other))
    print("\n".join(_summary(report)))
    if args.json:
        args.json.write_text(json.dumps(report, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
