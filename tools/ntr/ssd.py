"""Writes a script of IE1 and IE2 (SSD): its commands one after the other, with the texts of their arguments.

docs/modding/WORLD.md has the format; tools/ie_world.py reads it.
"""
import struct
from dataclasses import dataclass


@dataclass(frozen=True)
class Result:
    """What the command of this number gave (the first command is 1)."""
    of: int


@dataclass(frozen=True)
class Variable:
    """One of the game's variables."""
    number: int


Argument = int | float | str | bytes | Result | Variable


def _assemble(commands: list[tuple], first_place) -> tuple[bytes, bytes]:
    records, texts, count = bytearray(), bytearray(), 0
    for i, (op, *arguments) in enumerate(commands, 1):
        kinds, values = bytearray((len(arguments) + 7) // 8 * 4), []
        for j, a in enumerate(arguments):
            if isinstance(a, (str, bytes)):
                text = a.encode("ascii") if isinstance(a, str) else a
                text = text.ljust((len(text) + 5) // 4 * 4, b"\0")
                texts += struct.pack("<4H", i, first_place(kinds) + j, 8 + len(text), 0) + text
                kind, value = 3, count
                count += 1
            elif isinstance(a, float):
                kind, value = 2, round(a * 4096)
            elif isinstance(a, Result):
                kind, value = 4, a.of
            elif isinstance(a, Variable):
                kind, value = 5, a.number
            else:
                kind, value = 1, a
            kinds[j // 2] |= kind << 4 * (j % 2)
            values.append(value)
        records += struct.pack("<HHHBB", i, 8 + len(kinds) + 4 * len(values), op, len(arguments), 1) + kinds
        records += struct.pack(f"<{len(values)}i", *values)
    head = struct.pack("<4sHHIHHIIII", b"SSD", 1, 3, 0x20 + len(records) + len(texts), len(commands), count,
                       len(records), len(texts), 0, 0)
    return head + records, bytes(texts)


def write(commands: list[tuple]) -> bytes:
    """Each command: its number, then its arguments. An int stays one, a float is a 20.12 number, a str a text."""
    return b"".join(_assemble(commands, lambda kinds: len(kinds) // 4))


def write_event(commands: list[tuple]) -> tuple[bytes, bytes]:
    """An event's script (eve) and its texts, which the game keeps in another pack (evet)."""
    code, texts = _assemble(commands, lambda kinds: 1)
    return code, struct.pack("<I", len(texts)) + texts
