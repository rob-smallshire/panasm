# panasm assembly language

panasm's syntax is National Semiconductor's own, as far as it can be recovered. The operand
notation is that of National's *Series 32000 Instruction Set Reference Manual* (1984, here ISR),
Table 4-2. The lexical rules, expressions and directives are those of National's GENIX assembler
`as` (1983), as its *Assembler Reference Manual* (GENIXAS) describes it and its source
implements it. Where National's tools left a choice open, panasm makes one and this document
says so. Where panasm goes beyond National, the feature is marked **extension**.

It is not the syntax of Acorn's 32000 assembler, although Acorn's machines are panasm's first
target. The differences are listed at the end.

This document describes what panasm implements. The full specification it follows, with its
sources, is chapter 4 of the ns32k-research specification (see [sources.md](sources.md)).

## A first program

```
; hello.s: print a greeting under Pandora, then return to Pandora's * prompt.

        .include "pandora.inc"

        .org    H'1000                  ; load address
        .entry  start

start:  SVC
        .byte   OS_INLINE, message_end - message
message:
        .byte   'Hello from the NS32016', 13, 10
message_end:
        SVC
        .byte   OS_EXIT
```

## Lines

```
[label: ...] [mnemonic-or-directive [operand {, operand}]] [; comment]
```

- A comment runs from `;` to the end of the line, except inside a character constant.
- A label is a symbol followed by `:`. Several labels may precede one statement, and a line may
  hold only labels. `name::` marks a label as exported in National's syntax. panasm produces
  flat binaries, which have nothing to export, so it treats `::` as `:`.
- Labels may start in any column, and statements may be indented or not.
- Mnemonics, directives, register names and reserved words are case-insensitive: `movd`,
  `MOVD` and `MovD` are the same. Symbols are case-sensitive: `Loop` and `loop` are different
  symbols. When the two are confused, panasm's error message says so.
- One statement per line.

## Symbols

A symbol starts with a letter, `_`, `.` or `%`, and continues with letters, digits, `_`, `.`
or `%`. There is no limit on length, and every character is significant.

These words are reserved, and cannot be symbols (in any case):

```
R0-R7  F0-F7  FP  SP  SB  PC  TOS  EXT
UPSR  US  PSR  INTBASE  MOD
DCR  BPC  DSR  CAR  USP  CFG
BPR0  BPR1  PF0  PF1  SC  MSR  BCNT  PTB0  PTB1  EIA
MCR  TEAR  IVAR0  IVAR1  BAR  BMR  BDR  BEAR
AND  OR  XOR  NOT  COM  SHL  SHR
```

`L0` to `L7`, the 64-bit floating-point registers of the NS32381 and later, aren't reserved, because many
programs have labels like `L1`. They are registers only in a 64-bit floating-point operand, only for a processor set
that has them, and only if the program doesn't define a symbol of that name. `L3` and `F3` then mean the same there.

Option words such as `U`, `W`, `B`, `DA` and `S` are not reserved. They are recognised only in
the operands of the instructions that take them.

## Numbers

| Form | Radix | Example | Notes |
|---|---|---|---|
| digits | 10 | `100`, `-5` | |
| `D'` digits | 10 | `D'100` | |
| `H'` or `X'` digits | 16 | `H'FF00`, `X'1F` | |
| `B'` digits | 2 | `B'10100010` | |
| `O'` or `Q'` digits | 8 | `O'777` | |
| `0x`, `0b`, `0o` digits | 16, 2, 8 | `0x1F` | **extension** |

The prefix letter may be either case. `_` may separate digits in any number, as in
`H'FFFF_0000` (**extension**).

Hexadecimal, binary and octal constants are 32-bit patterns, so `H'FFFFFFFF` is -1 and `H'FF`
is 255. Arithmetic is 32-bit two's complement.

**Floating-point constants** have a point or an exponent: `1.5`, `2.0E-3`, `1E6`. They are
allowed where an operand or directive expects a float. An integer there is converted, so
`MOVF 2, F0` loads 2.0. An exact bit pattern is written `F'` and 8 hex digits for a 32-bit float,
or `L'` and 16 for a 64-bit one: `F'3FC00000` is 1.5.

