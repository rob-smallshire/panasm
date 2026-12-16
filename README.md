# panasm

A modern assembler for a legacy CPU: the National Semiconductor NS32000 family, in National's
own assembly syntax.

panasm's first job is writing test programs for the Acorn 32016 second processor, to settle
questions about the real NS32016's behaviour. It produces flat binaries with INF files, and
ADFS disc images that boot straight into a program under Acorn's Pandora ROM, and ZIP
archives that keep the programs' addresses for copying to an Econet file server.

```
$ panasm asm examples/hello.s --disc hello.adl --boot
examples/hello.s: 21 bytes at H'1000, exec H'1000; wrote examples/hello, examples/hello.inf, hello.adl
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
- **Exact encodings**: the shortest displacement for every value, found by iteration, and never
  a substituted instruction. Checked against every worked example in National's manuals.

## Documentation

- [docs/syntax.md](docs/syntax.md): the assembly language.
- [docs/usage.md](docs/usage.md): the command line, diagnostics, and running programs under
  Pandora.
- [docs/sources.md](docs/sources.md): where the instruction data comes from.

## Development

```sh
uv sync
uv run pytest
```

The tests assemble every test vector of the specification (`tests/test_vectors.py`) and check
the assembler's layout, symbols, directives, diagnostics and command line.

## Licence

panasm is under the [MIT licence](LICENSE).
