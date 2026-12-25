/* paenc.c: instruction encoding.
 *
 * An instruction is laid out as the specification's chapter 2 describes:
 *
 * 1. the basic instruction, 1 to 3 bytes, least significant byte first;
 * 2. an index byte for each general operand that uses scaled indexing, operand A's first;
 * 3. each general operand's displacements or immediate, operand A's first;
 * 4. the instruction's implied displacements and immediates, in assembly order.
 *
 * Everything after the basic instruction is stored most significant byte first.
 */
#include "paint.h"

#define MODE_REGREL 8
#define MODE_MEMREL 16          /* FP; then SP and SB */
#define MODE_IMMEDIATE 20
#define MODE_ABSOLUTE 21
#define MODE_EXTERNAL 22
#define MODE_TOS 23
#define MODE_MEMSPACE 24        /* FP; then SP and SB */
#define MODE_PROGRAM 27
#define MODE_SCALED 28          /* B; then W, D and Q */

const pa_cpu pa_cpus[] = {      /* in the order of gentab.py's bits */
    {"32016", 1, 1, 1, 0, 1},
    {"32016+32381", 2, 1, 1, 1, 1},
    {"32532", 4, 0, 2, 1, 0},
    {"32CG16", 8, 1, 0, 1, 0},
    {"32CG160", 16, 1, 0, 1, 0},
    {"32GX32", 32, 0, 0, 1, 0},
    {"32GX320", 64, 0, 0, 1, 0},
    {NULL, 0, 0, 0, 0, 0}
};

const char *pa_cpu_name(int i)
{
    return pa_cpus[i].name;
}

/* --- small things ------------------------------------------------------------------------- */

static int is_frame(int w)
{
    return w == W_FP || w == W_SP || w == W_SB;
}

static int is_general(int w)
{
    return w >= W_R0 && w <= W_R7;
}

static int is_float_register(int w)
{
    return w >= W_F0 && w <= W_F7;
}

static int starts(const char *name, const char *prefix)
{
    return strncmp(name, prefix, strlen(prefix)) == 0;
}

static int is(const char *a, const char *b)
{
    return strcmp(a, b) == 0;
}

static const char *plural(int n)
{
    return n == 1 ? "" : "s";
}

static int option_kind(int kind)
{
    return kind == KD_OPTIONS || kind == KD_CINV || kind == KD_BB;
}

static int is_float(const pa_operand *p)
{
    return p->length == LN_f || p->length == LN_F || p->length == LN_L;
}

static int length_of(const pa_insn *ins, const pa_operand *p)
{
    switch (p->length) {
    case LN_I: return ins->ilen;
    case LN_2I: return 2 * ins->ilen;
    case LN_f: return ins->flen;
    case LN_B: return 1;
    case LN_W: return 2;
    case LN_D: case LN_F: return 4;
    case LN_L: return 8;
    }
    return 0;
}

/* The symbol that an operand consists of, or -1. *minus is set for '-S'. */
static int word_of(const pa_opnd *o, int *minus)
{
    const pa_node *n = o->a;
    *minus = 0;
    if (o->type != O_EXPR)
        return -1;
    if (n->type == N_UNARY && n->op == '-') {
        *minus = 1;
        n = n->left;
    }
    return n->type == N_SYM ? n->tok : -1;
}

/* --- displacements ------------------------------------------------------------------------ */

typedef struct { pa_u8 *data; int length; } buffer;

static void put_byte(buffer *b, pa_u32 value)
{
    b->data[b->length++] = (pa_u8) (value & 0xFF);
}

static void put_big(buffer *b, pa_u32 value, int length)
{
    while (length-- > 0)
        put_byte(b, value >> 8 * length);
}

static void put_disp(pa_state *a, buffer *b, const pa_num *value, int start, int end, int forced, int known)
{
    int size = pa_disp_size(a, value, forced, known);
    pa_i32 lo = size == 1 ? -64 : size == 2 ? -8192 : -0x1F000000;
    pa_i32 hi = size == 1 ? 63 : size == 2 ? 8191 : 0x1FFFFFFF;
    if (known && !pa_nbetween(value, lo, hi)) {
        if (forced && forced < 4) {
            pa_err(a, start, end, "the displacement %n does not fit in %d byte%s", value, forced, plural(forced));
            pa_help(a, "a %d-byte displacement holds %d to %d", forced, lo, hi);
        } else {
            pa_err(a, start, end, "the displacement %n is outside the range of any displacement", value);
            pa_note(a, "a 4-byte displacement holds %d to %d", lo, hi);
        }
        pa_throw(a);
    }
    if (known && size == 4 && a->cpu->baseline && !a->quiet && !pa_nbetween(value, -0xFFFFFF, 0xFFFFFF)) {
        pa_warn(a, start, end, "the displacement %n is beyond 2^24-1 in magnitude", value);
        pa_note(a, "the 1984 ISR calls 4-byte displacements outside this range \"currently undefined\" "
                   "(open issue OI-2)");
        pa_note(a, "on an NS32016 Rev. K, branches with such displacements wrapped at 24 bits");
        pa_report(a);
    }
    if (size == 1)
        put_byte(b, value->lo & 0x7F);
    else if (size == 2)
        put_big(b, 0x8000U | (value->lo & 0x3FFF), 2);
    else
        put_big(b, 0xC0000000U | (value->lo & 0x3FFFFFFFU), 4);
}

static void put_zero_disp(pa_state *a, buffer *b, int start, int end)
{
    pa_num zero;
    pa_nset(&zero, 0);
    put_disp(a, b, &zero, start, end, 0, 1);
}

static void put_unknown_disp(pa_state *a, buffer *b, int start, int end, int forced)
{
    pa_num zero;
    pa_nset(&zero, 0);
    put_disp(a, b, &zero, start, end, forced, 0);
}

/* A displacement given as an expression, which must be a number; none is 0. */
static void put_disp_of(pa_state *a, buffer *b, const pa_node *n, const char *what, int start, int end)
{
    pa_value v;
    if (!n) {
        put_zero_disp(a, b, start, end);
        return;
    }
    pa_eval(a, n, &v);
    if (!v.known) {
        put_unknown_disp(a, b, n->start, n->end, v.size);
        return;
    }
    if (v.kind != K_NUMBER) {
        pa_err(a, n->start, n->end, "%s must be a number, but this is %v", what, &v);
        if (v.kind == K_ADDRESS)
            pa_help(a, a->opt.object
                       ? "index from the label with label[Rn:B], or load its address into a register with ADDR"
                       : "a label is program-relative: use @label for its absolute address, or label[Rn:B] to "
                         "index from it");
        pa_throw(a);
    }
    put_disp(a, b, &v.num, n->start, n->end, v.size, 1);
}

/* --- numbers ------------------------------------------------------------------------------ */

/* The value of an operand that must be a number: 0 while it is unknown. */
static void number_value(pa_state *a, const pa_opnd *o, const char *what, pa_value *v)
{
    if (o->type != O_EXPR) {
        pa_err(a, o->start, o->end, "expected %s, a number", what);
        pa_throw(a);
    }
    pa_eval(a, o->a, v);
    if (!v->known) {
        pa_nset(&v->num, 0);
        return;
    }
    if (v->kind != K_NUMBER) {
        pa_err(a, o->start, o->end, "expected %s, a number, but this is %v", what, v);
        pa_throw(a);
    }
}

