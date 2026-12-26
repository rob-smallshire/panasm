/* paasm.c: passes, symbols and statements.
 *
 * Layout is iterative, as the specification's 4.7 requires. Every displacement starts at the shortest size,
 * 1 byte. Each pass assembles the whole program with the symbol values of the previous pass, and grows any
 * displacement that no longer fits. Displacements never shrink, so the passes converge. A final pass, with
 * the converged values, reports diagnostics and produces the output.
 *
 * The source stays in memory, and every pass parses it again: a parsed program would be many times larger.
 */
#include "paint.h"

#define MAX_PASSES 50
#define MAX_INCLUDE_DEPTH 32

typedef char ints_have_32_bits[sizeof(pa_u32) == 4 ? 1 : -1];
typedef char shorts_have_16_bits[sizeof(unsigned short) == 2 ? 1 : -1];

/* --- symbols ------------------------------------------------------------------------------ */

pa_u32 pa_hash(const char *name, int length)
{
    pa_u32 h = 0;
    while (length-- > 0)
        h = (h << 5) + h + (unsigned char) *name++;
    return h ^ h >> 11;
}

pa_sym *pa_find(pa_state *a, const char *name, int length)
{
    pa_sym *s;
    for (s = a->syms[pa_hash(name, length) % SYM_BUCKETS]; s; s = s->next)
        if (pa_same(s->name, s->length, name, length))
            return s;
    return NULL;
}

pa_sym *pa_intern(pa_state *a, const char *name, int length)
{
    pa_sym *s = pa_find(a, name, length), **bucket;
    if (s)
        return s;
    if (length > 0xFFFF)
        pa_no_memory(a);
    s = pa_alloc(a, sizeof *s);
    memset(s, 0, sizeof *s);
    bucket = &a->syms[pa_hash(name, length) % SYM_BUCKETS];
    s->next = *bucket;
    s->name = name;
    s->length = (unsigned short) length;
    *bucket = s;
    *a->last_sym = s;
    a->last_sym = &s->after;
    return s;
}

int pa_is_defined(pa_state *a, const char *name, int length)
{
    pa_sym *s = pa_find(a, name, length);
    a->varies = 1;                      /* the answer may be different in the next pass */
    return s && (s->kind || s->old_kind);
}

void pa_pack(pa_state *a, pa_sval *s, const pa_value *v)
{
    s->kind = v->kind;
    s->extra = v->kind == K_REG || v->kind == K_BASED ? v->reg : v->area;
    s->flags = (pa_u8) ((v->known ? SV_KNOWN : 0) | (v->num.hi ? SV_NEGATIVE : 0) | v->size << 4);
    s->u.lo = v->num.lo;
    if (v->kind == K_FLOAT || v->memrel || (v->num.hi != 0 && v->num.hi != -1)) {
        s->kind = SV_WHOLE;
        s->u.whole = pa_alloc(a, sizeof *s->u.whole);
        *s->u.whole = *v;
    }
}

void pa_unpack(const pa_sval *s, pa_value *v)
{
    if (s->kind == SV_WHOLE) {
        *v = *s->u.whole;
        return;
    }
    pa_setnum(v, 0);
    v->kind = s->kind;
    v->known = (pa_u8) (s->flags & SV_KNOWN);
    v->size = (pa_u8) (s->flags >> 4);
    v->num.lo = s->u.lo;
    v->num.hi = s->flags & SV_NEGATIVE ? -1 : 0;
    if (s->kind == K_REG || s->kind == K_BASED)
        v->reg = (pa_u8) s->extra;
    else
        v->area = s->extra;
}

static int same_value(const pa_sval *s, const pa_sval *t)
{
    const pa_value *v, *w;
    if (s->kind != t->kind)
        return 0;
    if (s->kind != SV_WHOLE)
        return s->flags == t->flags && s->extra == t->extra && s->u.lo == t->u.lo;
    v = s->u.whole;
    w = t->u.whole;
    return v->kind == w->kind && v->known == w->known && v->size == w->size && v->reg == w->reg
           && v->exact == w->exact && v->memrel == w->memrel && v->area == w->area
           && pa_ncmp(&v->num, &w->num) == 0 && pa_ncmp(&v->inner, &w->inner) == 0;
}

