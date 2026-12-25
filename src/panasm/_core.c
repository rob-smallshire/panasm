/* panasm._core: the C core (core/) as an extension module. It uses only Python's limited API, which setup.py
 * asks for, so that one build serves every later version. panasm.assembler wraps it. */
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#include <string.h>
#include "pa.h"

typedef struct {
    PyObject *include;          /* called with (from, wanted) */
    PyObject *texts;            /* what the core still points to */
    PyObject *diagnostics, *listing, *items;
    int failed;                 /* a Python exception is set */
} work;

/* Source bytes become characters one to one. */
static PyObject *text_of(const char *text, Py_ssize_t length)
{
    return PyUnicode_DecodeLatin1(text ? text : "", text ? length : 0, NULL);
}

static PyObject *string_of(const char *text)
{
    if (!text)
        Py_RETURN_NONE;
    return text_of(text, (Py_ssize_t) strlen(text));
}

static PyObject *integer_of(pa_integer n)
{
    return PyLong_FromLongLong(n.negative ? (long long) n.value - 0x100000000LL : (long long) n.value);
}

static PyObject *span_of(pa_span s)
{
    if (s.file < 0)
        Py_RETURN_NONE;
    return Py_BuildValue("(iiii)", s.file, s.line, s.start, s.end);
}

/* Append a new reference to a list, noting any failure. */
static void add(work *w, PyObject *list, PyObject *item)
{
    if (!item || PyList_Append(list, item) < 0)
        w->failed = 1;
    Py_XDECREF(item);
}

static void *memory(void *context, void *block, size_t size)
{
    (void) context;
    if (size)
        return PyMem_Realloc(block, size);
    PyMem_Free(block);
    return NULL;
}

static int include(void *context, const char *from, const char *wanted, const char **text, size_t *length,
                   const char **name)
{
    work *w = context;
    PyObject *result;
    const char *found, *where;
    Py_ssize_t size;
    if (w->failed)
        return 0;
    result = PyObject_CallFunction(w->include, "NN", string_of(from), string_of(wanted));
    if (!result) {
        w->failed = 1;
        return 0;
    }
    /* (text or None, the file's name, or the places searched) */
    if (!PyArg_ParseTuple(result, "z#y", &found, &size, &where) || PyList_Append(w->texts, result) < 0) {
        w->failed = 1;
        Py_DECREF(result);
        return 0;
    }
    Py_DECREF(result);          /* w->texts holds it */
    *name = where;
    *text = found;
    *length = (size_t) size;
    return found != NULL;
}

static void diagnostic(void *context, const pa_diag *d)
{
    work *w = context;
    PyObject *notes;
    int i;
    if (w->failed)
        return;
    notes = PyList_New(0);
    if (!notes) {
        w->failed = 1;
        return;
    }
    for (i = 0; i < d->nnotes; i++)
        add(w, notes, string_of(d->notes[i]));
    add(w, w->diagnostics, Py_BuildValue("(iNNNNNNN)", d->severity, string_of(d->message), span_of(d->span),
                                         string_of(d->label), notes, string_of(d->help), span_of(d->related),
                                         string_of(d->related_label)));
}

static void listing(void *context, const pa_listing *l)
{
    work *w = context;
    PyObject *data;
    if (w->failed)
        return;
    data = PyBytes_FromStringAndSize((const char *) l->data, (Py_ssize_t) l->length);
    if (data && !l->data)       /* space, of which nothing is recorded */
        memset(PyBytes_AsString(data), 0, l->length);
    add(w, w->listing, Py_BuildValue("(iiNNNNN)", l->span.file, l->span.line, string_of(l->op),
                                     l->symbol ? text_of(l->symbol, l->symbol_length) : Py_NewRef(Py_None),
                                     l->has_address ? PyLong_FromUnsignedLong(l->address) : Py_NewRef(Py_None),
                                     data, string_of(l->area)));
}

static int write_bytes(void *context, const unsigned char *data, size_t length)
{
    work *w = context;
    add(w, w->items, PyBytes_FromStringAndSize((const char *) data, (Py_ssize_t) length));
    return !w->failed;
}

static void symbol(void *context, const pa_symbol *s)
{
    work *w = context;
    PyObject *value;
    if (w->failed)
        return;
    switch (s->kind) {
    case PA_ADDRESS:
        value = Py_BuildValue("(Ni)", integer_of(s->number), s->area);
        break;
    case PA_FLOAT:
        value = PyLong_FromUnsignedLongLong((unsigned long long) s->high << 32 | s->low);
        break;
    case PA_REGISTER:
        value = string_of(s->reg);
        break;
    case PA_MODE:
        value = Py_BuildValue("(NNN)", integer_of(s->number),
                              s->memory_relative ? integer_of(s->inner) : Py_NewRef(Py_None), string_of(s->reg));
        break;
    case PA_IMPORT:
        value = Py_BuildValue("(NN)", text_of(s->external, s->external_length), PyBool_FromLong(s->procedure));
        break;
    default:
        value = integer_of(s->number);
    }
    add(w, w->items, Py_BuildValue("(NiN)", text_of(s->name, s->length), s->kind, value));
}

static void reference(void *context, pa_u32 index, const pa_reference *r)
{
    work *w = context;
    if (!w->failed)
        add(w, w->items, Py_BuildValue("(IiNiNN)", index, r->mode, integer_of(r->offset), r->area,
                                       text_of(r->module, r->module_length), text_of(r->name, r->name_length)));
}

/* Start a new list, and return the one so far. */
static PyObject *taken(work *w)
{
    PyObject *items = w->items;
    w->items = PyList_New(0);
    if (!w->items)
        w->failed = 1;
    return items;
}