static int number_in(pa_state *a, const pa_opnd *o, int lo, int hi, const char *what, pa_value *v)
{
    number_value(a, o, what, v);
    if (!pa_nbetween(&v->num, lo, hi)) {
        pa_err(a, o->start, o->end, "%s must be from %d to %d, not %n", what, lo, hi, &v->num);
        pa_throw(a);
    }
    return (int) v->num.lo;
}

static int quick(pa_state *a, const pa_opnd *o)
{
    const char *name = a->insn->name, *q = strchr(name, 'Q');
    pa_value v;
    number_value(a, o, "a quick operand", &v);
    if (!pa_nbetween(&v.num, -8, 7)) {
        pa_err(a, o->start, o->end, "a quick operand must be from -8 to 7, not %n", &v.num);
        pa_help(a, "for a larger value use %S%s", name, (int) (q - name), q + 1);
        if (is(name, "MOVQD"))
            pa_helpmore(a, ", or ADDR @value, which is shorter for values from 8 to 8191");
        pa_throw(a);
    }
    return (int) (v.num.lo & 0xF);
}

/* A floating-point value as the bits of a 4- or 8-byte operand. Returns 0 if it is not a value at all. */
int pa_float_bytes(pa_state *a, const pa_value *v, int length, int start, int end, pa_u32 *hi, pa_u32 *lo)
{
    pa_num bits;
    *hi = 0;
    if (v->kind == K_FLOAT && v->exact) {
        *hi = length == 8 ? (pa_u32) v->num.hi : 0;
        *lo = length == 8 ? v->num.lo : v->inner.lo;
        return 1;
    }
    if (v->kind == K_FLOAT)
        bits = v->num;
    else if (v->kind == K_NUMBER)
        pa_finteger(&bits, &v->num);
    else
        return 0;
    if (length == 8) {
        *hi = (pa_u32) bits.hi;
        *lo = bits.lo;
    } else if (!pa_fsingle(&bits, lo)) {
        pa_err(a, start, end, "this value is too large for a 32-bit float");
        pa_throw(a);
    }
    return 1;
}

/* An infinity, a NaN or a denormalized number. */
static int reserved_float(pa_u32 hi, pa_u32 lo, int length)
{
    pa_u32 top = length == 8 ? hi : lo, mask = length == 8 ? 0x7FF00000U : 0x7F800000U;
    pa_u32 fraction = (top & ~mask & 0x7FFFFFFFU) | (length == 8 ? lo : 0);
    return (top & mask) == mask || ((top & mask) == 0 && fraction);
}

static void warn_reserved_operand(pa_state *a, pa_u32 hi, pa_u32 lo, int length, int start, int end)
{
    const char *name = a->insn->name;
    int i;
    if (a->quiet)
        return;
    pa_warn(a, start, end, "the immediate H'");
    for (i = 2 * length - 1; i >= 0; i--)
        pa_helpmore(a, "%c", "0123456789ABCDEF"[(i >= 8 ? hi >> 4 * (i - 8) : lo >> 4 * i) & 0xF]);
    pa_helpmore(a, " is a reserved floating-point operand, so %s will trap (FPU, invalid operation)", name);
    pa_note(a, "infinities, NaNs and denormalized numbers are reserved operands; every floating-point instruction "
               "but MOVF and MOVL traps on them (ISR 3-13)");
    if (a->opt.errata && a->cpu->baseline && (is(name, "CMPF") || is(name, "CMPL")))
        pa_note(a, "NS32016 erratum of Revs. M and N: the trap from CMPF or CMPL can read the wrong interrupt "
                   "table entry, or deadlock the CPU until reset");
    pa_report(a);
}

/* --- general operands --------------------------------------------------------------------- */

typedef struct {
    pa_gen *gen;
    const pa_operand *operand;
    int access, is_float;
    buffer ext;
} target;

static void register_mode(pa_state *a, target *t, int w, int start, int end)
{
    const char *name = a->insn->name;
    int is_f = is_float_register(w), n = is_f ? w - W_F0 : w - W_R0;
    t->gen->mode = t->gen->reg = n;
    if (t->access == AC_ADDR && !is_f)
        return;                                 /* (Rn): the register as a pointer */
    if (t->is_float && !is_f) {
        pa_err(a, start, end, "%s needs a floating-point register here, not %w", name, w);
        pa_help(a, "write F%d", n);
        pa_throw(a);
    }
    if (!t->is_float && is_f) {
        pa_err(a, start, end, "%s needs a general register here, not %w", name, w);
        pa_help(a, "write R%d", n);
        pa_throw(a);
    }
    if (t->is_float && length_of(a->insn, t->operand) == 8 && n % 2 && !a->cpu->odd_long) {
        pa_err(a, start, end, "a long (64-bit) operand cannot be in the odd register %w on the NS32081", w);
        pa_note(a, "a long value occupies an even/odd pair, named by the even register");
        pa_help(a, "use an even register, or --cpu 32016+32381 for an NS32381");
        pa_throw(a);
    }
    if (t->operand->length == LN_2I && n % 2 && !a->quiet) {
        pa_warn(a, start, end, "%s's double-length operand names the odd register %w", name, w);
        pa_note(a, "the ISR defines only even/odd pairs named by the even register (open issue OI-5)");
        pa_note(a, "an NS32016 Rev. K was seen to pair %w with R%d: %w held the low half (or the remainder), R%d "
                   "the high half (or the quotient)", w, n ^ 1, w, n ^ 1);
        pa_report(a);
    }
}

static void relative(pa_state *a, target *t, const pa_node *disp, int base, int start, int end)
{
    if (base == W_PC)
        t->gen->mode = MODE_PROGRAM;
    else if (is_frame(base))
        t->gen->mode = MODE_MEMSPACE + base - W_FP;
    else {
        t->gen->reg = base - W_R0;
        t->gen->mode = MODE_REGREL + base - W_R0;
    }
    put_disp_of(a, &t->ext, disp, "a displacement", start, end);
}

static void reject_link(pa_state *a, const pa_opnd *o)
{
    if (a->opt.object) {
        pa_err(a, o->start, o->end, "EXT(n) cannot be used in an object module, whose link table panasm numbers "
                                    "itself");
        pa_help(a, "declare the symbol with .import or .importp, and use its name");
        pa_throw(a);
    }
}

/* Data outside the code area: SB-relative, or through the link table. */
static void linked_operand(pa_state *a, target *t, const pa_value *v, int start, int end)
{
    pa_num index;
    if (v->kind == K_ADDRESS && v->area == A_STATIC) {
        t->gen->mode = MODE_MEMSPACE + W_SB - W_FP;
        put_disp(a, &t->ext, &v->num, start, end, v->size, 1);
        return;
    }
    if (v->kind == K_EXTERNAL && a->imports[v->area].procedure) {
        pa_err(a, start, end, "%v is not data", v);
        pa_help(a, "call it with CXP, or load its descriptor with LXPD");
        pa_throw(a);
    }
    pa_nset(&index, pa_link_index(a, v->kind == K_ADDRESS ? M_AREA : M_SYMBOL, 0, v->area));
    t->gen->mode = MODE_EXTERNAL;
    put_disp(a, &t->ext, &index, start, end, 0, 1);
    put_disp(a, &t->ext, &v->num, start, end, v->size, 1);
}

/* The number of a 64-bit floating-point register, L0 to L7, or -1. These names aren't reserved, because many
 * programs have labels like L1: one that the program defines is its own symbol. */
