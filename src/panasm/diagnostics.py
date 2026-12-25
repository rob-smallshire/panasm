"""Source locations and diagnostics.

Every message can point at the exact text it is about, with a Span. Diagnostics are collected, so
that one run reports as many independent problems as it can, and are rendered in the style of modern compilers:

    error: unknown mnemonic 'MOVZ'
      --> hello.s:12:9
       |
    12 |         MOVZ R0, R1
       |         ^^^^ not an instruction or directive
       |
       = help: did you mean 'MOVZBW', 'MOVZBD' or 'MOVZWD'?
"""
from __future__ import annotations

import enum
import re
from dataclasses import dataclass, field
from pathlib import Path


@dataclass(frozen=True, eq=False)
class SourceFile:
    """One source text. `display_name` is how messages name it; `include_span` is the
    `.include` directive that brought it in, if any."""

    display_name: str
    text: str
    filepath: Path | None = None
    include_span: Span | None = None

    def __post_init__(self):
        # Not splitlines(), which would also split at a form feed, and at the byte 85 of a UTF-8 character.
        lines = re.split(r"\r\n|\r|\n", self.text)
        object.__setattr__(self, "lines", lines if lines[-1] else lines[:-1])

    def line_text(self, line: int) -> str:
        return self.lines[line - 1] if 0 < line <= len(self.lines) else ""


@dataclass(frozen=True)
class Span:
    """A run of characters on one line: columns are 0-based, end exclusive."""

    source: SourceFile
    line: int
    start: int
    end: int

    def to(self, other: Span) -> Span:
        """The span from the start of this one to the end of `other`, on the same line."""
        if other.source is not self.source or other.line != self.line:
            return self
        return Span(self.source, self.line, min(self.start, other.start), max(self.end, other.end))

    @property
    def text(self) -> str:
        return self.source.line_text(self.line)[self.start:self.end]

    def __str__(self) -> str:
        return f"{self.source.display_name}:{self.line}:{self.start + 1}"


class Severity(enum.Enum):
    ERROR = "error"
    WARNING = "warning"
    NOTE = "note"


@dataclass
class Diagnostic:
    severity: Severity
    message: str
    span: Span | None = None
    label: str = ""  # shown under the caret line
    notes: list[str] = field(default_factory=list)
    help: str | None = None
    related: list[tuple[Span, str]] = field(default_factory=list)  # secondary locations

    def with_note(self, note: str) -> Diagnostic:
        self.notes.append(note)
        return self


class DiagnosticSink:
    """Collects diagnostics, and holds the options that decide how the assembler reports them. With `muted`,
    it discards them instead, and a failed assembly shows only in its result, None."""

    def __init__(self, max_errors: int = 50, warnings_as_errors: bool = False, muted: bool = False):
        self.diagnostics: list[Diagnostic] = []
        self.max_errors = max_errors
        self.warnings_as_errors = warnings_as_errors
        self.muted = muted

    @property
    def error_count(self) -> int:
        return sum(1 for d in self.diagnostics if d.severity is Severity.ERROR)

    @property
    def warning_count(self) -> int:
        return sum(1 for d in self.diagnostics if d.severity is Severity.WARNING)

    def extend(self, diagnostics: list[Diagnostic]) -> None:
        """Take what the assembler reported, which has already applied the options."""
        if not self.muted:
            self.diagnostics.extend(diagnostics)

    def error(self, message: str, span: Span | None = None, label: str = "", **kwargs) -> None:
        self.extend([Diagnostic(Severity.ERROR, message, span, label, **kwargs)])

    def warning(self, message: str, span: Span | None = None, label: str = "", **kwargs) -> None:
        diagnostic = Diagnostic(Severity.WARNING, message, span, label, **kwargs)
        if self.warnings_as_errors:
            diagnostic.severity = Severity.ERROR
            diagnostic.notes.append("warnings are treated as errors (--warnings-as-errors)")
        self.extend([diagnostic])


# --- rendering ------------------------------------------------------------------------------

_STYLES = {
    Severity.ERROR: dict(fg="red", bold=True),
    Severity.WARNING: dict(fg="yellow", bold=True),
    Severity.NOTE: dict(fg="cyan", bold=True),
}


def render(diagnostic: Diagnostic, color: bool = False) -> str:
    """Render one diagnostic as text, optionally with ANSI colour."""
    import click

    def style(text, **kw):
        return click.style(text, **kw) if color else text

    sev = diagnostic.severity
    out = [style(sev.value, **_STYLES[sev]) + style(f": {diagnostic.message}", bold=True)]
    span = diagnostic.span
    gutter = " "
    if span is not None:
        gutter = " " * len(str(span.line))
        bar = style(f"{gutter} |", fg="blue", bold=True)
        out.append(f"{gutter}{style('-->', fg='blue', bold=True)} {span}")
        out.append(bar)
        out.extend(_snippet(span, diagnostic.label, sev, style, gutter))
        for rspan, rlabel in diagnostic.related:
            if rspan.source is span.source:
                out.append(bar)
                out.extend(_snippet(rspan, rlabel, Severity.NOTE, style, gutter, marker="-"))
            else:
                out.append(f"{gutter}{style('-->', fg='blue', bold=True)} {rspan}")
                out.extend(_snippet(rspan, rlabel, Severity.NOTE, style, gutter, marker="-"))
        include = span.source.include_span
        while include is not None:
            out.append(f"{gutter}{style(' =', fg='blue', bold=True)} note: included from {include}")
            include = include.source.include_span
    if diagnostic.notes or diagnostic.help:
        if span is not None:
            out.append(style(f"{gutter} |", fg="blue", bold=True))
        for note in diagnostic.notes:
            out.append(f"{gutter}{style(' =', fg='blue', bold=True)} {style('note', bold=True)}: {note}")
        if diagnostic.help:
            out.append(f"{gutter}{style(' =', fg='blue', bold=True)} {style('help', bold=True)}: {diagnostic.help}")
    return "\n".join(out)


def _snippet(span: Span, label: str, sev: Severity, style, gutter: str, marker: str = "^") -> list[str]:
    text = span.source.line_text(span.line).expandtabs(8)
    raw = span.source.line_text(span.line)
    # Map the columns through tab expansion so that the carets line up.
    start = len(raw[:span.start].expandtabs(8))
    end = len(raw[:span.end].expandtabs(8))
    width = max(1, end - start)
    num = style(f"{span.line}", fg="blue", bold=True)
    bar = style("|", fg="blue", bold=True)
    carets = style(marker * width + (f" {label}" if label else ""), **_STYLES[sev])
    return [f"{num} {bar} {text}", f"{gutter} {bar} {' ' * start}{carets}"]


def render_summary(sink: DiagnosticSink, color: bool = False) -> str | None:
    import click

    errors, warnings = sink.error_count, sink.warning_count
    if not errors and not warnings:
        return None
    parts = []
    if errors:
        parts.append(f"{errors} error{'s' if errors != 1 else ''}")
    if warnings:
        parts.append(f"{warnings} warning{'s' if warnings != 1 else ''}")
    text = " and ".join(parts)
    if errors:
        return (click.style("error", fg="red", bold=True) if color else "error") + f": assembly failed with {text}"
    return (click.style("warning", fg="yellow", bold=True) if color else "warning") + f": {text}"
