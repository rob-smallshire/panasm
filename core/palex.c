/* palex.c: split a line into tokens. The rules are in docs/syntax.md. */
#include "paint.h"

const char pa_words[W_COUNT][8] = {
    "", "R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "F0", "F1", "F2", "F3", "F4", "F5", "F6", "F7",
    "FP", "SP", "SB", "PC", "TOS", "EXT", "UPSR", "US", "PSR", "INTBASE", "MOD", "DCR", "BPC", "DSR",
    "CAR", "USP", "CFG", "BPR0", "BPR1", "PF0", "PF1", "SC", "MSR", "BCNT", "PTB0", "PTB1", "EIA",
    "MCR", "TEAR", "IVAR0", "IVAR1", "BAR", "BMR", "BDR", "BEAR",
    "AND", "OR", "XOR", "NOT", "COM", "SHL", "SHR"
};

static int digit_of(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c = UPPER(c);
    return c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
}

/* The character at a column, or 0 past the end of the line. */
#define at(a, pos) ((pos) < (a)->text_length ? (unsigned char) (a)->text[pos] : 0)

/* Reserved words are chained by their first letters. */
static pa_u8 first_word[26], next_word[W_COUNT];

void pa_start_words(void)
{
    int i, letter;
    memset(first_word, 0, sizeof first_word);
    for (i = W_COUNT - 1; i > W_NONE; i--) {
        letter = pa_words[i][0] - 'A';
        next_word[i] = first_word[letter];
        first_word[letter] = (pa_u8) i;
    }
}

static int word_of(const char *text, int length)
{
    int i, second, letter = UPPER(text[0]);
    if (length < 2 || length > 7 || letter < 'A' || letter > 'Z')
        return W_NONE;
    second = UPPER(text[1]);
    for (i = first_word[letter - 'A']; i; i = next_word[i])
        if (pa_words[i][1] == second && !pa_words[i][length] && pa_words[i][length - 1]
            && (length == 2 || pa_samei(text, length, pa_words[i], length)))
            return i;
    return W_NONE;
}

static pa_tok *add(pa_state *a, int kind, int start, int end)
{
    pa_tok *t;
    if (a->ntoks == a->toks_room)
        pa_grow(a, (void **) &a->toks, &a->toks_room, a->ntoks + 1, sizeof *a->toks);
    t = &a->toks[a->ntoks++];
    t->kind = (pa_u8) kind;
    t->word = t->negative = 0;
    t->start = start;
    t->end = end;
    t->value = 0;
    return t;
}

int pa_tokis(pa_state *a, const pa_tok *t, const char *word)
{
    return t->kind == T_IDENT && pa_samei(a->text + t->start, t->end - t->start, word, (int) strlen(word));
}

/* Digits from `digits` to `end`. `what` with `letter` names the constant in messages. Returns 0 if the
 * value is over 32 bits. */
static int parse_digits(pa_state *a, int digits, int end, pa_u32 radix, int start, const char *what, int letter,
                        pa_u32 *value)
{
    pa_u32 result = 0;
    int i, c, d, count = 0, bad = 0, fits = 1, misplaced;
    misplaced = at(a, digits) == '_' || at(a, end - 1) == '_';
    for (i = digits; i < end; i++) {
        c = at(a, i);
        if (c == '_') {
            if (i > digits && at(a, i - 1) == '_')
                misplaced = 1;
            continue;
        }
        count++;
        d = digit_of(c);
        if (d >= (int) radix) {
            if (!bad)
                bad = UPPER(c);
            continue;
        }
        if (result > (0xFFFFFFFFU - (pa_u32) d) / radix)
            fits = 0;
        result = result * radix + (pa_u32) d;
    }
    if (!count) {
        pa_err(a, start, end, what, letter);
        pa_helpmore(a, " has no digits");
        pa_label(a, "expected digits after the prefix");
        pa_throw(a);
    }
    if (misplaced) {
        pa_err(a, start, end, "misplaced '_' in a number");
        pa_label(a, "'_' may only separate digits");
        pa_throw(a);
    }
    if (bad) {
        pa_err(a, start, end, "invalid digit '%c' in ", bad);
        pa_helpmore(a, what, letter);
        pa_label(a, "not a base-%u digit", radix);
        if (radix == 10)
            pa_help(a, "hexadecimal constants are written H'1F (or 0x1F)");
        pa_throw(a);
    }
    *value = result;
    return fits;
}