/* End a pass: its values become the previous ones. Returns whether they were the same already. */
static int swap_symbols(pa_state *a)
{
    pa_sym *s;
    int same = 1;
    for (s = a->first_sym; s; s = s->after) {
        if (!s->kind != !s->old_kind || (s->kind && !same_value(&s->value, &s->old)))
            same = 0;
        s->old = s->value;
        s->old_kind = s->kind;
        s->kind = S_NONE;
    }
    return same;
}

void pa_set_symbol(pa_state *a, int start, int end, const pa_value *v, int kind)
{
    const char *name = a->text + start;
    pa_sym *s = pa_intern(a, name, end - start);
    pa_span first;
    if (!s->kind) {
        s->name = name;                 /* which is how its definition is found */
        s->kind = (pa_u8) kind;
        pa_pack(a, &s->value, v);
        return;
    }
    if (a->quiet)
        return;
    first.file = -1;
    if (s->kind != S_DEFINE)
        pa_place(a, s->name, s->length, &first);
    if (kind != s->kind && (kind == S_IMPORT || s->kind == S_IMPORT) && first.file >= 0) {
        pa_err(a, start, end, "'%S' is both imported and defined in this file", name, end - start);
        pa_related(a, first, s->kind == S_IMPORT ? "imported here" : "defined here");
        pa_help(a, "remove the import; use .export or .exportp if other modules need the symbol");
    } else {
        pa_err(a, start, end, "'%S' is already defined", name, end - start);
        pa_label(a, "defined again here");
        if (first.file >= 0)
            pa_related(a, first, "first defined here");
        else
            pa_note(a, "it is defined on the command line with -D");
    }
    pa_report(a);
}

static void offer_symbols(pa_state *a)
{
    pa_sym *s;
    int later;
    for (later = 0; later < 2; later++)
        for (s = a->first_sym; s; s = s->after)
            if (later ? !s->kind && s->old_kind : s->kind)
                pa_soffer(a, s->name, s->length);
}

static void undefined(pa_state *a, const char *name, int length, int start, int end)
{
    pa_sym *s, *other = NULL;
    int later;
    pa_err(a, start, end, "undefined symbol '%S'", name, length);
    if (length == 2 && UPPER(name[0]) == 'L' && name[1] >= '0' && name[1] <= '7') {
        if (a->cpu->odd_long)
            pa_help(a, "L%c is a register only in a 64-bit operand; write F%c for 32 bits", name[1], name[1]);
        else
            pa_help(a, "write F%c; L0 to L7 are the registers of an NS32381, which --cpu 32016+32381 selects", name[1]);
        pa_throw(a);
    }
    for (later = 0; later < 2; later++)
        for (s = a->first_sym; s; s = s->after)
            if ((later ? !s->kind && s->old_kind : s->kind) && pa_samei(s->name, s->length, name, length))
                other = s;
    if (other) {
        pa_help(a, "symbols are case-sensitive: did you mean '%S'?", other->name, other->length);
        pa_throw(a);
    }
    pa_sbegin(a, name, length, 0);
    offer_symbols(a);
    if (!pa_send(a)) {
        pa_sbegin(a, name, length, 1);
        offer_symbols(a);
        pa_send(a);
    }
    pa_throw(a);
}

void pa_lookup(pa_state *a, const char *name, int length, int start, int end, pa_value *v)
{
    pa_sym *s = pa_find(a, name, length);
    pa_span first;
    a->varies = 1;
    if (s && (s->kind || s->old_kind)) {
        pa_unpack(s->kind ? &s->value : &s->old, v);
        if (a->final && !v->known) {
            pa_err(a, start, end, "'%S' cannot be resolved", name, length);
            pa_note(a, "its definition depends on itself, or on a symbol that is never defined");
            pa_place(a, s->name, s->length, &first);
            if (first.file >= 0)
                pa_related(a, first, "defined here");
            pa_throw(a);
        }
        return;
    }
    if (a->final && s && s->broken)
        pa_abandon(a);                  /* quietly: the line that would define it has an error */
    if (a->final)
        undefined(a, name, length, start, end);
    pa_setaddr(v, a->here, 0);
    v->known = 0;
}

