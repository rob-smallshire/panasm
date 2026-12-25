/* paflt.c: floating-point constants, in integer arithmetic.
 *
 * Every result is correctly rounded, so it is the same on every machine, whatever its floating-point unit
 * and library do. A value is worked out as an exact fraction of large integers, and rounded once.
 */
#include "paint.h"

#define LIMBS 280               /* of 16 bits: enough for 10^1140 */
#define MAX_DIGITS 800          /* more can't change a double's rounding, but for whether the rest is 0 */

typedef struct { int n; unsigned short d[LIMBS]; } big;         /* least significant limb first */

static big num, den;            /* static, because Panos's stack is small */

static void big_set(big *b, pa_u32 hi, pa_u32 lo)
{
    b->d[0] = (unsigned short) (lo & 0xFFFF);
    b->d[1] = (unsigned short) (lo >> 16);
    b->d[2] = (unsigned short) (hi & 0xFFFF);
    b->d[3] = (unsigned short) (hi >> 16);
    for (b->n = 4; b->n > 0 && b->d[b->n - 1] == 0; b->n--)
        ;
}

static void big_muladd(big *b, pa_u32 factor, pa_u32 carry)
{
    int i;
    for (i = 0; i < b->n; i++) {
        carry += b->d[i] * factor;
        b->d[i] = (unsigned short) (carry & 0xFFFF);
        carry >>= 16;
    }
    if (carry)
        b->d[b->n++] = (unsigned short) carry;
}

static void big_shift(big *b, int bits)
{
    int limbs = bits / 16, i;
    if (b->n == 0)
        return;
    big_muladd(b, (pa_u32) 1 << bits % 16, 0);
    if (limbs == 0)
        return;
    for (i = b->n - 1; i >= 0; i--)
        b->d[i + limbs] = b->d[i];
    for (i = 0; i < limbs; i++)
        b->d[i] = 0;
    b->n += limbs;
}

static int big_bits(const big *b)
{
    int bits = b->n * 16;
    unsigned top;
    if (b->n == 0)
        return 0;
    for (top = b->d[b->n - 1]; !(top & 0x8000); top <<= 1)
        bits--;
    return bits;
}

static int big_compare(const big *a, const big *b)
{
    int i;
    if (a->n != b->n)
        return a->n < b->n ? -1 : 1;
    for (i = a->n - 1; i >= 0; i--)
        if (a->d[i] != b->d[i])
            return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}

/* a -= b, where a >= b. */
static void big_subtract(big *a, const big *b)
{
    pa_u32 borrow = 0, x;
    int i;
    for (i = 0; i < a->n; i++) {
        x = (pa_u32) a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
        a->d[i] = (unsigned short) (x & 0xFFFF);
        borrow = x >> 31;
    }
    while (a->n > 0 && a->d[a->n - 1] == 0)
        a->n--;
}

static void big_add(big *a, const big *b)
{
    pa_u32 carry = 0;
    int i;
    for (i = 0; i < b->n || carry; i++) {
        if (i >= a->n)
            a->d[a->n++] = 0;
        carry += (pa_u32) a->d[i] + (i < b->n ? b->d[i] : 0);
        a->d[i] = (unsigned short) (carry & 0xFFFF);
        carry >>= 16;
    }
}

/* Round num/den * 2^scale to a double. `rest` says that num was cut short, and is really a little more. */
static void rounded(pa_num *r, int negative, int scale, int rest)
{
    pa_u32 hi = 0, lo = 0;
    int shift, exponent, precision, i, half;
    r->hi = negative ? (pa_i32) 0x80000000U : 0;
    r->lo = 0;
    if (num.n == 0)
        return;
    shift = big_bits(&den) - big_bits(&num);    /* makes the fraction from 1/2 to 2 */
    big_shift(shift > 0 ? &num : &den, shift > 0 ? shift : -shift);
    if (big_compare(&num, &den) < 0) {          /* and now from 1 to 2 */
        big_shift(&num, 1);
        shift++;
    }
    exponent = scale - shift;
    precision = exponent < -1022 ? exponent + 1075 : 53;
    if (exponent > 1023) {
        r->hi = (pa_i32) ((pa_u32) r->hi | 0x7FF00000U);
        return;
    }
    if (precision < 0)
        return;
    for (i = 0; i < precision; i++) {
        hi = hi << 1 | lo >> 31;
        lo <<= 1;
        if (big_compare(&num, &den) >= 0) {
            big_subtract(&num, &den);
            lo |= 1;
        }
        big_shift(&num, 1);
    }
    half = big_compare(&num, &den);             /* what is left, against half of the last place */
    if (half > 0 || (half == 0 && (rest || lo & 1)))
        if (++lo == 0)
            hi++;
    /* Adding the leading 1 of a normal number to its exponent field, and any carry with it. */
    if (precision == 53)
        hi += (pa_u32) (exponent + 1022) << 20;
    r->hi = (pa_i32) ((pa_u32) r->hi | hi);
    r->lo = lo;
}

