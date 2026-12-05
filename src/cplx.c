#include "cplx.h"
#include "bigint.h"
#include "mathx.h"
#include "rational.h"

static char g_msg[96];

/* ---------- bounded text ---------- */

void cx_buf_init(cx_buf *b, char *out, int size)
{
    b->buf = out;
    b->cap = size - 1;
    if (b->cap < 0)
        b->cap = 0;
    b->len = 0;
    b->trunc = 0;
}

void cx_buf_ch(cx_buf *b, int c)
{
    if (b->len < b->cap)
        b->buf[b->len++] = (char)(unsigned char)c;
    else
        b->trunc = 1;
}

void cx_buf_str(cx_buf *b, const char *s)
{
    while (*s != '\0')
        cx_buf_ch(b, (unsigned char)*s++);
}

int cx_buf_finish(cx_buf *b)
{
    if (b->trunc) {
        if (b->len > b->cap - 2)
            b->len = b->cap - 2;
        b->buf[b->len++] = '.';
        b->buf[b->len++] = '.';
    }
    b->buf[b->len] = '\0';
    return b->trunc;
}

static void put_u64(cx_buf *b, uint64_t v)
{
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10U));
        v /= 10U;
    } while (v != 0);
    while (n > 0)
        cx_buf_ch(b, tmp[--n]);
}

static uint64_t abs64(int64_t v) { return v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v; }

/* ---------- errors ---------- */

static int fail(cx_error *err, cx_code code, const char *name, const char *suffix)
{
    cx_buf t;
    cx_buf_init(&t, g_msg, (int)sizeof g_msg);
    cx_buf_str(&t, name);
    cx_buf_str(&t, suffix);
    cx_buf_finish(&t);
    err->code = code;
    err->message = g_msg;
    bi_overflow_clear();
    return 0;
}

/* ---------- exact helpers ---------- */

static void exact_zero(cx_exact *x)
{
    x->n = 0;
    x->d = 1;
    x->R = 1;
}

static int exact_is_zero(const cx_exact *x) { return x->n == 0; }

static void exact_to_rat(const cx_exact *x, rat *k)
{
    bi_set_i64(&k->n, x->n);
    bi_set_i64(&k->d, x->d);
}

/* k must be in lowest terms. Returns 0 if a field does not fit below 2^62. */
static int exact_from_rat(const rat *k, int64_t R, cx_exact *x)
{
    if (bi_overflowed() || !bi_get_i62(&k->n, &x->n) || !bi_get_i62(&k->d, &x->d))
        return 0;
    x->R = x->n == 0 ? 1 : R;
    return 1;
}

double cx_exact_value(const cx_exact *x)
{
    double v = (double)x->n / (double)x->d;
    if (x->R != 1)
        v *= mx_sqrt((double)x->R);
    return v;
}

/* v = s*s*r with r square-free, for v <= 10^9. v > 0. */
static void split_u32(uint32_t v, uint32_t *s, uint32_t *r)
{
    uint32_t f;

    *s = 1;
    *r = 1;
    for (f = 2; f * f <= v; f += f == 2 ? 1 : 2) {
        int e = 0;
        while (v % f == 0) {
            v /= f;
            e++;
        }
        while (e >= 2) {
            *s *= f;
            e -= 2;
        }
        if (e == 1)
            *r *= f;
    }
    *r *= v;
}

/*
 * n = s*s*r with r square-free, for n > 0. Trial division by every f up to 65535,
 * stopping early once what remains is below f^3. That leaves a remainder with no
 * factor up to f, so below f^3 it can only be a prime, p*q or p*p, and the square
 * test settles it. Any remainder that is a perfect square is settled too. Otherwise
 * it might still hide a large p*p, which nothing small can rule out: returns 0.
 */
static int split_big(const bigint *n, bigint *s, bigint *r)
{
    bigint rem, f3, m;
    unsigned long f;
    int small = 0;

    bi_copy(&rem, n);
    rem.neg = 0;
    bi_set_u32(s, 1);
    bi_set_u32(r, 1);
    for (f = 2; f <= 65535UL && !bi_is_abs_one(&rem); f += f == 2 ? 1 : 2) {
        int e = 0;
        while (bi_mod_u16(&rem, (unsigned)f) == 0U) {
            bi_div_u16(&rem, &rem, (unsigned)f);
            e++;
        }
        while (e >= 2) {
            bi_mul_u16(s, s, (unsigned)f);
            e -= 2;
        }
        if (e == 1)
            bi_mul_u16(r, r, (unsigned)f);
        if (rem.len <= 3) {
            bi_set_u32(&f3, (uint32_t)(f * f));
            bi_mul_u16(&f3, &f3, (unsigned)f);
            if (bi_cmp_abs(&rem, &f3) < 0) {
                small = 1;
                break;
            }
        }
    }
    if (bi_is_abs_one(&rem))
        return 1;
    bi_isqrt(&m, &rem);
    {
        bigint sq;
        bi_mul(&sq, &m, &m);
        if (bi_cmp_abs(&sq, &rem) == 0) {
            bi_mul(s, s, &m);
            return 1;
        }
    }
    /* After every f up to 65535, below 2^48 means below (next factor)^3. */
    if (!small && bi_bitlen(&rem) > 48)
        return 0;
    bi_mul(r, r, &rem);
    return 1;
}

