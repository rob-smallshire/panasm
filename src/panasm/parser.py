"""Statements and operands.

A line is

    [label: ...] [mnemonic-or-directive [operand {, operand}]] [; comment]

Operands are parsed into the syntax classes below. What a bare expression *means* (an
immediate, a program-relative address, a register alias...) is decided later, when it is
evaluated, because a symbol's kind may not be known until its definition is reached.
"""
from __future__ import annotations

from dataclasses import dataclass, field

from panasm import isa
from panasm.diagnostics import AssemblyError, SourceFile, Span, error
from panasm.expr import REGISTER_WORDS, Cursor, Node, Sym, Unary, parse_expression
from panasm.lexer import T, Token, tokenize


# --- statements -----------------------------------------------------------------------------

@dataclass(frozen=True)
class Label:
    name: str
    span: Span
    exported: bool = False  # written name:: ; accepted, and means nothing in a flat binary


@dataclass
class Statement:
    source: SourceFile
    line: int
    labels: list[Label]
    op: Token | None
    operands: list[list[Token]]  # each group ends with an END token
    index: int = 0  # position in the program, set by the assembler

    @property
    def span(self) -> Span:
        text = self.source.line_text(self.line)
        start = len(text) - len(text.lstrip())
        return Span(self.source, self.line, start, len(text.split(";")[0].rstrip()) or start + 1)

    @property
    def op_name(self) -> str:
        return self.op.text.upper() if self.op else ""

    @property
    def operands_span(self) -> Span | None:
        if not self.operands:
            return None
        first, last = self.operands[0][0], self.operands[-1][-2] if len(self.operands[-1]) > 1 else self.operands[-1][0]
        return first.span.to(last.span)


def parse_line(source: SourceFile, line: int) -> Statement | None:
    """Parse one line into a Statement, or None if it is blank or only a comment."""
    tokens = tokenize(source, line)
    cur = Cursor(tokens)
    labels: list[Label] = []
    while cur.tok.kind is T.IDENT and (cur.peek().is_punct(":") or cur.peek().is_punct("::")):
        name_tok, colon = cur.advance(), cur.advance()
        if colon.is_punct(":") and cur.tok.is_punct("-"):
            raise error("the ':-' label form (export and import) is not supported", name_tok.span.to(cur.tok.span),
                        help="panasm produces flat binaries without a link table; use ':' or '::'")
        check_symbol_name(name_tok)
        labels.append(Label(name_tok.text, name_tok.span, colon.is_punct("::")))
    op = None
    if cur.tok.kind is T.IDENT:
        op = cur.advance()
    elif not cur.at_end():
        tok = cur.tok
        raise error(f"expected a label, mnemonic or directive, found {tok.describe()}", tok.span)
    operands = split_operands(tokens[cur.pos:]) if op else []
    if not labels and op is None:
        return None
    return Statement(source, line, labels, op, operands)


def check_symbol_name(tok: Token) -> None:
    word = tok.text.upper()
    if word in isa.RESERVED_WORDS:
        what = "a register name" if word in REGISTER_WORDS or word in isa.PROCREGS else "a reserved word"
        raise error(f"'{tok.text}' is {what} and cannot be used as a symbol", tok.span)


def split_operands(tokens: list[Token]) -> list[list[Token]]:
    """Split a token list at the commas that are not inside parentheses or brackets."""
    end = tokens[-1]
    if not tokens or tokens[0].kind is T.END:
        return []
    groups: list[list[Token]] = [[]]
    depth = 0
    for tok in tokens[:-1]:
        if tok.kind is T.PUNCT and tok.text in "([":
            depth += 1
        elif tok.kind is T.PUNCT and tok.text in ")]":
            depth -= 1
        if tok.is_punct(",") and depth == 0:
            if not groups[-1]:
                raise error("empty operand", tok.span, "expected an operand before this comma")
            groups.append([])
            continue
        groups[-1].append(tok)
    if not groups[-1]:
        raise error("empty operand", end.span, "expected an operand after the last comma")
    result = []
    for group in groups:
        last = group[-1].span
        result.append(group + [Token(T.END, "", Span(last.source, last.line, last.end, last.end + 1))])
    return result


# --- operands -------------------------------------------------------------------------------

@dataclass(frozen=True)
class Operand:
    span: Span


@dataclass(frozen=True)
class RegOp(Operand):
    """R0-R7 or F0-F7."""
    name: str


@dataclass(frozen=True)
class WordOp(Operand):
    """A reserved word standing alone: FP, SP, SB, PC, UPSR, PSR, MOD, PTB0, ..."""
    name: str


