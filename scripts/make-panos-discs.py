#!/usr/bin/env python3
"""Make what brings panasm to Panos, with the program, its documents and examples: two floppies, and a zip.

    make-panos-discs.py PANASM_RIF PCC_LICENCE OUTPUT_DIRPATH

panasm-VERSION-panos.ssd is a DFS floppy of 200 KB, for any machine, and panasm-VERSION-panos.adl an ADFS one of 640 KB,
for a 32016 fast enough for an ADFS that reads floppies. Both have an installer. panasm-VERSION-panos.zip has the files as
they are when installed, with their RISC OS types, to unpack on an Econet file server.

Panos keeps a file NAME-TYPE on a DFS floppy as NAME, of up to seven characters, in a directory whose one letter is
the type's: panasm-rif is R.panasm. A type that has no letter, such as -s or -inc, stays in the name, which with it can
have only seven characters: hello-s is $.hello-s. So pandora.inc is there as pan-inc, and install-cmd copies it to
pandora-inc. On ADFS and file servers, NAME-TYPE is NAME in the directory _TYPE.
"""
import datetime
import sys
from pathlib import Path

from oaknut.adfs import ADFS, ADFS_L
from oaknut.dfs import ACORN_DFS_80T_SINGLE_SIDED, DFS
from oaknut.disc.mount import resolve_mount
from oaknut.file import AcornMeta
from oaknut.filesystem import create_filesystem, creating_filesystem
from oaknut.filesystem.host import import_host_file

from panasm import __version__

ROOT_DIRPATH = Path(__file__).resolve().parents[1]
DFS_LETTERS = {"rif": "r", "cmd": "e", "txt": "t"}
# In the zip, files are as Panos makes them on a server: of type Text, read and write for the owner, and read for others.
# The date is of 1986, as Panos 1.40 shows none after 1999.
ZIP_FILETYPE = 0xFFF
ZIP_ACCESS = 0x13
ZIP_DATESTAMP = datetime.datetime(1986, 12, 20, 12, 0)

DFS_INSTALL = """\
TO INSTALL IT on a hard disc, with this floppy in drive 0:

   dfs::0.install

or in drive 1:

   dfs::1.install -from dfs::1

That puts the program in $.PanosLib, so that you can type panasm in any
directory, and the examples in $.panasm, which becomes the current one.
Without a hard disc, type dfs::0.panasm instead of panasm.
"""
ADFS_INSTALL = """\
TO INSTALL IT on a hard disc, with this floppy in drive 0, which is 4 to
ADFS:

   adfs::4.$.install

or in drive 1:

   adfs::5.$.install -from adfs::5.$

That puts the program in $.PanosLib, so that you can type panasm in any
directory, and the examples in $.panasm, which becomes the current one.
"""
ZIP_INSTALL = """\
TO INSTALL IT on a file server, unpack the zip in the directory that has
PanosLib, with an archiver that keeps the files' types, such as SparkFS.
Its PanosLib has only panasm, and must join the one that is there, not
replace it. Then you can type panasm in any directory. The directory
panasm has this file and the examples: make it the current one.
"""
DISC_CONTENTS = """\
ON THIS DISC
  panasm-rif   the program          greet-s      an example for Panos
  install-cmd  copies it all        hello-s      two examples
  readme-txt   this file            count-s        for Pandora
  licence-txt  the licences         """
CONTENTS = {
    "ssd": DISC_CONTENTS + "pan-inc      Pandora's calls, which\n" + " " * 38 + "install names pandora-inc\n",
    "adl": DISC_CONTENTS + "pandora-inc  Pandora's calls\n",
    "zip": """\
THE FILES
  greet-s      an example for Panos         pandora-inc  Pandora's calls
  hello-s      two examples                 readme-txt   this file
  count-s        for Pandora                licence-txt  the licences
""",
}


def filled(filename: str, **values: str) -> bytes:
    """A document from panos/, with each @NAME@ line or word replaced."""
    text = (ROOT_DIRPATH / filename).read_text("ascii")
    for name, value in values.items():
        text = text.replace(f"@{name}@\n" if value.endswith("\n") else f"@{name}@", value)
    return text.encode("ascii")