static int long_register(pa_state *a, const target *t, const pa_opnd *o)
{
    const char *name = a->text + o->a->start;
    const pa_tok *tok;
    if (!t->is_float || !a->cpu->odd_long || o->a->type != N_SYM || length_of(a->insn, t->operand) != 8)
        return -1;
    tok = &a->toks[o->a->tok];
    name = a->text + tok->start;
    if (tok->end != tok->start + 2 || UPPER(name[0]) != 'L' || name[1] < '0' || name[1] > '7'
        || pa_is_defined(a, name, 2))
        return -1;
    return name[1] - '0';
}

static void not_a_location(pa_state *a, const target *t, const pa_opnd *o)
{
    static const char *const access[] = {"None", "read", "write", "rmw", "addr", "regaddr"};
    static const char *const words[] = {"U", "W", "B", "A", "I", "D", "DA", "IA", "S"};
    int minus, word = word_of(o, &minus), i;
    if (minus)
        word = -1;
    pa_err(a, o->start, o->end, "an immediate cannot be used as %s's %s operand", a->insn->name, t->operand->name);
    pa_label(a, "%s access needs a location", access[t->access]);
    pa_note(a, "a number here is an immediate value; ");
    if (word >= 0)
        pa_helpmore(a, "'%t' is bound to a number", word);
    else
        pa_helpmore(a, "labels are addresses, and become program-relative operands");
    for (i = 0; word >= 0 && i < (int) (sizeof words / sizeof *words); i++)
        if (pa_tokis(a, &a->toks[word], words[i])) {
            pa_help(a, "'%t' is an option word, but %s takes no options", word, a->insn->name);
            pa_throw(a);
        }
    pa_help(a, "for an absolute address, write @expr");
    pa_throw(a);
}

static void immediate(pa_state *a, target *t, const pa_opnd *o, const pa_value *v)
{
    int length = length_of(a->insn, t->operand);
    pa_num lo, hi;
    pa_u32 high, low;
    if (t->access != AC_READ)
        not_a_location(a, t, o);
    t->gen->mode = MODE_IMMEDIATE;
    if (t->is_float) {
        if (v->exact && v->exact != length) {
            pa_err(a, o->start, o->end, "this bit pattern is %d bits, but the operand is %d", v->exact * 8, length * 8);
            pa_help(a, "write a %d-bit pattern with %c'", length * 8, length == 4 ? 'F' : 'L');
            pa_throw(a);
        }
        pa_float_bytes(a, v, length, o->start, o->end, &high, &low);
        if (reserved_float(high, low, length) && !is(a->insn->name, "MOVF") && !is(a->insn->name, "MOVL"))
            warn_reserved_operand(a, high, low, length, o->start, o->end);
        if (length == 8)
            put_big(&t->ext, high, 4);
        put_big(&t->ext, low, 4);
    } else {
        if (v->kind == K_FLOAT) {
            pa_err(a, o->start, o->end, "%s needs an integer here, not a floating-point constant", a->insn->name);
            pa_throw(a);
        }
        pa_nset(&lo, length == 1 ? -0x80 : length == 2 ? -0x8000 : -0x7FFFFFFF - 1);
        pa_nsetu(&hi, length == 1 ? 0xFFU : length == 2 ? 0xFFFFU : 0xFFFFFFFFU);
        if (length <= 4 && (pa_ncmp(&v->num, &lo) < 0 || pa_ncmp(&v->num, &hi) > 0)) {
            pa_err(a, o->start, o->end, "the immediate %n does not fit in %d byte%s", &v->num, length, plural(length));
            pa_help(a, "a %d-byte immediate holds %n to %n", length, &lo, &hi);
            pa_throw(a);
        }
        if (length == 8)
            put_big(&t->ext, (pa_u32) v->num.hi, 4);
        put_big(&t->ext, v->num.lo, length > 4 ? 4 : length);
    }
    if (v->kind == K_NUMBER) {
        t->gen->has_immediate = 1;
        t->gen->immediate = v->num;
    }
}

static void expression_operand(pa_state *a, target *t, const pa_opnd *o)
{
    pa_value v;
    pa_num distance, here;
    int reg = long_register(a, t, o);
    if (reg >= 0) {
        t->gen->mode = t->gen->reg = reg;
        return;
    }
    pa_eval(a, o->a, &v);
    if (!v.known) {             /* a forward reference: assume a label until its definition is reached */
        t->gen->mode = MODE_PROGRAM;
        put_unknown_disp(a, &t->ext, o->start, o->end, v.size);
    } else if (v.kind == K_REG)
        register_mode(a, t, v.reg, o->start, o->end);
    else if (v.kind == K_EXTERNAL || (v.kind == K_ADDRESS && v.area > A_PROGRAM))
        linked_operand(a, t, &v, o->start, o->end);
    else if (v.kind == K_ADDRESS) {
        t->gen->mode = MODE_PROGRAM;
        pa_nsetu(&here, a->here);
        pa_nsub(&distance, &v.num, &here);
        put_disp(a, &t->ext, &distance, o->start, o->end, v.size, 1);
    } else if (v.kind == K_BASED) {
        if (v.memrel) {
            put_disp(a, &t->ext, &v.inner, o->start, o->end, 0, 1);
            t->gen->mode = MODE_MEMREL + v.reg - W_FP;
        } else if (is_frame(v.reg))
            t->gen->mode = MODE_MEMSPACE + v.reg - W_FP;
        else {
            t->gen->reg = v.reg - W_R0;
            t->gen->mode = MODE_REGREL + t->gen->reg;
        }
        put_disp(a, &t->ext, &v.num, o->start, o->end, v.size, 1);
    } else
        immediate(a, t, o, &v);
}

static void word_operand(pa_state *a, const pa_opnd *o)
{
    if (is_frame(o->reg)) {
        pa_err(a, o->start, o->end, "%w cannot be used as an operand by itself", o->reg);
        pa_help(a, "for memory at %w, write 0(%w); to read or write the register, use LPRD or SPRD", o->reg, o->reg);
    } else if (o->reg == W_PC) {
        pa_err(a, o->start, o->end, "PC cannot be used as an operand by itself");
        pa_help(a, "the current location is *");
    } else {
        pa_err(a, o->start, o->end, "%w is a processor or MMU register name, not a general operand", o->reg);
        pa_help(a, "processor registers are reached with LPRi and SPRi, MMU registers with LMR and SMR");
    }
    pa_throw(a);
}

/* disp(symbol), where the symbol is a register, or bound to an FP, SP or SB location. */
static void symbolic_base(pa_state *a, target *t, const pa_opnd *o)
{
    pa_value v;
    pa_eval(a, o->b, &v);
    if (!v.known) {
        t->gen->mode = MODE_MEMSPACE + W_SB - W_FP;
        put_unknown_disp(a, &t->ext, o->start, o->end, 0);
        return;
    }
    if (v.kind == K_REG && is_general(v.reg)) {
        relative(a, t, o->a, v.reg, o->start, o->end);
        return;
    }
    if (v.kind == K_ADDRESS && v.area == A_STATIC) {
        v.kind = K_BASED;
        v.reg = W_SB;
    }
    if (v.kind != K_BASED || !is_frame(v.reg) || v.memrel) {
        pa_err(a, o->b->start, o->b->end, "this base must be a register, or a symbol bound to an FP, SP or SB "
                                          "location, but it is %v", &v);
        pa_throw(a);
    }
    t->gen->mode = MODE_MEMREL + v.reg - W_FP;
    put_disp(a, &t->ext, &v.num, o->b->start, o->b->end, v.size, 1);
    put_disp_of(a, &t->ext, o->a, "a displacement", o->start, o->end);
}

