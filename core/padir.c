/* padir.c: directives, and the areas, imports and exports of an object module. */
#include "paint.h"

enum {
    D_DATA, D_SIGNED, D_FLOAT, D_BLOCK, D_ALIGN, D_ORG, D_ENTRY, D_DSECT, D_ENDSEG, D_PROGRAM, D_KNOWN,
    D_STATIC, D_AREA, D_MODULE, D_IMPORT, D_IMPORTP, D_EXPORT, D_EXPORTP, D_WEAK, D_COMM, D_DESCRIPTOR, D_HANDLER,
    D_IGNORED, D_LOC, D_PROC, D_FIELD
};

static const struct { const char *name; pa_u8 what, size; } directives[] = {
    {".byte", D_DATA, 1}, {".word", D_DATA, 2}, {".double", D_DATA, 4},
    {".align", D_ALIGN, 0}, {".blkb", D_BLOCK, 1}, {".blkw", D_BLOCK, 2}, {".blkd", D_BLOCK, 4},
    {".program", D_PROGRAM, 0}, {".static", D_STATIC, 0}, {".endseg", D_ENDSEG, 0},
    {".import", D_IMPORT, 0}, {".importp", D_IMPORTP, 0}, {".export", D_EXPORT, 0}, {".exportp", D_EXPORTP, 0},
    {".float", D_FLOAT, 4}, {".long", D_FLOAT, 8}, {".descriptor", D_DESCRIPTOR, 0}, {".comm", D_COMM, 0},
    {".weak", D_WEAK, 0},
    {".sbyte", D_SIGNED, 1}, {".sword", D_SIGNED, 2}, {".sdouble", D_SIGNED, 4},
    {".blkq", D_BLOCK, 8}, {".blkf", D_BLOCK, 4}, {".blkl", D_BLOCK, 8},
    {".org", D_ORG, 0}, {".equ", D_KNOWN, 0}, {".entry", D_ENTRY, 0}, {".include", D_KNOWN, 0},
    {".dsect", D_DSECT, 0}, {".area", D_AREA, 0}, {".module", D_MODULE, 0}, {".handler", D_HANDLER, 0},
    {".title", D_IGNORED, 0}, {".subtitle", D_IGNORED, 0}, {".eject", D_IGNORED, 0}, {".list", D_IGNORED, 0},
    {".nolist", D_IGNORED, 0}, {".width", D_IGNORED, 0}, {".stab", D_IGNORED, 0}, {".stabs", D_IGNORED, 0},
    {".source", D_IGNORED, 0}, {".routine", D_IGNORED, 0}, {".routines", D_IGNORED, 0},
    {".beginblk", D_IGNORED, 0}, {".endblk", D_IGNORED, 0}, {".begintyp", D_IGNORED, 0},
    {".endtyp", D_IGNORED, 0}, {".beginvar", D_IGNORED, 0}, {".endvar", D_IGNORED, 0},
    {".loc", D_LOC, 0}, {".proc", D_PROC, 0}, {".returns", D_PROC, 0}, {".var", D_PROC, 0},
    {".begin", D_PROC, 0}, {".endproc", D_PROC, 0}, {".field", D_FIELD, 0},
    {NULL, 0, 0}
};

#define MAX_ALIGNMENT 1024      /* AOF84 7 */
#define MANY 1000000000

void pa_offer_directives(pa_state *a)
{
    int i;
    for (i = 0; directives[i].name; i++)
        if (directives[i].what < D_IGNORED)
            pa_soffer(a, directives[i].name, (int) strlen(directives[i].name));
}

/* --- helpers ------------------------------------------------------------------------------ */

static int op_start(pa_state *a) { return a->toks[a->op].start; }
static int op_end(pa_state *a) { return a->toks[a->op].end; }

static const pa_tok *first_token(pa_state *a, int group)
{
    return &a->toks[a->groups[2 * group]];
}

static void no_operands(pa_state *a)
{
    if (a->ngroups) {
        pa_err(a, pa_ops_start(a), pa_ops_end(a), "%t takes no operands", a->op);
        pa_throw(a);
    }
}

static void count(pa_state *a, int lo, int hi)
{
    if (a->ngroups >= lo && a->ngroups <= hi)
        return;
    pa_err(a, pa_ops_start(a), pa_ops_end(a), "%t takes %d", a->op, lo);
    if (lo != hi)
        pa_helpmore(a, " to %d", hi);
    pa_helpmore(a, " operand%s, not %d", hi == 1 ? "" : "s", a->ngroups);
    pa_throw(a);
}

static void single(pa_state *a, int group, const char *what, pa_value *v)
{
    pa_node *n;
    pa_cursor(a, a->groups[2 * group], a->groups[2 * group + 1]);
    n = pa_parse_expr(a);
    if (pa_cur(a)->kind != T_END) {
        pa_err(a, pa_cur(a)->start, pa_cur(a)->end, "unexpected %T after %s", pa_curtok(a), what);
        pa_throw(a);
    }
    pa_eval(a, n, v);
}

/* --- data --------------------------------------------------------------------------------- */