def documents(kind: str, install: str, pcc_licence: str) -> dict[str, bytes]:
    """The documents and examples, by their names on Panos."""
    example = lambda filename: (ROOT_DIRPATH / "examples" / filename).read_bytes()
    return {
        "readme-txt": filled("panos/readme.txt", VERSION=__version__, INSTALL=install, CONTENTS=CONTENTS[kind]),
        "licence-txt": filled("panos/licence.txt", PANASM=(ROOT_DIRPATH / "LICENSE").read_text(), PCC=pcc_licence),
        "greet-s": example("panos-hello.s"),
        "hello-s": example("hello.s"),
        "count-s": example("count.s"),
        "pan-inc" if kind == "ssd" else "pandora-inc": example("pandora.inc"),
    }


def typed_path(name: str) -> list[str]:
    """Where Panos keeps DIRECTORY/NAME-TYPE on ADFS and file servers."""
    *dirnames, leaf = name.split("/")
    stem, kind = leaf.rsplit("-", 1)
    return [*dirnames, f"_{kind}", stem]


def write_dfs(output_filepath: Path, program: bytes, pcc_licence: str) -> None:
    files = {"panasm-rif": program,
             "install-cmd": filled("panos/install.cmd", FROM1="dfs::1", FROM="dfs::0", INC="pan-inc"),
             **documents("ssd", DFS_INSTALL, pcc_licence)}
    with DFS.create_file(output_filepath, ACORN_DFS_80T_SINGLE_SIDED, title="PANASM") as disc:
        for name, data in files.items():
            stem, kind = name.rsplit("-", 1)
            directory, leaf = (DFS_LETTERS[kind], stem) if kind in DFS_LETTERS else ("$", name)
            (disc.root / directory / leaf).write_bytes(data)
        print(f"{output_filepath.name}: {len(files)} files, {disc.free_sectors * 256} bytes free")


def write_adfs(output_filepath: Path, program: bytes, pcc_licence: str) -> None:
    files = {"panasm-rif": program,
             "install-cmd": filled("panos/install.cmd", FROM1="adfs::5.$", FROM="adfs::4.$", INC="pandora-inc"),
             **documents("adl", ADFS_INSTALL, pcc_licence)}
    with ADFS.create_file(output_filepath, ADFS_L, title=f"panasm {__version__}") as disc:
        for name, data in files.items():
            dirname, leaf = typed_path(name)
            if not (disc.root / dirname).exists():
                (disc.root / dirname).mkdir()
            (disc.root / dirname / leaf).write_bytes(data)
        print(f"{output_filepath.name}: {len(files)} files, {disc.free_space} bytes free")


def write_zip(output_filepath: Path, program: bytes, pcc_licence: str) -> None:
    files = {"PanosLib/panasm-rif": program,
             **{f"panasm/{name}": data for name, data in documents("zip", ZIP_INSTALL, pcc_licence).items()}}
    filesystem = create_filesystem(creating_filesystem(".zip"))
    filesystem.create(output_filepath, filesystem.default_geometry(".zip"), title="")
    with resolve_mount(f"{output_filepath}:", writable=True) as resolved:
        mount = resolved.mount
        made = set()
        for name, data in files.items():
            *dirnames, leaf = typed_path(name)
            directory = mount.default_directory()
            for dirname in dirnames:
                directory = mount.join(directory, dirname)
                if directory not in made:
                    mount.make_directory(directory, datestamp=ZIP_DATESTAMP)
                    made.add(directory)
            import_host_file(mount, mount.join(directory, leaf), data, AcornMeta(access=ZIP_ACCESS),
                             filetype=ZIP_FILETYPE, datestamp=ZIP_DATESTAMP)
    print(f"{output_filepath.name}: {len(files)} files, {output_filepath.stat().st_size} bytes")


def main(program_filepath: Path, pcc_licence_filepath: Path, output_dirpath: Path) -> None:
    program = program_filepath.read_bytes()
    pcc_licence = pcc_licence_filepath.read_text("ascii")
    output_dirpath.mkdir(parents=True, exist_ok=True)
    for kind, write in (("ssd", write_dfs), ("adl", write_adfs), ("zip", write_zip)):
        output_filepath = output_dirpath / f"panasm-{__version__}-panos.{kind}"
        output_filepath.unlink(missing_ok=True)
        write(output_filepath, program, pcc_licence)


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*map(Path, sys.argv[1:]))