int cx_modulus(const cx_num *z, cx_exact *out)
{
    rat a, b, sum;
    bigint sn, rn, sd, rd, kd, R;
    int64_t Rv;

    if (z->is_polar) {
        *out = z->xmod;
        return 1;
    }
    if (!z->has_rect)
        return 0;
    if (exact_is_zero(&z->xim) || exact_is_zero(&z->xre)) {
        *out = exact_is_zero(&z->xim) ? z->xre : z->xim;
        out->n = (int64_t)abs64(out->n);
        return 1;
    }
    bi_overflow_clear();
    exact_to_rat(&z->xre, &a);
    rat_mul(&a, &a, &a);
    bi_set_i64(&kd, z->xre.R);
    bi_mul(&a.n, &a.n, &kd);
    rat_normalise(&a);
    exact_to_rat(&z->xim, &b);
    rat_mul(&b, &b, &b);
    bi_set_i64(&kd, z->xim.R);
    bi_mul(&b.n, &b.n, &kd);
    rat_normalise(&b);
    rat_add(&sum, &a, &b);
    /* s and R below 2^62 mean n below 2^186; d = (s_d)^2 r_d with s_d r_d below 2^62. */
    if (bi_overflowed() || bi_bitlen(&sum.n) > 186 || bi_bitlen(&sum.d) > 124) {
        bi_overflow_clear();
        return 0;
    }
    if (!split_big(&sum.n, &sn, &rn) || !split_big(&sum.d, &sd, &rd))
        return 0;
    /* sqrt(n/d) = (s_n/s_d) sqrt(r_n/r_d) = (s_n/(s_d r_d)) sqrt(r_n r_d). */
    bi_mul(&kd, &sd, &rd);
    bi_mul(&R, &rn, &rd);
    if (bi_overflowed() || !bi_get_i62(&sn, &out->n) || !bi_get_i62(&kd, &out->d) ||
        !bi_get_i62(&R, &Rv)) {
        bi_overflow_clear();
        return 0;
    }
    out->R = Rv;
    return 1;
}

/* ---------- scanning ---------- */

static int is_digit(int c) { return c >= '0' && c <= '9'; }
static int byte_at(const char *s) { return (unsigned char)*s; }

/* A number at s, before end: digits, digits.digits, .digits or digits. */
static const char *scan_number(const char *s, const char *end)
{
    const char *p = s;
    int digits = 0;
    while (p < end && is_digit(byte_at(p))) {
        p++;
        digits++;
    }
    if (p < end && *p == '.') {
        p++;
        while (p < end && is_digit(byte_at(p))) {
            p++;
            digits++;
        }
    }
    return digits > 0 ? p : s;
}

/* Positions of the parts of a term; a part that is absent has its start at NULL. */
typedef struct {
    const char *a, *a_end;     /* coefficient numerator */
    const char *b, *b_end;     /* coefficient denominator */
    const char *root, *root_end;
    const char *den, *den_end;
    int has_i;
} term_scan;

static const char *scan_den(const char *p, const char *end, const char **s, const char **e)
{
    if (p < end && *p == '/') {
        const char *q = scan_number(p + 1, end);
        if (q != p + 1) {
            *s = p + 1;
            *e = q;
            return q;
        }
    }
    return p;
}

/* coef? i? (root i?)? (/den i?)? with at most one i, where coef is num or num/num. */
static int scan_term(const char *p, const char *end, term_scan *t)
{
    const char *q;

    t->a = t->b = t->root = t->den = NULL;
    t->a_end = t->b_end = t->root_end = t->den_end = NULL;
    t->has_i = 0;

    q = scan_number(p, end);
    if (q != p) {
        t->a = p;
        t->a_end = q;
        p = scan_den(q, end, &t->b, &t->b_end);
    }
    if (p < end && *p == 'i') {
        t->has_i = 1;
        p++;
    }
    if (p < end && byte_at(p) == CX_CH_ROOT) {
        q = p + 1;
        while (q < end && is_digit(byte_at(q)))
            q++;
        if (q == p + 1)
            return 0;
        t->root = p + 1;
        t->root_end = q;
        p = q;
        if (p < end && *p == 'i') {
            if (t->has_i)
                return 0;
            t->has_i = 1;
            p++;
        }
    }
    if (t->a == NULL && t->root == NULL && !t->has_i)
        return 0;
    q = scan_den(p, end, &t->den, &t->den_end);
    if (q != p) {
        p = q;
        if (p < end && *p == 'i') {
            if (t->has_i)
                return 0;
            t->has_i = 1;
            p++;
        }
    }
    return p == end;
}

/* ---------- values of the pieces ---------- */

/* A number token as a reduced fraction. May raise the overflow flag. */
static void number_value(const char *s, const char *e, rat *out)
{
    int dot = 0;
    bi_set_u32(&out->n, 0);
    bi_set_u32(&out->d, 1);
    for (; s < e; s++) {
        if (*s == '.') {
            dot = 1;
        } else {
            bi_mul_u16(&out->n, &out->n, 10);
            bi_add_u16(&out->n, &out->n, (unsigned)(byte_at(s) - '0'));
            if (dot)
                bi_mul_u16(&out->d, &out->d, 10);
        }
    }
    if (!bi_overflowed())
        rat_normalise(out);
}

static int has_dot(const char *s, const char *e)
{
    for (; s < e; s++) {
        if (*s == '.')
            return 1;
    }
    return 0;
}

