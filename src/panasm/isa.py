"""The NS32000 instruction table and processor sets.

`data/instructions.tsv` is a copy of the normative table of the ns32k-research specification
(docs/spec/instructions.tsv); see docs/sources.md for its provenance. Each row is an
instruction *family* such as ADDi, which expands to concrete mnemonics such as ADDB, ADDW and
ADDD, each with the value and mask of its fixed bits and the positions of its fields.
"""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from functools import cache
from importlib import resources
from itertools import product

I_CODES = {"B": "00", "W": "01", "D": "11"}
F_CODES = {"F": "1", "L": "0"}
CONDITIONS = {
    "EQ": "0000", "NE": "0001", "CS": "0010", "CC": "0011", "HI": "0100", "LS": "0101",
    "GT": "0110", "LE": "0111", "FS": "1000", "FC": "1001", "LO": "1010", "HS": "1011",
    "LT": "1100", "GE": "1101",
}
# Codes 1110 and 1111: the datasheets' "Unconditionally True/False". Bcond with 1110 is BR.
UNCONDITIONAL = {"UT": "1110", "UF": "1111"}
ALL_CONDITIONS = {**CONDITIONS, **UNCONDITIONAL}

LENGTHS = {"B": 1, "W": 2, "D": 4, "F": 4, "L": 8, "Q": 8}


@dataclass(frozen=True)
class Operand:
    name: str
    kind: str  # gen, reg, quick, short.procreg, disp.pc, imm.offlen, ...
    access: str | None = None  # for gen: read.i, write.D, addr, regaddr, ...

    @property
    def is_gen(self) -> bool:
        return self.kind == "gen"

    @property
    def access_class(self) -> str | None:
        return self.access.split(".")[0] if self.access else None


@dataclass(frozen=True)
class Family:
    mnemonic: str  # generic, e.g. ADDi
    format: int
    suffixes: dict
    encoding: tuple
    operands: tuple
    since: str
    citation: str

    @property
    def width(self) -> int:
        return sum(w for _, w in self.encoding)


@dataclass(frozen=True)
class Instruction:
    """One concrete mnemonic, such as ADDB or BEQ."""

    mnemonic: str
    family: Family
    choice: dict = field(hash=False)
    width: int
    value: int
    mask: int
    fields: dict = field(hash=False)  # name -> (lsb, width)

    def operand_length(self, operand: Operand) -> int | None:
        """Length in bytes of a gen operand, from its length attribute."""
        if not operand.access or "." not in operand.access:
            return None
        attr = operand.access.split(".")[1]
        if attr == "i":
            return LENGTHS[self.choice["i"]]
        if attr == "2i":
            return 2 * LENGTHS[self.choice["i"]]
        if attr == "f":
            return LENGTHS[self.choice["f"]]
        return LENGTHS[attr]

    def is_float_operand(self, operand: Operand) -> bool:
        if not operand.access or "." not in operand.access:
            return False
        return operand.access.split(".")[1] in ("F", "L", "f")

    @property
    def synopsis(self) -> str:
        """The assembly form, e.g. 'ADDD src, dest'."""
        names = []
        for op in self.family.operands:
            if op.kind == "imm.offlen":
                names += ["offset", "length"]
            elif op.kind in ("short.options", "short.cinv", "opts.bb"):
                names.append(f"[{op.name}...]")
            else:
                names.append(op.name)
        return self.mnemonic + (" " + ", ".join(names) if names else "")


def _parse_encoding(text: str) -> tuple:
    tokens = []
    for token in text.split():
        if ":" in token:
            name, width = token.split(":")
            tokens.append((name, int(width)))
        else:
            assert re.fullmatch(r"[01]+", token), token
            tokens.append((token, len(token)))
    return tuple(tokens)


def _parse_operands(text: str) -> tuple:
    operands = []
    for item in filter(None, text.split(",")):
        parts = item.split(":")
        operands.append(Operand(parts[0], parts[1], parts[2] if len(parts) > 2 else None))
    return tuple(operands)


