# Using panasm

## Installing

With [uv](https://docs.astral.sh/uv/):

```sh
uv tool install panasm
panasm --help
```

or `pip install panasm`, in an environment with Python 3.12 or later. There are ready-built packages for Linux,
macOS and Windows. Elsewhere, installing it needs a C compiler.

For a machine without Python there is [a smaller program](#the-standalone-program), written in C alone.

## Assembling

```sh
panasm asm hello.s
```

writes `hello`, the binary, and `hello.inf`, its INF file. The binary is the bytes of the
program from its load address to its end, with no header. The INF file is one line in the
traditional format of BBC Micro archives and emulators:

```
HELLO       00001000 00001000 00000032
```

that is, the Acorn file name, the load address, the execution address and the length, in hex.

| Option | Meaning |
|---|---|
| `-o FILE` | The file to write. Default: the source without its extension, or with `.aof` for an object module |
| `--format aof` | Produce an object module for Panos's linker instead of a flat binary (see below) |
| `--timestamp TIME` | With `--format aof`: record a time in the object, as `now` or `"2026-12-31 23:59:59"` |
| `--load ADDRESS` | The load address, if the source has no `.org`. Addresses may be written `0x1000`, `&1000`, `H'1000` or in decimal |
| `--exec ADDRESS\|LABEL` | The execution address. Default: the source's `.entry`, otherwise the load address |
| `--name NAME` | The Acorn file name. Default: the output's name in upper case. ADFS allows 10 characters, and DFS 7 |
| `--no-inf` | Do not write the INF file |
| `--cpu SET` | The processor set (see `panasm cpus`). Default `32016` |
| `-l FILE` | Write a listing: each statement's address, bytes and source, then the symbol table |
| `-I DIR` | Search DIR for `.include` files, after the including file's own directory |
| `-D NAME[=VALUE]` | Define a numeric symbol, 1 by default, for example `-D ITERATIONS=1000` |
| `--no-errata` | Do not warn about code that triggers the published bugs of the NS32016, NS32081 Rev. D and NS32082 Rev. L |
| `--warnings-as-errors` | Fail on any warning |
| `--disc IMAGE` | Also put the program on a DFS or ADFS disc image |
| `--boot` | With `--disc`: make the disc run the program on SHIFT-BREAK |
| `--zip ARCHIVE` | Also put the program in a ZIP archive, for an Econet file server (see below) |

panasm exits with status 0 when it writes its output, and 1 when there are errors, in which
case it writes nothing.

## Diagnostics

panasm reports every error it can find in one run, not just the first, in source order:

```
error: the immediate 300 does not fit in 1 byte
  --> tests.s:15:17
   |
15 |         MOVB    300, R0
   |                 ^^^
   |
   = help: a 1-byte immediate holds -128 to 255
```

Each message names the file, line and column, underlines the text concerned, and where it can
explains the rule and suggests a fix: a misspelt mnemonic or symbol gets the nearest
matches, an instruction missing from the selected processor set names the sets that have it,
and Acorn-style syntax (`=5`, `&1F`) gets the National equivalent. A redefined symbol shows
both definitions. An error in an included file shows the `.include` that brought it in.

Colour is used when writing to a terminal; `--color` and `--no-color` override this.

## Running programs under Pandora

Pandora is the ROM of Acorn's 32016 second processor. It loads a program from the BBC's filing
system and starts it at the execution address. It needs no header or file format of its own
(see ns32k-research, `docs/analysis/pandora-executables.md`).

- Load programs at H'100 or above: Pandora uses H'00 to H'FF. H'1000 is a safe choice.
- Pandora enters the program with MOD = H'100, so SB comes from the double word at H'100.
  Either put a module descriptor there, or set SB yourself with `LPRD SB, ...` before using
  SB-relative addressing.
- A program called with `*RUN` cannot return to the caller. End it with the system call
  `OS_EXIT`: `SVC` followed by `.byte 17`.
- System calls are `SVC` followed by a byte holding the call number. [`pandora.inc`](examples.md#pandora-inc)
  names them.

`--disc` puts the program on a floppy disc image. The extension chooses the kind:

| Extension | Filing system | Size | File names |
|---|---|---|---|
| `.ssd` | Acorn DFS, 80 tracks, single-sided | 200 KB, up to 31 files | 7 characters |
| `.ads`, `.adm`, `.adl` | ADFS S, M or L | 160, 320 or 640 KB | 10 characters |

**Use `.ssd` if the BBC has ADFS 1.40,** the version that Acorn slowed down for the 32016. It has no floppy disc
support, so it can't read the ADFS images. Other versions of ADFS can.

DFS keeps only 18 bits of an address, and takes those from H'30000 up to mean the BBC's own memory. panasm
therefore refuses to put a program on an `.ssd` if it loads or starts at H'30000 or above.

The image is created if it does not exist; if it does, the program is added to it,
replacing any file of the same name. `--boot` writes a `!BOOT` file containing `*RUN NAME` and
sets the disc's boot option to EXEC, so SHIFT-BREAK runs the program:

```sh
panasm asm examples/hello.s --disc hello.ssd --boot
```

The same image works in emulators of the BBC Master with a 32016 second processor, and on the
real machine through a floppy emulator.

To collect several programs on one disc:

```sh
panasm asm test1.s && panasm asm test2.s
panasm disc tests.ssd test1 test2 --boot TEST1
```

`panasm disc` reads each program's INF file for its name and addresses. `--new` starts a fresh
image (and archive), and `--title` sets the disc's title. The images are written with
[oaknut](https://pypi.org/project/oaknut-adfs/), whose `disc` command can also list, extract
and modify them.

## Copying programs to an Econet file server

To run programs from a file server over Acorn NFS, put them in a ZIP archive as well:

```sh
panasm asm examples/hello.s --disc hello.adl --boot --zip hello.zip
panasm disc tests.adl test1 test2 --boot TEST1 --zip tests.zip
```

The archive holds the programs only, not `!BOOT`. Like a disc image, it is created if it does
not exist and otherwise updated, replacing members of the same name.

An ordinary ZIP file has nowhere to keep an Acorn file's load and execution addresses. panasm
writes each member as RISC OS does, with a SparkFS extra field that holds the addresses and the
access, and marks the archive as made by RISC OS. A RISC OS archiver (SparkFS, SparkPlug or
Info-ZIP) therefore unpacks the programs with their addresses intact, onto the file server or
any other Acorn filing system, so that `*RUN` loads each one at the right address. On other
systems, `unzip` extracts the bytes but loses the addresses; oaknut-zip's `extract` keeps them
as INF files.

## Object modules for Panos

Panos is the operating system of Acorn's 32016 second processor and Cambridge Workstation. Its `link`
command combines object modules, from panasm or from Acorn's compilers, with libraries:

```sh
panasm asm examples/panos-hello.s --format aof -o phello.aof
```

Copy `phello.aof` to the machine as Panos's `phello-aof`, which on a DFS disc is `o.phello`. Then, in Panos:

```
-> link phello c,pas
-> phello
Hello from panasm: the answer is 42
```

A program that uses Acorn's C library needs both `c` and `pas`, and exports a procedure called `main`.
[The assembly language](syntax.md#object-modules) describes the directives.

The same source always gives the same object, because panasm records no time in it unless `--timestamp`
asks for one. The linker accepts an object without a time. A listing (`-l`) shows the link table and the double
words that the linker will fill. The options for load and execution addresses, INF files, disc images and
ZIP archives don't apply to objects.

(the-standalone-program)=
## The standalone program

The assembler that `panasm asm` uses also builds as a program of its own, which needs only a C89 compiler with
32-bit `int`s. It accepts the same source, reports the same errors, and produces the same bytes.

Each [release on GitHub](https://github.com/rob-smallshire/panasm/releases) has it ready to run for Linux, macOS and
Windows, as `panasm-c`, and [for Panos](#panasm-on-panos). To build it yourself, from a copy of
[the source](https://github.com/rob-smallshire/panasm):

```sh
cc -O2 -o panasm-c core/*.c
./panasm-c -load 0x1000 -v -o hello examples/hello.s
```

| Option | Meaning |
|---|---|
| `-o FILE` | The file to write. There is no default |
| `-aof` | Produce an object module |
| `-load ADDRESS` | The load address, as `0x1000` or in decimal |
| `-cpu SET` | The processor set |
| `-module NAME` | The object module's name. Default: from the source's name |
| `-I PREFIX` | Where to look for `.include` files: put before their names, so it ends with a `/` (or on Panos, a `.`) |
| `-D NAME=VALUE` | Define a symbol. Default value: 1 |
| `-no-errata` | Do not warn about the chips' known bugs |
| `-werror` | Treat warnings as errors |
| `-v` | Say how much memory it used, and the load and execution addresses |

Each message takes one line, with its notes and help indented below, and does not quote the source. INF files, disc
images, ZIP archives and listings need the Python package.

(panasm-on-panos)=
### On Panos

A 32016 second processor can assemble its own programs. Each [release](https://github.com/rob-smallshire/panasm/releases) has
the program and the examples for it, in three forms:

| File | For |
|---|---|
| `panasm-VERSION-panos.ssd` | Any machine: a DFS floppy. Put it in drive 0 and type `dfs::0.install` |
| `panasm-VERSION-panos.adl` | A 32016 of 8 or 10 MHz: an ADFS floppy. Put it in drive 0 and type `adfs::4.$.install`. The ADFS for a 6 MHz 32016 can't read floppies |
| `panasm-VERSION-panos.zip` | An Econet file server: unpack it as below |

The installers put the program in `PanosLib` on the hard disc, and the examples in `$.panasm`, which becomes the current
directory. The zip has two directories, `PanosLib` and `panasm`. Unpack it in the directory of the file server that has `PanosLib`, with
an archiver that keeps RISC OS file types, such as SparkFS. Its `PanosLib` has only panasm, and must join the one that is
there, not replace it.

From the DFS floppy, for example:

```text
-> dfs::0.install
-> panasm +aof +o greet.aof greet.s
-> link greet c,pas
-> greet
Hello from panasm: the answer is 42
```

`copy readme-txt` then shows the instructions. The options are those above, with `+` for the `-`, which Panos would take
for an option of its own. For the same reason `greet.s` is typed for the file `greet-s`. With quotes round all the
arguments, `panasm "-aof -o greet-aof greet-s"` works too. In a source, `.include "pandora.inc"` reads
`pandora-inc`, from the source's own directory.

It is compiled with [panos-pcc-ns32k](https://github.com/rob-smallshire/panos-pcc-ns32k), whose command `pcc` can use it.
All three are tested on Panos 1.40, emulated by [Beebium](https://github.com/rob-smallshire/beebium), with a hard disc in
place of the file server. They haven't been tried on a real machine or a real Econet yet.

## Using panasm as a library

```python
from panasm.assembler import Assembler
from panasm.diagnostics import DiagnosticSink, render

sink = DiagnosticSink()
result = Assembler("32016", sink=sink).assemble_text(".org H'1000\nMOVQD 3, R0\n")
if result is None:
    for diagnostic in sink.diagnostics:
        print(render(diagnostic))
else:
    print(result.origin, result.image.hex(" "))
```

With `output_format="aof"`, `image` is the object module's bytes, and `module` describes its areas and
link table.