/* --- layout ------------------------------------------------------------------------------- */

/* The size of the next displacement of the current statement. */
int pa_disp_size(pa_state *a, const pa_num *value, int forced, int known)
{
    unsigned short *sizes = &a->memo->sizes[a->memo_index];
    int shift = 2 * a->slot++, needed, size = *sizes >> shift & 3;
    if (forced)
        return forced;
    needed = !known || pa_nbetween(value, -64, 63) ? 0 : pa_nbetween(value, -8192, 8191) ? 1 : 2;
    if (needed > size) {
        *sizes = (unsigned short) ((*sizes & ~(3 << shift)) | needed << shift);
        a->grew = 1;
        size = needed;
    }
    return 1 << size;
}

void pa_emit(pa_state *a, const pa_u8 *data, pa_u32 length)
{
    pa_area *area = &a->areas[a->area];
    pa_u32 needed = area->length + length, room, i;
    if (a->in_dsect || !length)
        return;
    if (needed < length)
        pa_no_memory(a);
    if (area->flags & AF_NOINIT) {
        for (i = 0; data && i < length; i++)
            a->nonzero |= data[i];
    } else if (a->final) {
        if (needed > area->room) {
            /* It holds as much as it did in the pass before, unless there is an error. */
            room = needed <= area->before ? area->before : needed + needed / 4;
            area->data = pa_resize(a, area->data, (size_t) area->room, (size_t) room);
            area->room = room;
        }
        if (data)
            memcpy(area->data + area->length, data, (size_t) length);
        else
            memset(area->data + area->length, 0, (size_t) length);
    }
    area->length = needed;
    a->location += length;
}

void pa_check_initialised(pa_state *a, int start, int end)
{
    if (a->areas[a->area].flags & AF_NOINIT) {
        pa_err(a, start, end, "the NOINIT area %s can only reserve space", a->areas[a->area].name);
        pa_help(a, "use .blkb, .blkw, .blkd and so on, or put the data in .static");
        pa_throw(a);
    }
}

void pa_emitted(pa_state *a)
{
    int start = a->toks[a->op].start, end = a->toks[a->op].end;
    if (a->in_dsect) {
        pa_err(a, start, end, "a .dsect can only reserve space, not contain data or instructions");
        pa_help(a, "use .blkb, .blkw, .blkd and so on in a .dsect, and close it with .endseg");
        pa_throw(a);
    }
    if (a->nonzero)
        pa_check_initialised(a, start, end);
}

/* --- statements --------------------------------------------------------------------------- */

static void not_a_number(pa_state *a, int start, int end, const char *message)
{
    pa_err(a, start, end, message);
    pa_throw(a);
}

static void equ(pa_state *a)
{
    pa_opnd *o;
    pa_value v, inner;
    const pa_tok *op = &a->toks[a->op], *label = &a->toks[a->label_first];
    if (a->label_count != 1) {
        if (a->label_count)
            op = &a->toks[a->label_first + 2];
        pa_err(a, op->start, op->end, ".equ needs exactly one name, written before it: name: .equ value");
        pa_throw(a);
    }
    if (a->ngroups != 1) {
        pa_err(a, pa_ops_start(a), pa_ops_end(a), "%t takes 1 operand, not %d", a->op, a->ngroups);
        pa_throw(a);
    }
    o = pa_parse_operand(a, 0);
    pa_setnum(&v, 0);
    if (o->type == O_EXPR)
        pa_eval(a, o->a, &v);
    else if (o->type == O_REG) {
        v.kind = K_REG;
        v.reg = o->reg;
    } else if (o->type == O_REL && o->reg != W_PC) {
        if (o->a)
            pa_eval(a, o->a, &v);
        if (v.known && v.kind != K_NUMBER)
            not_a_number(a, o->a->start, o->a->end, "the displacement must be a number");
        v.kind = K_BASED;
        v.area = 0;
        v.reg = o->reg;
    } else if (o->type == O_MEMREL) {
        pa_eval(a, o->a, &inner);
        if (o->b)
            pa_eval(a, o->b, &v);
        if ((inner.known && inner.kind != K_NUMBER) || (v.known && v.kind != K_NUMBER))
            not_a_number(a, o->start, o->end, "the displacements must be numbers");
        v.kind = K_BASED;
        v.area = 0;
        v.reg = o->reg;
        v.memrel = 1;
        v.inner = inner.num;
        v.known &= inner.known;
    } else if (o->type == O_EXT && a->opt.object) {
        pa_err(a, o->start, o->end, "EXT(n) cannot be used in an object module, whose link table panasm numbers "
                                    "itself");
        pa_help(a, "declare the symbol with .import or .importp, and use its name");
        pa_throw(a);
    } else
        not_a_number(a, o->start, o->end, ".equ can bind a number, an address, a register, or a register-relative "
                                          "or memory-relative mode");
    pa_set_symbol(a, label->start, label->end, &v, S_EQU);
}

