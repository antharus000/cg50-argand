#include "bigint.h"

#define LIMB_BASE 65536UL

static int g_overflow;

void bi_overflow_clear(void) { g_overflow = 0; }
int bi_overflowed(void) { return g_overflow; }
void bi_overflow_flag(void) { g_overflow = 1; }

static void trim(bigint *x)
{
    while (x->len > 0 && x->d[x->len - 1] == 0)
        x->len--;
    if (x->len == 0)
        x->neg = 0;
}

static void fail(bigint *x)
{
    g_overflow = 1;
    x->len = 0;
    x->neg = 0;
}

void bi_set_u32(bigint *out, uint32_t v)
{
    out->neg = 0;
    out->d[0] = (uint16_t)(v & 0xFFFFUL);
    out->d[1] = (uint16_t)(v >> 16);
    out->len = 2;
    trim(out);
}

void bi_set_i32(bigint *out, int32_t v)
{
    if (v < 0) {
        /* Negate through unsigned so that INT32_MIN stays well defined. */
        bi_set_u32(out, (uint32_t)0 - (uint32_t)v);
        out->neg = 1;
    } else {
        bi_set_u32(out, (uint32_t)v);
    }
}

void bi_set_u64(bigint *out, uint64_t v)
{
    int i;
    out->neg = 0;
    for (i = 0; i < 4; i++) {
        out->d[i] = (uint16_t)(v & 0xFFFFUL);
        v >>= 16;
    }
    out->len = 4;
    trim(out);
}

void bi_set_i64(bigint *out, int64_t v)
{
    if (v < 0) {
        bi_set_u64(out, (uint64_t)0 - (uint64_t)v);
        out->neg = 1;
    } else {
        bi_set_u64(out, (uint64_t)v);
    }
}

int bi_get_i62(const bigint *a, int64_t *v)
{
    uint64_t u = 0;
    int i;
    if (bi_bitlen(a) > 62)
        return 0;
    for (i = a->len - 1; i >= 0; i--)
        u = (u << 16) | (uint64_t)a->d[i];
    *v = a->neg ? -(int64_t)u : (int64_t)u;
    return 1;
}

void bi_copy(bigint *out, const bigint *a)
{
    int i;
    if (out == a)
        return;
    for (i = 0; i < a->len; i++)
        out->d[i] = a->d[i];
    out->len = a->len;
    out->neg = a->neg;
}

int bi_is_zero(const bigint *a) { return a->len == 0; }

int bi_is_abs_one(const bigint *a) { return a->len == 1 && a->d[0] == 1; }

int bi_is_one(const bigint *a) { return bi_is_abs_one(a) && !a->neg; }

int bi_cmp_abs(const bigint *a, const bigint *b)
{
    int i;
    if (a->len != b->len)
        return a->len < b->len ? -1 : 1;
    for (i = a->len - 1; i >= 0; i--) {
        if (a->d[i] != b->d[i])
            return a->d[i] < b->d[i] ? -1 : 1;
    }
    return 0;
}

int bi_cmp(const bigint *a, const bigint *b)
{
    int c;
    if (a->neg != b->neg)
        return a->neg ? -1 : 1;
    c = bi_cmp_abs(a, b);
    return a->neg ? -c : c;
}

int bi_bitlen(const bigint *a)
{
    unsigned top;
    int bits;
    if (a->len == 0)
        return 0;
    bits = (a->len - 1) * 16;
    top = a->d[a->len - 1];
    while (top != 0) {
        bits++;
        top >>= 1;
    }
    return bits;
}

/* |out| = |a| + |b|. Sign left to the caller. Forward pass, so aliasing holds. */
static void mag_add(bigint *out, const bigint *a, const bigint *b)
{
    int n = a->len > b->len ? a->len : b->len;
    int i;
    uint32_t carry = 0;
    int la = a->len, lb = b->len;
    for (i = 0; i < n; i++) {
        uint32_t t = carry;
        if (i < la)
            t += a->d[i];
        if (i < lb)
            t += b->d[i];
        out->d[i] = (uint16_t)(t & 0xFFFFUL);
        carry = t >> 16;
    }
    out->len = n;
    if (carry != 0) {
        if (n >= BI_LIMBS) {
            fail(out);
            return;
        }
        out->d[n] = (uint16_t)carry;
        out->len = n + 1;
    }
}

/* |out| = |a| - |b|, requires |a| >= |b|. */
static void mag_sub(bigint *out, const bigint *a, const bigint *b)
{
    int i;
    uint32_t borrow = 0;
    int la = a->len, lb = b->len;
    for (i = 0; i < la; i++) {
        uint32_t t = (uint32_t)a->d[i] - borrow;
        if (i < lb)
            t -= b->d[i];
        out->d[i] = (uint16_t)(t & 0xFFFFUL);
        borrow = (t >> 16) & 1UL;
    }
    out->len = la;
}