static void plain_gen(pa_state *a, target *t, const pa_opnd *o)
{
    pa_value v;
    pa_num index;
    switch (o->type) {
    case O_REG:
        register_mode(a, t, o->reg, o->start, o->end);
        break;
    case O_TOS:
        t->gen->mode = MODE_TOS;
        break;
    case O_WORD:
        word_operand(a, o);
        break;
    case O_LINK:
        t->gen->mode = MODE_EXTERNAL;
        pa_nsetu(&index, o->link);
        put_disp(a, &t->ext, &index, o->start, o->end, 0, 1);
        put_zero_disp(a, &t->ext, o->start, o->end);
        break;
    case O_ABS:
        pa_eval(a, o->a, &v);
        if (v.known && (v.kind == K_ADDRESS || v.kind == K_EXTERNAL) && a->opt.object) {
            pa_err(a, o->a->start, o->a->end, "a label's absolute address is not known until the program is linked");
            pa_help(a, "leave out the @: the label alone gets the right addressing mode");
            pa_throw(a);
        }
        if (v.known && v.kind != K_NUMBER && v.kind != K_ADDRESS) {
            pa_err(a, o->a->start, o->a->end, "an absolute address must be a number or label, but this is %v", &v);
            pa_throw(a);
        }
        t->gen->mode = MODE_ABSOLUTE;
        put_disp(a, &t->ext, &v.num, o->a->start, o->a->end, v.size, v.known);
        break;
    case O_EXT:
        reject_link(a, o);
        t->gen->mode = MODE_EXTERNAL;
        put_disp_of(a, &t->ext, o->a, "a link table index", o->start, o->end);
        put_disp_of(a, &t->ext, o->b, "an external offset", o->start, o->end);
        break;
    case O_REL:
        relative(a, t, o->a, o->reg, o->start, o->end);
        break;
    case O_MEMREL:
        t->gen->mode = MODE_MEMREL + o->reg - W_FP;
        put_disp_of(a, &t->ext, o->a, "an inner displacement", o->start, o->end);
        put_disp_of(a, &t->ext, o->b, "a displacement", o->start, o->end);
        break;
    case O_SYMBASE:
        symbolic_base(a, t, o);
        break;
    case O_LIST:
        pa_err(a, o->start, o->end, "a bracketed list cannot be a general operand");
        pa_throw(a);
        break;
    default:
        expression_operand(a, t, o);
    }
}

static int register_token(pa_state *a, int tok)
{
    const pa_tok *t = &a->toks[tok];
    pa_value v;
    int w = t->kind == T_IDENT ? t->word : W_NONE;
    if (w > W_F7) {
        pa_err(a, t->start, t->end, "expected a general register R0-R7, found %T", tok);
        pa_throw(a);
    }
    if (!w) {
        pa_lookup(a, a->text + t->start, t->end - t->start, t->start, t->end, &v);
        if (!v.known)
            return 0;
        if (v.kind != K_REG) {
            pa_err(a, t->start, t->end, "expected a register, but '%t' is %v", tok, &v);
            pa_throw(a);
        }
        w = v.reg;
    }
    if (!is_general(w)) {
        pa_err(a, t->start, t->end, "expected a general register R0-R7, not %w", w);
        pa_throw(a);
    }
    return w - W_R0;
}

static void general(pa_state *a, const pa_opnd *o, const pa_operand *p)
{
    static const char scales[] = "BWDQ";
    static const pa_gen none;
    pa_gen *g = &a->gens[a->ngens];
    const pa_opnd *plain = o->type == O_INDEXED ? o->base : o;
    target t;
    *g = none;
    g->operand = p;
    g->start = o->start;
    g->end = o->end;
    g->index = g->reg = g->index_reg = g->base_mode = -1;
    t.gen = g;
    t.operand = p;
    t.access = o == plain ? p->access : AC_ADDR;
    t.is_float = o == plain && is_float(p);
    t.ext.data = g->ext;
    t.ext.length = 0;
    plain_gen(a, &t, plain);
    g->length = t.ext.length;
    if (o != plain) {
        g->index_reg = register_token(a, o->tok);
        g->base_mode = g->mode;
        g->index = g->mode << 3 | g->index_reg;
        g->mode = MODE_SCALED + (int) (strchr(scales, o->scale) - scales);
    }
    a->ngens++;
}

/* --- implied operands --------------------------------------------------------------------- */

static int register_operand(pa_state *a, const pa_opnd *o)
{
    pa_value v;
    if (o->type == O_REG) {
        if (is_general(o->reg))
            return o->reg - W_R0;
        pa_err(a, o->start, o->end, "expected a general register R0-R7, not %w", o->reg);
    } else if (o->type == O_EXPR) {
        pa_eval(a, o->a, &v);
        if (!v.known)
            return 0;
        if (v.kind == K_REG && is_general(v.reg))
            return v.reg - W_R0;
        pa_err(a, o->start, o->end, "expected a general register R0-R7, but this is %v", &v);
    } else
        pa_err(a, o->start, o->end, "expected a general register R0-R7");
    pa_throw(a);
    return 0;
}

typedef struct { pa_u8 word, code; } coded;

static int code_of(const coded *table, int word)
{
    for (; table->word; table++)
        if (table->word == word)
            return table->code;
    return -1;
}

static int procreg(pa_state *a, const pa_opnd *o)
{
    static const coded table[] = {{W_UPSR, 0}, {W_DCR, 1}, {W_BPC, 2}, {W_DSR, 3}, {W_CAR, 4}, {W_FP, 8}, {W_SP, 9},
                                  {W_SB, 10}, {W_USP, 11}, {W_CFG, 12}, {W_PSR, 13}, {W_INTBASE, 14}, {W_MOD, 15},
                                  {0, 0}};
    int word = o->type != O_WORD ? W_NONE : o->reg == W_US ? W_UPSR : o->reg, code = code_of(table, word);
    if (code < 0) {
        if (word)
            pa_err(a, o->start, o->end, "%w is not a processor register", word);
        else
            pa_err(a, o->start, o->end, "expected a processor register name");
        pa_help(a, "the names are FP, INTBASE, MOD, PSR, SB, SP, UPSR");
        pa_throw(a);
    }
    if (a->cpu->baseline_procregs && ((code >= 1 && code <= 4) || word == W_USP || word == W_CFG)) {
        pa_err(a, o->start, o->end, "%w is not a processor register of the %s", word, a->cpu->name);
        pa_help(a, "it is an NS32532 register: select --cpu 32532");
        pa_throw(a);
    }
    return code;
}