**Character constants** are written `'c'` or `"c"`. A quote inside one is written twice:
`'it''s'`. In an expression, a constant of up to four characters is a number whose memory image
is the characters in order. So `'A'` is 65, and `MOVD 'done', 0(R0)` stores the four bytes of
"done". In `.byte`, a string of any length gives one byte per character.
Outside ASCII, it gives the bytes that the source file holds: two for `é` in a UTF-8 file.

## Expressions

Precedence, from highest to lowest:

| Level | Operators | Associativity |
|---|---|---|
| unary | `+` `-` `COM` (bitwise complement) `NOT` (complements bit 0) | right |
| multiplicative | `*` `/` `MOD` `AND` `SHL` `SHR` | left |
| additive | `+` `-` `OR` `XOR` | left |

Parentheses group. As in Pascal, `AND` binds like `*`, and `OR` and `XOR` like `+`.

- `/` rounds toward minus infinity, and `a MOD b` is `a - (a/b)*b`, so it has the sign of `b`.
  Division by zero is an error.
- `NOT` is GENIX's: it complements bit 0 only, so `NOT 0` is 1 and `NOT 1` is 0. Use `COM` for
  the bitwise complement.
- `SHR` is a logical shift.
- `*` as a factor is the **location counter**: the address of the first byte of the current
  instruction or directive. `*+10` in a branch is 10 bytes on from the branch's first byte,
  which is exactly what the encoding holds.

**Length attributes.** A term may carry `:B`, `:W` or `:D` to force the size of the displacement
it becomes: 1, 2 or 4 bytes. `BR next:W` uses a 2-byte displacement whatever the distance, and
`MOVD 4:D(FP), R0` a 4-byte one. A forced size too small for the value is an error. Put the
attribute on a single term or a parenthesised expression, `(L+4):W`, because National's own
manual and assembler disagree about its precedence.

## Values have kinds

Following National's GENIX assembler, a symbol's value is not just a number. It has a kind, and
the kind decides what a symbol means when it stands alone as an operand:

| Defined by | Kind | As an operand |
|---|---|---|
| a label, or `*` | address | program-relative: `*+(label - *)` |
| `name: .equ` number | number | an immediate |
| `name: .equ R3` | register | the register R3 |
| `name: .equ -8(FP)` | addressing mode | `-8(FP)` |
| `name: .equ 4(12(SB))` | addressing mode | `4(12(SB))` |
| a numeric literal | number | an immediate |

Consequences:

- `MOVD counter, R0` loads the double word at `counter`. It never loads the address. Use
  `ADDR counter, R0` for the address, or `MOVD @counter, R0` to use its absolute address.
- An address plus or minus a number is an address. The difference of two addresses is a
  number: `.byte end - start`.
- Arithmetic on an addressing mode applies to its offset: with `buf: .equ -8(FP)`, `buf+4` is
  `-4(FP)`. Two modes with the same base can be subtracted to give a number.
- A register alias can be used wherever a register can: `count: .equ R3` then `ADDQD 1, count`,
  `4(count)`, and as an index, `table[count:D]`.
- A symbol bound to an FP, SP or SB location used as the base of a displacement gives memory
  relative mode: with `p: .equ 12(FP)`, `0(p)` is `0(12(FP))`.
- A label cannot be the displacement of a register-relative operand: `table(R1)` is an error,
  because a program-relative address is not an offset. Write `@table` for its absolute address,
  `table[R1:B]` to index from it, or `(table - base)(R1)` for an offset.

Symbols may be used before they are defined. panasm resolves them by assembling the program
repeatedly (see "Displacements" below).

## Operands

### General operands

These are the ISR's forms:

