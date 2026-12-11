"""Output files: the binary image, its INF sidecar, the listing, and ADFS disc images."""
from __future__ import annotations

import os
import re
from pathlib import Path

from oaknut.file.inf import format_trad_inf_line, read_inf_file, write_inf_file

from panasm.assembler import Assembly
from panasm.expr import K

ADFS_NAME_MAX = 10
ADFS_BAD_CHARS = set(' .:*#$&@^%"\\|')


def acorn_name_problem(name: str) -> str | None:
    """Why `name` cannot be an ADFS file name, or None if it can."""
    if not name:
        return "it is empty"
    if len(name) > ADFS_NAME_MAX:
        return f"it is {len(name)} characters long, and ADFS allows {ADFS_NAME_MAX}"
    bad = sorted({c for c in name if c in ADFS_BAD_CHARS or not 33 <= ord(c) <= 126})
    if bad:
        return "it contains " + ", ".join(repr(c) for c in bad)
    return None


def parse_address(text: str) -> int:
    """An address on the command line: decimal, 0x1000, &1000 (BBC) or H'1000 (National)."""
    t = text.strip().replace("_", "")
    m = re.fullmatch(r"(?:0[xX]|&|[HhXx]')([0-9A-Fa-f]+)", t)
    if m:
        value = int(m.group(1), 16)
    elif re.fullmatch(r"[0-9]+", t):
        value = int(t)
    else:
        raise ValueError(f"'{text}' is not an address: write it as 0x1000, &1000, H'1000 or decimal")
    if value >= 1 << 32:
        raise ValueError(f"'{text}' does not fit in 32 bits")
    return value


def write_binary(assembly: Assembly, output_filepath: Path) -> None:
    output_filepath.write_bytes(assembly.image)


def write_inf(output_filepath: Path, acorn_name: str, load: int, exec_address: int, length: int) -> Path:
    inf_filepath = output_filepath.with_name(output_filepath.name + ".inf")
    write_inf_file(inf_filepath, format_trad_inf_line(acorn_name, load, exec_address, length))
    return inf_filepath


def read_program(filepath: Path) -> tuple[str, bytes, int, int]:
    """A binary and its INF sidecar: (Acorn name, data, load address, execution address)."""
    inf_filepath = filepath.with_name(filepath.name + ".inf")
    parsed = read_inf_file(inf_filepath)
    if parsed is None:
        raise ValueError(f"{filepath} has no readable INF file ({inf_filepath.name})")
    _, meta = parsed
    if meta.load_address is None:
        raise ValueError(f"{inf_filepath} gives no load address")
    name = meta.name or filepath.name
    exec_address = meta.exec_address if meta.exec_address is not None else meta.load_address
    return name, filepath.read_bytes(), meta.load_address, exec_address


def format_listing(assembly: Assembly, bytes_per_line: int = 8) -> str:
    """A listing: address, bytes and source for each statement, then the symbol table."""
    lines = []
    last_source = None
    for item in assembly.listing:
        stmt = item.statement
        if stmt.source is not last_source:
            lines.append(f"; {stmt.source.display_name}")
            last_source = stmt.source
        text = stmt.source.line_text(stmt.line)
        chunks = [item.data[i:i + bytes_per_line] for i in range(0, len(item.data), bytes_per_line)] or [b""]
        shows_address = item.address is not None and (item.data or (stmt.labels and stmt.op_name != ".EQU"))
        address = f"{item.address:06X}" if shows_address else ""
        if stmt.op_name == ".EQU" and stmt.labels and stmt.labels[0].name in assembly.symbols:
            address = "=" + _value_text(assembly.symbols[stmt.labels[0].name].value).split()[0]
        for n, chunk in enumerate(chunks):
            hexes = " ".join(f"{b:02X}" for b in chunk)
            if n == 0:
                lines.append(f"{address:6}  {hexes:{3 * bytes_per_line - 1}}  {stmt.line:5}  {text}")
            else:
                lines.append(f"{item.address + n * bytes_per_line:06X}  {hexes}")
    lines.append("")
    lines.append("; symbols")
    for name in sorted(assembly.symbols, key=str.lower):
        lines.append(f";   {name:24} {_value_text(assembly.symbols[name].value)}")
    return "\n".join(lines) + "\n"


