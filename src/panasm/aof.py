"""Acorn Object Format (AOF84): the relocatable objects that Panos's `link` reads.

This is the format of Acorn's 32016 compilers, unrelated to ARM's later one of the same name. A
module is a stream of commands, each a byte and its parameters. panasm writes the packed layout,
whose commands come in the order of AOF84 appendix C. ns32k-research's
docs/analysis/acorn-object-format.md describes the format.
"""
from __future__ import annotations

import enum
from dataclasses import dataclass, field

MAGIC = b"PbE2"
NAME_MAX = 255

# Header type bits.
PACKED = 1 << 0
CASE_SENSITIVE = 1 << 1

# Area flags.
READONLY = 1 << 0
PIC = 1 << 1  # no relocation in the area
SHARED = 1 << 2
CODE = 1 << 3
COMMON = 1 << 4
NOINIT = 1 << 6
NO_NAMED_RELOC = 1 << 7  # no relocation of modes 3 and 4

# What Acorn's FORTRAN library uses for its common blocks. Every declaration of one must have the same flags.
COMMON_FLAGS = PIC | COMMON | NOINIT | NO_NAMED_RELOC

ZERO_RUN_MIN = 16  # the shortest run of zero bytes worth a repeat store of its own


class Mode(enum.IntEnum):
    """How to compute a link table entry or a relocated doubleword."""
    AREA = 1  # the address of an area, plus an offset
    SYMBOL = 3  # the address of a global symbol, plus an offset
    PROCEDURE = 4  # the descriptor of a global procedure
    LOCAL_PROCEDURE = 5  # the descriptor of a procedure of this module, at an offset in its code


class SymbolType(enum.IntEnum):
    ABSOLUTE = 0
    DATA = 1
    CODE = 2


@dataclass(frozen=True)
class Reference:
    """What a link table entry or a relocated doubleword holds."""
    mode: Mode
    offset: int = 0
    area: str | None = None  # AREA: the area's key
    module: str = ""  # SYMBOL and PROCEDURE: the exporting module, or empty for any
    name: str = ""

    def describe(self) -> str:
        where = f"{self.module}:{self.name}" if self.module else self.name
        plus = f"{self.offset:+}" if self.offset else ""
        return {
            Mode.AREA: f"address of {self.area}{plus}",
            Mode.SYMBOL: f"address of {where}{plus}",
            Mode.PROCEDURE: f"descriptor of {where}",
            Mode.LOCAL_PROCEDURE: f"descriptor of .program{self.offset:+}",
        }[self.mode]


@dataclass
class Area:
    """One area. `key` is how the source selects it: .program, .static, or its name."""
    key: str
    flags: int = 0
    name: str = ""  # only a common area's name is written
    align: int = 4
    size: int = 0  # of a common area, which has no data
    data: bytearray = field(default_factory=bytearray)
    relocations: list[tuple[int, Reference]] = field(default_factory=list)  # in order of offset

    @property
    def length(self) -> int:
        return self.size if self.flags & COMMON else len(self.data)

    @property
    def names_symbols(self) -> bool:
        return any(r.mode in (Mode.SYMBOL, Mode.PROCEDURE) for _, r in self.relocations)

    @property
    def written_flags(self) -> int:
        flags = self.flags
        if not self.names_symbols:
            flags |= NO_NAMED_RELOC
        if not self.relocations:
            flags |= PIC
        return flags


@dataclass(frozen=True)
class Symbol:
    """An exported symbol, under its external name."""
    type: SymbolType
    name: str
    offset: int
    area: str | None = None  # DATA: the area's key