def _parse_suffixes(text: str, fmt: str) -> dict:
    suffixes = {}
    for item in text.split():
        if item == "-":
            continue
        if item == "cond":
            # BR already occupies Bcond's 1110, so Bcond gets only UF.
            suffixes["cond"] = list(CONDITIONS) + (["UF"] if fmt == "0" else ["UT", "UF"])
        else:
            key, values = item.split("=")
            suffixes[key] = list(values)
    return suffixes


@cache
def families() -> tuple[Family, ...]:
    text = resources.files("panasm").joinpath("data", "instructions.tsv").read_text(encoding="utf-8")
    result, header = [], None
    for line in text.splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        cols = line.split("\t")
        if header is None:
            header = cols
            continue
        row = dict(zip(header, cols + [""] * (len(header) - len(cols))))
        result.append(Family(
            mnemonic=row["mnemonic"],
            format=int(row["format"]),
            suffixes=_parse_suffixes(row["suffixes"], row["format"]),
            encoding=_parse_encoding(row["encoding"]),
            operands=_parse_operands(row["operands"]),
            since=row["since"],
            citation=row["isr"],
        ))
    return tuple(result)


def _concrete_name(family: Family, choice: dict) -> str:
    name = family.mnemonic
    if "cond" in choice:
        name = name.replace("cond", choice["cond"], 1)
    return "".join(choice.get(ch, ch) if ch in ("i", "f") else ch for ch in name)


def _expand(family: Family):
    keys = list(family.suffixes)
    for values in product(*(family.suffixes[k] for k in keys)):
        choice = dict(zip(keys, values))
        value = mask = 0
        fields = {}
        bit = family.width
        for name, width in family.encoding:
            bit -= width
            if re.fullmatch(r"[01]+", name):
                bits = name
            elif name == "i" and "i" in choice:
                bits = I_CODES[choice["i"]]
            elif name == "f" and "f" in choice:
                bits = F_CODES[choice["f"]]
            elif name == "cond" and "cond" in choice:
                bits = ALL_CONDITIONS[choice["cond"]]
            else:
                fields[name] = (bit, width)
                continue
            value |= int(bits, 2) << bit
            mask |= ((1 << width) - 1) << bit
        yield Instruction(_concrete_name(family, choice), family, choice, family.width, value, mask, fields)


@cache
def all_instructions() -> tuple[Instruction, ...]:
    return tuple(ins for fam in families() for ins in _expand(fam))


# --- registers -----------------------------------------------------------------------------

GENERAL_REGISTERS = [f"R{n}" for n in range(8)]
FLOAT_REGISTERS = [f"F{n}" for n in range(8)]
LONG_FLOAT_REGISTERS = [f"L{n}" for n in range(8)]  # NS32381 and later; not reserved words

PROCREGS = {"UPSR": 0b0000, "DCR": 0b0001, "BPC": 0b0010, "DSR": 0b0011, "CAR": 0b0100,
            "FP": 0b1000, "SP": 0b1001, "SB": 0b1010, "USP": 0b1011, "CFG": 0b1100,
            "PSR": 0b1101, "INTBASE": 0b1110, "MOD": 0b1111}
PROCREG_ALIASES = {"US": "UPSR"}  # GENIX's name for UPSR
PROCREGS_BASELINE = {"UPSR", "FP", "SP", "SB", "PSR", "INTBASE", "MOD"}

MMUREGS_32082 = {"BPR0": 0b0000, "BPR1": 0b0001, "PF0": 0b0100, "PF1": 0b0101, "SC": 0b1000,
                 "MSR": 0b1010, "BCNT": 0b1011, "PTB0": 0b1100, "PTB1": 0b1101, "EIA": 0b1111}
MMUREGS_32382 = {"MCR": 0b1001, "MSR": 0b1010, "TEAR": 0b1011, "PTB0": 0b1100, "PTB1": 0b1101,
                 "IVAR0": 0b1110, "IVAR1": 0b1111}
# The NS32382 alone also has BAR, BMR, BDR and BEAR; no processor set here selects it yet.