static int mmureg(pa_state *a, const pa_opnd *o)
{
    static const coded ns32082[] = {{W_BPR0, 0}, {W_BPR1, 1}, {W_PF0, 4}, {W_PF1, 5}, {W_SC, 8}, {W_MSR, 10},
                                    {W_BCNT, 11}, {W_PTB0, 12}, {W_PTB1, 13}, {W_EIA, 15}, {0, 0}};
    static const coded ns32382[] = {{W_MCR, 9}, {W_MSR, 10}, {W_TEAR, 11}, {W_PTB0, 12}, {W_PTB1, 13},
                                    {W_IVAR0, 14}, {W_IVAR1, 15}, {0, 0}};
    const coded *table = a->cpu->mmu == 2 ? ns32382 : ns32082, *entry;
    int word = o->type == O_WORD ? o->reg : W_NONE, code = word ? code_of(table, word) : -1;
    if (code < 0) {
        if (word)
            pa_err(a, o->start, o->end, "%w is not an MMU register of the %s", word, a->cpu->name);
        else
            pa_err(a, o->start, o->end, "this is not an MMU register of the %s", a->cpu->name);
        pa_help(a, "the names are ");
        for (entry = table; entry->word; entry++)
            pa_helpmore(a, entry == table ? "%w" : ", %w", entry->word);
        pa_throw(a);
    }
    if (a->opt.errata && a->cpu->baseline && !a->quiet && (word == W_PF0 || word == W_PF1 || word == W_SC)) {
        pa_warn(a, o->start, o->end, "the NS32082 Rev. L no longer supports %w", word);
        pa_note(a, "National's User Information for the NS32082 Rev. L, item a (UI85)");
        pa_report(a);
    }
    return code;
}

static void check_list(pa_state *a, const pa_opnd *o, const char *what, const char *example)
{
    const pa_tok *t, *u;
    int i, j;
    if (o->type != O_LIST) {
        pa_err(a, o->start, o->end, "expected %s in brackets, such as %s", what, example);
        pa_throw(a);
    }
    for (i = o->tok; i < o->tok_end; i += 2)
        for (j = o->tok; j < i; j += 2) {
            t = &a->toks[i];
            u = &a->toks[j];
            if (pa_samei(a->text + t->start, t->end - t->start, a->text + u->start, u->end - u->start)) {
                pa_err(a, t->start, t->end, "%U is listed twice", i);
                pa_throw(a);
            }
        }
}

static int reglist(pa_state *a, const pa_opnd *o, int reverse)
{
    int i, n, mask = 0;
    check_list(a, o, "a register list", "[R0, R2, R7]");
    for (i = o->tok; i < o->tok_end; i += 2) {
        n = register_token(a, i);
        mask |= 1 << (reverse ? 7 - n : n);
    }
    return mask;
}

static int cfglist(pa_state *a, const pa_opnd *o, int has_de, int *de)
{
    static const char bits[] = "IFMC";
    const pa_tok *t;
    const char *bit;
    int i, value = 0;
    *de = 0;
    check_list(a, o, "a configuration list", "[I, M, F]");
    for (i = o->tok; i < o->tok_end; i += 2) {
        t = &a->toks[i];
        bit = t->end == t->start + 1 ? strchr(bits, UPPER(a->text[t->start])) : NULL;
        if (pa_tokis(a, t, "DE")) {
            if (!has_de) {
                pa_err(a, t->start, t->end, "DE (direct-exception mode) exists only on the NS32CG160");
                pa_help(a, "select --cpu 32CG160");
                pa_throw(a);
            }
            *de = 1;
        } else if (bit)
            value |= 1 << (bit - bits);
        else {
            pa_err(a, t->start, t->end, "'%t' is not a configuration bit", i);
            pa_help(a, has_de ? "the bits are C, M, F and I, and DE" : "the bits are C, M, F and I");
            pa_throw(a);
        }
    }
    if (value & 4 && starts(a->cpu->name, "32GX32") && !a->quiet) {
        pa_warn(a, o->start, o->end, "CFG bit M must be 0 on the GX32 family");
        pa_note(a, "32GX32DS [pdf 8]");
        pa_report(a);
    }
    return value;
}

/* Options are given as words, whose bits here are their positions in these lists, or as a mnemonic's suffix. */
static const char *const string_words[] = {"B", "U", "W", NULL};
static const char *const cinv_words[] = {"A", "D", "I", NULL};
static const char *const bb_words[] = {"-S", "DA", "IA", "S", NULL};

static const char *const *words_of(int kind)
{
    return kind == KD_OPTIONS ? string_words : kind == KD_CINV ? cinv_words : bb_words;
}

static int option(pa_state *a, const pa_opnd *o, int kind)      /* its position, or -1 */
{
    const char *const *words = words_of(kind);
    int minus, i, word = word_of(o, &minus);
    if (word < 0)
        return -1;
    for (i = 0; words[i]; i++)
        if (minus ? words[i][0] == '-' && pa_tokis(a, &a->toks[word], words[i] + 1)
                  : words[i][0] != '-' && pa_tokis(a, &a->toks[word], words[i]))
            return i;
    return -1;
}

static int options(pa_state *a, pa_opnd **taken, int count, int kind)
{
    const char *const *words = words_of(kind);
    const pa_opnd *places[4];
    int i, bit, seen = 0;
    memset((void *) places, 0, sizeof places);
    for (i = 0; i < count; i++) {
        bit = option(a, taken[i], kind);
        if (seen & 1 << bit) {
            pa_err(a, taken[i]->start, taken[i]->end, "the option %s is given twice", words[bit]);
            pa_throw(a);
        }
        seen |= 1 << bit;
        places[bit] = taken[i];
    }
    if (kind == KD_CINV)
        return (seen & 1 ? 4 : 0) | (seen & 4 ? 2 : 0) | (seen & 2 ? 1 : 0);
    if (kind == KD_BB) {
        if ((seen & 6) == 6) {
            pa_err(a, places[2]->start, places[2]->end, "the options DA and IA cannot be combined");
            pa_throw(a);
        }
        if ((seen & 9) == 9) {
            pa_err(a, places[0]->start, places[0]->end, "the options S and -S cannot be combined");
            pa_throw(a);
        }
        return (seen & 2 ? 1 : 0) | (seen & 1 ? 2 : 0);         /* DA, and -S */
    }
    if (a->suffixes)
        for (i = 0; a->suffixes[i]; i++)
            seen |= a->suffixes[i] == 'B' ? 1 : a->suffixes[i] == 'U' ? 2 : 4;
    if ((seen & 6) == 6) {
        if (!places[1] || (places[2] && places[2]->start > places[1]->start))
            places[1] = places[2];
        pa_err(a, places[1] ? places[1]->start : -1, places[1] ? places[1]->end : -1,
               "the options U (until match) and W (while match) cannot be combined");
        pa_throw(a);
    }
    return (seen & 2 ? 6 : seen & 4 ? 2 : 0) | (seen & 1);
}

