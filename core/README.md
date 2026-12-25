# panasm's core in C

This is panasm's assembler, in portable C89, so that it runs on Panos as well as on modern machines. It turns
source text into a flat binary or an Acorn object module, and reports diagnostics. It has two users:

- the `panasm` Python package, through the extension module `src/panasm/_core.c`;
- a small standalone program, `pamain.c`, which needs nothing else. `docs/usage.md` describes its options.

It replaced an assembler written in Python, whose last release was panasm 0.3.1. The two gave the same results.

| File | Contents |
| --- | --- |
| `pa.h` | the interface: the only header a host needs |
| `paint.h` | what the core's files share |
| `pautil.c` | numbers, memory, messages, "did you mean" |
| `palex.c`, `papars.c`, `paexpr.c` | tokens, statements and operands, expressions |
| `paflt.c` | floating-point constants, in integer arithmetic |
| `paenc.c`, `patab.c` | instruction encoding and warnings, and the instruction table |
| `padir.c` | directives |
| `paasm.c` | symbols, layout, passes |
| `paaof.c` | Acorn object modules |
| `paview.c` | symbols, links and relocations, for a listing |
| `paio.c`, `pamain.c` | the standalone program: its files, and its command line |

`patab.c` is generated from `src/panasm/data/instructions.tsv`, by `uv run python core/gentab.py`.

## Building

```sh
cc -std=c89 -O2 -o panasm-c core/*.c
./panasm-c -aof -o hello.aof examples/panos-hello.s
```

The extension module leaves out `paio.c` and `pamain.c`. The standalone program doesn't call `paview.c`, so a build
for a small machine can leave that out.

`tests/test_core.py` checks that the program and the package agree.

## Rules

- C89, with nothing beyond it. `int` has 32 bits and `short` 16; `long` is used for nothing that matters.
  Plain `char` may be signed or unsigned. No floating-point arithmetic, and no 64-bit integers.
- Panos limits file names to 7 characters on DFS, and its linker ignores case: external names start `pa_`.
- Only `paio.c` does input and output.
- Every error in a statement abandons it with `longjmp`, to `run_statement()` or `parse()`. Nothing may be
  held across a call that can fail except in the two arenas.
- An NS32016 executes well under a million instructions a second, and a function call is one of its slower
  ones. The hot paths use tables and macros for that reason.