| Mode | Form | Example |
|---|---|---|
| Register | `R0`-`R7`, or `F0`-`F7` for a floating-point operand, or `L0`-`L7` for a 64-bit one on an NS32381 or later | `MOVD R0, R1` |
| Register relative | `disp(Rn)` | `MOVD 8(R1), R0` |
| Memory space | `disp(FP)`, `disp(SP)`, `disp(SB)` | `ADDD 4(SB), -4(FP)` |
| Memory relative | `disp2(disp1(FP))`, also with `SP`, `SB` | `JSR 0(4(SB))` |
| Immediate | an expression whose value is a number | `ADDB 5, R0` |
| Absolute | `@expr` | `MOVB @H'FFFFF0, R1` |
| External | `EXT(index)+offset` | `LXPD EXT(3), TOS` |
| Top of stack | `TOS` | `MOVD R0, TOS` |
| Program memory | a label, `*+disp`, `*-disp`, or `disp(PC)` | `CASEB *+4[R7:B]` |
| Scaled index | `base[Rn:B]`, `:W`, `:D`, `:Q` | `MOVD table[R1:D], R0` |

- A missing displacement means 0: `(R1)` is `0(R1)`, and `(4(FP))` is `0(4(FP))`.
- The operand's length comes from the instruction: `B`, `W` or `D` for integers, `F` or `L`
  for floats. Whether a register field means `Rn` or `Fn` follows from that length, and naming
  the wrong kind of register is an error.
- An immediate is allowed only where the operand is read. `MOVD R0, 5` is an error: write
  `@5` for absolute address 5.
- An immediate must fit the operand's length, as a signed or an unsigned number: -128 to 255
  for a byte.
- In an address operand (ADDR, JUMP, JSR, CXPD, MOVM, ...), a register means the address in
  the register: `JUMP R3` jumps to the address in R3.
- The base of scaled indexing cannot be an immediate or another scaled index.

### Branch targets

Bcond, BR, BSR and ACBi take the target, not the displacement: a label, or `*+n` / `*-n` for a
distance from the instruction's first byte. A plain number is an error, because it would be
ambiguous. `JUMP @address` jumps to an absolute address.

### Other implied operands

| Kind | Syntax | Example |
|---|---|---|
| quick | an expression from -8 to 7 | `ADDQD -1, R0` |
| reg | `R0`-`R7` or a register alias | `CHECKB R0, 4(SB), R2` |
| RET, RXP, RETT, ENTER size | an expression | `RET 16` |
| CXP | `EXT(n)` | `CXP EXT(1)` |
| MOVMi, CMPMi length | the number of elements, not bytes | `MOVMW 10(R0), 16(R1), 4` |
| EXTi, INSi length | the field length, 1 to 32 | `EXTW R0, 0(R1), R2, 7` |
| EXTSi, INSSi | offset 0 to 7, then length 1 to 32 | `EXTSW 16(SB), R2, 4, 7` |
| register list | `[R0, R2, R7]`, in any order; `[]` is allowed | `SAVE [R3, R4]` |
| procreg | `UPSR` (or `US`), `FP`, `SP`, `SB`, `PSR`, `INTBASE`, `MOD`; and on the 32532 `DCR`, `BPC`, `DSR`, `CAR`, `USP`, `CFG` | `LPRD SB, R0` |
| mmureg | the MMU's register names, for the processor set | `LMR PTB0, R0` |
| cfglist | `[I, M, F, C]`, any subset, brackets required; `DE` on the NS32CG160 | `SETCFG [I, F]` |

### Options

**String instructions.** MOVSi, CMPSi and SKPSi, and their translated forms MOVST, CMPST and
SKPST, take the options `B` (backward), `U` (until match) and `W` (while match) as separate
operands, in any order: `SKPSB U`, `MOVSD B, W`. `U` and `W` cannot be combined. GENIX's suffix
form is accepted too: `SKPSBU` is `SKPSB U`.

**CINV** (NS32532) takes `A`, `I` and `D` before its address operand: `CINV A, I, R3`.

**Graphics block transfers** (NS32CG16): `IA` or `DA`, and `S` or `-S`, in any order;
the defaults are `IA` and `S`: `BBOR DA, -S`. `TBITS` takes `0` or `1`.

### Conditions

