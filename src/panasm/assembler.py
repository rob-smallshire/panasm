"""The assembler: reads source, lays it out, and produces a flat binary image or an object module.

Layout is iterative, as the specification's 4.7 requires. Every displacement starts at the
shortest size, 1 byte. Each pass assembles the whole program with the symbol values of the
previous pass and grows any displacement that no longer fits. Displacements never shrink, so
the passes converge. A final pass, with the converged values, reports diagnostics and produces
the output.

An object module has several areas. Each has its own bytes and location counter, and addresses are offsets
in an area. What the linker must fill in is recorded as a reference: in the link table, or in data.
"""
from __future__ import annotations

import re
import struct
from dataclasses import dataclass, field
from pathlib import Path

from panasm import __version__, aof, isa
from panasm.diagnostics import (AssemblyError, Diagnostic, DiagnosticSink, Severity, SourceFile, Span,
                                TooManyErrors, error, suggest)
from panasm.encoder import PROGRAM_KEY, STATIC_KEY, Encoder, minimal_disp_size
from panasm.expr import K, Cursor, EvalContext, Import, Str, Value, encode_text, evaluate, number, parse_expression
from panasm.lexer import T, Token
from panasm.parser import (ExprOp, ExternalOp, Label, MemRelOp, RegOp, RelativeOp, Statement, check_symbol_name,
                           parse_line, parse_operand)

MAX_PASSES = 50
MAX_INCLUDE_DEPTH = 32

DATA_DIRECTIVES = {
    ".BYTE": (1, False), ".WORD": (2, False), ".DOUBLE": (4, False),
    ".SBYTE": (1, True), ".SWORD": (2, True), ".SDOUBLE": (4, True),
}
FLOAT_DIRECTIVES = {".FLOAT": 4, ".LONG": 8}
BLOCK_DIRECTIVES = {".BLKB": 1, ".BLKW": 2, ".BLKD": 4, ".BLKQ": 8, ".BLKF": 4, ".BLKL": 8}
IGNORED_DIRECTIVES = {".TITLE", ".SUBTITLE", ".EJECT", ".LIST", ".NOLIST", ".WIDTH", ".STAB", ".STABS",
                      ".SOURCE", ".ROUTINE", ".ROUTINES", ".BEGINBLK", ".ENDBLK", ".BEGINTYP", ".ENDTYP",
                      ".BEGINVAR", ".ENDVAR"}
UNSUPPORTED_DIRECTIVES = {
    ".LOC": "frame and stack location scopes",
    ".PROC": "procedure directives", ".RETURNS": "procedure directives", ".VAR": "procedure directives",
    ".BEGIN": "procedure directives", ".ENDPROC": "procedure directives",
    ".FIELD": "bit fields",
}
OBJECT_DIRECTIVES = {".MODULE", ".STATIC", ".AREA", ".IMPORT", ".IMPORTP", ".EXPORT", ".EXPORTP", ".COMM",
                     ".DESCRIPTOR", ".HANDLER"}
AREA_ATTRIBUTES = {"READONLY": aof.READONLY, "NOINIT": aof.NOINIT}
MAX_AREA_ALIGNMENT = 1024  # AOF84 7
OUTPUT_FORMATS = ("binary", "aof")
OTHER_DIRECTIVES = {".ALIGN", ".ORG", ".EQU", ".ENTRY", ".INCLUDE", ".DSECT", ".ENDSEG", ".PROGRAM"}


@dataclass
class Symbol:
    name: str
    value: Value
    span: Span | None
    kind: str  # label, equ, define, import or common


@dataclass
class ListingLine:
    statement: Statement
    address: int | None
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
    module: aof.Module | None = None

    @property
    def end(self) -> int:
        return self.origin + len(self.image)


def _same_values(a: dict[str, Value], b: dict[str, Value]) -> bool:
    """Whether two passes gave every symbol the same value. A NaN is not equal even to itself, but looks the same."""
    return a.keys() == b.keys() and all(v == b[k] or repr(v) == repr(b[k]) for k, v in a.items())


