/* papars.c: statements and operands.
 *
 * What a bare expression means (an immediate, an address, a register alias...) is decided when it is
 * evaluated, because a symbol's kind may not be known until its definition is reached.
 */
#include "paint.h"

/* --- the cursor --------------------------------------------------------------------------- */

void pa_cursor(pa_state *a, int first, int limit)
{
    a->pos = first;
    a->limit = limit;
    a->end.kind = T_END;                /* just after the last token, whatever spaces follow it */
    a->end.word = 0;
    a->end.start = limit ? a->toks[limit - 1].end : 0;
    a->end.end = a->end.start + 1;
}

pa_tok *pa_next(pa_state *a)
{
    return a->pos < a->limit ? &a->toks[a->pos++] : &a->end;
}

int pa_expect(pa_state *a, int punct, const char *context)
{
    pa_tok *t = pa_cur(a);
    if (!pa_isp(t, punct)) {
        pa_err(a, t->start, t->end, "expected '%c' %s, found %T", punct, context, pa_curtok(a));
        pa_throw(a);
    }
    a->pos++;
    return t->end;
}

/* --- statements --------------------------------------------------------------------------- */

void pa_check_symbol(pa_state *a, int tok)
{
    const pa_tok *t = &a->toks[tok];
    int w = t->kind == T_IDENT ? t->word : W_NONE;
    if (w == W_NONE)
        return;
    pa_err(a, t->start, t->end, "'%t' is %s and cannot be used as a symbol", tok,
           w <= W_TOS || (w >= W_UPSR && w <= W_CFG && w != W_US) ? "a register name" : "a reserved word");
    pa_throw(a);
}

static void split(pa_state *a)
{
    int first = a->pos, last = a->ntoks - 1, start = first, depth = 0, i;
    const pa_tok *t;
    a->ngroups = 0;
    if (first == last)
        return;
    for (i = first; i <= last; i++) {
        t = &a->toks[i];
        if (t->kind == T_PUNCT) {
            if (t->word == '(' || t->word == '[')
                depth++;
            else if (t->word == ')' || t->word == ']')
                depth--;
            if (t->word != ',' || depth)
                continue;
        } else if (i < last)
            continue;
        if (i == start) {
            pa_err(a, t->start, t->end, "empty operand");
            pa_label(a, i < last ? "expected an operand before this comma"
                                 : "expected an operand after the last comma");
            pa_throw(a);
        }
        if (a->groups_room < 2 * (a->ngroups + 1))
            pa_grow(a, (void **) &a->groups, &a->groups_room, 2 * (a->ngroups + 1), sizeof(int));
        a->groups[2 * a->ngroups] = start;
        a->groups[2 * a->ngroups++ + 1] = i;
        start = i + 1;
    }
}

int pa_parse_line(pa_state *a)
{
    const pa_tok *t, *name;
    char *upper;
    int i, length;
    pa_tokenize(a);
    pa_cursor(a, 0, a->ntoks - 1);
    a->end = a->toks[a->ntoks - 1];
    a->label_first = a->label_count = 0;
    a->op = -1;
    a->op_name = "";
    a->ngroups = 0;
    while (pa_cur(a)->kind == T_IDENT && (pa_isp(pa_peek(a, 1), ':') || pa_isp(pa_peek(a, 1), P_COLONS))) {
        name = pa_cur(a);
        a->pos += 2;
        if (a->toks[a->pos - 1].word == ':' && pa_at(a, '-')) {
            pa_err(a, name->start, pa_cur(a)->end, "the ':-' label form (export and import) is not supported");
            pa_help(a, "panasm produces flat binaries without a link table; use ':' or '::'");
            pa_throw(a);
        }
        pa_check_symbol(a, a->pos - 2);
        a->label_count++;
    }
    t = pa_cur(a);
    if (t->kind == T_IDENT) {
        a->op = a->pos++;
        length = t->end - t->start;
        upper = pa_temp(a, (size_t) length + 1);
        for (i = 0; i < length; i++)
            upper[i] = (char) UPPER(a->text[t->start + i]);
        upper[length] = 0;
        a->op_name = upper;
        split(a);
    } else if (t->kind != T_END) {
        pa_err(a, t->start, t->end, "expected a label, mnemonic or directive, found %T", pa_curtok(a));
        pa_throw(a);
    }
    return a->label_count || a->op >= 0;
}

int pa_ops_start(pa_state *a)
{
    return a->toks[a->ngroups ? a->groups[0] : a->op].start;
}

int pa_ops_end(pa_state *a)
{
    return a->toks[a->ngroups ? a->groups[2 * a->ngroups - 1] - 1 : a->op].end;
}

