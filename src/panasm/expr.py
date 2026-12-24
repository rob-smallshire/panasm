"""Expressions: parsing to a tree, and evaluation to typed values.

Precedence follows National's GENIX assembler (docs/syntax.md, "Expressions"):

    unary           + - COM NOT                 right
    multiplicative  * / MOD AND SHL SHR         left
    additive        + - OR XOR                  left

A value is not just a number. Following GENIX, it has a kind:

- NUMBER: a plain number. As an operand it is an immediate.
- ADDRESS: a location in the program (a label, or `*`). As an operand it is program-relative. In an
  object module it is an offset in one of the module's areas, and the area decides the addressing mode.
- FLOAT: a floating-point constant.
- REG: a register, through a symbol bound with `.equ R3`.
- BASED: an addressing mode with an offset, through a symbol bound with `.equ -8(FP)`.
- EXTERNAL: a symbol imported from another module, with an offset (object modules only).
"""
from __future__ import annotations

import enum
import struct
from dataclasses import dataclass, replace

from panasm import isa
from panasm.diagnostics import Span, error
from panasm.lexer import T, Token, to_signed32


class K(enum.Enum):
    NUMBER = "number"
    ADDRESS = "address"
    FLOAT = "floating-point value"
    REG = "register"
    BASED = "addressing mode"
    EXTERNAL = "imported symbol"


@dataclass(frozen=True)
class Import:
    module: str  # the module that exports it, or empty for any
    name: str  # its name there
    procedure: bool


@dataclass(frozen=True)
class Value:
    kind: K
    num: int = 0  # NUMBER: the value; ADDRESS: the address; BASED: the (outer) offset
    flt: float = 0.0
    bits: tuple[int, int] | None = None  # FLOAT given exactly as F'... or L'...: (length, bits)
    reg: str | None = None  # REG: R0-R7 or F0-F7; BASED: R0-R7, FP, SP or SB
    inner: int | None = None  # BASED memory relative: the inner displacement
    size: int | None = None  # displacement size forced by :B, :W or :D
    known: bool = True  # False while a forward reference is unresolved
    area: str | None = None  # ADDRESS in an object module: the key of its area
    external: Import | None = None  # EXTERNAL: what is imported

    def describe(self) -> str:
        if self.kind is K.BASED:
            return f"an addressing mode ({self.mode_text()})"
        if self.kind is K.REG:
            return f"the register {self.reg}"
        if self.kind is K.ADDRESS:
            return f"an address in {self.area}" if self.area else "an address"
        if self.kind is K.EXTERNAL:
            return f"the imported {'procedure' if self.external.procedure else 'symbol'} '{self.external.name}'"
        if self.kind is K.FLOAT:
            return "a floating-point value"
        return "a number"

    def mode_text(self) -> str:
        if self.kind is not K.BASED:
            return ""
        if self.inner is not None:
            return f"{self.num}({self.inner}({self.reg}))"
        return f"{self.num}({self.reg})"


def number(n: int, **kw) -> Value:
    return Value(K.NUMBER, n, **kw)


# --- syntax tree ----------------------------------------------------------------------------

@dataclass(frozen=True)
class Node:
    span: Span


@dataclass(frozen=True)
class Num(Node):
    value: int


@dataclass(frozen=True)
class Flt(Node):
    value: float
    bits: tuple[int, int] | None = None


@dataclass(frozen=True)
class Str(Node):
    text: str


@dataclass(frozen=True)
class Sym(Node):
    name: str


@dataclass(frozen=True)
class Loc(Node):
    pass


@dataclass(frozen=True)
class Unary(Node):
    op: str
    operand: Node


@dataclass(frozen=True)
class Binary(Node):
    op: str
    left: Node
    right: Node


@dataclass(frozen=True)
class Sized(Node):
    operand: Node
    size: int


# --- parser ---------------------------------------------------------------------------------

ADDITIVE = {"+", "-", "OR", "XOR"}
MULTIPLICATIVE = {"*", "/", "MOD", "AND", "SHL", "SHR"}
UNARY_WORDS = {"COM", "NOT"}
SIZES = {"B": 1, "W": 2, "D": 4}
REGISTER_WORDS = set(isa.GENERAL_REGISTERS + isa.FLOAT_REGISTERS + ["FP", "SP", "SB", "PC", "TOS"])


