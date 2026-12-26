"""Object modules in Acorn Object Format: areas, the link table, relocation and diagnostics.

The objects are read back by the small decoder below, which shares no code with the writer. That Panos's
own linker accepts such objects, and that the programs run, was checked by hand: see docs/sources.md."""
from dataclasses import dataclass, field
from pathlib import Path

import pytest
from click.testing import CliRunner

from panasm.assembler import Assembler
from panasm.cli import main
from panasm.diagnostics import DiagnosticSink, Severity, render
from panasm.output import format_listing

EXAMPLES_DIRPATH = Path(__file__).parent.parent / "examples"


# --- an independent reader ------------------------------------------------------------------

@dataclass
class Read:
    name: str = ""
    time: str = ""
    order: str = ""  # the commands' codes, in order
    entry: int | None = None
    handler: int | None = None
    sb: tuple | None = None
    symbols: dict = field(default_factory=dict)  # name: (type, offset, area)
    links: dict = field(default_factory=dict)  # index: (mode, offset, area, module, name)
    areas: list = field(default_factory=list)  # (flags, log2 alignment, size, name)
    data: dict = field(default_factory=dict)  # area: bytearray, with None for bytes never stored
    relocs: dict = field(default_factory=dict)  # (area, offset): as links


class Reader:
    def __init__(self, data: bytes):
        self.data, self.pos = data, 0

    def take(self, n):
        self.pos += n
        assert self.pos <= len(self.data)
        return self.data[self.pos - n:self.pos]

    def byte(self):
        return self.take(1)[0]

    def disp(self, signed=False):
        first = self.byte()
        if first == 0xE0:
            value, bits = int.from_bytes(self.take(4), "little"), 32
        elif first < 0x80:
            value, bits = first, 7
        elif first < 0xC0:
            value, bits = int.from_bytes(bytes([first & 0x3F]) + self.take(1), "big"), 14
        else:
            assert first < 0xE0
            value, bits = int.from_bytes(bytes([first & 0x1F]) + self.take(3), "big"), 29
        return value - (1 << bits) if signed and value >> (bits - 1) else value

    def text(self):
        return self.take(self.byte()).decode("ascii")

    def reference(self):
        mode = self.byte()
        offset = self.disp(signed=True) if mode != 4 else None
        area = self.disp() if mode == 1 else None
        module, name = (self.text(), self.text()) if mode in (3, 4) else (None, None)
        return mode, offset, area, module, name


def read(data: bytes) -> Read:
    r, out = Reader(data), Read()
    assert r.take(6) == b"\x01PbE2\x03"
    assert r.disp() == len(data)
    out.name, out.time, _ = r.text(), r.text(), r.text()
    area = offset = None
    while True:
        code = r.byte()
        out.order += chr(ord("a") + code)
        if code == 2:
            assert r.pos == len(data)
            return out
        if code == 4:
            out.areas.append((int.from_bytes(r.take(4), "little"), r.disp(), r.disp(), r.text()))
            out.data[len(out.areas)] = [None] * out.areas[-1][2]
        elif code == 5:
            kind, value = r.byte(), r.disp(signed=True)
            where = r.disp() if kind == 1 else None
            out.symbols[r.text()] = (kind, value, where)
        elif code == 6:
            area, offset = r.disp(), r.disp()
        elif code in (7, 8):
            count = r.disp() if code == 8 else 1
            block = r.take(r.disp()) * count
            out.data[area][offset:offset + len(block)] = block
            offset += len(block)
            assert offset <= out.areas[area - 1][2]
        elif code == 9:
            index = r.disp(signed=True)
            assert index not in out.links
            out.links[index] = r.reference()
        elif code == 11:
            out.relocs[area, offset] = r.reference()
            offset += 4
        elif code == 15:
            assert r.byte() == 1
            out.sb = (r.disp(), r.disp(signed=True))
        elif code == 16:
            out.entry = r.disp()
        elif code == 17:
            out.handler = r.disp()
        else:
            raise AssertionError(f"command {code}")


def asm(text, **kwargs):
    sink = DiagnosticSink()
    return Assembler(sink=sink, output_format="aof", **kwargs).assemble_text(text, "test.s"), sink


def ok(text, **kwargs) -> Read:
    result, sink = asm(text, **kwargs)
    assert result is not None, "\n".join(render(d) for d in sink.diagnostics)
    return read(result.image)


def code_of(module: Read) -> str:
    (n,) = [i for i, a in enumerate(module.areas, 1) if a[0] & 8]
    return bytes(module.data[n]).hex(" ").upper()


