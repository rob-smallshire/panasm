/* pautil.c: numbers, memory, messages and "did you mean". */
#include <stdarg.h>
#include "paint.h"

/* --- numbers ------------------------------------------------------------------------------ */

void pa_nset(pa_num *n, pa_i32 value)
{
    n->lo = (pa_u32) value;
    n->hi = value < 0 ? -1 : 0;
}

void pa_nsetu(pa_num *n, pa_u32 value)
{
    n->lo = value;
    n->hi = 0;
}

void pa_nadd(pa_num *r, const pa_num *a, const pa_num *b)
{
    pa_u32 lo = a->lo + b->lo;
    r->hi = (pa_i32) ((pa_u32) a->hi + (pa_u32) b->hi + (lo < b->lo));
    r->lo = lo;
}

void pa_nsub(pa_num *r, const pa_num *a, const pa_num *b)
{
    int borrow = a->lo < b->lo;
    r->hi = (pa_i32) ((pa_u32) a->hi - (pa_u32) b->hi - (pa_u32) borrow);
    r->lo = a->lo - b->lo;
}

int pa_ncmp(const pa_num *a, const pa_num *b)
{
    if (a->hi != b->hi)
        return a->hi < b->hi ? -1 : 1;
    return a->lo < b->lo ? -1 : a->lo > b->lo;
}

int pa_nfits(const pa_num *n)
{
    return n->hi == (n->lo & 0x80000000U ? -1 : 0);
}

int pa_nbetween(const pa_num *n, pa_i32 lo, pa_i32 hi)
{
    return pa_nfits(n) && (pa_i32) n->lo >= lo && (pa_i32) n->lo <= hi;
}

/* Divide the magnitude in *hi, *lo by a divisor below 65536, and return the remainder. */
static pa_u32 divide(pa_u32 *hi, pa_u32 *lo, pa_u32 divisor)
{
    pa_u32 rest = 0, part, quotient[4];
    int i;
    for (i = 0; i < 4; i++) {
        part = i < 2 ? *hi : *lo;
        part = rest << 16 | (i % 2 ? part & 0xFFFF : part >> 16);
        quotient[i] = part / divisor;
        rest = part % divisor;
    }
    *hi = quotient[0] << 16 | quotient[1];
    *lo = quotient[2] << 16 | quotient[3];
    return rest;
}

pa_u32 pa_nmod(const pa_num *n, pa_u32 modulus)
{
    pa_u32 hi = (pa_u32) n->hi, lo = n->lo, rest = 0;
    int i, carry;
    if (n->hi < 0) {
        lo = 0 - lo;
        hi = ~hi + (lo == 0);
    }
    if (hi == 0)
        rest = lo % modulus;
    else
        for (i = 63; i >= 0; i--) {
            carry = rest >> 31 != 0;
            rest = rest << 1 | ((i >= 32 ? hi >> (i - 32) : lo >> i) & 1);
            if (carry || rest >= modulus)
                rest -= modulus;
        }
    return n->hi < 0 && rest ? modulus - rest : rest;
}

/* --- memory ------------------------------------------------------------------------------- */

void pa_stop(pa_state *a)
{
    a->stopping = 1;
    longjmp(a->stop, 1);
}

void pa_no_memory(pa_state *a)
{
    pa_diag d;
    memset(&d, 0, sizeof d);
    d.severity = PA_ERROR;
    d.span.file = d.related.file = -1;
    d.message = "out of memory";
    a->errors++;
    if (a->host.diagnostic)
        a->host.diagnostic(a->host.context, &d);
    pa_stop(a);
}

void *pa_resize(pa_state *a, void *block, size_t old_size, size_t size)
{
    void *result = a->host.memory(a->host.context, block, size);
    if (size && !result)
        pa_no_memory(a);
    a->used += size - old_size;
    if (a->used > a->peak)
        a->peak = a->used;
    return result;
}

