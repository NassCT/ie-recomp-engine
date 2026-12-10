"""Reader for Nintendo DS cartridge images.

Covers what the tools need from a dump: the header, the ARM9/ARM7 binaries (with the
ARM9 decompressed and its autoload blocks split out), the ARM9 overlay table and the
NitroFS name/allocation tables.
"""

import struct
from dataclasses import dataclass, field

from . import blz

# Marker that follows the NitroSDK module parameters inside the ARM9 binary.
NITROCODE = struct.pack("<II", 0xDEC00621, 0x2106C0DE)
OVERLAY_FLAG_COMPRESSED = 0x01

_HEADER_SIZE = 0x200
# Order of the sixteen words stored from offset 0x20 of the header.
_REGION_WORDS = (
    "arm9_offset", "arm9_entry", "arm9_ram", "arm9_size",
    "arm7_offset", "arm7_entry", "arm7_ram", "arm7_size",
    "fnt_offset", "fnt_size", "fat_offset", "fat_size",
    "ovt9_offset", "ovt9_size", "ovt7_offset", "ovt7_size",
)
_OVERLAY_ENTRY = struct.Struct("<8I")
_PARAMS = struct.Struct("<7I")
_PARAMS_BEFORE_MAGIC = 0x1C
_AUTOLOAD_ENTRY = struct.Struct("<3I")
_ROOT_DIR = 0xF000
_MAX_DIR_DEPTH = 64


class RomError(ValueError):
    pass


def _ascii(raw: bytes) -> str:
    return raw.decode("ascii", "replace")


@dataclass(frozen=True)
class Header:
    title: str
    game_code: str
    maker_code: str
    unit_code: int
    rom_version: int
    arm9_offset: int
    arm9_entry: int
    arm9_ram: int
    arm9_size: int
    arm7_offset: int
    arm7_entry: int
    arm7_ram: int
    arm7_size: int
    fnt_offset: int
    fnt_size: int
    fat_offset: int
    fat_size: int
    ovt9_offset: int
    ovt9_size: int
    ovt7_offset: int
    ovt7_size: int
    rom_size: int

    @classmethod
    def parse(cls, raw: bytes) -> "Header":
        if len(raw) < _HEADER_SIZE:
            raise RomError("file too small for an NDS header")
        words = dict(zip(_REGION_WORDS, struct.unpack_from(f"<{len(_REGION_WORDS)}I", raw, 0x20)))
        (total,) = struct.unpack_from("<I", raw, 0x80)
        return cls(
            title=_ascii(raw[0x00:0x0C].rstrip(b"\0")),
            game_code=_ascii(raw[0x0C:0x10]),
            maker_code=_ascii(raw[0x10:0x12]),
            unit_code=raw[0x12],
            rom_version=raw[0x1E],
            rom_size=total,
            **words,
        )


@dataclass(frozen=True)
class Overlay:
    id: int
    ram_address: int
    ram_size: int
    bss_size: int
    sinit_start: int
    sinit_end: int
    file_id: int
    compressed_size: int
    flags: int

    @property
    def compressed(self) -> bool:
        return (self.flags & OVERLAY_FLAG_COMPRESSED) != 0

    @classmethod
    def parse(cls, raw: bytes, offset: int) -> "Overlay":
        *fields, size_and_flags = _OVERLAY_ENTRY.unpack_from(raw, offset)
        return cls(*fields, compressed_size=size_and_flags & 0x00FFFFFF, flags=size_and_flags >> 24)


@dataclass(frozen=True)
class ModuleParams:
    """The NitroSDK module parameter block that sits right before the NitroCode marker."""
    offset: int
    autoload_list: int
    autoload_list_end: int
    autoload_start: int
    static_bss_start: int
    static_bss_end: int
    compressed_static_end: int
    sdk_version: int

    @property
    def sdk_version_str(self) -> str:
        major, minor, relstep = self.sdk_version >> 24, (self.sdk_version >> 16) & 0xFF, self.sdk_version & 0xFFFF
        return f"{major}.{minor} (relstep {relstep})"


