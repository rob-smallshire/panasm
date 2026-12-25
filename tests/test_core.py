"""The C core on its own: what the comparison with the Python assembler (conftest.py) doesn't reach."""
import os
import random
import re
import struct
import subprocess
import sys
from pathlib import Path

import pytest

from corelib import CORE_DIRPATH, C_FLAGS, Run, compiler, library
from panasm import isa
from panasm.assembler import Assembler
from panasm.diagnostics import DiagnosticSink

EXAMPLES_DIRPATH = CORE_DIRPATH.parent / "examples"
needs_compiler = pytest.mark.skipif(compiler() is None, reason="there is no C compiler")


def test_the_instruction_table_is_up_to_date():
    subprocess.run([sys.executable, str(CORE_DIRPATH / "gentab.py"), "--check"], check=True)


@needs_compiler
def test_floating_point_constants_round_as_in_python():
    rng = random.Random(1)
    lines, expected = [], []
    for _ in range(1500):
        x = abs(struct.unpack("<d", rng.randbytes(8))[0])
        y = rng.uniform(0, 100) * 2.0 ** rng.randint(-60, 60)
        text = f"{rng.randrange(10 ** rng.randint(1, 25))}.{rng.randrange(10 ** 9)}E{rng.randint(-345, 300)}"
        if x == x and x != float("inf"):
            lines.append(f".long {literal(x)}")
            expected.append(struct.pack("<d", x))
        lines.append(f".long {text}")
        expected.append(struct.pack("<d", float(text)))
        lines.append(f".float {literal(y)}")
        expected.append(struct.pack("<f", y))
        lines.append(f".long {literal(y)} / 3.7 - {literal(y)}")
        expected.append(struct.pack("<d", y / 3.7 - y))
    run = Run("\n".join(lines).encode())
    assert run.ok, run.diagnostics[:1]
    assert [(text, data) for text, (_, _, data) in zip(lines, run.listing)] == list(zip(lines, expected))


def literal(x: float) -> str:
    text = repr(x).upper()
    return text if "." in text or "E" in text else text + ".0"


@needs_compiler
@pytest.mark.parametrize("text, object_format", [
    ((EXAMPLES_DIRPATH / "panos-hello.s").read_bytes(), True),
    (b"a: .byte 1, 2\n.include 'x'\nMOVD nosuch, R0\n.equ\nq: q: .double L'0\n" * 5, False),
])
def test_running_out_of_memory_is_an_ordinary_error(text, object_format):
    settings = {"object_format": object_format, "include": lambda name, wanted: (False, "here", b"")}
    allocations = Run(text, **settings).allocations
    assert allocations > 10
    for limit in range(2, allocations + 1):  # the first is for the state itself, without which nothing can be said
        run = Run(text, limit=limit, **settings)
        assert not run.ok and run.diagnostics[-1][1] == "out of memory"
        assert not run.live, "memory was not freed"


@needs_compiler
@pytest.mark.parametrize("seed", range(4))
def test_damaged_programs_get_the_same_messages(seed):
    """Replace, insert and delete a few tokens of real programs. The comparison is made in conftest.py."""
    rng = random.Random(seed)
    pattern = re.compile(r"[A-Za-z_.%][\w.%]*|'[^'\n]*'|\d+|\s+|.")
    programs = [p.read_text("latin-1").split("\n") for p in sorted(EXAMPLES_DIRPATH.glob("*.s"))]
    tokens = [t for program in programs for line in program for t in pattern.findall(line)]
    for _ in range(100):
        program = rng.choice(programs)
        start = rng.randrange(max(1, len(program) - 40))
        lines = [pattern.findall(line) or [""] for line in program[start:start + 40]]
        for _ in range(rng.randint(1, 5)):
            line = rng.choice(lines)
            line[rng.randrange(len(line))] = rng.choice(["", rng.choice(tokens), rng.choice(tokens) + rng.choice(tokens)])
        text = "\n".join("".join(line) for line in lines)
        Assembler(rng.choice(list(isa.PROCESSOR_SETS)), sink=DiagnosticSink(),
                  output_format=rng.choice(["binary", "aof"])).assemble_text(text)


@needs_compiler
@pytest.mark.skipif(os.name == "nt", reason="the command line is for Panos and Unix paths")
def test_the_command_line(tmp_path):
    program_filepath = tmp_path / "panasm-c"
    subprocess.run([compiler(), *C_FLAGS, "-o", str(program_filepath), *map(str, sorted(CORE_DIRPATH.glob("*.c")))],
                   check=True)
    source_filepath, output_filepath = tmp_path / "t.s", tmp_path / "t.bin"
    (tmp_path / "inc.s").write_text("five: .equ 5\n")
    source_filepath.write_text(".include 'inc.s'\nMOVD five + extra, R0\n")
    command = [str(program_filepath), "-D", "extra=0x10", "-o", str(output_filepath), str(source_filepath)]
    subprocess.run(command, check=True)
    assert output_filepath.read_bytes() == bytes.fromhex("17A000000015")
    done = subprocess.run(command[:1] + command[3:], capture_output=True, text=True)
    assert done.returncode == 1
    assert done.stderr.splitlines()[0] == f"{source_filepath}:2:13: error: undefined symbol 'extra'"
    assert subprocess.run(command[:1], capture_output=True).returncode == 2


@needs_compiler
@pytest.mark.skipif(os.name == "nt", reason="the command line is for Panos and Unix paths")
def test_the_command_line_names_a_module_after_its_source(tmp_path):
    program_filepath = tmp_path / "panasm-c"
    subprocess.run([compiler(), *C_FLAGS, "-o", str(program_filepath), *map(str, sorted(CORE_DIRPATH.glob("*.c")))],
                   check=True)
    for filename in ("hello.s", "hello-s"):
        (tmp_path / filename).write_text("NOP\n")
        subprocess.run([str(program_filepath), "-aof", "-o", "out", filename], check=True, cwd=tmp_path)
        assert b"\x05hello\x00\x06panasm" in (tmp_path / "out").read_bytes()


def test_a_compiler_is_found_in_ci():
    """Without one the comparison is skipped, which must not pass unnoticed."""
    if os.environ.get("CI") and os.name != "nt":
        assert library() is not None