/* A [count] before a data value. Leaves the cursor at the value. */
static pa_u32 repeat(pa_state *a, int group)
{
    pa_node *n;
    pa_value v;
    pa_cursor(a, a->groups[2 * group], a->groups[2 * group + 1]);
    if (!pa_at(a, '['))
        return 1;
    a->pos++;
    n = pa_parse_expr(a);
    pa_expect(a, ']', "after the repeat count");
    pa_eval(a, n, &v);
    if (!v.known)
        return 0;
    if (v.kind != K_NUMBER) {
        pa_err(a, n->start, n->end, "a repeat count must be a number, but this is %v", &v);
        pa_throw(a);
    }
    if (v.num.hi < 0) {
        pa_err(a, n->start, n->end, "a repeat count cannot be negative (%n)", &v.num);
        pa_throw(a);
    }
    return v.num.lo;
}

static void check_relocatable(pa_state *a, int start, int end)
{
    if (a->in_dsect)
        return;                                 /* pa_emitted() reports it */
    pa_check_initialised(a, start, end);
    if (a->area == A_PROGRAM) {
        pa_err(a, start, end, ".program cannot hold an address or a descriptor for the linker to fill in");
        pa_note(a, "the code area is position-independent, and may be shared between processes");
        pa_help(a, "put it in .static; within .program, a difference such as label - table is allowed");
        pa_throw(a);
    }
}

/* Have the linker fill a double word, and leave room for it. */
static void relocated(pa_state *a, const pa_ref *ref)
{
    pa_area *area = &a->areas[a->area];
    pa_reloc *r;
    if (a->final && !a->in_dsect) {
        r = pa_alloc(a, sizeof *r);
        r->next = NULL;
        r->offset = area->length;
        r->ref = *ref;
        *area->last = r;
        area->last = &r->next;
        area->names_symbols |= ref->mode == M_SYMBOL || ref->mode == M_PROCEDURE;
    }
    pa_emit(a, NULL, 4);
}

static void data_reference(pa_state *a, const pa_value *v, int size, int is_signed, const pa_node *n, pa_ref *ref)
{
    if (size != 4 || is_signed) {
        pa_err(a, n->start, n->end, "%t cannot hold %v", a->op, v);
        pa_note(a, "the linker can only fill in a whole double word");
        pa_help(a, "use .double");
        pa_throw(a);
    }
    if (v->kind == K_EXTERNAL && a->imports[v->area].procedure) {
        pa_err(a, n->start, n->end, ".double cannot hold %v", v);
        pa_help(a, "use .descriptor for a pointer to a procedure");
        pa_throw(a);
    }
    ref->mode = v->kind == K_ADDRESS ? M_AREA : M_SYMBOL;
    ref->offset = v->num.lo;
    ref->target = v->area;
}

static void data(pa_state *a, int size, int is_signed)
{
    int i, j, length, varies;
    pa_u32 n;
    pa_node *node;
    pa_value v;
    pa_num lo, hi;
    pa_ref ref;
    pa_u8 bytes[4];
    char *text;
    count(a, 1, MANY);
    pa_nset(&lo, size == 1 ? -0x80 : size == 2 ? -0x8000 : -0x7FFFFFFF - 1);
    pa_nsetu(&hi, size == 1 ? 0xFFU : size == 2 ? 0xFFFFU : 0xFFFFFFFFU);
    if (is_signed)
        hi.lo >>= 1;
    for (i = 0; i < a->ngroups; i++) {
        n = repeat(a, i);
        if (size == 1 && pa_cur(a)->kind == T_STRING && pa_peek(a, 1)->kind == T_END) {
            text = pa_temp(a, (size_t) (pa_cur(a)->end - pa_cur(a)->start));
            length = pa_decode(a, pa_cur(a), text);
            if (!length) {
                pa_err(a, pa_cur(a)->start, pa_cur(a)->end, "empty string");
                pa_throw(a);
            }
            for (; n; n--)
                pa_emit(a, (const pa_u8 *) text, (pa_u32) length);
            continue;
        }
        node = pa_parse_expr(a);
        if (pa_cur(a)->kind != T_END) {
            pa_err(a, pa_cur(a)->start, pa_cur(a)->end, "unexpected %T in a data value", pa_curtok(a));
            pa_help(a, "separate values with commas");
            pa_throw(a);
        }
        varies = a->varies;
        pa_eval(a, node, &v);
        a->varies = varies;                     /* a value can change, but not how many bytes it takes */
        if (a->opt.object && v.known && (v.kind == K_ADDRESS || v.kind == K_EXTERNAL)) {
            data_reference(a, &v, size, is_signed, node, &ref);
            check_relocatable(a, node->start, node->end);
            for (; n; n--)
                relocated(a, &ref);
            continue;
        }
        if (!v.known)
            pa_nset(&v.num, 0);
        else if (v.kind != K_NUMBER && v.kind != K_ADDRESS) {
            pa_err(a, node->start, node->end, "%t needs a number or address, but this is %v", a->op, &v);
            if (v.kind == K_FLOAT)
                pa_help(a, "use .float or .long for floating-point data");
            pa_throw(a);
        }
        if (pa_ncmp(&v.num, &lo) < 0 || pa_ncmp(&v.num, &hi) > 0) {
            pa_err(a, node->start, node->end, "%n does not fit in %d byte%s", &v.num, size, size > 1 ? "s" : "");
            pa_help(a, "%t holds %n to %n", a->op, &lo, &hi);
            pa_throw(a);
        }
        for (j = 0; j < size; j++)
            bytes[j] = (pa_u8) (v.num.lo >> 8 * j & 0xFF);
        if (v.num.lo == 0 && n < 0x10000000U)
            pa_emit(a, NULL, n * (pa_u32) size);
        else
            for (; n; n--)
                pa_emit(a, bytes, (pa_u32) size);
    }
    pa_emitted(a);
}

