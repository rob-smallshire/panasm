/* paexpr.c: expressions, and values with kinds. The rules are in docs/syntax.md. */
#include "paint.h"

/* --- parsing ------------------------------------------------------------------------------ */

static pa_node *node(pa_state *a, int type, int op, int start, int end, pa_node *left, pa_node *right)
{
    pa_node *n = pa_temp(a, sizeof *n);
    n->type = (pa_u8) type;
    n->op = (pa_u8) op;
    n->start = start;
    n->end = end;
    n->tok = 0;
    n->left = left;
    n->right = right;
    return n;
}

static int operator_at(pa_state *a)
{
    const pa_tok *t = pa_cur(a);
    if (t->kind == T_PUNCT && (t->word == '+' || t->word == '-' || t->word == '*' || t->word == '/'))
        return t->word;
    if (t->kind == T_IDENT && ((t->word >= W_AND && t->word <= W_XOR) || t->word == W_MOD || t->word == W_SHL
                               || t->word == W_SHR))
        return t->word;
    return 0;
}

static int additive(int op)
{
    return op == '+' || op == '-' || op == W_OR || op == W_XOR;
}

static pa_node *leaf(pa_state *a, int type)
{
    pa_node *n = node(a, type, 0, pa_cur(a)->start, pa_cur(a)->end, NULL, NULL);
    n->tok = a->pos++;
    return n;
}

static pa_node *parse_primary(pa_state *a)
{
    const pa_tok *t = pa_cur(a);
    pa_node *n;
    switch (t->kind) {
    case T_NUMBER: return leaf(a, N_NUM);
    case T_FLOAT: return leaf(a, N_FLT);
    case T_BITS: return leaf(a, N_BITS);
    case T_STRING: return leaf(a, N_STR);
    case T_IDENT:
        if (t->word && t->word <= W_TOS) {
            pa_err(a, t->start, t->end, "register %w cannot be used in an expression", t->word);
            pa_help(a, "a register can be an operand on its own, or a base: 4(R1)");
            pa_throw(a);
        }
        if (t->word) {
            pa_err(a, t->start, t->end, "'%t' is a reserved word and cannot be used in an expression", a->pos);
            pa_throw(a);
        }
        return leaf(a, N_SYM);
    }
    if (pa_at(a, '*'))
        return leaf(a, N_LOC);
    if (pa_at(a, '(')) {
        a->pos++;
        n = pa_parse_expr(a);
        n->end = pa_expect(a, ')', "to close the parenthesis");
        n->start = t->start;            /* so that messages underline the parentheses too */
        return n;
    }
    if (t->kind == T_END)
        pa_err(a, t->start, t->end, "expected an expression, found end of line");
    else
        pa_err(a, t->start, t->end, "expected an expression, found %T", a->pos);
    pa_throw(a);
    return NULL;
}

static pa_node *parse_unary(pa_state *a)
{
    const pa_tok *t = pa_cur(a), *size;
    pa_node *n;
    int c;
    if (pa_at(a, '-') || pa_at(a, '+') || (t->kind == T_IDENT && (t->word == W_COM || t->word == W_NOT))) {
        a->pos++;
        n = parse_unary(a);
        return node(a, N_UNARY, t->word, t->start, n->end, n, NULL);
    }
    n = parse_primary(a);
    size = pa_peek(a, 1);
    if (pa_at(a, ':') && size->kind == T_IDENT && size->end == size->start + 1) {
        c = UPPER(a->text[size->start]);
        if (c == 'B' || c == 'W' || c == 'D') {
            a->pos += 2;
            n = node(a, N_SIZED, c == 'B' ? 1 : c == 'W' ? 2 : 4, n->start, size->end, n, NULL);
        }
    }
    return n;
}

static pa_node *parse_term(pa_state *a)
{
    pa_node *left = parse_unary(a), *right;
    int op;
    while ((op = operator_at(a)) != 0 && !additive(op)) {
        a->pos++;
        right = parse_unary(a);
        left = node(a, N_BINARY, op, left->start, right->end, left, right);
    }
    return left;
}

pa_node *pa_parse_expr(pa_state *a)
{
    const pa_tok *t = pa_cur(a), *next = pa_peek(a, 1);
    pa_node *left, *right;
    int op;
    /* Most expressions are a single number or symbol. */
    if ((t->kind == T_NUMBER || (t->kind == T_IDENT && !t->word))
        && (next->kind == T_END || (next->kind == T_PUNCT && (next->word == '(' || next->word == ')'))))
        return leaf(a, t->kind == T_NUMBER ? N_NUM : N_SYM);
    left = parse_term(a);
    while ((op = operator_at(a)) != 0 && additive(op)) {
        a->pos++;
        right = parse_term(a);
        left = node(a, N_BINARY, op, left->start, right->end, left, right);
    }
    return left;
}

