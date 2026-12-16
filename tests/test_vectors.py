"""Assemble every test vector of the specification and compare the bytes.

tests/data/test-vectors.tsv holds the worked examples of National's Instruction Set Reference
Manual (ISR) and the 2021 retyped manual (ISM21). tests/data/test-vectors-embedded.tsv holds
the embedded processors' instructions, worked out from their datasheets. Both are copied from
the ns32k-research specification (docs/sources.md).
"""
from pathlib import Path

import pytest

from panasm.assembler import Assembler
from panasm.diagnostics import DiagnosticSink, render

DATA_DIRPATH = Path(__file__).parent / "data"

# The labels in the worked examples, as offsets from the instruction that uses them, read from
# the printed bytes. The test still checks that the assembler sizes and encodes them.
LABEL_OFFSETS = {"LOOP": None, "ERROR": -154, "CALC": 16}
LABEL_OFFSETS_BY_SOURCE = {"ACBB -1, R0, LOOP": -3, "BLO LOOP": -154}
SKIP = {
    "CXP OUTSIDE": "needs .import, which flat binaries do not have",
}
DEFAULT_SETS = ["32016", "32016+32381", "32532"]


def load(filename):
    lines = [l for l in (DATA_DIRPATH / filename).read_text(encoding="utf-8").splitlines() if l and not l.startswith("#")]
    header = lines[0].split("\t")
    return [dict(zip(header, line.split("\t"))) for line in lines[1:]]


def assemble(source: str, cpu: str):
    sink = DiagnosticSink()
    lines = [".org H'1000"]
    for name in ("LOOP", "ERROR", "CALC"):
        if name in source.split()[-1:] or f" {name}" in source:
            offset = LABEL_OFFSETS_BY_SOURCE.get(source, LABEL_OFFSETS[name])
            lines.append(f"{name}: .equ *{offset:+d}")
    lines.append(source)
    result = Assembler(cpu, sink=sink, errata=False).assemble_text("\n".join(lines), "vector")
    return result, sink


def vector_rows():
    for row in load("test-vectors.tsv"):
        if row["status"] == "vector":
            yield pytest.param(row, DEFAULT_SETS, id=row["source"])
    for row in load("test-vectors-embedded.tsv"):
        yield pytest.param(row, [row["cpu"]], id=f"{row['source']} [{row['cpu']}, {row['status']}]")


@pytest.mark.parametrize("row,sets", list(vector_rows()))
def test_vector(row, sets):
    source = row["source"]
    if source in SKIP:
        pytest.skip(SKIP[source])
    expected = bytes.fromhex(row["hex"])
    if row.get("status") == "undefined":
        result, sink = assemble(source, sets[0])
        assert result is None, f"{source} assembled under {sets[0]}, but must not"
        return
    failures = []
    for cpu in sets:  # the smallest processor set that has the instruction
        result, sink = assemble(source, cpu)
        if result is not None:
            assert result.image == expected, (
                f"{source}: got {result.image.hex(' ').upper()}, expected {row['hex']}")
            return
        failures.append(f"[{cpu}]\n" + "\n".join(render(d) for d in sink.diagnostics))
    pytest.fail(f"{source} did not assemble:\n" + "\n".join(failures))
