/* paaof.c: write an Acorn Object Format module (AOF84), in its packed layout.
 *
 * A module is a stream of commands, each a byte and its parameters, in the order of AOF84 appendix C.
 * ns32k-research's docs/analysis/acorn-object-format.md describes the format.
 */
#include "paint.h"

#define ZERO_RUN 16             /* the shortest run of zeros worth a repeat store of its own */

typedef struct {
    pa_state *a;
    int (*write)(void *context, const unsigned char *data, size_t length);      /* or NULL, to count */
    void *context;
    pa_u32 length;
    int failed;
} sink;

static void put(sink *s, const pa_u8 *data, pa_u32 length)
{
    s->length += length;
    if (s->write && length && !s->failed && !s->write(s->context, data, (size_t) length))
        s->failed = 1;
}

static void byte(sink *s, int value)
{
    pa_u8 b = (pa_u8) value;
    put(s, &b, 1);
}

static void little(sink *s, pa_u32 value)
{
    int i;
    for (i = 0; i < 4; i++, value >>= 8)
        byte(s, (int) (value & 0xFF));
}

/* An AOF disp is like the CPU's displacement, but its 4-byte form has 29 bits, and it has a 5-byte form. */
static void disp(sink *s, pa_u32 value, int bits)
{
    if (bits == 7)
        byte(s, (int) (value & 0x7F));
    else if (bits == 14) {
        byte(s, (int) (0x80 | (value >> 8 & 0x3F)));
        byte(s, (int) (value & 0xFF));
    } else if (bits == 29) {
        byte(s, (int) (0xC0 | (value >> 24 & 0x1F)));
        byte(s, (int) (value >> 16 & 0xFF));
        byte(s, (int) (value >> 8 & 0xFF));
        byte(s, (int) (value & 0xFF));
    } else {
        byte(s, 0xE0);
        little(s, value);
    }
}

static void udisp(sink *s, pa_u32 value)
{
    disp(s, value, value < 0x80 ? 7 : value < 0x4000 ? 14 : value < 0x20000000U ? 29 : 32);
}

static void sdisp(sink *s, pa_u32 value)
{
    disp(s, value, value + 0x40 < 0x80 ? 7 : value + 0x2000 < 0x4000 ? 14
                   : value + 0x10000000U < 0x20000000U ? 29 : 32);
}

static void string(sink *s, const char *text, int length)
{
    byte(s, length);
    put(s, (const pa_u8 *) text, (pa_u32) length);
}

/* The mode and fields that the commands to fill a link and to relocate a double word share. */
static void reference(sink *s, const pa_ref *ref)
{
    const pa_import *p;
    byte(s, ref->mode);
    if (ref->mode != M_PROCEDURE)
        sdisp(s, ref->offset);
    if (ref->mode == M_AREA)
        udisp(s, s->a->tags[ref->target]);
    if (ref->mode == M_SYMBOL || ref->mode == M_PROCEDURE) {
        p = &s->a->imports[ref->target];
        string(s, p->module, p->module_length);
        string(s, p->name, p->name_length);
    }
}

static void block(sink *s, const pa_u8 *data, pa_u32 length)
{
    if (length) {
        byte(s, 7);
        udisp(s, length);
        put(s, data, length);
    }
}

static void store(sink *s, const pa_u8 *data, pa_u32 length)
{
    pa_u32 start = 0, pos = 0, zero;
    while (pos < length) {
        if (data[pos]) {
            pos++;
            continue;
        }
        for (zero = pos; pos < length && !data[pos]; pos++)
            ;
        if (pos - zero >= ZERO_RUN) {
            block(s, data + start, zero - start);
            byte(s, 8);
            udisp(s, pos - zero);
            byte(s, 1);
            byte(s, 0);
            start = pos;
        }
    }
    block(s, data + start, length - start);
}

static void contents(sink *s, const pa_area *area)
{
    const pa_reloc *r;
    pa_u32 start = 0;
    for (r = area->relocs; r; r = r->next) {
        store(s, area->data + start, r->offset - start);
        byte(s, 0x0B);
        reference(s, &r->ref);
        start = r->offset + 4;                  /* the command fills the double word itself */
    }
    store(s, area->data + start, area->length - start);
}