/* --- operands ----------------------------------------------------------------------------- */

static int is_base(int w)               /* R0-R7, FP, SP, SB or PC */
{
    return (w >= W_R0 && w <= W_R7) || (w >= W_FP && w <= W_PC);
}

static int is_frame(int w)
{
    return w == W_FP || w == W_SP || w == W_SB;
}

static pa_opnd *operand(pa_state *a, int type, int start, int end)
{
    static const pa_opnd none;
    pa_opnd *o = pa_temp(a, sizeof *o);
    *o = none;
    o->type = (pa_u8) type;
    o->start = start;
    o->end = end;
    return o;
}

static pa_opnd *parse_list(pa_state *a)
{
    int start = pa_next(a)->start, first = a->pos, last;
    pa_opnd *o;
    if (!pa_at(a, ']'))
        for (;;) {
            if (pa_cur(a)->kind != T_IDENT) {
                pa_err(a, pa_cur(a)->start, pa_cur(a)->end, "expected a name in the list, found %T", pa_curtok(a));
                pa_throw(a);
            }
            a->pos++;
            if (!pa_at(a, ','))
                break;
            a->pos++;
        }
    last = a->pos;
    o = operand(a, O_LIST, start, pa_expect(a, ']', "to close the list"));
    o->tok = first;
    o->tok_end = last;
    return o;
}

static pa_opnd *parse_index(pa_state *a, pa_opnd *base)
{
    static const char how[] = "scaled indexing is written base[Rn:B], with scale B, W, D or Q";
    const pa_tok *t;
    pa_opnd *o;
    int reg, scale = 0;
    a->pos++;
    t = pa_cur(a);
    if (t->kind != T_IDENT) {
        pa_err(a, t->start, t->end, "expected an index register, found %T", pa_curtok(a));
        pa_help(a, how);
        pa_throw(a);
    }
    reg = a->pos++;
    t = pa_cur(a);
    if (!pa_at(a, ':')) {
        pa_err(a, t->start, t->end, "expected ':' and a scale after the index register");
        pa_help(a, how);
        pa_throw(a);
    }
    a->pos++;
    t = pa_cur(a);
    if (t->kind == T_IDENT && t->end == t->start + 1)
        scale = UPPER(a->text[t->start]);
    if (scale != 'B' && scale != 'W' && scale != 'D' && scale != 'Q') {
        pa_err(a, t->start, t->end, "expected a scale B, W, D or Q, found %T", pa_curtok(a));
        pa_throw(a);
    }
    a->pos++;
    o = operand(a, O_INDEXED, base->start, pa_expect(a, ']', "to close the index"));
    o->base = base;
    o->tok = reg;
    o->scale = (char) scale;
    return o;
}

static int frame_register(pa_state *a, const char *help)
{
    const pa_tok *t = pa_cur(a);
    if (t->kind != T_IDENT || !is_frame(t->word)) {
        pa_err(a, t->start, t->end, "memory-relative addressing needs FP, SP or SB, not %T", pa_curtok(a));
        if (help)
            pa_help(a, help);
        pa_throw(a);
    }
    a->pos++;
    return t->word;
}

static pa_opnd *memrel(pa_state *a, int start, int end, pa_node *outer, pa_node *inner, int base)
{
    pa_opnd *o = operand(a, O_MEMREL, start, end);
    o->a = inner;
    o->b = outer;
    o->reg = (pa_u8) base;
    return o;
}

/* After a displacement, at '(': (Rn), (FP), (symbol), or (disp1(FP)). */
static pa_opnd *parse_parens(pa_state *a, pa_node *disp)
{
    const pa_tok *t;
    pa_node *inner;
    pa_opnd *o;
    int base, start = disp->start;
    a->pos++;
    t = pa_cur(a);
    if (t->kind == T_IDENT && is_base(t->word)) {
        a->pos++;
        o = operand(a, O_REL, start, pa_expect(a, ')', "after the base register"));
        o->a = disp;
        o->reg = t->word;
        return o;
    }
    if (t->kind == T_IDENT && t->word >= W_F0 && t->word <= W_F7) {
        pa_err(a, t->start, t->end, "%w cannot be a base register", t->word);
        pa_help(a, "register-relative addressing uses R0-R7");
        pa_throw(a);
    }
    if (t->kind == T_IDENT && t->word == W_TOS) {
        pa_err(a, t->start, t->end, "TOS cannot be a base register");
        pa_help(a, "write 0(SP) for the top of the stack's address");
        pa_throw(a);
    }
    inner = pa_parse_expr(a);
    if (pa_at(a, ')')) {
        o = operand(a, O_SYMBASE, start, pa_next(a)->end);
        o->a = disp;
        o->b = inner;
        return o;
    }
    if (pa_at(a, '(')) {
        a->pos++;
        base = frame_register(a, "the forms are disp2(disp1(FP)), disp2(disp1(SP)) and disp2(disp1(SB))");
        pa_expect(a, ')', "after the base register");
        return memrel(a, start, pa_expect(a, ')', "to close the memory-relative operand"), disp, inner, base);
    }
    t = pa_cur(a);
    pa_err(a, t->start, t->end, "expected ')' or a base register, found %T", pa_curtok(a));
    pa_throw(a);
    return NULL;
}