/* The fraction a/b or a alone, checked against the limit. b may be NULL. */
static int ratio_value(const char *a, const char *a_end, const char *b, const char *b_end,
                       const char *name, rat *out, cx_error *err)
{
    static const char too_many_places[] =
        " has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3";
    rat y;
    bigint limit;
    int dotted = has_dot(a, a_end) || (b != NULL && has_dot(b, b_end));

    bi_overflow_clear();
    number_value(a, a_end, out);
    if (b != NULL) {
        number_value(b, b_end, &y);
        if (!bi_overflowed() && rat_is_zero(&y))
            return fail(err, CX_ERR_ZERO_DEN, name, " has a zero denominator");
        if (!bi_overflowed())
            rat_div(out, out, &y);
    }
    if (bi_overflowed())
        return fail(err, CX_ERR_LIMIT, name, " is too large (limit 10^9)");
    bi_set_u32(&limit, (uint32_t)CX_LIMIT);
    /* The limit that fails is often a denominator, as in 0.3333333333 =
     * 3333333333/10000000000, where "too large" would mislead. */
    if (bi_cmp_abs(&out->d, &limit) > 0) {
        if (dotted)
            return fail(err, CX_ERR_LIMIT, name, too_many_places);
        return fail(err, CX_ERR_LIMIT, name, " has a denominator over 10^9");
    }
    if (bi_cmp_abs(&out->n, &limit) > 0) {
        /* The numerator of a small decimal can fail too: 3.141592654 has 1570796327
         * over 500000000. Only a value that is itself over the limit is "too large". */
        bigint top;
        bi_mul(&top, &limit, &out->d);
        if (dotted && bi_cmp_abs(&out->n, &top) <= 0)
            return fail(err, CX_ERR_LIMIT, name, too_many_places);
        return fail(err, CX_ERR_LIMIT, name, " is too large (limit 10^9)");
    }
    return 1;
}

/* The value of a scanned term, in the order typed. neg gives the term's sign. */
static int term_value(const term_scan *t, int neg, const char *name, cx_exact *out, cx_error *err)
{
    rat k, y;
    uint32_t s = 1, r = 1;
    int zero_root = 0;

    if (t->a != NULL) {
        if (!ratio_value(t->a, t->a_end, t->b, t->b_end, name, &k, err))
            return 0;
    } else {
        bi_set_u32(&k.n, 1);
        bi_set_u32(&k.d, 1);
    }
    if (t->root != NULL) {
        uint32_t N = 0;
        const char *p;
        int over = 0;
        for (p = t->root; p < t->root_end; p++) {
            uint32_t digit = (uint32_t)(byte_at(p) - '0');
            /* Checked before multiplying: 10N can wrap back into range. */
            if (N > ((uint32_t)CX_LIMIT - digit) / 10U) {
                over = 1;
                break;
            }
            N = N * 10U + digit;
        }
        if (over)
            return fail(err, CX_ERR_LIMIT, name, " has a root over 10^9");
        if (N == 0U)
            zero_root = 1;
        else
            split_u32(N, &s, &r);
    }
    if (t->den != NULL) {
        if (!ratio_value(t->den, t->den_end, NULL, NULL, name, &y, err))
            return 0;
        if (rat_is_zero(&y))
            return fail(err, CX_ERR_ZERO_DEN, name, " has a zero denominator");
        rat_div(&k, &k, &y);
    }
    bi_overflow_clear();
    if (zero_root) {
        exact_zero(out);
        return 1;
    }
    bi_set_u32(&y.n, s);
    bi_set_u32(&y.d, 1);
    rat_mul(&k, &k, &y);
    if (neg && !rat_is_zero(&k))
        k.n.neg = 1;
    if (!exact_from_rat(&k, (int64_t)r, out))
        return fail(err, CX_ERR_LIMIT, name, " is too large");
    return 1;
}

/* ---------- angles ---------- */

/* 60 digits of pi: PI_DIGITS / 10^60. */
static const char PI_DIGITS[] = "3141592653589793238462643383279502884197169399375105820974944";

static void pi_fraction(bigint *n, bigint *d)
{
    const char *p;
    int i;
    bi_set_u32(n, 0);
    for (p = PI_DIGITS; *p != '\0'; p++) {
        bi_mul_u16(n, n, 10);
        bi_add_u16(n, n, (unsigned)(byte_at(p) - '0'));
    }
    bi_set_u32(d, 1);
    for (i = 0; i < 60; i++)
        bi_mul_u16(d, d, 10);
}

/*
 * The sign of n/d - (p/q)*pi, for d, q > 0. Comparing against 60 digits of pi cannot
 * mislead here: with these sizes the two sides are nowhere near 10^-40 apart unless
 * both are zero, and pi is irrational, so they are equal only then.
 */
static int cmp_plain_pi(int64_t n, int64_t d, int64_t p, int64_t q)
{
    bigint pn, pd, x, y;

    if (n == 0 || p == 0)
        return n != 0 ? (n < 0 ? -1 : 1) : (p == 0 ? 0 : (p < 0 ? 1 : -1));
    if ((n < 0) != (p < 0))
        return n < 0 ? -1 : 1;
    pi_fraction(&pn, &pd);
    bi_set_i64(&x, n);
    bi_set_i64(&y, q);
    bi_mul(&x, &x, &y);
    bi_mul(&x, &x, &pd);
    bi_set_i64(&y, p);
    {
        bigint t;
        bi_set_i64(&t, d);
        bi_mul(&y, &y, &t);
    }
    bi_mul(&y, &y, &pn);
    return bi_cmp(&x, &y);
}

int cx_angle_cmp(const cx_angle *a, const cx_angle *b)
{
    if (a->is_pi == b->is_pi) {
        /* Numerators and denominators are at most 10^9, so these fit. */
        int64_t x = (int64_t)a->n * (int64_t)b->d;
        int64_t y = (int64_t)b->n * (int64_t)a->d;
        return x < y ? -1 : (x > y ? 1 : 0);
    }
    if (a->is_pi)
        return -cmp_plain_pi(b->n, b->d, a->n, a->d);
    return cmp_plain_pi(a->n, a->d, b->n, b->d);
}