Bcond and Scondi take the condition in the mnemonic: `BEQ`, `SNED`. The conditions are `EQ`,
`NE`, `CS`, `CC`, `HI`, `LS`, `GT`, `LE`, `FS`, `FC`, `LO`, `HS`, `LT` and `GE`. The two codes
the ISR leaves unnamed are written `BUF` (branch never), `SUTi` and `SUFi`. `BUT` is accepted as
a synonym for `BR`. The ISR doesn't name these codes, but the datasheets define them
(32C032DS 61), and an NS32016 Rev. K behaves as the datasheets say: `BUF` never branches, and
`SUTi` and `SUFi` store 1 and 0.

### Aliases

`LXPD EXT(n), dest` is ADDR `EXT(n)+0`, dest, as in the ISR.

## Displacements

Every displacement panasm chooses is the shortest of 1, 2 or 4 bytes that holds its value,
unless a length attribute fixes it. Branch distances depend on the sizes of the instructions
in between, so panasm assembles the program repeatedly. Every displacement starts at 1 byte,
and any that no longer fits grows. Displacements never shrink, so this always settles. National's
assembler worked the same way.

panasm assembles the instruction written. It never substitutes a shorter one, such as MOVQD for
`MOVD 3, R0`. The same source always gives the same bytes.

## Directives

Directive names are case-insensitive.

### Data

| Directive | Emits |
|---|---|
| `.byte e, ...` | 1 byte each. A string gives one byte per character |
| `.word e, ...` | 2 bytes each, little-endian |
| `.double e, ...` | 4 bytes each, little-endian |
| `.sbyte`, `.sword`, `.sdouble` | as `.byte` etc., but values must fit as signed numbers |
| `.float f, ...` | 4-byte IEEE single precision |
| `.long f, ...` | 8-byte IEEE double precision. *Long* means long float, as in the `L` suffix, not a 32-bit integer |
| `.blkb [n]`, `.blkw [n]`, `.blkd [n]`, `.blkq [n]` | n units of 1, 2, 4 or 8 zero bytes; n defaults to 1 |
| `.blkf [n]`, `.blkl [n]` | n floats of 4 or 8 bytes |
| `.align n[, k]` | zero bytes up to the next address that is k modulo n |

A value may carry a repeat count in brackets: `.byte [10] 0` emits ten zero bytes. Data in
memory is little-endian, unlike the displacements and immediates inside instructions.

### Symbols and layout

| Directive | Meaning |
|---|---|
| `name: .equ value` | Bind a name to a number, address, float, register or addressing mode |
| `.org address` | Set the location counter. The first `.org`, before any code or data, sets the program's load address. A later one pads forward with zero bytes, and cannot move back. **extension** |
| `.entry label` | The program's execution address, recorded in its INF file. **extension** |
| `.include "file"` | Read another source file here. It is searched for beside the including file, then in the directories given with `-I`. **extension** |
| `.dsect [start]` ... `.endseg` | A dummy section: labels inside are offsets from `start` (default 0), and only `.blk` and `.align` are allowed. For record layouts |
| `.program` | Accepted. All code is program-relative already |

`.org`, `.entry` and `.include` are panasm's. National's assemblers produced relocatable object
files and left placement to the linker. panasm produces flat binaries, which must say where they
go.

### Not yet supported

National's module directives `.static`, `.loc`, `.module`, `.import`, `.importp`, `.export`,
`.exportp` and `.comm`, the procedure directives `.proc`, `.returns`, `.var`, `.begin` and
`.endproc`, and `.field` are recognised, and reported as not yet supported. The listing
directives `.title`, `.subtitle`, `.eject`, `.list`, `.nolist` and `.width`, and the debugger
directives (`.stab`, `.source`, ...), are accepted and ignored.

## Processor sets

`--cpu` selects which instructions and registers exist (`panasm cpus` lists them):