class Cursor:
    """A position in a token list, with helpers for the recursive-descent parsers."""

    def __init__(self, tokens: list[Token], pos: int = 0):
        self.tokens = tokens
        self.pos = pos

    @property
    def tok(self) -> Token:
        return self.tokens[self.pos]

    def peek(self, k: int = 1) -> Token:
        return self.tokens[min(self.pos + k, len(self.tokens) - 1)]

    def advance(self) -> Token:
        t = self.tokens[self.pos]
        if t.kind is not T.END:
            self.pos += 1
        return t

    def at_end(self) -> bool:
        return self.tok.kind is T.END

    def accept_punct(self, chars: str) -> Token | None:
        if self.tok.is_punct(chars):
            return self.advance()
        return None

    def expect_punct(self, chars: str, context: str) -> Token:
        if self.tok.is_punct(chars):
            return self.advance()
        raise error(f"expected '{chars}' {context}, found {self.tok.describe()}", self.tok.span)


def _operator(tok: Token) -> str | None:
    if tok.kind is T.PUNCT and tok.text in "+-*/":
        return tok.text
    if tok.kind is T.IDENT and tok.text.upper() in ADDITIVE | MULTIPLICATIVE:
        return tok.text.upper()
    return None


def parse_expression(cur: Cursor) -> Node:
    return _parse_additive(cur)


def _parse_additive(cur: Cursor) -> Node:
    left = _parse_term(cur)
    while (op := _operator(cur.tok)) in ADDITIVE:
        cur.advance()
        right = _parse_term(cur)
        left = Binary(left.span.to(right.span), op, left, right)
    return left


def _parse_term(cur: Cursor) -> Node:
    left = _parse_unary(cur)
    while (op := _operator(cur.tok)) in MULTIPLICATIVE:
        cur.advance()
        right = _parse_unary(cur)
        left = Binary(left.span.to(right.span), op, left, right)
    return left


def _parse_unary(cur: Cursor) -> Node:
    tok = cur.tok
    if tok.is_punct("-") or tok.is_punct("+") or (tok.kind is T.IDENT and tok.text.upper() in UNARY_WORDS):
        cur.advance()
        operand = _parse_unary(cur)
        return Unary(tok.span.to(operand.span), tok.text.upper(), operand)
    return _parse_postfix(cur)


def _parse_postfix(cur: Cursor) -> Node:
    node = _parse_primary(cur)
    if cur.tok.is_punct(":") and cur.peek().kind is T.IDENT and cur.peek().text.upper() in SIZES:
        cur.advance()
        size_tok = cur.advance()
        node = Sized(node.span.to(size_tok.span), node, SIZES[size_tok.text.upper()])
    return node


def _parse_primary(cur: Cursor) -> Node:
    tok = cur.tok
    if tok.kind is T.NUMBER:
        cur.advance()
        return Num(tok.span, tok.value)
    if tok.kind is T.FLOAT:
        cur.advance()
        return Flt(tok.span, tok.value)
    if tok.kind is T.FLOATBITS:
        cur.advance()
        length, bits = tok.value
        fmt = ">f" if length == 4 else ">d"
        value = struct.unpack(fmt, bits.to_bytes(length, "big"))[0]
        return Flt(tok.span, value, (length, bits))
    if tok.kind is T.STRING:
        cur.advance()
        return Str(tok.span, tok.value)
    if tok.is_punct("*"):
        cur.advance()
        return Loc(tok.span)
    if tok.is_punct("("):
        cur.advance()
        inner = parse_expression(cur)
        close = cur.expect_punct(")", "to close the parenthesis")
        return _respan(inner, tok.span.to(close.span))
    if tok.kind is T.IDENT:
        word = tok.text.upper()
        if word in REGISTER_WORDS:
            raise error(f"register {word} cannot be used in an expression", tok.span,
                        help="a register can be an operand on its own, or a base: 4(R1)")
        if word in isa.RESERVED_WORDS:
            raise error(f"'{tok.text}' is a reserved word and cannot be used in an expression", tok.span)
        cur.advance()
        return Sym(tok.span, tok.text)
    if tok.kind is T.END:
        raise error("expected an expression, found end of line", tok.span)
    raise error(f"expected an expression, found {tok.describe()}", tok.span)


