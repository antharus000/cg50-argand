#include "mathx.h"

#define TWO_16 65536.0
#define TWO_53 9007199254740992.0
#define TWO_66 73786976294838206464.0
#define PI_LO 1.2246467991473532e-16 /* pi minus the double nearest pi */
#define PI_4 0.78539816339744830962
#define SQRT1_2 0.70710678118654752440
#define SQRT3_2 0.86602540378443864676

double mx_fabs(double x) { return x < 0.0 ? -x : (x == 0.0 ? 0.0 : x); }

static double make_nan(void)
{
    volatile double zero = 0.0;
    return zero / zero;
}

static int is_bad(double x) { return x != x || x - x != 0.0; }

/* ---------- square root ---------- */

double mx_sqrt(double x)
{
    double y, scale = 1.0;
    int i;

    if (x != x || x < 0.0)
        return make_nan();
    if (x == 0.0)
        return x;
    if (x - x != 0.0)
        return x; /* +infinity */

    /* Bring x into [1, 4) by powers of 4, tracking the matching power of 2. */
    while (x >= 18446744073709551616.0) { /* 2^64 */
        x *= 1.0 / 18446744073709551616.0;
        scale *= 4294967296.0;
    }
    while (x < 1.0 / 4294967296.0) {
        x *= 18446744073709551616.0;
        scale *= 1.0 / 4294967296.0;
    }
    while (x >= 4.0) {
        x *= 0.25;
        scale *= 2.0;
    }
    while (x < 1.0) {
        x *= 4.0;
        scale *= 0.5;
    }

    /* A quadratic start is good to about 2%; five Newton steps pass the double. */
    y = 0.59016 + x * (0.56755 - x * 0.05729);
    for (i = 0; i < 5; i++)
        y = 0.5 * (y + x / y);
    return y * scale;
}

/* ---------- reduction modulo pi/2 ---------- */

/* 2/pi as a binary fraction: the top bit of the first limb is the 1/2 bit. */
static const uint16_t TWO_OVER_PI[80] = {
    0xA2F9, 0x836E, 0x4E44, 0x1529, 0xFC27, 0x57D1, 0xF534, 0xDDC0, 0xDB62, 0x9599,
    0x3C43, 0x9041, 0xFE51, 0x63AB, 0xDEBB, 0xC561, 0xB724, 0x6E3A, 0x424D, 0xD2E0,
    0x0649, 0x2EEA, 0x09D1, 0x921C, 0xFE1D, 0xEB1C, 0xB129, 0xA73E, 0xE882, 0x35F5,
    0x2EBB, 0x4484, 0xE99C, 0x7026, 0xB45F, 0x7E41, 0x3991, 0xD639, 0x8353, 0x39F4,
    0x9C84, 0x5F8B, 0xBDF9, 0x283B, 0x1FF8, 0x97FF, 0xDE05, 0x980F, 0xEF2F, 0x118B,
    0x5A0A, 0x6D1F, 0x6D36, 0x7ECF, 0x27CB, 0x09B7, 0x4F46, 0x3F66, 0x9E5F, 0xEA2D,
    0x7527, 0xBAC7, 0xEBE5, 0xF17B, 0x3D07, 0x39F7, 0x8A52, 0x92EA, 0x6BFB, 0x5FB1,
    0x1F8D, 0x5D08, 0x5603, 0x3046, 0xFC7B, 0x6BAB, 0xF0CF, 0xBC20, 0x9AF4, 0x361D,
};

#define WINDOW_LIMBS 13
#define PRODUCT_LIMBS (WINDOW_LIMBS + 4)

/* Bit i of 2/pi, counting from 1 at the 1/2 bit, to bit i+15: 16 bits. */
static unsigned table_16(int i)
{
    int limb = (i - 1) / 16, shift = (i - 1) % 16;
    uint32_t v = (uint32_t)TWO_OVER_PI[limb] << 16;
    if (limb + 1 < 80)
        v |= TWO_OVER_PI[limb + 1];
    return (unsigned)((v >> (16 - shift)) & 0xFFFFUL);
}

/* Bits from position bit+15 down to bit of the little-endian product. */
static unsigned product_16(const uint16_t *p, int bit)
{
    int limb, shift;
    uint32_t v;

    if (bit < 0) {
        /* Below the bottom: read from zero, shifted. */
        return bit <= -16 ? 0U : (unsigned)(((uint32_t)p[0] << (uint32_t)(-bit)) & 0xFFFFUL);
    }
    limb = bit / 16;
    shift = bit % 16;
    v = limb < PRODUCT_LIMBS ? p[limb] : 0U;
    if (limb + 1 < PRODUCT_LIMBS)
        v |= (uint32_t)p[limb + 1] << 16;
    return (unsigned)((v >> shift) & 0xFFFFUL);
}