def area_of(module: Read, flag: int) -> int:
    (n,) = [i for i, a in enumerate(module.areas, 1) if a[0] & flag]
    return n


def error(text) -> str:
    """The one error a source gives, rendered, which must point at the source."""
    result, sink = asm(text)
    assert result is None, "expected an error"
    (e,) = [d for d in sink.diagnostics if d.severity is Severity.ERROR]
    assert e.span is not None
    return render(e)


# --- the disp -------------------------------------------------------------------------------

@pytest.mark.parametrize("value, encoded", [
    (0, "00"), (127, "7F"), (128, "80 80"), (16383, "BF FF"), (16384, "C0 00 40 00"),
    ((1 << 29) - 1, "DF FF FF FF"), (1 << 29, "E0 00 00 00 20")])
def test_unsigned_disp(value, encoded):
    """An area's length is one."""
    if value:
        image = asm(f".comm big, {value}")[0].image
        assert bytes.fromhex("02" + encoded + "03") + b"big" in image  # after the alignment, before the name
    assert Reader(bytes.fromhex(encoded)).disp() == value


@pytest.mark.parametrize("value, encoded", [
    (63, "3F"), (64, "80 40"), (-64, "40"), (-65, "BF BF"), (8191, "9F FF"), (8192, "C0 00 20 00"),
    (-8193, "DF FF DF FF"), (1 << 28, "E0 00 00 00 10"), (-(1 << 31), "E0 00 00 00 80")])
def test_signed_disp(value, encoded):
    """An exported number is one."""
    image = asm(f"size: .equ {value}\n.export size")[0].image
    assert bytes.fromhex("05 00" + encoded + "04") + b"size" in image
    assert Reader(bytes.fromhex(encoded)).disp(signed=True) == value


# --- code and the link table ----------------------------------------------------------------

def test_calls_share_one_entry_for_each_procedure():
    m = ok("p: CXP q\nCXP p\nCXP q\nRXP 0\n.importp q")
    assert code_of(m) == "22 00 22 01 22 00 32 00"
    assert m.links == {0: (4, None, None, "", "q"), 1: (5, 0, None, None, None)}


def test_two_names_for_one_import_share_an_entry():
    m = ok("CXP a\nCXP b\n.importp a = 'q', b = 'q'")
    assert code_of(m) == "22 00 22 00" and len(m.links) == 1


def test_imported_data_uses_external_mode():
    m = ok(".import x\nMOVD x, R0\nMOVD x+8, R0\nMOVD x-4, R0\nMOVD x+8[R1:D], R0")
    assert code_of(m) == "17 B0 00 00 17 B0 00 08 17 B0 00 7C 17 F0 B1 00 08"
    assert m.links == {0: (3, 0, None, "", "x")}


def test_static_data_is_sb_relative():
    m = ok("MOVD b, R0\nMOVD b[R1:D], R0\nADDR a, R0\n.static\na: .double 1\nb: .double 2")
    assert code_of(m) == "17 D0 04 17 F0 D1 04 27 D0 00"
    assert not m.links
    assert m.sb == (area_of(m, 8) % 2 + 1, 0)  # the other of the two areas


def test_static_pointer_as_a_base_is_memory_relative():
    assert code_of(ok("MOVD 8(p), R0\n.static\n.double 0\np: .double 0")) == "17 90 04 08"


def test_other_areas_use_one_link_entry_each():
    m = ok("MOVD a, R0\nMOVD b, R0\n.area consts, READONLY\na: .double 1\nb: .double 2")
    assert code_of(m) == "17 B0 00 00 17 B0 00 04"
    assert m.links == {0: (1, 0, 3, None, None)}
    assert m.areas[2][0] & 1


def test_program_data_is_program_relative():
    assert code_of(ok("ADDR s, R0\ns: .byte 'x'")) == "27 D8 03 78"


def test_lxpd_loads_a_descriptor():
    m = ok("p: LXPD p, R0\nLXPD q, TOS\n.importp q")
    assert code_of(m) == "27 B0 00 00 E7 B5 01 00"
    assert (m.links[0][0], m.links[1][0]) == (5, 4)


def test_many_link_entries_grow_the_index():
    names = [f"p{n}" for n in range(70)]
    m = ok("\n".join(f"CXP {n}" for n in names) + "\n.importp " + ", ".join(names))
    assert sorted(m.links) == list(range(70))
    assert code_of(m).endswith("22 3F" + "".join(f" 22 80 {n:02X}" for n in range(64, 70)))


def test_a_large_code_area_keeps_its_offsets():
    m = ok("CXP far\n.blkb 70000\nfar: RXP 0\n.exportp far")
    assert m.symbols["far"] == (2, 70002, None) and m.links[0][:2] == (5, 70002)


