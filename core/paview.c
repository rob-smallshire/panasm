/* paview.c: what was assembled, for a host that writes a listing. */
#include "paint.h"

int pa_file_count(const pa_state *a) { return a->nfiles; }

static void integer(pa_integer *i, const pa_num *n)
{
    i->value = n->lo;
    i->negative = n->hi < 0;
}

void pa_symbols(const pa_state *a, void (*each)(void *context, const pa_symbol *symbol), void *context)
{
    static const pa_u8 kinds[] = {PA_NUMBER, PA_ADDRESS, PA_FLOAT, PA_REGISTER, PA_MODE, PA_IMPORT};
    const pa_sym *s;
    const pa_import *p;
    pa_symbol out;
    pa_value v;
    for (s = a->first_sym; s; s = s->after) {
        if (!s->kind)
            continue;                           /* used, or on a bad line, but never defined */
        pa_unpack(&s->value, &v);
        memset(&out, 0, sizeof out);
        out.name = s->name;
        out.length = s->length;
        out.kind = kinds[v.kind];
        out.area = v.kind == K_ADDRESS && a->opt.object ? v.area : -1;
        integer(&out.number, &v.num);
        out.high = (pa_u32) v.num.hi;
        out.low = v.num.lo;
        if (v.kind == K_REG || v.kind == K_BASED)
            out.reg = pa_words[v.reg];
        out.memory_relative = v.kind == K_BASED && v.memrel;
        integer(&out.inner, &v.inner);
        if (v.kind == K_EXTERNAL) {
            p = &a->imports[v.area];
            out.external = p->name;
            out.external_length = p->name_length;
            out.procedure = p->procedure;
        }
        each(context, &out);
    }
}

const char *pa_module_name(const pa_state *a, int *length)
{
    *length = a->module_length;
    return a->module;
}

const char *pa_area_name(const pa_state *a, int area, pa_u32 *length, int *common)
{
    if (area >= a->nareas)
        return NULL;
    *length = a->areas[area].length;
    *common = (a->areas[area].flags & AF_COMMON) != 0;
    return a->areas[area].name ? a->areas[area].name : "";
}

static void reference(const pa_state *a, const pa_ref *ref, pa_reference *out)
{
    const pa_import *p;
    memset(out, 0, sizeof *out);
    out->mode = ref->mode;                      /* M_ and PA_..._REF are both AOF's numbers */
    out->offset.value = ref->offset;
    out->offset.negative = ref->offset >> 31 != 0;
    out->area = ref->mode == M_AREA ? ref->target : -1;
    if (ref->mode == M_SYMBOL || ref->mode == M_PROCEDURE) {
        p = &a->imports[ref->target];
        out->module = p->module;
        out->module_length = p->module_length;
        out->name = p->name;
        out->name_length = p->name_length;
    }
}

void pa_links(const pa_state *a, void (*each)(void *context, pa_u32 index, const pa_reference *ref), void *context)
{
    pa_reference ref;
    int i;
    for (i = 0; i < a->nlinks; i++) {
        reference(a, &a->links[i].ref, &ref);
        each(context, (pa_u32) i, &ref);
    }
}

void pa_relocations(const pa_state *a, int area,
                    void (*each)(void *context, pa_u32 offset, const pa_reference *ref), void *context)
{
    const pa_reloc *r;
    pa_reference ref;
    for (r = a->areas[area].relocs; r; r = r->next) {
        reference(a, &r->ref, &ref);
        each(context, r->offset, &ref);
    }
}