/* A branch target as a displacement from this instruction. Returns 0 while it is unknown. */
static int branch_target(pa_state *a, const pa_opnd *o, pa_num *distance, int *forced)
{
    const char *name = a->insn->name;
    pa_value v;
    pa_num here, back, zero;
    pa_nset(distance, 0);
    pa_nset(&zero, 0);
    *forced = 0;
    if (o->type == O_EXPR) {
        pa_eval(a, o->a, &v);
        *forced = v.size;
        if (!v.known)
            return 0;
        if (v.kind == K_EXTERNAL || (v.kind == K_ADDRESS && v.area > A_PROGRAM)) {
            pa_err(a, o->start, o->end, "%s cannot reach %v", name, &v);
            pa_note(a, "a branch stays inside the module's own .program area");
            pa_help(a, "call a procedure of another module with CXP");
            pa_throw(a);
        }
        if (v.kind == K_ADDRESS) {
            pa_nsetu(&here, a->here);
            pa_nsub(distance, &v.num, &here);
            return 1;
        }
        if (v.kind == K_NUMBER) {
            pa_err(a, o->start, o->end, "%s's target must be a label or *+n, not a number", name);
            pa_note(a, "for an absolute address, use JUMP @address");
            if (v.num.hi >= 0)
                pa_help(a, "to branch %n bytes from this instruction, write *+%n", &v.num, &v.num);
            else {
                pa_nsub(&back, &zero, &v.num);
                pa_help(a, "to branch %n bytes back, write *-%n", &back, &back);
            }
            pa_throw(a);
        }
        pa_err(a, o->start, o->end, "%s's target must be a label, but this is %v", name, &v);
        pa_throw(a);
    }
    if (o->type == O_REL && o->reg == W_PC) {
        if (!o->a)
            return 1;
        pa_eval(a, o->a, &v);
        if (v.kind == K_NUMBER) {
            *distance = v.num;
            return 1;
        }
    }
    pa_err(a, o->start, o->end, "%s's target must be a label or *+n", name);
    pa_throw(a);
    return 0;
}

/* The index of the link table entry holding a procedure's descriptor. */
static pa_u32 procedure_link(pa_state *a, const pa_opnd *o, const char *what)
{
    pa_value v;
    pa_ref ref;
    if (o->type == O_EXT)
        reject_link(a, o);
    if (o->type == O_EXPR) {
        pa_eval(a, o->a, &v);
        if (!v.known)
            return 0;
        if (pa_procedure_ref(a, &v, o->start, o->end, &ref))
            return (pa_u32) pa_link_index(a, ref.mode, ref.offset, ref.target);
        pa_err(a, o->start, o->end, "%s needs the name of a procedure, but this is %v", what, &v);
    } else
        pa_err(a, o->start, o->end, "%s needs the name of a procedure", what);
    pa_help(a, "it must be a label in .program, or imported with .importp");
    pa_throw(a);
    return 0;
}

static void cxp_index(pa_state *a, const pa_opnd *o, pa_num *index)
{
    pa_value v;
    if (a->opt.object) {
        pa_nsetu(index, procedure_link(a, o, "CXP"));
        return;
    }
    if (o->type == O_EXT && !o->b) {
        pa_eval(a, o->a, &v);
        if (v.known && v.kind != K_NUMBER) {
            pa_err(a, o->a->start, o->a->end, "a link table index must be a number");
            pa_throw(a);
        }
        *index = v.num;
        return;
    }
    pa_err(a, o->start, o->end, "CXP's operand is written EXT(n), the link table index");
    pa_help(a, "to call a procedure by name, assemble an object module with --format aof");
    pa_throw(a);
}

/* A MOVM or CMPM block over 16 bytes. The ISR forbids it; an NS32016 Rev. K used only the low 4 bits of the
 * encoded length, (count-1)*size, so the block it moved or compared was shorter. */
static void warn_block_length(pa_state *a, const pa_opnd *o, int count, int size)
{
    const char *name = a->insn->name, *unit = size == 1 ? "byte" : size == 2 ? "word" : "double word";
    int acted = ((count - 1) * size & 0xF) / size + 1;
    pa_warn(a, o->start, o->end, "a block of %d %ss is %d bytes, but %s allows at most 16", count, unit,
            count * size, name);
    pa_note(a, "ISR 3-29: a block holds 1 to 16 bytes");
    pa_note(a, "an NS32016 Rev. K used only the low 4 bits of the encoded length; on that chip this would %s %d %s%s",
            starts(name, "MOVM") ? "move" : "compare", acted, unit, plural(acted));
    pa_help(a, "split the block into pieces of at most %d %ss, or use %SS%c for a longer string", 16 / size, unit,
            name, 3, name[strlen(name) - 1]);
    pa_report(a);
}

/* --- instructions ------------------------------------------------------------------------- */

static void count_error(pa_state *a, pa_opnd **operands)
{
    const pa_family *f = &pa_families[a->insn->family];
    const pa_operand *p;
    int expected = 0, got = a->ngroups, start = pa_ops_start(a), end = pa_ops_end(a), i;
    for (i = 0; i < f->noperands; i++)
        expected += f->operands[i].kind == KD_OFFLEN ? 2 : !option_kind(f->operands[i].kind);
    if (got > expected)
        start = operands[expected]->start;
    if (got > expected)
        end = operands[got - 1]->end;
    pa_err(a, start, end, "%s takes %d operand%s, but %d %s given", a->insn->name, expected, plural(expected), got,
           got == 1 ? "was" : "were");
    if (got > expected)
        pa_label(a, "unexpected operand%s", plural(got - expected));
    else
        pa_label(a, "expected %d operand%s", expected, plural(expected));
    pa_help(a, "the form is: %s", a->insn->name);
    for (i = 0; i < f->noperands; i++) {
        p = &f->operands[i];
        pa_helpmore(a, i ? ", " : " ");
        if (p->kind == KD_OFFLEN)
            pa_helpmore(a, "offset, length");
        else
            pa_helpmore(a, option_kind(p->kind) ? "[%s...]" : "%s", p->name);
    }
    pa_throw(a);
}

/* Pair the written operands with the table's. Option words are variable in number; EXTS and INSS take an
 * offset and a length. */
static void assign(pa_state *a, pa_opnd **operands, int *first, int *count)
{
    const pa_family *f = &pa_families[a->insn->family];
    int i, kind, need, pos = 0, options_kind = -1, string = 0, minus, word;
    const char *const *words;
    for (i = 0; i < f->noperands; i++) {
        kind = f->operands[i].kind;
        first[i] = pos;
        if (option_kind(kind)) {
            string |= kind == KD_OPTIONS;
            if (options_kind < 0)
                options_kind = kind;
            while (pos < a->ngroups && option(a, operands[pos], kind) >= 0)
                pos++;
        } else {
            need = kind == KD_OFFLEN ? 2 : 1;
            if (pos + need > a->ngroups)
                count_error(a, operands);
            pos += need;
        }
        count[i] = pos - first[i];
    }
    if (a->suffixes && !string) {
        pa_err(a, a->toks[a->op].start, a->toks[a->op].end, "%s takes no options", a->insn->name);
        pa_throw(a);
    }
    if (pos == a->ngroups)
        return;
    word = word_of(operands[pos], &minus);
    if (options_kind >= 0 && word >= 0) {
        pa_err(a, operands[pos]->start, operands[pos]->end, minus ? "'-%t' is not an option of %s"
                                                                  : "'%t' is not an option of %s", word, a->insn->name);
        words = words_of(options_kind);
        pa_help(a, "the options are ");
        for (i = 0; words[i]; i++)
            pa_helpmore(a, i ? ", %s" : "%s", words[i]);
        pa_throw(a);
    }
    count_error(a, operands);
}