void pa_grow(pa_state *a, void **array, int *room, int needed, size_t item)
{
    int bigger;
    if (needed <= *room)
        return;
    bigger = *room + *room / 2 + 8;
    if (bigger < needed)
        bigger = needed;
    *array = pa_resize(a, *array, (size_t) *room * item, (size_t) bigger * item);
    *room = bigger;
}

/* Everything the core allocates needs at most the alignment of a pointer. */
#define ALIGNED(n) (((n) + sizeof(void *) - 1) / sizeof(void *) * sizeof(void *))
#define CHUNK 4000

static void *arena(pa_state *a, pa_chunk **chunks, size_t size)
{
    pa_chunk *c = *chunks;
    size_t head = ALIGNED(sizeof(pa_chunk)), room;
    void *result;
    size = ALIGNED(size);
    if (!c || c->size - c->used < size) {
        room = size > CHUNK ? size : CHUNK;
        c = pa_resize(a, NULL, 0, head + room);
        c->next = *chunks;
        c->used = 0;
        c->size = room;
        *chunks = c;
    }
    result = (char *) c + head + c->used;
    c->used += size;
    return result;
}

void *pa_alloc(pa_state *a, size_t size)
{
    return arena(a, &a->forever, size);
}

void *pa_temp(pa_state *a, size_t size)
{
    pa_chunk *c = a->line;
    void *result;
    size = ALIGNED(size);
    if (c && c->size - c->used >= size) {
        result = (char *) c + ALIGNED(sizeof(pa_chunk)) + c->used;
        c->used += size;
        return result;
    }
    return arena(a, &a->line, size);
}

/* --- messages ----------------------------------------------------------------------------- */

static void put(pa_state *a, const char *text, size_t length)
{
    size_t bigger;
    if (a->dused + length + 1 > a->droom) {
        bigger = a->droom * 2 + length + 500;
        a->dtext = pa_resize(a, a->dtext, a->droom, bigger);
        a->droom = bigger;
    }
    memcpy(a->dtext + a->dused, text, length);
    a->dused += length;
    a->dtext[a->dused] = 0;
}

static void puts_(pa_state *a, const char *text)
{
    put(a, text, strlen(text));
}

static void put_number(pa_state *a, pa_num n, pa_u32 radix)
{
    char digits[24];
    int i = sizeof digits;
    pa_u32 hi = (pa_u32) n.hi, lo = n.lo;
    if (n.hi < 0) {
        put(a, "-", 1);
        lo = 0 - lo;
        hi = ~hi + (lo == 0);
    }
    do
        digits[--i] = "0123456789ABCDEF"[divide(&hi, &lo, radix)];
    while (hi | lo);
    put(a, digits + i, sizeof digits - i);
}

static void put_upper(pa_state *a, const char *text, int length)
{
    char c;
    while (length-- > 0) {
        c = (char) UPPER(*text++);
        put(a, &c, 1);
    }
}

static void put_value(pa_state *a, const pa_value *v)
{
    const pa_import *import;
    switch (v->kind) {
    case K_BASED:
        puts_(a, "an addressing mode (");
        pa_mode_text(a, v);
        puts_(a, ")");
        break;
    case K_REG:
        puts_(a, "the register ");
        puts_(a, pa_words[v->reg]);
        break;
    case K_ADDRESS:
        puts_(a, "an address");
        if (v->area) {
            puts_(a, " in ");
            if (a->areas[v->area].flags & AF_COMMON)
                puts_(a, ".comm ");
            puts_(a, a->areas[v->area].name);
        }
        break;
    case K_EXTERNAL:
        import = &a->imports[v->area];
        puts_(a, import->procedure ? "the imported procedure '" : "the imported symbol '");
        put(a, import->name, import->name_length);
        puts_(a, "'");
        break;
    case K_FLOAT:
        puts_(a, "a floating-point value");
        break;
    default:
        puts_(a, "a number");
    }
}

