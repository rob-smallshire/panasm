/* pamain.c: a small command line for the core, for Panos and other machines without Python.
 *
 *     panasm [options] -o output source
 *
 * usage() lists the options, and README.md explains them.
 * Messages take one line each: file, line, column and text, then any notes and help indented.
 */
#include <stdlib.h>
#include <string.h>
#include "paio.h"

#define MAX_PREFIXES 16

static const char *prefixes[MAX_PREFIXES];
static int nprefixes;
static pa_state *state;

static void say_in(unsigned long n, unsigned radix)
{
    char digits[24];
    int i = sizeof digits - 1;
    digits[i] = 0;
    do
        digits[--i] = "0123456789ABCDEF"[n % radix];
    while ((n /= radix) != 0);
    pa_io_error(digits + i);
}

static void say_number(unsigned long n)
{
    say_in(n, 10);
}

static void say_place(pa_span span)
{
    pa_io_error(pa_file_name(state, span.file));
    pa_io_error(":");
    say_number((unsigned long) span.line);
    pa_io_error(":");
    say_number((unsigned long) span.start + 1);
    pa_io_error(": ");
}

static void say_more(const char *what, const char *text)
{
    pa_io_error("    ");
    pa_io_error(what);
    pa_io_error(text);
    pa_io_error("\n");
}

static void diagnostic(void *context, const pa_diag *d)
{
    static const char *const names[] = {"error: ", "warning: ", "note: "};
    int i;
    (void) context;
    if (d->span.file >= 0)
        say_place(d->span);
    pa_io_error(names[d->severity]);
    pa_io_error(d->message);
    pa_io_error("\n");
    if (d->related.file >= 0) {
        pa_io_error("    ");
        say_place(d->related);
        pa_io_error(d->related_label);
        pa_io_error("\n");
    }
    for (i = 0; i < d->nnotes; i++)
        say_more("note: ", d->notes[i]);
    if (d->help)
        say_more("help: ", d->help);
}

static char *joined(const char *a, size_t alen, const char *b)
{
    char *s = malloc(alen + strlen(b) + 1);
    if (s) {
        memcpy(s, a, alen);
        strcpy(s + alen, b);
    }
    return s;
}

/* Panos writes adfs::0.$.source.hello-s, where others write source/hello.s. */
static int is_panos(const char *filename)
{
    const char *hyphen = strrchr(filename, '-'), *dot = strrchr(filename, '.');
    return hyphen && (!dot || hyphen > dot) && !strchr(filename, '/') && !strchr(filename, '\\');
}

/* The part of a filename after its directory. */
static const char *leaf_of(const char *filename)
{
    const char *leaf = filename, *p;
    int panos = is_panos(filename);
    for (p = filename; *p; p++)
        if (panos ? *p == '.' || *p == ':' : *p == '/' || *p == '\\')
            leaf = p + 1;
    return leaf;
}

/* Change a name such as common/pandora.inc to common.pandora-inc. */
static void make_panos(char *filename)
{
    char *dot = strrchr(filename, '.'), *p;
    if (dot && !strchr(dot, '/'))
        *dot = '-';
    for (p = filename; *p; p++)
        if (*p == '/')
            *p = '.';
}

/* An include file is looked for beside the file that includes it, then after each -I prefix, which should
 * end with the system's separator. On Panos, a source may name it as on other systems. */
static int include(void *context, const char *from, const char *wanted, const char **text, size_t *length,
                   const char **name)
{
    static char *searched;
    size_t beside = (size_t) (leaf_of(from) - from);
    char *filename;
    int i;
    (void) context;
    for (i = -1; i < nprefixes; i++) {
        filename = i < 0 ? joined(from, beside, wanted) : joined(prefixes[i], strlen(prefixes[i]), wanted);
        if (!filename)
            break;
        if (is_panos(from) && !is_panos(wanted))
            make_panos(filename + (strlen(filename) - strlen(wanted)));
        *text = pa_io_read(filename, length);
        *name = filename;
        if (*text)
            return 1;
        free(filename);
    }
    searched = joined("beside the including file, and with each -I prefix", 50, "");
    *name = searched ? searched : "";
    return 0;
}

static int number(const char *text, pa_u32 *value)
{
    pa_u32 radix = 10, digit;
    *value = 0;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        radix = 16;
        text += 2;
    }
    if (!*text)
        return 0;
    for (; *text; text++) {
        if (*text >= '0' && *text <= '9')
            digit = (pa_u32) (*text - '0');
        else if (*text >= 'a' && *text <= 'f')
            digit = (pa_u32) (*text - 'a' + 10);
        else if (*text >= 'A' && *text <= 'F')
            digit = (pa_u32) (*text - 'A' + 10);
        else
            return 0;
        if (digit >= radix)
            return 0;
        *value = *value * radix + digit;
    }
    return 1;
}