# Words that may not be used as symbols (specification 4.3), compared case-insensitively.
RESERVED_WORDS = frozenset(
    GENERAL_REGISTERS + FLOAT_REGISTERS
    + ["FP", "SP", "SB", "PC", "TOS", "EXT", "UPSR", "US", "PSR", "INTBASE", "MOD",
       "DCR", "BPC", "DSR", "CAR", "USP", "CFG",
       "BPR0", "BPR1", "PF0", "PF1", "SC", "MSR", "BCNT", "PTB0", "PTB1", "EIA",
       "MCR", "TEAR", "IVAR0", "IVAR1", "BAR", "BMR", "BDR", "BEAR",
       "AND", "OR", "XOR", "NOT", "COM", "SHL", "SHR"])


# --- processor sets ------------------------------------------------------------------------

@dataclass(frozen=True)
class ProcessorSet:
    """A processor set of the specification: which `since` values it admits, which
    instruction families it removes, its procregs and its MMU registers (None: no MMU)."""

    name: str
    description: str
    since: frozenset
    procregs_baseline: bool = True
    mmuregs: dict | None = None
    removed: frozenset = frozenset()
    long_float_odd_registers: bool = False  # 32381 and later: Fn of a long operand is Ln
    baseline_cpu: bool = False  # an NS32016-class CPU: 24-bit addresses, UI85 errata

    def admits(self, ins: Instruction) -> bool:
        return ins.family.since in self.since and ins.family.mnemonic not in self.removed


_MMU = frozenset({"LMR", "SMR", "RDVAL", "WRVAL"})
_CG16 = frozenset({"32016", "32381", "32CG16"})
_GX32 = frozenset({"32016", "32532", "32381"})

PROCESSOR_SETS = {s.name: s for s in [
    ProcessorSet("32016", "NS32016 with NS32081 FPU and NS32082 MMU (the Acorn 32016)",
                 frozenset({"32016"}), mmuregs=MMUREGS_32082, baseline_cpu=True),
    ProcessorSet("32016+32381", "NS32016 with an NS32381 FPU", frozenset({"32016", "32381"}),
                 mmuregs=MMUREGS_32082, long_float_odd_registers=True, baseline_cpu=True),
    ProcessorSet("32532", "NS32532 with NS32381 or NS32580 FPU",
                 frozenset({"32016", "32532", "32381", "32580"}), procregs_baseline=False,
                 mmuregs=MMUREGS_32382, long_float_odd_registers=True),
    ProcessorSet("32CG16", "NS32CG16 and NS32FX16", _CG16,
                 removed=_MMU | {"MOVSUi", "MOVUSi"}, long_float_odd_registers=True),
    ProcessorSet("32CG160", "NS32CG160", _CG16 | {"32CG160"},
                 removed=_MMU | {"MOVSUi", "MOVUSi"}, long_float_odd_registers=True),
    ProcessorSet("32GX32", "NS32GX32", _GX32, procregs_baseline=False, removed=_MMU,
                 long_float_odd_registers=True),
    ProcessorSet("32GX320", "NS32GX320", _GX32 | {"32GX320"}, procregs_baseline=False,
                 removed=_MMU, long_float_odd_registers=True),
]}
DEFAULT_PROCESSOR_SET = "32016"


@cache
def instructions_for(set_name: str) -> dict[str, list[Instruction]]:
    """Concrete mnemonic -> candidate instructions admitted by a processor set. A mnemonic can
    have two rows (SETCFG and the NS32CG160's SETCFG with DE): the more specific comes first."""
    pset = PROCESSOR_SETS[set_name]
    table: dict[str, list[Instruction]] = {}
    for ins in all_instructions():
        if pset.admits(ins):
            table.setdefault(ins.mnemonic, []).append(ins)
    for candidates in table.values():
        candidates.sort(key=lambda i: -len(i.fields))
    return table


@cache
def all_mnemonics() -> frozenset[str]:
    return frozenset(ins.mnemonic for ins in all_instructions())


def sets_defining(mnemonic: str) -> list[str]:
    return [name for name in PROCESSOR_SETS if mnemonic in instructions_for(name)]
