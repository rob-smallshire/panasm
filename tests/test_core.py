"""The C core on its own, and the standalone program, which must agree with the package."""
import os
import random
import re
import struct
import subprocess
import sys
from pathlib import Path

import pytest

from corelib import CORE_DIRPATH, C_FLAGS, Run, can_load_library, compiler
from panasm import __version__, isa
from panasm.assembler import Assembler
from panasm.diagnostics import DiagnosticSink

EXAMPLES_DIRPATH = CORE_DIRPATH.parent / "examples"
needs_library = pytest.mark.skipif(not can_load_library(), reason="no C compiler makes libraries for this Python")


def test_the_instruction_table_is_up_to_date():
    subprocess.run([sys.executable, str(CORE_DIRPATH / "gentab.py"), "--check"], check=True)


@needs_library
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


@needs_library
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


def damaged_programs(seed, count):
    """Real programs with a few tokens replaced, inserted and deleted."""
    rng = random.Random(seed)
    pattern = re.compile(r"[A-Za-z_.%][\w.%]*|'[^'\n]*'|\d+|\s+|.")
    programs = [p.read_text("latin-1").split("\n") for p in sorted(EXAMPLES_DIRPATH.glob("*.s"))]
    tokens = [t for program in programs for line in program for t in pattern.findall(line)]
    for _ in range(count):
        program = rng.choice(programs)
        start = rng.randrange(max(1, len(program) - 40))
        lines = [pattern.findall(line) or [""] for line in program[start:start + 40]]
        for _ in range(rng.randint(1, 5)):
            line = rng.choice(lines)
            line[rng.randrange(len(line))] = rng.choice(["", rng.choice(tokens), rng.choice(tokens) + rng.choice(tokens)])
        yield "\n".join("".join(line) for line in lines), rng.choice(list(isa.PROCESSOR_SETS)), rng.random() < 0.5


@needs_library
@pytest.mark.parametrize("seed", range(4))
def test_damaged_programs_are_survived(seed):
    """Both ways into the core give the same, and all memory is given back."""
    for text, cpu, object_format in damaged_programs(seed, 100):
        run = Run(text.encode("latin-1"), cpu=cpu, object_format=object_format, include=lambda name, wanted: (False, "", b""))
        assert not run.live, "memory was not freed"
        sink = DiagnosticSink()
        result = Assembler(cpu, sink=sink, output_format="aof" if object_format else "binary").assemble_text(text)
        assert run.ok == (result is not None)
        assert [d[1] for d in run.diagnostics] == [d.message for d in sink.diagnostics]
        assert result is None or run.image == result.image


# --- the standalone program ------------------------------------------------------------------

@pytest.fixture(scope="session")
def program_filepath(tmp_path_factory):
    """The program that PANASM_PROGRAM names, as CI does to test the one it will publish, or else a new one."""
    if os.environ.get("PANASM_PROGRAM"):
        return Path(os.environ["PANASM_PROGRAM"]).resolve(strict=True)
    if compiler() is None:
        pytest.skip("there is no C compiler")
    filepath = tmp_path_factory.mktemp("standalone") / ("panasm-c.exe" if os.name == "nt" else "panasm-c")
    subprocess.run([compiler(), *C_FLAGS, "-O1", "-o", str(filepath), *map(str, sorted(CORE_DIRPATH.glob("*.c")))],
                   check=True)
    return filepath


@pytest.fixture
def standalone(program_filepath, tmp_path):
    return lambda *args: subprocess.run([str(program_filepath), *args], capture_output=True, text=True, cwd=tmp_path)


@pytest.mark.parametrize("source_filepath", sorted(EXAMPLES_DIRPATH.glob("*.s")), ids=lambda p: p.name)
def test_the_program_makes_the_same_files_as_the_package(source_filepath, standalone, tmp_path):
    object_format = ".import" in source_filepath.read_text("latin-1")
    done = standalone(*["-aof"] * object_format, "-o", "out", str(source_filepath))
    assert done.returncode == 0, done.stderr
    result = Assembler(sink=DiagnosticSink(), output_format="aof" if object_format else "binary").assemble_file(source_filepath)
    made = (tmp_path / "out").read_bytes()
    assert made == result.image  # and so both record the same version in an object


def test_the_program_reports_errors(standalone, tmp_path):
    (tmp_path / "inc.s").write_text("five: .equ 5\n")
    (tmp_path / "t.s").write_text(".include 'inc.s'\nMOVD five + extra, R0\n")
    done = standalone("-v", "-load", "0x1000", "-D", "extra=0x10", "-o", "t.bin", "t.s")
    assert done.returncode == 0 and "load address 0x1000, execution address 0x1000" in done.stderr
    assert (tmp_path / "t.bin").read_bytes() == bytes.fromhex("17A000000015")
    done = standalone("-load", "0x1000", "-o", "u.bin", "t.s")
    assert done.returncode == 1 and not (tmp_path / "u.bin").exists()
    assert done.stderr.splitlines()[0] == "t.s:2:13: error: undefined symbol 'extra'"
    done = standalone("-o", "u.bin")
    assert done.returncode == 2 and done.stderr.startswith(f"panasm {__version__}\nusage: ")


def test_the_program_needs_a_load_address(standalone, tmp_path):
    (tmp_path / "t.s").write_text("NOP\n")
    done = standalone("-o", "t.bin", "t.s")
    assert done.returncode == 1 and "no load address" in done.stderr and "use -load" in done.stderr
    assert not (tmp_path / "t.bin").exists()


def test_the_program_names_a_module_after_its_source(standalone, tmp_path):
    info = f"panasm {__version__}".encode()
    (tmp_path / "sub.dir").mkdir()
    for filename, name in [("hello.s", b"hello"), ("my-file.s", b"my-file"), ("sub.dir/hello.s", b"hello"),
                           ("hello-s", b"hello"), ("$.source.hello-s", b"hello")]:  # the last two as on Panos
        (tmp_path / filename).write_text("NOP\n")
        assert standalone("-aof", "-o", "out", filename).returncode == 0
        assert bytes([len(name)]) + name + b"\x00" + bytes([len(info)]) + info in (tmp_path / "out").read_bytes()


def test_the_program_looks_for_includes_beside_the_source(standalone, tmp_path):
    (tmp_path / "sub.dir").mkdir()
    for filename, wanted, found in [("t.s", "a.s", "a.s"), ("sub.dir/t.s", "b.s", "sub.dir/b.s"),
                                    ("$.source.t-s", "c-s", "$.source.c-s"),
                                    ("$.source.t-s", "sub/d.inc", "$.source.sub.d-inc")]:
        (tmp_path / found).write_text("NOP\n")
        (tmp_path / filename).write_text(f".org 0\n.include '{wanted}'\n")
        done = standalone("-o", "out", filename)
        assert done.returncode == 0, done.stderr


def test_a_compiler_is_found_in_ci():
    """Without one these tests are skipped, which must not pass unnoticed."""
    if os.environ.get("CI"):
        assert compiler() is not None