/* (disp1(FP)), with no outer displacement. NULL, with the cursor where it was, if this isn't one. */
static pa_opnd *try_memrel(pa_state *a)
{
    jmp_buf here, *outer = a->fail;
    pa_opnd *volatile result = NULL;
    int saved = a->pos;
    pa_node *inner;
    int base, start = pa_cur(a)->start;
    a->quiet++;
    a->fail = &here;
    if (setjmp(here) == 0) {
        a->pos++;
        inner = pa_parse_expr(a);
        if (pa_at(a, '(')) {
            a->pos++;
            base = frame_register(a, NULL);
            pa_expect(a, ')', "after the base register");
            result = memrel(a, start, pa_expect(a, ')', "to close the memory-relative operand"), NULL, inner, base);
        }
    }
    a->fail = outer;
    a->quiet--;
    if (!result)
        a->pos = saved;
    return result;
}

static pa_opnd *parse_base(pa_state *a)
{
    const pa_tok *t = pa_cur(a), *next = pa_peek(a, 1), *sign;
    int ends = next->kind == T_END || pa_isp(next, '['), w = t->kind == T_IDENT ? t->word : W_NONE;
    pa_opnd *o;
    pa_node *n, *minus;
    if (w && ends && w != W_EXT && w != W_COM && w != W_NOT) {
        o = operand(a, w <= W_F7 ? O_REG : w == W_TOS ? O_TOS : O_WORD, t->start, t->end);
        o->reg = (pa_u8) w;
        a->pos++;
        return o;
    }
    if (pa_isp(t, '@')) {
        a->pos++;
        n = pa_parse_expr(a);
        o = operand(a, O_ABS, t->start, n->end);
        o->a = n;
        return o;
    }
    if (w == W_EXT && pa_isp(next, '(')) {
        a->pos += 2;
        n = pa_parse_expr(a);
        o = operand(a, O_EXT, t->start, pa_expect(a, ')', "after the link table index"));
        o->a = n;
        if (pa_at(a, '+') || pa_at(a, '-')) {
            sign = pa_next(a);
            n = pa_parse_expr(a);
            if (sign->word == '-') {
                minus = pa_temp(a, sizeof *minus);
                memset(minus, 0, sizeof *minus);
                minus->type = N_UNARY;
                minus->op = '-';
                minus->start = sign->start;
                minus->end = n->end;
                minus->left = n;
                n = minus;
            }
            o->b = n;
            o->end = n->end;
        }
        return o;
    }
    if (pa_isp(t, '(')) {
        if (next->kind == T_IDENT && is_base(next->word) && pa_isp(pa_peek(a, 2), ')')) {
            o = operand(a, O_REL, t->start, pa_peek(a, 2)->end);
            o->reg = next->word;
            a->pos += 3;
            return o;
        }
        if ((o = try_memrel(a)) != NULL)
            return o;
    }
    n = pa_parse_expr(a);
    if (pa_at(a, '('))
        return parse_parens(a, n);
    o = operand(a, O_EXPR, n->start, n->end);
    o->a = n;
    return o;
}

pa_opnd *pa_parse_operand(pa_state *a, int group)
{
    pa_opnd *o;
    const pa_tok *t;
    pa_cursor(a, a->groups[2 * group], a->groups[2 * group + 1]);
    if (pa_at(a, '['))
        o = parse_list(a);
    else {
        o = parse_base(a);
        if (pa_at(a, '['))
            o = parse_index(a, o);
    }
    t = pa_cur(a);
    if (t->kind != T_END) {
        pa_err(a, t->start, t->end, "unexpected %T in operand", pa_curtok(a));
        pa_label(a, "the operand should end before this");
        if (pa_isp(t, '(') || pa_isp(t, '['))
            pa_help(a, "an operand has at most one base in parentheses and one index in brackets");
        pa_throw(a);
    }
    return o;
}
