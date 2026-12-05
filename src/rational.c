#include "rational.h"

/* ---------- exact fractions ---------- */

static int32_t gcd_i32(int32_t a, int32_t b)
{
    if (a < 0)
        a = -a;
    if (b < 0)
        b = -b;
    while (b != 0) {
        int32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

void rat_set_i32(rat *out, int32_t n, int32_t d)
{
    int32_t g = gcd_i32(n, d);
    if (d == 0) {
        bi_overflow_flag();
        bi_set_u32(&out->n, 0);
        bi_set_u32(&out->d, 1);
        return;
    }
    if (d < 0) {
        n = -n;
        d = -d;
    }
    if (g > 1) {
        n /= g;
        d /= g;
    }
    bi_set_i32(&out->n, n);
    bi_set_i32(&out->d, d);
}

void rat_copy(rat *out, const rat *a)
{
    if (out == a)
        return;
    bi_copy(&out->n, &a->n);
    bi_copy(&out->d, &a->d);
}

void rat_normalise(rat *r)
{
    bigint g;

    if (bi_is_zero(&r->d)) {
        bi_overflow_flag();
        bi_set_u32(&r->n, 0);
        bi_set_u32(&r->d, 1);
        return;
    }
    if (r->d.neg) {
        r->d.neg = 0;
        if (!bi_is_zero(&r->n))
            r->n.neg = !r->n.neg;
    }
    if (bi_is_zero(&r->n)) {
        bi_set_u32(&r->d, 1);
        return;
    }
    bi_gcd(&g, &r->n, &r->d);
    if (!bi_is_one(&g)) {
        bi_divmod(&r->n, NULL, &r->n, &g);
        bi_divmod(&r->d, NULL, &r->d, &g);
    }
}

void rat_mul(rat *out, const rat *a, const rat *b)
{
    /* Cancelling across the product keeps it reduced and never lets an
     * intermediate exceed what the reduced answer itself needs. */
    bigint g1, g2, an, ad, bn, bd;

    if (bi_is_zero(&a->n) || bi_is_zero(&b->n)) {
        bi_set_u32(&out->n, 0);
        bi_set_u32(&out->d, 1);
        return;
    }
    bi_gcd(&g1, &a->n, &b->d);
    bi_gcd(&g2, &b->n, &a->d);
    bi_divmod(&an, NULL, &a->n, &g1);
    bi_divmod(&bd, NULL, &b->d, &g1);
    bi_divmod(&bn, NULL, &b->n, &g2);
    bi_divmod(&ad, NULL, &a->d, &g2);
    bi_mul(&out->n, &an, &bn);
    bi_mul(&out->d, &ad, &bd);
}

void rat_div(rat *out, const rat *a, const rat *b)
{
    rat inv;

    if (bi_is_zero(&b->n)) {
        bi_overflow_flag();
        bi_set_u32(&out->n, 0);
        bi_set_u32(&out->d, 1);
        return;
    }
    bi_copy(&inv.n, &b->d);
    bi_copy(&inv.d, &b->n);
    inv.n.neg = b->n.neg;
    inv.d.neg = 0;
    rat_mul(out, a, &inv);
}

void rat_add(rat *out, const rat *a, const rat *b)
{
    bigint x, y, d;
    bi_mul(&x, &a->n, &b->d);
    bi_mul(&y, &b->n, &a->d);
    bi_mul(&d, &a->d, &b->d);
    bi_add(&out->n, &x, &y);
    bi_copy(&out->d, &d);
    rat_normalise(out);
}

void rat_sub(rat *out, const rat *a, const rat *b)
{
    bigint x, y, d;
    bi_mul(&x, &a->n, &b->d);
    bi_mul(&y, &b->n, &a->d);
    bi_mul(&d, &a->d, &b->d);
    bi_sub(&out->n, &x, &y);
    bi_copy(&out->d, &d);
    rat_normalise(out);
}

int rat_cmp(const rat *a, const rat *b)
{
    bigint x, y;
    bi_mul(&x, &a->n, &b->d);
    bi_mul(&y, &b->n, &a->d);
    return bi_cmp(&x, &y);
}

int rat_is_zero(const rat *a) { return bi_is_zero(&a->n); }
int rat_is_one(const rat *a) { return bi_is_one(&a->n) && bi_is_one(&a->d); }
int rat_is_int(const rat *a) { return bi_is_one(&a->d); }
int rat_is_neg(const rat *a) { return a->n.neg; }

/* ---------- decimal output ---------- */

/*
 * Lay out sig significant digits (value d.ddddddddd * 10^e) per SPEC section 4.
 * The plain/exponent choice follows the rounded value: what is printed must be
 * self-consistent, so 9999999999.6 prints as 1E+10 rather than eleven digits.
 */
static int format_digits(const char *digits, int sig, int e, char *out)
{
    int n = sig, i, len = 0;

    while (n > 1 && digits[n - 1] == '0')
        n--;
    if (e >= -4 && e < 10) {
        if (e >= 0) {
            for (i = 0; i <= e; i++)
                out[len++] = i < n ? digits[i] : '0';
            if (n > e + 1) {
                out[len++] = '.';
                for (i = e + 1; i < n; i++)
                    out[len++] = digits[i];
            }
        } else {
            out[len++] = '0';
            out[len++] = '.';
            for (i = -1; i > e; i--)
                out[len++] = '0';
            for (i = 0; i < n; i++)
                out[len++] = digits[i];
        }
    } else {
        int ae = e < 0 ? -e : e;
        char ex[12];
        int ne = 0;
        out[len++] = digits[0];
        if (n > 1) {
            out[len++] = '.';
            for (i = 1; i < n; i++)
                out[len++] = digits[i];
        }
        out[len++] = 'E';
        out[len++] = e < 0 ? '-' : '+';
        while (ae > 0) {
            ex[ne++] = (char)('0' + ae % 10);
            ae /= 10;
        }
        while (ne < 2)
            ex[ne++] = '0';
        while (ne > 0)
            out[len++] = ex[--ne];
    }
    out[len] = '\0';
    return len;
}

/*
 * sig correctly rounded significant digits of |n|/|d|. Neither needs to be in
 * lowest terms. The scaled numerator or denominator can exceed the bigint width
 * when the value is near the limits; that surfaces as the overflow flag.
 */
int rat_ratio_dec_str(const bigint *n, const bigint *d, int sig, char *out)
{
    bigint x, y, q, r, ten, lo, hi;
    char digits[BI_DEC_BUF];
    long diff;
    int e, tries;

    if (bi_is_zero(n)) {
        out[0] = '0';
        out[1] = '\0';
        return 1;
    }
    diff = (long)bi_bitlen(n) - (long)bi_bitlen(d);
    /* log10(2) ~ 0.30103; the loop below corrects any error in this guess. */
    e = (int)(diff * 30103L / 100000L);
    bi_set_u32(&ten, 10);
    bi_set_u32(&lo, 1);
    for (tries = 1; tries < sig; tries++)
        bi_mul_u16(&lo, &lo, 10);
    bi_mul_u16(&hi, &lo, 10);

    for (tries = 0; tries < 8; tries++) {
        int s = sig - 1 - e;
        if (s >= 0) {
            bi_pow_u32(&x, &ten, (uint32_t)s);
            bi_mul(&x, &x, n);
            bi_copy(&y, d);
        } else {
            bi_pow_u32(&y, &ten, (uint32_t)(-s));
            bi_mul(&y, &y, d);
            bi_copy(&x, n);
        }
        if (bi_overflowed())
            return 0;
        x.neg = 0;
        y.neg = 0;
        bi_divmod(&q, &r, &x, &y);
        if (bi_cmp_abs(&q, &lo) < 0)
            e--;
        else if (bi_cmp_abs(&q, &hi) >= 0)
            e++;
        else
            break;
    }
    if (tries == 8) {
        bi_overflow_flag();
        return 0;
    }
    /* Round half up: compare the remainder with the rest of the divisor, which
     * avoids doubling a value that may already be at full width. */
    bi_sub(&y, &y, &r);
    if (bi_cmp_abs(&r, &y) >= 0) {
        bi_add_u16(&q, &q, 1);
        if (bi_cmp_abs(&q, &hi) == 0) {
            bi_copy(&q, &lo);
            e++;
        }
    }
    bi_to_dec(&q, digits);
    return format_digits(digits, sig, e, out);
}

int rat_dec_str(const rat *a, char *out)
{
    return rat_ratio_dec_str(&a->n, &a->d, 10, out);
}

/* ---------- surd decimals: doubles with an explicit binary exponent ---------- */

/*
 * value = m * 2^e with 1 <= m < 2, or m = 0. This keeps numbers such as
 * (2^8000)^(1/2), far beyond the range of a double, usable. No bit-level access
 * to the double is needed, so endianness cannot matter.
 */
typedef struct {
    double m;
    long e;
} fl;

#define LN2 0.693147180559945309417232121458

static void fl_norm(fl *x)
{
    if (x->m == 0.0)
        return;
    while (x->m >= 2.0) {
        x->m *= 0.5;
        x->e++;
    }
    while (x->m < 1.0) {
        x->m *= 2.0;
        x->e--;
    }
}

static fl fl_from_bi(const bigint *a)
{
    fl r;
    int i, used = 0;

    r.m = 0.0;
    r.e = 0;
    /* The top limb may hold a single bit, so four limbs can give as few as 49 bits.
     * Five always give at least 65, which leaves what is dropped below the double's
     * half ulp, so the result is within a hair of 1/2 ulp. */
    for (i = a->len - 1; i >= 0 && used < 5; i--, used++)
        r.m = r.m * 65536.0 + (double)a->d[i];
    r.e = 16L * (long)(a->len - used);
    fl_norm(&r);
    return r;
}

static fl fl_mul(fl a, fl b)
{
    fl r;
    r.m = a.m * b.m;
    r.e = a.e + b.e;
    fl_norm(&r);
    return r;
}

static fl fl_div(fl a, fl b)
{
    fl r;
    r.m = a.m / b.m;
    r.e = a.e - b.e;
    fl_norm(&r);
    return r;
}

static fl fl_pow(fl base, int exp)
{
    fl r;
    r.m = 1.0;
    r.e = 0;
    while (exp > 0) {
        if (exp & 1)
            r = fl_mul(r, base);
        exp >>= 1;
        if (exp > 0)
            base = fl_mul(base, base);
    }
    return r;
}

/* ln(m) for 1 <= m < 2, by 2*atanh((m-1)/(m+1)); |z| <= 1/3 converges fast. */
static double ln_unit(double m)
{
    double z = (m - 1.0) / (m + 1.0);
    double z2 = z * z, term = z, sum = 0.0;
    int k;
    for (k = 1; k < 44; k += 2) {
        sum += term / (double)k;
        term *= z2;
    }
    return 2.0 * sum;
}

/* e^x for 0 <= x < 1 by Taylor series. */
static double exp_unit(double x)
{
    double term = 1.0, sum = 1.0;
    int k;
    for (k = 1; k < 24; k++) {
        term *= x / (double)k;
        sum += term;
    }
    return sum;
}

static fl fl_root(const bigint *R, int d)
{
    fl x = fl_from_bi(R), y, p, ratio;
    double l;
    long whole;
    int i;

    /* Start from a logarithm estimate: for large d, Newton from a poor start
     * would crawl, and y^d would swamp the ratio. */
    l = ((double)x.e + ln_unit(x.m) / LN2) / (double)d;
    whole = (long)l;
    if ((double)whole > l)
        whole--;
    y.m = exp_unit((l - (double)whole) * LN2);
    y.e = whole;
    fl_norm(&y);

    /* Newton for y^d = x, in the form y *= 1 + (x/y^d - 1)/d. The error in y^d
     * grows with d but is divided by d again, leaving y good to about 1 ulp. */
    for (i = 0; i < 6; i++) {
        double r, delta;
        p = fl_pow(y, d);
        ratio = fl_div(x, p);
        /* The start is good to 1e-11 or so, so the ratio should be within a
         * factor of two of 1. If it ever is not, refuse rather than risk
         * printing a wrong digit. */
        if (ratio.e > 1 || ratio.e < -1) {
            bi_overflow_flag();
            break;
        }
        r = ratio.m;
        if (ratio.e > 0)
            r *= 2.0;
        else if (ratio.e < 0)
            r *= 0.5;
        delta = (r - 1.0) / (double)d;
        y.m *= 1.0 + delta;
        fl_norm(&y);
        if (delta < 1e-17 && delta > -1e-17)
            break;
    }
    return y;
}

static int fl_dec_str(fl v, int sig, char *out)
{
    bigint n, den;
    double m;
    long e;
    int i;

    /* v.m * 2^52 is an integer of 53 bits; hand it to the exact formatter as a
     * dyadic fraction, so rounding and layout share one code path. Pull it out
     * one limb at a time; each subtraction and scaling step is exact. */
    m = v.m * 16.0;
    n.len = 4;
    n.neg = 0;
    for (i = 3; i >= 0; i--) {
        int limb = (int)m;
        n.d[i] = (uint16_t)limb;
        m = (m - (double)limb) * 65536.0;
    }
    while (n.len > 0 && n.d[n.len - 1] == 0)
        n.len--;
    e = v.e - 52L;
    bi_set_u32(&den, 1);
    if (e >= 0)
        bi_shl(&n, &n, e);
    else
        bi_shl(&den, &den, -e);
    if (bi_overflowed())
        return 0;
    return rat_ratio_dec_str(&n, &den, sig, out);
}

int rat_surd_dec_str(const rat *c, const bigint *R, int d, char *out)
{
    fl v;

    if (bi_is_zero(&c->n)) {
        out[0] = '0';
        out[1] = '\0';
        return 1;
    }
    v = fl_mul(fl_div(fl_from_bi(&c->n), fl_from_bi(&c->d)), fl_root(R, d));
    return fl_dec_str(v, 10, out);
}

int rat_double_dec_str(double v, int sig, char *out)
{
    fl x;

    if (v != v || v - v != 0.0) {
        bi_overflow_flag();
        return 0;
    }
    if (v == 0.0) {
        out[0] = '0';
        out[1] = '\0';
        return 1;
    }
    x.m = v < 0.0 ? -v : v;
    x.e = 0;
    while (x.m >= 18446744073709551616.0) { /* 2^64 steps, so this is quick */
        x.m /= 18446744073709551616.0;
        x.e += 64;
    }
    while (x.m < 1.0 / 18446744073709551616.0) {
        x.m *= 18446744073709551616.0;
        x.e -= 64;
    }
    fl_norm(&x);
    return fl_dec_str(x, sig, out);
}

double rat_to_double(const rat *a)
{
    fl v;
    double r;
    long e;

    if (bi_is_zero(&a->n))
        return 0.0;
    v = fl_div(fl_from_bi(&a->n), fl_from_bi(&a->d));
    r = v.m;
    e = v.e;
    while (e >= 32) {
        r *= 4294967296.0;
        e -= 32;
    }
    while (e > 0) {
        r *= 2.0;
        e--;
    }
    while (e <= -32) {
        r *= 1.0 / 4294967296.0;
        e += 32;
    }
    while (e < 0) {
        r *= 0.5;
        e++;
    }
    return a->n.neg ? -r : r;
}
