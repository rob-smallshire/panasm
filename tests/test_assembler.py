"""Behaviour of the assembler beyond single instructions: layout, symbols, directives,
expressions and diagnostics."""
import pytest

from panasm.assembler import Assembler
from panasm.diagnostics import DiagnosticSink, Severity, render


def asm(text, cpu="32016", **kwargs):
    sink = DiagnosticSink()
    result = Assembler(cpu, sink=sink, **kwargs).assemble_text(text, "test.s")
    return result, sink


def ok(text, **kwargs) -> bytes:
    result, sink = asm(".org H'1000\n" + text, **kwargs)
    assert result is not None, "\n".join(render(d) for d in sink.diagnostics)
    return result.image


def hexes(data: bytes) -> str:
    return data.hex(" ").upper()


def errors(text, **kwargs) -> list:
    result, sink = asm(".org H'1000\n" + text, **kwargs)
    assert result is None, "expected an error"
    return [d for d in sink.diagnostics if d.severity is Severity.ERROR]


def warnings(text, **kwargs) -> list:
    result, sink = asm(".org H'1000\n" + text, **kwargs)
    assert result is not None, "\n".join(render(d) for d in sink.diagnostics)
    return [d for d in sink.diagnostics if d.severity is Severity.WARNING]


# --- layout ---------------------------------------------------------------------------------

def test_short_forward_branch():
    assert hexes(ok("BR next\nnext: NOP")) == "EA 02 A2"


def test_forward_branch_grows_to_two_bytes():
    image = ok("BR far\n.blkb 100\nfar: NOP")
    assert hexes(image[:3]) == "EA 80 67"  # 103 bytes on, in a 2-byte displacement


def test_backward_branch_grows_to_four_bytes():
    image = ok("back: NOP\n.blkb 9000\nBR back")
    assert hexes(image[-5:]) == "EA FF FF DC D7"  # -9001 in a 4-byte displacement


def test_growth_settles_when_one_branch_pushes_another():
    # The first branch's target depends on the second branch's size, and the reverse.
    # With 1-byte displacements, b would be 65 bytes on, too far: the first branch grows to
    # 2 bytes. That moves the second branch, which can still reach a in 1 byte (-64).
    image = ok("a: BR b\n.blkb 61\nBR a\nb: NOP")
    assert hexes(image[:3]) == "EA 80 42"
    assert hexes(image[-3:]) == "EA 40 A2"


def test_length_attribute_forces_size():
    assert hexes(ok("BR next:W\nnext: NOP")) == "EA 80 03 A2"
    assert hexes(ok("MOVD 4:D(FP), R0")) == "17 C0 C0 00 00 04"


def test_length_attribute_too_small():
    (e,) = errors("MOVD 100:B(FP), R0")
    assert "does not fit in 1 byte" in e.message


def test_org_pads_forward_and_refuses_backwards():
    image = ok("NOP\n.org H'1004\nNOP")
    assert hexes(image) == "A2 00 00 00 A2"
    (e,) = errors("NOP\n.org H'0FFF")
    assert "backwards" in e.message


def test_first_org_sets_the_load_address():
    result, _ = asm("start: .org H'2000\nNOP")
    assert result.origin == 0x2000 and result.origin_given
    assert result.symbols["start"].value.num == 0x2000


def test_align():
    assert hexes(ok("NOP\n.align 4\nNOP")) == "A2 00 00 00 A2"
    assert hexes(ok(".align 4, 1\nNOP")) == "00 A2"


# --- symbols carry addressing modes ---------------------------------------------------------

def test_label_operand_is_program_relative():
    # MOVD counter, R0 loads from counter, PC-relative: mode 11011 with the distance.
    assert hexes(ok("MOVD counter, R0\ncounter: .double 7")) == "17 D8 03 07 00 00 00"


def test_address_of_label():
    assert hexes(ok("ADDR counter, R0\ncounter: .double 7")) == "27 D8 03 07 00 00 00"


def test_absolute_address_of_label():
    assert hexes(ok("MOVD @counter, R0\ncounter: .double 7")) == "17 A8 90 04 07 00 00 00"


def test_equ_number_is_immediate_even_when_defined_later():
    assert hexes(ok("MOVB size, R0\nsize: .equ 5")) == "14 A0 05"


def test_equ_register_alias():
    assert hexes(ok("count: .equ R3\nMOVD count, R0\nADDQD 1, count\nMOVD 4(count), R1")) == \
        "17 18 8F 18 57 58 04"


def test_equ_frame_location():
    assert hexes(ok("buf: .equ -8(FP)\nMOVD buf, R0\nMOVD buf+4, R0")) == "17 C0 78 17 C0 7C"


def test_memory_relative_through_symbols():
    # The specification's example from the CSD-32000 assembler (LANGASM 1.3).
    assert hexes(ok("a: .equ 12(FP)\nb: .equ 16(FP)\nADDD 0(b), 0(a)")) == "03 84 10 00 0C 00"


