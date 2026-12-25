# panasm

[![CI](https://github.com/rob-smallshire/panasm/actions/workflows/ci.yml/badge.svg)](https://github.com/rob-smallshire/panasm/actions/workflows/ci.yml)
[![PyPI](https://img.shields.io/pypi/v/panasm.svg)](https://pypi.org/project/panasm/)
[![Python](https://img.shields.io/pypi/pyversions/panasm.svg)](https://pypi.org/project/panasm/)
[![Licence](https://img.shields.io/pypi/l/panasm.svg)](https://github.com/rob-smallshire/panasm/blob/master/LICENSE)
[![Docs](https://img.shields.io/badge/docs-github.io-blue)](https://rob-smallshire.github.io/panasm/)

A modern assembler for a legacy CPU: the National Semiconductor NS32000 family, in National's
own assembly syntax.

panasm's first job is writing test programs for the Acorn 32016 second processor, to settle
questions about the real NS32016's behaviour. It produces flat binaries with INF files, and
DFS and ADFS disc images that boot straight into a program under Acorn's Pandora ROM, and ZIP
archives that keep the programs' addresses for copying to an Econet file server.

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
- **Object modules for Panos**, with `--format aof`: Acorn's linker combines them with modules from its
  compilers, and with its C library.
- **Exact encodings**: the shortest displacement for every value, found by iteration, and never
  a substituted instruction. Checked against every worked example in National's manuals.

## Installing

```sh
uv tool install panasm
```

or `pip install panasm`. It needs Python 3.12 or later.

The assembler itself is written in C, and is also a small standalone program for machines without Python: download it for
Linux, macOS or Windows from [the releases](https://github.com/rob-smallshire/panasm/releases). They have a floppy for
[Panos](https://rob-smallshire.github.io/panasm/usage.html#panasm-on-panos) too, on the 32016 itself.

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