static void put_format(pa_state *a, const char *f, va_list args)
{
    const char *s;
    const pa_tok *t;
    pa_num n;
    char c;
    int i;
    for (; *f; f++) {
        if (*f != '%') {
            put(a, f, 1);
            continue;
        }
        switch (*++f) {
        case 's':
            puts_(a, va_arg(args, const char *));
            break;
        case 'S':
            s = va_arg(args, const char *);
            i = va_arg(args, int);
            put(a, s, (size_t) i);
            break;
        case 'd':
            pa_nset(&n, va_arg(args, int));
            put_number(a, n, 10);
            break;
        case 'u':
            pa_nsetu(&n, va_arg(args, pa_u32));
            put_number(a, n, 10);
            break;
        case 'n':
            put_number(a, *va_arg(args, const pa_num *), 10);
            break;
        case 'x':
            put_number(a, *va_arg(args, const pa_num *), 16);
            break;
        case 't':
        case 'T':
        case 'U':
            i = va_arg(args, int);
            t = i >= 0 ? &a->toks[i] : &a->end;
            if (*f == 'T' && t->kind == T_END) {
                puts_(a, "end of line");
                break;
            }
            if (*f == 'T')
                puts_(a, "'");
            if (*f == 'U')
                put_upper(a, a->text + t->start, t->end - t->start);
            else
                put(a, a->text + t->start, (size_t) (t->end - t->start));
            if (*f == 'T')
                puts_(a, "'");
            break;
        case 'v':
            put_value(a, va_arg(args, const pa_value *));
            break;
        case 'w':
            puts_(a, pa_words[va_arg(args, int)]);
            break;
        case 'c':
            c = (char) va_arg(args, int);
            put(a, &c, 1);
            break;
        }
    }
}

void pa_mode_text(pa_state *a, const pa_value *v)
{
    put_number(a, v->num, 10);
    puts_(a, "(");
    if (v->memrel) {
        put_number(a, v->inner, 10);
        puts_(a, "(");
    }
    puts_(a, pa_words[v->reg]);
    puts_(a, v->memrel ? "))" : ")");
}

pa_span pa_here(pa_state *a, int start, int end)
{
    pa_span s;
    s.file = a->file;
    s.line = a->lineno;
    s.start = start;
    s.end = end;
    return s;
}

/* Offsets in dtext are kept, because it moves as it grows. Offset 0 means none. */
static size_t begin_part(pa_state *a)
{
    put(a, "", 1);
    return a->dused;
}

static void begin(pa_state *a, int severity, int start, int end)
{
    a->dused = 0;
    a->dlabel = a->dhelp = a->drelated = 0;
    a->dnnotes = 0;
    a->dseverity = severity;
    a->dspan = pa_here(a, start, end);
    if (start < 0)
        a->dspan.file = -1;
    a->drspan.file = -1;
    a->dmessage = begin_part(a);
}

void pa_err(pa_state *a, int start, int end, const char *format, ...)
{
    va_list args;
    if (a->quiet && a->fail)
        longjmp(*a->fail, 1);
    begin(a, PA_ERROR, start, end);
    va_start(args, format);
    put_format(a, format, args);
    va_end(args);
}

void pa_warn(pa_state *a, int start, int end, const char *format, ...)
{
    va_list args;
    begin(a, PA_WARNING, start, end);
    va_start(args, format);
    put_format(a, format, args);
    va_end(args);
}

void pa_label(pa_state *a, const char *format, ...)
{
    va_list args;
    a->dlabel = begin_part(a);
    va_start(args, format);
    put_format(a, format, args);
    va_end(args);
}

void pa_note(pa_state *a, const char *format, ...)
{
    va_list args;
    a->dnotes[a->dnnotes++] = begin_part(a);
    va_start(args, format);
    put_format(a, format, args);
    va_end(args);
}

void pa_help(pa_state *a, const char *format, ...)
{
    va_list args;
    a->dhelp = begin_part(a);
    va_start(args, format);
    put_format(a, format, args);
    va_end(args);
}

void pa_helpmore(pa_state *a, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    put_format(a, format, args);
    va_end(args);
}