def test_difference_of_labels_is_a_number():
    assert hexes(ok("MOVD end - start, R0\nstart: .blkb 300\nend:")) == "17 A0 00 00 01 2C" + " 00" * 300


def test_dsect_gives_offsets():
    text = ".dsect\nlink: .blkd\nkey: .blkw\nflags: .blkb\n.endseg\nMOVW key(R1), R0\nMOVB flags, R2"
    assert hexes(ok(text)) == "15 48 04 94 A0 06"


def test_label_as_register_displacement_is_an_error_with_a_hint():
    (e,) = errors("MOVD table(R1), R0\ntable: .double 1")
    assert "must be a number" in e.message and "@label" in e.help


# --- data -----------------------------------------------------------------------------------

def test_data_directives():
    assert hexes(ok(".byte 1, 'AB', -1\n.word H'1234\n.double -2")) == "01 41 42 FF 34 12 FE FF FF FF"


def test_repeat_count():
    assert hexes(ok(".byte [3] 7, 1")) == "07 07 07 01"


def test_floats():
    assert hexes(ok(".float 1.5, F'3FC00000")) == "00 00 C0 3F 00 00 C0 3F"
    assert hexes(ok(".long 1.5")) == "00 00 00 00 00 00 F8 3F"


def test_signed_data_range():
    (e,) = errors(".sbyte 200")
    assert "does not fit" in e.message
    assert hexes(ok(".byte 200")) == "C8"


def test_character_constant_immediate():
    # MOVD 'done', 0(R0) stores "done" (specification 4.2).
    assert hexes(ok("MOVD 'done', 0(R0)")) == "17 A2 65 6E 6F 64 00"


def test_float_immediate():
    assert hexes(ok("MOVF 1.5, F0")) == "BE 05 A0 3F C0 00 00"
    assert hexes(ok("MOVL 2, F2")) == "BE 84 A0 40 00 00 00 00 00 00 00"


# --- expressions ----------------------------------------------------------------------------

@pytest.mark.parametrize("expr,value", [
    ("2+3*4", 14),
    ("1 OR 2 AND 0", 1),  # AND binds like *, OR like +
    ("-7/2", -4),  # rounds toward minus infinity
    ("-7 MOD 2", 1),
    ("NOT 0", 1),
    ("NOT 3", 2),
    ("COM 0", -1),
    ("H'FFFFFFFF", -1),
    ("X'7F + B'1 + O'7 + Q'1 + D'10", 146),
    ("0x10 + 0b11", 19),
    ("1 SHL 4 SHR 2", 4),
    ("(1+2)*3", 9),
    ("'A'", 65),
    ("1_000", 1000),
])
def test_expression(expr, value):
    image = ok(f".double {expr}")
    assert int.from_bytes(image, "little", signed=True) == value


def test_division_by_zero():
    (e,) = errors(".byte 1/0")
    assert "division by zero" in e.message


# --- instruction forms ----------------------------------------------------------------------

def test_string_option_suffix_form():
    assert hexes(ok("SKPSBU")) == hexes(ok("SKPSB U")) == "0E 0C 06"


def test_but_is_br():
    assert hexes(ok("BUT *+4")) == "EA 04"


def test_lxpd():
    assert hexes(ok("LXPD EXT(3), TOS")) == "E7 B5 03 00"


def test_mnemonics_are_case_insensitive_symbols_are_not():
    assert hexes(ok("movd r0, r1")) == "57 00"
    (e,) = errors("Loop: NOP\nBR loop")
    assert "case-sensitive" in e.help


def test_cpu_restricts_instructions():
    (e,) = errors("CINV A, R0")
    assert "not available" in e.message and "32532" in e.help
    assert ok("CINV A, R0", cpu="32532")


# --- diagnostics ----------------------------------------------------------------------------

def test_unknown_mnemonic_suggests():
    (e,) = errors("MOVZ R0, R1")
    assert e.message == "unknown mnemonic 'MOVZ'" and "MOVZBD" in e.help


def test_operand_count():
    (e,) = errors("ADDD R0")
    assert "takes 2 operands" in e.message and "ADDD src, dest" in e.help


def test_redefinition_points_at_both():
    (e,) = errors("x: NOP\nx: NOP")
    assert e.span.line == 3 and e.related[0][0].line == 2


def test_errors_are_collected_across_lines():
    errs = errors("MOVQD 12, R0\nMOVB 300, R0\nFOO")
    assert len(errs) == 3


def test_lexical_error_does_not_cascade():
    errs = errors("here: .byte 'oops\nBR here")
    assert len(errs) == 1 and "unterminated" in errs[0].message


def test_undefined_symbol_suggests():
    (e,) = errors("BR finsh\nfinish: NOP")
    assert "finish" in e.help