static void floats(pa_state *a, int size)
{
    int i, j;
    pa_u32 n, hi, lo;
    pa_node *node;
    pa_value v;
    pa_u8 bytes[8];
    count(a, 1, MANY);
    for (i = 0; i < a->ngroups; i++) {
        n = repeat(a, i);
        node = pa_parse_expr(a);
        if (pa_cur(a)->kind != T_END) {
            pa_err(a, pa_cur(a)->start, pa_cur(a)->end, "unexpected %T in a data value", pa_curtok(a));
            pa_throw(a);
        }
        pa_eval(a, node, &v);
        if (v.kind == K_FLOAT && v.exact && v.exact != size) {
            pa_err(a, node->start, node->end, "this bit pattern is %d bits, but %t stores %d", v.exact * 8, a->op,
                   size * 8);
            pa_throw(a);
        }
        if (!pa_float_bytes(a, &v, size, node->start, node->end, &hi, &lo)) {
            pa_err(a, node->start, node->end, "%t needs a floating-point value, but this is %v", a->op, &v);
            pa_throw(a);
        }
        for (j = 0; j < 4; j++) {
            bytes[j] = (pa_u8) (lo >> 8 * j & 0xFF);
            bytes[j + 4] = (pa_u8) (hi >> 8 * j & 0xFF);
        }
        for (; n; n--)
            pa_emit(a, bytes, (pa_u32) size);
    }
    pa_emitted(a);
}

static void block(pa_state *a, int unit)
{
    pa_value v;
    count(a, 0, 1);
    pa_setnum(&v, 1);
    if (a->ngroups) {
        single(a, 0, "the count", &v);
        if (!v.known)
            pa_nset(&v.num, 0);
        else if (v.kind != K_NUMBER) {
            pa_err(a, pa_ops_start(a), pa_ops_end(a), "%t's count must be a number, but this is %v", a->op, &v);
            pa_throw(a);
        }
        if (v.num.hi < 0) {
            pa_err(a, pa_ops_start(a), pa_ops_end(a), "%t's count cannot be negative (%n)", a->op, &v.num);
            pa_throw(a);
        }
    }
    if (a->in_dsect) {
        while (unit--)
            pa_nadd(&a->dsect, &a->dsect, &v.num);
        return;
    }
    if (v.num.hi || v.num.lo > 0x7FFFFFFFU / (pa_u32) unit)
        pa_no_memory(a);
    pa_emit(a, NULL, v.num.lo * (pa_u32) unit);
    pa_emitted(a);
}

/* --- layout ------------------------------------------------------------------------------- */

static void align(pa_state *a)
{
    pa_value n, k;
    pa_num gap, zero, here;
    pa_area *area = &a->areas[a->area];
    int start, end;
    count(a, 1, 2);
    start = pa_ops_start(a);
    end = pa_ops_end(a);
    single(a, 0, "the alignment", &n);
    pa_setnum(&k, 0);
    if (a->ngroups > 1)
        single(a, 1, "the offset", &k);
    if (n.kind != K_NUMBER || k.kind != K_NUMBER) {
        pa_err(a, start, end, n.kind != K_NUMBER ? "the alignment must be a number" : "the offset must be a number");
        pa_throw(a);
    }
    pa_nset(&zero, 0);
    if (pa_ncmp(&n.num, &zero) <= 0) {
        pa_err(a, start, end, "the alignment must be positive, not %n", &n.num);
        pa_throw(a);
    }
    if (a->opt.object && !a->in_dsect) {
        if (n.num.lo & (n.num.lo - 1) || n.num.lo > MAX_ALIGNMENT) {
            pa_err(a, start, end, "an object module can only align to a power of 2 up to %d, not %n", MAX_ALIGNMENT,
                   &n.num);
            pa_throw(a);
        }
        if (area->align < n.num.lo)
            area->align = n.num.lo;
    }
    pa_nsetu(&here, a->here);
    pa_nsub(&gap, &k.num, a->in_dsect ? &a->dsect : &here);
    pa_nsetu(&gap, pa_nmod(&gap, n.num.lo));
    if (a->in_dsect)
        pa_nadd(&a->dsect, &a->dsect, &gap);
    else {
        pa_emit(a, NULL, gap.lo);
        pa_emitted(a);
    }
}

static void org(pa_state *a)
{
    pa_value v;
    pa_num here, origin;
    pa_sym *s;
    int start, end;
    if (a->opt.object) {
        pa_err(a, op_start(a), op_end(a), ".org cannot be used in an object module");
        pa_note(a, "the linker decides where each area goes");
        pa_help(a, "remove it; use .blkb to leave a gap");
        pa_throw(a);
    }
    count(a, 1, 1);
    start = pa_ops_start(a);
    end = pa_ops_end(a);
    single(a, 0, "the address", &v);
    if (!v.known) {
        pa_err(a, start, end, ".org's address must not depend on a later symbol");
        pa_throw(a);
    }
    if (v.kind != K_NUMBER && v.kind != K_ADDRESS) {
        pa_err(a, start, end, ".org needs an address, but this is %v", &v);
        pa_throw(a);
    }
    if (v.num.hi) {
        pa_err(a, start, end, "the address %n is outside the 32-bit address space", &v.num);
        pa_throw(a);
    }
    pa_nsetu(&here, a->here);
    if (!a->areas[0].length && !a->origin_given) {
        /* The first .org, before anything is emitted, sets the load address. */
        for (s = a->first_sym; s; s = s->after)
            if (s->kind == S_LABEL && s->value.kind == K_ADDRESS && !(s->value.flags & SV_NEGATIVE)
                && s->value.u.lo == a->here)
                s->value.u.lo = v.num.lo;
        a->origin = a->location = v.num.lo;
        a->origin_given = 1;
        return;
    }
    if (pa_ncmp(&v.num, &here) < 0) {
        pa_nsetu(&origin, a->origin);
        pa_err(a, start, end, ".org cannot move backwards, from H'%x to H'%x", &here, &v.num);
        pa_note(a, "the load address is H'%x", &origin);
        pa_throw(a);
    }
    pa_emit(a, NULL, v.num.lo - a->here);
    pa_emitted(a);
}