| Set | Processors |
|---|---|
| `32016` (default) | NS32016 with NS32081 FPU and NS32082 MMU: the Acorn 32016 second processor |
| `32016+32381` | NS32016 with an NS32381 FPU, whose long operands may use odd registers |
| `32532` | NS32532: adds CINV and the 32532's processor and MMU registers |
| `32CG16`, `32CG160` | NS32CG16, NS32FX16, NS32CG160: graphics instructions; no MMU, MOVSU or MOVUS |
| `32GX32`, `32GX320` | NS32GX32, NS32GX320: the 32532 without its MMU; the GX320 adds MULWD, CMULD, CMACD, MACTD |

Format 15 (custom slave) instructions are not supported yet.

## Warnings

panasm warns about code that is valid but known to cause trouble:

- 4-byte displacements beyond ±(2^24-1) on the NS32016, which the 1984 ISR calls undefined.
  (On a Rev. K, branches with such displacements wrapped at 24 bits.)
- A double-length operand of MEIi or DEIi in an odd register. (A Rev. K paired Rn with
  R(n XOR 1), so R1 with R0.)
- A MOVMi or CMPMi block of more than 16 bytes, which the ISR forbids (ISR 3-29). panasm still
  encodes the length as written, so that test programs can use it; a Rev. K used only the low
  4 bits of the encoded length, so the block was shorter than asked.
- A floating-point immediate that is a reserved operand (an infinity, a NaN or a denormalized
  number) in any instruction but MOVF or MOVL, which traps on it (ISR 3-13).
- For the `32016` sets, the bugs National documented in its *User Information* sheets of 1985 to 1987
  for the NS32016, NS32081 Rev. D and NS32082 Rev. L. Those of the NS32016 are in Revs. M and N, and not listed
  for the later R and S, unless it says otherwise. They are:
  - FLOOR, ROUND and TRUNC from L to B or W with an immediate source, which can deadlock the
    CPU and FPU;
  - LSHW, LSHD, ASHW and ASHD with destination TOS (not seen on a Rev. K);
  - RETT at an odd address;
  - ADDR, CHECKi and CVTP indexed from a register base directly after a read-modify-write
    operand (Rev. N only; not seen on a Rev. K);
  - EXTSi and FFSi with a scaled index on a register or TOS as the base (every revision from M to S, and the
    NS32C016);
  - MOVLF;
  - CMPF and CMPL with a reserved immediate, whose trap can deadlock the CPU;
  - LMR and SMR of PF0, PF1 and SC.

  Some of the NS32081 Rev. D errata depend on values at run time, so panasm can't see them.
  ROUND, TRUNC and FLOOR of some odd whole values (1.0, 3.0) and of every negative whole value
  set the inexact flag wrongly. National's clarifications also say the FSR's TT field records
  every error, trapped or not, and is reset by every floating-point instruction but LFSR and SFSR.

  "Not seen" rests on a few checks of one chip, so it doesn't rule the bug out.

  `--no-errata` turns these off.
- On the CG16 sets, a block transfer not immediately preceded by `CMPB R2, 0`, which the
  NS32CG16 manual requires.
- On the GX320, R0 or R1 read too soon after CMULD, CMACD or MACTD.

`--warnings-as-errors` makes any warning fail the assembly.

## Differences from Acorn's assembler

Acorn's 32000 assembler, used for the Acorn 32016's own software, wrote the same instructions
differently:

| Feature | panasm (National) | Acorn |
|---|---|---|
| Immediate | `MOVD 5, R0` | `MOVD =5, R0` |
| Hexadecimal | `H'1F` | `#X1F`, `:1F` |
| Location counter | `*` | `$` |
| Label | `name:`, anywhere | `name` in column 1, no colon |
| Directives | `.byte`, `.double`, `.blkb`, ... | `DCB`, `DCD`, `ALLOCD`, ... |
| String options | `MOVSB B, U` | `MOVSB [U,B]` |
| Operators | `AND OR XOR SHL`, Pascal precedence | `& \| << >>`, C-like |

The one difference in meaning is the bare operand. In panasm, as in National's assemblers, a
number is an immediate and a label is a memory operand. In Acorn's assembler, a bare operand is
always an address, and an immediate needs `=`. panasm explains this when it meets `=`.