def test_reserved_word_as_label():
    (e,) = errors("SB: NOP")
    assert "cannot be used as a symbol" in e.message


def test_long_names():
    name = "a_label_with_a_name_that_no_1980s_assembler_would_have_kept_in_full_" * 3
    assert hexes(ok(f"BR {name}\n{name}: NOP")) == "EA 02 A2"


def test_circular_equ():
    errs = errors("a: .equ b\nb: .equ a")
    assert any("cannot be resolved" in e.message for e in errs)


def test_include(tmp_path):
    (tmp_path / "defs.inc").write_text("SEVEN: .equ 7\n")
    main = tmp_path / "main.s"
    main.write_text('.include "defs.inc"\n.org 0\nMOVQD SEVEN, R0\n')
    result = Assembler(sink=DiagnosticSink()).assemble_file(main)
    assert hexes(result.image) == "DF 03"


def test_error_in_included_file_names_the_include(tmp_path):
    (tmp_path / "bad.inc").write_text("BOGUS\n")
    main = tmp_path / "main.s"
    main.write_text('.include "bad.inc"\n')
    sink = DiagnosticSink()
    assert Assembler(sink=sink).assemble_file(main) is None
    text = render(sink.diagnostics[0])
    assert "bad.inc:1:1" in text and "included from" in text and "main.s:1:10" in text


# --- warnings -------------------------------------------------------------------------------

def test_unconditional_codes_do_not_warn():
    """BUF, SUTi and SUFi behave as the datasheets say on an NS32016 Rev. K (OI-1)."""
    assert warnings("BUF *\nSUTB R0\nSUFD R1") == []


def test_block_over_16_bytes_warns():
    assert warnings("MOVMB 0(R1), 0(R2), 16\nMOVMW 0(R1), 0(R2), 8\nCMPMD 0(R1), 0(R2), 4") == []
    (w,) = warnings("MOVMD 0(R1), 0(R2), 6")
    assert "24 bytes" in w.message and "at most 16" in w.message
    assert "move 2 double words" in w.notes[1]
    assert "MOVSD" in w.help
    (w,) = warnings("CMPMW 0(R1), 0(R2), 9")
    assert "compare 1 word" in w.notes[1] and "CMPSW" in w.help


def test_block_over_16_bytes_still_assembles():
    """The length is encoded as written, so a test program can probe what the CPU does."""
    assert hexes(ok("MOVMD 0(R1), 0(R2), 6")) == "CE 83 4A 00 00 14"


def test_reserved_float_immediate_warns():
    (w,) = warnings("ADDL L'0000000000000001, F2")  # a denormalized number
    assert "reserved" in w.message and "ADDL will trap" in w.message
    (w,) = warnings("CMPF F'7F800000, F0")  # infinity
    assert any("deadlock" in n for n in w.notes)
    (w,) = warnings("CMPF F'7F800000, F0", errata=False)
    assert not any("deadlock" in n for n in w.notes)
    assert warnings("MOVF F'7FC00000, F0\nADDF 1.5, F0\nCMPL 0.0, F2\nADDF F'80000000, F0") == []


def test_64_bit_floating_point_registers():
    assert ok("ADDL L3, l0\nMOVFL F1, L5", cpu="32016+32381") == ok("ADDL F3, F0\nMOVFL F1, F5", cpu="32016+32381")
    # They aren't reserved: a program's own label wins, whether it comes before or after.
    for text in ("{0}: NOP\nMOVL {0}, F0", "MOVL {0}, F0\nNOP\n{0}: NOP"):
        assert ok(text.format("L1"), cpu="32016+32381") == ok(text.format("here"), cpu="32016+32381")
    (e,) = errors("MOVL L2, F0")
    assert "--cpu 32016+32381" in e.help and "F2" in e.help
    (e,) = errors("MOVF L2, F0", cpu="32016+32381")
    assert "64-bit operand" in e.help


def test_a_large_quick_operand_suggests_the_alternatives():
    (e,) = errors("MOVQD 100, R1")
    assert "MOVD" in e.help and "ADDR @" in e.help
    (e,) = errors("ADDQW 8, R1")
    assert e.help.endswith("ADDW")


def test_odd_dei_register_notes_rev_k():
    (w,) = warnings("DEIW R2, R1")
    assert "OI-5" in w.notes[0] and "R0" in w.notes[1]


def test_errata_warnings():
    (w,) = warnings("NOP\nRETT 0")
    assert "odd address" in w.message
    assert warnings("NOP\nRETT 0", errata=False) == []
    (w,) = warnings("LSHD 2, TOS")
    assert "TOS" in w.message
    (w,) = warnings("TRUNCLB 1.5, R0")
    assert "deadlock" in w.message