static void add_signed(bigint *out, const bigint *a, const bigint *b, int bneg)
{
    int aneg = a->neg;
    if (aneg == bneg) {
        mag_add(out, a, b);
        out->neg = aneg;
    } else {
        int c = bi_cmp_abs(a, b);
        if (c >= 0) {
            mag_sub(out, a, b);
            out->neg = aneg;
        } else {
            mag_sub(out, b, a);
            out->neg = bneg;
        }
    }
    trim(out);
}

void bi_add(bigint *out, const bigint *a, const bigint *b)
{
    add_signed(out, a, b, b->neg);
}

void bi_sub(bigint *out, const bigint *a, const bigint *b)
{
    add_signed(out, a, b, b->len == 0 ? a->neg : !b->neg);
}

void bi_mul(bigint *out, const bigint *a, const bigint *b)
{
    uint16_t tmp[BI_LIMBS + 1];
    int la = a->len, lb = b->len;
    int neg = a->neg != b->neg;
    int i, j, n;

    if (la == 0 || lb == 0) {
        out->len = 0;
        out->neg = 0;
        return;
    }
    /* a >= 2^(16(la-1)) and b >= 2^(16(lb-1)), so past this the product is
     * certainly at least 2^BI_BITS. */
    if (la + lb > BI_LIMBS + 1) {
        fail(out);
        return;
    }
    n = la + lb;
    for (i = 0; i < n; i++)
        tmp[i] = 0;
    for (i = 0; i < la; i++) {
        uint32_t carry = 0;
        uint32_t ai = a->d[i];
        for (j = 0; j < lb; j++) {
            uint32_t t = ai * (uint32_t)b->d[j] + (uint32_t)tmp[i + j] + carry;
            tmp[i + j] = (uint16_t)(t & 0xFFFFUL);
            carry = t >> 16;
        }
        tmp[i + lb] = (uint16_t)carry;
    }
    while (n > 0 && tmp[n - 1] == 0)
        n--;
    if (n > BI_LIMBS) {
        fail(out);
        return;
    }
    for (i = 0; i < n; i++)
        out->d[i] = tmp[i];
    out->len = n;
    out->neg = neg;
    trim(out);
}

void bi_mul_u16(bigint *out, const bigint *a, unsigned m)
{
    int i, la = a->len;
    int neg = a->neg;
    uint32_t carry = 0;
    for (i = 0; i < la; i++) {
        uint32_t t = (uint32_t)a->d[i] * (uint32_t)m + carry;
        out->d[i] = (uint16_t)(t & 0xFFFFUL);
        carry = t >> 16;
    }
    out->len = la;
    out->neg = neg;
    if (carry != 0) {
        if (la >= BI_LIMBS) {
            fail(out);
            return;
        }
        out->d[la] = (uint16_t)carry;
        out->len = la + 1;
    }
    trim(out);
}

void bi_add_u16(bigint *out, const bigint *a, unsigned m)
{
    int i, la = a->len;
    uint32_t carry = m;
    for (i = 0; i < la; i++) {
        uint32_t t = (uint32_t)a->d[i] + carry;
        out->d[i] = (uint16_t)(t & 0xFFFFUL);
        carry = t >> 16;
    }
    out->len = la;
    out->neg = a->neg;
    if (carry != 0) {
        if (la >= BI_LIMBS) {
            fail(out);
            return;
        }
        out->d[la] = (uint16_t)carry;
        out->len = la + 1;
    }
    trim(out);
}

void bi_shl(bigint *out, const bigint *a, long bits)
{
    int limbs, shift, i, n, la = a->len;
    uint32_t carry;

    if (la == 0) {
        out->len = 0;
        out->neg = 0;
        return;
    }
    /* Reject before casting, so an absurd count cannot wrap. */
    if (bits < 0 || bits >= (long)BI_BITS) {
        fail(out);
        return;
    }
    limbs = (int)(bits / 16);
    shift = (int)(bits % 16);
    n = la + limbs;
    if (n > BI_LIMBS) {
        fail(out);
        return;
    }
    {
        int neg = a->neg;
        /* Top limb that would spill past the fixed width is an overflow. */
        uint32_t spill = shift ? ((uint32_t)a->d[la - 1] >> (16 - shift)) : 0UL;
        if (spill != 0 && n >= BI_LIMBS) {
            fail(out);
            return;
        }
        /* Work downward so that out == a is safe. */
        if (spill != 0)
            out->d[n] = (uint16_t)spill;
        for (i = la - 1; i >= 0; i--) {
            carry = (uint32_t)a->d[i] << shift;
            if (i > 0 && shift)
                carry |= (uint32_t)a->d[i - 1] >> (16 - shift);
            out->d[i + limbs] = (uint16_t)(carry & 0xFFFFUL);
        }
        for (i = 0; i < limbs; i++)
            out->d[i] = 0;
        out->len = n + (spill != 0 ? 1 : 0);
        out->neg = neg;
    }
    trim(out);
}