static void labels(pa_state *a)
{
    const pa_tok *t;
    pa_value v;
    int i;
    for (i = 0; i < a->label_count; i++) {
        t = &a->toks[a->label_first + 2 * i];
        if (a->in_dsect) {
            pa_setnum(&v, 0);
            v.num = a->dsect;
        } else
            pa_setaddr(&v, a->here, a->area);
        pa_set_symbol(a, t->start, t->end, &v, S_LABEL);
        if (t[1].word == P_COLONS && a->opt.object && !a->quiet) {
            pa_err(a, t->start, t->end, "'%S::' does not say whether it exports a procedure or data",
                   a->text + t->start, t->end - t->start);
            pa_help(a, "write '%S:', and .exportp %S for a procedure or .export %S for data", a->text + t->start,
                    t->end - t->start, a->text + t->start, t->end - t->start, a->text + t->start, t->end - t->start);
            pa_report(a);
        }
    }
}

static void statement(pa_state *a)
{
    const pa_tok *op = &a->toks[a->op < 0 ? 0 : a->op];
    if (a->op_name[0] == '.' && a->op_name[1] == 'E' && strcmp(a->op_name, ".EQU") == 0) {
        equ(a);
        return;
    }
    labels(a);
    if (a->op < 0)
        return;
    if (a->op_name[0] == '.') {
        pa_directive(a);
        return;
    }
    if (a->in_dsect) {
        pa_err(a, op->start, op->end, "instructions cannot appear in a .dsect");
        pa_help(a, "close the .dsect with .endseg first");
        pa_throw(a);
    }
    if (a->opt.object && a->area != A_PROGRAM) {
        pa_err(a, op->start, op->end, "instructions can only appear in .program, not in ");
        if (a->areas[a->area].flags & AF_COMMON)
            pa_helpmore(a, ".comm ");
        pa_helpmore(a, "%s", a->areas[a->area].name);
        pa_help(a, "write .program first");
        pa_throw(a);
    }
    pa_encode(a);
    pa_emit(a, a->code, (pa_u32) a->code_length);
}

static void run_statement(pa_state *a)
{
    jmp_buf here;
    pa_listing l;
    int area = a->area;
    pa_u32 before = a->areas[area].length;
    pa_u32 emitted;
    a->here = a->location;
    a->slot = 0;
    a->nonzero = 0;
    a->varies = a->label_count || a->in_dsect;
    a->fail = &here;
    if (setjmp(here) == 0) {
        statement(a);
        emitted = a->areas[area].length - before;
        if (!a->varies && emitted < 255)
            a->memo->fixed[a->memo_index] = (pa_u8) (emitted + 1);
    } else if (a->area == area) {
        a->areas[area].length = before;         /* what it emitted before the error */
        a->location = a->here;
    }
    a->fail = NULL;
    if (a->final && a->host.listing) {
        l.span = pa_here(a, 0, a->text_length);
        l.area = a->areas[area].name;
        l.address = a->here;
        l.has_address = !a->in_dsect;
        l.length = a->areas[area].length - before;
        l.data = a->areas[area].data && !(a->areas[area].flags & AF_NOINIT) ? a->areas[area].data + before : NULL;
        l.op = a->op >= 0 ? a->op_name : "";
        l.symbol = a->label_count ? a->text + a->toks[a->label_first].start : NULL;
        l.symbol_length = a->label_count ? a->toks[a->label_first].end - a->toks[a->label_first].start : 0;
        a->host.listing(a->host.context, &l);
    }
}