class Assembler(EvalContext):
    def __init__(self, cpu: str = isa.DEFAULT_PROCESSOR_SET, *, load_address: int | None = None,
                 include_dirpaths: list[Path] | None = None, defines: dict[str, int] | None = None,
                 errata: bool = True, sink: DiagnosticSink | None = None, output_format: str = "binary",
                 timestamp: str = ""):
        if cpu not in isa.PROCESSOR_SETS:
            raise ValueError(f"unknown processor set {cpu!r}")
        if output_format not in OUTPUT_FORMATS:
            raise ValueError(f"unknown output format {output_format!r}")
        self.object_format = output_format == "aof"
        self.timestamp = timestamp  # recorded in an object module
        self.pset = isa.PROCESSOR_SETS[cpu]
        self.load_address = load_address
        self.include_dirpaths = list(include_dirpaths or [])
        self.defines = dict(defines or {})
        self.errata = errata
        self.sink = sink or DiagnosticSink()
        self.statements: list[Statement] = []
        self.memo: dict[tuple[int, int], int] = {}
        self.prev_symbols: dict[str, Symbol] = {}
        self._muted = DiagnosticSink(muted=True)
        self.broken_labels: set[str] = set()

    # --- entry points -------------------------------------------------------------------

    def assemble_file(self, filepath: Path) -> Assembly | None:
        filepath = Path(filepath)
        try:
            text = filepath.read_text(encoding="latin-1")
        except OSError as exc:
            self.sink.error(f"cannot read {filepath}: {exc.strerror}")
            return None
        return self.assemble_source(SourceFile(str(filepath), text, filepath))

    def assemble_text(self, text: str, name: str = "<input>") -> Assembly | None:
        return self.assemble_source(SourceFile(name, text))

    def assemble_source(self, source: SourceFile) -> Assembly | None:
        self.default_module_name = source.filepath.stem if source.filepath else ""
        try:
            self._load(source, depth=0)
            for i, stmt in enumerate(self.statements):
                stmt.index = i
            for _ in range(MAX_PASSES):
                symbols = self._run_pass(final=False)
                converged = not self._grew and _same_values(symbols, {k: s.value for k, s in self.prev_symbols.items()})
                self.prev_symbols = self._symbols
                if converged:
                    break
            else:
                self.sink.error(f"layout did not settle after {MAX_PASSES} passes",
                                notes=["a .org, .align or .blk directive may depend on a later symbol"])
                return None
            self._run_pass(final=True)
        except TooManyErrors:
            self.sink.report(Diagnostic(Severity.NOTE, "too many errors; stopping"))
            return None
        if self.sink.error_count:
            return None
        if self.object_format:
            module = self._object_module()
            if problem := module.name and aof.name_problem(module.name):
                self.sink.error(f"'{module.name}' cannot be the module's name: {problem}",
                                help="name it with .module")
                return None
            return Assembly(0, False, module.encode(), None, self._symbols, self.listing, self.sink, module)
        return Assembly(self.origin, self.origin_given, bytes(self.image), self.entry, self._symbols,
                        self.listing, self.sink)

    # --- reading source -----------------------------------------------------------------

    def _load(self, source: SourceFile, depth: int) -> None:
        for line in range(1, len(source.lines) + 1):
            try:
                stmt = parse_line(source, line)
            except AssemblyError as exc:
                self.sink.report(exc.diagnostic)
                # Remember a label at the start of the bad line, so that uses of it are not
                # reported again as undefined.
                m = re.match(r"\s*([A-Za-z_.%][A-Za-z0-9_.%]*)\s*:", source.line_text(line))
                if m:
                    self.broken_labels.add(m.group(1))
                continue
            if stmt is None:
                continue
            if stmt.op_name == ".INCLUDE":
                if stmt.labels:
                    self.sink.error("a label cannot be attached to .include", stmt.labels[0].span)
                self._include(stmt, depth)
                continue
            self.statements.append(stmt)

    def _include(self, stmt: Statement, depth: int) -> None:
        span = stmt.op.span
        if len(stmt.operands) != 1 or len(stmt.operands[0]) != 2 or stmt.operands[0][0].kind is not T.STRING:
            self.sink.error(".include takes one file name in quotes", stmt.operands_span or span,
                            help='write .include "pandora.inc"')
            return
        name_tok = stmt.operands[0][0]
        if depth >= MAX_INCLUDE_DEPTH:
            self.sink.error(f"includes are nested more than {MAX_INCLUDE_DEPTH} deep", name_tok.span,
                            notes=["a file may be including itself"])
            return
        here = stmt.source.filepath.parent if stmt.source.filepath else Path.cwd()
        candidates = [here / name_tok.value] + [d / name_tok.value for d in self.include_dirpaths]
        for candidate in candidates:
            if candidate.is_file():
                text = candidate.read_text(encoding="latin-1")
                self._load(SourceFile(str(candidate), text, candidate, include_span=name_tok.span), depth + 1)
                return
        self.sink.error(f"cannot find the include file '{name_tok.value}'", name_tok.span,
                        notes=["searched: " + ", ".join(str(c.parent) for c in candidates)],
                        help="add a directory to search with -I")

    # --- passes -------------------------------------------------------------------------

    def _run_pass(self, final: bool) -> dict[str, Value]:
        self.final = final
        self.reporter = self.sink if final else self._muted
        self._symbols: dict[str, Symbol] = {}
        self._grew = False
        self.encoder = Encoder(self)
        self.image = bytearray()
        self.listing: list[ListingLine] = []
        self.origin = self.load_address if self.load_address is not None else 0
        self.origin_given = self.load_address is not None
        self.location = self.origin
        self.entry: int | None = None
        self.dsect: int | None = None  # the location counter inside a .dsect, or None
        if self.object_format:
            self._start_module()
        for name, value in self.defines.items():
            self._symbols[name] = Symbol(name, number(value), None, "define")
        for stmt in self.statements:
            self.stmt = stmt
            self.slot = 0
            start = self.location
            image, area_key, before = self.image, self.area_key, len(self.image)
            try:
                self._statement(stmt)
            except AssemblyError as exc:
                self.reporter.report(exc.diagnostic)
            if final:
                self.listing.append(ListingLine(stmt, start if self.dsect is None else None,
                                                bytes(image[before:]), area_key))
        if final and self.dsect is not None:
            self.sink.error("a .dsect is not closed by .endseg", None)
        if final and self.object_format:
            self._resolve_exports()
        return {k: s.value for k, s in self._symbols.items()}

    def warn(self, message: str, span: Span | None, label: str = "", **kwargs) -> None:
        self.reporter.report(Diagnostic(Severity.WARNING, message, span, label, **kwargs))

    def report(self, exc: AssemblyError) -> None:
        self.reporter.report(exc.diagnostic)

    # --- symbols ------------------------------------------------------------------------

    def is_defined(self, name: str) -> bool:
        """Whether the program is known so far to define a symbol."""
        return name in self._symbols or name in self.prev_symbols

    def lookup(self, name: str, span: Span) -> Value:
        sym = self._symbols.get(name) or self.prev_symbols.get(name)
        if sym is not None:
            if self.final and not sym.value.known:
                raise error(f"'{name}' cannot be resolved", span,
                            notes=["its definition depends on itself, or on a symbol that is never defined"],
                            related=[(sym.span, "defined here")] if sym.span else [])
            return sym.value
        if self.final and name in self.broken_labels:
            raise AssemblyError(Diagnostic(Severity.NOTE, f"'{name}' is on a line with an error", span))
        if self.final:
            known = list(dict.fromkeys(list(self._symbols) + list(self.prev_symbols)))
            hint = suggest(name, known, case_insensitive=False) or suggest(name, known)
            notes = []
            upper = {k.upper(): k for k in known}
            if name.upper() in upper and upper[name.upper()] != name:
                hint = f"symbols are case-sensitive: did you mean '{upper[name.upper()]}'?"
            if name.upper() in isa.LONG_FLOAT_REGISTERS:
                if self.pset.long_float_odd_registers:
                    hint = f"{name.upper()} is a register only in a 64-bit operand; write F{name[1]} for 32 bits"
                else:
                    hint = (f"write F{name[1]}; L0 to L7 are the registers of an NS32381, which --cpu 32016+32381 "
                            "selects")
            raise error(f"undefined symbol '{name}'", span, help=hint, notes=notes)
        return Value(K.ADDRESS, self.location, known=False)

    def define(self, name: str, value: Value, span: Span, kind: str) -> None:
        old = self._symbols.get(name)
        if old is not None and "import" in (kind, old.kind) and kind != old.kind and old.span is not None:
            self.reporter.report(Diagnostic(
                Severity.ERROR, f"'{name}' is both imported and defined in this file", span,
                related=[(old.span, "imported here" if old.kind == "import" else "defined here")],
                help="remove the import; use .export or .exportp if other modules need the symbol"))
            return
        if old is not None:
            diag = Diagnostic(Severity.ERROR, f"'{name}' is already defined", span, "defined again here")
            if old.span is not None:
                diag.related.append((old.span, "first defined here"))
            else:
                diag.notes.append("it is defined on the command line with -D")
            self.reporter.report(diag)
            return
        self._symbols[name] = Symbol(name, value, span, kind)

    # --- layout -------------------------------------------------------------------------

    def disp_size(self, value: int, span: Span, forced: int | None, known: bool) -> int:
        """The size of the next displacement of the current statement (specification 4.7)."""
        key = (self.stmt.index, self.slot)
        self.slot += 1
        if forced:
            return forced
        needed = minimal_disp_size(value) if known else 1
        size = max(self.memo.get(key, 1), needed)
        if size > self.memo.get(key, 1):
            self.memo[key] = size
            self._grew = True
        return size

    def emit(self, data: bytes, span: Span) -> None:
        if self.dsect is not None:
            raise error("a .dsect can only reserve space, not contain data or instructions", span,
                        help="use .blkb, .blkw, .blkd and so on in a .dsect, and close it with .endseg")
        if any(data):
            self._check_initialised(span)
        self.image += data
        self.location += len(data)

    # --- statements ---------------------------------------------------------------------

    def _statement(self, stmt: Statement) -> None:
        name = stmt.op_name
        if name == ".EQU":
            self._equ(stmt)
            return
        for label in stmt.labels:
            if self.dsect is not None:
                self.define(label.name, number(self.dsect), label.span, "label")
            else:
                self.define(label.name, Value(K.ADDRESS, self.location, area=self.area_key), label.span, "label")
            if label.exported and self.object_format:
                self.reporter.report(Diagnostic(
                    Severity.ERROR, f"'{label.name}::' does not say whether it exports a procedure or data",
                    label.span, help=f"write '{label.name}:', and .exportp {label.name} for a procedure or "
                                     f".export {label.name} for data"))
        if stmt.op is None:
            return
        if name.startswith("."):
            self._directive(stmt, name)
            return
        if self.dsect is not None:
            raise error("instructions cannot appear in a .dsect", stmt.op.span,
                        help="close the .dsect with .endseg first")
        if self.object_format and self.area_key != PROGRAM_KEY:
            raise error(f"instructions can only appear in .program, not in {self.area_key}", stmt.op.span,
                        help="write .program first")
        self.emit(self.encoder.encode(stmt), stmt.op.span)

    def directive_names(self):
        names = set(DATA_DIRECTIVES) | set(FLOAT_DIRECTIVES) | set(BLOCK_DIRECTIVES) | OTHER_DIRECTIVES | OBJECT_DIRECTIVES
        return {n.lower() for n in names}

    def _directive(self, stmt: Statement, name: str) -> None:
        if name in DATA_DIRECTIVES:
            self._data(stmt, *DATA_DIRECTIVES[name])
        elif name in FLOAT_DIRECTIVES:
            self._floats(stmt, FLOAT_DIRECTIVES[name])
        elif name in BLOCK_DIRECTIVES:
            self._block(stmt, BLOCK_DIRECTIVES[name])
        elif name == ".ALIGN":
            self._align(stmt)
        elif name == ".ORG":
            self._org(stmt)
        elif name == ".ENTRY":
            self._entry(stmt)
        elif name == ".DSECT":
            self._dsect(stmt)
        elif name == ".ENDSEG":
            self._no_operands(stmt)
            if self.dsect is not None:
                self.dsect = None
            elif self.object_format and self.area_stack:
                self._select(self.area_stack.pop())
            else:
                raise error(".endseg without a .dsect", stmt.op.span)
        elif name == ".PROGRAM":
            self._no_operands(stmt)
            if self.object_format:
                self._enter_area(stmt, PROGRAM_KEY)
            # In a flat binary all code is program-relative already.
        elif name in OBJECT_DIRECTIVES:
            if not self.object_format:
                raise error(f"{stmt.op.text} is only for object modules", stmt.op.span,
                            notes=["panasm is producing a flat binary, which has one area and is not linked"],
                            help="--format aof produces an Acorn object module")
            self._object_directive(stmt, name)
        elif name in IGNORED_DIRECTIVES:
            pass
        elif name in UNSUPPORTED_DIRECTIVES:
            raise error(f"{stmt.op.text} is not supported yet", stmt.op.span,
                        notes=[f"panasm does not yet implement {UNSUPPORTED_DIRECTIVES[name]}"])
        else:
            raise error(f"unknown directive '{stmt.op.text}'", stmt.op.span,
                        help=suggest(stmt.op.text, self.directive_names()))

    def _no_operands(self, stmt: Statement) -> None:
        if stmt.operands:
            raise error(f"{stmt.op.text} takes no operands", stmt.operands_span)

    def _expr(self, tokens: list[Token], start: int = 0) -> tuple:
        """Parse an expression from a token group: (node, cursor)."""
        cur = Cursor(tokens, start)
        node = parse_expression(cur)
        return node, cur

    def _single_expr(self, tokens: list[Token], what: str) -> Value:
        node, cur = self._expr(tokens)
        if not cur.at_end():
            raise error(f"unexpected {cur.tok.describe()} after {what}", cur.tok.span)
        return evaluate(node, self)

    def _count(self, stmt: Statement, lo: int, hi: int) -> None:
        n = len(stmt.operands)
        if not lo <= n <= hi:
            want = f"{lo}" if lo == hi else f"{lo} to {hi}"
            raise error(f"{stmt.op.text} takes {want} operand{'s' if hi != 1 else ''}, not {n}",
                        stmt.operands_span or stmt.op.span)

    def _repeat(self, group: list[Token]) -> tuple[int, int]:
        """A [count] prefix on a data value: (count, index of the value's first token)."""
        if not group[0].is_punct("["):
            return 1, 0
        cur = Cursor(group, 1)
        node = parse_expression(cur)
        cur.expect_punct("]", "after the repeat count")
        v = evaluate(node, self)
        if v.known and v.kind is not K.NUMBER:
            raise error(f"a repeat count must be a number, but this is {v.describe()}", node.span)
        if v.known and v.num < 0:
            raise error(f"a repeat count cannot be negative ({v.num})", node.span)
        return (v.num if v.known else 0), cur.pos

    def _data(self, stmt: Statement, size: int, signed: bool) -> None:
        self._count(stmt, 1, 10**9)
        out = bytearray()
        for group in stmt.operands:
            count, start = self._repeat(group)
            first = group[start]
            if size == 1 and first.kind is T.STRING and group[start + 1].kind is T.END:
                if not first.value:
                    raise error("empty string", first.span)
                out += encode_text(first.value, first.span) * count
                continue
            node, cur = self._expr(group, start)
            if not cur.at_end():
                raise error(f"unexpected {cur.tok.describe()} in a data value", cur.tok.span,
                            help="separate values with commas")
            v = evaluate(node, self)
            n = 0
            if self.object_format and v.known and v.kind in (K.ADDRESS, K.EXTERNAL):
                self._relocate(self._data_reference(v, stmt, size, signed, node.span), len(out), count, node.span)
            elif v.known:
                if v.kind not in (K.NUMBER, K.ADDRESS):
                    hint = "use .float or .long for floating-point data" if v.kind is K.FLOAT else None
                    raise error(f"{stmt.op.text} needs a number or address, but this is {v.describe()}",
                                node.span, help=hint)
                n = v.num
                lo = -(1 << (8 * size - 1))
                hi = (1 << (8 * size - 1)) - 1 if signed else (1 << (8 * size)) - 1
                if not lo <= n <= hi:
                    raise error(f"{n} does not fit in {size} byte{'s' if size > 1 else ''}", node.span,
                                help=f"{stmt.op.text} holds {lo} to {hi}")
            out += (n & ((1 << (8 * size)) - 1)).to_bytes(size, "little") * count
        self.emit(bytes(out), stmt.op.span)

    def _floats(self, stmt: Statement, size: int) -> None:
        self._count(stmt, 1, 10**9)
        out = bytearray()
        for group in stmt.operands:
            count, start = self._repeat(group)
            node, cur = self._expr(group, start)
            if not cur.at_end():
                raise error(f"unexpected {cur.tok.describe()} in a data value", cur.tok.span)
            v = evaluate(node, self)
            if v.kind is K.FLOAT and v.bits is not None:
                if v.bits[0] != size:
                    raise error(f"this bit pattern is {v.bits[0] * 8} bits, but {stmt.op.text} stores {size * 8}",
                                node.span)
                data = v.bits[1].to_bytes(size, "little")
            elif v.kind in (K.FLOAT, K.NUMBER):
                x = v.flt if v.kind is K.FLOAT else float(v.num)
                try:
                    data = struct.pack("<f" if size == 4 else "<d", x)
                except OverflowError:
                    raise error("this value is too large for a 32-bit float", node.span) from None
            else:
                raise error(f"{stmt.op.text} needs a floating-point value, but this is {v.describe()}", node.span)
            out += data * count
        self.emit(bytes(out), stmt.op.span)

    def _block(self, stmt: Statement, unit: int) -> None:
        self._count(stmt, 0, 1)
        n = 1
        if stmt.operands:
            v = self._single_expr(stmt.operands[0], "the count")
            if v.known and v.kind is not K.NUMBER:
                raise error(f"{stmt.op.text}'s count must be a number, but this is {v.describe()}",
                            stmt.operands_span)
            n = v.num if v.known else 0
            if n < 0:
                raise error(f"{stmt.op.text}'s count cannot be negative ({n})", stmt.operands_span)
        if self.dsect is not None:
            self.dsect += n * unit
        else:
            self.emit(bytes(n * unit), stmt.op.span)

    def _align(self, stmt: Statement) -> None:
        self._count(stmt, 1, 2)
        n = self._single_expr(stmt.operands[0], "the alignment")
        k = self._single_expr(stmt.operands[1], "the offset") if len(stmt.operands) > 1 else number(0)
        for v, what in ((n, "alignment"), (k, "offset")):
            if v.kind is not K.NUMBER:
                raise error(f"the {what} must be a number", stmt.operands_span)
        if n.num <= 0:
            raise error(f"the alignment must be positive, not {n.num}", stmt.operands_span)
        if self.object_format and self.dsect is None:
            if n.num & (n.num - 1) or n.num > MAX_AREA_ALIGNMENT:
                raise error(f"an object module can only align to a power of 2 up to {MAX_AREA_ALIGNMENT}, not {n.num}",
                            stmt.operands_span)
            self.area.align = max(self.area.align, n.num)
        if self.dsect is not None:
            self.dsect += (k.num - self.dsect) % n.num
        else:
            self.emit(bytes((k.num - self.location) % n.num), stmt.op.span)

    def _org(self, stmt: Statement) -> None:
        if self.object_format:
            raise error(".org cannot be used in an object module", stmt.op.span,
                        notes=["the linker decides where each area goes"], help="remove it; use .blkb to leave a gap")
        self._count(stmt, 1, 1)
        v = self._single_expr(stmt.operands[0], "the address")
        if not v.known:
            raise error(".org's address must not depend on a later symbol", stmt.operands_span)
        if v.kind not in (K.NUMBER, K.ADDRESS):
            raise error(f".org needs an address, but this is {v.describe()}", stmt.operands_span)
        address = v.num
        if address < 0 or address >= 1 << 32:
            raise error(f"the address {address} is outside the 32-bit address space", stmt.operands_span)
        if not self.image and self.load_address is None and not self.origin_given:
            # The first .org, before anything is emitted, sets the load address.
            if self._symbols and any(s.kind == "label" for s in self._symbols.values()):
                for s in self._symbols.values():
                    if s.kind == "label" and s.value.kind is K.ADDRESS and s.value.num == self.location:
                        s.value = Value(K.ADDRESS, address)
            self.origin = self.location = address
            self.origin_given = True
            return
        if address < self.location:
            raise error(f".org cannot move backwards, from H'{self.location:X} to H'{address:X}",
                        stmt.operands_span, notes=[f"the load address is H'{self.origin:X}"])
        self.emit(bytes(address - self.location), stmt.op.span)

    def _entry(self, stmt: Statement) -> None:
        self._count(stmt, 1, 1)
        v = self._single_expr(stmt.operands[0], "the entry point")
        if v.known and v.kind not in (K.ADDRESS, K.NUMBER):
            raise error(f".entry needs a label or address, but this is {v.describe()}", stmt.operands_span)
        if self.object_format and v.known and (v.kind is not K.ADDRESS or v.area != PROGRAM_KEY):
            raise error(f"the entry point must be a label in .program, but this is {v.describe()}", stmt.operands_span)
        if self.entry is not None and self.final:
            raise error("the entry point is already set by an earlier .entry", stmt.op.span)
        self.entry = v.num

    def _dsect(self, stmt: Statement) -> None:
        self._count(stmt, 0, 1)
        if self.dsect is not None:
            raise error(".dsect cannot be nested", stmt.op.span)
        start = 0
        if stmt.operands:
            v = self._single_expr(stmt.operands[0], "the starting offset")
            if v.kind is not K.NUMBER:
                raise error(".dsect's starting offset must be a number", stmt.operands_span)
            start = v.num
        self.dsect = start

    def _equ(self, stmt: Statement) -> None:
        if len(stmt.labels) != 1:
            raise error(".equ needs exactly one name, written before it: name: .equ value",
                        stmt.op.span if not stmt.labels else stmt.labels[1].span)
        label = stmt.labels[0]
        self._count(stmt, 1, 1)
        syntax = parse_operand(stmt.operands[0])
        span = syntax.span
        if isinstance(syntax, ExprOp):
            value = evaluate(syntax.expr, self)
        elif isinstance(syntax, RegOp):
            value = Value(K.REG, reg=syntax.name)
        elif isinstance(syntax, RelativeOp) and syntax.base != "PC":
            disp = evaluate(syntax.disp, self) if syntax.disp else number(0)
            if disp.known and disp.kind is not K.NUMBER:
                raise error("the displacement must be a number", syntax.disp.span)
            value = Value(K.BASED, disp.num, reg=syntax.base, size=disp.size, known=disp.known)
        elif isinstance(syntax, MemRelOp):
            d1 = evaluate(syntax.disp1, self)
            d2 = evaluate(syntax.disp2, self) if syntax.disp2 else number(0)
            if (d1.known and d1.kind is not K.NUMBER) or (d2.known and d2.kind is not K.NUMBER):
                raise error("the displacements must be numbers", span)
            value = Value(K.BASED, d2.num, reg=syntax.base, inner=d1.num, size=d2.size,
                          known=d1.known and d2.known)
        elif self.object_format and isinstance(syntax, ExternalOp):
            self.encoder._reject_explicit_link(syntax)
        else:
            raise error(".equ can bind a number, an address, a register, or a register-relative or "
                        "memory-relative mode", span)
        self.define(label.name, value, label.span, "equ")

    # --- object modules -----------------------------------------------------------------

    def _start_module(self) -> None:
        self.areas: dict[str, aof.Area] = {}
        self.area_stack: list[str] = []
        self.links: dict[aof.Reference, int] = {}  # the link table: each entry's index
        self.exports: dict[str, tuple[Label, Import]] = {}  # by local name
        self.module_name: str | None = None
        self.handler: int | None = None
        self._area(PROGRAM_KEY, aof.READONLY | aof.PIC | aof.SHARED | aof.CODE)
        self._area(STATIC_KEY)
        self._select(PROGRAM_KEY)

    def _area(self, key: str, flags: int = 0, name: str = "") -> aof.Area:
        return self.areas.setdefault(key, aof.Area(key, flags, name))

    def _select(self, key: str) -> None:
        self.area_key = key
        self.area = self.areas[key]
        self.image = self.area.data
        self.location = len(self.image)

    def _enter_area(self, stmt: Statement, key: str) -> None:
        if self.dsect is not None:
            raise error(f"{stmt.op.text} cannot appear in a .dsect", stmt.op.span,
                        help="close the .dsect with .endseg first")
        self.area_stack.append(self.area_key)
        self._select(key)

    def link_index(self, ref: aof.Reference) -> int:
        """The index of the link table entry for a reference. Everything that uses it shares one entry."""
        return self.links.setdefault(ref, len(self.links))

    def procedure_reference(self, v: Value, span: Span) -> aof.Reference | None:
        """How the linker is to make a procedure's descriptor, or None if the value is not a procedure."""
        if v.kind is K.EXTERNAL and v.external.procedure:
            return aof.Reference(aof.Mode.PROCEDURE, module=v.external.module, name=v.external.name)
        if v.kind is K.ADDRESS and v.area == PROGRAM_KEY:
            return aof.Reference(aof.Mode.LOCAL_PROCEDURE, v.num)
        if v.kind is K.EXTERNAL:
            raise error(f"{v.describe()} was imported as data, not as a procedure", span,
                        help="import it with .importp")
        return None

    def _object_directive(self, stmt: Statement, name: str) -> None:
        if name == ".STATIC":
            self._no_operands(stmt)
            self._enter_area(stmt, STATIC_KEY)
        elif name == ".AREA":
            self._named_area(stmt)
        elif name == ".MODULE":
            self._module(stmt)
        elif name in (".IMPORT", ".IMPORTP"):
            for group in stmt.operands or [None]:
                label, external = self._alias(stmt, group, procedure=name == ".IMPORTP")
                self._import(label, external)
        elif name in (".EXPORT", ".EXPORTP"):
            for group in stmt.operands or [None]:
                label, external = self._alias(stmt, group, procedure=name == ".EXPORTP")
                self._export(label, external)
        elif name == ".COMM":
            self._common(stmt)
        elif name == ".DESCRIPTOR":
            self._descriptors(stmt)
        elif name == ".HANDLER":
            self._count(stmt, 1, 1)
            v = self._single_expr(stmt.operands[0], "the handler")
            if v.known and (v.kind is not K.ADDRESS or v.area != PROGRAM_KEY):
                raise error(f"the handler must be a label in .program, but this is {v.describe()}",
                            stmt.operands_span)
            if self.handler is not None:
                raise error("the handler is already set by an earlier .handler", stmt.op.span)
            self.handler = v.num

    def _named_area(self, stmt: Statement) -> None:
        self._count(stmt, 1, 1 + len(AREA_ATTRIBUTES))
        words = []
        for group in stmt.operands:
            if len(group) != 2 or group[0].kind is not T.IDENT:
                raise error(f"expected a name, found {group[0].describe()}", group[0].span,
                            help=".area takes a name, then READONLY or NOINIT")
            words.append(group[0])
        name, *attributes = words
        check_symbol_name(name)
        if name.text.startswith("."):
            raise error("an area's name cannot start with '.'", name.span,
                        help="the predefined areas are selected with .program and .static")
        flags = 0
        for word in attributes:
            if word.text.upper() not in AREA_ATTRIBUTES:
                raise error(f"unknown area attribute '{word.text}'", word.span,
                            help=suggest(word.text, AREA_ATTRIBUTES) or "the attributes are READONLY and NOINIT")
            flags |= AREA_ATTRIBUTES[word.text.upper()]
        old = self.areas.get(name.text)
        if old is not None and attributes and old.flags != flags:
            raise error(f"the area '{name.text}' was declared with different attributes", stmt.operands_span,
                        help="give the attributes the first time only")
        self._area(name.text, flags)
        self._enter_area(stmt, name.text)

    def _module(self, stmt: Statement) -> None:
        self._count(stmt, 1, 1)
        tok = stmt.operands[0][0]
        if len(stmt.operands[0]) != 2 or tok.kind not in (T.IDENT, T.STRING):
            raise error(".module takes one name", stmt.operands_span, help="write .module name, or .module 'name'")
        name = tok.value if tok.kind is T.STRING else tok.text
        self._check_external_name(name, tok.span)
        if self.module_name is not None:
            raise error("the module is already named by an earlier .module", stmt.op.span)
        self.module_name = name

    @staticmethod
    def _check_external_name(name: str, span: Span) -> None:
        problem = aof.name_problem(name)
        if problem:
            raise error(f"'{name}' cannot be a name in an object module: {problem}", span)

    def _alias(self, stmt: Statement, group: list[Token] | None, procedure: bool) -> tuple[Label, Import]:
        """symbol, symbol = 'external', or symbol = 'module':'external'."""
        if group is None:
            raise error(f"{stmt.op.text} takes at least one symbol", stmt.op.span)
        cur = Cursor(group)
        tok = cur.advance()
        if tok.kind is not T.IDENT:
            raise error(f"expected a symbol, found {tok.describe()}", tok.span)
        if tok.text.upper() in isa.RESERVED_WORDS:
            raise error(f"'{tok.text}' is a reserved word and cannot be used as a symbol", tok.span,
                        help=f"give it another name here: {stmt.op.text} _{tok.text} = '{tok.text}'")
        module, name, span = "", tok.text, tok.span
        if cur.accept_punct("="):
            strings = [cur.advance()]
            if stmt.op_name in (".IMPORT", ".IMPORTP") and cur.accept_punct(":"):
                strings.append(cur.advance())
            for s in strings:
                if s.kind is not T.STRING:
                    raise error(f"expected a name in quotes, found {s.describe()}", s.span,
                                help=f"write {stmt.op.text} {tok.text} = 'name'")
                self._check_external_name(s.value, s.span)
            name, span = strings[-1].value, strings[-1].span
            module = strings[0].value if len(strings) == 2 else ""
        if not cur.at_end():
            raise error(f"unexpected {cur.tok.describe()} after the symbol", cur.tok.span,
                        help="separate symbols with commas")
        self._check_external_name(name, span)
        return Label(tok.text, tok.span), Import(module, name, procedure)

    def _import(self, label: Label, external: Import) -> None:
        value = Value(K.EXTERNAL, external=external)
        old = self._symbols.get(label.name)
        if old is not None and old.kind == "import":
            if old.value != value:
                raise error(f"'{label.name}' is already imported differently", label.span,
                            related=[(old.span, "first imported here")])
            return
        self.define(label.name, value, label.span, "import")

    def _export(self, label: Label, external: Import) -> None:
        old = self.exports.setdefault(label.name, (label, external))
        if old[1] != external:
            raise error(f"'{label.name}' is already exported differently", label.span,
                        related=[(old[0].span, "first exported here")])

    def _common(self, stmt: Statement) -> None:
        if len(stmt.operands) % 2 or not stmt.operands:
            raise error(".comm takes pairs of a name and a size", stmt.operands_span or stmt.op.span,
                        help="write .comm name, size")
        for name_group, size_group in zip(stmt.operands[::2], stmt.operands[1::2]):
            label, external = self._alias(stmt, name_group, procedure=False)
            size = self._single_expr(size_group, "the size")
            if size.known and (size.kind is not K.NUMBER or size.num <= 0):
                raise error("a common area's size must be a positive number", size_group[0].span)
            key = f".comm {external.name}"
            if any(k.lower() == key.lower() for k in self.areas):
                raise error(f"the common area '{external.name}' is already declared", label.span,
                            notes=["the names of areas are not case-sensitive"])
            self._area(key, aof.COMMON_FLAGS, external.name).size = size.num
            self.define(label.name, Value(K.ADDRESS, 0, area=key), label.span, "common")

    def _check_initialised(self, span: Span) -> None:
        if self.object_format and self.area.flags & aof.NOINIT:
            raise error(f"the NOINIT area {self.area_key} can only reserve space", span,
                        help="use .blkb, .blkw, .blkd and so on, or put the data in .static")

    def _check_relocatable(self, span: Span) -> None:
        if self.dsect is not None:
            return  # emit() reports it
        self._check_initialised(span)
        if self.area_key == PROGRAM_KEY:
            raise error(".program cannot hold an address or a descriptor for the linker to fill in", span,
                        notes=["the code area is position-independent, and may be shared between processes"],
                        help="put it in .static; within .program, a difference such as label - table is allowed")

    def _relocate(self, ref: aof.Reference, offset: int, count: int, span: Span) -> None:
        """Have the linker fill doublewords that the current statement is about to emit."""
        self._check_relocatable(span)
        self.area.relocations += [(self.location + offset + 4 * i, ref) for i in range(count)]

    def _data_reference(self, v: Value, stmt: Statement, size: int, signed: bool, span: Span) -> aof.Reference:
        if size != 4 or signed:
            raise error(f"{stmt.op.text} cannot hold {v.describe()}", span,
                        notes=["the linker can only fill in a whole double word"], help="use .double")
        if v.kind is K.ADDRESS:
            return aof.Reference(aof.Mode.AREA, v.num, area=v.area)
        if v.external.procedure:
            raise error(f".double cannot hold {v.describe()}", span,
                        help="use .descriptor for a pointer to a procedure")
        return aof.Reference(aof.Mode.SYMBOL, v.num, module=v.external.module, name=v.external.name)

    def _descriptors(self, stmt: Statement) -> None:
        self._count(stmt, 1, 10**9)
        for n, group in enumerate(stmt.operands):
            v = self._single_expr(group, "the procedure")
            span = group[0].span
            if not v.known:
                continue
            ref = self.procedure_reference(v, span)
            if ref is None:
                raise error(f".descriptor needs the name of a procedure, but this is {v.describe()}", span,
                            help="it must be a label in .program, or imported with .importp")
            self._relocate(ref, 4 * n, 1, span)
        self.emit(bytes(4 * len(stmt.operands)), stmt.op.span)

    def _resolve_exports(self) -> None:
        """Work out the exported symbols, once every symbol is defined."""
        self.exported: list[aof.Symbol] = []
        seen: dict[str, Label] = {}
        for label, external in self.exports.values():
            try:
                if external.name in seen:
                    raise error(f"'{external.name}' is already exported", label.span,
                                related=[(seen[external.name].span, "first exported here")])
                seen[external.name] = label
                self.exported.append(self._exported_symbol(label, external))
            except AssemblyError as exc:
                self.sink.report(exc.diagnostic)

    def _exported_symbol(self, label: Label, external: Import) -> aof.Symbol:
        v = self.lookup(label.name, label.span)
        if external.procedure:
            if v.kind is not K.ADDRESS or v.area != PROGRAM_KEY:
                raise error(f".exportp needs a label in .program, but '{label.name}' is {v.describe()}", label.span,
                            help=f"export data with .export {label.name}")
            return aof.Symbol(aof.SymbolType.CODE, external.name, v.num)
        if v.kind is K.ADDRESS:
            return aof.Symbol(aof.SymbolType.DATA, external.name, v.num, v.area)
        if v.kind is K.NUMBER:
            return aof.Symbol(aof.SymbolType.ABSOLUTE, external.name, v.num)
        raise error(f".export needs a label or a number, but '{label.name}' is {v.describe()}", label.span)

    def _object_module(self) -> aof.Module:
        areas = dict(self.areas)
        if not areas[PROGRAM_KEY].data:  # a module of data only has no code area
            del areas[PROGRAM_KEY]
        name = self.module_name if self.module_name is not None else self.default_module_name
        return aof.Module(name, areas, self.exported, list(self.links), STATIC_KEY, self.entry,
                          self.handler, self.timestamp, f"panasm {__version__}")