static int log2_of(pa_u32 n)
{
    int bits = 0;
    while (n >>= 1)
        bits++;
    return bits;
}

/* The commands after the header. order[] has the areas to write, each named by its index. */
static void body(sink *s, const unsigned short *order, int count)
{
    pa_state *a = s->a;
    const pa_area *area;
    const pa_export *e;
    int i, pass;
    pa_u32 flags;
    if (a->has_entry) {
        byte(s, 0x10);
        udisp(s, a->entry);
    }
    if (a->has_handler) {
        byte(s, 0x11);
        udisp(s, a->handler);
    }
    if (a->tags[A_PROGRAM]) {                   /* the code's SB is the static area */
        byte(s, 15);
        byte(s, M_AREA);
        udisp(s, a->tags[A_STATIC]);
        sdisp(s, 0);
    }
    for (pass = 0; pass < 2; pass++)            /* procedures first */
        for (i = 0; i < a->nexports; i++) {
            e = &a->exports[i];
            if ((e->type == 2) == pass)
                continue;
            byte(s, 5);
            byte(s, e->type);
            sdisp(s, e->value);
            if (e->type == 1)
                udisp(s, a->tags[e->area]);
            string(s, a->imports[e->external].name, a->imports[e->external].name_length);
        }
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < a->nlinks; i++)
            if ((a->links[i].ref.mode == M_PROCEDURE) != pass) {
                byte(s, 9);
                sdisp(s, (pa_u32) i);
                reference(s, &a->links[i].ref);
            }
    for (i = 0; i < count; i++) {
        area = &a->areas[order[i]];
        flags = area->flags | (area->names_symbols ? 0 : AF_NONAMES) | (area->relocs ? 0 : AF_PIC);
        byte(s, 4);
        little(s, flags);
        udisp(s, (pa_u32) log2_of(area->align));
        udisp(s, area->length);
        string(s, area->name, flags & AF_COMMON ? (int) strlen(area->name) : 0);
    }
    for (i = 0; i < count; i++) {
        area = &a->areas[order[i]];
        if (area->length && !(area->flags & AF_NOINIT)) {
            byte(s, 6);
            udisp(s, a->tags[order[i]]);
            udisp(s, 0);
            contents(s, area);
        }
    }
    byte(s, 2);
}

int pa_write_object(pa_state *a, int (*write)(void *context, const unsigned char *data, size_t length), void *context)
{
    static const pa_u8 start[] = {1, 'P', 'b', 'E', '2', 3, 0xE0};      /* 3: packed, and case-sensitive */
    unsigned short *order = pa_alloc(a, (size_t) a->nareas * sizeof *order);
    int count = 0, group, i, info = (int) strlen(a->opt.info), stamp = (int) strlen(a->opt.timestamp);
    sink s;
    a->tags = pa_alloc(a, (size_t) a->nareas * sizeof *a->tags);
    memset(a->tags, 0, (size_t) a->nareas * sizeof *a->tags);
    /* Areas that name symbols come first, then the code, SB's area, and the rest. */
    for (group = 0; group < 3; group++)
        for (i = A_PROGRAM; i < a->nareas; i++)
            if (!a->tags[i] && (group == 0 ? a->areas[i].names_symbols : group == 1 ? i <= A_STATIC : 1)
                && !(i == A_PROGRAM && !a->areas[i].length)) {  /* a module of data only has no code area */
                order[count++] = (unsigned short) i;
                a->tags[i] = (unsigned short) count;
            }
    s.a = a;
    s.write = NULL;
    s.context = context;
    s.length = 0;
    s.failed = 0;
    body(&s, order, count);
    s.write = write;
    put(&s, start, sizeof start);
    little(&s, s.length + 4 + 3 + (pa_u32) (a->module_length + stamp + info));
    string(&s, a->module, a->module_length);
    string(&s, a->opt.timestamp, stamp);
    string(&s, a->opt.info, info);
    body(&s, order, count);
    return !s.failed;
}