/* The source's name without its directory and extension. */
static char *stem_of(const char *filename)
{
    const char *start = leaf_of(filename), *end = strrchr(start, is_panos(filename) ? '-' : '.');
    char *stem;
    if (!end || end == start)
        end = start + strlen(start);
    stem = malloc((size_t) (end - start) + 1);
    if (stem) {
        memcpy(stem, start, (size_t) (end - start));
        stem[end - start] = 0;
    }
    return stem;
}

static int usage(void)
{
    pa_io_error("panasm " PA_VERSION "\n"
                "usage: panasm [-aof] [-cpu name] [-load address] [-module name] [-I prefix] [-D name=value]\n"
                "              [-no-errata] [-werror] [-v] -o output source\n");
    return 2;
}

int main(int argc, char **argv)
{
    static struct { char *name; pa_u32 value; } defines[32];
    const char *source = NULL, *output = NULL, *flag;
    pa_options options;
    pa_host host;
    pa_u32 entry;
    char *text, *value, *stem = NULL;
    size_t length;
    int i, ndefines = 0, verbose = 0, ok;
    pa_default_options(&options);
    for (i = 1; i < argc; i++) {
        flag = argv[i];
        if (*flag != '-') {
            if (source)
                return usage();
            source = flag;
        } else if (strcmp(flag, "-aof") == 0)
            options.object = 1;
        else if (strcmp(flag, "-v") == 0)
            verbose = 1;
        else if (strcmp(flag, "-no-errata") == 0)
            options.errata = 0;
        else if (strcmp(flag, "-werror") == 0)
            options.warnings_as_errors = 1;
        else if (++i == argc)
            return usage();
        else if (strcmp(flag, "-o") == 0)
            output = argv[i];
        else if (strcmp(flag, "-cpu") == 0)
            options.cpu = argv[i];
        else if (strcmp(flag, "-module") == 0)
            options.module = argv[i];
        else if (strcmp(flag, "-load") == 0) {
            options.has_load = 1;
            if (!number(argv[i], &options.load))
                return usage();
        } else if (strcmp(flag, "-I") == 0 && nprefixes < MAX_PREFIXES)
            prefixes[nprefixes++] = argv[i];
        else if (strcmp(flag, "-D") == 0 && ndefines < 32) {
            value = strchr(argv[i], '=');
            defines[ndefines].name = argv[i];
            defines[ndefines].value = 1;
            if (value) {
                *value = 0;
                if (!number(value + 1, &defines[ndefines].value))
                    return usage();
            }
            ndefines++;
        } else
            return usage();
    }
    if (!source || !output || (options.object && options.has_load))
        return usage();
    text = pa_io_read(source, &length);
    if (!text) {
        pa_io_error("error: cannot read ");
        pa_io_error(source);
        pa_io_error("\n");
        return 1;
    }
    if (!*options.module && (stem = stem_of(source)) != NULL)
        options.module = stem;
    memset(&host, 0, sizeof host);
    host.memory = pa_io_memory;
    host.include = include;
    host.diagnostic = diagnostic;
    state = pa_new(&host, &options);
    if (!state) {
        pa_io_error("error: unknown processor set, or out of memory\n");
        return 1;
    }
    for (i = 0; i < ndefines; i++)
        if (!pa_define(state, defines[i].name, defines[i].value, 0))
            return 1;
    ok = pa_assemble(state, source, text, length);
    if (ok && !options.object && !pa_origin_given(state)) {
        pa_io_error("error: no load address\n    help: start the source with .org, or use -load\n");
        ok = 0;
    }
    if (ok) {
        ok = pa_io_create(output);
        if (ok) {
            ok = pa_output(state, pa_io_write, NULL);
            ok = pa_io_close() && ok;
        }
        if (!ok) {
            pa_io_error("error: cannot write ");
            pa_io_error(output);
            pa_io_error("\n");
        }
    }
    if (verbose) {
        say_number((unsigned long) pa_pass_count(state));
        pa_io_error(" passes, ");
        say_number((unsigned long) pa_peak_memory(state));
        pa_io_error(" bytes of memory and ");
        say_number((unsigned long) length);
        pa_io_error(" of source\n");
        if (ok && !options.object) {
            if (!pa_entry(state, &entry))
                entry = pa_origin(state);
            pa_io_error("load address 0x");
            say_in((unsigned long) pa_origin(state), 16);
            pa_io_error(", execution address 0x");
            say_in((unsigned long) entry, 16);
            pa_io_error("\n");
        }
    }
    pa_free(state);
    free(text);
    if (stem)
        free(stem);
    return ok ? 0 : 1;
}