void bi_divmod(bigint *q, bigint *r, const bigint *a, const bigint *b)
{
    uint16_t u[BI_LIMBS + 2];
    uint16_t v[BI_LIMBS];
    uint16_t qd[BI_LIMBS];
    int la = a->len, lb = b->len;
    int aneg = a->neg, bneg = b->neg;
    int i, j, qlen = 0, rlen = 0;

    if (lb == 0) {
        g_overflow = 1;
        if (q) {
            q->len = 0;
            q->neg = 0;
        }
        if (r) {
            r->len = 0;
            r->neg = 0;
        }
        return;
    }
    if (bi_cmp_abs(a, b) < 0) {
        /* Quotient 0, remainder a. Order matters if q aliases a. */
        if (r)
            bi_copy(r, a);
        if (q && q != r) {
            q->len = 0;
            q->neg = 0;
        }
        return;
    }

    if (lb == 1) {
        uint32_t divisor = b->d[0];
        uint32_t rem = 0;
        for (i = la - 1; i >= 0; i--) {
            uint32_t cur = (rem << 16) | (uint32_t)a->d[i];
            qd[i] = (uint16_t)(cur / divisor);
            rem = cur % divisor;
        }
        qlen = la;
        u[0] = (uint16_t)rem;
        rlen = rem != 0 ? 1 : 0;
    } else {
        int s = 0;
        uint32_t top = b->d[lb - 1];
        int n = lb;
        int m = la - lb;
        while ((top & 0x8000UL) == 0) {
            top <<= 1;
            s++;
        }
        for (i = n - 1; i > 0; i--)
            v[i] = (uint16_t)((((uint32_t)b->d[i] << s) |
                               (s ? ((uint32_t)b->d[i - 1] >> (16 - s)) : 0UL)) &
                              0xFFFFUL);
        v[0] = (uint16_t)(((uint32_t)b->d[0] << s) & 0xFFFFUL);
        u[la] = (uint16_t)(s ? ((uint32_t)a->d[la - 1] >> (16 - s)) : 0UL);
        for (i = la - 1; i > 0; i--)
            u[i] = (uint16_t)((((uint32_t)a->d[i] << s) |
                               (s ? ((uint32_t)a->d[i - 1] >> (16 - s)) : 0UL)) &
                              0xFFFFUL);
        u[0] = (uint16_t)(((uint32_t)a->d[0] << s) & 0xFFFFUL);

        for (j = m; j >= 0; j--) {
            uint32_t num = ((uint32_t)u[j + n] << 16) | (uint32_t)u[j + n - 1];
            uint32_t qhat = num / (uint32_t)v[n - 1];
            uint32_t rhat = num % (uint32_t)v[n - 1];
            uint32_t carry = 0, borrow = 0, t;

            while (qhat >= LIMB_BASE ||
                   qhat * (uint32_t)v[n - 2] > ((rhat << 16) | (uint32_t)u[j + n - 2])) {
                qhat--;
                rhat += v[n - 1];
                if (rhat >= LIMB_BASE)
                    break;
            }
            for (i = 0; i < n; i++) {
                uint32_t p = qhat * (uint32_t)v[i] + carry;
                carry = p >> 16;
                t = (uint32_t)u[i + j] - (p & 0xFFFFUL) - borrow;
                u[i + j] = (uint16_t)(t & 0xFFFFUL);
                borrow = (t >> 16) & 1UL;
            }
            t = (uint32_t)u[j + n] - carry - borrow;
            u[j + n] = (uint16_t)(t & 0xFFFFUL);
            if ((t >> 16) & 1UL) {
                /* qhat was one too large: add the divisor back. */
                qhat--;
                carry = 0;
                for (i = 0; i < n; i++) {
                    t = (uint32_t)u[i + j] + (uint32_t)v[i] + carry;
                    u[i + j] = (uint16_t)(t & 0xFFFFUL);
                    carry = t >> 16;
                }
                u[j + n] = (uint16_t)(((uint32_t)u[j + n] + carry) & 0xFFFFUL);
            }
            qd[j] = (uint16_t)qhat;
        }
        qlen = m + 1;
        /* Unnormalise the remainder. */
        for (i = 0; i < n; i++) {
            uint32_t w = (uint32_t)u[i] >> s;
            if (s && i + 1 < n)
                w |= ((uint32_t)u[i + 1] << (16 - s)) & 0xFFFFUL;
            u[i] = (uint16_t)(w & 0xFFFFUL);
        }
        rlen = n;
    }

    if (r) {
        for (i = 0; i < rlen; i++)
            r->d[i] = u[i];
        r->len = rlen;
        r->neg = aneg;
        trim(r);
    }
    if (q) {
        for (i = 0; i < qlen; i++)
            q->d[i] = qd[i];
        q->len = qlen;
        q->neg = aneg != bneg;
        trim(q);
    }
}

