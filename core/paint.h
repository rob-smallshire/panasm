/* paint.h: what the core's own files share. */
#ifndef PAINT_H
#define PAINT_H

#include <setjmp.h>
#include <string.h>
#include "pa.h"

typedef unsigned char pa_u8;

/* --- numbers: a 64-bit value in two halves. Addresses and constants need 33 bits. --- */

typedef struct { pa_i32 hi; pa_u32 lo; } pa_num;

void pa_nset(pa_num *n, pa_i32 value);
void pa_nsetu(pa_num *n, pa_u32 value);
void pa_nadd(pa_num *r, const pa_num *a, const pa_num *b);
void pa_nsub(pa_num *r, const pa_num *a, const pa_num *b);
int pa_ncmp(const pa_num *a, const pa_num *b);
int pa_nfits(const pa_num *n);                  /* as a pa_i32 */
int pa_nbetween(const pa_num *n, pa_i32 lo, pa_i32 hi);
pa_u32 pa_nmod(const pa_num *n, pa_u32 modulus);        /* from 0 to modulus - 1 */

/* --- tokens (palex.c) --- */

enum { T_END, T_IDENT, T_NUMBER, T_FLOAT, T_BITS, T_STRING, T_PUNCT };

/* Reserved words, in the order of pa_words[]. */
enum {
    W_NONE,
    W_R0, W_R7 = W_R0 + 7, W_F0, W_F7 = W_F0 + 7,
    W_FP, W_SP, W_SB, W_PC, W_TOS, W_EXT,
    W_UPSR, W_US, W_PSR, W_INTBASE, W_MOD, W_DCR, W_BPC, W_DSR, W_CAR, W_USP, W_CFG,
    W_BPR0, W_BPR1, W_PF0, W_PF1, W_SC, W_MSR, W_BCNT, W_PTB0, W_PTB1, W_EIA,
    W_MCR, W_TEAR, W_IVAR0, W_IVAR1, W_BAR, W_BMR, W_BDR, W_BEAR,
    W_AND, W_OR, W_XOR, W_NOT, W_COM, W_SHL, W_SHR,
    W_COUNT
};
extern const char pa_words[W_COUNT][8];

typedef struct {
    pa_u8 kind;
    pa_u8 word;         /* T_IDENT: a reserved word, or W_NONE. T_PUNCT: the character, or P_COLONS for :: */
    pa_u8 negative;     /* T_NUMBER: the value is below zero */
    int start, end;     /* columns */
    pa_u32 value;       /* T_NUMBER */
} pa_tok;

#define P_COLONS 1

/* --- expressions (paexpr.c) --- */

enum { K_NUMBER, K_ADDRESS, K_FLOAT, K_REG, K_BASED, K_EXTERNAL };

typedef struct {
    pa_u8 kind;
    pa_u8 known;        /* 0 while a forward reference is unresolved */
    pa_u8 size;         /* of a displacement, forced by :B, :W or :D; or 0 */
    pa_u8 reg;          /* K_REG, K_BASED: a W_ register */
    pa_u8 exact;        /* K_FLOAT: 4 or 8 if given as bits, or 0 */
    pa_u8 memrel;       /* K_BASED: memory relative, through `inner` */
    unsigned short area;        /* K_ADDRESS: an area's index, or 0. K_EXTERNAL: an import's index */
    pa_num num;         /* the number, address or offset. K_FLOAT: the bits of the double */
    pa_num inner;       /* K_BASED: the inner displacement. K_FLOAT: lo is the single, if exact is 4 */
} pa_value;

enum { N_NUM, N_FLT, N_BITS, N_STR, N_SYM, N_LOC, N_UNARY, N_BINARY, N_SIZED };

typedef struct pa_node {
    pa_u8 type;
    pa_u8 op;           /* a character, or a W_ word; N_SIZED: the size */
    int start, end;
    int tok;            /* the token of a leaf */
    struct pa_node *left, *right;
} pa_node;

/* --- operands (papars.c) --- */

enum { O_REG, O_WORD, O_TOS, O_EXPR, O_ABS, O_EXT, O_REL, O_MEMREL, O_SYMBASE, O_INDEXED, O_LIST, O_LINK };