@dataclass(frozen=True)
class TosOp(Operand):
    pass


@dataclass(frozen=True)
class ExprOp(Operand):
    """A bare expression: an immediate, a label, a register or mode alias, or an option word."""
    expr: Node

    @property
    def word(self) -> str | None:
        """The identifier, if the expression is a single symbol (option words like U, DA)."""
        return self.expr.name if isinstance(self.expr, Sym) else None

    @property
    def negated_word(self) -> str | None:
        """For '-S': the identifier after a unary minus."""
        e = self.expr
        if isinstance(e, Unary) and e.op == "-" and isinstance(e.operand, Sym):
            return e.operand.name
        return None


@dataclass(frozen=True)
class AbsoluteOp(Operand):
    expr: Node


@dataclass(frozen=True)
class ExternalOp(Operand):
    index: Node
    offset: Node | None


@dataclass(frozen=True)
class RelativeOp(Operand):
    """disp(Rn), disp(FP), disp(SP), disp(SB) or disp(PC)."""
    disp: Node | None
    base: str
    base_span: Span


@dataclass(frozen=True)
class MemRelOp(Operand):
    """disp2(disp1(FP)), with SP or SB."""
    disp2: Node | None
    disp1: Node
    base: str
    base_span: Span


@dataclass(frozen=True)
class SymBaseOp(Operand):
    """disp(symbol): the symbol is a register alias, or an FP/SP/SB mode (memory relative)."""
    disp: Node | None
    base: Node


@dataclass(frozen=True)
class IndexedOp(Operand):
    base: Operand
    index: Token  # a register name or an alias of one
    scale: str  # B, W, D or Q


@dataclass(frozen=True)
class ListOp(Operand):
    """[item, ...]: a register list or a configuration list."""
    items: tuple[Token, ...]


GENERAL_OR_FLOAT = set(isa.GENERAL_REGISTERS + isa.FLOAT_REGISTERS)
BASE_REGISTERS = set(isa.GENERAL_REGISTERS) | {"FP", "SP", "SB", "PC"}
SCALES = {"B", "W", "D", "Q"}


def parse_operand(tokens: list[Token]) -> Operand:
    cur = Cursor(tokens)
    if cur.tok.is_punct("["):
        op = _parse_list(cur)
    else:
        op = _parse_base(cur)
        if cur.tok.is_punct("["):
            op = _parse_index(cur, op)
    if not cur.at_end():
        tok = cur.tok
        hint = None
        if tok.is_punct("(") or tok.is_punct("["):
            hint = "an operand has at most one base in parentheses and one index in brackets"
        raise error(f"unexpected {tok.describe()} in operand", tok.span, "the operand should end before this",
                    help=hint)
    return op


def _parse_list(cur: Cursor) -> ListOp:
    open_tok = cur.advance()
    items = []
    if not cur.tok.is_punct("]"):
        while True:
            tok = cur.tok
            if tok.kind is not T.IDENT:
                raise error(f"expected a name in the list, found {tok.describe()}", tok.span)
            items.append(cur.advance())
            if cur.accept_punct(","):
                continue
            break
    close = cur.expect_punct("]", "to close the list")
    return ListOp(open_tok.span.to(close.span), tuple(items))


def _parse_index(cur: Cursor, base: Operand) -> IndexedOp:
    open_tok = cur.advance()
    reg = cur.tok
    if reg.kind is not T.IDENT:
        raise error(f"expected an index register, found {reg.describe()}", reg.span,
                    help="scaled indexing is written base[Rn:B], with scale B, W, D or Q")
    cur.advance()
    if not cur.accept_punct(":"):
        raise error("expected ':' and a scale after the index register", cur.tok.span,
                    help="scaled indexing is written base[Rn:B], with scale B, W, D or Q")
    scale_tok = cur.tok
    if scale_tok.kind is not T.IDENT or scale_tok.text.upper() not in SCALES:
        raise error(f"expected a scale B, W, D or Q, found {scale_tok.describe()}", scale_tok.span)
    cur.advance()
    close = cur.expect_punct("]", "to close the index")
    if isinstance(base, IndexedOp):
        raise error("an operand can have only one index", open_tok.span.to(close.span))
    return IndexedOp(base.span.to(close.span), base, reg, scale_tok.text.upper())


def _is_word(tok: Token, words) -> bool:
    return tok.kind is T.IDENT and tok.text.upper() in words