static void entry(pa_state *a)
{
    pa_value v;
    int start, end;
    count(a, 1, 1);
    start = pa_ops_start(a);
    end = pa_ops_end(a);
    single(a, 0, "the entry point", &v);
    if (v.known && v.kind != K_ADDRESS && v.kind != K_NUMBER) {
        pa_err(a, start, end, ".entry needs a label or address, but this is %v", &v);
        pa_throw(a);
    }
    if (a->opt.object && v.known && (v.kind != K_ADDRESS || v.area != A_PROGRAM)) {
        pa_err(a, start, end, "the entry point must be a label in .program, but this is %v", &v);
        pa_throw(a);
    }
    if (a->has_entry && a->final) {
        pa_err(a, op_start(a), op_end(a), "the entry point is already set by an earlier .entry");
        pa_throw(a);
    }
    a->has_entry = 1;
    a->entry = v.num.lo;
}

static void dsect(pa_state *a)
{
    pa_value v;
    count(a, 0, 1);
    if (a->in_dsect) {
        pa_err(a, op_start(a), op_end(a), ".dsect cannot be nested");
        pa_throw(a);
    }
    pa_setnum(&v, 0);
    if (a->ngroups) {
        single(a, 0, "the starting offset", &v);
        if (v.kind != K_NUMBER) {
            pa_err(a, pa_ops_start(a), pa_ops_end(a), ".dsect's starting offset must be a number");
            pa_throw(a);
        }
    }
    a->in_dsect = 1;
    a->dsect = v.num;
}

/* --- areas -------------------------------------------------------------------------------- */

static int new_area(pa_state *a, const char *name, pa_u32 flags)
{
    int old_room = a->areas_room;
    pa_area *area;
    if (a->nareas == 0xFFFF)
        pa_no_memory(a);
    pa_grow(a, (void **) &a->areas, &a->areas_room, a->nareas + 1, sizeof *a->areas);
    if (a->areas_room > old_room)
        memset(a->areas + old_room, 0, (size_t) (a->areas_room - old_room) * sizeof *a->areas);
    area = &a->areas[a->nareas];
    area->name = name;
    area->flags = flags;
    area->align = 4;
    area->before = area->length;                /* what the area of this number held in the last pass */
    area->length = 0;
    area->relocs = NULL;
    area->names_symbols = 0;
    return a->nareas++;
}

/* `last` points into an area, and areas move as their array grows: set it when it is first wanted. */
void pa_select(pa_state *a, int area)
{
    pa_reloc **last;
    a->area = area;
    a->location = (area ? 0 : a->origin) + a->areas[area].length;
    for (last = &a->areas[area].relocs; *last; last = &(*last)->next)
        ;
    a->areas[area].last = last;
}

void pa_start_areas(pa_state *a)
{
    int i;
    a->nareas = 0;
    a->area_depth = 0;
    a->nlinks = 0;
    a->has_module = a->has_handler = 0;
    for (i = 0; i < LINK_BUCKETS; i++)
        a->link_buckets[i] = -1;
    new_area(a, NULL, 0);
    if (a->opt.object) {
        new_area(a, ".program", AF_READONLY | AF_PIC | AF_SHARED | AF_CODE);
        new_area(a, ".static", 0);
    }
    pa_select(a, a->opt.object ? A_PROGRAM : 0);
}

static void enter(pa_state *a, int area)
{
    if (a->in_dsect) {
        pa_err(a, op_start(a), op_end(a), "%t cannot appear in a .dsect", a->op);
        pa_help(a, "close the .dsect with .endseg first");
        pa_throw(a);
    }
    pa_grow(a, (void **) &a->area_stack, &a->stack_room, a->area_depth + 1, sizeof(int));
    a->area_stack[a->area_depth++] = a->area;
    pa_select(a, area);
}

