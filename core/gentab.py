"""Generate patab.c, the C core's instruction table, from panasm's instructions.tsv.

    uv run python core/gentab.py          rewrites core/patab.c
    uv run python core/gentab.py --check  fails if it is out of date
"""
import sys
from pathlib import Path

from panasm import isa

OUTPUT_FILEPATH = Path(__file__).with_name("patab.c")

KINDS = {
    "gen": "KD_GEN", "reg": "KD_REG", "quick": "KD_QUICK", "short.procreg": "KD_PROCREG",
    "short.mmureg": "KD_MMUREG", "short.cfglist": "KD_CFGLIST", "short.options": "KD_OPTIONS",
    "short.cinv": "KD_CINV", "opts.bb": "KD_BB", "bit": "KD_BIT", "disp": "KD_DISP", "disp.pc": "KD_PC",
    "disp.cxp": "KD_CXP", "disp.movm": "KD_MOVM", "imm.reglist.save": "KD_SAVE",
    "imm.reglist.restore": "KD_RESTORE", "imm.offlen": "KD_OFFLEN",
}
LENGTHS = {None: "LN_NONE", "i": "LN_I", "2i": "LN_2I", "f": "LN_f", "B": "LN_B", "W": "LN_W", "D": "LN_D",
           "F": "LN_F", "L": "LN_L"}


def operand_row(instruction, operand):
    kind = KINDS[operand.kind]
    if kind == "KD_DISP" and instruction.family.mnemonic in ("EXTi", "INSi"):
        kind = "KD_FIELD"
    access, _, length = (operand.access or "none").partition(".")
    fields = instruction.fields
    second = 255
    if kind == "KD_BB":
        lsb, width = fields[f"{operand.name}.da"]
        second = fields[f"{operand.name}.ns"][0]
    else:
        lsb, width = fields.get(operand.name, (0, 0))
        if f"{operand.name}.de" in fields:
            second = fields[f"{operand.name}.de"][0]
    return (f'{{"{operand.name}", {kind}, AC_{access.upper()}, {LENGTHS[length or None]}, '
            f"{lsb}, {width}, {second}}}")


def generate():
    families, family_rows, rows = {}, [], []
    for ins in isa.all_instructions():
        key = id(ins.family)
        if key not in families:
            families[key] = len(families)
            assert ins.width % 8 == 0 and len(ins.family.operands) <= 4
            operands = ", ".join(operand_row(ins, op) for op in ins.family.operands)
            family_rows.append(f"    {{{ins.width // 8}, {len(ins.family.operands)}, "
                               f"{{{operands or '{0}'}}}}},    /* {ins.family.mnemonic} */")
        sets = sum(1 << n for n, pset in enumerate(isa.PROCESSOR_SETS.values()) if pset.admits(ins))
        assert len(ins.mnemonic) < 8 and ins.mnemonic.isupper()
        rows.append((ins.mnemonic, -len(ins.fields),
                     f'    {{"{ins.mnemonic}", 0x{ins.value:X}U, {families[key]}, {sets}, '
                     f"{isa.LENGTHS.get(ins.choice.get('i'), 0)}, {isa.LENGTHS.get(ins.choice.get('f'), 0)}}},"))
    rows.sort(key=lambda row: row[:2])
    assert len(families) < 256
    return "\n".join([
        "/* patab.c: the instruction table. Generated from instructions.tsv by gentab.py; do not edit. */",
        '#include "paint.h"', "",
        "const pa_family pa_families[] = {", *family_rows, "};", "",
        "const pa_insn pa_insns[] = {", *(row[2] for row in rows), "};", "",
        f"const int pa_ninsns = {len(rows)};", ""])


if __name__ == "__main__":
    text = generate()
    if "--check" in sys.argv:
        if OUTPUT_FILEPATH.read_text() != text:
            sys.exit(f"{OUTPUT_FILEPATH} is out of date: run uv run python core/gentab.py")
    else:
        OUTPUT_FILEPATH.write_text(text)
