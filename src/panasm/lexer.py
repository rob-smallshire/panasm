"""Splits one source line into tokens.

Lexical rules (docs/syntax.md, "Tokens"):

- `;` starts a comment that runs to the end of the line.
- Symbols start with a letter, `_`, `.` or `%`, and continue with those or digits. Any length.
- Numbers are decimal, or carry National's radix prefix and quote: `H'1F`, `X'1F`, `B'101`,
  `O'17`, `Q'17`, `D'99`. `0x1F`, `0b101` and `0o17` are accepted as extensions, and `_` may
  separate digits in any number.
- `F'` and `L'` with 8 or 16 hex digits are exact float bit patterns. `1.5` and `2.0E-3` are
  floating-point constants.
- Character constants are quoted with `'` or `"`; a doubled quote stands for itself.
"""
from __future__ import annotations

import enum
import re
from dataclasses import dataclass

from panasm.diagnostics import SourceFile, Span, error


class T(enum.Enum):
    IDENT = "identifier"
    NUMBER = "number"
    FLOAT = "floating-point constant"
    FLOATBITS = "float bit pattern"
    STRING = "character constant"
    PUNCT = "punctuation"
    END = "end of line"


@dataclass(frozen=True)
class Token:
    kind: T
    text: str
    span: Span
    value: object = None  # int for NUMBER, float for FLOAT, (length, bits) for FLOATBITS, str for STRING

    def is_punct(self, chars: str) -> bool:
        return self.kind is T.PUNCT and self.text == chars

    def is_word(self, *words: str) -> bool:
        return self.kind is T.IDENT and self.text.upper() in words

    def describe(self) -> str:
        if self.kind is T.END:
            return "end of line"
        return f"'{self.text}'"


RADIXES = {"H": 16, "X": 16, "B": 2, "O": 8, "Q": 8, "D": 10}
_IDENT_START = re.compile(r"[A-Za-z_.%]")
_IDENT = re.compile(r"[A-Za-z_.%][A-Za-z0-9_.%]*")
_RADIX = re.compile(r"([HXBOQDhxboqd])'([0-9A-Za-z_]*)")
_FLOATBITS = re.compile(r"([FLfl])'([0-9A-Za-z_]*)")
_C_PREFIX = re.compile(r"0([xXbBoO])([0-9A-Za-z_]*)")
_FLOAT = re.compile(r"[0-9][0-9_]*(\.[0-9][0-9_]*([Ee][+-]?[0-9]+)?|[Ee][+-]?[0-9]+)")
_DECIMAL = re.compile(r"[0-9][0-9A-Za-z_]*")
# The only directives with an = in them: .import name = 'external name'.
ALIAS_DIRECTIVES = {".IMPORT", ".IMPORTP", ".EXPORT", ".EXPORTP", ".COMM"}
_PUNCT = set("()[],:+-*/@")
_DIGITS = {2: "01", 8: "01234567", 10: "0123456789", 16: "0123456789ABCDEF"}


def to_signed32(value: int) -> int:
    value &= 0xFFFFFFFF
    return value - (1 << 32) if value & 0x80000000 else value


def _parse_digits(digits: str, radix: int, span: Span, what: str) -> int:
    clean = digits.replace("_", "")
    if not clean:
        raise error(f"{what} has no digits", span, "expected digits after the prefix")
    if digits.startswith("_") or digits.endswith("_") or "__" in digits:
        raise error("misplaced '_' in a number", span, "'_' may only separate digits")
    bad = [c for c in clean.upper() if c not in _DIGITS[radix]]
    if bad:
        raise error(f"invalid digit '{bad[0]}' in {what}", span,
                    f"not a base-{radix} digit",
                    help=None if radix != 10 else "hexadecimal constants are written H'1F (or 0x1F)")
    return int(clean, radix)