static void named_area(pa_state *a)
{
    static const struct { const char *name; pa_u8 flag; } attributes[] = {{"READONLY", AF_READONLY},
                                                                          {"NOINIT", AF_NOINIT}};
    const pa_tok *t;
    pa_u32 flags = 0;
    int i, j, length;
    const char *name;
    count(a, 1, 3);
    for (i = 0; i < a->ngroups; i++) {
        t = first_token(a, i);
        if (a->groups[2 * i + 1] != a->groups[2 * i] + 1 || t->kind != T_IDENT) {
            pa_err(a, t->start, t->end, "expected a name, found %T", a->groups[2 * i]);
            pa_help(a, ".area takes a name, then READONLY or NOINIT");
            pa_throw(a);
        }
    }
    t = first_token(a, 0);
    pa_check_symbol(a, a->groups[0]);
    name = a->text + t->start;
    length = t->end - t->start;
    if (*name == '.') {
        pa_err(a, t->start, t->end, "an area's name cannot start with '.'");
        pa_help(a, "the predefined areas are selected with .program and .static");
        pa_throw(a);
    }
    for (i = 1; i < a->ngroups; i++) {
        t = first_token(a, i);
        for (j = 0; j < 2 && !pa_tokis(a, t, attributes[j].name); j++)
            ;
        if (j == 2) {
            pa_err(a, t->start, t->end, "unknown area attribute '%t'", a->groups[2 * i]);
            pa_sbegin(a, a->text + t->start, t->end - t->start, 1);
            pa_soffer(a, attributes[0].name, 8);
            pa_soffer(a, attributes[1].name, 6);
            if (!pa_send(a))
                pa_help(a, "the attributes are READONLY and NOINIT");
            pa_throw(a);
        }
        flags |= attributes[j].flag;
    }
    for (i = A_STATIC + 1; i < a->nareas; i++)
        if (!(a->areas[i].flags & AF_COMMON) && pa_same(a->areas[i].name, (int) strlen(a->areas[i].name), name, length))
            break;
    if (i < a->nareas && a->ngroups > 1 && a->areas[i].flags != flags) {
        pa_err(a, pa_ops_start(a), pa_ops_end(a), "the area '%S' was declared with different attributes", name, length);
        pa_help(a, "give the attributes the first time only");
        pa_throw(a);
    }
    if (i == a->nareas) {
        char *copy = pa_alloc(a, (size_t) length + 1);
        memcpy(copy, name, (size_t) length);
        copy[length] = 0;
        new_area(a, copy, flags);
    }
    enter(a, i);
}

/* --- names in object modules -------------------------------------------------------------- */

/* Why a name cannot be an external name, added to the message begun. Returns 0 if it can be one. */
static int bad_name(const char *name, int length)
{
    int i;
    if (length == 0 || length > 255)
        return 1;
    for (i = 0; i < length; i++)
        if ((unsigned char) name[i] < 32 || (unsigned char) name[i] > 126)
            return 1;
    return 0;
}

int pa_name_problem(pa_state *a, const char *name, int length)
{
    if (!bad_name(name, length))
        return 0;
    if (!length)
        pa_helpmore(a, "it is empty");
    else if (length > 255)
        pa_helpmore(a, "it is %d characters long, and the limit is 255", length);
    else
        pa_helpmore(a, "it has a character that is not printable ASCII");
    return 1;
}

static void check_name(pa_state *a, const char *name, int length, const pa_tok *t)
{
    if (!bad_name(name, length))
        return;
    pa_err(a, t->start, t->end, "'%S' cannot be a name in an object module: ", name, length);
    pa_name_problem(a, name, length);
    pa_throw(a);
}

static char *string_name(pa_state *a, const pa_tok *t, int *length)
{
    char *name = pa_temp(a, (size_t) (t->end - t->start));
    *length = pa_decode(a, t, name);
    check_name(a, name, *length, t);
    return name;
}

static const char *keep(pa_state *a, const char *name, int length)
{
    char *copy;
    if (name >= a->text && name < a->text + a->text_length)
        return name;                            /* the source stays in memory */
    copy = pa_alloc(a, (size_t) length + 1);
    memcpy(copy, name, (size_t) length);
    return copy;
}

static int find_import(pa_state *a, const char *module, int module_length, const char *name, int length, int procedure)
{
    int i;
    for (i = a->import_buckets[pa_hash(name, length) % LINK_BUCKETS]; i >= 0; i = a->imports[i].next)
        if (a->imports[i].procedure == procedure && pa_same(a->imports[i].name, a->imports[i].name_length, name, length)
            && pa_same(a->imports[i].module, a->imports[i].module_length, module, module_length))
            break;
    return i;
}

static int import_of(pa_state *a, const char *module, int module_length, const char *name, int length, int procedure)
{
    int i = find_import(a, module, module_length, name, length, procedure), *bucket;
    pa_import *p;
    if (i >= 0)
        return i;
    if (a->nimports == 0xFFFF)
        pa_no_memory(a);
    pa_grow(a, (void **) &a->imports, &a->imports_room, a->nimports + 1, sizeof *a->imports);
    p = &a->imports[a->nimports];
    bucket = &a->import_buckets[pa_hash(name, length) % LINK_BUCKETS];
    p->module = module_length ? keep(a, module, module_length) : "";
    p->module_length = (unsigned short) module_length;
    p->name = keep(a, name, length);
    p->name_length = (unsigned short) length;
    p->procedure = (pa_u8) procedure;
    p->exported = 0;
    p->next = *bucket;
    return *bucket = a->nimports++;
}

static void module(pa_state *a)
{
    const pa_tok *t;
    const char *name;
    int length;
    count(a, 1, 1);
    t = first_token(a, 0);
    if (a->groups[1] != a->groups[0] + 1 || (t->kind != T_IDENT && t->kind != T_STRING)) {
        pa_err(a, pa_ops_start(a), pa_ops_end(a), ".module takes one name");
        pa_help(a, "write .module name, or .module 'name'");
        pa_throw(a);
    }
    if (t->kind == T_STRING)
        name = string_name(a, t, &length);
    else {
        name = a->text + t->start;
        length = t->end - t->start;
        check_name(a, name, length, t);
    }
    if (a->has_module) {
        pa_err(a, op_start(a), op_end(a), "the module is already named by an earlier .module");
        pa_throw(a);
    }
    a->has_module = 1;
    if (a->final) {
        a->module = keep(a, name, length);
        a->module_length = length;
    }
}