def _parse_base(cur: Cursor) -> Operand:
    tok = cur.tok
    nxt = cur.peek()
    ends = nxt.kind is T.END or nxt.is_punct("[")
    if _is_word(tok, GENERAL_OR_FLOAT) and ends:
        cur.advance()
        return RegOp(tok.span, tok.text.upper())
    if tok.is_word("TOS") and ends:
        cur.advance()
        return TosOp(tok.span)
    if tok.kind is T.IDENT and tok.text.upper() in isa.RESERVED_WORDS and tok.text.upper() not in ("EXT",) \
            and ends and tok.text.upper() not in ("COM", "NOT"):
        cur.advance()
        return WordOp(tok.span, tok.text.upper())
    if tok.is_punct("@"):
        cur.advance()
        expr = parse_expression(cur)
        return AbsoluteOp(tok.span.to(expr.span), expr)
    if tok.is_word("EXT") and nxt.is_punct("("):
        cur.advance()
        cur.advance()
        index = parse_expression(cur)
        close = cur.expect_punct(")", "after the link table index")
        offset = None
        span = tok.span.to(close.span)
        if cur.tok.is_punct("+") or cur.tok.is_punct("-"):
            sign = cur.advance()
            offset = parse_expression(cur)
            if sign.text == "-":
                offset = Unary(sign.span.to(offset.span), "-", offset)
            span = span.to(offset.span)
        return ExternalOp(span, index, offset)
    # (Rn) with no displacement, or (disp1(FP)) with no outer displacement.
    if tok.is_punct("("):
        if _is_word(nxt, BASE_REGISTERS) and cur.peek(2).is_punct(")"):
            cur.advance()
            reg = cur.advance()
            close = cur.advance()
            return RelativeOp(tok.span.to(close.span), None, reg.text.upper(), reg.span)
        saved = cur.pos
        try:
            cur.advance()
            inner = parse_expression(cur)
            if cur.tok.is_punct("("):
                op = _parse_parenthesised_base(cur, None, tok.span, inner)
                close = cur.expect_punct(")", "to close the memory-relative operand")
                return MemRelOp(tok.span.to(close.span), None, op.disp1, op.base, op.base_span) \
                    if isinstance(op, MemRelOp) else op
        except AssemblyError:
            pass
        cur.pos = saved
    disp = parse_expression(cur)
    if cur.tok.is_punct("("):
        return _parse_parenthesised_base(cur, disp, disp.span, None)
    return ExprOp(disp.span, disp)


def _parse_parenthesised_base(cur: Cursor, disp: Node | None, start: Span, inner_disp: Node | None) -> Operand:
    """After disp, at '(': (Rn), (FP), (symbol), or (disp1(FP))."""
    open_tok = cur.advance()
    tok = cur.tok
    if inner_disp is not None:
        # We have "(" inner_disp and are at the "(" of the base: the operand is memory relative.
        reg = cur.tok
        if not _is_word(reg, {"FP", "SP", "SB"}):
            raise error(f"memory-relative addressing needs FP, SP or SB, not {reg.describe()}", reg.span)
        cur.advance()
        close = cur.expect_punct(")", "after the base register")
        return MemRelOp(start.to(close.span), None, inner_disp, reg.text.upper(), reg.span)
    if _is_word(tok, BASE_REGISTERS):
        cur.advance()
        close = cur.expect_punct(")", "after the base register")
        return RelativeOp(start.to(close.span), disp, tok.text.upper(), tok.span)
    if _is_word(tok, isa.FLOAT_REGISTERS):
        raise error(f"{tok.text.upper()} cannot be a base register", tok.span,
                    help="register-relative addressing uses R0-R7")
    if _is_word(tok, {"TOS"}):
        raise error("TOS cannot be a base register", tok.span, help="write 0(SP) for the top of the stack's address")
    inner = parse_expression(cur)
    if cur.tok.is_punct(")"):
        close = cur.advance()
        return SymBaseOp(start.to(close.span), disp, inner)
    if cur.tok.is_punct("("):
        cur.advance()
        reg = cur.tok
        if not _is_word(reg, {"FP", "SP", "SB"}):
            raise error(f"memory-relative addressing needs FP, SP or SB, not {reg.describe()}", reg.span,
                        help="the forms are disp2(disp1(FP)), disp2(disp1(SP)) and disp2(disp1(SB))")
        cur.advance()
        cur.expect_punct(")", "after the base register")
        close = cur.expect_punct(")", "to close the memory-relative operand")
        return MemRelOp(start.to(close.span), disp, inner, reg.text.upper(), reg.span)
    raise error(f"expected ')' or a base register, found {cur.tok.describe()}", cur.tok.span)