/* --- evaluation --------------------------------------------------------------------------- */

const pa_value pa_zero = {K_NUMBER, 1, 0, 0, 0, 0, 0, {0, 0}, {0, 0}};

void pa_setnum(pa_value *v, pa_i32 n)
{
    *v = pa_zero;
    v->num.lo = (pa_u32) n;
    v->num.hi = n < 0 ? -1 : 0;
}

void pa_setaddr(pa_value *v, pa_u32 address, int area)
{
    *v = pa_zero;
    v->kind = K_ADDRESS;
    v->area = (unsigned short) area;
    v->num.lo = address;
}

/* An operator in a message, in quotes. */
static void operator_error(pa_state *a, const pa_node *n, const char *what)
{
    if (n->op == '+' || n->op == '-' || n->op == '*' || n->op == '/')
        pa_err(a, n->start, n->end, "'%c' cannot %s", n->op, what);
    else
        pa_err(a, n->start, n->end, "'%w' cannot %s", n->op, what);
}

static void cannot_combine(pa_state *a, const pa_node *n, const pa_value *x, const pa_value *y, const char *note)
{
    operator_error(a, n, "combine ");
    /* The message is still open: what follows is added to it. */
    pa_helpmore(a, "%v and %v", x, y);
    if (note)
        pa_note(a, note);
    pa_throw(a);
}

static void division_by_zero(pa_state *a, const pa_node *n)
{
    pa_err(a, n->start, n->end, "division by zero");
    pa_throw(a);
}

static pa_u32 magnitude(const pa_num *n)        /* numbers have at most 32 bits and a sign */
{
    return n->hi < 0 ? 0 - n->lo : n->lo;
}

static pa_i32 arith(pa_state *a, const pa_node *n, const pa_num *x, const pa_num *y)
{
    pa_u32 q, p, m;
    switch (n->op) {
    case '+': return (pa_i32) (x->lo + y->lo);
    case '-': return (pa_i32) (x->lo - y->lo);
    case '*': return (pa_i32) (x->lo * y->lo);
    case '/':
    case W_MOD:
        if ((y->hi | y->lo) == 0)
            division_by_zero(a, n->right);
        p = magnitude(x);
        m = magnitude(y);
        q = p / m;
        if ((x->hi < 0) != (y->hi < 0))         /* round toward minus infinity, as GENIX does */
            q = 0 - q - (p % m != 0);
        return (pa_i32) (n->op == '/' ? q : x->lo - q * y->lo);
    case W_AND: return (pa_i32) (x->lo & y->lo);
    case W_OR: return (pa_i32) (x->lo | y->lo);
    case W_XOR: return (pa_i32) (x->lo ^ y->lo);
    }
    if (y->hi < 0) {
        pa_err(a, n->right->start, n->right->end, "negative shift count %n", y);
        pa_throw(a);
    }
    if (y->lo >= 32)
        return 0;
    return (pa_i32) (n->op == W_SHL ? x->lo << y->lo : x->lo >> y->lo);
}

static void unary(pa_state *a, const pa_node *n, pa_value *v)
{
    pa_eval(a, n->left, v);
    if (!v->known)
        return;
    if (v->kind == K_FLOAT && (n->op == '+' || n->op == '-')) {
        v->exact = 0;
        v->size = 0;
        v->inner.lo = 0;
        if (n->op == '-')
            v->num.hi = (pa_i32) ((pa_u32) v->num.hi ^ 0x80000000U);
        return;
    }
    if (v->kind != K_NUMBER) {
        operator_error(a, n, "be applied to ");
        pa_helpmore(a, "%v", v);
        if (v->kind == K_ADDRESS)
            pa_help(a, "only differences of addresses are numbers: (end - start)");
        pa_throw(a);
    }
    if (n->op == '-')
        pa_nset(&v->num, (pa_i32) (0 - v->num.lo));
    else if (n->op == W_COM)
        pa_nset(&v->num, (pa_i32) ~v->num.lo);
    else if (n->op == W_NOT)
        v->num.lo ^= 1;
}

