#!/usr/bin/env python3
"""Use panasm's Panos floppy as its readme-txt says, on an emulated BBC Micro with a 32016 and Panos 1.40.

    test-panos-disc.py FLOPPY_SSD PROGRAM WORK_DIRPATH

It installs panasm from the floppy, assembles the examples, and links and runs the one for Panos. The files made must be
those that PROGRAM, the standalone panasm for this computer, makes. Run it with panos-pcc-ns32k's Python packages,
which are Beebium and oaknut:

    uv run --project ../panos-pcc-ns32k python scripts/test-panos-disc.py panasm.ssd ./panasm-c build/disc-test
"""
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

EXAMPLES_DIRPATH = Path(__file__).resolve().parents[1] / "examples"
PRESET = "model-b-plus-32016-copro"


def main(floppy_filepath: Path, program_filepath: Path, work_dirpath: Path) -> None:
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
    shutil.copy(floppy_filepath, work_dirpath / "floppy.ssd")

    console = Console.launch("disc-test", preset=PRESET, server_args=[
        "--speed", "50", "--scsi-hdd", f"id=disc:image={hard_disc_filepath}",
        "--floppy", f"0:{work_dirpath / 'floppy.ssd'}"])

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
        panos("copy dfs::0.readme-txt", "TO INSTALL IT", "https://rob-smallshire.github.io/panasm/")
        panos("dfs::0.install", "panasm is installed")
        panos("panasm", "usage: panasm")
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
