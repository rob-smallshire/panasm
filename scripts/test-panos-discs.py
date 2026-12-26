#!/usr/bin/env python3
"""Use one of panasm's packages for Panos as its readme-txt says, on an emulated BBC Micro with a 32016 and Panos 1.40.

    test-panos-discs.py PACKAGE PROGRAM WORK_DIRPATH

PACKAGE is the DFS floppy (.ssd), the ADFS one (.adl) or the zip for a file server. The ADFS floppy is tried with the 32016
of 10 MHz, as the ADFS for 6 MHz can't read floppies. The zip's files go on the hard disc, in place of a file server.

It installs panasm from the package, assembles the examples, and links and runs the one for Panos. The files made must be
those that PROGRAM, the standalone panasm for this computer, makes. Run it with panos-pcc-ns32k's Python packages,
which are Beebium and oaknut:

    uv run --project ../panos-pcc-ns32k python scripts/test-panos-discs.py panasm.ssd ./panasm-c build/disc-test
"""
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

EXAMPLES_DIRPATH = Path(__file__).resolve().parents[1] / "examples"
PRESET = "model-b-plus-32016-copro"         # it has the hard disc with Panos
FAST_PRESET = "model-b-plus-large-32016-copro"
ZIP_FILETYPE = 0xFFF


def unpack_on_hard_disc(archive_filepath: Path, hard_disc_filepath: Path) -> None:
    """Unpack the zip as a file server's archiver would, and check that every file has its RISC OS type."""
    from oaknut.adfs import ADFS
    with ADFS.from_file(hard_disc_filepath) as disc, zipfile.ZipFile(archive_filepath) as archive:
        for info in archive.infolist():
            path = disc.root
            for part in info.filename.rstrip("/").split("/"):
                if path != disc.root and not path.exists():
                    path.mkdir()
                path = path / part
            if info.is_dir():
                continue
            # The extra field of SparkFS: "AC", its size, "ARC0", then the load address, FFFtttdd for type ttt
            at = info.extra.find(b"ARC0")
            load = int.from_bytes(info.extra[at + 4:at + 8], "little")
            if at < 0 or load >> 8 != 0xFFF000 | ZIP_FILETYPE:
                sys.exit(f"{info.filename}: has no RISC OS type, or not {ZIP_FILETYPE:03X}")
            path.write_bytes(archive.read(info))


def main(package_filepath: Path, program_filepath: Path, work_dirpath: Path) -> None:
    work_dirpath.mkdir(parents=True, exist_ok=True)
    os.environ["BEEBIUM_CONSOLE_DIRPATH"] = str(work_dirpath)
    import beebium.server
    from beebium.console.session import Console
    from oaknut.adfs import ADFS

    # The preset's own hard disc, and a copy of the floppy, as the machine may write to either
    preset_filepath = Path(beebium.server.preset_dirpath()) / f"{PRESET}.beebium-preset"
    with zipfile.ZipFile(preset_filepath) as preset:
        for name in preset.namelist():
            if Path(name).suffix in (".dat", ".dsc"):
                (work_dirpath / f"disc{Path(name).suffix}").write_bytes(preset.read(name))
    hard_disc_filepath = work_dirpath / "disc.dat"
    kind = package_filepath.suffix
    # The first line of the usage, such as "panasm 0.5.0"
    version = subprocess.run([program_filepath], capture_output=True, text=True).stderr.splitlines()[0]
    floppy_args = []
    if kind == ".zip":
        unpack_on_hard_disc(package_filepath, hard_disc_filepath)
    else:
        floppy_filepath = Path(shutil.copy(package_filepath, work_dirpath / f"floppy{kind}"))
        floppy_args = ["--floppy", f"0:{floppy_filepath}"]

    console = Console.launch(f"disc-test-{kind[1:]}", preset=FAST_PRESET if kind == ".adl" else PRESET, server_args=[
        "--speed", "50", "--scsi-hdd", f"id=disc:image={hard_disc_filepath}", *floppy_args])

    def panos(line: str, *expected: str, timeout: float = 120) -> None:
        result = console.run(line, prompt="->", timeout=timeout)
        text = result.text.replace("\r", "")
        print(text, end="", flush=True)
        if not result.at_prompt:
            sys.exit(f"\n{line}: no prompt after {timeout} emulated seconds")
        for wanted in expected:
            if wanted not in text:
                sys.exit(f"\n{line}: did not print {wanted!r}")

    try:
        panos("*Panos")
        if kind == ".zip":
            panos("set dir adfs::0.$.panasm")
        root = {".ssd": "dfs::0.", ".adl": "adfs::4.$.", ".zip": ""}[kind]
        panos(f"copy {root}readme-txt", "TO INSTALL IT", "https://rob-smallshire.github.io/panasm/")
        if kind != ".zip":
            panos(f"{root}install", "panasm is installed")
        panos("panasm", version, "usage: panasm")
        panos("panasm +aof +o greet.aof greet.s")
        panos("link greet c,pas", timeout=300)
        panos("greet", "Hello from panasm: the answer is 42")
        panos("panasm +v +o hello hello.s", "load address 0x1000, execution address 0x1000")
        panos('panasm "-v -o count-bin count-s"', "load address 0x1000, execution address 0x1000")
    finally:
        console.stop()

    # Panos keeps NAME-TYPE on ADFS as NAME in the directory _TYPE
    with ADFS.from_file(hard_disc_filepath, read_only=True) as disc:
        directory = disc.root / "panasm"
        made = {"greet": (directory / "_aof" / "greet").read_bytes(),
                "hello": (directory / "hello").read_bytes(),
                "count": (directory / "_bin" / "count").read_bytes()}
    for name, source, options in (("greet", "panos-hello.s", ["-aof", "-module", "greet"]),
                                  ("hello", "hello.s", []), ("count", "count.s", [])):
        expected_filepath = work_dirpath / f"{name}.expected"
        subprocess.run([program_filepath.resolve(), *options, "-o", expected_filepath, EXAMPLES_DIRPATH / source], check=True)
        if made[name] != expected_filepath.read_bytes():
            sys.exit(f"{name}: Panos made {len(made[name])} other bytes than {program_filepath}")
        print(f"{name}: the same {len(made[name])} bytes")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