static void too_big(pa_state *a, int start, int end)
{
    pa_err(a, start, end, "constant does not fit in 32 bits");
    pa_throw(a);
}

static int number_end(pa_state *a, int pos)
{
    int c;
    while ((c = at(a, pos)) != 0 && CLASS(c) & C_WORD && c != '.' && c != '%')
        pos++;
    return pos;
}

/* H'1F, F'3F800000 and the like: a letter, then a quote. Returns the end, or 0 if this isn't one. */
static int prefixed(pa_state *a, int start)
{
    int letter = UPPER(at(a, start)), end, i, ndigits, length;
    pa_u32 radix, value;
    pa_tok *t;
    if (start > 0 && CLASS(at(a, start - 1)) & C_WORD)
        return 0;
    switch (letter) {
    case 'H': case 'X': case 'F': case 'L': radix = 16; break;
    case 'B': radix = 2; break;
    case 'O': case 'Q': radix = 8; break;
    case 'D': radix = 10; break;
    default: return 0;
    }
    end = number_end(a, start + 2);
    if (letter == 'F' || letter == 'L') {
        length = letter == 'F' ? 4 : 8;
        parse_digits(a, start + 2, end, 16, start, "%c' float pattern", letter, &value);
        for (ndigits = 0, i = start + 2; i < end; i++)
            ndigits += at(a, i) != '_';
        if (ndigits != 2 * length) {
            pa_err(a, start, end, "%c' needs exactly %d hex digits, not %d", letter, 2 * length, ndigits);
            pa_help(a, "F' gives a 32-bit float's bit pattern, L' a 64-bit one's");
            pa_throw(a);
        }
        add(a, T_BITS, start, end);
        return end;
    }
    if (!parse_digits(a, start + 2, end, radix, start, "%c' constant", letter, &value))
        too_big(a, start, end);
    t = add(a, T_NUMBER, start, end);
    t->value = value;
    t->negative = radix != 10 && value >> 31;   /* a 32-bit pattern: H'FFFFFFFF is -1 */
    return end;
}

static int skip_digits(pa_state *a, int pos)
{
    while (CLASS(at(a, pos)) == C_DIGIT)
        pos++;
    return pos;
}

/* The end of an exponent at `pos`, or `pos` if there is none. */
static int exponent(pa_state *a, int pos)
{
    int p = pos + 1;
    if (UPPER(at(a, pos)) != 'E')
        return pos;
    if (at(a, p) == '+' || at(a, p) == '-')
        p++;
    return CLASS(at(a, p)) == C_DIGIT ? skip_digits(a, p) : pos;
}

static int skip_grouped(pa_state *a, int pos)
{
    while (CLASS(at(a, pos)) == C_DIGIT || at(a, pos) == '_')
        pos++;
    return pos;
}

static int number(pa_state *a, int start)
{
    int letter = UPPER(at(a, start + 1)), end, whole;
    pa_u32 radix, value;
    pa_tok *t;
    if (at(a, start) == '0' && (letter == 'X' || letter == 'B' || letter == 'O')) {
        radix = letter == 'X' ? 16 : letter == 'B' ? 2 : 8;
        end = number_end(a, start + 2);
        if (!parse_digits(a, start + 2, end, radix, start, "0%c constant", letter - 'A' + 'a', &value))
            too_big(a, start, end);
        t = add(a, T_NUMBER, start, end);
        t->value = value;
        t->negative = value >> 31 != 0;
        return end;
    }
    /* Most numbers are short and plain. */
    value = 0;
    for (end = start; end < start + 9 && CLASS(at(a, end)) == C_DIGIT; end++)
        value = value * 10 + (pa_u32) (at(a, end) - '0');
    if (!(CLASS(at(a, end)) & C_WORD)) {
        add(a, T_NUMBER, start, end)->value = value;
        return end;
    }
    whole = skip_grouped(a, start);
    if (at(a, whole) == '.' && CLASS(at(a, whole + 1)) == C_DIGIT) {
        end = exponent(a, skip_grouped(a, whole + 1));
        add(a, T_FLOAT, start, end);
        return end;
    }
    end = exponent(a, whole);
    if (end > whole) {
        add(a, T_FLOAT, start, end);
        return end;
    }
    end = number_end(a, start);
    if (!parse_digits(a, start, end, 10, start, "decimal constant", 0, &value))
        too_big(a, start, end);
    add(a, T_NUMBER, start, end)->value = value;
    return end;
}