/* symbol, symbol = 'external', or symbol = 'module':'external'. Returns the symbol's token, and sets the import. */
static const pa_tok *alias(pa_state *a, int group, int importing, int procedure, int *external)
{
    const pa_tok *t, *last;
    const char *name, *from = "";
    int length, from_length = 0, tok, second = 0;
    if (group >= a->ngroups) {
        pa_err(a, op_start(a), op_end(a), "%t takes at least one symbol", a->op);
        pa_throw(a);
    }
    tok = a->groups[2 * group];
    pa_cursor(a, tok, a->groups[2 * group + 1]);
    t = last = pa_next(a);
    if (t->kind != T_IDENT) {
        pa_err(a, t->start, t->end, "expected a symbol, found %T", tok);
        pa_throw(a);
    }
    if (t->word) {
        pa_err(a, t->start, t->end, "'%t' is a reserved word and cannot be used as a symbol", tok);
        pa_help(a, "give it another name here: %t _%t = '%t'", a->op, tok, tok);
        pa_throw(a);
    }
    name = a->text + t->start;
    length = t->end - t->start;
    if (pa_at(a, '=')) {
        do {
            a->pos++;
            last = pa_cur(a);
            if (last->kind != T_STRING) {
                /* If there is a module name before this, it is checked first. */
                pa_err(a, last->start, last->end, "expected a name in quotes, found %T", pa_curtok(a));
                pa_help(a, "write %t %t = 'name'", a->op, tok);
                pa_throw(a);
            }
            a->pos++;
            if (second) {
                from = name;
                from_length = length;
            }
            name = string_name(a, last, &length);
        } while (importing && pa_at(a, ':') && !second++);
    }
    if (pa_cur(a)->kind != T_END) {
        pa_err(a, pa_cur(a)->start, pa_cur(a)->end, "unexpected %T after the symbol", pa_curtok(a));
        pa_help(a, "separate symbols with commas");
        pa_throw(a);
    }
    check_name(a, name, length, last);
    *external = import_of(a, from, from_length, name, length, procedure);
    return t;
}

static void imports(pa_state *a, int procedure)
{
    const pa_tok *t;
    pa_value v;
    pa_sym *s;
    int i = 0, external;
    do {
        t = alias(a, i, 1, procedure, &external);
        s = pa_find(a, a->text + t->start, t->end - t->start);
        if (s && s->kind == S_IMPORT) {
            if (s->value.extra != external) {
                pa_span first;
                pa_err(a, t->start, t->end, "'%S' is already imported differently", s->name, s->length);
                pa_place(a, s->name, s->length, &first);
                pa_related(a, first, "first imported here");
                pa_throw(a);
            }
            continue;
        }
        pa_setnum(&v, 0);
        v.kind = K_EXTERNAL;
        v.area = (unsigned short) external;
        pa_set_symbol(a, t->start, t->end, &v, S_IMPORT);
    } while (++i < a->ngroups);
}

static void exports(pa_state *a, int procedure)
{
    const pa_tok *t;
    pa_export *e;
    pa_sym *s;
    int i = 0, external;
    if (!a->final)                              /* they don't affect the layout */
        return;
    do {
        t = alias(a, i, 0, procedure, &external);
        s = pa_intern(a, a->text + t->start, t->end - t->start);
        if (s->exported) {
            e = &a->exports[s->exported - 1];
            if (e->external != external) {
                pa_err(a, t->start, t->end, "'%S' is already exported differently", s->name, s->length);
                pa_related(a, e->span, "first exported here");
                pa_throw(a);
            }
            continue;
        }
        if (a->nexports == 0xFFFE)
            pa_no_memory(a);
        pa_grow(a, (void **) &a->exports, &a->exports_room, a->nexports + 1, sizeof *a->exports);
        e = &a->exports[a->nexports++];
        e->symbol = a->text + t->start;
        e->length = (unsigned short) (t->end - t->start);
        e->external = (unsigned short) external;
        e->span = pa_here(a, t->start, t->end);
        s->exported = (unsigned short) a->nexports;
    } while (++i < a->ngroups);
}

static void resolve(pa_state *a, pa_export *e)
{
    pa_import *p = &a->imports[e->external];
    pa_value v;
    int start = e->span.start, end = e->span.end;
    int other = find_import(a, "", 0, p->name, p->name_length, !p->procedure);
    int first = p->exported ? p->exported : other >= 0 ? a->imports[other].exported : 0;
    if (first) {
        pa_err(a, start, end, "'%S' is already exported", p->name, p->name_length);
        pa_related(a, a->exports[first - 1].span, "first exported here");
        pa_throw(a);
    }
    p->exported = (unsigned short) (e - a->exports + 1);
    pa_lookup(a, e->symbol, e->length, start, end, &v);
    e->value = v.num.lo;
    e->area = v.kind == K_ADDRESS ? v.area : 0;
    if (p->procedure) {
        if (v.kind != K_ADDRESS || v.area != A_PROGRAM) {
            pa_err(a, start, end, ".exportp needs a label in .program, but '%S' is %v", e->symbol, e->length, &v);
            pa_help(a, "export data with .export %S", e->symbol, e->length);
            pa_throw(a);
        }
        e->type = 2;
    } else if (v.kind == K_ADDRESS)
        e->type = 1;
    else if (v.kind == K_NUMBER)
        e->type = 0;
    else {
        pa_err(a, start, end, ".export needs a label or a number, but '%S' is %v", e->symbol, e->length, &v);
        pa_throw(a);
    }
}