static void angle_set_value(cx_angle *a)
{
    if (a->is_pi)
        a->value = ((double)a->n / (double)a->d) * MX_PI;
    else
        a->value = (double)a->n / (double)a->d;
}

/* The exact value n/d - m*(pi/2) as a double, using the 60 digits. */
static double plain_less_half_pis(int32_t n, int32_t d, int64_t m)
{
    bigint pn, pd, t;
    rat v, w;

    bi_overflow_clear();
    pi_fraction(&pn, &pd);
    rat_set_i32(&v, n, d);
    bi_set_i64(&t, m);
    bi_mul(&w.n, &t, &pn);
    bi_mul_u16(&w.d, &pd, 2);
    rat_normalise(&w);
    rat_sub(&v, &v, &w);
    return rat_to_double(&v);
}

void cx_angle_normalise(cx_angle *a)
{
    if (a->is_pi) {
        int64_t d = a->d, n = a->n, g, h;
        n %= 2 * d;
        if (n <= -d)
            n += 2 * d;
        else if (n > d)
            n -= 2 * d;
        /* Reduced before, but 3/2 becoming -1/2 can only keep it reduced: gcd(n-2d, d)
         * = gcd(n, d). Zero alone needs its denominator set. */
        g = n < 0 ? -n : n;
        h = d;
        while (h != 0) {
            int64_t t = g % h;
            g = h;
            h = t;
        }
        a->n = (int32_t)(n / g);
        a->d = (int32_t)(d / g);
        a->wraps = 0;
        angle_set_value(a);
    } else {
        double x = (double)a->n / (double)a->d;
        int64_t k = (int64_t)((x + MX_PI) / (2.0 * MX_PI));
        /* Settle k exactly: -pi < n/d - 2k pi <= pi. */
        while (cmp_plain_pi(a->n, a->d, 2 * k + 1, 1) > 0)
            k++;
        while (cmp_plain_pi(a->n, a->d, 2 * k - 1, 1) <= 0)
            k--;
        a->wraps = (int32_t)k;
        a->value = k == 0 ? x : plain_less_half_pis(a->n, a->d, 4 * k);
    }
}

void cx_angle_sincos(const cx_angle *a, double *s, double *c)
{
    if (a->is_pi) {
        mx_sincospi(a->n, a->d, s, c);
    } else {
        /* The nearest multiple m of pi/2 comes off exactly, so that even an angle
         * close to an axis keeps its relative accuracy. */
        double x = (double)a->n / (double)a->d;
        double t = x / MX_PI_2;
        int64_t m = (int64_t)(t < 0.0 ? t - 0.5 : t + 0.5);
        double w = m == 0 ? x : plain_less_half_pis(a->n, a->d, m);
        double sv = mx_sin(w), cv = mx_cos(w);
        switch ((int)(((m % 4) + 4) % 4)) {
        case 0:
            *s = sv;
            *c = cv;
            break;
        case 1:
            *s = cv;
            *c = -sv;
            break;
        case 2:
            *s = -sv;
            *c = -cv;
            break;
        default:
            *s = -cv;
            *c = sv;
            break;
        }
    }
}

/*
 * sign? coef? pi? (/den)? with at least a coefficient or pi. Surds are refused: an
 * angle is a plain real or a rational multiple of pi, and both stay exact.
 */
int cx_parse_angle(const char *text, const char *name, cx_angle *out, cx_error *err)
{
    const char *p = text, *end, *a = NULL, *a_end = NULL, *b = NULL, *b_end = NULL;
    const char *den = NULL, *den_end = NULL, *q;
    int neg = 0, pi = 0;
    rat k, y;
    bigint limit;

    bi_overflow_clear();
    if (text == NULL || *text == '\0')
        return fail(err, CX_ERR_EMPTY, name, " is empty");
    for (end = text; *end != '\0'; end++) {
    }
    if (*p == '-' || *p == '+') {
        neg = *p == '-';
        p++;
    }
    q = scan_number(p, end);
    if (q != p) {
        a = p;
        a_end = q;
        p = scan_den(q, end, &b, &b_end);
    }
    if (p < end && byte_at(p) == CX_CH_PI) {
        pi = 1;
        p++;
    }
    if (a == NULL && !pi)
        return fail(err, CX_ERR_SYNTAX, name, " is not a valid angle");
    p = scan_den(p, end, &den, &den_end);
    if (p != end)
        return fail(err, CX_ERR_SYNTAX, name, " is not a valid angle");

    if (a != NULL) {
        if (!ratio_value(a, a_end, b, b_end, name, &k, err))
            return 0;
    } else {
        bi_set_u32(&k.n, 1);
        bi_set_u32(&k.d, 1);
    }
    if (den != NULL) {
        if (!ratio_value(den, den_end, NULL, NULL, name, &y, err))
            return 0;
        if (rat_is_zero(&y))
            return fail(err, CX_ERR_ZERO_DEN, name, " has a zero denominator");
        rat_div(&k, &k, &y);
    }
    bi_set_u32(&limit, (uint32_t)CX_LIMIT);
    if (bi_overflowed() || bi_cmp_abs(&k.n, &limit) > 0 || bi_cmp_abs(&k.d, &limit) > 0)
        return fail(err, CX_ERR_LIMIT, name, " is too large (limit 10^9)");

    {
        int64_t n64 = 0, d64 = 1;
        bi_get_i62(&k.n, &n64);
        bi_get_i62(&k.d, &d64);
        out->n = (int32_t)(neg ? -n64 : n64);
        out->d = (int32_t)d64;
    }
    out->wraps = 0;
    out->is_pi = pi || out->n == 0;
    angle_set_value(out);
    return 1;
}

