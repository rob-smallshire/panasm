/* pa.h: the interface of panasm's core, an assembler for the NS32000 family.
 *
 * The core is C89 and does no input or output itself. The host gives it callbacks that fetch source
 * text, take diagnostics and receive the output. See README.md.
 */
#ifndef PA_H
#define PA_H

#include <stddef.h>

typedef unsigned int pa_u32;    /* 32 bits on every machine panasm runs on; patool.c checks */
typedef int pa_i32;

enum { PA_ERROR, PA_WARNING, PA_NOTE };

#define PA_MAX_NOTES 4

/* A place in the source. Columns count bytes from 0, and `end` is exclusive. */
typedef struct {
    int file;           /* for pa_file_name(), or -1 for no place */
    int line;           /* from 1 */
    int start, end;
} pa_span;

typedef struct {
    int severity;
    pa_span span;
    const char *message;
    const char *label;                  /* shown under the text concerned, or NULL */
    const char *notes[PA_MAX_NOTES];
    int nnotes;
    const char *help;                   /* or NULL */
    pa_span related;                    /* a second place, if related.file >= 0 */
    const char *related_label;
} pa_diag;

/* What one statement assembled to, reported in the last pass. */
typedef struct {
    pa_span span;                       /* the whole line */
    const char *area;                   /* in an object module, the area's name; otherwise NULL */
    pa_u32 address;
    int has_address;                    /* 0 inside a .dsect */
    const char *op;                     /* the operation, in upper case, or "" */
    const char *symbol;                 /* the first label, or the symbol of a .equ; or NULL */
    int symbol_length;
    const unsigned char *data;
    pa_u32 length;
} pa_listing;

typedef struct {
    void *context;                      /* passed to each function */
    /* Memory: realloc()'s contract, with size 0 to free. */
    void *(*memory)(void *context, void *block, size_t size);
    /* Fetch the file that .include names. `from` is the display name of the including file. On success
     * return 1, with the text (which must stay in place until pa_free) and the display name. Otherwise
     * return 0, and set *name to the places searched. */
    int (*include)(void *context, const char *from, const char *wanted,
                   const char **text, size_t *length, const char **name);
    void (*diagnostic)(void *context, const pa_diag *diag);
    void (*listing)(void *context, const pa_listing *line);     /* or NULL */
} pa_host;

#define PA_VERSION "0.6.0"

typedef struct pa pa_state;

typedef struct {
    const char *cpu;                    /* NULL for the 32016 */
    int object;                         /* produce an object module, not a flat binary */
    int has_load;
    pa_u32 load;                        /* the load address, if has_load */
    int errata;                         /* warn about chips' bugs */
    int warnings_as_errors;
    int max_errors;
    const char *module;                 /* the default module name */
    const char *timestamp;              /* recorded in an object module; may be empty */
    const char *info;                   /* the name and version of the assembler */
} pa_options;

void pa_default_options(pa_options *options);

/* NULL if there is no memory, or the processor set is unknown. */
pa_state *pa_new(const pa_host *host, const pa_options *options);
void pa_free(pa_state *state);

/* Define a numeric symbol before assembly. `value` is in two's complement if `negative`. The name must stay
 * in place until pa_free(). Returns 0 if out of memory. */
int pa_define(pa_state *state, const char *name, pa_u32 value, int negative);

/* Assemble a source text. Returns 1 on success, 0 if errors were reported. */
int pa_assemble(pa_state *state, const char *name, const char *text, size_t length);

/* After success: write the flat binary or object. `write` returns 0 to stop. */
int pa_output(pa_state *state, int (*write)(void *context, const unsigned char *data, size_t length), void *context);

/* After success, for a flat binary. */
pa_u32 pa_origin(const pa_state *state);
int pa_origin_given(const pa_state *state);
pa_u32 pa_length(const pa_state *state);
int pa_entry(const pa_state *state, pa_u32 *address);   /* 0 if there was no .entry */

const char *pa_file_name(const pa_state *state, int file);
const char *pa_line_text(const pa_state *state, pa_span span, int *length);
pa_span pa_included_from(const pa_state *state, int file);
int pa_error_count(const pa_state *state);
int pa_warning_count(const pa_state *state);
int pa_pass_count(const pa_state *state);
size_t pa_peak_memory(const pa_state *state);           /* excluding the source texts */

/* Processor sets, for i from 0; NULL after the last. */
const char *pa_cpu_name(int i);

/* --- What was assembled, for a listing, after success. These are in paview.c, which a host that doesn't
 * use them can leave out. Names have a length, and no zero at the end. Areas are known by their index. --- */

enum { PA_NUMBER, PA_ADDRESS, PA_FLOAT, PA_REGISTER, PA_MODE, PA_IMPORT };      /* kinds of symbol */
enum { PA_AREA_REF = 1, PA_SYMBOL_REF = 3, PA_PROCEDURE_REF = 4, PA_LOCAL_REF = 5 };    /* as in AOF */

typedef struct {
    pa_u32 value;                       /* in two's complement if negative */
    int negative;
} pa_integer;

typedef struct {
    const char *name;
    int length;
    int kind;
    pa_integer number;                  /* PA_NUMBER, PA_ADDRESS, and the offset of a PA_MODE */
    pa_u32 high, low;                   /* PA_FLOAT: the bits of the double */
    int area;                           /* PA_ADDRESS in an object module; otherwise -1 */
    const char *reg;                    /* PA_REGISTER, PA_MODE */
    int memory_relative;                /* PA_MODE: number(inner(reg)) */
    pa_integer inner;
    const char *external;               /* PA_IMPORT: its name in the module that exports it */
    int external_length;
    int procedure;
} pa_symbol;

typedef struct {                        /* what a link table entry or a relocated double word holds */
    int mode;
    pa_integer offset;
    int area;                           /* PA_AREA_REF; otherwise -1 */
    const char *module, *name;          /* PA_SYMBOL_REF, PA_PROCEDURE_REF */
    int module_length, name_length;
} pa_reference;

int pa_file_count(const pa_state *state);
void pa_symbols(const pa_state *state, void (*each)(void *context, const pa_symbol *symbol), void *context);

/* For an object module. */
const char *pa_module_name(const pa_state *state, int *length);
const char *pa_area_name(const pa_state *state, int area, pa_u32 *length, int *common);     /* NULL after the last */
void pa_links(const pa_state *state, void (*each)(void *context, pa_u32 index, const pa_reference *ref),
              void *context);
void pa_relocations(const pa_state *state, int area,
                    void (*each)(void *context, pa_u32 offset, const pa_reference *ref), void *context);

#endif
