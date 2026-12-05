/*
 * rational: exact fractions over bigint, plus conversion to the app's decimal
 * format (10 significant figures, SPEC section 4).
 *
 * Invariant: d > 0 and gcd(n, d) = 1; zero is 0/1. A rat is about 520 bytes.
 */
#ifndef RATIONAL_H
#define RATIONAL_H

#include <stdint.h>
#include "bigint.h"

/* Longest decimal text: "9.999999999E-324" plus NUL, with room to spare. */
#define RAT_DEC_BUF 32

typedef struct {
    bigint n;
    bigint d;
} rat;

void rat_set_i32(rat *out, int32_t n, int32_t d); /* d != 0 */
void rat_copy(rat *out, const rat *a);
/* Reduce to lowest terms with d > 0. d == 0 raises the overflow flag. */
void rat_normalise(rat *r);

void rat_mul(rat *out, const rat *a, const rat *b);
void rat_div(rat *out, const rat *a, const rat *b);
void rat_add(rat *out, const rat *a, const rat *b);
void rat_sub(rat *out, const rat *a, const rat *b);
int rat_cmp(const rat *a, const rat *b); /* negative, 0 or positive */

int rat_is_zero(const rat *a);
int rat_is_one(const rat *a);
int rat_is_int(const rat *a);
int rat_is_neg(const rat *a);

/*
 * Decimal text of |a|, correctly rounded (half up, on the exact value). On
 * failure returns 0 and raises the overflow flag; otherwise returns the length.
 */
int rat_dec_str(const rat *a, char *out);
/* The same with sig significant figures (1 to 10), for |n|/|d| not in lowest terms. */
int rat_ratio_dec_str(const bigint *n, const bigint *d, int sig, char *out);

/*
 * Decimal text of |v| with sig significant figures, correctly rounded on the
 * double's exact value. A NaN or infinity raises the overflow flag and returns 0.
 */
int rat_double_dec_str(double v, int sig, char *out);

/* a as a double, good to about 2 units in the last place; exact when n and d are
 * below 2^53 and the quotient is representable. Assumes a is within double range. */
double rat_to_double(const rat *a);

/*
 * Decimal text of |c| * R^(1/d). The root is found by Newton iteration on
 * doubles with a separate binary exponent, so it cannot overflow a double.
 * Accurate to about 1 part in 10^15 before the final rounding.
 */
int rat_surd_dec_str(const rat *c, const bigint *R, int d, char *out);

#endif