/* Work out the exported symbols, once every symbol is defined. */
void pa_resolve_exports(pa_state *a)
{
    jmp_buf here;
    volatile int i;
    pa_export *e;
    a->fail = &here;
    for (i = 0; i < a->nexports; i++) {
        e = &a->exports[i];
        a->file = e->span.file;
        a->lineno = e->span.line;
        if (setjmp(here) == 0)
            resolve(a, &a->exports[i]);
    }
    a->fail = NULL;
}

/* .weak, which compilers write. The object format has no weak symbols, so all it does is to say so. */
static void weak(pa_state *a)
{
    const pa_tok *t;
    pa_weak *w;
    int i = 0, first, last;
    do {
        first = i < a->ngroups ? a->groups[2 * i] : 0;
        last = i < a->ngroups ? a->groups[2 * i + 1] - 1 : -1;
        t = &a->toks[first];
        if (last != first || t->kind != T_IDENT || t->word) {
            pa_err(a, last < first ? pa_ops_start(a) : t->start, last < first ? pa_ops_end(a) : a->toks[last].end,
                   ".weak takes symbols, separated by commas");
            pa_throw(a);
        }
        if (a->final) {                         /* its definition and export may come later */
            w = pa_alloc(a, sizeof *w);
            w->next = NULL;
            w->symbol = a->text + t->start;
            w->length = (unsigned short) (t->end - t->start);
            w->span = pa_here(a, t->start, t->end);
            *a->last_weak = w;
            a->last_weak = &w->next;
        }
    } while (++i < a->ngroups);
}

/* Check the symbols of each .weak, once every symbol is defined and exported. */
void pa_check_weaks(pa_state *a)
{
    const pa_weak *w;
    const pa_sym *s;
    int start, end;
    for (w = a->weaks; w; w = w->next) {
        a->file = w->span.file;
        a->lineno = w->span.line;
        start = w->span.start;
        end = w->span.end;
        s = pa_find(a, w->symbol, w->length);
        if (!s || !s->kind || s->kind == S_IMPORT) {
            pa_err(a, start, end, "'%S' is not defined in this file, and Acorn's linker has no weak references",
                   w->symbol, w->length);
            pa_help(a, "define it here, or if another module always does, use .importp or .import instead of .weak");
        } else if (!s->exported) {
            pa_err(a, start, end, "'%S' is weak, but is not exported", w->symbol, w->length);
            pa_help(a, "add .exportp %S for a procedure or .export %S for data", w->symbol, w->length, w->symbol,
                    w->length);
        } else {
            pa_warn(a, start, end, "'%S' cannot be weak, as Acorn's object format has no weak symbols", w->symbol,
                    w->length);
            pa_note(a, "it is an ordinary symbol: if another module defines it too, linking them is an error");
        }
        pa_report(a);
    }
}

static void common(pa_state *a)
{
    const pa_tok *t;
    const pa_import *p;
    pa_value size, v;
    int i, j, external, area;
    char *name;
    if (a->ngroups % 2 || !a->ngroups) {
        pa_err(a, pa_ops_start(a), pa_ops_end(a), ".comm takes pairs of a name and a size");
        pa_help(a, "write .comm name, size");
        pa_throw(a);
    }
    for (i = 0; i < a->ngroups; i += 2) {
        t = alias(a, i, 0, 0, &external);
        single(a, i + 1, "the size", &size);
        if (size.known && (size.kind != K_NUMBER || size.num.hi < 0 || size.num.lo == 0)) {
            pa_err(a, first_token(a, i + 1)->start, first_token(a, i + 1)->end,
                   "a common area's size must be a positive number");
            pa_throw(a);
        }
        p = &a->imports[external];
        for (j = A_STATIC + 1; j < a->nareas; j++)
            if (a->areas[j].flags & AF_COMMON
                && pa_samei(a->areas[j].name, (int) strlen(a->areas[j].name), p->name, p->name_length)) {
                pa_err(a, t->start, t->end, "the common area '%S' is already declared", p->name, p->name_length);
                pa_note(a, "the names of areas are not case-sensitive");
                pa_throw(a);
            }
        name = pa_alloc(a, (size_t) p->name_length + 1);
        memcpy(name, p->name, p->name_length);
        name[p->name_length] = 0;
        area = new_area(a, name, AF_PIC | AF_COMMON | AF_NOINIT | AF_NONAMES);
        a->areas[area].length = size.num.lo;
        pa_setaddr(&v, 0, area);
        pa_set_symbol(a, t->start, t->end, &v, S_COMMON);
    }
}

/* --- references --------------------------------------------------------------------------- */

/* The index of the link table entry for a reference. Everything that uses it shares one entry. */
int pa_link_index(pa_state *a, int mode, pa_u32 offset, int target)
{
    int *bucket = &a->link_buckets[(offset ^ (pa_u32) (target << 2) ^ (pa_u32) mode) % LINK_BUCKETS], i;
    pa_link *l;
    for (i = *bucket; i >= 0; i = a->links[i].next)
        if (a->links[i].ref.offset == offset && a->links[i].ref.target == target && a->links[i].ref.mode == mode)
            return i;
    pa_grow(a, (void **) &a->links, &a->links_room, a->nlinks + 1, sizeof *a->links);
    l = &a->links[a->nlinks];
    l->ref.offset = offset;
    l->ref.target = (unsigned short) target;
    l->ref.mode = (pa_u8) mode;
    l->next = *bucket;
    return *bucket = a->nlinks++;
}