/* --- reading source ----------------------------------------------------------------------- */

static int parse(pa_state *a)                   /* 1, 0 for nothing on the line, or -1 for an error */
{
    jmp_buf here;
    volatile int result = -1;
    a->fail = &here;
    if (setjmp(here) == 0)
        result = pa_parse_line(a);
    a->fail = NULL;
    return result;
}

/* Remember a label at the start of a bad line, so that uses of it are not reported again as undefined. */
static void broken_label(pa_state *a)
{
    const char *p = a->text, *end = p + a->text_length, *name;
    int length;
    while (p < end && *p && strchr(" \t\f\v", *p))
        p++;
    name = p;
    while (p < end && ((UPPER(*p) >= 'A' && UPPER(*p) <= 'Z') || *p == '_'
                       || *p == '.' || *p == '%' || (p > name && *p >= '0' && *p <= '9')))
        p++;
    length = (int) (p - name);
    while (p < end && *p && strchr(" \t\f\v", *p))
        p++;
    if (length && p < end && *p == ':')
        pa_intern(a, name, length)->broken = 1;
}

static int add_file(pa_state *a, const char *name, const char *text, size_t length, pa_span from)
{
    pa_file *f;
    pa_grow(a, (void **) &a->files, &a->files_room, a->nfiles + 1, sizeof *a->files);
    f = &a->files[a->nfiles];
    f->name = name;
    f->text = text;
    f->length = length;
    f->from = from;
    return a->nfiles++;
}

static int load_include(pa_state *a)            /* the file, or -1 */
{
    const pa_tok *t = &a->toks[a->ngroups ? a->groups[0] : 0], *op = &a->toks[a->op], *label = &a->toks[a->label_first];
    const char *text = NULL, *name = "";
    char *wanted;
    size_t length = 0;
    if (a->label_count) {
        pa_err(a, label->start, label->end, "a label cannot be attached to .include");
        pa_report(a);
    }
    if (a->ngroups != 1 || a->groups[1] != a->groups[0] + 1 || t->kind != T_STRING) {
        pa_err(a, a->ngroups ? pa_ops_start(a) : op->start, a->ngroups ? pa_ops_end(a) : op->end,
               ".include takes one file name in quotes");
        pa_help(a, "write .include \"pandora.inc\"");
        pa_report(a);
        return -1;
    }
    if (a->depth >= MAX_INCLUDE_DEPTH) {
        pa_err(a, t->start, t->end, "includes are nested more than %d deep", MAX_INCLUDE_DEPTH);
        pa_note(a, "a file may be including itself");
        pa_report(a);
        return -1;
    }
    wanted = pa_temp(a, (size_t) (t->end - t->start));
    wanted[pa_decode(a, t, wanted)] = 0;
    if (a->host.include && a->host.include(a->host.context, a->files[a->file].name, wanted, &text, &length, &name))
        return add_file(a, name, text, length, pa_here(a, t->start, t->end));
    pa_err(a, t->start, t->end, "cannot find the include file '%s'", wanted);
    pa_note(a, "searched: %s", name);
    pa_help(a, "add a directory to search with -I");
    pa_report(a);
    return -1;
}

static void clear_line(pa_state *a)             /* keeps one chunk of the arena */
{
    pa_chunk *c;
    while (a->line->next) {
        c = a->line;
        a->line = c->next;
        pa_resize(a, c, c->size + sizeof(pa_chunk), 0);
    }
    a->line->used = 0;
}

static void next_memo(pa_state *a)
{
    if (++a->memo_index < MEMO_CHUNK)
        return;
    if (!*a->next_memo) {
        *a->next_memo = pa_alloc(a, sizeof *a->memo);
        memset(*a->next_memo, 0, sizeof *a->memo);
    }
    a->memo = *a->next_memo;
    a->next_memo = &a->memo->next;
    a->memo_index = 0;
}

/* Go through a file, and what it includes. The first pass loads what is included, and reports what cannot be
 * parsed. Between the first pass and the last, a line whose size can't change is only counted. */