static void encode_as(pa_state *a, const pa_insn *ins)
{
    const pa_family *f = &pa_families[ins->family];
    const pa_operand *p;
    pa_opnd **operands, *o;
    pa_value v;
    pa_num n;
    pa_u32 word = ins->value;
    pa_u8 extra[16];
    buffer implied, code;
    int first[4], count[4], i, j, k, forced, known, field;
    implied.data = extra;
    implied.length = 0;
    a->insn = ins;
    a->ngens = 0;
    operands = pa_temp(a, (size_t) (a->ngroups + 1) * sizeof *operands);
    operands[a->ngroups] = NULL;
    for (i = 0; i < a->ngroups; i++)
        operands[i] = pa_parse_operand(a, i);
    if (a->opt.object && a->ngroups && is(a->op_name, "LXPD")) {
        operands[0]->link = procedure_link(a, operands[0], "LXPD");
        operands[0]->type = O_LINK;
    }
    assign(a, operands, first, count);
    for (i = 0; i < f->noperands; i++) {
        p = &f->operands[i];
        o = operands[first[i]];         /* of an option list, perhaps not there */
        field = 0;
        switch (p->kind) {
        case KD_GEN:
            general(a, o, p);
            field = a->gens[a->ngens - 1].mode;
            break;
        case KD_REG:
            field = register_operand(a, o);
            break;
        case KD_QUICK:
            field = quick(a, o);
            break;
        case KD_PROCREG:
            field = procreg(a, o);
            break;
        case KD_MMUREG:
            field = mmureg(a, o);
            break;
        case KD_CFGLIST:
            field = cfglist(a, o, p->lsb2 != 255, &k);
            if (p->lsb2 != 255)
                word |= (pa_u32) k << p->lsb2;
            break;
        case KD_OPTIONS:
        case KD_CINV:
            field = options(a, operands + first[i], count[i], p->kind);
            break;
        case KD_BB:
            k = options(a, operands + first[i], count[i], p->kind);
            field = k & 1;
            word |= (pa_u32) (k >> 1) << p->lsb2;
            break;
        case KD_BIT:
            field = number_in(a, o, 0, 1, "TBITS's operand", &v);
            break;
        case KD_FIELD:
            number_in(a, o, 1, 32, "a field length", &v);
            put_disp(a, &implied, &v.num, o->start, o->end, v.size, 1);
            break;
        case KD_DISP:
            number_value(a, o, "a displacement", &v);
            put_disp(a, &implied, &v.num, o->start, o->end, v.size, 1);
            break;
        case KD_PC:
            known = branch_target(a, o, &n, &forced);
            put_disp(a, &implied, &n, o->start, o->end, forced, known);
            break;
        case KD_CXP:
            cxp_index(a, o, &n);
            put_disp(a, &implied, &n, o->start, o->end, 0, 1);
            break;
        case KD_MOVM:
            k = number_in(a, o, 1, 0x20000000 / ins->ilen, "a block length (in elements)", &v);
            if (k * ins->ilen > 16 && !a->quiet)
                warn_block_length(a, o, k, ins->ilen);
            pa_nset(&n, (k - 1) * ins->ilen);
            put_disp(a, &implied, &n, o->start, o->end, v.size, 1);
            break;
        case KD_SAVE:
        case KD_RESTORE:
            put_byte(&implied, (pa_u32) reglist(a, o, p->kind == KD_RESTORE));
            break;
        case KD_OFFLEN:
            j = number_in(a, o, 0, 7, "a bit offset", &v);
            k = number_in(a, operands[first[i] + 1], 1, 32, "a field length", &v);
            put_byte(&implied, (pa_u32) (j << 5 | (k - 1)));
            break;
        }
        if (p->width)
            word |= (pa_u32) field << p->lsb;
    }
    code.data = a->code;
    code.length = 0;
    for (i = 0; i < f->width; i++)
        put_byte(&code, word >> 8 * i);
    /* Operand A is in the more significant field (specification 2.2). */
    j = a->ngens == 2 && a->gens[1].operand->lsb > a->gens[0].operand->lsb;
    for (i = 0; i < a->ngens; i++)
        if (a->gens[i ^ j].index >= 0)
            put_byte(&code, (pa_u32) a->gens[i ^ j].index);
    for (i = 0; i < a->ngens; i++)
        for (k = 0; k < a->gens[i ^ j].length; k++)
            put_byte(&code, a->gens[i ^ j].ext[k]);
    for (i = 0; i < implied.length; i++)
        put_byte(&code, extra[i]);
    a->code_length = code.length;
}

/* Encode without reporting an error. */
static int try_as(pa_state *a, const pa_insn *ins)
{
    jmp_buf here, *outer = a->fail;
    volatile int worked = 0;
    a->quiet++;
    a->fail = &here;
    if (setjmp(here) == 0) {
        encode_as(a, ins);
        worked = 1;
    }
    a->fail = outer;
    a->quiet--;
    return worked;
}

static int find(const char *name, int length)   /* its first row, or -1 */
{
    int lo = 0, hi = pa_ninsns, middle, order;
    while (lo < hi) {
        middle = (lo + hi) / 2;
        order = strncmp(pa_insns[middle].name, name, (size_t) length);
        if (order < 0)
            lo = middle + 1;
        else
            hi = middle;
    }
    if (lo < pa_ninsns && strncmp(pa_insns[lo].name, name, (size_t) length) == 0 && !pa_insns[lo].name[length])
        return lo;
    return -1;
}

/* The row for this processor set, or -1. */
static int find_here(pa_state *a, const char *name, int length)
{
    short *cached = &a->rows[(length + 5 * name[0] + 3 * name[1] + 7 * name[length - 1] + name[length / 2]) & 63];
    int i = *cached - 1, first;
    if (length > 7)
        return -1;
    if (i >= 0 && pa_insns[i].name[1] == name[1] && strncmp(pa_insns[i].name, name, (size_t) length) == 0
        && !pa_insns[i].name[length])
        return i;
    first = i = find(name, length);
    if (i >= 0)
        for (; i < pa_ninsns && is(pa_insns[i].name, pa_insns[first].name); i++)
            if (pa_insns[i].sets & a->cpu->bit) {
                *cached = (short) (i + 1);
                return i;
            }
    return -1;
}

static void unknown(pa_state *a, const char *name)
{
    const pa_tok *op = &a->toks[a->op];
    int length = op->end - op->start, i = length < 8 ? find(name, length) : -1, sets = 0, count = 0;
    if (i >= 0) {
        for (; i < pa_ninsns && is(pa_insns[i].name, name); i++)
            sets |= pa_insns[i].sets;
        pa_err(a, op->start, op->end, "%s is not available for the processor set %s", name, a->cpu->name);
        for (i = 0; pa_cpus[i].name; i++)
            if (sets & pa_cpus[i].bit) {
                if (count++ == 0)
                    pa_help(a, "it is defined for %s", pa_cpus[i].name);
                else
                    pa_helpmore(a, ", %s", pa_cpus[i].name);
            }
        if (count)
            pa_helpmore(a, ": select one with --cpu");
        pa_throw(a);
    }
    pa_err(a, op->start, op->end, "unknown mnemonic '%t'", a->op);
    pa_label(a, "not an instruction or directive");
    pa_sbegin(a, name, length, 1);
    for (i = 0; i < pa_ninsns; i++)
        if (pa_insns[i].sets & a->cpu->bit)
            pa_soffer(a, pa_insns[i].name, (int) strlen(pa_insns[i].name));
    pa_soffer(a, "BUT", 3);
    pa_soffer(a, "LXPD", 4);
    pa_offer_directives(a);
    pa_send(a);
    pa_throw(a);
}

/* --- warnings ----------------------------------------------------------------------------- */

static const pa_gen *gen_named(const pa_state *a, const char *name)
{
    int i;
    for (i = 0; i < a->ngens; i++)
        if (is(a->gens[i].operand->name, name))
            return &a->gens[i];
    return NULL;
}