/* The module's name, areas and link table; or None. */
static PyObject *module_of(work *w, pa_state *state)
{
    PyObject *areas, *links;
    const char *name;
    pa_u32 length;
    int i, common, size;
    areas = PyList_New(0);
    if (!areas) {
        w->failed = 1;
        return NULL;
    }
    for (i = 0; !w->failed && (name = pa_area_name(state, i, &length, &common)) != NULL; i++) {
        pa_relocations(state, i, reference, w);
        add(w, areas, Py_BuildValue("(NNIN)", string_of(name), PyBool_FromLong(common), length, taken(w)));
    }
    if (!w->failed)
        pa_links(state, reference, w);
    links = taken(w);
    name = pa_module_name(state, &size);
    return Py_BuildValue("(NNN)", text_of(name, size), areas, links);
}

static PyObject *files_of(work *w, pa_state *state)
{
    PyObject *files = PyList_New(0);
    int i;
    if (!files)
        w->failed = 1;
    for (i = 0; !w->failed && i < pa_file_count(state); i++)
        add(w, files, Py_BuildValue("(NN)", string_of(pa_file_name(state, i)), span_of(pa_included_from(state, i))));
    return files;
}

static int define_all(pa_state *state, PyObject *defines)
{
    const char *name;
    long long value;
    Py_ssize_t i;
    for (i = 0; i < PyList_Size(defines); i++) {
        if (!PyArg_ParseTuple(PyList_GetItem(defines, i), "yL", &name, &value))
            return 0;
        if (!pa_define(state, name, (pa_u32) (value & 0xFFFFFFFF), value < 0)) {
            PyErr_NoMemory();
            return 0;
        }
    }
    return 1;
}

/* assemble(text, cpu, include, object, load, errata, warnings_as_errors, max_errors, module, timestamp, info,
 *          defines) -> (ok, diagnostics, files, listing, image, symbols, origin, origin_given, entry, module, passes)
 * A file is known by its index in `files`, and a span is (file, line, start, end). */
static PyObject *assemble(PyObject *self, PyObject *args)
{
    work w;
    pa_host host;
    pa_options options;
    pa_state *state;
    PyObject *defines, *load, *files = NULL, *image = NULL, *symbols = NULL, *module = NULL, *result = NULL;
    const char *text;
    Py_ssize_t length;
    pa_u32 entry;
    int ok = 0;
    (void) self;
    pa_default_options(&options);
    memset(&w, 0, sizeof w);
    if (!PyArg_ParseTuple(args, "y#sOpOppiyyyO!:assemble", &text, &length, &options.cpu, &w.include, &options.object,
                          &load, &options.errata, &options.warnings_as_errors, &options.max_errors, &options.module,
                          &options.timestamp, &options.info, &PyList_Type, &defines))
        return NULL;
    if (load != Py_None) {
        options.has_load = 1;
        options.load = (pa_u32) PyLong_AsUnsignedLong(load);
        if (PyErr_Occurred())
            return NULL;
    }
    memset(&host, 0, sizeof host);
    host.context = &w;
    host.memory = memory;
    host.include = include;
    host.diagnostic = diagnostic;
    host.listing = listing;
    state = pa_new(&host, &options);
    if (!state)
        return PyErr_NoMemory();                /* panasm.assembler has checked the processor set */
    w.texts = PyList_New(0);
    w.diagnostics = PyList_New(0);
    w.listing = PyList_New(0);
    w.items = PyList_New(0);
    if (!w.texts || !w.diagnostics || !w.listing || !w.items || !define_all(state, defines))
        goto done;
    ok = pa_assemble(state, "0", text, (size_t) length);
    if (!w.failed)
        files = files_of(&w, state);
    if (!w.failed && ok) {
        if (!pa_output(state, write_bytes, &w) && !w.failed) {
            PyErr_NoMemory();
            w.failed = 1;
        }
        image = taken(&w);
        if (!w.failed)
            pa_symbols(state, symbol, &w);
        symbols = taken(&w);
        if (!w.failed && options.object)
            module = module_of(&w, state);
    }
    if (w.failed || PyErr_Occurred())
        goto done;
    result = Py_BuildValue("(NOOOOONNNOi)", PyBool_FromLong(ok), w.diagnostics, files, w.listing,
                           image ? image : Py_None, symbols ? symbols : Py_None,
                           PyLong_FromUnsignedLong(pa_origin(state)), PyBool_FromLong(pa_origin_given(state)),
                           pa_entry(state, &entry) ? PyLong_FromUnsignedLong(entry) : Py_NewRef(Py_None),
                           module ? module : Py_None, pa_pass_count(state));
done:
    pa_free(state);
    Py_XDECREF(w.texts);
    Py_XDECREF(w.diagnostics);
    Py_XDECREF(w.listing);
    Py_XDECREF(w.items);
    Py_XDECREF(files);
    Py_XDECREF(image);
    Py_XDECREF(symbols);
    Py_XDECREF(module);
    return result;
}

static PyMethodDef methods[] = {
    {"assemble", assemble, METH_VARARGS, "Assemble a source text. For panasm.assembler's use."},
    {NULL, NULL, 0, NULL}
};

static PyModuleDef_Slot slots[] = {
    {Py_mod_multiple_interpreters, Py_MOD_MULTIPLE_INTERPRETERS_NOT_SUPPORTED},
    {0, NULL}
};

static struct PyModuleDef definition = {
    PyModuleDef_HEAD_INIT, "panasm._core", "The assembler's core, in C.", 0, methods, slots, NULL, NULL, NULL
};

PyMODINIT_FUNC PyInit__core(void)
{
    return PyModuleDef_Init(&definition);
}