typedef struct pa_opnd {
    pa_u8 type;
    pa_u8 reg;          /* O_REG, O_WORD: the word. O_REL, O_MEMREL: the base */
    char scale;         /* O_INDEXED */
    int start, end;
    pa_node *a;         /* O_EXPR, O_ABS: the value. O_EXT: index. O_REL, O_SYMBASE: displacement, or NULL.
                         * O_MEMREL: inner displacement */
    pa_node *b;         /* O_EXT: offset. O_MEMREL: outer displacement. Either may be NULL. O_SYMBASE: the base */
    struct pa_opnd *base;       /* O_INDEXED */
    int tok, tok_end;   /* O_INDEXED: the index register. O_LIST: the tokens inside the brackets */
    pa_u32 link;        /* O_LINK: a link table index */
} pa_opnd;

/* --- the instruction table (patab.c, generated from instructions.tsv) --- */

enum {  /* kinds of operand */
    KD_GEN, KD_REG, KD_QUICK, KD_PROCREG, KD_MMUREG, KD_CFGLIST, KD_OPTIONS, KD_CINV, KD_BB, KD_BIT,
    KD_DISP, KD_FIELD, KD_PC, KD_CXP, KD_MOVM, KD_SAVE, KD_RESTORE, KD_OFFLEN
};
enum { AC_NONE, AC_READ, AC_WRITE, AC_RMW, AC_ADDR, AC_REGADDR };
enum { LN_NONE, LN_I, LN_2I, LN_f, LN_B, LN_W, LN_D, LN_F, LN_L };      /* lengths; I and f are the suffix's */

typedef struct {
    const char *name;
    pa_u8 kind, access, length;
    pa_u8 lsb, width;   /* of its field in the basic instruction, if width is not 0 */
    pa_u8 lsb2;         /* of the second part of a cfglist or BB options field, or 255 */
} pa_operand;

typedef struct {
    pa_u8 width;        /* bytes in the basic instruction */
    pa_u8 noperands;
    pa_operand operands[4];
} pa_family;

typedef struct {
    char name[8];
    pa_u32 value;
    pa_u8 family;
    pa_u8 sets;         /* a bit for each processor set that has it */
    pa_u8 ilen, flen;   /* what the suffixes i and f stand for, in bytes, or 0 */
} pa_insn;

extern const pa_family pa_families[];
extern const pa_insn pa_insns[];        /* in order of name; of two alike, the more specific first */
extern const int pa_ninsns;

/* --- processor sets (paenc.c) --- */

typedef struct {
    const char *name;
    pa_u8 bit;
    pa_u8 baseline_procregs;
    pa_u8 mmu;          /* 0 for none, 1 for the 32082, 2 for the 32382 */
    pa_u8 odd_long;     /* a long float may be in an odd register */
    pa_u8 baseline;     /* an NS32016: 24-bit addresses, and its errata */
} pa_cpu;
extern const pa_cpu pa_cpus[];

/* --- symbols, areas and references --- */

enum { S_NONE, S_LABEL, S_EQU, S_DEFINE, S_IMPORT, S_COMMON };

typedef struct {        /* a value in 8 bytes, if it is an ordinary one */
    union { pa_u32 lo; pa_value *whole; } u;
    pa_u8 kind;         /* K_, or SV_WHOLE */
    pa_u8 flags;        /* SV_KNOWN, SV_NEGATIVE, and the size << 4 */
    unsigned short extra;       /* the area, import or register */
} pa_sval;
#define SV_WHOLE 15
#define SV_KNOWN 1
#define SV_NEGATIVE 2

typedef struct pa_sym {
    struct pa_sym *next;        /* in the hash chain */
    struct pa_sym *after;       /* in order of first definition */
    const char *name;           /* in the text of its definition */
    unsigned short length;
    pa_u8 broken;               /* it was only a label on a line that could not be parsed */
    pa_u8 kind, old_kind;       /* in this pass and the one before: S_ */
    unsigned short exported;    /* 1 + the index of its .export, or 0 */
    pa_sval value, old;
} pa_sym;

typedef struct pa_def { struct pa_def *next; const char *name; pa_num value; } pa_def;

typedef struct {
    const char *module, *name;
    unsigned short module_length, name_length;
    pa_u8 procedure;
    unsigned short exported;    /* 1 + the index of the .export that uses the name, or 0 */
    int next;                   /* in the hash chain, or -1 */
} pa_import;

enum { M_AREA = 1, M_SYMBOL = 3, M_PROCEDURE = 4, M_LOCAL = 5 };