/* ---------- complex numbers ---------- */

/* Exact cos and sin at multiples of pi/12, as a/b times sqrt(S). */
typedef struct {
    int a, b, S;
} unit_value;

/* cos(t pi/12) for t = 0 to 6 where it has a single-term form. */
static unit_value cos_table(int t)
{
    unit_value v;
    v.a = 1;
    v.b = 2;
    v.S = 1;
    switch (t) {
    case 0:
        v.b = 1;
        break;
    case 2:
        v.S = 3;
        break;
    case 3:
        v.S = 2;
        break;
    case 4:
        break;
    default: /* 6 */
        v.a = 0;
        v.b = 1;
        break;
    }
    return v;
}

/* t is an angle in units of pi/12, in (-12, 12]. */
static unit_value unit_cos(int t)
{
    unit_value v;
    if (t < 0)
        t = -t;
    if (t > 6) {
        v = cos_table(12 - t);
        v.a = -v.a;
    } else {
        v = cos_table(t);
    }
    return v;
}

static unit_value unit_sin(int t)
{
    unit_value v;
    int neg = t < 0;
    if (neg)
        t = -t;
    v = t > 6 ? cos_table(t - 6) : cos_table(6 - t);
    if (neg)
        v.a = -v.a;
    return v;
}

/* r times v, simplified. Returns 0 if it does not fit. */
static int exact_times_unit(const cx_exact *r, unit_value v, cx_exact *out)
{
    rat k, m;
    int64_t R = r->R;

    if (v.a == 0) {
        exact_zero(out);
        return 1;
    }
    exact_to_rat(r, &k);
    rat_set_i32(&m, v.a, v.b);
    if (v.S != 1) {
        if (R % v.S == 0) {
            bigint s;
            R /= v.S;
            bi_set_u32(&s, (uint32_t)v.S);
            bi_mul(&m.n, &m.n, &s);
            rat_normalise(&m);
        } else {
            if (R >= ((int64_t)1 << 60))
                return 0;
            R *= v.S;
        }
    }
    bi_overflow_clear();
    rat_mul(&k, &k, &m);
    if (!exact_from_rat(&k, R, out)) {
        bi_overflow_clear();
        return 0;
    }
    return 1;
}

/* Exact arg from exact parts, per SPEC section 4. */
static void arg_from_rect(cx_num *z)
{
    const cx_exact *re = &z->xre, *im = &z->xim;
    int base_n = 0, base_d = 1; /* the arg of (|re|, |im|), over pi */
    rat a, b, ratio;
    bigint t, one, three;

    z->has_arg = 0;
    if (z->is_zero)
        return;
    if (exact_is_zero(im)) {
        base_n = 0;
    } else if (exact_is_zero(re)) {
        base_n = 1;
        base_d = 2;
    } else {
        bi_overflow_clear();
        exact_to_rat(im, &a);
        rat_mul(&a, &a, &a);
        bi_set_i64(&t, im->R);
        bi_mul(&a.n, &a.n, &t);
        rat_normalise(&a);
        exact_to_rat(re, &b);
        rat_mul(&b, &b, &b);
        bi_set_i64(&t, re->R);
        bi_mul(&b.n, &b.n, &t);
        rat_normalise(&b);
        rat_div(&ratio, &a, &b);
        if (bi_overflowed()) {
            bi_overflow_clear();
            return;
        }
        bi_set_u32(&one, 1);
        bi_set_u32(&three, 3);
        if (bi_cmp_abs(&ratio.n, &one) == 0 && bi_cmp_abs(&ratio.d, &one) == 0) {
            base_n = 1;
            base_d = 4;
        } else if (bi_cmp_abs(&ratio.n, &three) == 0 && bi_cmp_abs(&ratio.d, &one) == 0) {
            base_n = 1;
            base_d = 3;
        } else if (bi_cmp_abs(&ratio.n, &one) == 0 && bi_cmp_abs(&ratio.d, &three) == 0) {
            base_n = 1;
            base_d = 6;
        } else {
            return;
        }
    }
    /* Quadrant from the signs. */
    if (re->n < 0)
        base_n = base_d - base_n; /* pi - base */
    if (im->n < 0)
        base_n = -base_n;
    z->has_arg = 1;
    z->arg_n = base_n;
    z->arg_d = base_d;
}

static void finish_rect(cx_num *z)
{
    z->has_rect = 1;
    z->is_polar = 0;
    z->is_zero = exact_is_zero(&z->xre) && exact_is_zero(&z->xim);
    z->re = cx_exact_value(&z->xre);
    z->im = cx_exact_value(&z->xim);
    z->mod = mx_sqrt(z->re * z->re + z->im * z->im);
    arg_from_rect(z);
    if (z->has_arg) {
        z->arg = ((double)z->arg_n / (double)z->arg_d) * MX_PI;
    } else {
        z->arg = z->is_zero ? 0.0 : mx_atan2(z->im, z->re);
    }
}

