"""The command line: output files, INF sidecars, DFS and ADFS images and ZIP archives."""
import struct
import zipfile
import subprocess
import sys
from pathlib import Path

import pytest
from click.testing import CliRunner
from oaknut.adfs import ADFS
from oaknut.dfs import DFS
from oaknut.file.inf import read_inf_file
from oaknut.zip.api import list_archive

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


def dfs_catalogue(image_filepath):
    """A DFS image's files as (load, execution address, data) by name, and its boot option, decoded here
    independently of oaknut: names in sector 0, and addresses, with their top bits packed together, in sector 1."""
    image = image_filepath.read_bytes()
    names, details = image[:0x100], image[0x100:0x200]
    files = {}
    for n in range(8, details[5] + 8, 8):
        name = chr(names[n + 7] & 0x7F) + "." + names[n:n + 7].decode("ascii").rstrip()
        load, exec_address, length = struct.unpack_from("<HHH", details, n)
        top, start = details[n + 6], details[n + 7]
        start = (start | (top & 3) << 8) * 256
        length |= (top >> 4 & 3) << 16
        files[name] = (load | (top >> 2 & 3) << 16, exec_address | (top >> 6 & 3) << 16, image[start:start + length])
    return files, details[6] >> 4


def test_dfs_disc_with_boot(tmp_path):
    image = tmp_path / "hello.ssd"
    result = run("asm", EXAMPLES_DIRPATH / "hello.s", "-o", tmp_path / "HELLO", "--disc", image, "--boot")
    assert result.exit_code == 0, result.output
    assert image.stat().st_size == 80 * 10 * 256
    files, boot_option = dfs_catalogue(image)
    assert files["$.HELLO"] == (0x1000, 0x1000, (tmp_path / "HELLO").read_bytes())
    assert files["$.!BOOT"][2] == b"*RUN HELLO\r" and boot_option == 3


def test_dfs_disc_keeps_18_bit_addresses(tmp_path):
    source, image = tmp_path / "high.s", tmp_path / "high.ssd"
    source.write_text(".org H'2F000\nNOP\ngo: NOP\n")
    assert run("asm", source, "--exec", "go", "--disc", image).exit_code == 0
    assert dfs_catalogue(image)[0]["$.HIGH"][:2] == (0x2F000, 0x2F001)


def test_disc_command_updates_a_dfs_disc(tmp_path):
    image = tmp_path / "tests.ssd"
    for name, org in (("one", "H'1000"), ("two", "H'2000"), ("one", "H'3000")):
        (tmp_path / f"{name}.s").write_text(f".org {org}\nNOP\n")
        assert run("asm", tmp_path / f"{name}.s").exit_code == 0
        result = run("disc", image, tmp_path / name, "--title", "TESTS")
        assert result.exit_code == 0, result.output
    assert {k: v[0] for k, v in dfs_catalogue(image)[0].items()} == {"$.ONE": 0x3000, "$.TWO": 0x2000}
    with DFS.from_file(image, read_only=True) as dfs:
        assert dfs.title.rstrip() == "TESTS"
    assert run("disc", image, tmp_path / "two", "--new").exit_code == 0
    assert list(dfs_catalogue(image)[0]) == ["$.TWO"]


def test_dfs_limits_are_errors_and_nothing_is_written(tmp_path):
    source, image = tmp_path / "prog.s", tmp_path / "prog.ssd"
    source.write_text(".org H'30000\nNOP\n")
    result = run("asm", source, "--disc", image)
    assert result.exit_code == 1 and "load address H'30000 is too high for DFS" in result.output
    result = run("asm", source, "--load", "0x1000", "--name", "LONGNAME", "--disc", image)
    assert result.exit_code != 0 and "DFS allows 7" in result.output
    result = run("asm", source, "--disc", tmp_path / "prog.img")
    assert result.exit_code == 1 and "must be .ssd" in result.output
    assert [p.name for p in tmp_path.iterdir()] == ["prog.s"]
    assert run("asm", source, "--name", "LONGNAME", "--disc", tmp_path / "prog.adl").exit_code == 0
    result = run("disc", image, tmp_path / "prog")                          # by way of its INF file
    assert result.exit_code == 1 and "DFS allows 7" in result.output and not image.exists()