static void walk(pa_state *a, int file)
{
    const char *p = a->files[file].text, *end = p + a->files[file].length, *q;
    int line = 0, found, included, loading = a->passes == 1;
    pa_u32 fixed;
    while (p < end) {
        for (q = p; q < end && *q != '\n' && *q != '\r'; q++)
            ;
        next_memo(a);
        line++;
        a->text = p;
        a->text_length = (int) (q - p);
        p = q + 1;
        if (q + 1 < end && *q == '\r' && q[1] == '\n')
            p++;
        fixed = a->memo->fixed[a->memo_index];
        if (fixed && !a->final) {
            a->areas[a->area].length += fixed - 1;
            a->location += fixed - 1;
            continue;
        }
        if (a->line && (a->line->used || a->line->next))
            clear_line(a);
        a->file = file;
        a->lineno = line;
        a->quiet = !loading;
        found = parse(a);
        a->quiet = !loading && !a->final;
        if (found <= 0) {
            a->memo->fixed[a->memo_index] = 1;
            if (found < 0 && loading)
                broken_label(a);
        } else if (a->op >= 0 && a->op_name[1] == 'I' && strcmp(a->op_name, ".INCLUDE") == 0) {
            if (loading) {
                included = load_include(a);
                pa_grow(a, (void **) &a->includes, &a->includes_room, a->nincludes + 1, sizeof(int));
                a->includes[a->nincludes++] = included;
            } else
                included = a->includes[a->next_include++];
            if (included >= 0) {
                a->depth++;
                walk(a, included);
                a->depth--;
            }
        } else {
            a->quiet = !a->final;
            run_statement(a);
        }
    }
}

/* --- passes ------------------------------------------------------------------------------- */

static void run_pass(pa_state *a, int final)
{
    pa_def *d;
    pa_sym *s;
    pa_value v;
    a->final = final;
    a->quiet = !final;
    a->grew = 0;
    a->passes++;
    a->memo_index = MEMO_CHUNK - 1;
    a->next_include = 0;
    a->next_memo = &a->memos;
    a->origin = a->opt.has_load ? a->opt.load : 0;
    a->origin_given = a->opt.has_load;
    a->has_entry = 0;
    a->in_dsect = 0;
    a->prev_insn = NULL;
    a->prev_cmpb = a->gx_pending = 0;
    pa_start_areas(a);
    for (d = a->defines; d; d = d->next) {
        s = pa_intern(a, d->name, (int) strlen(d->name));
        s->kind = S_DEFINE;
        pa_setnum(&v, 0);
        v.num = d->value;
        pa_pack(a, &s->value, &v);
    }
    walk(a, 0);
}

static void assemble(pa_state *a)
{
    int i;
    for (i = 0; ; i++) {
        if (i == MAX_PASSES) {
            a->quiet = 0;
            pa_err(a, -1, -1, "layout did not settle after %d passes", MAX_PASSES);
            pa_note(a, "a .org, .align or .blk directive may depend on a later symbol");
            pa_report(a);
            return;
        }
        run_pass(a, 0);
        if (swap_symbols(a) && !a->grew)
            break;
    }
    run_pass(a, 1);
    if (a->in_dsect) {
        pa_err(a, -1, -1, "a .dsect is not closed by .endseg");
        pa_report(a);
    }
    if (!a->opt.object)
        return;
    pa_resolve_exports(a);
    pa_check_weaks(a);
    if (!a->has_module) {
        a->module = a->opt.module;
        a->module_length = (int) strlen(a->module);
        pa_err(a, -1, -1, "'%s' cannot be the module's name: ", a->module);
        if (!a->errors && a->module_length && pa_name_problem(a, a->module, a->module_length)) {
            pa_help(a, "name it with .module");
            pa_report(a);
        }
    }
}

/* --- the interface ------------------------------------------------------------------------ */

void pa_default_options(pa_options *o)
{
    memset(o, 0, sizeof *o);
    o->errata = 1;
    o->max_errors = 50;
    o->module = o->timestamp = "";
    o->info = "panasm " PA_VERSION;
}

