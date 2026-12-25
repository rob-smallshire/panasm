"""The assembler, as Python sees it. The work is done in C: `panasm._core` is the core in `core/`, which the
standalone program shares.

An assembly gives a flat binary image or an Acorn object module, and enough about it for a listing.
"""
from __future__ import annotations

import enum
import struct
from dataclasses import dataclass
from pathlib import Path

from panasm import __version__, _core, isa
from panasm.diagnostics import Diagnostic, DiagnosticSink, Severity, SourceFile, Span

OUTPUT_FORMATS = ("binary", "aof")
MIN_NUMBER, MAX_NUMBER = -(1 << 31), (1 << 32) - 1
_SEVERITIES = (Severity.ERROR, Severity.WARNING, Severity.NOTE)


# --- symbols --------------------------------------------------------------------------------

class K(enum.Enum):
    """Kinds of value, in the order of pa.h's PA_NUMBER and so on."""
    NUMBER = "number"
    ADDRESS = "address"
    FLOAT = "floating-point value"
    REG = "register"
    BASED = "addressing mode"
    EXTERNAL = "imported symbol"


_KINDS = tuple(K)


@dataclass(frozen=True)
class Import:
    name: str  # in the module that exports it
    procedure: bool


@dataclass(frozen=True)
class Value:
    kind: K
    num: int = 0  # NUMBER: the value; ADDRESS: the address; BASED: the (outer) offset
    flt: float = 0.0
    reg: str | None = None  # REG, BASED
    inner: int | None = None  # BASED memory relative: the inner displacement
    area: str | None = None  # ADDRESS in an object module: the area it is an offset in
    external: Import | None = None

    def mode_text(self) -> str:
        if self.kind is not K.BASED:
            return ""
        if self.inner is not None:
            return f"{self.num}({self.inner}({self.reg}))"
        return f"{self.num}({self.reg})"


@dataclass(frozen=True)
class Symbol:
    name: str
    value: Value


# --- object modules -------------------------------------------------------------------------

class Mode(enum.IntEnum):
    """How the linker computes a link table entry or a relocated double word."""
    AREA = 1  # the address of an area, plus an offset
    SYMBOL = 3  # the address of a global symbol, plus an offset
    PROCEDURE = 4  # the descriptor of a global procedure
    LOCAL_PROCEDURE = 5  # the descriptor of a procedure of this module, at an offset in its code


@dataclass(frozen=True)
class Reference:
    """What a link table entry or a relocated double word holds."""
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


@dataclass(frozen=True)
class Area:
    key: str  # how the source selects it: .program, .static, or its name; or '.comm NAME'
    length: int
    relocations: list[tuple[int, Reference]]  # in order of offset


@dataclass(frozen=True)
class Module:
    name: str
    areas: dict[str, Area]
    links: list[Reference]  # the link table: entry n is links[n]


# --- results --------------------------------------------------------------------------------

@dataclass(frozen=True)
class ListingLine:
    source: SourceFile
    line: int
    op_name: str  # in upper case, or empty
    label: str | None  # the first, or the symbol of a .equ
    address: int | None  # None in a .dsect
    data: bytes
    area: str | None = None  # in an object module


@dataclass
class Assembly:
    """The result of a successful assembly. For an object module, `image` is the object file's bytes, and
    `module` describes it."""
    origin: int
    origin_given: bool  # by a load address or .org
    image: bytes
    entry: int | None  # from .entry
    symbols: dict[str, Symbol]
    listing: list[ListingLine]
    diagnostics: DiagnosticSink
    module: Module | None = None

    @property
    def end(self) -> int:
        return self.origin + len(self.image)