/* One real term in [s, end): the structure first, then the value. */
static int parse_one_real(const char *s, const char *end, const char *name,
                          const char *not_real, cx_exact *out, cx_error *err)
{
    const char *p = s, *part, *q;
    term_scan t;
    int parts = 0, neg = 0;

    if (p < end && (*p == '-' || *p == '+')) {
        neg = *p == '-';
        p++;
    }
    part = p;
    for (q = p;; q++) {
        if (q == end || *q == '+' || *q == '-') {
            if (!scan_term(part, q, &t))
                return fail(err, CX_ERR_SYNTAX, name, " is not a valid number");
            parts++;
            if (q == end)
                break;
            part = q + 1;
        }
    }
    if (parts > 1)
        return fail(err, CX_ERR_TERMS, name, ": each part must be one term");
    if (t.has_i)
        return fail(err, CX_ERR_NOT_REAL, name, not_real);
    return term_value(&t, neg, name, out, err);
}

static int parse_polar(const char *text, const char *comma, const char *name, cx_num *z,
                       cx_error *err)
{
    double s, c;

    if (!parse_one_real(text, comma, name, ": the modulus must be real", &z->xmod, err))
        return 0;
    if (z->xmod.n < 0)
        return fail(err, CX_ERR_NEG_MOD, name, ": the modulus must not be negative");
    if (!cx_parse_angle(comma + 1, name, &z->theta, err)) {
        /* The field holds a number, whichever part of it is wrong. */
        if (err->code == CX_ERR_EMPTY || err->code == CX_ERR_SYNTAX)
            return fail(err, CX_ERR_SYNTAX, name, " is not a valid number");
        return 0;
    }
    cx_angle_normalise(&z->theta);

    z->mod = cx_exact_value(&z->xmod);
    if (z->xmod.n == 0) {
        exact_zero(&z->xre);
        exact_zero(&z->xim);
        finish_rect(z);
        z->is_polar = 1;
        return 1;
    }
    z->is_polar = 1;
    z->is_zero = 0;
    z->has_rect = 0;
    z->has_arg = 0;
    z->arg = z->theta.value;
    cx_angle_sincos(&z->theta, &s, &c);
    if (z->theta.is_pi) {
        int32_t d = z->theta.d;
        z->has_arg = 1;
        z->arg_n = z->theta.n;
        z->arg_d = d;
        if (d == 1 || d == 2 || d == 3 || d == 4 || d == 6) {
            int u = (int)(z->theta.n * (12 / d));
            if (exact_times_unit(&z->xmod, unit_cos(u), &z->xre) &&
                exact_times_unit(&z->xmod, unit_sin(u), &z->xim))
                z->has_rect = 1;
        }
    }
    if (z->has_rect) {
        z->re = cx_exact_value(&z->xre);
        z->im = cx_exact_value(&z->xim);
    } else {
        z->re = z->mod * c;
        z->im = z->mod * s;
    }
    return 1;
}

int cx_parse_complex(const char *text, const char *name, cx_num *out, cx_error *err)
{
    const char *end, *p, *comma = NULL, *part, *q;
    term_scan t[2];
    int neg[2] = {0, 0};
    int count = 0, valid = 0;
    cx_exact vals[2];

    if (text == NULL || *text == '\0')
        return fail(err, CX_ERR_EMPTY, name, " is empty");
    for (end = text; *end != '\0'; end++) {
        if (*end == ',') {
            if (comma != NULL)
                return fail(err, CX_ERR_SYNTAX, name, " is not a valid number");
            comma = end;
        }
    }
    exact_zero(&out->xmod);
    out->theta.is_pi = 1;
    out->theta.n = 0;
    out->theta.d = 1;
    out->theta.wraps = 0;
    out->theta.value = 0.0;
    out->arg_n = 0;
    out->arg_d = 1;
    if (comma != NULL)
        return parse_polar(text, comma, name, out, err);

    /* Split at each sign after the first character; every part must scan. */
    p = text;
    if (*p == '-' || *p == '+')
        p++;
    part = p;
    for (q = p;; q++) {
        if (q == end || *q == '+' || *q == '-') {
            term_scan u;
            if (!scan_term(part, q, &u))
                return fail(err, CX_ERR_SYNTAX, name, " is not a valid number");
            if (count < 2) {
                t[count] = u;
                neg[count] = (part == p) ? text[0] == '-' : part[-1] == '-';
            }
            count++;
            if (q == end)
                break;
            part = q + 1;
        }
    }
    valid = count == 1 || (count == 2 && t[0].has_i != t[1].has_i);
    if (!valid)
        return fail(err, CX_ERR_TERMS, name, ": each part must be one term");
    if (!term_value(&t[0], neg[0], name, &vals[0], err))
        return 0;
    if (count == 2 && !term_value(&t[1], neg[1], name, &vals[1], err))
        return 0;

    exact_zero(&out->xre);
    exact_zero(&out->xim);
    if (t[0].has_i)
        out->xim = vals[0];
    else
        out->xre = vals[0];
    if (count == 2) {
        if (t[1].has_i)
            out->xim = vals[1];
        else
            out->xre = vals[1];
    }
    finish_rect(out);
    return 1;
}

int cx_parse_real(const char *text, const char *name, cx_exact *out, cx_error *err)
{
    const char *end;

    if (text == NULL || *text == '\0')
        return fail(err, CX_ERR_EMPTY, name, " is empty");
    for (end = text; *end != '\0'; end++) {
    }
    return parse_one_real(text, end, name, " must be a real number", out, err);
}

