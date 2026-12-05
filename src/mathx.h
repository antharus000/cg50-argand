/*
 * mathx: square root, sine, cosine and arctangent on doubles. libm is not linked
 * on the device. No device headers; doubles are never inspected bit by bit, so
 * endianness cannot matter.
 *
 * Results are within about 2 units in the last place across the whole double
 * range, including huge arguments of sin and cos (the reduction uses 1280 bits of
 * 2/pi) and arguments next to a multiple of pi/2. tests/oracle.py checks this
 * against Python's math. A NaN argument, or an infinite one for sin and cos, gives NaN.
 */
#ifndef MATHX_H
#define MATHX_H

#include <stdint.h>

#define MX_PI 3.14159265358979323846
#define MX_PI_2 1.57079632679489661923

double mx_fabs(double x);
double mx_sqrt(double x); /* x < 0 gives NaN */
double mx_sin(double x);
double mx_cos(double x);

/*
 * Principal value in [-pi, pi]. Unlike C's atan2, -0.0 is treated as 0, so the
 * result is never -pi for finite arguments: arg is principal in (-pi, pi].
 * atan2(0, 0) is 0; the caller decides what arg 0 means.
 */
double mx_atan2(double y, double x);

/*
 * sin and cos of (n/d)*pi, for d > 0. The reduction is exact integer arithmetic,
 * so the axes give exactly 0 and 1 and values near an axis keep their full relative
 * accuracy. Exact at multiples of pi/2, and sin(pi/6) = cos(pi/3) = 1/2 exactly.
 */
void mx_sincospi(int32_t n, int32_t d, double *s, double *c);

#endif
