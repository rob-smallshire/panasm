"""The command line: output files, INF sidecars and ADFS images."""
from pathlib import Path

from click.testing import CliRunner
from oaknut.adfs import ADFS
from oaknut.file.inf import read_inf_file

from panasm.cli import main

EXAMPLES_DIRPATH = Path(__file__).parent.parent / "examples"


def run(*args):
    result = CliRunner().invoke(main, [str(a) for a in args])
    return result


def test_assemble_writes_binary_and_inf(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org H'1000\n.entry go\nNOP\ngo: SVC\n.byte 17\n")
    result = run("asm", source)
    assert result.exit_code == 0, result.output
    assert (tmp_path / "prog").read_bytes() == bytes([0xA2, 0xE2, 0x11])
    _, meta = read_inf_file(tmp_path / "prog.inf")
    assert (meta.name, meta.load_address, meta.exec_address) == ("PROG", 0x1000, 0x1001)


def test_exec_option_takes_a_label_or_address(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text("NOP\nthere: NOP\n")
    assert run("asm", source, "--load", "&2000", "--exec", "there").exit_code == 0
    _, meta = read_inf_file(tmp_path / "prog.inf")
    assert (meta.load_address, meta.exec_address) == (0x2000, 0x2001)


def test_missing_load_address_is_an_error(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text("NOP\n")
    result = run("asm", source)
    assert result.exit_code == 1 and "no load address" in result.output


def test_errors_give_exit_status_1_and_no_output(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org 0\nFROB R0\n")
    result = run("asm", source, "--no-color")
    assert result.exit_code == 1
    assert "unknown mnemonic 'FROB'" in result.output and "prog.s:2:1" in result.output
    assert not (tmp_path / "prog").exists()


def test_disc_with_boot(tmp_path):
    image = tmp_path / "hello.adl"
    result = run("asm", EXAMPLES_DIRPATH / "hello.s", "-o", tmp_path / "HELLO", "--disc", image, "--boot")
    assert result.exit_code == 0, result.output
    with ADFS.from_file(image, read_only=True) as adfs:
        hello = adfs.root / "HELLO"
        assert hello.read_bytes() == (tmp_path / "HELLO").read_bytes()
        assert hello.stat().load_address == 0x1000 and hello.stat().exec_address == 0x1000
        assert (adfs.root / "!BOOT").read_bytes() == b"*RUN HELLO\r"
        assert int(adfs.boot_option) == 3


def test_disc_command_adds_programs(tmp_path):
    for name in ("one", "two"):
        (tmp_path / f"{name}.s").write_text(".org H'1000\nNOP\n")
        assert run("asm", tmp_path / f"{name}.s").exit_code == 0
    image = tmp_path / "tests.adl"
    assert run("disc", image, tmp_path / "one").exit_code == 0
    result = run("disc", image, tmp_path / "two", "--boot", "TWO")
    assert result.exit_code == 0, result.output
    with ADFS.from_file(image, read_only=True) as adfs:
        names = sorted(p.name for p in adfs.root.iterdir())
    assert names == ["!BOOT", "ONE", "TWO"]


def test_listing(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org H'1000\nstart: MOVQD 3, R0\n")
    listing = tmp_path / "prog.lst"
    assert run("asm", source, "-l", listing).exit_code == 0
    text = listing.read_text()
    assert "001000  DF 01" in text and "start" in text


def test_bad_acorn_name(tmp_path):
    source = tmp_path / "a_very_long_name.s"
    source.write_text(".org 0\nNOP\n")
    result = run("asm", source)
    assert result.exit_code != 0 and "ADFS allows 10" in result.output
    assert run("asm", source, "--name", "SHORT").exit_code == 0


def test_define(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org 0\nMOVQD COUNT, R0\n")
    assert run("asm", source, "-D", "COUNT=5").exit_code == 0
    assert (tmp_path / "prog").read_bytes() == bytes([0xDF, 0x02])