int cx_equal(const cx_num *a, const cx_num *b)
{
    double da, db, size;

    if (a->has_rect && b->has_rect)
        return a->xre.n == b->xre.n && a->xre.d == b->xre.d && a->xre.R == b->xre.R &&
               a->xim.n == b->xim.n && a->xim.d == b->xim.d && a->xim.R == b->xim.R;
    if (a->is_polar && b->is_polar && a->has_arg && b->has_arg)
        return a->xmod.n == b->xmod.n && a->xmod.d == b->xmod.d && a->xmod.R == b->xmod.R &&
               a->arg_n == b->arg_n && a->arg_d == b->arg_d;
    da = mx_fabs(a->re - b->re);
    db = mx_fabs(a->im - b->im);
    size = mx_fabs(a->re) + mx_fabs(a->im) + mx_fabs(b->re) + mx_fabs(b->im);
    return da + db <= 1e-13 * size;
}

/* ---------- text ---------- */

/* |x| */
static void put_mag(cx_buf *b, const cx_exact *x)
{
    uint64_t n = abs64(x->n);

    if (x->R == 1) {
        put_u64(b, n);
    } else {
        if (n != 1U)
            put_u64(b, n);
        cx_buf_ch(b, CX_CH_ROOT);
        put_u64(b, (uint64_t)x->R);
    }
    if (x->d != 1) {
        cx_buf_ch(b, '/');
        put_u64(b, (uint64_t)x->d);
    }
}

void cx_put_exact(cx_buf *b, const cx_exact *x)
{
    if (x->n < 0)
        cx_buf_ch(b, '-');
    put_mag(b, x);
}

/* i times |x|, with a bracket around every non-integer coefficient. */
static void put_imag_mag(cx_buf *b, const cx_exact *x)
{
    if (x->R == 1 && x->d == 1) {
        if (x->n != 1 && x->n != -1)
            put_u64(b, abs64(x->n));
    } else {
        cx_buf_ch(b, '(');
        put_mag(b, x);
        cx_buf_ch(b, ')');
    }
    cx_buf_ch(b, 'i');
}

static void put_rect(cx_buf *b, const cx_exact *re, const cx_exact *im)
{
    if (exact_is_zero(re) && exact_is_zero(im)) {
        cx_buf_ch(b, '0');
    } else if (exact_is_zero(im)) {
        cx_put_exact(b, re);
    } else {
        if (!exact_is_zero(re)) {
            cx_put_exact(b, re);
            cx_buf_ch(b, im->n < 0 ? '-' : '+');
        } else if (im->n < 0) {
            cx_buf_ch(b, '-');
        }
        put_imag_mag(b, im);
    }
}

void cx_put_exact_dec(cx_buf *b, const cx_exact *x)
{
    char text[RAT_DEC_BUF];
    rat k;
    int len;

    bi_overflow_clear();
    exact_to_rat(x, &k);
    if (x->R == 1) {
        len = rat_dec_str(&k, text);
    } else {
        bigint R;
        bi_set_i64(&R, x->R);
        len = rat_surd_dec_str(&k, &R, 2, text);
    }
    if (len == 0) {
        bi_overflow_clear();
        cx_buf_ch(b, '?');
        return;
    }
    if (x->n < 0)
        cx_buf_ch(b, '-');
    cx_buf_str(b, text);
}

void cx_put_double(cx_buf *b, double v, int sig)
{
    char text[RAT_DEC_BUF];

    bi_overflow_clear();
    if (rat_double_dec_str(v, sig, text) == 0) {
        bi_overflow_clear();
        cx_buf_ch(b, '?');
        return;
    }
    if (v < 0.0)
        cx_buf_ch(b, '-');
    cx_buf_str(b, text);
}

void cx_put_angle_dec(cx_buf *b, const cx_angle *a)
{
    char text[RAT_DEC_BUF];
    bigint pn, pd, x, y;
    int len, neg;

    bi_overflow_clear();
    if (a->n == 0) {
        cx_buf_ch(b, '0');
        return;
    }
    if (a->is_pi) {
        pi_fraction(&pn, &pd);
        bi_set_i64(&x, (int64_t)a->n);
        bi_mul(&x, &x, &pn);
        bi_set_i64(&y, (int64_t)a->d);
        bi_mul(&y, &y, &pd);
        neg = a->n < 0;
    } else if (a->wraps == 0) {
        bi_set_i64(&x, (int64_t)a->n);
        bi_set_i64(&y, (int64_t)a->d);
        neg = a->n < 0;
    } else {
        /* (n*pd - 2k*d*pn) / (d*pd) */
        bigint t;
        pi_fraction(&pn, &pd);
        bi_set_i64(&x, (int64_t)a->n);
        bi_mul(&x, &x, &pd);
        bi_set_i64(&t, 2 * (int64_t)a->wraps);
        bi_set_i64(&y, (int64_t)a->d);
        bi_mul(&t, &t, &y);
        bi_mul(&t, &t, &pn);
        bi_sub(&x, &x, &t);
        bi_mul(&y, &y, &pd);
        neg = x.neg;
    }
    x.neg = 0;
    len = rat_ratio_dec_str(&x, &y, 10, text);
    if (len == 0) {
        bi_overflow_clear();
        cx_buf_ch(b, '?');
        return;
    }
    if (neg)
        cx_buf_ch(b, '-');
    cx_buf_str(b, text);
}

void cx_put_angle(cx_buf *b, const cx_angle *a)
{
    if (a->n == 0) {
        cx_buf_ch(b, '0');
    } else if (a->is_pi) {
        if (a->n < 0)
            cx_buf_ch(b, '-');
        if (a->n != 1 && a->n != -1)
            put_u64(b, abs64(a->n));
        cx_buf_ch(b, CX_CH_PI);
        if (a->d != 1) {
            cx_buf_ch(b, '/');
            put_u64(b, (uint64_t)a->d);
        }
    } else {
        cx_put_angle_dec(b, a);
    }
}