class Assembler:
    def __init__(self, cpu: str = isa.DEFAULT_PROCESSOR_SET, *, load_address: int | None = None,
                 include_dirpaths: list[Path] | None = None, defines: dict[str, int] | None = None,
                 errata: bool = True, sink: DiagnosticSink | None = None, output_format: str = "binary",
                 timestamp: str = ""):
        if cpu not in isa.PROCESSOR_SETS:
            raise ValueError(f"unknown processor set {cpu!r}")
        if output_format not in OUTPUT_FORMATS:
            raise ValueError(f"unknown output format {output_format!r}")
        if load_address is not None and not 0 <= load_address <= MAX_NUMBER:
            raise ValueError(f"the load address {load_address} does not fit in 32 bits")
        for name, value in (defines or {}).items():
            if not MIN_NUMBER <= value <= MAX_NUMBER:
                raise ValueError(f"the value of {name}, {value}, does not fit in 32 bits")
        self.object_format = output_format == "aof"
        self.timestamp = timestamp  # recorded in an object module
        self.cpu = cpu
        self.load_address = load_address
        self.include_dirpaths = list(include_dirpaths or [])
        self.defines = dict(defines or {})
        self.errata = errata
        self.sink = sink or DiagnosticSink()

    def assemble_file(self, filepath: Path) -> Assembly | None:
        filepath = Path(filepath)
        try:
            text = filepath.read_bytes().decode("latin-1")
        except OSError as exc:
            self.sink.error(f"cannot read {filepath}: {exc.strerror}")
            return None
        return self.assemble_source(SourceFile(str(filepath), text, filepath))

    def assemble_text(self, text: str, name: str = "<input>") -> Assembly | None:
        return self.assemble_source(SourceFile(name, text))

    def assemble_source(self, source: SourceFile) -> Assembly | None:
        assembly, diagnostics = self._assemble(source, b"?")
        if assembly is not None and (wide := _first_wide_character(source, range(1, len(source.lines) + 1))):
            # A character with no 8-bit code was replaced, which matters unless it is only in a comment.
            other, _ = self._assemble(source, b"!")
            changed = [a.line for a, b in zip(assembly.listing, other.listing if other else [])
                       if a.source is source and a.data != b.data]
            if other is None or other.image != assembly.image:
                span = _first_wide_character(source, changed) or wide
                diagnostics.append(Diagnostic(Severity.ERROR, f"character '{span.text}' has no 8-bit code", span))
                assembly = None
        self.sink.extend(diagnostics)
        return None if self.sink.error_count else assembly

    def _assemble(self, source: SourceFile, replacement: bytes) -> tuple[Assembly | None, list[Diagnostic]]:
        """The assembly, or None after errors, with each wide character replaced."""
        filepaths = {"0": source.filepath}  # the core knows each file by a number
        texts = {"0": source.text}
        wide_texts = []  # those that messages may quote, but that Latin-1 can't hold

        def narrow(text: str) -> bytes:
            data = text.encode("utf-8", "surrogateescape")
            if not text.isascii():
                wide_texts.append((data.decode("latin-1"), text))
            return data

        def include(from_: str, wanted: str) -> tuple[bytes | None, bytes]:
            here = filepaths[from_].parent if filepaths[from_] else Path.cwd()
            candidates = [here / wanted] + [d / wanted for d in self.include_dirpaths]
            for candidate in candidates:
                if "\0" not in wanted and candidate.is_file():
                    data = candidate.read_bytes()
                    key = str(len(filepaths))
                    filepaths[key], texts[key] = candidate, data.decode("latin-1")
                    return data, key.encode()
            return None, narrow(", ".join(str(c.parent) for c in candidates))

        module_name = narrow(source.filepath.stem if source.filepath else "")
        ok, reported, files, listing, image, symbols, origin, origin_given, entry, module, self.pass_count = \
            _core.assemble(_narrowed(source.text, replacement), self.cpu, include, self.object_format, self.load_address, self.errata,
                           self.sink.warnings_as_errors, self.sink.max_errors, module_name,
                           self.timestamp.encode("latin-1"), f"panasm {__version__}".encode(),
                           [(name.encode("latin-1"), value) for name, value in self.defines.items()])

        sources: list[SourceFile] = []

        def span(place) -> Span | None:
            return place and Span(sources[place[0]], *place[1:])

        def message(text: str | None, place=None) -> str | None:
            for garbled, wide in wide_texts if text else ():
                text = text.replace(garbled, wide)
            if place and _is_wide(quoted := span(place).text):
                text = text.replace(f"'{_narrowed(quoted, replacement).decode('latin-1')}'", f"'{quoted}'")
            return text

        for key, included_from in files:  # each after the file that includes it
            sources.append(SourceFile(str(filepaths[key]), texts[key], filepaths[key], span(included_from))
                           if sources else source)
        diagnostics = [
            Diagnostic(_SEVERITIES[severity], message(text, place), span(place), label or "", [message(n) for n in notes],
                       message(help_), [(span(related), related_label or "")] if related else [])
            for severity, text, place, label, notes, help_, related, related_label in reported]
        if not ok:
            return None, diagnostics

        areas = _areas(module) if module else []
        keys = [a.key for a in areas]
        lines = [ListingLine(sources[file], line, op_name, label, address, emitted, area)
                 for file, line, op_name, label, address, emitted, area in listing]
        if module:
            origin, origin_given, entry = 0, False, None
        return Assembly(origin, origin_given, b"".join(image), entry,
                        {name: Symbol(name, _value(_KINDS[kind], value, keys)) for name, kind, value in symbols},
                        lines, self.sink, module and Module(
                            module[0], {a.key: a for a in areas if a.key and (a.length or a.key != ".program")},
                            [_reference(ref, keys) for _, *ref in module[2]])), diagnostics


def _is_wide(text: str) -> bool:
    try:
        text.encode("latin-1")
    except UnicodeEncodeError:
        return True
    return False


def _narrowed(text: str, replacement: bytes) -> bytes:
    if not _is_wide(text):
        return text.encode("latin-1")
    return b"".join(c.encode("latin-1") if ord(c) < 256 else replacement for c in text)


def _first_wide_character(source: SourceFile, lines) -> Span | None:
    if _is_wide(source.text):
        for line in lines:
            for column, character in enumerate(source.line_text(line)):
                if ord(character) > 255:
                    return Span(source, line, column, column + 1)
    return None


def _value(kind: K, value, area_keys: list[str]) -> Value:
    if kind is K.ADDRESS:
        address, area = value
        return Value(kind, address, area=area_keys[area] if area >= 0 else None)
    if kind is K.FLOAT:
        return Value(kind, flt=struct.unpack("<d", value.to_bytes(8, "little"))[0])
    if kind is K.REG:
        return Value(kind, reg=value)
    if kind is K.BASED:
        offset, inner, register = value
        return Value(kind, offset, inner=inner, reg=register)
    if kind is K.EXTERNAL:
        return Value(kind, external=Import(*value))
    return Value(kind, value)


def _reference(ref, area_keys: list[str]) -> Reference:
    mode, offset, area, module, name = ref
    return Reference(Mode(mode), offset, area_keys[area] if area >= 0 else None, module, name)


def _areas(module) -> list[Area]:
    """The areas in the core's order. Number 0, which has no name, is a flat binary's, and unused here."""
    described = module[1]
    keys = [f".comm {name}" if common else name or "" for name, common, _, _ in described]
    return [Area(key, length, [(offset, _reference(ref, keys)) for offset, *ref in relocations])
            for key, (_, _, length, relocations) in zip(keys, described)]