typedef struct {
    pa_u32 offset;
    unsigned short target;      /* M_AREA: the area. M_SYMBOL, M_PROCEDURE: the import */
    pa_u8 mode;
} pa_ref;

typedef struct { pa_ref ref; int next; } pa_link;       /* next in the hash chain, or -1 */

typedef struct pa_reloc {
    struct pa_reloc *next;
    pa_u32 offset;
    pa_ref ref;
} pa_reloc;

#define AF_READONLY 1
#define AF_PIC 2
#define AF_SHARED 4
#define AF_CODE 8
#define AF_COMMON 16
#define AF_NOINIT 64
#define AF_NONAMES 128

typedef struct {
    const char *name;           /* with .comm, only the area's own name */
    pa_u32 flags;
    pa_u32 align;
    pa_u32 length;              /* so far in this pass */
    pa_u32 before;              /* in the pass before */
    pa_u32 room;                /* allocated for data */
    pa_u8 *data;                /* in the last pass */
    pa_reloc *relocs, **last;
    int names_symbols;          /* some relocation names a symbol */
} pa_area;

typedef struct {                /* an .export */
    const char *symbol;
    unsigned short length;
    unsigned short external;    /* an import record holding the external name */
    pa_span span;
    pa_u8 type;                 /* once resolved: 0 a number, 1 data, 2 code */
    unsigned short area;
    pa_u32 value;
} pa_export;

typedef struct pa_weak {        /* a symbol of a .weak */
    struct pa_weak *next;
    const char *symbol;
    unsigned short length;
    pa_span span;
} pa_weak;

typedef struct {                /* one use of a source text: a file included twice has two */
    const char *name;
    const char *text;
    size_t length;
    pa_span from;               /* the .include, or file -1 */
} pa_file;

typedef struct pa_chunk { struct pa_chunk *next; size_t used, size; } pa_chunk;

#define SYM_BUCKETS 1024
#define LINK_BUCKETS 64
#define MEMO_CHUNK 1000
typedef struct pa_memo {        /* what is remembered from pass to pass, for each line */
    struct pa_memo *next;
    unsigned short sizes[MEMO_CHUNK];   /* of its displacements, in 2 bits each: 0, 1 and 2 for 1, 2 and 4 bytes */
    pa_u8 fixed[MEMO_CHUNK];    /* 1 + the bytes it emits, if that can't change; or 0 */
} pa_memo;

typedef struct {                /* an encoded general operand, with what the warnings need to know */
    const pa_operand *operand;
    int mode, start, end;
    int index;                  /* the index byte, or -1 */
    int reg, index_reg, base_mode;      /* or -1 */
    int has_immediate;
    pa_num immediate;
    pa_u8 ext[16];
    int length;                 /* of ext */
} pa_gen;

struct pa {
    pa_host host;
    pa_options opt;
    const pa_cpu *cpu;

    /* memory */
    pa_chunk *forever, *line;   /* arenas: until pa_free, and until the next statement */
    size_t used, peak;
    jmp_buf stop;               /* out of memory, or too many errors */
    jmp_buf *fail;              /* the statement being abandoned on an error */
    int stopping;

    /* diagnostics */
    int quiet;                  /* errors abandon the statement unreported */
    char *dtext; size_t dused, droom;
    size_t dmessage, dlabel, dnotes[PA_MAX_NOTES], dhelp, drelated;     /* offsets in dtext, or 0 */
    int dnnotes, dseverity;
    pa_span dspan, drspan;
    pa_u32 *seen; int nseen, seen_room;
    int errors, warnings;

    /* source */
    pa_file *files; int nfiles, files_room;
    int *includes; int nincludes, includes_room;        /* the file for each .include met, or -1 */
    int next_include;
    int depth;
    const char *text;           /* the current line */
    int text_length;
    int file, lineno;
    pa_tok *toks; int ntoks, toks_room;
    pa_tok end;                 /* what the cursor sees past its limit */
    int pos, limit;             /* the cursor */
    /* the current statement */
    int label_first, label_count;       /* tokens: name, colon, name, colon... */
    int op;                     /* its token, or -1 */
    const char *op_name;        /* upper case */
    int *groups; int ngroups, groups_room;      /* pairs: first token and limit of each operand */