void bi_gcd(bigint *out, const bigint *a, const bigint *b)
{
    bigint s1, s2, s3;
    bigint *x = &s1, *y = &s2, *r = &s3;

    if (bi_is_abs_one(a) || bi_is_abs_one(b)) {
        bi_set_u32(out, 1);
        return;
    }
    bi_copy(x, a);
    bi_copy(y, b);
    x->neg = 0;
    y->neg = 0;
    while (y->len != 0) {
        bigint *t;
        bi_divmod(NULL, r, x, y);
        t = x;
        x = y;
        y = r;
        r = t;
    }
    bi_copy(out, x);
}

unsigned bi_mod_u16(const bigint *a, unsigned m)
{
    uint32_t rem = 0;
    int i;
    for (i = a->len - 1; i >= 0; i--)
        rem = ((rem << 16) | (uint32_t)a->d[i]) % (uint32_t)m;
    return (unsigned)rem;
}

void bi_div_u16(bigint *out, const bigint *a, unsigned m)
{
    uint32_t rem = 0;
    int i, la = a->len, neg = a->neg;
    for (i = la - 1; i >= 0; i--) {
        uint32_t cur = (rem << 16) | (uint32_t)a->d[i];
        out->d[i] = (uint16_t)(cur / (uint32_t)m);
        rem = cur % (uint32_t)m;
    }
    out->len = la;
    out->neg = neg;
    trim(out);
}

void bi_isqrt(bigint *out, const bigint *a)
{
    bigint n, x, y;

    bi_copy(&n, a);
    n.neg = 0;
    if (n.len == 0) {
        out->len = 0;
        out->neg = 0;
        return;
    }
    /* Newton from above: 2^ceil(bits/2) >= the root, and it falls monotonically. */
    bi_set_u32(&x, 1);
    bi_shl(&x, &x, (long)((bi_bitlen(&n) + 1) / 2));
    for (;;) {
        bi_divmod(&y, NULL, &n, &x);
        bi_add(&y, &y, &x);
        bi_div_u16(&y, &y, 2);
        if (bi_cmp_abs(&y, &x) >= 0)
            break;
        bi_copy(&x, &y);
    }
    bi_copy(out, &x);
}

void bi_pow_u32(bigint *out, const bigint *base, uint32_t exp)
{
    bigint result, b;

    bi_set_u32(&result, 1);
    bi_copy(&b, base);
    while (exp != 0) {
        if (exp & 1UL) {
            bi_mul(&result, &result, &b);
            if (g_overflow)
                break;
        }
        exp >>= 1;
        if (exp != 0) {
            /* Only square when another bit needs it, so a square that does
             * not contribute to the answer can never raise the flag. */
            bi_mul(&b, &b, &b);
            if (g_overflow)
                break;
        }
    }
    if (g_overflow) {
        out->len = 0;
        out->neg = 0;
    } else {
        bi_copy(out, &result);
    }
}

int bi_to_dec(const bigint *a, char *out)
{
    bigint tmp;
    int pos = BI_DEC_BUF - 1; /* digits are built backwards from the end */
    int i, n;

    if (a->len == 0) {
        out[0] = '0';
        out[1] = '\0';
        return 1;
    }
    bi_copy(&tmp, a);
    while (tmp.len > 0) {
        uint32_t rem = 0;
        int k;
        for (i = tmp.len - 1; i >= 0; i--) {
            uint32_t cur = (rem << 16) | (uint32_t)tmp.d[i];
            tmp.d[i] = (uint16_t)(cur / 10000UL);
            rem = cur % 10000UL;
        }
        tmp.neg = 0;
        trim(&tmp);
        for (k = 0; k < 4; k++) {
            if (rem == 0 && tmp.len == 0)
                break;
            out[--pos] = (char)('0' + (int)(rem % 10UL));
            rem /= 10UL;
        }
    }
    n = BI_DEC_BUF - 1 - pos;
    for (i = 0; i < n; i++)
        out[i] = out[pos + i];
    out[n] = '\0';
    return n;
}