def test_errata_not_seen_on_rev_k_say_so():
    for text in ("LSHD 2, TOS", "ADDQD 1, R5\nADDR R2[R4:B], R0"):
        (w,) = warnings(text)
        assert "N, not listed for R" in w.notes[0] or "Rev. N erratum" in w.notes[0]
        assert "Rev. K did not show" in w.notes[1]
    (w,) = warnings("NOP\nRETT 0")  # not tested on a Rev. K
    assert not any("Rev. K" in n for n in w.notes)


def test_short_fields_with_an_indexed_register():
    for text in ("EXTSD R2[R3:B], R0, 0, 8", "FFSD TOS[R3:B], R0"):
        (w,) = warnings(text)
        assert "scaled index" in w.message and "M to S" in w.notes[0]
        assert warnings(text, errata=False) == []
    for text in ("EXTSD 0(R2)[R3:B], R0, 0, 8", "FFSD R1, R0", "EXTD R4, R2[R3:B], R0, 8"):
        assert warnings(text) == []


def test_cg16_bb_needs_cmpb():
    assert warnings("CMPB R2, 0\nBBOR", cpu="32CG16") == []
    (w,) = warnings("BBOR", cpu="32CG16")
    assert "CMPB R2, 0" in w.message


def test_warnings_as_errors():
    sink = DiagnosticSink(warnings_as_errors=True)
    assert Assembler(sink=sink).assemble_text(".org 0\nMOVMD 0(R1), 0(R2), 6") is None


def test_any_byte_may_appear_in_a_comment(tmp_path):
    source = tmp_path / "test.s"
    source.write_bytes(".org 0 ; \u00c5ngstr\u00f6m\fNOP\nNOP\n".encode())  # the first letter ends in the byte 85
    result = Assembler(sink=DiagnosticSink()).assemble_file(source)
    assert result is not None and result.image == b"\xa2"


def test_a_digit_that_is_not_ascii_is_an_unexpected_character():
    (e,) = errors("MOVD \u00b2, R0")
    assert "unexpected character" in e.message


def test_a_run_with_too_many_errors_stops_with_a_note():
    result, sink = asm("\n".join(f"MOVD nosuch{i}, R0" for i in range(60)))
    assert result is None
    assert sink.error_count == 50
    assert sink.diagnostics[-1].message == "too many errors; stopping"


def test_a_symbol_can_be_bound_to_a_nan():
    assert ok("nan: .equ F'7FC00000\n.float nan") == bytes.fromhex("0000C07F")


def test_a_character_without_an_8_bit_code_may_only_be_in_a_comment():
    assert ok(".byte 1 ; 2 \u2192 3") == b"\x01"
    (e,) = errors(".byte 'a\u2192'")
    assert "'\u2192' has no 8-bit code" in e.message and e.span.text == "\u2192"
    (e,) = errors("NOP ; \u2192\n  .byte 'a;\u2192'")
    assert (e.span.line, e.span.start) == (3, 11)
    (e,) = errors("MOVD \u2192, R0")
    assert e.message == "unexpected character '\u2192'"


def test_defined_symbols_take_any_32_bit_number():
    assert ok(".double top, low", defines={"top": 0xFFFFFFFF, "low": -(1 << 31)}).hex() == "ffffffff00000080"
    with pytest.raises(ValueError, match="does not fit in 32 bits"):
        Assembler(defines={"x": 1 << 32})


def test_an_exception_while_including_is_passed_on(tmp_path, monkeypatch):
    (tmp_path / "a.inc").write_text("NOP\n")
    main = tmp_path / "main.s"
    main.write_text(".org 0\n.include 'a.inc'\n")
    original = type(main).read_bytes

    def read_bytes(self):
        if self.name == "a.inc":
            raise PermissionError("not yours")
        return original(self)

    monkeypatch.setattr(type(main), "read_bytes", read_bytes)
    with pytest.raises(PermissionError, match="not yours"):
        Assembler(sink=DiagnosticSink()).assemble_file(main)


def test_an_include_directory_may_have_any_name(tmp_path):
    dirpath = tmp_path / "\u0142\u00f3d\u017a"
    dirpath.mkdir()
    (dirpath / "main.s").write_text(".include 'none.inc'\n")
    sink = DiagnosticSink()
    assert Assembler(sink=sink).assemble_file(dirpath / "main.s") is None
    assert sink.diagnostics[0].notes == [f"searched: {dirpath}"]


def test_a_muted_sink_discards_messages_but_not_failure():
    sink = DiagnosticSink(muted=True)
    assert Assembler(sink=sink).assemble_text(".org 0\nNOP\nFROB\n") is None
    assert Assembler(sink=sink).assemble_text(".org 0\n.byte '\u2192'\n") is None
    assert Assembler(sink=sink).assemble_text(".org 0\nNOP\n").image == b"\xa2"
    assert sink.diagnostics == []
