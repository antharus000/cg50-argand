/*
 * bigint: fixed-size signed integers, 2048 bits of magnitude, 16-bit limbs.
 *
 * Any result that does not fit (or a division by zero) sets one sticky flag
 * and yields 0, so later arithmetic stays harmless. Callers clear the flag
 * before a computation and test it afterwards. A set flag must become the
 * "Numbers too large" error, never a printed number.
 *
 * Every operation allows its output to alias its inputs. None of these keep
 * state other than the flag; temporaries live on the stack (about 800 bytes for
 * bi_divmod, 1.6 KB for bi_gcd) and copies only touch the limbs in use.
 *
 * Argand's largest values are the sums under a modulus (about 310 bits) and the
 * scaled decimals of any double (about 1200 bits).
 */
#ifndef BIGINT_H
#define BIGINT_H

#include <stddef.h>
#include <stdint.h>

#define BI_LIMBS 128
#define BI_BITS (BI_LIMBS * 16)
/* Largest magnitude 2^2048-1 has 617 decimal digits; room for NUL as well. */
#define BI_DEC_BUF 618

typedef struct {
    uint16_t d[BI_LIMBS]; /* little-endian limbs, d[len-1] != 0 */
    int len;              /* 0 means the value is zero */
    int neg;              /* 1 if negative; always 0 for zero */
} bigint;

void bi_overflow_clear(void);
int bi_overflowed(void);
void bi_overflow_flag(void);

void bi_set_u32(bigint *out, uint32_t v);
void bi_set_i32(bigint *out, int32_t v);
void bi_set_u64(bigint *out, uint64_t v);
void bi_set_i64(bigint *out, int64_t v);
/* Returns 1 and sets *v if the magnitude is below 2^62. The sign is kept. */
int bi_get_i62(const bigint *a, int64_t *v);
void bi_copy(bigint *out, const bigint *a);

int bi_is_zero(const bigint *a);
int bi_is_one(const bigint *a);     /* exactly +1 */
int bi_is_abs_one(const bigint *a); /* +1 or -1 */
int bi_cmp_abs(const bigint *a, const bigint *b);
int bi_cmp(const bigint *a, const bigint *b);
int bi_bitlen(const bigint *a); /* bits in the magnitude; 0 for zero */

void bi_add(bigint *out, const bigint *a, const bigint *b);
void bi_sub(bigint *out, const bigint *a, const bigint *b);
void bi_mul(bigint *out, const bigint *a, const bigint *b);
void bi_mul_u16(bigint *out, const bigint *a, unsigned m);
void bi_add_u16(bigint *out, const bigint *a, unsigned m); /* a must be >= 0 */
void bi_shl(bigint *out, const bigint *a, long bits);      /* bits >= 0 */

/* Truncating division; q and r may each be NULL. r takes the sign of a. */
void bi_divmod(bigint *q, bigint *r, const bigint *a, const bigint *b);
void bi_gcd(bigint *out, const bigint *a, const bigint *b); /* result >= 0 */
/* |a| modulo m, and |a| / m with the sign kept, for 1 <= m <= 65535. */
unsigned bi_mod_u16(const bigint *a, unsigned m);
void bi_div_u16(bigint *out, const bigint *a, unsigned m);
/* The floor of the square root of |a|. */
void bi_isqrt(bigint *out, const bigint *a);
void bi_pow_u32(bigint *out, const bigint *base, uint32_t exp);

/* Writes the magnitude in decimal. out must hold BI_DEC_BUF bytes. Returns
 * the digit count (at least 1). The sign is the caller's business. */
int bi_to_dec(const bigint *a, char *out);

#endif