def _value_text(v) -> str:
    if v.kind is K.ADDRESS:
        return f"H'{v.num:06X}  address"
    if v.kind is K.NUMBER:
        return f"{v.num:<8}  number" + (f" (H'{v.num & 0xFFFFFFFF:X})" if v.num < 0 or v.num > 9 else "")
    if v.kind is K.FLOAT:
        return f"{v.flt!r}  float"
    if v.kind is K.REG:
        return f"{v.reg}  register"
    return f"{v.mode_text()}  mode"


def write_disc(image_filepath: Path, programs: list[tuple[str, bytes, int, int]], *,
               boot: str | None = None, title: str | None = None, new: bool = False) -> None:
    """Put programs on an ADFS floppy image, creating it if it does not exist (or `new`).
    With `boot`, write a !BOOT that runs that program, and set the boot option to EXEC."""
    from oaknut.adfs import ADFS, ADFS_L, ADFS_M, ADFS_S
    from oaknut.file.boot_option import BootOption

    formats = {".ads": ADFS_S, ".adm": ADFS_M, ".adl": ADFS_L}
    suffix = image_filepath.suffix.lower()
    if suffix not in formats:
        raise ValueError(f"{image_filepath.name}: the image's extension must be .ads, .adm or .adl "
                         "(ADFS S, M or L floppy)")
    if new or not image_filepath.exists():
        context = ADFS.create_file(image_filepath, formats[suffix], title=title or "")
    else:
        context = ADFS.from_file(image_filepath)
    with context as adfs:
        if title is not None and not new and image_filepath.exists():
            adfs.title = title
        for name, data, load, exec_address in programs:
            (adfs.root / name).write_bytes(data, load_address=load, exec_address=exec_address)
        if boot is not None:
            (adfs.root / "!BOOT").write_bytes(f"*RUN {boot}\r".encode("ascii"), load_address=0, exec_address=0)
            adfs.boot_option = BootOption.EXEC


def write_zip(archive_filepath: Path, programs: list[tuple[str, bytes, int, int]], *,
              new: bool = False) -> None:
    """Put programs in a ZIP archive, creating it if it does not exist (or `new`).

    Each member carries the SparkFS extra field, which holds its load and execution
    addresses and access, so that RISC OS archivers (SparkFS, SparkPlug, Info-ZIP)
    keep them when they unpack the archive, for example onto an Econet file server.
    A member of the same name is replaced."""
    from oaknut.file import AcornMeta
    from oaknut.filesystem import create_filesystem, reader_for

    if archive_filepath.suffix.lower() != ".zip":
        raise ValueError(f"{archive_filepath.name}: the archive's extension must be .zip")
    filesystem = create_filesystem("zip")
    if new or not archive_filepath.exists():
        filesystem.create(archive_filepath, None, title="")
    elif archive_filepath.read_bytes()[:2] != b"PK":
        raise ValueError(f"{archive_filepath}: exists, and is not a ZIP archive")
    reader = reader_for(archive_filepath, writable=True)
    try:
        mount = filesystem.open(reader)
        for name, data, load, exec_address in programs:
            mount.write_bytes(name, data)
            mount.set_acorn_meta(name, AcornMeta(load_address=load, exec_address=exec_address))
        archive = mount.rewritten_image()
        close = getattr(mount, "close", None)
        if callable(close):
            close()
    finally:
        reader.close()
    if archive is not None:
        # Write beside the archive, then replace it, so a failed write never truncates it.
        temporary_filepath = archive_filepath.with_name(f".{archive_filepath.name}.tmp")
        try:
            temporary_filepath.write_bytes(archive)
            os.replace(temporary_filepath, archive_filepath)
        finally:
            temporary_filepath.unlink(missing_ok=True)