void cx_put_num(cx_buf *b, const cx_num *z)
{
    if (z->has_rect) {
        put_rect(b, &z->xre, &z->xim);
    } else {
        cx_put_exact(b, &z->xmod);
        cx_buf_ch(b, ',');
        cx_put_angle(b, &z->theta);
    }
}

static void put_decimal_parts(cx_buf *b, double re, double im)
{
    if (re == 0.0 && im == 0.0) {
        cx_buf_ch(b, '0');
    } else if (im == 0.0) {
        cx_put_double(b, re, 10);
    } else {
        if (re != 0.0) {
            cx_put_double(b, re, 10);
            cx_buf_ch(b, im < 0.0 ? '-' : '+');
        } else if (im < 0.0) {
            cx_buf_ch(b, '-');
        }
        cx_buf_ch(b, '(');
        cx_put_double(b, mx_fabs(im), 10);
        cx_buf_str(b, ")i");
    }
}

void cx_put_decimal_rect(cx_buf *b, const cx_num *z)
{
    put_decimal_parts(b, z->re, z->im);
}

void cx_put_after_z(cx_buf *b, const cx_num *z)
{
    if (z->is_zero)
        return;
    if (z->has_rect && exact_is_zero(&z->xim)) {
        cx_buf_ch(b, z->xre.n < 0 ? '+' : '-');
        put_mag(b, &z->xre);
    } else if (z->has_rect && exact_is_zero(&z->xre)) {
        cx_buf_ch(b, z->xim.n < 0 ? '+' : '-');
        put_imag_mag(b, &z->xim);
    } else {
        cx_buf_str(b, "-(");
        cx_put_num(b, z);
        cx_buf_ch(b, ')');
    }
}

void cx_put_arg_exact(cx_buf *b, const cx_num *z)
{
    cx_angle a;
    a.is_pi = 1;
    a.n = z->arg_n;
    a.d = z->arg_d;
    a.wraps = 0;
    a.value = z->arg;
    cx_put_angle(b, &a);
}

/* (p + q)/2 when the terms combine: same R, or one of them zero. */
static int exact_mid(const cx_exact *p, const cx_exact *q, cx_exact *out)
{
    rat a, b, half;
    int64_t R;

    if (exact_is_zero(p))
        R = q->R;
    else if (exact_is_zero(q) || p->R == q->R)
        R = p->R;
    else
        return 0;
    bi_overflow_clear();
    exact_to_rat(p, &a);
    exact_to_rat(q, &b);
    rat_add(&a, &a, &b);
    rat_set_i32(&half, 1, 2);
    rat_mul(&a, &a, &half);
    if (!exact_from_rat(&a, R, out)) {
        bi_overflow_clear();
        return 0;
    }
    return 1;
}

/*
 * (p + q)/2 as a double, keeping its relative accuracy when opposite signs nearly
 * cancel: p + q = (p^2 - q^2)/(p - q), and the difference of squares is exact.
 */
static double exact_half_sum(const cx_exact *p, const cx_exact *q)
{
    double a = cx_exact_value(p), c = cx_exact_value(q);
    rat x, y;
    bigint t;

    if ((p->n < 0) == (q->n < 0) || p->n == 0 || q->n == 0)
        return 0.5 * (a + c);
    bi_overflow_clear();
    exact_to_rat(p, &x);
    rat_mul(&x, &x, &x);
    bi_set_i64(&t, p->R);
    bi_mul(&x.n, &x.n, &t);
    rat_normalise(&x);
    exact_to_rat(q, &y);
    rat_mul(&y, &y, &y);
    bi_set_i64(&t, q->R);
    bi_mul(&y.n, &y.n, &t);
    rat_normalise(&y);
    rat_sub(&x, &x, &y);
    if (bi_overflowed()) {
        bi_overflow_clear();
        return 0.5 * (a + c);
    }
    return 0.5 * (rat_to_double(&x) / (a - c));
}

void cx_put_midpoint(cx_buf *b, const cx_num *p, const cx_num *q)
{
    cx_exact xre, xim;
    int ok_re = 0, ok_im = 0;
    double re = 0.5 * (p->re + q->re), im = 0.5 * (p->im + q->im);

    if (p->has_rect && q->has_rect) {
        ok_re = exact_mid(&p->xre, &q->xre, &xre);
        ok_im = exact_mid(&p->xim, &q->xim, &xim);
        if (!ok_re)
            re = exact_half_sum(&p->xre, &q->xre);
        if (!ok_im)
            im = exact_half_sum(&p->xim, &q->xim);
    }
    if (ok_re && ok_im) {
        put_rect(b, &xre, &xim);
    } else if (!ok_re && !ok_im) {
        put_decimal_parts(b, re, im);
    } else if (ok_re) {
        /* Exact real part, decimal imaginary part. */
        if (!exact_is_zero(&xre)) {
            cx_put_exact(b, &xre);
            if (im >= 0.0)
                cx_buf_ch(b, '+');
        }
        if (im < 0.0)
            cx_buf_ch(b, '-');
        cx_buf_ch(b, '(');
        cx_put_double(b, mx_fabs(im), 10);
        cx_buf_str(b, ")i");
    } else {
        cx_put_double(b, re, 10);
        if (!exact_is_zero(&xim)) {
            cx_buf_ch(b, xim.n < 0 ? '-' : '+');
            put_imag_mag(b, &xim);
        }
    }
}