/*
 * Writes x = q*(pi/2) + r for finite x. Returns q modulo 4. |r| <= about pi/4,
 * with r correct to about 1 unit in the last place of r itself, however close x
 * is to a multiple of pi/2. All the work is integer multiplication.
 */
static int reduce(double x, double *r)
{
    double a = x < 0.0 ? -x : x;
    uint16_t m[4], w[WINDOW_LIMBS], p[PRODUCT_LIMBS];
    int E = 0, i, j, i0, sh, q, neg;
    double f, step;

    if (a <= PI_4) {
        *r = x;
        return 0;
    }

    /* a = M * 2^E with 2^52 <= M < 2^53; each scaling is exact. */
    while (a >= TWO_53 * TWO_53) {
        a *= 1.0 / (TWO_53 * TWO_53);
        E += 106;
    }
    while (a >= TWO_53) {
        a *= 0.5;
        E++;
    }
    while (a < TWO_53 * 0.5) {
        a *= 2.0;
        E--;
    }
    step = TWO_16 * TWO_16 * TWO_16;
    for (i = 3; i >= 0; i--) {
        int limb = (int)(a / step);
        m[i] = (uint16_t)limb;
        a -= (double)limb * step;
        step /= TWO_16;
    }

    /*
     * Bits of 2/pi worth 4 or more once multiplied by 2^E are multiples of 4, and
     * so do not matter. With the window starting at bit i0, its product with M has
     * its "1" bit at position sh: bits sh+1 and sh are q, and what is below is the
     * fraction of pi/2.
     */
    i0 = E - 1 > 1 ? E - 1 : 1;
    sh = i0 + WINDOW_LIMBS * 16 - 1 - E;
    for (i = 0; i < WINDOW_LIMBS; i++)
        w[WINDOW_LIMBS - 1 - i] = (uint16_t)table_16(i0 + i * 16);
    for (i = 0; i < PRODUCT_LIMBS; i++)
        p[i] = 0;
    for (i = 0; i < 4; i++) {
        uint32_t carry = 0;
        for (j = 0; j < WINDOW_LIMBS; j++) {
            uint32_t t = (uint32_t)m[i] * (uint32_t)w[j] + (uint32_t)p[i + j] + carry;
            p[i + j] = (uint16_t)(t & 0xFFFFUL);
            carry = t >> 16;
        }
        p[i + WINDOW_LIMBS] = (uint16_t)carry;
    }
    q = (int)(product_16(p, sh) & 3U);

    /* Fraction in [-1/2, 1/2): if it is 1/2 or more, count it from the next q. */
    neg = (int)((product_16(p, sh - 16) >> 15) & 1U);
    if (neg)
        q = (q + 1) & 3;

    f = 0.0;
    step = 1.0 / TWO_16;
    {
        int bit = sh - 16, got = 0;
        while (got < 6 && step > 1e-250 && bit > -16) {
            unsigned v = product_16(p, bit);
            if (neg)
                v = (~v) & 0xFFFFU;
            if (v != 0U || got > 0)
                got++;
            f += (double)v * step;
            step /= TWO_16;
            bit -= 16;
        }
    }
    /* f is in units of pi/2. */
    f *= MX_PI_2;
    if (neg)
        f = -f;
    if (x < 0.0) {
        f = -f;
        q = (4 - q) & 3;
    }
    *r = f;
    return q;
}

/* ---------- sine and cosine kernels, for |x| <= about pi/4 ---------- */

static double k_sin(double x)
{
    double z = x * x;
    return x + x * z *
        (-1.66666666666666324348e-01 +
         z * (8.33333333332248946124e-03 +
              z * (-1.98412698298579493134e-04 +
                   z * (2.75573137070700676789e-06 +
                        z * (-2.50507602534068634e-08 + z * 1.58969099521155010221e-10)))));
}

static double k_cos(double x)
{
    double z = x * x;
    double r = z * (4.16666666666666019037e-02 +
                    z * (-1.38888888888741095749e-03 +
                         z * (2.48015872894767294178e-05 +
                              z * (-2.75573143513906633035e-07 +
                                   z * (2.08757232129817482790e-09 +
                                        z * -1.13596475577881948265e-11)))));
    return 1.0 - (0.5 * z - z * r);
}

double mx_sin(double x)
{
    double r;
    if (is_bad(x))
        return make_nan();
    switch (reduce(x, &r)) {
    case 0:
        return k_sin(r);
    case 1:
        return k_cos(r);
    case 2:
        return -k_sin(r);
    default:
        return -k_cos(r);
    }
}

