# Sources

panasm is standalone, but its instruction data and its syntax come from the specification of
the ns32k-research project, which derives them from National Semiconductor's manuals and
datasheets and checks them against independent sources. This file records what was copied, and
from where, so that the copies can be brought up to date.

## Copied data

From ns32k-research at commit `74743db` (10 December 2026):

| File here | Copied from | What it is |
|---|---|---|
| `src/panasm/data/instructions.tsv` | `docs/spec/instructions.tsv` | The instruction table: one row per family, with its encoding, operands and the processor that introduced it |
| `tests/data/test-vectors.tsv` | `docs/spec/test-vectors.tsv` | The worked examples of the ISR and ISM21, with their bytes |
| `tests/data/test-vectors-embedded.tsv` | `docs/spec/test-vectors-embedded.tsv` | Encodings for the embedded processors, from their datasheets |

The table's header comments define its grammar. `src/panasm/isa.py` loads it, following the
specification's `tools/spec/nsisa.py`. The processor sets, procreg and MMU register tables in
`isa.py` follow the specification's chapters 1 and README ("Processor sets").

To update, copy the three files again, run `uv run pytest`, and record the new commit here.

## The specification's chapters

The rules panasm implements are in the specification's:

- chapter 1, the machine model: registers, procreg and mmureg codes;
- chapter 2, the encoding: instruction layout, addressing modes, displacements, immediates and
  implied operands;
- chapter 4, the assembly language, which [syntax.md](syntax.md) follows. Its sources are the
  ISR's notation (Table 4-2), National's GENIX assembler and its manual (GENIXAS), and the
  CSD-32000 assembler, an independent implementation of the same language.

The warnings about silicon bugs come from the specification's 4.9, after National's *User
Information* sheets of 1985 (UI85).

What some warnings say about real silicon comes from ns32k-probe's runs on an Acorn 32016
second processor with an NS32016 Rev. K and an NS32081 Rev. D, recorded in ns32k-probe's
`results/2026-12-11-cruxinc/`:

- PROBE (2026-12-11): the unconditional codes behave as the datasheets say (OI-1), so panasm no
  longer warns about them; branches wrap at 24 bits (OI-2); MEIi and DEIi pair Rn with
  R(n XOR 1) (OI-5).
- PROBE3 (2026-12-14): a MOVMi or CMPMi length over 16 bytes is taken modulo 16.
- PROBE4 (2026-12-15): the NS32081 Rev. D errata for MOVLF of zero and for ROUND, TRUNC and FLOOR
  are confirmed. The NS32016 Rev. N errata for indexed addresses (8 checks) and shifts to TOS
  (12 checks) did not appear on the Rev. K.

Which revisions have which bug is from National's later sheets, collected in February 1989
(`bug_sheets.pdf` on cpu-ns32k.net).

## Pandora

`examples/pandora.inc` takes the system call names and numbers from Acorn's *Pandora
Definition* (Issue B, 1984), which agree with the dispatch table of the Pandora V2.00 ROM. Both
are described in ns32k-research's `docs/analysis/pandora-definition-1984.md` and
`docs/analysis/pandora-executables.md`. Neither document nor ROM is included: they are Acorn
copyright.