void pa_related(pa_state *a, pa_span span, const char *text)
{
    a->drspan = span;
    a->drelated = begin_part(a);
    puts_(a, text);
}

static pa_u32 hash(pa_u32 h, const char *text, size_t length)
{
    while (length--)
        h = (h ^ (unsigned char) *text++) * 16777619U;
    return h;
}

/* The same message at the same place is reported once. A hash of it is remembered. */
static int seen_before(pa_state *a)
{
    const char *message = a->dtext + a->dmessage, *file;
    pa_u32 h = 2166136261U + (pa_u32) a->dseverity;
    int i;
    h = hash(h, message, strlen(message));
    if (a->dspan.file >= 0) {
        file = a->files[a->dspan.file].name;
        h = hash(h, file, strlen(file));
        h = (h ^ (pa_u32) a->dspan.line) * 16777619U;
        h = (h ^ (pa_u32) a->dspan.start) * 16777619U;
    }
    for (i = 0; i < a->nseen; i++)
        if (a->seen[i] == h)
            return 1;
    pa_grow(a, (void **) &a->seen, &a->seen_room, a->nseen + 1, sizeof *a->seen);
    a->seen[a->nseen++] = h;
    return 0;
}

void pa_report(pa_state *a)
{
    pa_diag d;
    int i;
    if (a->quiet)
        return;
    if (a->dseverity == PA_WARNING && a->opt.warnings_as_errors) {
        a->dseverity = PA_ERROR;
        pa_note(a, "warnings are treated as errors (--warnings-as-errors)");
    }
    if (seen_before(a))
        return;
    memset(&d, 0, sizeof d);
    d.severity = a->dseverity;
    d.span = a->dspan;
    d.related = a->drspan;
    d.message = a->dtext + a->dmessage;
    d.label = a->dlabel ? a->dtext + a->dlabel : NULL;
    d.help = a->dhelp ? a->dtext + a->dhelp : NULL;
    d.related_label = a->drelated ? a->dtext + a->drelated : NULL;
    d.nnotes = a->dnnotes;
    for (i = 0; i < a->dnnotes; i++)
        d.notes[i] = a->dtext + a->dnotes[i];
    if (d.severity == PA_ERROR)
        a->errors++;
    else
        a->warnings++;
    if (a->host.diagnostic)
        a->host.diagnostic(a->host.context, &d);
    if (a->errors >= a->opt.max_errors) {
        memset(&d, 0, sizeof d);
        d.severity = PA_NOTE;
        d.span.file = d.related.file = -1;
        d.message = "too many errors; stopping";
        if (a->host.diagnostic)
            a->host.diagnostic(a->host.context, &d);
        pa_stop(a);
    }
}

void pa_abandon(pa_state *a)
{
    longjmp(*a->fail, 1);
}

void pa_throw(pa_state *a)
{
    pa_report(a);
    pa_abandon(a);
}

/* The place of a name, which points into the text of the file that defines it. */
void pa_place(pa_state *a, const char *name, int length, pa_span *span)
{
    const pa_file *f;
    const char *p, *start;
    int i;
    span->file = -1;
    for (i = 0; i < a->nfiles; i++) {
        f = &a->files[i];
        if (name < f->text || name >= f->text + f->length)
            continue;
        span->file = i;
        span->line = 1;
        for (p = start = f->text; p < name; p++)
            if (*p == '\n' || (*p == '\r' && p[1] != '\n')) {
                span->line++;
                start = p + 1;
            }
        span->start = (int) (name - start);
        span->end = span->start + length;
        return;
    }
}

/* --- "did you mean" ----------------------------------------------------------------------- */
/* Python's difflib.get_close_matches(word, candidates, n=3, cutoff=0.7), so that the two versions of
 * panasm make the same suggestions. */

#define CLOSEST 3

static struct {
    const char *word;
    int length, any_case, count;
    struct { const char *text; int length, matched, total; } best[CLOSEST];
} s;