/* How the linker is to make a procedure's descriptor. Returns 0 if the value is not a procedure. */
int pa_procedure_ref(pa_state *a, const pa_value *v, int start, int end, pa_ref *ref)
{
    ref->offset = 0;
    ref->target = 0;
    if (v->kind == K_EXTERNAL) {
        if (!a->imports[v->area].procedure) {
            pa_err(a, start, end, "%v was imported as data, not as a procedure", v);
            pa_help(a, "import it with .importp");
            pa_throw(a);
        }
        ref->mode = M_PROCEDURE;
        ref->target = v->area;
        return 1;
    }
    if (v->kind != K_ADDRESS || v->area != A_PROGRAM)
        return 0;
    ref->mode = M_LOCAL;
    ref->offset = v->num.lo;
    return 1;
}

static void descriptors(pa_state *a)
{
    const pa_tok *t;
    pa_value v;
    pa_ref ref;
    int i;
    count(a, 1, MANY);
    for (i = 0; i < a->ngroups; i++) {
        single(a, i, "the procedure", &v);
        if (!v.known) {
            pa_emit(a, NULL, 4);
            continue;
        }
        t = first_token(a, i);
        if (!pa_procedure_ref(a, &v, t->start, t->end, &ref)) {
            pa_err(a, t->start, t->end, ".descriptor needs the name of a procedure, but this is %v", &v);
            pa_help(a, "it must be a label in .program, or imported with .importp");
            pa_throw(a);
        }
        check_relocatable(a, t->start, t->end);
        relocated(a, &ref);
    }
    pa_emitted(a);
}

static void handler(pa_state *a)
{
    pa_value v;
    count(a, 1, 1);
    single(a, 0, "the handler", &v);
    if (v.known && (v.kind != K_ADDRESS || v.area != A_PROGRAM)) {
        pa_err(a, pa_ops_start(a), pa_ops_end(a), "the handler must be a label in .program, but this is %v", &v);
        pa_throw(a);
    }
    if (a->has_handler) {
        pa_err(a, op_start(a), op_end(a), "the handler is already set by an earlier .handler");
        pa_throw(a);
    }
    a->has_handler = 1;
    a->handler = v.num.lo;
}

/* ------------------------------------------------------------------------------------------ */

static void not_supported(pa_state *a, const char *what)
{
    pa_err(a, op_start(a), op_end(a), "%t is not supported yet", a->op);
    pa_note(a, "panasm does not yet implement %s", what);
    pa_throw(a);
}

void pa_directive(pa_state *a)
{
    const char *name = a->op_name;
    int i, what, size;
    for (i = 0; directives[i].name; i++)
        if (directives[i].name[1] - 32 == name[1]
            && pa_samei(directives[i].name, (int) strlen(directives[i].name), name, op_end(a) - op_start(a)))
            break;
    if (!directives[i].name) {
        pa_err(a, op_start(a), op_end(a), "unknown directive '%t'", a->op);
        pa_sbegin(a, a->text + op_start(a), op_end(a) - op_start(a), 1);
        pa_offer_directives(a);
        pa_send(a);
        pa_throw(a);
    }
    what = directives[i].what;
    size = directives[i].size;
    if (what > D_BLOCK && what != D_EXPORT && what != D_EXPORTP && what != D_WEAK && what != D_IGNORED)
        a->varies = 1;
    if (what >= D_STATIC && what <= D_HANDLER && !a->opt.object) {
        pa_err(a, op_start(a), op_end(a), "%t is only for object modules", a->op);
        pa_note(a, "panasm is producing a flat binary, which has one area and is not linked");
        pa_help(a, "--format aof produces an Acorn object module");
        pa_throw(a);
    }
    switch (what) {
    case D_DATA: data(a, size, 0); break;
    case D_SIGNED: data(a, size, 1); break;
    case D_FLOAT: floats(a, size); break;
    case D_BLOCK: block(a, size); break;
    case D_ALIGN: align(a); break;
    case D_ORG: org(a); break;
    case D_ENTRY: entry(a); break;
    case D_DSECT: dsect(a); break;
    case D_ENDSEG:
        no_operands(a);
        if (a->in_dsect)
            a->in_dsect = 0;
        else if (a->area_depth)
            pa_select(a, a->area_stack[--a->area_depth]);
        else {
            pa_err(a, op_start(a), op_end(a), ".endseg without a .dsect");
            pa_throw(a);
        }
        break;
    case D_PROGRAM:                             /* in a flat binary, all code is program-relative already */
        no_operands(a);
        if (a->opt.object)
            enter(a, A_PROGRAM);
        break;
    case D_STATIC:
        no_operands(a);
        enter(a, A_STATIC);
        break;
    case D_AREA: named_area(a); break;
    case D_MODULE: module(a); break;
    case D_IMPORT: imports(a, 0); break;
    case D_IMPORTP: imports(a, 1); break;
    case D_EXPORT: exports(a, 0); break;
    case D_EXPORTP: exports(a, 1); break;
    case D_WEAK: weak(a); break;
    case D_COMM: common(a); break;
    case D_DESCRIPTOR: descriptors(a); break;
    case D_HANDLER: handler(a); break;
    case D_LOC: not_supported(a, "frame and stack location scopes"); break;
    case D_PROC: not_supported(a, "procedure directives"); break;
    case D_FIELD: not_supported(a, "bit fields"); break;
    }
}