static int string(pa_state *a, int start)
{
    int quote = at(a, start), pos = start + 1;
    for (;;) {
        if (pos >= a->text_length) {
            pa_err(a, start, a->text_length, "unterminated character constant");
            pa_label(a, "no closing %c", quote);
            pa_help(a, "a %c inside the constant is written twice: %c%c", quote, quote, quote);
            pa_throw(a);
        }
        if (at(a, pos) == quote) {
            if (at(a, pos + 1) != quote)
                break;
            pos++;
        }
        pos++;
    }
    add(a, T_STRING, start, pos + 1);
    return pos + 1;
}

int pa_decode(pa_state *a, const pa_tok *t, char *out)
{
    char quote = a->text[t->start];
    int pos, length = 0;
    for (pos = t->start + 1; pos < t->end - 1; pos++) {
        if (a->text[pos] == quote)
            pos++;
        out[length++] = a->text[pos];
    }
    return length;
}

/* .import name = 'external name' and its like are the only directives with an = in them. */
static int takes_alias(pa_state *a)
{
    int i;
    for (i = 0; i < a->ntoks; i++)
        if (pa_tokis(a, &a->toks[i], ".import") || pa_tokis(a, &a->toks[i], ".importp")
            || pa_tokis(a, &a->toks[i], ".export") || pa_tokis(a, &a->toks[i], ".exportp")
            || pa_tokis(a, &a->toks[i], ".comm"))
            return 1;
    return 0;
}

static void unexpected(pa_state *a, int pos)
{
    int c = at(a, pos);
    pa_err(a, pos, pos + 1, "unexpected character '%c'", c);
    if (c == '#')
        pa_help(a, "comments start with ';'. An immediate needs no prefix: write MOVD 5, R0");
    else if (c == '$')
        pa_help(a, "the location counter is '*'; an immediate needs no prefix");
    else if (c == '=')
        pa_help(a, "an immediate needs no prefix in National's syntax: write MOVD 5, R0 (Acorn's "
                   "assembler wrote =5); a symbol is bound with name: .equ value");
    else if (c == '&')
        pa_help(a, "hexadecimal constants are written H'1F (or 0x1F); bitwise AND is the word AND");
    else if (c && strchr("|^~<>!", c))
        pa_help(a, "operators are written as words: AND, OR, XOR, COM, NOT, SHL, SHR, MOD");
    pa_throw(a);
}

void pa_tokenize(pa_state *a)
{
    const char *text = a->text, *p = text, *limit = text + a->text_length, *q;
    int class, c, start;
    a->ntoks = 0;
    while (p < limit) {
        class = CLASS(*p);
        if (class & C_SPACE) {
            p++;
            continue;
        }
        start = (int) (p - text);
        if (class & C_START) {
            for (q = p + 1; q < limit && CLASS(*q) & C_WORD; q++)
                ;
            if (q == p + 1 && q < limit && *q == '\'' && (c = prefixed(a, start)) != 0) {
                p = text + c;
                continue;
            }
            c = (int) (q - p);
            add(a, T_IDENT, start, start + c)->word = (pa_u8) (c > 1 && c < 8 ? word_of(p, c) : W_NONE);
            p = q;
            continue;
        }
        if (class & C_DIGIT) {
            p = text + number(a, start);
            continue;
        }
        c = (unsigned char) *p;
        if (c == ';')
            break;
        if (c == '\'' || c == '"')
            p = text + string(a, start);
        else if (c == ':' && at(a, start + 1) == ':') {
            add(a, T_PUNCT, start, start + 2)->word = P_COLONS;
            p += 2;
        } else if (c && (strchr(",()[]:+-*/@", c) || (c == '=' && takes_alias(a)))) {
            add(a, T_PUNCT, start, start + 1)->word = (pa_u8) c;
            p++;
        } else
            unexpected(a, start);
    }
    add(a, T_END, a->text_length, a->text_length + 1);
}