static int folded(const char *text, int i)
{
    return s.any_case ? UPPER(text[i]) : (unsigned char) text[i];
}

/* Characters matched by SequenceMatcher: the longest common block, then those on either side of it. */
static int matched(const char *x, int xlo, int xhi, int ylo, int yhi)
{
    int i, j, k, besti = 0, bestj = 0, best = 0;
    for (i = xlo; i < xhi - best; i++)
        for (j = ylo; j < yhi - best; j++) {
            for (k = 0; i + k < xhi && j + k < yhi && folded(x, i + k) == folded(s.word, j + k); k++)
                ;
            if (k > best) {
                best = k;
                besti = i;
                bestj = j;
            }
        }
    if (!best)
        return 0;
    return best + matched(x, xlo, besti, ylo, bestj) + matched(x, besti + best, xhi, bestj + best, yhi);
}

void pa_sbegin(pa_state *a, const char *word, int length, int any_case)
{
    (void) a;
    s.word = word;
    s.length = length;
    s.any_case = any_case;
    s.count = 0;
}

static int compare(const char *x, int xlen, const char *y, int ylen)
{
    int i, difference;
    for (i = 0; i < xlen && i < ylen; i++)
        if ((difference = folded(x, i) - folded(y, i)) != 0)
            return difference;
    return xlen - ylen;
}

void pa_soffer(pa_state *a, const char *word, int length)
{
    int total = length + s.length, shorter = length < s.length ? length : s.length;
    int i, j, m, order;
    (void) a;
    if (20 * shorter < 7 * total)
        return;
    m = matched(word, 0, length, 0, s.length);
    if (20 * m < 7 * total)
        return;
    for (i = 0; i < s.count; i++) {
        order = m * s.best[i].total - s.best[i].matched * total;
        if (order == 0)
            order = compare(word, length, s.best[i].text, s.best[i].length);
        if (order == 0) {               /* the same but for its case: the later one is offered */
            s.best[i].text = word;
            return;
        }
        if (order > 0)
            break;
    }
    if (i == CLOSEST)
        return;
    if (s.count < CLOSEST)
        s.count++;
    for (j = s.count - 1; j > i; j--)
        s.best[j] = s.best[j - 1];
    s.best[i].text = word;
    s.best[i].length = length;
    s.best[i].matched = m;
    s.best[i].total = total;
}

int pa_send(pa_state *a)
{
    int i;
    for (i = 0; i < s.count; i++) {
        if (i == 0)
            pa_help(a, "did you mean ");
        else
            pa_helpmore(a, i == s.count - 1 ? " or " : ", ");
        pa_helpmore(a, "'%S'", s.best[i].text, s.best[i].length);
    }
    if (s.count)
        pa_helpmore(a, "?");
    return s.count;
}

/* --- text --------------------------------------------------------------------------------- */

pa_u8 pa_class[256], pa_uppers[256];

void pa_start_tables(void)
{
    int c;
    for (c = 0; c < 256; c++)
        pa_uppers[c] = (pa_u8) c;
    for (c = '0'; c <= '9'; c++)
        pa_class[c] = C_DIGIT;
    for (c = 'A'; c <= 'Z'; c++) {              /* the character sets concerned are ASCII's */
        pa_class[c] = pa_class[c + 32] = C_START;
        pa_uppers[c + 32] = (pa_u8) c;
    }
    pa_class['_'] = pa_class['.'] = pa_class['%'] = C_START;
    pa_class[' '] = pa_class['\t'] = pa_class['\f'] = pa_class['\r'] = C_SPACE;
}

int pa_same(const char *a, int alen, const char *b, int blen)
{
    return alen == blen && memcmp(a, b, (size_t) alen) == 0;
}

int pa_samei(const char *a, int alen, const char *b, int blen)
{
    if (alen != blen)
        return 0;
    while (alen-- > 0)
        if (*a++ != *b++ && UPPER(a[-1]) != UPPER(b[-1]))
            return 0;
    return 1;
}
