#!/usr/bin/env python3
"""Put the standalone program in an archive for one kind of computer, with its licence, a readme and the examples.

    package-program.py PROGRAM PLATFORM OUTPUT_DIRPATH

makes OUTPUT_DIRPATH/panasm-c-VERSION-PLATFORM.tar.gz, or .zip for Windows.
"""
import re
import shutil
import sys
import tempfile
from pathlib import Path

ROOT_DIRPATH = Path(__file__).resolve().parents[1]
README = """panasm-c {version}: an assembler for the NS32000 family

This one program is all there is to install: put it in a directory on your PATH.

    panasm-c -load 0x1000 -v -o hello examples/hello.s      a flat binary
    panasm-c -aof -o greet.aof examples/panos-hello.s       an Acorn object, for Panos

Run it without arguments to see its options. They are explained, with the assembly language, at
https://rob-smallshire.github.io/panasm/

The Python package, `uv tool install panasm`, has the same assembler, and also makes listings and Acorn disc images.
{note}"""
MACOS_NOTE = """
macOS may refuse to open a downloaded program that is not signed, as this one is not. If so, run:

    xattr -d com.apple.quarantine panasm-c
"""


def main(program_filepath: Path, platform: str, output_dirpath: Path) -> None:
    version = re.search(r'^#define PA_VERSION "(.+)"', (ROOT_DIRPATH / "core/pa.h").read_text(), re.MULTILINE)[1]
    name = f"panasm-c-{version}-{platform}"
    windows = platform.startswith("windows")
    with tempfile.TemporaryDirectory() as temporary_dirname:
        dirpath = Path(temporary_dirname) / name
        shutil.copytree(ROOT_DIRPATH / "examples", dirpath / "examples")
        shutil.copy(ROOT_DIRPATH / "LICENSE", dirpath / "LICENSE.txt")
        (dirpath / "README.txt").write_text(README.format(
            version=version, note=MACOS_NOTE if platform.startswith("macos") else ""))
        installed_filepath = dirpath / ("panasm-c.exe" if windows else "panasm-c")
        shutil.copy(program_filepath, installed_filepath)
        installed_filepath.chmod(0o755)
        output_dirpath.mkdir(parents=True, exist_ok=True)
        print(shutil.make_archive(str(output_dirpath / name), "zip" if windows else "gztar", temporary_dirname, name))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]).resolve())