double mx_cos(double x)
{
    double r;
    if (is_bad(x))
        return make_nan();
    switch (reduce(x, &r)) {
    case 0:
        return k_cos(r);
    case 1:
        return -k_sin(r);
    case 2:
        return -k_cos(r);
    default:
        return k_sin(r);
    }
}

void mx_sincospi(int32_t n, int32_t d, double *s, double *c)
{
    /* Units of pi/(4d): the whole circle is 8d, which fits in 64 bits. */
    int64_t D = (int64_t)d;
    int64_t full = 8 * D, A = (4 * (int64_t)n) % full;
    double ss = 1.0, sc = 1.0, sv, cv;
    int swap = 0;

    if (A < 0)
        A += full;
    if (A >= 4 * D) { /* x + pi flips both */
        A -= 4 * D;
        ss = -1.0;
        sc = -1.0;
    }
    if (A >= 2 * D) { /* x + pi/2: sin = cos, cos = -sin */
        A -= 2 * D;
        swap = !swap;
        sc = -sc;
    }
    if (A > D) { /* pi/2 - x */
        A = 2 * D - A;
        swap = !swap;
    }
    /* Now the angle is A units, in [0, pi/4]. */
    if (A == 0) {
        sv = 0.0;
        cv = 1.0;
    } else if (A == D) {
        sv = SQRT1_2;
        cv = SQRT1_2;
    } else if (3 * A == 2 * D) {
        sv = 0.5;
        cv = SQRT3_2;
    } else {
        double t = ((double)A / (double)(4 * D)) * MX_PI;
        sv = k_sin(t);
        cv = k_cos(t);
    }
    if (swap) {
        double t = sv;
        sv = cv;
        cv = t;
    }
    /* A zero stays +0, not -0, so nothing downstream sees a negative zero. */
    *s = sv == 0.0 ? 0.0 : ss * sv;
    *c = cv == 0.0 ? 0.0 : sc * cv;
}

/* ---------- arctangent ---------- */

static double atan_pos(double t)
{
    static const double HI[4] = {4.63647609000806093515e-01, 7.85398163397448278999e-01,
                                 9.82793723247329054082e-01, 1.57079632679489655800e+00};
    static const double LO[4] = {2.26987774529616870924e-17, 3.06161699786838301793e-17,
                                 1.39033110312309984516e-17, 6.12323399573676603587e-17};
    double x, z, w, s1, s2;
    int id;

    if (t < 0.4375) {
        id = -1;
        x = t;
    } else if (t < 0.6875) {
        id = 0;
        x = (2.0 * t - 1.0) / (2.0 + t);
    } else if (t < 1.1875) {
        id = 1;
        x = (t - 1.0) / (t + 1.0);
    } else if (t < 2.4375) {
        id = 2;
        x = (t - 1.5) / (1.0 + 1.5 * t);
    } else {
        id = 3;
        x = -1.0 / t;
    }
    z = x * x;
    w = z * z;
    s1 = z * (3.33333333333329318027e-01 +
              w * (1.42857142725034663711e-01 +
                   w * (9.09088713343650656196e-02 +
                        w * (6.66107313738753120669e-02 +
                             w * (4.97687799461593236017e-02 + w * 1.62858201153657823623e-02)))));
    s2 = w * (-1.99999999998764832476e-01 +
              w * (-1.11111104054623557880e-01 +
                   w * (-7.69187620504482999495e-02 +
                        w * (-5.83357013379057348645e-02 + w * -3.65315727442169155270e-02))));
    if (id < 0)
        return x - x * (s1 + s2);
    return HI[id] - ((x * (s1 + s2) - LO[id]) - x);
}

double mx_atan2(double y, double x)
{
    double ay, ax, t, v;

    if (x != x || y != y)
        return make_nan();
    ay = y < 0.0 ? -y : y;
    ax = x < 0.0 ? -x : x;
    if (y == 0.0)
        return x < 0.0 ? MX_PI : 0.0;
    if (x == 0.0)
        return y < 0.0 ? -MX_PI_2 : MX_PI_2;
    if (ax - ax != 0.0) { /* x is infinite */
        if (ay - ay != 0.0)
            v = x < 0.0 ? 3.0 * PI_4 : PI_4;
        else
            v = x < 0.0 ? MX_PI : 0.0;
        return y < 0.0 ? -v : v;
    }
    if (ay - ay != 0.0)
        return y < 0.0 ? -MX_PI_2 : MX_PI_2;

    /* An overflowing ratio is an infinity, which the test below handles. */
    t = ay / ax;
    if (t >= TWO_66)
        v = MX_PI_2;
    else if (x > 0.0)
        v = atan_pos(t);
    else
        v = MX_PI - (atan_pos(t) - PI_LO);
    return y < 0.0 ? -v : v;
}