@dataclass
class Rom:
    data: bytes
    header: Header = field(init=False)

    def __post_init__(self):
        self.header = Header.parse(self.data)
        hdr = self.header
        checked = {
            "arm9": (hdr.arm9_offset, hdr.arm9_size),
            "arm7": (hdr.arm7_offset, hdr.arm7_size),
            "fnt": (hdr.fnt_offset, hdr.fnt_size),
            "fat": (hdr.fat_offset, hdr.fat_size),
            "ovt9": (hdr.ovt9_offset, hdr.ovt9_size),
        }
        for label, (start, length) in checked.items():
            if start + length > len(self.data):
                raise RomError(f"{label} region {start:#x}+{length:#x} is outside the file")
        self._fat_entries: tuple[tuple[int, int], ...] | None = None

    @classmethod
    def load(cls, path) -> "Rom":
        with open(path, "rb") as stream:
            return cls(stream.read())

    def _region(self, start: int, length: int) -> bytes:
        return self.data[start:start + length]

    # Binaries ---------------------------------------------------------------

    @property
    def arm9(self) -> bytes:
        return self._region(self.header.arm9_offset, self.header.arm9_size)

    @property
    def arm7(self) -> bytes:
        return self._region(self.header.arm7_offset, self.header.arm7_size)

    def module_params(self) -> ModuleParams:
        code = self.arm9
        marker = code.find(NITROCODE)
        if marker < _PARAMS_BEFORE_MAGIC:
            raise RomError("NitroCode magic not found in ARM9")
        start = marker - _PARAMS_BEFORE_MAGIC
        return ModuleParams(start, *_PARAMS.unpack_from(code, start))

    def arm9_decompressed(self) -> bytes:
        code = self.arm9
        packed_end = self.module_params().compressed_static_end
        if packed_end == 0:
            return code
        cut = packed_end - self.header.arm9_ram
        return blz.decompress(code[:cut]) + code[cut:]

    def autoloads(self, arm9: bytes) -> list[tuple[int, int, int, bytes]]:
        """The autoload blocks (ITCM, DTCM, ...) of a decompressed ARM9 binary.

        Each item is (ram_address, size, bss_size, data). The table between autoload_list
        and autoload_list_end describes the blocks, whose contents follow one another from
        autoload_start.
        """
        params = self.module_params()
        base = self.header.arm9_ram
        table = range(params.autoload_list - base, params.autoload_list_end - base, _AUTOLOAD_ENTRY.size)
        cursor = params.autoload_start - base
        result = []
        for at in table:
            ram, length, bss = _AUTOLOAD_ENTRY.unpack_from(arm9, at)
            if cursor + length > len(arm9):
                raise RomError(f"autoload block {ram:#x} runs past the ARM9 image")
            result.append((ram, length, bss, arm9[cursor:cursor + length]))
            cursor += length
        return result

    # Overlays ---------------------------------------------------------------

    def overlays9(self) -> list[Overlay]:
        table = self._region(self.header.ovt9_offset, self.header.ovt9_size)
        return [Overlay.parse(table, at) for at in range(0, len(table), _OVERLAY_ENTRY.size)]

    def overlay_decompressed(self, ov: Overlay) -> bytes:
        stored = self.file_data(ov.file_id)
        if not ov.compressed:
            return stored
        if ov.compressed_size:
            stored = stored[:ov.compressed_size]
        return blz.decompress(stored)

    # NitroFS ----------------------------------------------------------------

    def _allocation(self) -> tuple[tuple[int, int], ...]:
        # Parsed once: file_data() is called for every file when a dump is unpacked.
        if self._fat_entries is None:
            table = self._region(self.header.fat_offset, self.header.fat_size)
            self._fat_entries = tuple(struct.iter_unpack("<II", table[:len(table) // 8 * 8]))
        return self._fat_entries

    @property
    def fat(self) -> list[tuple[int, int]]:
        return list(self._allocation())

    def file_data(self, file_id: int) -> bytes:
        start, end = self._allocation()[file_id]
        return self.data[start:end]

    def files(self) -> list[tuple[str, int]]:
        """(path, file_id) of every named file, in name table order."""
        fnt = self._region(self.header.fnt_offset, self.header.fnt_size)
        listing: list[tuple[str, int]] = []

        def visit(directory: int, path: str, level: int):
            if level > _MAX_DIR_DEPTH:
                raise RomError("FNT directory nesting too deep")
            names_at, next_id, _ = struct.unpack_from("<IHH", fnt, (directory & 0x0FFF) * 8)
            at = names_at
            while (tag := fnt[at]) != 0:
                length = tag & 0x7F
                name = fnt[at + 1:at + 1 + length].decode("shift_jis", "replace")
                at += 1 + length
                if tag & 0x80:
                    (child,) = struct.unpack_from("<H", fnt, at)
                    at += 2
                    visit(child, path + name + "/", level + 1)
                else:
                    listing.append((path + name, next_id))
                    next_id += 1

        visit(_ROOT_DIR, "", 0)
        return listing
