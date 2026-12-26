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

- `core/`: the assembler itself, in portable C89; see `core/README.md`. It also builds as a standalone program,
  for machines without Python, Panos among them.
- `src/panasm/_core.c`: the core as an extension module, built by `setup.py` for Python's stable ABI.
- `src/panasm/assembler.py`: the library's interface (`Assembler`, `Assembly`), around the extension.
- `src/panasm/isa.py`: the instruction table (`data/instructions.tsv`) and processor sets. After changing
  either, run `uv run python core/gentab.py`, which generates the core's copy.
- `src/panasm/output.py`, `cli.py`: output files, DFS and ADFS images (through oaknut), the command line.
- `panos/`: the documents and installer for Panos. `scripts/make-panos-discs.py` puts them and the program on a DFS floppy,
  an ADFS floppy and in a zip for a file server, and `scripts/test-panos-discs.py` tests each on an emulated machine. CI builds it with a tagged version of `panos-pcc-ns32k`.
- `src/panasm/diagnostics.py`: spans, diagnostics and their rendering.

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
