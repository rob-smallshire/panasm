#!/usr/bin/env python3
"""Make the DFS floppy that brings panasm to Panos: the program, its installer, documents and examples.

    make-panos-disc.py PANASM_RIF PCC_LICENCE OUTPUT_SSD

Panos keeps a file NAME-TYPE on a DFS floppy as NAME, of up to seven characters, in a directory whose one letter is
the type's: panasm-rif is R.panasm. A type that has no letter, such as -s or -inc, stays in the name, which with it can
have only seven characters: hello-s is $.hello-s. So pandora.inc is here as pan-inc, and install-cmd copies it to
pandora-inc.
"""
import sys
from pathlib import Path

from oaknut.dfs import ACORN_DFS_80T_SINGLE_SIDED, DFS

from panasm import __version__

ROOT_DIRPATH = Path(__file__).resolve().parents[1]


def main(program_filepath: Path, pcc_licence_filepath: Path, output_filepath: Path) -> None:
    read = lambda name: (ROOT_DIRPATH / name).read_text("ascii")
    readme = read("panos/readme.txt").replace("@VERSION@", __version__)
    licence = read("panos/licence.txt").replace("@PANASM@\n", read("LICENSE")).replace(
        "@PCC@\n", pcc_licence_filepath.read_text("ascii"))
    texts = {
        "e.install": read("panos/install.cmd"),
        "t.readme": readme,
        "t.licence": licence,
        "$.greet-s": read("examples/panos-hello.s"),
        "$.hello-s": read("examples/hello.s"),
        "$.count-s": read("examples/count.s"),
        "$.pan-inc": read("examples/pandora.inc"),
    }
    files = {"r.panasm": program_filepath.read_bytes(), **{name: text.encode() for name, text in texts.items()}}
    output_filepath.unlink(missing_ok=True)
    with DFS.create_file(output_filepath, ACORN_DFS_80T_SINGLE_SIDED, title="PANASM") as disc:
        for name, data in files.items():
            directory, leaf = name.split(".")
            (disc.root / directory / leaf).write_bytes(data)
    for name, data in files.items():
        print(f"{name:10} {len(data):7}")
    print(f"{output_filepath}: {sum(map(len, files.values()))} bytes in {len(files)} files")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*map(Path, sys.argv[1:]))