static void float_binary(pa_state *a, const pa_node *n, pa_value *x, pa_value *y)
{
    pa_num bits;
    if ((x->kind != K_FLOAT && x->kind != K_NUMBER) || (y->kind != K_FLOAT && y->kind != K_NUMBER)
        || (n->op != '+' && n->op != '-' && n->op != '*' && n->op != '/'))
        cannot_combine(a, n, x, y, NULL);
    if (x->kind == K_NUMBER) {
        pa_finteger(&bits, &x->num);
        x->num = bits;
    }
    if (y->kind == K_NUMBER) {
        pa_finteger(&bits, &y->num);
        y->num = bits;
    }
    if (n->op == '/' && pa_fzero(&y->num))
        division_by_zero(a, n);
    pa_farith(&bits, n->op, &x->num, &y->num);
    pa_setnum(x, 0);
    x->kind = K_FLOAT;
    x->num = bits;
}

static void external_binary(pa_state *a, const pa_node *n, pa_value *x, pa_value *y, int size)
{
    pa_value result;
    const pa_value *v = NULL;
    if (x->kind == K_EXTERNAL && y->kind == K_EXTERNAL && n->op == '-' && x->area == y->area) {
        pa_nsub(&result.num, &x->num, &y->num);
        pa_setnum(x, 0);
        x->num = result.num;
        x->size = (pa_u8) size;
        return;
    }
    if (x->kind == K_EXTERNAL && y->kind == K_NUMBER && (n->op == '+' || n->op == '-'))
        v = x;
    else if (y->kind == K_EXTERNAL && x->kind == K_NUMBER && n->op == '+')
        v = y;
    if (!v)
        cannot_combine(a, n, x, y, "an imported symbol can have a number added or subtracted; the linker can do "
                                   "nothing else");
    if (a->imports[v->area].procedure) {
        operator_error(a, n, "be applied to ");
        pa_helpmore(a, "%v", v);
        pa_note(a, "a procedure is known by its descriptor, which has no offset");
        pa_throw(a);
    }
    result = *v;
    pa_nset(&result.num, arith(a, n, &x->num, &y->num));
    result.size = (pa_u8) size;
    *x = result;
}

static void address_binary(pa_state *a, const pa_node *n, pa_value *x, pa_value *y, int size)
{
    pa_num result;
    if (n->op == '+' && (x->kind == K_NUMBER || y->kind == K_NUMBER)
        && (x->kind == K_ADDRESS || y->kind == K_ADDRESS)) {
        pa_nadd(&result, &x->num, &y->num);
        x->area |= y->area;             /* a number's is 0 */
        x->kind = K_ADDRESS;
    } else if (n->op == '-' && x->kind == K_ADDRESS && y->kind == K_NUMBER) {
        pa_nsub(&result, &x->num, &y->num);
    } else if (n->op == '-' && x->kind == K_ADDRESS && y->kind == K_ADDRESS) {
        if (x->area != y->area) {
            pa_err(a, n->start, n->end, "the distance from %v to %v is not known until the program is linked", y, x);
            pa_note(a, "the linker places each area separately, and an object cannot hold a difference");
            pa_help(a, "only two addresses in the same area can be subtracted");
            pa_throw(a);
        }
        pa_nsub(&result, &x->num, &y->num);
        x->area = 0;
        x->kind = K_NUMBER;
    } else {
        cannot_combine(a, n, x, y, "an address can have a number added or subtracted, and two addresses can be "
                                   "subtracted to give a number");
        return;
    }
    x->num = result;
    x->size = (pa_u8) size;
}

static void based_binary(pa_state *a, const pa_node *n, pa_value *x, pa_value *y, int size)
{
    pa_num result;
    pa_value swap;
    if (x->kind == K_BASED && y->kind == K_BASED) {
        if (n->op == '-' && x->reg == y->reg && x->memrel == y->memrel && pa_ncmp(&x->inner, &y->inner) == 0) {
            pa_nsub(&result, &x->num, &y->num);
            pa_setnum(x, 0);
            x->num = result;
            x->size = (pa_u8) size;
            return;
        }
        operator_error(a, n, "combine two addressing modes");
        pa_note(a, "two modes with the same base can be subtracted to give a number");
        pa_throw(a);
    }
    if (x->kind == K_BASED && y->kind == K_NUMBER)
        pa_nset(&x->num, arith(a, n, &x->num, &y->num));
    else if (y->kind == K_BASED && x->kind == K_NUMBER
             && (n->op == '+' || n->op == '*' || n->op == W_AND || n->op == W_OR || n->op == W_XOR)) {
        pa_nset(&result, arith(a, n, &x->num, &y->num));
        swap = *y;
        *x = swap;
        x->num = result;
    } else
        cannot_combine(a, n, x, y, NULL);
    if (size)
        x->size = (pa_u8) size;
}