def _respan(node: Node, span: Span) -> Node:
    """Widen a node's span to cover its parentheses, so messages underline all of it."""
    return replace(node, span=span)


# --- evaluation -----------------------------------------------------------------------------

class EvalContext:
    """What expressions need from the assembler: symbol values and the location counter."""

    location: int = 0
    area_key: str | None = None  # the current area of an object module

    def lookup(self, name: str, span: Span) -> Value:  # pragma: no cover - interface
        raise NotImplementedError


def evaluate(node: Node, ctx: EvalContext) -> Value:
    if isinstance(node, Num):
        return number(node.value)
    if isinstance(node, Flt):
        return Value(K.FLOAT, flt=node.value, bits=node.bits)
    if isinstance(node, Str):
        return number(string_value(node.text, node.span))
    if isinstance(node, Sym):
        return ctx.lookup(node.name, node.span)
    if isinstance(node, Loc):
        return Value(K.ADDRESS, ctx.location, area=ctx.area_key)
    if isinstance(node, Sized):
        v = evaluate(node.operand, ctx)
        if v.kind not in (K.NUMBER, K.ADDRESS, K.BASED, K.EXTERNAL):
            raise error(f"a length attribute cannot apply to {v.describe()}", node.span)
        return replace(v, size=node.size)
    if isinstance(node, Unary):
        return _unary(node, evaluate(node.operand, ctx))
    if isinstance(node, Binary):
        return _binary(node, evaluate(node.left, ctx), evaluate(node.right, ctx))
    raise AssertionError(node)


def string_value(text: str, span: Span) -> int:
    """A character constant as a number: up to 4 characters, the first in the least
    significant byte, so that its memory image is the characters in order."""
    if not text:
        raise error("empty character constant", span)
    if len(text) > 4:
        raise error(f"a character constant used as a number has at most 4 characters, not {len(text)}",
                    span, help="to store a string, use .byte 'text'")
    data = encode_text(text, span)
    return int.from_bytes(data, "little")


def encode_text(text: str, span: Span) -> bytes:
    try:
        return text.encode("latin-1")
    except UnicodeEncodeError:
        bad = next(c for c in text if ord(c) > 255)
        raise error(f"character '{bad}' has no 8-bit code", span) from None


def _unary(node: Unary, v: Value) -> Value:
    if not v.known:
        return v
    op = node.op
    if v.kind is K.FLOAT and op in ("+", "-"):
        return Value(K.FLOAT, flt=-v.flt if op == "-" else v.flt)
    if v.kind is not K.NUMBER:
        raise error(f"'{op}' cannot be applied to {v.describe()}", node.span,
                    help="only differences of addresses are numbers: (end - start)" if v.kind is K.ADDRESS else None)
    if op == "-":
        return replace(v, num=to_signed32(-v.num))
    if op == "+":
        return v
    if op == "COM":
        return replace(v, num=to_signed32(~v.num))
    if op == "NOT":
        return replace(v, num=v.num ^ 1)
    raise AssertionError(op)


def _combined_size(node: Binary, a: Value, b: Value) -> int | None:
    if a.size and b.size and a.size != b.size:
        raise error("conflicting length attributes in one expression", node.span)
    return a.size or b.size