pa_state *pa_new(const pa_host *host, const pa_options *options)
{
    const char *cpu = options->cpu ? options->cpu : "32016";
    pa_state *a;
    int i;
    pa_start_tables();
    pa_start_words();
    for (i = 0; pa_cpus[i].name && strcmp(pa_cpus[i].name, cpu); i++)
        ;
    if (!pa_cpus[i].name)
        return NULL;
    a = host->memory(host->context, NULL, sizeof *a);
    if (!a)
        return NULL;
    memset(a, 0, sizeof *a);
    a->host = *host;
    a->opt = *options;
    a->cpu = &pa_cpus[i];
    a->used = a->peak = sizeof *a;
    a->last_sym = &a->first_sym;
    a->last_define = &a->defines;
    a->last_weak = &a->weaks;
    for (i = 0; i < LINK_BUCKETS; i++)
        a->import_buckets[i] = -1;
    return a;
}

static void drop(pa_state *a, void *block)
{
    if (block)
        a->host.memory(a->host.context, block, 0);
}

static void drop_chunks(pa_state *a, pa_chunk *c)
{
    pa_chunk *next;
    for (; c; c = next) {
        next = c->next;
        drop(a, c);
    }
}

void pa_free(pa_state *a)
{
    int i;
    if (!a)
        return;
    for (i = 0; i < a->areas_room; i++)
        drop(a, a->areas[i].data);
    drop(a, a->areas);
    drop(a, a->dtext);
    drop(a, a->seen);
    drop(a, a->files);
    drop(a, a->includes);
    drop(a, a->toks);
    drop(a, a->groups);
    drop(a, a->area_stack);
    drop(a, a->imports);
    drop(a, a->links);
    drop(a, a->exports);
    drop_chunks(a, a->forever);
    drop_chunks(a, a->line);
    a->host.memory(a->host.context, a, 0);
}

int pa_define(pa_state *a, const char *name, pa_u32 value, int negative)
{
    pa_def *d;
    if (setjmp(a->stop))
        return 0;
    d = pa_alloc(a, sizeof *d);
    d->next = NULL;
    d->name = name;
    d->value.hi = negative ? -1 : 0;
    d->value.lo = value;
    *a->last_define = d;
    a->last_define = &d->next;
    return 1;
}

int pa_assemble(pa_state *a, const char *name, const char *text, size_t length)
{
    pa_span nowhere;
    memset(&nowhere, 0, sizeof nowhere);
    nowhere.file = -1;
    if (setjmp(a->stop) == 0) {
        add_file(a, name, text, length, nowhere);
        assemble(a);
    }
    return !a->errors && !a->stopping;
}

int pa_output(pa_state *a, int (*write)(void *context, const unsigned char *data, size_t length), void *context)
{
    if (setjmp(a->stop))
        return 0;
    if (a->opt.object)
        return pa_write_object(a, write, context);
    return !a->areas[0].length || write(context, a->areas[0].data, (size_t) a->areas[0].length);
}

pa_u32 pa_origin(const pa_state *a) { return a->origin; }
int pa_origin_given(const pa_state *a) { return a->origin_given; }
pa_u32 pa_length(const pa_state *a) { return a->areas[0].length; }
int pa_error_count(const pa_state *a) { return a->errors; }
int pa_warning_count(const pa_state *a) { return a->warnings; }
int pa_pass_count(const pa_state *a) { return a->passes; }
size_t pa_peak_memory(const pa_state *a) { return a->peak; }

int pa_entry(const pa_state *a, pa_u32 *address)
{
    *address = a->entry;
    return a->has_entry;
}

const char *pa_file_name(const pa_state *a, int file)
{
    return file >= 0 ? a->files[file].name : "";
}

pa_span pa_included_from(const pa_state *a, int file)
{
    return a->files[file].from;
}

const char *pa_line_text(const pa_state *a, pa_span span, int *length)
{
    const char *p, *end;
    int line = 1;
    *length = 0;
    if (span.file < 0)
        return "";
    p = a->files[span.file].text;
    end = p + a->files[span.file].length;
    for (; p < end && line < span.line; p++)
        if (*p == '\n' || (*p == '\r' && !(p + 1 < end && p[1] == '\n')))
            line++;
    while (p + *length < end && p[*length] != '\n' && p[*length] != '\r')
        ++*length;
    return p;
}