#define SOURCE "from National's User Information sheets; --no-errata turns these off"
static const char erratum_mn[] = "NS32016 erratum of Revs. M and N, not listed for R or S, " SOURCE;
static const char erratum_n[] = "NS32016 Rev. N erratum, not listed for R or S, " SOURCE;
static const char not_rev_k[] = "an NS32016 Rev. K did not show this bug in ns32k-probe's few checks, which does not "
                                "rule it out";

static void check_errata(pa_state *a, int start, int end)
{
    const char *name = a->insn->name;
    const pa_gen *g, *first = NULL;
    const pa_family *f;
    int i, rmw = 0;
    for (i = 0; i < a->ngens; i++)
        if (!first || a->gens[i].start < first->start)
            first = &a->gens[i];
    if (((starts(name, "FLOORL") || starts(name, "ROUNDL") || starts(name, "TRUNCL")) && name[6] != 'D')
        && (g = gen_named(a, "src")) != NULL && g->mode == MODE_IMMEDIATE) {
        pa_warn(a, g->start, g->end, "%s with an immediate source can deadlock the CPU and FPU", name);
        pa_note(a, erratum_mn);
        pa_help(a, "load the value into an F register or memory first");
        pa_report(a);
    }
    if ((is(name, "LSHW") || is(name, "LSHD") || is(name, "ASHW") || is(name, "ASHD"))
        && (g = gen_named(a, "dest")) != NULL && g->mode == MODE_TOS) {
        pa_warn(a, g->start, g->end, "%s with destination TOS can shift in the wrong direction and by the wrong "
                                     "count", name);
        pa_note(a, erratum_mn);
        pa_note(a, not_rev_k);
        pa_help(a, "use 0(SP)");
        pa_report(a);
    }
    if (is(name, "RETT") && a->here % 2) {
        pa_warn(a, start, end, "RETT at an odd address can read MOD from the wrong address");
        pa_note(a, erratum_mn);
        pa_help(a, "align it on an even address, for example with .align 2");
        pa_report(a);
    }
    if (is(name, "MOVLF")) {
        pa_warn(a, start, end, "MOVLF of zero sets the underflow flag on the NS32081 Rev. D, and traps if UEN is set");
        pa_note(a, "NS32081 Rev. D erratum (UI85); fixed in Rev. E");
        pa_report(a);
    }
    if (!first || first->base_mode < 0)
        return;
    if (a->prev_insn && first->base_mode < 8 && (is(name, "ADDR") || starts(name, "CHECK") || is(name, "CVTP"))) {
        f = &pa_families[a->prev_insn->family];
        for (i = 0; i < f->noperands; i++)
            rmw |= f->operands[i].kind == KD_GEN && f->operands[i].access == AC_RMW;
        if (rmw) {
            pa_warn(a, first->start, first->end, "%s with an index from a register base, directly after an "
                    "instruction with a read-modify-write operand, can compute the wrong address", name);
            pa_note(a, erratum_n);
            pa_note(a, not_rev_k);
            pa_help(a, "write 0(Rj)[Rx:i] instead of Rj[Rx:i]");
            pa_report(a);
        }
    }
    if ((starts(name, "EXTS") || starts(name, "FFS")) && (first->base_mode < 8 || first->base_mode == MODE_TOS)) {
        pa_warn(a, first->start, first->end, "%s can give a wrong result when its base is %s with a scaled index",
                name, first->base_mode == MODE_TOS ? "TOS" : "a register");
        pa_note(a, "NS32016 erratum of every revision listed, M to S, and of the NS32C016, " SOURCE);
        pa_note(a, "from Rev. R on, only if an earlier write is still waiting for the bus");
        pa_help(a, "write 0(Rj)[Rx:i] instead of Rj[Rx:i], or 0(SP)[Rx:i] instead of TOS[Rx:i]");
        pa_report(a);
    }
}

static int one_of(const char *name, const char *const *names)
{
    for (; *names; names++)
        if (is(name, *names))
            return 1;
    return 0;
}

static void check(pa_state *a)
{
    static const char *const needs_cmpb[] = {"BBAND", "BBOR", "BBXOR", "BBSTOD", "BBFOR", "BITWT", NULL};
    static const char *const pipelined[] = {"CMULD", "CMACD", "MACTD", NULL};
    const char *name = a->insn->name;
    const pa_gen *g, *h;
    int start = a->toks[a->op].start, end = a->toks[a->op].end, i, uses = 0;
    if (a->opt.errata && a->cpu->baseline)
        check_errata(a, start, end);
    if (starts(a->cpu->name, "32CG16") && !a->prev_cmpb && one_of(name, needs_cmpb)) {
        pa_warn(a, start, end, "%s should be immediately preceded by CMPB R2, 0", name);
        pa_note(a, "it relies on PSR.L to skip a zero shift (CG16PRS 2-21, 2-24)");
        pa_report(a);
    }
    if (is(a->cpu->name, "32GX320")) {
        for (i = 0; i < a->ngens; i++)
            uses |= (a->gens[i].reg | 1) == 1 || (a->gens[i].index_reg | 1) == 1;
        if (a->gx_pending) {
            if (uses) {
                pa_warn(a, start, end, "%s reads R0 or R1 too soon after a CMULD, CMACD or MACTD", name);
                pa_note(a, "the result is unpredictable (32GX320DS [pdf 103])");
                pa_report(a);
                a->gx_pending = 0;
            } else if (one_of(name, pipelined))
                a->gx_pending = 0;
            else
                a->gx_pending--;
        }
        if (one_of(name, pipelined))
            a->gx_pending = 2;
    }
    a->prev_insn = a->insn;
    g = gen_named(a, "src1");
    h = gen_named(a, "src2");
    a->prev_cmpb = is(name, "CMPB") && g && g->mode == 2 && h && h->mode == MODE_IMMEDIATE && h->has_immediate
                   && (h->immediate.hi | h->immediate.lo) == 0;
}

/* Encode the current statement, into a->code. */
void pa_encode(pa_state *a)
{
    const char *name = a->op_name, *look = name;
    int length = a->toks[a->op].end - a->toks[a->op].start, row;
    a->suffixes = NULL;
    if (name[0] == 'B' && is(name, "BUT"))
        look = "BR";
    else if (name[0] == 'L' && is(name, "LXPD"))        /* LXPD EXT(n), dest is ADDR EXT(n)+0 (ISR 5-90) */
        look = "ADDR";
    row = find_here(a, look, look == name ? length : (int) strlen(look));
    /* GENIX's suffix form of the string options: SKPSBU, CMPSDW, MOVSBBU. */
    if (row < 0 && length > 5 && (starts(name, "MOVS") || starts(name, "CMPS") || starts(name, "SKPS"))
        && strspn(name + 5, "BUW") == (size_t) length - 5) {
        row = find_here(a, name, 5);
        a->suffixes = name + 5;
    }
    if (row < 0)
        unknown(a, name);
    /* SETCFG has two rows for the NS32CG160. The errors are the first one's. */
    if (row + 1 < pa_ninsns && pa_insns[row + 1].sets & a->cpu->bit && is(pa_insns[row + 1].name, pa_insns[row].name)
        && !try_as(a, &pa_insns[row]) && try_as(a, &pa_insns[row + 1]))
        row++;
    encode_as(a, &pa_insns[row]);
    if (a->final)
        check(a);
}
