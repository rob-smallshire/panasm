"""Instruction encoding.

An instruction is laid out as the specification's chapter 2 describes:

1. the Basic Instruction, 1 to 3 bytes, least significant byte first;
2. an index byte for each general operand that uses scaled indexing, operand A's first;
3. each general operand's displacements or immediate, operand A's first;
4. the instruction's implied displacements and immediates, in assembly order.

Everything after the Basic Instruction is stored most significant byte first.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field

from panasm import isa
from panasm.aof import Mode, Reference
from panasm.diagnostics import AssemblyError, Span, error, suggest
from panasm.expr import K, Sym, Value, evaluate
from panasm.lexer import T, Token
from panasm.parser import (AbsoluteOp, ExprOp, ExternalOp, IndexedOp, ListOp, MemRelOp, Operand,
                           RegOp, RelativeOp, SymBaseOp, TosOp, WordOp, parse_operand)

# The areas of an object module that the encoder treats specially.
PROGRAM_KEY = ".program"
STATIC_KEY = ".static"

# Addressing mode codes (specification 2.4).
MODE_REGREL = 0b01000
MODE_MEMREL = {"FP": 0b10000, "SP": 0b10001, "SB": 0b10010}
MODE_IMMEDIATE = 0b10100
MODE_ABSOLUTE = 0b10101
MODE_EXTERNAL = 0b10110
MODE_TOS = 0b10111
MODE_MEMSPACE = {"FP": 0b11000, "SP": 0b11001, "SB": 0b11010}
MODE_PROGRAM = 0b11011
MODE_SCALED = {"B": 0b11100, "W": 0b11101, "D": 0b11110, "Q": 0b11111}

DISP_RANGES = {1: (-64, 63), 2: (-8192, 8191), 4: (-(1 << 29) + (1 << 24), (1 << 29) - 1)}
BASELINE_DISP_LIMIT = (1 << 24) - 1
BLOCK_LIMIT = 16  # bytes in a MOVM or CMPM block (ISR 3-29)
SIMPLE_FLOAT_MOVES = {"MOVF", "MOVL"}  # the only instructions that accept a reserved operand (ISR 3-13)

OPTION_KINDS = {"short.options", "short.cinv", "opts.bb"}
OPTION_WORDS = {
    "short.options": {"B", "U", "W"},
    "short.cinv": {"A", "I", "D"},
    "opts.bb": {"DA", "IA", "S", "-S"},
}
STRING_FAMILIES = ("MOVS", "CMPS", "SKPS")
CG16_BB = {"BBAND", "BBOR", "BBXOR", "BBSTOD", "BBFOR", "BITWT"}
GX320_PIPELINED = {"CMULD", "CMACD", "MACTD"}


def minimal_disp_size(value: int) -> int:
    for size in (1, 2):
        lo, hi = DISP_RANGES[size]
        if lo <= value <= hi:
            return size
    return 4


def encode_disp(value: int, size: int) -> bytes:
    if size == 1:
        return bytes([value & 0x7F])
    if size == 2:
        return (0x8000 | (value & 0x3FFF)).to_bytes(2, "big")
    return (0xC0000000 | (value & 0x3FFFFFFF)).to_bytes(4, "big")


def reserved_float(data: bytes) -> bool:
    """Whether a big-endian 4- or 8-byte float is an infinity, a NaN or a denormalized number."""
    bits = int.from_bytes(data, "big")
    exp_bits, frac_bits = (8, 23) if len(data) == 4 else (11, 52)
    exponent = (bits >> frac_bits) & ((1 << exp_bits) - 1)
    fraction = bits & ((1 << frac_bits) - 1)
    return exponent == (1 << exp_bits) - 1 or (exponent == 0 and fraction != 0)


@dataclass
class Gen:
    """A resolved general operand."""
    mode: int
    span: Span
    index: int | None = None  # the index byte, for scaled indexing
    ext: bytes = b""
    register: int | None = None  # for Register mode, and for the base of scaled indexing
    index_register: int | None = None
    base_mode: int | None = None  # for scaled indexing
    immediate: int | None = None


@dataclass
class Encoded:
    """The result of encoding one instruction, with what the warning checks need."""
    instruction: isa.Instruction
    data: bytes
    gens: dict[str, Gen] = field(default_factory=dict)
    texts: list[str] = field(default_factory=list)


@dataclass(frozen=True)
class LinkOp(Operand):
    """A link table entry that panasm has allocated: EXT(index)+0."""
    index: int


class Encoder:
    """Encodes instructions for one assembler. `asm` provides symbol lookup, the location
    counter, displacement sizing, the processor set and diagnostics."""

    def __init__(self, asm):
        self.asm = asm
        self.previous: Encoded | None = None
        self.gx_pending = 0

    @property
    def pset(self) -> isa.ProcessorSet:
        return self.asm.pset

    # --- mnemonic lookup ----------------------------------------------------------------

    def resolve_mnemonic(self, tok: Token) -> tuple[list[isa.Instruction], list[str]]:
        """The candidate instructions for a mnemonic, and string options given as a suffix."""
        name = tok.text.upper()
        table = isa.instructions_for(self.pset.name)
        if name == "BUT":
            name = "BR"
        if name in table:
            return table[name], []
        # GENIX's suffix form of the string options: SKPSBU, CMPSDW, MOVSBBU.
        for fam in STRING_FAMILIES:
            if name.startswith(fam) and len(name) > len(fam) + 1:
                base, extra = name[:len(fam) + 1], name[len(fam) + 1:]
                if base in table and extra and set(extra) <= {"B", "U", "W"}:
                    return table[base], list(extra)
        if name in isa.all_mnemonics():
            sets = isa.sets_defining(name)
            raise error(f"{name} is not available for the processor set {self.pset.name}", tok.span,
                        help=f"it is defined for {', '.join(sets)}: select one with --cpu" if sets else None)
        hint = suggest(name, list(table) + ["BUT", "LXPD"] + list(self.asm.directive_names()))
        raise error(f"unknown mnemonic '{tok.text}'", tok.span, "not an instruction or directive", help=hint)

    # --- instructions -------------------------------------------------------------------

    def encode(self, stmt) -> bytes:
        op = stmt.op
        name = op.text.upper()
        groups = list(stmt.operands)
        if name == "LXPD":  # LXPD EXT(n), dest is ADDR EXT(n)+0 (ISR 5-90)
            candidates = isa.instructions_for(self.pset.name)["ADDR"]
            suffix_options = []
        else:
            candidates, suffix_options = self.resolve_mnemonic(op)
        first_error = None
        for ins in candidates:
            try:
                encoded = self._encode(ins, stmt, groups, suffix_options)
                break
            except AssemblyError as exc:  # try the next candidate (SETCFG has two rows)
                first_error = first_error or exc
        else:
            raise first_error
        self.check(encoded, stmt)
        self.previous = encoded
        return encoded.data

    def _encode(self, ins: isa.Instruction, stmt, groups, suffix_options) -> Encoded:
        operands = [parse_operand(g) for g in groups]
        if self.asm.object_format and stmt.op_name == "LXPD" and operands:
            operands[0] = LinkOp(operands[0].span, self.procedure_link(operands[0], "LXPD"))
        assigned = self._assign(ins, stmt, operands, suffix_options)
        word = ins.value
        gens: dict[str, Gen] = {}
        implied = b""

        def put(field_name: str, value: int):
            nonlocal word
            lsb, width = ins.fields[field_name]
            assert 0 <= value < (1 << width), (field_name, value)
            word |= value << lsb

        for operand, syntax in assigned:
            kind = operand.kind
            if kind == "gen":
                gen = self.gen(syntax, operand, ins)
                gens[operand.name] = gen
                put(operand.name, gen.mode)
            elif kind == "reg":
                put(operand.name, self.register(syntax, "R"))
            elif kind == "quick":
                hint = f"for a larger value use {ins.mnemonic.replace('Q', '', 1)}"
                if ins.mnemonic == "MOVQD":
                    hint += ", or ADDR @value, which is shorter for values from 8 to 8191"
                put(operand.name, self.number_in(syntax, -8, 7, "a quick operand", help=hint) & 0xF)
            elif kind == "short.procreg":
                put(operand.name, self.procreg(syntax))
            elif kind == "short.mmureg":
                put(operand.name, self.mmureg(syntax))
            elif kind == "short.cfglist":
                cfg, de = self.cfglist(syntax, ins, operand)
                put(operand.name, cfg)
                if f"{operand.name}.de" in ins.fields:
                    put(f"{operand.name}.de", de)
            elif kind == "short.options":
                put(operand.name, self.string_options(syntax))
            elif kind == "short.cinv":
                put(operand.name, self.cinv_options(syntax))
            elif kind == "opts.bb":
                da, ns = self.bb_options(syntax)
                put(f"{operand.name}.da", da)
                put(f"{operand.name}.ns", ns)
            elif kind == "bit":
                put(operand.name, self.number_in(syntax, 0, 1, "TBITS's operand"))
            elif kind == "disp":
                if ins.family.mnemonic in ("EXTi", "INSi"):
                    value = self.number_in(syntax, 1, 32, "a field length")
                else:
                    value = self.number_value(syntax, "a displacement")
                implied += self.disp(value, syntax.span, self.forced_size(syntax))
            elif kind == "disp.pc":
                target, known = self.branch_target(syntax, ins)
                implied += self.disp(target, syntax.span, self.forced_size(syntax), known)
            elif kind == "disp.cxp":
                implied += self.disp(self.cxp_index(syntax), syntax.span)
            elif kind == "disp.movm":
                size = isa.LENGTHS[ins.choice["i"]]
                count = self.number_in(syntax, 1, (1 << 29) // size, "a block length (in elements)")
                if count * size > BLOCK_LIMIT:
                    self._warn_block_length(ins, count, size, syntax.span)
                implied += self.disp((count - 1) * size, syntax.span, self.forced_size(syntax))
            elif kind in ("imm.reglist.save", "imm.reglist.restore"):
                implied += bytes([self.reglist(syntax, reverse=kind.endswith("restore"))])
            elif kind == "imm.offlen":
                offset_syntax, length_syntax = syntax
                offset = self.number_in(offset_syntax, 0, 7, "a bit offset")
                length = self.number_in(length_syntax, 1, 32, "a field length")
                implied += bytes([(offset << 5) | (length - 1)])
            else:
                raise AssertionError(kind)
        # Gen operands: A is the more significant field (specification 2.2).
        order = sorted(gens, key=lambda n: -ins.fields[n][0])
        data = word.to_bytes(ins.width // 8, "little")
        data += bytes(gens[n].index for n in order if gens[n].index is not None)
        data += b"".join(gens[n].ext for n in order)
        data += implied
        return Encoded(ins, data, gens)

    def _assign(self, ins: isa.Instruction, stmt, operands: list[Operand], suffix_options):
        """Pair the written operands with the table's operands. Option words (string, CINV
        and BB options) are variable in number; EXTS and INSS take offset and length."""
        result = []
        pos = 0
        for operand in ins.family.operands:
            if operand.kind in OPTION_KINDS:
                taken = []
                while pos < len(operands) and self._option_word(operands[pos], operand.kind):
                    taken.append(operands[pos])
                    pos += 1
                if suffix_options:
                    taken = [("suffix", w) for w in suffix_options] + taken
                result.append((operand, taken))
                continue
            need = 2 if operand.kind == "imm.offlen" else 1
            if pos + need > len(operands):
                self._count_error(ins, stmt, operands, pos)
            if need == 2:
                result.append((operand, (operands[pos], operands[pos + 1])))
            else:
                result.append((operand, operands[pos]))
            pos += need
        if suffix_options and not any(o.kind == "short.options" for o in ins.family.operands):
            raise error(f"{ins.mnemonic} takes no options", stmt.op.span)
        if pos < len(operands):
            extra = operands[pos]
            if any(o.kind in OPTION_KINDS for o in ins.family.operands) and isinstance(extra, ExprOp) \
                    and (extra.word or extra.negated_word):
                kind = next(o.kind for o in ins.family.operands if o.kind in OPTION_KINDS)
                word = extra.word or "-" + extra.negated_word
                raise error(f"'{word}' is not an option of {ins.mnemonic}", extra.span,
                            help=f"the options are {', '.join(sorted(OPTION_WORDS[kind]))}")
            self._count_error(ins, stmt, operands, pos)
        return result

    def _count_error(self, ins, stmt, operands, pos):
        expected = sum(2 if o.kind == "imm.offlen" else 0 if o.kind in OPTION_KINDS else 1
                       for o in ins.family.operands)
        got = len(operands)
        span = stmt.operands_span or stmt.op.span
        if got > expected:
            span = operands[expected].span.to(operands[-1].span) if expected < got else span
            label = "unexpected operand" + ("s" if got - expected > 1 else "")
        else:
            label = f"expected {expected} operand{'s' if expected != 1 else ''}"
        noun = "operand" if expected == 1 else "operands"
        raise error(f"{ins.mnemonic} takes {expected} {noun}, but {got} {'was' if got == 1 else 'were'} given",
                    span, label, help=f"the form is: {ins.synopsis}")

    @staticmethod
    def _option_word(syntax: Operand, kind: str) -> bool:
        if not isinstance(syntax, ExprOp):
            return False
        word = syntax.word
        if word is None and syntax.negated_word is not None:
            word = "-" + syntax.negated_word
        return word is not None and word.upper() in OPTION_WORDS[kind]

    # --- values -------------------------------------------------------------------------

    def value(self, node) -> Value:
        return evaluate(node, self.asm)

    def number_value(self, syntax: Operand, what: str) -> int:
        if not isinstance(syntax, ExprOp):
            raise error(f"expected {what}, a number", syntax.span)
        v = self.value(syntax.expr)
        if not v.known:
            return 0
        if v.kind is not K.NUMBER:
            raise error(f"expected {what}, a number, but this is {v.describe()}", syntax.span)
        return v.num

    def forced_size(self, syntax: Operand) -> int | None:
        """The size a length attribute (:B, :W, :D) forces on an implied displacement."""
        if isinstance(syntax, ExprOp):
            return self.value(syntax.expr).size
        return None

    def number_in(self, syntax: Operand, lo: int, hi: int, what: str, help: str | None = None) -> int:
        n = self.number_value(syntax, what)
        if not lo <= n <= hi:
            raise error(f"{what} must be from {lo} to {hi}, not {n}", syntax.span, help=help)
        return n

    def disp(self, value: int, span: Span, forced: int | None = None, known: bool = True) -> bytes:
        size = self.asm.disp_size(value, span, forced, known)
        lo, hi = DISP_RANGES[size]
        if known and not lo <= value <= hi:
            if forced and forced < 4:
                raise error(f"the displacement {value} does not fit in {forced} byte{'s' if forced > 1 else ''}",
                            span, help=f"a {forced}-byte displacement holds {lo} to {hi}")
            raise error(f"the displacement {value} is outside the range of any displacement", span,
                        notes=[f"a 4-byte displacement holds {lo} to {hi}"])
        if known and size == 4 and self.pset.baseline_cpu and abs(value) > BASELINE_DISP_LIMIT:
            self.asm.warn(f"the displacement {value} is beyond 2^24-1 in magnitude", span,
                          notes=["the 1984 ISR calls 4-byte displacements outside this range "
                                 "\"currently undefined\" (open issue OI-2)",
                                 "on an NS32016 Rev. K, branches with such displacements wrapped at 24 bits"])
        return encode_disp(value, size)

    def disp_of(self, node, what: str, span: Span) -> bytes:
        """A displacement given as an expression: a number (or a difference)."""
        if node is None:
            return self.disp(0, span)
        v = self.value(node)
        if not v.known:
            return self.disp(0, node.span, v.size, known=False)
        if v.kind is not K.NUMBER:
            hint = None
            if v.kind is K.ADDRESS:
                hint = "a label is program-relative: use @label for its absolute address, or label[Rn:B] to index from it"
                if self.asm.object_format:
                    hint = "index from the label with label[Rn:B], or load its address into a register with ADDR"
            raise error(f"{what} must be a number, but this is {v.describe()}", node.span, help=hint)
        return self.disp(v.num, node.span, v.size)

    # --- general operands ---------------------------------------------------------------

    def gen(self, syntax: Operand, operand: isa.Operand, ins: isa.Instruction) -> Gen:
        if isinstance(syntax, IndexedOp):
            base = self._gen(syntax.base, operand, ins, indexed=True)
            if base.mode == MODE_IMMEDIATE:
                raise error("an immediate cannot be the base of scaled indexing", syntax.base.span)
            if base.mode in MODE_SCALED.values():
                raise error("scaled indexing cannot be nested", syntax.span)
            reg = self.register_token(syntax.index, "R")
            return Gen(MODE_SCALED[syntax.scale], syntax.span, index=(base.mode << 3) | reg, ext=base.ext,
                       base_mode=base.mode, index_register=reg, register=base.register)
        return self._gen(syntax, operand, ins, indexed=False)

    def _gen(self, syntax: Operand, operand: isa.Operand, ins: isa.Instruction, indexed: bool) -> Gen:
        access = "addr" if indexed else operand.access_class
        is_float = ins.is_float_operand(operand) and not indexed
        span = syntax.span
        if isinstance(syntax, RegOp):
            return self._register_mode(syntax.name, span, operand, ins, access, is_float)
        if isinstance(syntax, TosOp):
            return Gen(MODE_TOS, span)
        if isinstance(syntax, WordOp):
            word = syntax.name
            if word in ("FP", "SP", "SB"):
                raise error(f"{word} cannot be used as an operand by itself", span,
                            help=f"for memory at {word}, write 0({word}); to read or write the register, use LPRD or SPRD")
            if word == "PC":
                raise error("PC cannot be used as an operand by itself", span, help="the current location is *")
            raise error(f"{word} is a processor or MMU register name, not a general operand", span,
                        help="processor registers are reached with LPRi and SPRi, MMU registers with LMR and SMR")
        if isinstance(syntax, LinkOp):
            return Gen(MODE_EXTERNAL, span, ext=self.disp(syntax.index, span) + self.disp(0, span))
        if isinstance(syntax, AbsoluteOp):
            v = self.value(syntax.expr)
            if v.known and v.kind in (K.ADDRESS, K.EXTERNAL) and self.asm.object_format:
                raise error("a label's absolute address is not known until the program is linked", syntax.expr.span,
                            help="leave out the @: the label alone gets the right addressing mode")
            if v.known and v.kind not in (K.NUMBER, K.ADDRESS):
                raise error(f"an absolute address must be a number or label, but this is {v.describe()}",
                            syntax.expr.span)
            return Gen(MODE_ABSOLUTE, span, ext=self.disp(v.num, syntax.expr.span, v.size, v.known))
        if isinstance(syntax, ExternalOp):
            self._reject_explicit_link(syntax)
            ext = self.disp_of(syntax.index, "a link table index", span)
            ext += self.disp_of(syntax.offset, "an external offset", span)
            return Gen(MODE_EXTERNAL, span, ext=ext)
        if isinstance(syntax, RelativeOp):
            return self._relative(syntax.disp, syntax.base, syntax.base_span, span)
        if isinstance(syntax, MemRelOp):
            ext = self.disp_of(syntax.disp1, "an inner displacement", span)
            ext += self.disp_of(syntax.disp2, "a displacement", span)
            return Gen(MODE_MEMREL[syntax.base], span, ext=ext)
        if isinstance(syntax, SymBaseOp):
            base = self.value(syntax.base)
            if not base.known:
                return Gen(MODE_MEMSPACE["SB"], span, ext=self.disp(0, span, known=False))
            if base.kind is K.REG and base.reg.startswith("R"):
                return self._relative(syntax.disp, base.reg, syntax.base.span, span)
            if base.kind is K.ADDRESS and base.area == STATIC_KEY:
                base = Value(K.BASED, base.num, reg="SB", size=base.size)
            if base.kind is K.BASED and base.reg in MODE_MEMREL and base.inner is None:
                ext = self.disp(base.num, syntax.base.span, base.size)
                ext += self.disp_of(syntax.disp, "a displacement", span)
                return Gen(MODE_MEMREL[base.reg], span, ext=ext)
            raise error(f"this base must be a register, or a symbol bound to an FP, SP or SB location, "
                        f"but it is {base.describe()}", syntax.base.span)
        if isinstance(syntax, ListOp):
            raise error("a bracketed list cannot be a general operand", span)
        if isinstance(syntax, ExprOp):
            return self._expression_operand(syntax, operand, ins, access, is_float)
        raise AssertionError(syntax)

    def _register_mode(self, name, span, operand, ins, access, is_float) -> Gen:
        kind, n = name[0], int(name[1])
        if access == "addr" and kind == "R":
            return Gen(n, span, register=n)  # (Rn): the register as a pointer
        if is_float and kind != "F":
            raise error(f"{ins.mnemonic} needs a floating-point register here, not {name}", span,
                        help=f"write F{n}")
        if not is_float and kind == "F":
            raise error(f"{ins.mnemonic} needs a general register here, not {name}", span, help=f"write R{n}")
        if is_float and ins.operand_length(operand) == 8 and n % 2 and not self.pset.long_float_odd_registers:
            raise error(f"a long (64-bit) operand cannot be in the odd register {name} on the NS32081", span,
                        notes=["a long value occupies an even/odd pair, named by the even register"],
                        help="use an even register, or --cpu 32016+32381 for an NS32381")
        if operand.access and operand.access.endswith(".2i") and n % 2:
            self.asm.warn(f"{ins.mnemonic}'s double-length operand names the odd register {name}", span,
                          notes=["the ISR defines only even/odd pairs named by the even register (open issue OI-5)",
                                 f"an NS32016 Rev. K was seen to pair {name} with R{n ^ 1}: {name} held the low "
                                 f"half (or the remainder), R{n ^ 1} the high half (or the quotient)"])
        return Gen(n, span, register=n)

    def _relative(self, disp, base: str, base_span: Span, span: Span) -> Gen:
        if base == "PC":
            return Gen(MODE_PROGRAM, span, ext=self.disp_of(disp, "a displacement", span))
        if base in MODE_MEMSPACE:
            return Gen(MODE_MEMSPACE[base], span, ext=self.disp_of(disp, "a displacement", span))
        n = int(base[1])
        return Gen(MODE_REGREL + n, span, ext=self.disp_of(disp, "a displacement", span), register=n)

    def _long_register(self, syntax: ExprOp, operand, ins, is_float) -> int | None:
        """The number of a 64-bit floating-point register, L0 to L7. These names aren't reserved, because
        many programs have labels like L1: one that the program defines is its own symbol."""
        if not (is_float and ins.operand_length(operand) == 8 and self.pset.long_float_odd_registers):
            return None
        node = syntax.expr
        if not (isinstance(node, Sym) and node.name.upper() in isa.LONG_FLOAT_REGISTERS) or self.asm.is_defined(node.name):
            return None
        return int(node.name[1])

    def _expression_operand(self, syntax: ExprOp, operand, ins, access, is_float) -> Gen:
        register = self._long_register(syntax, operand, ins, is_float)
        if register is not None:
            return Gen(register, syntax.span, register=register)
        v = self.value(syntax.expr)
        span = syntax.span
        if not v.known:
            # A forward reference: assume a label until its definition is reached.
            return Gen(MODE_PROGRAM, span, ext=self.disp(0, span, v.size, known=False))
        if v.kind is K.REG:
            return self._register_mode(v.reg, span, operand, ins, access, is_float)
        if v.kind is K.EXTERNAL or (v.kind is K.ADDRESS and v.area not in (None, PROGRAM_KEY)):
            return self._linked_operand(v, span)
        if v.kind is K.ADDRESS:
            return Gen(MODE_PROGRAM, span, ext=self.disp(v.num - self.asm.location, span, v.size))
        if v.kind is K.BASED:
            if v.inner is not None:
                ext = self.disp(v.inner, span) + self.disp(v.num, span, v.size)
                return Gen(MODE_MEMREL[v.reg], span, ext=ext)
            if v.reg in MODE_MEMSPACE:
                return Gen(MODE_MEMSPACE[v.reg], span, ext=self.disp(v.num, span, v.size))
            n = int(v.reg[1])
            return Gen(MODE_REGREL + n, span, ext=self.disp(v.num, span, v.size), register=n)
        # An immediate.
        if access != "read":
            word = syntax.word
            hint = "for an absolute address, write @expr"
            if word and word.upper() in ("U", "W", "B", "A", "I", "D", "DA", "IA", "S"):
                hint = f"'{word}' is an option word, but {ins.mnemonic} takes no options"
            raise error(f"an immediate cannot be used as {ins.mnemonic}'s {operand.name} operand", span,
                        f"{access} access needs a location", help=hint,
                        notes=[f"a number here is an immediate value; {self._symbol_note(syntax)}"])
        length = ins.operand_length(operand)
        if is_float:
            data = self.float_immediate(v, length, span)
            if reserved_float(data) and ins.mnemonic not in SIMPLE_FLOAT_MOVES:
                self._warn_reserved_operand(ins, data, span)
        else:
            if v.kind is K.FLOAT:
                raise error(f"{ins.mnemonic} needs an integer here, not a floating-point constant", span)
            n = v.num
            lo, hi = -(1 << (8 * length - 1)), (1 << (8 * length)) - 1
            if not lo <= n <= hi:
                raise error(f"the immediate {n} does not fit in {length} byte{'s' if length > 1 else ''}", span,
                            help=f"a {length}-byte immediate holds {lo} to {hi}")
            data = (n & ((1 << (8 * length)) - 1)).to_bytes(length, "big")
        return Gen(MODE_IMMEDIATE, span, ext=data, immediate=v.num if v.kind is K.NUMBER else None)

    def _linked_operand(self, v: Value, span: Span) -> Gen:
        """Data outside the code area: SB-relative, or through the link table."""
        if v.kind is K.ADDRESS and v.area == STATIC_KEY:
            return Gen(MODE_MEMSPACE["SB"], span, ext=self.disp(v.num, span, v.size))
        if v.kind is K.ADDRESS:
            ref = Reference(Mode.AREA, area=v.area)
        elif v.external.procedure:
            raise error(f"{v.describe()} is not data", span,
                        help="call it with CXP, or load its descriptor with LXPD")
        else:
            ref = Reference(Mode.SYMBOL, module=v.external.module, name=v.external.name)
        ext = self.disp(self.asm.link_index(ref), span) + self.disp(v.num, span, v.size)
        return Gen(MODE_EXTERNAL, span, ext=ext)

    def _reject_explicit_link(self, syntax: ExternalOp) -> None:
        if self.asm.object_format:
            raise error("EXT(n) cannot be used in an object module, whose link table panasm numbers itself",
                        syntax.span, help="declare the symbol with .import or .importp, and use its name")

    def procedure_link(self, syntax: Operand, what: str) -> int:
        """The index of the link table entry holding a procedure's descriptor, allocating it if need be."""
        if isinstance(syntax, ExternalOp):
            self._reject_explicit_link(syntax)
        v = self.value(syntax.expr) if isinstance(syntax, ExprOp) else None
        if v is not None and not v.known:
            return 0
        ref = self.asm.procedure_reference(v, syntax.span) if v is not None else None
        if ref is None:
            raise error(f"{what} needs the name of a procedure"
                        + (f", but this is {v.describe()}" if v is not None else ""), syntax.span,
                        help="it must be a label in .program, or imported with .importp")
        return self.asm.link_index(ref)

    @staticmethod
    def _symbol_note(syntax: ExprOp) -> str:
        if syntax.word:
            return f"'{syntax.word}' is bound to a number"
        return "labels are addresses, and become program-relative operands"

    @staticmethod
    def float_immediate(v: Value, length: int, span: Span) -> bytes:
        if v.kind is K.FLOAT and v.bits is not None:
            blen, bits = v.bits
            if blen != length:
                prefix = "F'" if length == 4 else "L'"
                raise error(f"this bit pattern is {blen * 8} bits, but the operand is {length * 8}", span,
                            help=f"write a {length * 8}-bit pattern with {prefix}")
            return bits.to_bytes(length, "big")
        if v.kind not in (K.FLOAT, K.NUMBER):
            raise error(f"expected a floating-point value, but this is {v.describe()}", span)
        x = v.flt if v.kind is K.FLOAT else float(v.num)
        try:
            return struct.pack(">f" if length == 4 else ">d", x)
        except OverflowError:
            raise error("this value is too large for a 32-bit float", span) from None

    # --- implied operands ---------------------------------------------------------------

    def register_token(self, tok: Token, kind: str) -> int:
        name = tok.text.upper()
        if name in isa.GENERAL_REGISTERS + isa.FLOAT_REGISTERS:
            reg = name
        elif tok.kind is T.IDENT and name not in isa.RESERVED_WORDS:
            v = self.asm.lookup(tok.text, tok.span)
            if not v.known:
                return 0
            if v.kind is not K.REG:
                raise error(f"expected a register, but '{tok.text}' is {v.describe()}", tok.span)
            reg = v.reg
        else:
            raise error(f"expected a general register R0-R7, found {tok.describe()}", tok.span)
        if reg[0] != kind:
            raise error(f"expected a general register R0-R7, not {reg}", tok.span)
        return int(reg[1])

    def register(self, syntax: Operand, kind: str) -> int:
        if isinstance(syntax, RegOp):
            if syntax.name[0] != kind:
                raise error(f"expected a general register R0-R7, not {syntax.name}", syntax.span)
            return int(syntax.name[1])
        if isinstance(syntax, ExprOp):
            v = self.value(syntax.expr)
            if not v.known:
                return 0
            if v.kind is K.REG and v.reg[0] == kind:
                return int(v.reg[1])
            raise error(f"expected a general register R0-R7, but this is {v.describe()}", syntax.span)
        raise error("expected a general register R0-R7", syntax.span)

    def procreg(self, syntax: Operand) -> int:
        name = syntax.name if isinstance(syntax, WordOp) else None
        if name is None:
            raise error("expected a processor register name", syntax.span,
                        help="the names are " + ", ".join(sorted(isa.PROCREGS_BASELINE)))
        name = isa.PROCREG_ALIASES.get(name, name)
        if name not in isa.PROCREGS:
            raise error(f"{name} is not a processor register", syntax.span,
                        help="the names are " + ", ".join(sorted(isa.PROCREGS_BASELINE)))
        if self.pset.procregs_baseline and name not in isa.PROCREGS_BASELINE:
            raise error(f"{name} is not a processor register of the {self.pset.name}", syntax.span,
                        help="it is an NS32532 register: select --cpu 32532")
        return isa.PROCREGS[name]

    def mmureg(self, syntax: Operand) -> int:
        table = self.pset.mmuregs or {}
        name = syntax.name if isinstance(syntax, WordOp) else None
        if name is None or name not in table:
            label = f"{name} is not" if name else "this is not"
            raise error(f"{label} an MMU register of the {self.pset.name}", syntax.span,
                        help="the names are " + ", ".join(table))
        if self.asm.errata and self.pset.baseline_cpu and name in ("PF0", "PF1", "SC"):
            self.asm.warn(f"the NS32082 Rev. L no longer supports {name}", syntax.span,
                          notes=["National's User Information for the NS32082 Rev. L, item a (UI85)"])
        return table[name]

    def _list_words(self, syntax: Operand, what: str, example: str) -> list[Token]:
        if not isinstance(syntax, ListOp):
            raise error(f"expected {what} in brackets, such as {example}", syntax.span)
        seen = {}
        for tok in syntax.items:
            word = tok.text.upper()
            if word in seen:
                raise error(f"{word} is listed twice", tok.span)
            seen[word] = tok
        return list(syntax.items)

    def reglist(self, syntax: Operand, reverse: bool) -> int:
        mask = 0
        for tok in self._list_words(syntax, "a register list", "[R0, R2, R7]"):
            n = self.register_token(tok, "R")
            mask |= 1 << ((7 - n) if reverse else n)
        return mask

    def cfglist(self, syntax: Operand, ins: isa.Instruction, operand) -> tuple[int, int]:
        bits = {"C": 8, "M": 4, "F": 2, "I": 1}
        value = de = 0
        has_de = f"{operand.name}.de" in ins.fields
        for tok in self._list_words(syntax, "a configuration list", "[I, M, F]"):
            word = tok.text.upper()
            if word == "DE":
                if not has_de:
                    raise error("DE (direct-exception mode) exists only on the NS32CG160", tok.span,
                                help="select --cpu 32CG160")
                de = 1
            elif word in bits:
                value |= bits[word]
            else:
                raise error(f"'{tok.text}' is not a configuration bit", tok.span,
                            help="the bits are C, M, F and I" + (", and DE" if has_de else ""))
        if value & 4 and self.pset.name.startswith("32GX32"):
            self.asm.warn("CFG bit M must be 0 on the GX32 family", syntax.span, notes=["32GX32DS [pdf 8]"])
        return value, de

    def _options(self, taken, allowed: set[str]) -> list[tuple[str, Span | None]]:
        words, seen = [], {}
        for item in taken:
            if isinstance(item, tuple):  # from a mnemonic suffix
                words.append((item[1], None))
                continue
            word = (item.word or "-" + item.negated_word).upper()
            if word in seen:
                raise error(f"the option {word} is given twice", item.span)
            seen[word] = item
            words.append((word, item.span))
        return words

    def string_options(self, taken) -> int:
        words = self._options(taken, OPTION_WORDS["short.options"])
        names = [w for w, _ in words]
        if "U" in names and "W" in names:
            spans = [s for w, s in words if w in ("U", "W") and s]
            span = spans[-1] if spans else None
            raise error("the options U (until match) and W (while match) cannot be combined", span)
        uw = 3 if "U" in names else 1 if "W" in names else 0
        return (uw << 1) | (1 if "B" in names else 0)

    def cinv_options(self, taken) -> int:
        names = [w for w, _ in self._options(taken, OPTION_WORDS["short.cinv"])]
        return sum(bit for name, bit in (("A", 4), ("I", 2), ("D", 1)) if name in names)

    def bb_options(self, taken) -> tuple[int, int]:
        words = self._options(taken, OPTION_WORDS["opts.bb"])
        names = [w for w, _ in words]
        for a, b in (("DA", "IA"), ("S", "-S")):
            if a in names and b in names:
                span = next(s for w, s in words if w == b)
                raise error(f"the options {a} and {b} cannot be combined", span)
        return (1 if "DA" in names else 0), (1 if "-S" in names else 0)

    def branch_target(self, syntax: Operand, ins: isa.Instruction) -> tuple[int, bool]:
        """A branch target as a displacement from this instruction, and whether it is known."""
        if isinstance(syntax, ExprOp):
            v = self.value(syntax.expr)
            if not v.known:
                return 0, False
            if v.kind is K.EXTERNAL or v.area not in (None, PROGRAM_KEY):
                raise error(f"{ins.mnemonic} cannot reach {v.describe()}", syntax.span,
                            notes=["a branch stays inside the module's own .program area"],
                            help="call a procedure of another module with CXP")
            if v.kind is K.ADDRESS:
                return v.num - self.asm.location, True
            if v.kind is K.NUMBER:
                raise error(f"{ins.mnemonic}'s target must be a label or *+n, not a number", syntax.span,
                            help=f"to branch {v.num} bytes from this instruction, write *+{v.num}" if v.num >= 0
                            else f"to branch {-v.num} bytes back, write *-{-v.num}",
                            notes=["for an absolute address, use JUMP @address"])
            raise error(f"{ins.mnemonic}'s target must be a label, but this is {v.describe()}", syntax.span)
        if isinstance(syntax, RelativeOp) and syntax.base == "PC":
            v = self.value(syntax.disp) if syntax.disp else Value(K.NUMBER, 0)
            if v.kind is K.NUMBER:
                return v.num, True
        raise error(f"{ins.mnemonic}'s target must be a label or *+n", syntax.span)

    def cxp_index(self, syntax: Operand) -> int:
        if self.asm.object_format:
            return self.procedure_link(syntax, "CXP")
        if isinstance(syntax, ExternalOp) and syntax.offset is None:
            v = self.value(syntax.index)
            if v.known and v.kind is not K.NUMBER:
                raise error("a link table index must be a number", syntax.index.span)
            return v.num
        raise error("CXP's operand is written EXT(n), the link table index", syntax.span,
                    help="to call a procedure by name, assemble an object module with --format aof")

    # --- warnings -----------------------------------------------------------------------

    def _warn_block_length(self, ins: isa.Instruction, count: int, size: int, span: Span) -> None:
        """A block over 16 bytes. The ISR forbids it; an NS32016 Rev. K used only the low 4 bits
        of the encoded length, (count-1)*size, so the block it moved or compared was shorter."""
        acted = (((count - 1) * size) & 0xF) // size + 1
        unit = {1: "byte", 2: "word", 4: "double word"}[size]
        legal = BLOCK_LIMIT // size
        self.asm.warn(f"a block of {count} {unit}s is {count * size} bytes, but {ins.mnemonic} allows at most "
                      f"{BLOCK_LIMIT}", span,
                      notes=["ISR 3-29: a block holds 1 to 16 bytes",
                             f"an NS32016 Rev. K used only the low 4 bits of the encoded length; on that chip this "
                             f"would {'move' if ins.mnemonic.startswith('MOVM') else 'compare'} {acted} "
                             f"{unit}{'s' if acted > 1 else ''}"],
                      help=f"split the block into pieces of at most {legal} {unit}s, or use "
                           f"{ins.mnemonic[:3]}S{ins.mnemonic[-1]} for a longer string")

    def _warn_reserved_operand(self, ins: isa.Instruction, data: bytes, span: Span) -> None:
        name = ins.mnemonic
        notes = ["infinities, NaNs and denormalized numbers are reserved operands; every floating-point "
                 "instruction but MOVF and MOVL traps on them (ISR 3-13)"]
        if self.asm.errata and self.pset.baseline_cpu and name in ("CMPF", "CMPL"):
            notes.append("NS32016 erratum of Revs. M and N: the trap from CMPF or CMPL can read the wrong "
                         "interrupt table entry, or deadlock the CPU until reset")
        self.asm.warn(f"the immediate H'{data.hex().upper()} is a reserved floating-point operand, so {name} "
                      f"will trap (FPU, invalid operation)", span, notes=notes)

    def check(self, enc: Encoded, stmt) -> None:
        ins = enc.instruction
        name = ins.mnemonic
        span = stmt.op.span
        pset = self.pset
        prev = self.previous
        if self.asm.errata and pset.baseline_cpu:
            self._check_ui85(enc, stmt, prev)
        if pset.name in ("32CG16", "32CG160") and name in CG16_BB:
            if not (prev and prev.instruction.mnemonic == "CMPB"
                    and prev.gens.get("src1") and prev.gens["src1"].mode == 2
                    and prev.gens.get("src2") and prev.gens["src2"].mode == MODE_IMMEDIATE
                    and prev.gens["src2"].immediate == 0):
                self.asm.warn(f"{name} should be immediately preceded by CMPB R2, 0", span,
                              notes=["it relies on PSR.L to skip a zero shift (CG16PRS 2-21, 2-24)"])
        if pset.name == "32GX320":
            uses = self._uses_r0_r1(enc)
            if self.gx_pending:
                if name in GX320_PIPELINED and not uses:
                    self.gx_pending = 0
                elif uses:
                    self.asm.warn(f"{name} reads R0 or R1 too soon after a CMULD, CMACD or MACTD", span,
                                  notes=["the result is unpredictable (32GX320DS [pdf 103])"])
                    self.gx_pending = 0
                else:
                    self.gx_pending -= 1
            if name in GX320_PIPELINED:
                self.gx_pending = 2

    @staticmethod
    def _uses_r0_r1(enc: Encoded) -> bool:
        for gen in enc.gens.values():
            if gen.register in (0, 1) or gen.index_register in (0, 1):
                return True
        return False

    def _check_ui85(self, enc: Encoded, stmt, prev: Encoded | None) -> None:
        ins = enc.instruction
        name = ins.mnemonic
        span = stmt.op.span
        source = "from National's User Information sheets; --no-errata turns these off"
        note = f"NS32016 erratum of Revs. M and N, not listed for R or S, {source}"
        note_n = f"NS32016 Rev. N erratum, not listed for R or S, {source}"
        rev_k = "an NS32016 Rev. K did not show this bug in ns32k-probe's few checks, which does not rule it out"
        if name in ("FLOORLB", "FLOORLW", "ROUNDLB", "ROUNDLW", "TRUNCLB", "TRUNCLW"):
            src = enc.gens.get("src")
            if src and src.mode == MODE_IMMEDIATE:
                self.asm.warn(f"{name} with an immediate source can deadlock the CPU and FPU", src.span,
                              notes=[note], help="load the value into an F register or memory first")
        if name in ("LSHW", "LSHD", "ASHW", "ASHD"):
            dest = enc.gens.get("dest")
            if dest and dest.mode == MODE_TOS:
                self.asm.warn(f"{name} with destination TOS can shift in the wrong direction and by the wrong count",
                              dest.span, notes=[note, rev_k], help="use 0(SP)")
        if name == "RETT" and self.asm.location % 2:
            self.asm.warn("RETT at an odd address can read MOD from the wrong address", span,
                          notes=[note], help="align it on an even address, for example with .align 2")
        if name == "MOVLF":
            self.asm.warn("MOVLF of zero sets the underflow flag on the NS32081 Rev. D, and traps if UEN is set",
                          span, notes=["NS32081 Rev. D erratum (UI85); fixed in Rev. E"])
        if (name == "ADDR" or name.startswith("CHECK") or name == "CVTP") and prev is not None:
            first = min(enc.gens.values(), key=lambda g: g.span.start, default=None)
            if first and first.base_mode is not None and first.base_mode < 8 and any(
                    op.is_gen and op.access_class == "rmw" for op in prev.instruction.family.operands):
                self.asm.warn(f"{name} with an index from a register base, directly after an instruction with a "
                              f"read-modify-write operand, can compute the wrong address", first.span,
                              notes=[note_n, rev_k], help="write 0(Rj)[Rx:i] instead of Rj[Rx:i]")
        if name.startswith(("EXTS", "FFS")):
            base = min(enc.gens.values(), key=lambda g: g.span.start, default=None)
            if base and base.base_mode is not None and (base.base_mode < 8 or base.base_mode == MODE_TOS):
                self.asm.warn(f"{name} can give a wrong result when its base is {'TOS' if base.base_mode == MODE_TOS else 'a register'} "
                              f"with a scaled index", base.span,
                              notes=[f"NS32016 erratum of every revision listed, M to S, and of the NS32C016, {source}",
                                     "from Rev. R on, only if an earlier write is still waiting for the bus"],
                              help="write 0(Rj)[Rx:i] instead of Rj[Rx:i], or 0(SP)[Rx:i] instead of TOS[Rx:i]")

