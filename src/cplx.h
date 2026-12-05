/*
 * cplx: parsing and exact forms of complex numbers and angles (SPEC sections 3, 4
 * and 5). No device headers, no malloc, no recursion.
 *
 * Text is 8-bit, with the one-byte symbols below: compare and index it through
 * unsigned char. Parsing is whole-field: first the structure of every term, then the
 * "each part must be one term" rule, then values from left to right, so the error
 * reported for a field does not depend on how far a value scan got.
 */
#ifndef CPLX_H
#define CPLX_H

#include <stdint.h>

#define CX_CH_ROOT 0x80
#define CX_CH_DOT 0x81
#define CX_CH_PI 0x82
#define CX_CH_THETA 0x83
#define CX_CH_ALPHA 0x84
#define CX_CH_BETA 0x85
#define CX_CH_LE 0x86
#define CX_CH_GE 0x87

/* Numerators, denominators and N typed by the user are at most this. */
#define CX_LIMIT 1000000000L

/* Longest list form of a number, with its NUL: two parts of k√R with 62-bit fields. */
#define CX_TEXT_SIZE 144
#define CX_DEC_SIZE 32

typedef enum {
    CX_OK = 0,
    CX_ERR_EMPTY,    /* blank */
    CX_ERR_SYNTAX,   /* does not match the grammar */
    CX_ERR_ZERO_DEN, /* a denominator is zero */
    CX_ERR_LIMIT,    /* a value is over its limit */
    CX_ERR_TERMS,    /* two real or two imaginary terms, or more than two terms */
    CX_ERR_NOT_REAL, /* an i where only a real value is allowed */
    CX_ERR_NEG_MOD   /* negative modulus in polar entry */
} cx_code;

typedef struct {
    cx_code code;
    const char *message; /* static text naming the field; the next error overwrites it */
} cx_error;

/*
 * The exact real k*sqrt(R) with k = n/d in lowest terms, d > 0 and R square-free.
 * Zero is 0/1 with R = 1. |n|, d and R are all below 2^62; anything bigger is not
 * held exactly, and its value becomes a decimal.
 */
typedef struct {
    int64_t n, d, R;
} cx_exact;

/*
 * An angle: (n/d)*pi when is_pi, otherwise n/d radians less wraps whole turns. A
 * plain 0 counts as a multiple of pi. value is the radian value as a double.
 */
typedef struct {
    int is_pi;
    int32_t n, d;
    int32_t wraps;
    double value;
} cx_angle;

/*
 * A number. re and im are always valid.
 *   has_rect: xre and xim hold the exact rectangular parts.
 *   is_polar: entered as r,theta. xmod is r, and theta is normalised into (-pi, pi].
 *   has_arg:  the principal arg is (arg_n/arg_d)*pi exactly. Never set for zero.
 *   arg is the principal arg as a double, 0 for zero.
 */
typedef struct {
    double re, im, mod, arg;
    cx_exact xre, xim, xmod;
    cx_angle theta;
    int32_t arg_n, arg_d;
    uint8_t has_rect, is_polar, has_arg, is_zero;
} cx_num;

/* ---------- parsing; name is the field's name for the message ---------- */

int cx_parse_complex(const char *text, const char *name, cx_num *out, cx_error *err);
int cx_parse_real(const char *text, const char *name, cx_exact *out, cx_error *err);
int cx_parse_angle(const char *text, const char *name, cx_angle *out, cx_error *err);

/* ---------- values ---------- */

double cx_exact_value(const cx_exact *x);

/* Into (-pi, pi]; a multiple of pi is reduced exactly, plain radians count wraps. */
void cx_angle_normalise(cx_angle *a);

/* Exact comparison of two angles with no wraps: negative, 0 or positive. */
int cx_angle_cmp(const cx_angle *a, const cx_angle *b);

/* sin and cos with full relative accuracy, including next to an axis. */
void cx_angle_sincos(const cx_angle *a, double *s, double *c);

/* The modulus as k*sqrt(R), or 0 if it has no such exact form (SPEC section 4; see
 * cplx.c for when the search for square factors cannot finish). May take a moment
 * for extreme inputs, so call it for a readout, not for every keystroke. */
int cx_modulus(const cx_num *z, cx_exact *out);

/* Same value: exact when both are exact, otherwise to within rounding. */
int cx_equal(const cx_num *a, const cx_num *b);

/* ---------- text ---------- */

/* A bounded buffer. Text that does not fit ends in "..", never cut silently. */
typedef struct {
    char *buf;
    int cap, len, trunc;
} cx_buf;

void cx_buf_init(cx_buf *b, char *out, int size); /* size >= 3 */
void cx_buf_ch(cx_buf *b, int c);
void cx_buf_str(cx_buf *b, const char *s);
int cx_buf_finish(cx_buf *b); /* NUL-terminates; returns nonzero if cut */

void cx_put_exact(cx_buf *b, const cx_exact *x);     /* -3√2/4 */
void cx_put_exact_dec(cx_buf *b, const cx_exact *x); /* -1.060660172 */
void cx_put_double(cx_buf *b, double v, int sig);    /* decimal format, sig figures */
void cx_put_angle(cx_buf *b, const cx_angle *a);     /* -3π/4, or a decimal */
void cx_put_angle_dec(cx_buf *b, const cx_angle *a); /* the decimal, correctly rounded */
void cx_put_num(cx_buf *b, const cx_num *z);         /* list form: 1+(√3)i or 2,π/5 */
void cx_put_decimal_rect(cx_buf *b, const cx_num *z); /* 1.618033989+(1.175570505)i */
/* What follows z in |z-a|: "-3", "+2i", "-(1+2i)", or nothing when a = 0. */
void cx_put_after_z(cx_buf *b, const cx_num *z);
void cx_put_arg_exact(cx_buf *b, const cx_num *z);   /* needs has_arg */
/* The midpoint of a and b, exact part by part where possible. */
void cx_put_midpoint(cx_buf *b, const cx_num *p, const cx_num *q);

#endif