# --- areas and their contents ---------------------------------------------------------------

def test_pieces_of_an_area_are_gathered():
    m = ok("NOP\n.static\n.byte 1\n.program\nRET 0\n.static\n.byte 2\n.endseg\nNOP")
    assert code_of(m) == "A2 12 00 A2"
    assert bytes(m.data[2]) == b"\x01\x02"


def test_endseg_returns_through_nested_areas():
    m = ok("NOP\n.static\n.byte 1\n.area x\n.byte 9\n.endseg\n.byte 2\n.endseg\nNOP")
    assert code_of(m) == "A2 A2" and bytes(m.data[2]) == b"\x01\x02" and bytes(m.data[3]) == b"\x09"


def test_relocations():
    m = ok("""
p:      RXP 0
str:    .byte 'x'
        .static
        .byte 1
a:      .double 5, a+4, x-8, str
d:      .descriptor p, q
        .double [2] a
        .import x
        .importp q = 'IO':'Q'
""")
    static, code = m.sb[0], area_of(m, 8)
    assert m.relocs == {
        (static, 5): (1, 5, static, None, None), (static, 9): (3, -8, None, "", "x"),
        (static, 13): (1, 2, code, None, None), (static, 17): (5, 0, None, None, None),
        (static, 21): (4, None, None, "IO", "Q"),
        (static, 25): (1, 1, static, None, None), (static, 29): (1, 1, static, None, None)}
    assert m.data[static][:5] == [1, 5, 0, 0, 0] and set(m.data[static][5:]) == {None}
    assert m.areas[static - 1][0] == 0  # neither PIC nor free of named relocations
    assert static == 1  # areas that name symbols are declared first


def test_a_difference_within_an_area_is_a_number():
    assert code_of(ok("t: .double c - t\nc: NOP")) == "04 00 00 00 A2"


def test_long_runs_of_zeros_are_repeat_stores():
    result, _ = asm(".static\n.byte 1\n.blkb 5000\n.byte 2")
    m = read(result.image)
    assert bytes(m.data[1]) == b"\x01" + bytes(5000) + b"\x02"
    assert len(result.image) < 100


def test_noinit_area_is_not_stored():
    m = ok("NOP\n.area heap, NOINIT\nh: .blkd 1000\n.align 8\n.export h")
    n = area_of(m, 0x40)
    assert m.areas[n - 1][1:3] == (3, 4000) and set(m.data[n]) == {None}
    assert m.symbols["h"] == (1, 0, n)


def test_alignment_is_the_largest_used():
    m = ok("NOP\n.static\n.byte 1\n.align 16\n.byte 2\n.align 2")
    assert m.areas[area_of(m, 8) - 1][1] == 2
    assert m.areas[m.sb[0] - 1][1:3] == (4, 18)


def test_common_areas():
    m = ok("MOVD v+4, R0\n.comm v, 8, w = 'W', 4\n.static\n.double w")
    commons = {a[3]: a[2] for a in m.areas if a[0] & 0x10}
    assert commons == {"v": 8, "W": 4}
    assert code_of(m) == "17 B0 00 04"


def test_data_only_module_has_no_code_area():
    m = ok(".static\nx: .double 1\n.export x")
    assert not any(a[0] & 8 for a in m.areas) and m.sb is None


# --- the module and its symbols -------------------------------------------------------------

def test_exports():
    m = ok("p: RXP 0\n.static\n.byte 0\nd: .byte 1\nn: .equ -5\n"
           ".export d, n = 'size'\n.exportp _sp = 'sp'\n_sp: .equ p\n.exportp _sp = 'sp'")
    assert m.symbols == {"d": (1, 1, m.sb[0]), "size": (0, -5, None), "sp": (2, 0, None)}


def test_commands_are_in_the_packed_order():
    m = ok("""
h:      RXP 0
go:     CXP h
        CXP q
        MOVD x, R0
        .handler h
        .entry go
        .static
d:      .double x
        .export d
        .exportp go
        .import x
        .importp q
""")
    assert (m.handler, m.entry) == (0, 2)
    letters = {16: "E", 17: "H", 15: "B", 5: "S", 9: "L", 4: "A", 6: "P", 7: "D", 11: "R", 2: "."}
    assert "".join(letters[ord(c) - ord("a")] for c in m.order) == "EHBSSLLLAAPRPD."
    assert list(m.symbols) == ["go", "d"]
    assert next(iter(m.links.values()))[0] == 4  # procedures of other modules come first