def tokenize(source: SourceFile, line_number: int) -> list[Token]:
    """Tokens of one line, ending with an END token. Raises AssemblyError on a lexical error."""
    text = source.line_text(line_number)
    tokens: list[Token] = []
    pos, n = 0, len(text)

    def span(a, b):
        return Span(source, line_number, a, b)

    while pos < n:
        ch = text[pos]
        if ch in " \t\f\r":
            pos += 1
            continue
        if ch == ";":
            break
        start = pos
        # Radix-prefixed numbers and float bit patterns: a single letter and a quote.
        m = _RADIX.match(text, pos) if pos + 1 < n and text[pos + 1] == "'" else None
        if m and not (pos > 0 and (text[pos - 1].isalnum() or text[pos - 1] in "_.%")):
            radix = RADIXES[m.group(1).upper()]
            value = _parse_digits(m.group(2), radix, span(start, m.end()), f"{m.group(1).upper()}' constant")
            if value >= 1 << 32:
                raise error("constant does not fit in 32 bits", span(start, m.end()))
            if radix != 10:
                value = to_signed32(value)  # a 32-bit pattern: H'FFFFFFFF is -1
            tokens.append(Token(T.NUMBER, m.group(0), span(start, m.end()), value))
            pos = m.end()
            continue
        m = _FLOATBITS.match(text, pos) if pos + 1 < n and text[pos + 1] == "'" else None
        if m and not (pos > 0 and (text[pos - 1].isalnum() or text[pos - 1] in "_.%")):
            length = 4 if m.group(1).upper() == "F" else 8
            sp = span(start, m.end())
            bits = _parse_digits(m.group(2), 16, sp, f"{m.group(1).upper()}' float pattern")
            ndigits = len(m.group(2).replace("_", ""))
            if ndigits != 2 * length:
                raise error(f"{m.group(1).upper()}' needs exactly {2 * length} hex digits, not {ndigits}", sp,
                            help="F' gives a 32-bit float's bit pattern, L' a 64-bit one's")
            tokens.append(Token(T.FLOATBITS, m.group(0), sp, (length, bits)))
            pos = m.end()
            continue
        if _IDENT_START.match(ch):
            m = _IDENT.match(text, pos)
            tokens.append(Token(T.IDENT, m.group(0), span(start, m.end())))
            pos = m.end()
            continue
        if "0" <= ch <= "9":  # not isdigit(), which accepts a superscript 2
            m = _C_PREFIX.match(text, pos)
            if m:
                radix = {"X": 16, "B": 2, "O": 8}[m.group(1).upper()]
                sp = span(start, m.end())
                value = _parse_digits(m.group(2), radix, sp, f"0{m.group(1).lower()} constant")
                if value >= 1 << 32:
                    raise error("constant does not fit in 32 bits", sp)
                tokens.append(Token(T.NUMBER, m.group(0), sp, to_signed32(value)))
                pos = m.end()
                continue
            m = _FLOAT.match(text, pos)
            if m:
                sp = span(start, m.end())
                tokens.append(Token(T.FLOAT, m.group(0), sp, float(m.group(0).replace("_", ""))))
                pos = m.end()
                continue
            m = _DECIMAL.match(text, pos)
            sp = span(start, m.end())
            value = _parse_digits(m.group(0), 10, sp, "decimal constant")
            if value >= 1 << 32:
                raise error("constant does not fit in 32 bits", sp)
            tokens.append(Token(T.NUMBER, m.group(0), sp, value))
            pos = m.end()
            continue
        if ch in "'\"":
            quote, pos = ch, pos + 1
            chars = []
            while True:
                if pos >= n:
                    raise error("unterminated character constant", span(start, n),
                                f"no closing {quote}",
                                help=f"a {quote} inside the constant is written twice: {quote}{quote}")
                if text[pos] == quote:
                    if pos + 1 < n and text[pos + 1] == quote:
                        chars.append(quote)
                        pos += 2
                        continue
                    pos += 1
                    break
                chars.append(text[pos])
                pos += 1
            tokens.append(Token(T.STRING, text[start:pos], span(start, pos), "".join(chars)))
            continue
        if ch == ":" and pos + 1 < n and text[pos + 1] == ":":
            tokens.append(Token(T.PUNCT, "::", span(start, pos + 2)))
            pos += 2
            continue
        if ch in _PUNCT:
            tokens.append(Token(T.PUNCT, ch, span(start, pos + 1)))
            pos += 1
            continue
        hint = None
        if ch == "#":
            hint = "comments start with ';'. An immediate needs no prefix: write MOVD 5, R0"
        elif ch == "$":
            hint = "the location counter is '*'; an immediate needs no prefix"
        elif ch == "=" and any(t.kind is T.IDENT and t.text.upper() in ALIAS_DIRECTIVES for t in tokens):
            tokens.append(Token(T.PUNCT, ch, span(start, pos + 1)))
            pos += 1
            continue
        elif ch == "=":
            hint = ("an immediate needs no prefix in National's syntax: write MOVD 5, R0 (Acorn's "
                    "assembler wrote =5); a symbol is bound with name: .equ value")
        elif ch == "&":
            hint = "hexadecimal constants are written H'1F (or 0x1F); bitwise AND is the word AND"
        elif ch in "|^~<>!":
            hint = "operators are written as words: AND, OR, XOR, COM, NOT, SHL, SHR, MOD"
        raise error(f"unexpected character '{ch}'", span(start, start + 1), help=hint)
    tokens.append(Token(T.END, "", span(n, n + 1)))
    return tokens