void pa_fdecimal(pa_num *r, const char *text, int length)
{
    int i, point = 0, scale = 0, digits = 0, exponent = 0, minus = 0, rest = 0, magnitude;
    big_set(&num, 0, 0);
    big_set(&den, 0, 1);
    for (i = 0; i < length && text[i] != 'E' && text[i] != 'e'; i++) {
        if (text[i] == '.')
            point = 1;
        else if (text[i] != '_') {
            if (digits < MAX_DIGITS) {
                big_muladd(&num, 10, (pa_u32) (text[i] - '0'));
                digits += num.n > 0;
                scale -= point;
            } else {
                rest |= text[i] != '0';
                scale += !point;
            }
        }
    }
    for (i++; i < length; i++)
        if (text[i] == '-')
            minus = 1;
        else if (text[i] != '+' && exponent < 100000)
            exponent = exponent * 10 + (text[i] - '0');
    scale += minus ? -exponent : exponent;
    magnitude = digits + scale;                 /* the value is below 10^magnitude */
    if (num.n && magnitude > 310) {
        r->hi = 0x7FF00000;
        r->lo = 0;
        return;
    }
    if (magnitude < -330)
        num.n = 0;
    else
        for (; scale > 0; scale--)
            big_muladd(&num, 10, 0);
    if (num.n)
        for (; scale < 0; scale++)
            big_muladd(&den, 10, 0);
    rounded(r, 0, 0, rest);
}

void pa_finteger(pa_num *r, const pa_num *n)
{
    pa_u32 hi = (pa_u32) n->hi, lo = n->lo;
    int negative = n->hi < 0;
    if (negative) {
        lo = 0 - lo;
        hi = ~hi + (lo == 0);
    }
    big_set(&num, hi, lo);
    big_set(&den, 0, 1);
    rounded(r, negative, 0, 0);
}

int pa_fzero(const pa_num *a)
{
    return ((pa_u32) a->hi << 1 | a->lo) == 0;
}

static int special(const pa_num *a)             /* 1 for an infinity, 2 for a NaN */
{
    if (((pa_u32) a->hi & 0x7FF00000U) != 0x7FF00000U)
        return 0;
    return ((pa_u32) a->hi & 0xFFFFFU) | a->lo ? 2 : 1;
}

/* The integer m and the exponent e of a finite double, which is m * 2^e. */
static int unpacked(const pa_num *a, pa_u32 *hi, pa_u32 *lo)
{
    int e = (int) ((pa_u32) a->hi >> 20 & 0x7FF);
    *hi = (pa_u32) a->hi & 0xFFFFFU;
    *lo = a->lo;
    if (e)
        *hi |= 0x100000U;
    else
        e = 1;
    return e - 1075;
}