def test_module_name():
    assert ok(".module Fred\nNOP").name == "Fred"
    assert ok(".module 'a b'\nNOP").name == "a b"


def test_the_same_source_gives_the_same_object():
    assert asm("NOP")[0].image == asm("NOP")[0].image
    assert ok("NOP").time == ""
    assert ok("NOP", timestamp="2026-12-24 12:00:00").time == "2026-12-24 12:00:00"


def test_imports_may_repeat_and_follow_their_use():
    assert len(ok("CXP q\n.importp q\n.importp q").links) == 1


@pytest.mark.parametrize("source", [
    ".weak _f\n.exportp _f = 'f'\n_f: RXP 0",               # as PCC writes it
    "_f: RXP 0\n.exportp _f = 'f'\n.weak _f",
    ".weak _f, d\n.exportp _f = 'f'\n_f: RXP 0\n.static\nd: .double 1\n.export d",
])
def test_weak_definitions_are_ordinary_exports_with_a_warning(source):
    sink = DiagnosticSink()
    result = Assembler(sink=sink, output_format="aof").assemble_text(source)
    plain = "\n".join(line for line in source.split("\n") if ".weak" not in line)
    assert read(result.image).symbols == ok(plain).symbols
    assert [d.severity for d in sink.diagnostics] == [Severity.WARNING] * (2 if ", d" in source else 1)
    text = render(sink.diagnostics[0])
    assert "'_f' cannot be weak" in text and "linking them is an error" in text


# --- diagnostics ----------------------------------------------------------------------------

@pytest.mark.parametrize("source, expected", [
    (".org 0", ".org cannot be used in an object module"),
    ("MOVD @x, R0\n.static\nx: .double 0", "leave out the @"),
    ("MOVD EXT(1), R0", "link table panasm numbers itself"),
    ("CXP EXT(1)", "link table panasm numbers itself"),
    ("e: .equ EXT(1)", "link table panasm numbers itself"),
    (".import x\nCXP x", "import it with .importp"),
    ("CXP x\n.static\nx: .double 0", "CXP needs the name of a procedure"),
    ("CXP 5", "CXP needs the name of a procedure"),
    ("LXPD x, R0\n.static\nx: .double 0", "LXPD needs the name of a procedure"),
    (".importp q\nMOVD q, R0", "load its descriptor with LXPD"),
    (".importp q\nBSR q", "call a procedure of another module with CXP"),
    ("BR x\n.static\nx: .double 0", "BR cannot reach an address in .static"),
    (".importp q\n.static\n.double q", "use .descriptor for a pointer to a procedure"),
    (".importp q\n.static\n.descriptor q+4", "a procedure is known by its descriptor"),
    (".static\nx: .double 0\n.descriptor x", ".descriptor needs the name of a procedure"),
    ("x: .double x", ".program cannot hold an address"),
    ("x: RXP 0\n.descriptor x", ".program cannot hold an address or a descriptor"),
    (".static\nx: .word x", "can only fill in a whole double word"),
    (".static\nx: .double 0\n.program\ny: .double x - y", "in the same area can be subtracted"),
    (".import x\n.static\n.double x*2", "cannot combine"),
    (".import x, y\n.static\n.double x-y", "cannot combine"),
    (".static\nNOP", "instructions can only appear in .program"),
    (".area h, NOINIT\n.byte 1", "can only reserve space"),
    (".area h, NOINIT\nx: .double x", "can only reserve space"),
    (".area h, ZERO", "unknown area attribute 'ZERO'"),
    (".area h, NOINIT\n.area h, READONLY", "declared with different attributes"),
    (".area .static", "cannot start with '.'"),
    (".area 5", "expected a name"),
    (".align 3", "power of 2"),
    (".align 2048", "power of 2"),
    (".dsect\n.static\n.endseg", "cannot appear in a .dsect"),
    (".endseg", ".endseg without a .dsect"),
    ("x: NOP\n.import x", "both imported and defined"),
    (".import x\nx: NOP", "both imported and defined"),
    (".import x\n.importp x", "already imported differently"),
    ("x: NOP\n.exportp x, x = 'y'", "already exported differently"),
    ("x: NOP\ny: NOP\n.exportp x = 'z', y = 'z'", "'z' is already exported"),
    (".exportp x\n.static\nx: .double 0", "export data with .export x"),
    (".export x\nx: .equ R3", ".export needs a label or a number"),
    (".export nowhere", "undefined symbol 'nowhere'"),
    (".import sp", ".import _sp = 'sp'"),
    (".import x = y", "expected a name in quotes"),
    (".import x = ''", "it is empty"),
    (".import x = 'caf\u00e9'", "not printable ASCII"),
    (".import x y", "separate symbols with commas"),
    (".import", "takes at least one symbol"),
    (".import 5", "expected a symbol"),
    (".export x = 'm':'x'\nx: NOP", "separate symbols with commas"),
    (".weak x", "'x' is not defined in this file, and Acorn's linker has no weak references"),
    (".weak x\n.importp x\nCXP x", "'x' is not defined in this file, and Acorn's linker has no weak references"),
    (".weak x\nx: NOP", "'x' is weak, but is not exported"),
    (".weak x\nx: NOP", "add .exportp x for a procedure or .export x for data"),
    (".weak", ".weak takes symbols, separated by commas"),
    (".weak 5", ".weak takes symbols, separated by commas"),
    (".weak x y", ".weak takes symbols, separated by commas"),
    (".weak sp", ".weak takes symbols, separated by commas"),
    (".comm x", "pairs of a name and a size"),
    (".comm x, 0", "must be a positive number"),
    (".comm x, 4, y = 'X', 4", "already declared"),
    (".module a, b", "takes 1 operand"),
    (".module 5", ".module takes one name"),
    (".module a\n.module b", "already named"),
    ("NOP\n.static\nx: .byte 0\n.entry x", "entry point must be a label in .program"),
    ("NOP\n.static\nx: .byte 0\n.handler x", "handler must be a label in .program"),
    ("x: NOP\n.handler x\n.handler x", "handler is already set"),
    ("x:: NOP", ".exportp x for a procedure"),
])
def test_diagnostics(source, expected):
    assert expected in error(source)