    /* passes */
    int final, grew, passes;
    int slot;                   /* of the statement's next displacement */
    int varies;                 /* the statement may do something else in the next pass */
    pa_memo *memos, *memo, **next_memo;
    int memo_index;
    pa_def *defines, **last_define;
    pa_sym *syms[SYM_BUCKETS], *first_sym, **last_sym;
    pa_u32 origin, location;
    pa_u32 here;                /* the location counter at the start of the statement */
    int nonzero;                /* the statement has emitted something other than zeros */
    int origin_given, has_entry;
    pa_u32 entry;
    int in_dsect; pa_num dsect;

    /* encoder */
    const pa_insn *insn;
    short rows[64];             /* the row + 1 of a mnemonic met recently, by its hash */
    const char *suffixes;       /* string options given as a suffix: SKPSBU */
    pa_u8 code[48]; int code_length;
    pa_gen gens[2]; int ngens;
    const pa_insn *prev_insn;   /* the instruction before, in the last pass */
    int prev_cmpb;              /* it was CMPB R2, 0 */
    int gx_pending;

    /* areas: 0 is a flat binary's only one. An object module's are .program, .static and so on, from 1. */
    pa_area *areas; int nareas, areas_room;
    int area;                   /* the current one */
    int *area_stack; int area_depth, stack_room;
    pa_import *imports; int nimports, imports_room;     /* kept from pass to pass */
    int import_buckets[LINK_BUCKETS];
    pa_link *links; int nlinks, links_room;
    int link_buckets[LINK_BUCKETS];
    pa_export *exports; int nexports, exports_room;
    pa_weak *weaks, **last_weak;
    const char *module; int module_length, has_module;
    unsigned short *tags;       /* each area's number in the object, or 0 */
    int has_handler; pa_u32 handler;
};

#define A_PROGRAM 1
#define A_STATIC 2

/* --- pautil.c: memory, messages, errors --- */

void *pa_alloc(pa_state *a, size_t size);               /* until pa_free() */
void *pa_temp(pa_state *a, size_t size);                /* until the next statement */
void pa_grow(pa_state *a, void **array, int *room, int needed, size_t item);
void *pa_resize(pa_state *a, void *block, size_t old_size, size_t size);
void pa_stop(pa_state *a);
void pa_no_memory(pa_state *a);

/* Messages. In the formats:
 *   %s  a string                       %S  a string and its length
 *   %d  an int                         %u  a pa_u32
 *   %n  a pa_num *, in decimal         %x  a pa_num *, in hexadecimal
 *   %t  a token's text, by index       %T  the same as "'text'", or "end of line"
 *   %U  a token's text in upper case   %v  a description of a pa_value *
 *   %w  a W_ word                      %c  a character */
void pa_err(pa_state *a, int start, int end, const char *format, ...);
void pa_warn(pa_state *a, int start, int end, const char *format, ...);
void pa_label(pa_state *a, const char *format, ...);
void pa_note(pa_state *a, const char *format, ...);
void pa_help(pa_state *a, const char *format, ...);
void pa_helpmore(pa_state *a, const char *format, ...);         /* adds to the help */
void pa_related(pa_state *a, pa_span span, const char *text);
void pa_throw(pa_state *a);             /* report what pa_err() began, and abandon the statement */
void pa_report(pa_state *a);            /* report it, and carry on */
void pa_abandon(pa_state *a);           /* abandon the statement without a report */
pa_span pa_here(pa_state *a, int start, int end);
void pa_place(pa_state *a, const char *name, int length, pa_span *span);        /* where a name was defined */

/* "did you mean": offer candidates between begin and end, which adds help if any was close. */
void pa_sbegin(pa_state *a, const char *word, int length, int any_case);
void pa_soffer(pa_state *a, const char *word, int length);
int pa_send(pa_state *a);

int pa_same(const char *a, int alen, const char *b, int blen);
int pa_samei(const char *a, int alen, const char *b, int blen);  /* ignoring case */

/* Characters are looked up in tables, because a function call costs an NS32016 dearly. */
#define C_START 1               /* may start a symbol */
#define C_DIGIT 2
#define C_SPACE 4
#define C_WORD (C_START | C_DIGIT)      /* may continue a symbol */
extern pa_u8 pa_class[256], pa_uppers[256];
#define CLASS(c) (pa_class[(unsigned char) (c)])
#define UPPER(c) (pa_uppers[(unsigned char) (c)])
void pa_start_tables(void);