@dataclass
class Module:
    name: str
    areas: dict[str, Area]
    symbols: list[Symbol]
    links: list[Reference]  # the link table: entry n is links[n]
    static_key: str
    entry: int | None = None
    handler: int | None = None
    timestamp: str = ""
    info: str = ""

    def encode(self) -> bytes:
        code = next((a for a in self.areas.values() if a.flags & CODE), None)
        static = self.areas.get(self.static_key)
        # Appendix C: areas that name symbols come first, then the code, SB's area, and the rest.
        ordered = [a for a in self.areas.values() if a.names_symbols]
        ordered += [a for a in (code, static) if a is not None and a not in ordered]
        ordered += [a for a in self.areas.values() if a not in ordered]
        tags = {a.key: n for n, a in enumerate(ordered, 1)}

        body = bytearray()
        if self.entry is not None:
            # AOF84 prefers a symbol called $GO$, but the link command of Panos 1.40 doesn't recognise it.
            body += b"\x10" + udisp(self.entry)
        if self.handler is not None:
            body += b"\x11" + udisp(self.handler)
        if code is not None and static is not None:
            body += bytes([15, Mode.AREA]) + udisp(tags[static.key]) + sdisp(0)
        for sym in sorted(self.symbols, key=lambda s: s.type is not SymbolType.CODE):
            body += bytes([5, sym.type]) + sdisp(sym.offset)
            if sym.type is SymbolType.DATA:
                body += udisp(tags[sym.area])
            body += string(sym.name)
        numbered = list(enumerate(self.links))
        for n, ref in sorted(numbered, key=lambda item: item[1].mode is not Mode.PROCEDURE):
            body += b"\x09" + sdisp(n) + _reference(ref, tags)
        for area in ordered:
            body += b"\x04" + area.written_flags.to_bytes(4, "little")
            body += udisp(area.align.bit_length() - 1) + udisp(area.length) + string(area.name)
        for area in ordered:
            if area.length and not area.flags & NOINIT:
                body += b"\x06" + udisp(tags[area.key]) + udisp(0) + _contents(area, tags)
        body += b"\x02"

        before = bytes([1]) + MAGIC + bytes([PACKED | CASE_SENSITIVE])
        after = string(self.name) + string(self.timestamp) + string(self.info)
        length = len(before) + 5 + len(after) + len(body)
        return before + b"\xE0" + length.to_bytes(4, "little") + after + bytes(body)


def _reference(ref: Reference, tags: dict[str, int]) -> bytes:
    """The mode and fields that initialise-link and relocate-doubleword commands share."""
    out = bytes([ref.mode])
    if ref.mode is not Mode.PROCEDURE:
        out += sdisp(ref.offset)
    if ref.mode is Mode.AREA:
        out += udisp(tags[ref.area])
    if ref.mode in (Mode.SYMBOL, Mode.PROCEDURE):
        out += string(ref.module) + string(ref.name)
    return out


def _contents(area: Area, tags: dict[str, int]) -> bytes:
    out = b""
    start = 0
    for offset, ref in area.relocations:
        out += _store(bytes(area.data[start:offset])) + b"\x0B" + _reference(ref, tags)
        start = offset + 4  # the command fills the doubleword itself
    return out + _store(bytes(area.data[start:]))


def _store(data: bytes) -> bytes:
    """Store commands for some bytes, with a repeat store for each long run of zeros."""
    out = bytearray()
    start = pos = 0

    def block(end: int) -> bytes:
        return b"\x07" + udisp(end - start) + data[start:end] if end > start else b""

    while (zero := data.find(bytes(ZERO_RUN_MIN), pos)) >= 0:
        end = zero
        while end < len(data) and data[end] == 0:
            end += 1
        out += block(zero) + b"\x08" + udisp(end - zero) + b"\x01\x00"
        start = pos = end
    return bytes(out + block(len(data)))


# --- fields ---------------------------------------------------------------------------------
# An AOF disp is like the CPU's displacement, but its 4-byte form has 29 bits, and it has a 5-byte form.

def udisp(value: int) -> bytes:
    value &= 0xFFFFFFFF
    return _disp(value, next((bits for bits in (7, 14, 29) if value < 1 << bits), 32))


def sdisp(value: int) -> bytes:
    value = ((value + (1 << 31)) & 0xFFFFFFFF) - (1 << 31)
    return _disp(value, next((bits for bits in (7, 14, 29) if -(1 << bits - 1) <= value < 1 << bits - 1), 32))


def _disp(value: int, bits: int) -> bytes:
    if bits == 32:
        return b"\xE0" + (value & 0xFFFFFFFF).to_bytes(4, "little")
    length, prefix = {7: (1, 0), 14: (2, 0x80), 29: (4, 0xC0)}[bits]
    data = bytearray((value & ((1 << bits) - 1)).to_bytes(length, "big"))
    data[0] |= prefix
    return bytes(data)


def string(text: str) -> bytes:
    data = text.encode("latin-1")
    if len(data) > NAME_MAX:
        raise ValueError(f"a string in an object has at most {NAME_MAX} characters, not {len(data)}")
    return bytes([len(data)]) + data


def name_problem(name: str) -> str | None:
    """Why `name` cannot be an external name, or None if it can."""
    if not name:
        return "it is empty"
    if len(name) > NAME_MAX:
        return f"it is {len(name)} characters long, and the limit is {NAME_MAX}"
    if any(not 32 <= ord(c) <= 126 for c in name):
        return "it has a character that is not printable ASCII"
    return None