def _binary(node: Binary, a: Value, b: Value) -> Value:
    op = node.op
    if not a.known or not b.known:
        kind = a.kind if a.known else b.kind if b.known else K.ADDRESS
        if a.kind is K.ADDRESS and b.kind is K.ADDRESS and op == "-":
            kind = K.NUMBER
        return Value(kind, 0, known=False)
    size = _combined_size(node, a, b)
    if K.FLOAT in (a.kind, b.kind):
        if {a.kind, b.kind} <= {K.FLOAT, K.NUMBER} and op in "+-*/":
            x = a.flt if a.kind is K.FLOAT else float(a.num)
            y = b.flt if b.kind is K.FLOAT else float(b.num)
            if op == "/" and y == 0:
                raise error("division by zero", node.span)
            return Value(K.FLOAT, flt={"+": x + y, "-": x - y, "*": x * y, "/": x / y if y else 0}[op])
        raise error(f"'{op}' cannot combine {a.describe()} and {b.describe()}", node.span)
    if a.kind is K.NUMBER and b.kind is K.NUMBER:
        return number(_arith(op, a.num, b.num, node), size=size)
    if a.kind is K.EXTERNAL or b.kind is K.EXTERNAL:
        return _external_arithmetic(node, a, b, size)
    if a.kind is K.ADDRESS or b.kind is K.ADDRESS:
        if op == "+" and {a.kind, b.kind} == {K.ADDRESS, K.NUMBER}:
            return Value(K.ADDRESS, a.num + b.num, size=size, area=a.area or b.area)
        if op == "-" and a.kind is K.ADDRESS and b.kind is K.NUMBER:
            return Value(K.ADDRESS, a.num - b.num, size=size, area=a.area)
        if op == "-" and a.kind is K.ADDRESS and b.kind is K.ADDRESS:
            if a.area != b.area:
                raise error(f"the distance from {b.describe()} to {a.describe()} is not known until the program is "
                            "linked", node.span,
                            notes=["the linker places each area separately, and an object cannot hold a difference"],
                            help="only two addresses in the same area can be subtracted")
            return number(a.num - b.num, size=size)
        raise error(f"'{op}' cannot combine {a.describe()} and {b.describe()}", node.span,
                    notes=["an address can have a number added or subtracted, and two addresses "
                           "can be subtracted to give a number"])
    if a.kind is K.BASED or b.kind is K.BASED:
        if a.kind is K.BASED and b.kind is K.BASED:
            if op == "-" and (a.reg, a.inner) == (b.reg, b.inner):
                return number(a.num - b.num, size=size)
            raise error(f"'{op}' cannot combine two addressing modes", node.span,
                        notes=["two modes with the same base can be subtracted to give a number"])
        if b.kind is K.BASED and op in ("+", "*", "AND", "OR", "XOR") and a.kind is K.NUMBER:
            return replace(b, num=_arith(op, a.num, b.num, node), size=size or b.size)
        if a.kind is K.BASED and b.kind is K.NUMBER:
            return replace(a, num=_arith(op, a.num, b.num, node), size=size or a.size)
        raise error(f"'{op}' cannot combine {a.describe()} and {b.describe()}", node.span)
    raise error(f"'{op}' cannot combine {a.describe()} and {b.describe()}", node.span)


def _external_arithmetic(node: Binary, a: Value, b: Value, size: int | None) -> Value:
    if a.kind is K.EXTERNAL and b.kind is K.EXTERNAL and node.op == "-" and a.external == b.external:
        return number(a.num - b.num, size=size)
    for v, other, ops in ((a, b, "+-"), (b, a, "+")):
        if v.kind is K.EXTERNAL and other.kind is K.NUMBER and node.op in ops:
            if v.external.procedure:
                raise error(f"'{node.op}' cannot be applied to {v.describe()}", node.span,
                            notes=["a procedure is known by its descriptor, which has no offset"])
            return replace(v, num=_arith(node.op, v.num, other.num, node), size=size)
    raise error(f"'{node.op}' cannot combine {a.describe()} and {b.describe()}", node.span,
                notes=["an imported symbol can have a number added or subtracted; the linker can do nothing else"])


def _arith(op: str, x: int, y: int, node: Binary) -> int:
    if op == "+":
        r = x + y
    elif op == "-":
        r = x - y
    elif op == "*":
        r = x * y
    elif op in ("/", "MOD"):
        if y == 0:
            raise error("division by zero", node.right.span)
        r = x // y if op == "/" else x - (x // y) * y  # rounds toward minus infinity, as GENIX
    elif op == "AND":
        r = x & y
    elif op == "OR":
        r = x | y
    elif op == "XOR":
        r = x ^ y
    elif op in ("SHL", "SHR"):
        if y < 0:
            raise error(f"negative shift count {y}", node.right.span)
        r = (x << y) if op == "SHL" else ((x & 0xFFFFFFFF) >> y)
    else:
        raise AssertionError(op)
    return to_signed32(r)