/* --- palex.c --- */
void pa_start_words(void);
void pa_tokenize(pa_state *a);
int pa_tokis(pa_state *a, const pa_tok *t, const char *word);   /* an identifier, in any case */
int pa_decode(pa_state *a, const pa_tok *t, char *out);         /* a T_STRING's characters; returns the length */

/* --- paflt.c: floating point in integer arithmetic. Doubles are pa_num, hi first. --- */
void pa_fdecimal(pa_num *r, const char *text, int length);
void pa_finteger(pa_num *r, const pa_num *n);
void pa_farith(pa_num *r, int op, const pa_num *a, const pa_num *b);
int pa_fzero(const pa_num *a);
int pa_fsingle(const pa_num *a, pa_u32 *single);                /* 0 if it is too large */
void pa_fdouble(pa_num *r, pa_u32 single);

/* --- papars.c --- */
#define pa_cur(a) ((a)->pos < (a)->limit ? &(a)->toks[(a)->pos] : &(a)->end)
#define pa_peek(a, k) ((a)->pos + (k) < (a)->limit ? &(a)->toks[(a)->pos + (k)] : &(a)->end)
#define pa_curtok(a) ((a)->pos < (a)->limit ? (a)->pos : -1)    /* for messages: -1 stands for the end */
#define pa_isp(t, punct) ((t)->kind == T_PUNCT && (t)->word == (punct))
#define pa_at(a, punct) ((a)->pos < (a)->limit && pa_isp(&(a)->toks[(a)->pos], punct))
pa_tok *pa_next(pa_state *a);
int pa_expect(pa_state *a, int punct, const char *context);     /* its end column */
void pa_cursor(pa_state *a, int first, int limit);
int pa_parse_line(pa_state *a);         /* 0 if there is nothing on the line */
void pa_check_symbol(pa_state *a, int tok);
pa_node *pa_parse_expr(pa_state *a);
pa_opnd *pa_parse_operand(pa_state *a, int group);
int pa_ops_start(pa_state *a);          /* the span of all the operands, or of the operation */
int pa_ops_end(pa_state *a);

/* --- paexpr.c --- */
void pa_eval(pa_state *a, const pa_node *n, pa_value *v);
extern const pa_value pa_zero;           /* the number 0 */
void pa_setnum(pa_value *v, pa_i32 n);
void pa_setaddr(pa_value *v, pa_u32 address, int area);
void pa_mode_text(pa_state *a, const pa_value *v);

/* --- paenc.c --- */
int pa_float_bytes(pa_state *a, const pa_value *v, int length, int start, int end, pa_u32 *hi, pa_u32 *lo);
void pa_encode(pa_state *a);

/* --- padir.c --- */
void pa_directive(pa_state *a);
void pa_offer_directives(pa_state *a);
int pa_link_index(pa_state *a, int mode, pa_u32 offset, int target);
int pa_procedure_ref(pa_state *a, const pa_value *v, int start, int end, pa_ref *ref);
void pa_start_areas(pa_state *a);
int pa_name_problem(pa_state *a, const char *name, int length);         /* finishes a message, if there is one */
void pa_resolve_exports(pa_state *a);
void pa_check_weaks(pa_state *a);
void pa_select(pa_state *a, int area);

/* --- paaof.c --- */
int pa_write_object(pa_state *a, int (*write)(void *context, const unsigned char *data, size_t length), void *context);

/* --- paasm.c --- */
/* The symbol named by a token. A message is about columns start to end, which may take in parentheses. */
void pa_lookup(pa_state *a, const char *name, int length, int start, int end, pa_value *v);
int pa_is_defined(pa_state *a, const char *name, int length);
pa_sym *pa_find(pa_state *a, const char *name, int length);
pa_sym *pa_intern(pa_state *a, const char *name, int length);   /* adds it if need be */
pa_u32 pa_hash(const char *name, int length);
void pa_set_symbol(pa_state *a, int start, int end, const pa_value *v, int kind);
void pa_emit(pa_state *a, const pa_u8 *data, pa_u32 length);    /* NULL for zeros */
void pa_emitted(pa_state *a);           /* after the last pa_emit() of a statement: check that the area allows it */
void pa_check_initialised(pa_state *a, int start, int end);
int pa_disp_size(pa_state *a, const pa_num *value, int forced, int known);
void pa_pack(pa_state *a, pa_sval *s, const pa_value *v);
void pa_unpack(const pa_sval *s, pa_value *v);

#endif