@pytest.mark.parametrize("line", [".module m", ".static", ".area a", ".import x", ".importp x", ".export x",
                                  ".exportp x", ".weak x", ".comm x, 4", ".descriptor x", ".handler x"])
def test_flat_binaries_have_no_object_directives(line):
    sink = DiagnosticSink()
    assert Assembler(sink=sink).assemble_text(".org 0\n" + line) is None
    assert "--format aof" in render(sink.diagnostics[0])


def test_equals_sign_elsewhere_still_explains_acorn_immediates():
    assert "National's syntax" in error("MOVD =5, R0")


# --- the command line and the listing -------------------------------------------------------

def run(*args):
    return CliRunner().invoke(main, [str(a) for a in args])


def test_command_line_writes_an_object(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text("p: RXP 0\n.exportp p\n")
    result = run("asm", source, "--format", "aof", "--timestamp", "2026-12-24 12:00:00")
    assert result.exit_code == 0, result.output
    m = read((tmp_path / "prog.aof").read_bytes())
    assert (m.name, m.time) == ("prog", "2026-12-24 12:00:00")
    assert sorted(p.name for p in tmp_path.iterdir()) == ["prog.aof", "prog.s"]


@pytest.mark.parametrize("options", [["--load", "0"], ["--exec", "0"], ["--name", "X"], ["--inf"],
                                     ["--disc", "x.ssd"], ["--zip", "x.zip"], ["--timestamp", "yesterday"]])
def test_options_that_do_not_suit_an_object(tmp_path, options):
    source = tmp_path / "prog.s"
    source.write_text("NOP\n")
    result = run("asm", source, "--format", "aof", *options)
    assert result.exit_code == 2 and options[0] in result.output
    assert not (tmp_path / "prog.aof").exists()


def test_timestamp_needs_an_object(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org 0\nNOP\n")
    assert "needs --format aof" in run("asm", source, "--timestamp", "now").output


def test_example_assembles(tmp_path):
    result = run("asm", EXAMPLES_DIRPATH / "panos-hello.s", "--format", "aof", "-o", tmp_path / "phello.aof")
    assert result.exit_code == 0, result.output
    assert read((tmp_path / "phello.aof").read_bytes()).symbols["main"][0] == 2


def test_output_does_not_replace_the_source(tmp_path):
    source = tmp_path / "prog.aof"
    source.write_text("NOP\n")
    assert run("asm", source, "--format", "aof").exit_code == 2
    assert source.read_text() == "NOP\n"


def test_unusable_file_name_as_module_name(tmp_path):
    source = tmp_path / "caf\u00e9.s"
    source.write_text("NOP\n")
    assert "name it with .module" in run("asm", source, "--format", "aof").output


def test_listing_shows_links_and_relocations():
    result, _ = asm("CXP q\n.static\nd: .descriptor q\n.importp q")
    listing = format_listing(result)
    assert "0    descriptor of q" in listing
    assert ".static      000000  descriptor of q" in listing
    assert "address in .static" in listing
