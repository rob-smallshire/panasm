# panasm

[![CI](https://github.com/rob-smallshire/panasm/actions/workflows/ci.yml/badge.svg)](https://github.com/rob-smallshire/panasm/actions/workflows/ci.yml)
[![PyPI](https://img.shields.io/pypi/v/panasm.svg)](https://pypi.org/project/panasm/)
[![Python](https://img.shields.io/pypi/pyversions/panasm.svg)](https://pypi.org/project/panasm/)
[![Licence](https://img.shields.io/pypi/l/panasm.svg)](https://github.com/rob-smallshire/panasm/blob/master/LICENSE)
[![Docs](https://img.shields.io/badge/docs-github.io-blue)](https://rob-smallshire.github.io/panasm/)

A modern assembler for the NS32000 family, which can produce flat binaries runnable from Acorn's Pandora, or object modules
for Acorn's Panos. The panasm assembler uses National's own assembly syntax, and can be run on modern computers as a
cross-assembler, or natively on Panos itself.

```
$ panasm asm examples/hello.s --disc hello.ssd --boot
examples/hello.s: 21 bytes at H'1000, exec H'1000; wrote examples/hello, examples/hello.inf, hello.ssd
```

- **National's syntax**, as in the *Series 32000 Instruction Set Reference Manual* and the
  GENIX assembler: `MOVD 4(SB), -8(FP)`, `H'FF`, `*+10`, `.double`, labels that carry their
  addressing mode.
- **Every instruction** of the NS32016, NS32081 FPU and NS32082 MMU, plus the NS32381, NS32532,
  and the embedded NS32CG16, CG160, GX32 and GX320, selected with `--cpu`.
- **Diagnostics that explain**: every error in one run, with the source line underlined, the
  rule, and a suggested fix.
- **No 1980s limits**: symbols of any length, all characters significant; mnemonics
  case-insensitive, symbols case-sensitive.
- **Ready to run under Pandora**: DFS and ADFS disc images that boot straight into a program, INF files, and ZIP archives
  that keep the programs' addresses for copying to an Econet file server.
- **Object modules for Panos**, with `--format aof`: Acorn's linker combines them with modules from its
  compilers, and with its C library.
- **Exact encodings**: the shortest displacement for every value, found by iteration, and never
  a substituted instruction. Checked against every worked example in National's manuals.

## Installing

```sh
uv tool install panasm
```

or `pip install panasm`. It needs Python 3.12 or later.

The assembler itself is written in C, and is also a small standalone program, `panasm-c`, for machines without Python.
[The releases](https://github.com/rob-smallshire/panasm/releases) have it for Linux, macOS and Windows, and for
Panos, Acorn's operating system for the 32016 itself.

## Using panasm on macOS

Linux and Windows are the same. Put this program for Acorn's Pandora ROM in `hello.s`:

```
OS_EXIT:   .equ  17                     ; Pandora's system calls
OS_INLINE: .equ  21

        .org    H'1000                  ; the load address
        .entry  start

start:  SVC                             ; write the string that follows
        .byte   OS_INLINE, message_end - message
message:
        .byte   'Hello, world!'
message_end:
        SVC                             ; return to Pandora's prompt
        .byte   OS_EXIT
```

Assemble it, and make a floppy that boots into it:

```
$ panasm asm hello.s --disc hello.ssd --boot
hello.s: 18 bytes at H'1000, exec H'1000; wrote hello, hello.inf, hello.ssd
```

On a BBC Micro with a 32016 second processor, real or emulated, put `hello.ssd` in drive 0 and press SHIFT-BREAK. Or, at
Pandora's `*` prompt:

```
*DISC
*RUN HELLO
Hello, world!
```

`panasm-c` makes the same binary, without the INF file or the disc image:

```
$ panasm-c -v -o hello hello.s
```

[Using panasm](https://rob-smallshire.github.io/panasm/usage.html) describes the other commands and options.

## Using panasm on Panos

[The releases](https://github.com/rob-smallshire/panasm/releases) have panasm for Panos in three forms:

| File | For |
|---|---|
| `panasm-VERSION-panos.ssd` | Any machine: a DFS floppy. Put it in drive 0 and type `dfs::0.install` |
| `panasm-VERSION-panos.adl` | A 32016 of 8 or 10 MHz: an ADFS floppy. Put it in drive 0 and type `adfs::4.$.install`. The ADFS for a 6 MHz 32016 can't read floppies |
| `panasm-VERSION-panos.zip` | An Econet file server: unpack it as described below |

The installers put the program in `PanosLib` on the hard disc, and the examples in `$.panasm`, which becomes the current
directory.

The zip has two directories, `PanosLib` and `panasm`. Unpack it in the directory of the file server that has `PanosLib`, with
an archiver that keeps RISC OS file types, such as SparkFS. Its `PanosLib` has only panasm, and must join the one that is
there, not replace it. Then make its `panasm` the current directory.

`greet-s`, one of the examples, calls Acorn's C library to print a message. Assemble it, link it and run it:

```
-> panasm +aof +o greet.aof greet.s
-> link greet c,pas
-> greet
Hello from panasm: the answer is 42
```

Three things differ from other systems:

- **Options start with `+`**, as Panos would take `-` for an option of its own.
- **Type `greet.s` for the file `greet-s`**, for the same reason. Or put quotes round all the arguments, and type them as
  they are: `panasm "-aof -o greet-aof greet-s"`.
- **`+o` is always needed**, as there is no default name for the output.

Programs for Pandora can be assembled here too: `panasm +v +o hello hello.s` makes a flat binary, and shows its load and
execution addresses. It won't run under Panos.

`copy readme-txt` shows the instructions, and [the
documentation](https://rob-smallshire.github.io/panasm/usage.html#panasm-on-panos) has more. All three are tested on an
emulated machine, with a hard disc in place of the file server. They haven't been tried on a real one yet.

## Documentation

- [Using panasm](https://rob-smallshire.github.io/panasm/usage.html): the command line, diagnostics, and running programs under
  Pandora.
- [The assembly language](https://rob-smallshire.github.io/panasm/syntax.html).
- [Examples](https://rob-smallshire.github.io/panasm/examples.html).
- [Sources](https://rob-smallshire.github.io/panasm/sources.html): where the instruction data comes from.

The [NS32000 Guide](https://rob-smallshire.github.io/ns32000-guide/) describes the processors themselves.

[ns32k-probe](https://github.com/rob-smallshire/ns32k-probe) is a large example of panasm at work: programs that measure how a
real NS32016 behaves, run on an Acorn 32016 second processor.

## Development

```sh
uv sync
uv run pytest
uv run --group docs sphinx-build -n -W docs docs/_build
```

The assembler is in `core/`, in C89, so this needs a C compiler. `src/panasm` holds the Python package around it:
the command line, the rendering of diagnostics, and disc images.

The tests assemble every test vector of the specification (`tests/test_vectors.py`) and check
the assembler's layout, symbols, directives, diagnostics and command line.

To release, `uv run bump-my-version bump patch` (or `minor`, `major`) sets the version, commits and tags it.
Pushing the tag builds wheels for Linux, macOS and Windows, runs the tests against them, then publishes to PyPI
and updates the documentation.

## Licence

panasm is under the [MIT licence](https://github.com/rob-smallshire/panasm/blob/master/LICENSE).