@pytest.mark.parametrize("suffix, size", ((".ssd", 150_000), (".ads", 120_000)))
def test_a_full_disc_is_an_error_and_leaves_the_disc_alone(tmp_path, suffix, size):
    image = tmp_path / f"full{suffix}"
    for name in ("one", "two"):
        (tmp_path / f"{name}.s").write_text(f".org H'1000\n.blkb {size}\n")
    assert run("asm", tmp_path / "one.s", "--disc", image).exit_code == 0
    before = image.read_bytes()
    result = run("asm", tmp_path / "two.s", "--disc", image)
    assert result.exit_code == 1 and f"full{suffix}: " in result.output, result.output
    assert image.read_bytes() == before
    assert not list(tmp_path.glob(".tmp-*"))


def sparkfs_fields(info):
    """The load address, execution address and access in a member's SparkFS extra field,
    decoded here independently of oaknut: header ID 'AC', then 'ARC0', then the fields."""
    header_id, size = struct.unpack_from("<HH", info.extra)
    assert header_id == 0x4341 and info.extra[4:8] == b"ARC0"
    return struct.unpack_from("<III", info.extra, 8)


def test_zip_alongside_disc(tmp_path):
    image, archive = tmp_path / "hello.adl", tmp_path / "hello.zip"
    result = run("asm", EXAMPLES_DIRPATH / "hello.s", "-o", tmp_path / "HELLO",
                 "--disc", image, "--boot", "--zip", archive)
    assert result.exit_code == 0, result.output
    with zipfile.ZipFile(archive) as z:
        (info,) = z.infolist()                    # the program only: no !BOOT
        assert info.filename == "HELLO"
        assert info.create_system == 13           # made by RISC OS
        assert z.read(info) == (tmp_path / "HELLO").read_bytes()
        load, exec_address, access = sparkfs_fields(info)
    assert (load, exec_address, access) == (0x1000, 0x1000, 0x13)
    (entry,) = list_archive(archive)
    assert entry["source"] == "sparkfs" and entry["load_address"] == 0x1000


def test_zip_updates_existing_archive(tmp_path):
    archive = tmp_path / "tests.zip"
    for name, org in (("one", "H'1000"), ("two", "H'2000"), ("one", "H'3000")):
        (tmp_path / f"{name}.s").write_text(f".org {org}\nNOP\n")
        assert run("asm", tmp_path / f"{name}.s", "--zip", archive).exit_code == 0
    with zipfile.ZipFile(archive) as z:
        fields = {i.filename: sparkfs_fields(i)[:2] for i in z.infolist()}
    assert fields == {"ONE": (0x3000, 0x3000), "TWO": (0x2000, 0x2000)}


def test_disc_command_with_zip(tmp_path):
    for name in ("one", "two"):
        (tmp_path / f"{name}.s").write_text(".org H'1000\nNOP\n")
        assert run("asm", tmp_path / f"{name}.s").exit_code == 0
    archive = tmp_path / "tests.zip"
    result = run("disc", tmp_path / "tests.adl", tmp_path / "one", tmp_path / "two",
                 "--boot", "ONE", "--zip", archive)
    assert result.exit_code == 0, result.output
    with zipfile.ZipFile(archive) as z:
        assert sorted(z.namelist()) == ["ONE", "TWO"]


def test_zip_refuses_other_files(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org H'1000\nNOP\n")
    (tmp_path / "notes.zip").write_text("not an archive")
    result = run("asm", source, "--zip", tmp_path / "notes.zip")
    assert result.exit_code != 0 and "is not a ZIP archive" in result.output
    result = run("asm", source, "--zip", tmp_path / "prog.arc")
    assert result.exit_code != 0 and "must be .zip" in result.output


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


def test_a_listing_keeps_the_bytes_of_its_source(tmp_path):
    """On Windows, as elsewhere: the platform's own encoding must not matter."""
    source, listing = tmp_path / "t.s", tmp_path / "t.lst"
    line = "NOP ; 2 \u00d7 3 \u2192 6".encode()
    source.write_bytes(b".org 0\n" + line + b"\n")
    code = "import sys; from panasm.cli import main; main(sys.argv[1:])"
    result = subprocess.run([sys.executable, "-X", "warn_default_encoding", "-c", code,
                             "asm", str(source), "-l", str(listing)], capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    assert line in listing.read_bytes()
    assert not [w for w in result.stderr.splitlines() if "EncodingWarning" in w and "panasm" in w and "oaknut" not in w]


def test_a_definition_must_fit_in_32_bits(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text(".org 0\n.double x\n")
    result = run("asm", source, "-D", "x=0x100000000")
    assert result.exit_code == 2 and "does not fit in 32 bits" in result.output


def test_max_errors_of_one_with_an_error_after_assembly(tmp_path):
    source = tmp_path / "prog.s"
    source.write_text("NOP\n")
    result = run("asm", source, "--max-errors", "1")
    assert result.exit_code == 1 and "no load address" in result.output