void pa_farith(pa_num *r, int op, const pa_num *a, const pa_num *b)
{
    pa_u32 ahi, alo, bhi, blo, signs, bsign = (pa_u32) b->hi & 0x80000000U;
    int ae, be, as = special(a), bs = special(b), scale, i, negative;
    static big other;
    if (op == '-')
        bsign ^= 0x80000000U;
    signs = ((pa_u32) a->hi & 0x80000000U) ^ bsign;
    if (as || bs) {
        r->lo = 0;
        if (as == 2 || bs == 2 || (as && bs && (op == '/' || ((op == '+' || op == '-') && signs)))
            || (op == '*' && (pa_fzero(a) || pa_fzero(b))))
            r->hi = 0x7FF80000;
        else if (op == '*' || (op == '/' && as))
            r->hi = (pa_i32) (signs | 0x7FF00000U);
        else if (op == '/')
            r->hi = (pa_i32) signs;
        else
            r->hi = as ? a->hi : (pa_i32) (bsign | 0x7FF00000U);
        return;
    }
    ae = unpacked(a, &ahi, &alo);
    be = unpacked(b, &bhi, &blo);
    big_set(&den, 0, 1);
    if (op == '/') {
        big_set(&num, ahi, alo);
        big_set(&den, bhi, blo);
        rounded(r, signs != 0, ae - be, 0);
        return;
    }
    if (op == '*') {
        big_set(&num, 0, 0);
        for (i = 52; i >= 0; i--) {             /* shift and add, over the bits of b */
            big_shift(&num, 1);
            if ((i >= 32 ? bhi >> (i - 32) : blo >> i) & 1) {
                big_set(&other, ahi, alo);
                big_add(&num, &other);
            }
        }
        rounded(r, signs != 0, ae + be, 0);
        return;
    }
    scale = ae < be ? ae : be;
    big_set(&num, ahi, alo);
    big_shift(&num, ae - scale);
    big_set(&other, bhi, blo);
    big_shift(&other, be - scale);
    negative = a->hi < 0;
    if (!signs)
        big_add(&num, &other);
    else if (big_compare(&num, &other) >= 0) {
        big_subtract(&num, &other);
        if (num.n == 0)
            negative = 0;
    } else {
        den = num;                              /* swap them, with den to hold one */
        num = other;
        big_subtract(&num, &den);
        big_set(&den, 0, 1);
        negative = !negative;
    }
    rounded(r, negative, scale, 0);
}

int pa_fsingle(const pa_num *a, pa_u32 *single)
{
    pa_u32 sign = (pa_u32) a->hi & 0x80000000U, hi, lo, bits, below;
    int e, drop;
    switch (special(a)) {
    case 1:
        *single = sign | 0x7F800000U;
        return 1;
    case 2:
        *single = sign | 0x7FC00000U | ((pa_u32) a->hi & 0x7FFFFU) << 3 | a->lo >> 29;
        return 1;
    }
    e = unpacked(a, &hi, &lo) + 52;             /* 2^e is the leading bit's value, unless a is denormal */
    if (e < -150 || !(hi & 0x100000U)) {
        *single = sign;
        return 1;
    }
    drop = e < -126 ? 29 + (-126 - e) : 29;     /* bits of the 53 to round away: up to 53 */
    if (drop < 32) {
        bits = hi << (32 - drop) | lo >> drop;
        below = lo << (32 - drop);
    } else if (drop == 32) {
        bits = hi;
        below = lo;
    } else {
        bits = hi >> (drop - 32);
        below = hi << (64 - drop) | lo >> (drop - 32) | (lo << (64 - drop) != 0);
    }
    if (below > 0x80000000U || (below == 0x80000000U && bits & 1))
        bits++;
    if (e >= -126)
        bits += (pa_u32) (e + 126) << 23;
    *single = sign | bits;
    return e <= 127 && bits < 0x7F800000U;
}

void pa_fdouble(pa_num *r, pa_u32 single)
{
    pa_u32 sign = single & 0x80000000U, fraction = single & 0x7FFFFFU;
    int e = (int) (single >> 23 & 0xFF);
    if (e == 255)
        r->hi = (pa_i32) (sign | 0x7FF00000U | (fraction ? 0x80000U : 0) | fraction >> 3);
    else if (e == 0 && fraction == 0)
        r->hi = (pa_i32) sign;
    else {
        if (e == 0)
            for (e = 1; !(fraction & 0x800000U); fraction <<= 1)
                e--;
        r->hi = (pa_i32) (sign | (pa_u32) (e + 896) << 20 | (fraction & 0x7FFFFFU) >> 3);
    }
    r->lo = fraction << 29;
}