static void binary(pa_state *a, const pa_node *n, pa_value *x)
{
    pa_value y;
    int kind, size;
    pa_eval(a, n->left, x);
    pa_eval(a, n->right, &y);
    if (!x->known || !y.known) {
        kind = x->known ? x->kind : y.known ? y.kind : K_ADDRESS;
        if (x->kind == K_ADDRESS && y.kind == K_ADDRESS && n->op == '-')
            kind = K_NUMBER;
        pa_setnum(x, 0);
        x->kind = (pa_u8) kind;
        x->known = 0;
        return;
    }
    if (x->size && y.size && x->size != y.size) {
        pa_err(a, n->start, n->end, "conflicting length attributes in one expression");
        pa_throw(a);
    }
    size = x->size ? x->size : y.size;
    if (x->kind == K_FLOAT || y.kind == K_FLOAT)
        float_binary(a, n, x, &y);
    else if (x->kind == K_NUMBER && y.kind == K_NUMBER) {
        pa_setnum(x, arith(a, n, &x->num, &y.num));
        x->size = (pa_u8) size;
    } else if (x->kind == K_EXTERNAL || y.kind == K_EXTERNAL)
        external_binary(a, n, x, &y, size);
    else if (x->kind == K_ADDRESS || y.kind == K_ADDRESS)
        address_binary(a, n, x, &y, size);
    else if (x->kind == K_BASED || y.kind == K_BASED)
        based_binary(a, n, x, &y, size);
    else
        cannot_combine(a, n, x, &y, NULL);
}

/* A character constant as a number: its memory image is the characters in order. */
static void string_number(pa_state *a, const pa_node *n, pa_value *v)
{
    const pa_tok *t = &a->toks[n->tok];
    char *text = pa_temp(a, (size_t) (t->end - t->start));
    int length = pa_decode(a, t, text);
    pa_u32 value = 0;
    if (!length) {
        pa_err(a, n->start, n->end, "empty character constant");
        pa_throw(a);
    }
    if (length > 4) {
        pa_err(a, n->start, n->end, "a character constant used as a number has at most 4 characters, not %d", length);
        pa_help(a, "to store a string, use .byte 'text'");
        pa_throw(a);
    }
    while (length--)
        value = value << 8 | (unsigned char) text[length];
    pa_setnum(v, 0);
    v->num.lo = value;
}

static void bit_pattern(pa_state *a, const pa_tok *t, pa_value *v)
{
    int i, c;
    v->exact = UPPER(a->text[t->start]) == 'F' ? 4 : 8;
    for (i = t->start + 2; i < t->end; i++) {
        c = UPPER(a->text[i]);
        if (c == '_')
            continue;
        v->num.hi = (pa_i32) ((pa_u32) v->num.hi << 4 | v->num.lo >> 28);
        v->num.lo = v->num.lo << 4 | (pa_u32) (c <= '9' ? c - '0' : c - 'A' + 10);
    }
    if (v->exact == 4) {
        v->inner.lo = v->num.lo;
        pa_fdouble(&v->num, v->inner.lo);
    }
}

void pa_eval(pa_state *a, const pa_node *n, pa_value *v)
{
    const pa_tok *t = &a->toks[n->tok];
    switch (n->type) {
    case N_NUM:
        *v = pa_zero;
        v->num.lo = t->value;
        v->num.hi = t->negative ? -1 : 0;
        break;
    case N_FLT:
    case N_BITS:
        pa_setnum(v, 0);
        v->kind = K_FLOAT;
        if (n->type == N_FLT)
            pa_fdecimal(&v->num, a->text + t->start, t->end - t->start);
        else
            bit_pattern(a, t, v);
        break;
    case N_STR:
        string_number(a, n, v);
        break;
    case N_SYM:
        pa_lookup(a, a->text + t->start, t->end - t->start, n->start, n->end, v);
        break;
    case N_LOC:
        a->varies = 1;
        pa_setaddr(v, a->here, a->area);
        break;
    case N_SIZED:
        pa_eval(a, n->left, v);
        if (v->kind == K_FLOAT || v->kind == K_REG) {
            pa_err(a, n->start, n->end, "a length attribute cannot apply to %v", v);
            pa_throw(a);
        }
        v->size = n->op;
        break;
    case N_UNARY:
        unary(a, n, v);
        break;
    default:
        binary(a, n, v);
    }
}
