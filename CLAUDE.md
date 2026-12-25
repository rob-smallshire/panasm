# CLAUDE.md

panasm is an assembler for the NS32000 family, in National Semiconductor's syntax, written to
produce test programs for the Acorn 32016 second processor running Pandora. Its sibling project
`~/Code/ns32k-research` holds the specification it implements (`docs/spec/`), and the analysis
of Pandora (`docs/analysis/pandora-executables.md`).

## Commands

```sh
uv sync
uv run pytest                       # all tests; every test vector must pass
uv run panasm asm examples/hello.s --disc /tmp/hello.ssd --boot
```

## Layout

- `src/panasm/lexer.py`: tokens of one line, with spans.
- `src/panasm/expr.py`: expression trees, and values with kinds (number, address, float,
  register, addressing mode).
- `src/panasm/parser.py`: statements and operand syntax.
- `src/panasm/encoder.py`: instruction encoding, operand checks and warnings.
- `src/panasm/assembler.py`: passes, symbols, layout and directives.
- `src/panasm/aof.py`: Acorn Object Format modules, for Panos's linker (`--format aof`).
- `src/panasm/isa.py`: the instruction table (`data/instructions.tsv`) and processor sets.
- `src/panasm/output.py`, `cli.py`: output files, DFS and ADFS images (through oaknut), the command line.
- `src/panasm/diagnostics.py`: spans, diagnostics and their rendering.
- `core/`: the assembler in C89, for Panos and to replace the Python one; see `core/README.md`.

## Rules

- `data/instructions.tsv` and `tests/data/*.tsv` are copies from ns32k-research. Change them
  there and copy them again, recording the commit in `docs/sources.md`; do not edit the copies.
- The syntax follows National's (the ISR and GENIX), not Acorn's. Extensions are marked as such
  in `docs/syntax.md`, which must stay in step with the code.
- Every error must point at the source text concerned, and should say how to fix it. Add a test
  for each new diagnostic.
- Use the name suffixes `_filepath`, `_dirpath`, `_filename` and `_dirname`, never `_dir` or
  `_file`.
- Branch `master`. Never push. Rob decides when to release, and the version.
- `docs/` is also the Sphinx site, built with warnings as errors.
