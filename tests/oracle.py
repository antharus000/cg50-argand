#!/usr/bin/env python3
"""Independent oracle for the Argand model: mathx, cplx and items.

Reimplements SPEC sections 2 to 5 and the Info text of section 6 from the spec alone,
with Fractions and high-precision Decimals, then drives the C model's batch CLI
(`engine_test --batch`) and compares:

  * error codes, fields and messages, list text, previews and Info text: identical;
  * decimals that are exact in principle (rationals, multiples of pi, plain radians
    after exact reduction): identical, correctly rounded;
  * decimals that pass through doubles (surds, trig, atan2): identical, unless the
    true value is within a rigorous rounding window of a tie, and then one unit off.

Agreeing with a second implementation only shows the two are consistent, so it also
checks the mathematics from outside, reading the C model's own exact text back:

  * exact re, im, modulus and arg are evaluated to high precision and compared with
    cmath on the values the generator chose, which never pass through either parser;
  * squares of exact moduli are compared exactly with Fractions, and R is checked
    square-free by factoring;
  * exact-arg recognition is exhaustively checked as complete: every rational multiple
    of pi with denominator up to 64 in polar form, and every pair of simple surds in
    rectangular form, is recognised if and only if it truly is a multiple of pi;
  * the theorem behind it (rational tan^2 only at 0, 1, 3, 1/3) is checked to 60 digits
    for all rational multiples of pi with denominator up to 180.

mathx is compared with Python's math on large samples, by units in the last place.

Usage: oracle.py --cli engine_test.exe [--cases N] [--seed S]
"""
import argparse
import cmath
import math
import random
import re
import subprocess
import sys
from decimal import ROUND_HALF_UP, Context, Decimal, setcontext
from fractions import Fraction

D = Decimal
setcontext(Context(prec=90, Emax=10**7, Emin=-(10**7)))

ROOT, PI_CH, THETA, ALPHA, BETA, LE, GE = "√", "π", "θ", "α", "β", "≤", "≥"
SYMBOLS = {"√": 0x80, "·": 0x81, "π": 0x82, "θ": 0x83, "α": 0x84, "β": 0x85, "≤": 0x86, "≥": 0x87}
BYTES = {v: k for k, v in SYMBOLS.items()}

# cx_code and it_code, as declared in the headers.
E_EMPTY, E_SYNTAX, E_ZERO_DEN, E_LIMIT, E_TERMS, E_NOT_REAL, E_NEG_MOD = range(1, 8)
E_R_RANGE, E_SAME, E_ANGLE, E_EMPTY_SET, E_ORDER = range(8, 13)
E_CLOSE = 15  # after E_FULL and E_BAD_OP, which only the C tests reach
POINT, CIRCLE, ARG, BISECT = range(4)
OP_EQ, OP_LT, OP_LE, OP_GT, OP_GE, R_LT_LT, R_LE_LT, R_LT_LE, R_LE_LE = range(9)
F_Z, F_A, F_B, F_R, F_THETA, F_ALPHA, F_BETA = range(7)
FIELD = ["z", "a", "b", "r", THETA, ALPHA, BETA]
OP_TEXT = {OP_EQ: "=", OP_LT: "<", OP_LE: LE, OP_GT: ">", OP_GE: GE}

LIMIT = 10**9
FIT = 2**62
FIELD_MAX = 39

# Rounding windows, relative: see the module docstring. Doubles pass through at most a
# few operations, each within 1/2 to 2 ulp; 1e-14 is about 45 ulp, comfortably above.
TIE_DOUBLE = D("1e-14")
TIE_EXACT = D("1e-30")


def encode(text):
    return bytes(SYMBOLS[c] if c in SYMBOLS else ord(c) for c in text)


def decode(raw):
    return "".join(BYTES.get(b, chr(b)) for b in raw)


class Err(Exception):
    def __init__(self, code, message, field=None):
        super().__init__(message)
        self.code, self.message, self.field = code, message, field


# ---------- high precision ----------


def machin_pi():
    def atan_inv(x):
        x = D(x)
        total = term = 1 / x
        n = 3
        sign = -1
        while abs(term) > D("1e-120"):
            term /= x * x
            total += sign * term / n
            n += 2
            sign = -sign
        return total

    return 4 * (4 * atan_inv(5) - atan_inv(239))


PI = machin_pi()


def dec(fr):
    if isinstance(fr, Fraction):
        return D(fr.numerator) / D(fr.denominator)
    return D(fr)


def dsin_cos(x):
    """Taylor series after reducing to a small argument."""
    x = D(x)
    k = int((x / (PI / 2)).to_integral_value())
    w = x - k * (PI / 2)
    if abs(w) < D("1e-70"):  # a multiple of pi/2, up to the error in PI itself
        w = D(0)
    w2 = w * w
    s = t = w
    n = 1
    while abs(t) > D("1e-100") * max(abs(w), D("1e-300")) and t != 0:
        t = -t * w2 / ((n + 1) * (n + 2))
        s += t
        n += 2
    c = t = D(1)
    n = 0
    while abs(t) > D("1e-100"):
        t = -t * w2 / ((n + 1) * (n + 2))
        c += t
        n += 2
    k %= 4
    if k == 0:
        return s, c
    if k == 1:
        return c, -s
    if k == 2:
        return -s, -c
    return -c, s


def datan2(y, x):
    """Newton on the true sine and cosine, from a double start. Principal value."""
    y, x = D(y), D(x)
    start = math.atan2(float(y), float(x))
    r = (x * x + y * y).sqrt()
    a = D(start)
    for _ in range(4):
        s, c = dsin_cos(a)
        a = a + (y * c - x * s) / r
    return a


def fmt(x, sig=10):
    """The decimal format of SPEC section 4, on a sign and exact digits."""
    x = D(x)
    if x == 0:
        return "0"
    neg = x < 0
    a = abs(x)
    e = a.adjusted()
    q = int(a.scaleb(sig - 1 - e).to_integral_value(rounding=ROUND_HALF_UP))
    if q >= 10**sig:
        q //= 10
        e += 1
    digits = str(q).rstrip("0") or "0"
    if -4 <= e < 10:
        if e >= 0:
            whole = digits[: e + 1].ljust(e + 1, "0")
            frac = digits[e + 1 :]
            text = whole + ("." + frac if frac else "")
        else:
            text = "0." + "0" * (-1 - e) + digits
    else:
        text = digits[0] + ("." + digits[1:] if len(digits) > 1 else "")
        text += "E" + ("-" if e < 0 else "+") + str(abs(e)).zfill(2)
    return ("-" if neg else "") + text


# ---------- exact reals: (k, R) with k a Fraction and R square-free ----------


def sqfree_small(n):
    s, r, f = 1, 1, 2
    while f * f <= n:
        e = 0
        while n % f == 0:
            n //= f
            e += 1
        s *= f ** (e // 2)
        if e % 2:
            r *= f
        f += 1
    return s, r * n


def split_rule(n):
    """n = s^2 r with r square-free, or None where SPEC's exact form cannot be settled:
    no factor up to 65535 is left, and what remains is neither a square nor below 2^48."""
    s, r = 1, 1
    for f in range(2, 65536):
        if n == 1:
            break
        if f * f > n:
            r *= n
            n = 1
            break
        e = 0
        while n % f == 0:
            n //= f
            e += 1
        s *= f ** (e // 2)
        if e % 2:
            r *= f
    if n == 1:
        return s, r
    root = math.isqrt(n)
    if root * root == n:
        return s * root, r
    if n < 2**48:
        return s, r * n
    return None


def value_of(k, R):
    return dec(k) * D(R).sqrt()


def real_text(k, R):
    if k == 0:
        return "0"
    sign = "-" if k < 0 else ""
    return sign + mag_text(abs(k), R)


def mag_text(k, R):
    n, d = k.numerator, k.denominator
    if R == 1:
        text = str(n)
    else:
        text = ("" if n == 1 else str(n)) + ROOT + str(R)
    return text + ("" if d == 1 else f"/{d}")


def imag_mag_text(k, R):
    if R == 1 and k.denominator == 1:
        return ("" if k.numerator == 1 else str(k.numerator)) + "i"
    return "(" + mag_text(k, R) + ")i"


def rect_text(re_part, im_part):
    (a, ra), (b, rb) = re_part, im_part
    if b == 0:
        return real_text(a, ra)
    out = "" if a == 0 else real_text(a, ra) + ("+" if b > 0 else "-")
    if a == 0 and b < 0:
        out = "-"
    return out + imag_mag_text(abs(b), rb)


def dec_imag_text(v):
    return "(" + fmt(abs(v)) + ")i"


# ---------- parsing ----------

NUM = r"(?:[0-9]+\.[0-9]*|\.[0-9]+|[0-9]+)"
TERM = re.compile(
    rf"(?:(?P<a>{NUM})(?:/(?P<b>{NUM}))?)?(?P<i1>i)?"
    rf"(?:{ROOT}(?P<N>[0-9]+)(?P<i2>i)?)?(?:/(?P<den>{NUM})(?P<i3>i)?)?"
)
ANGLE = re.compile(rf"([+-]?)(?:({NUM})(?:/({NUM}))?)?({PI_CH})?(?:/({NUM}))?")


def num_frac(text):
    if "." not in text:
        return Fraction(int(text))
    whole, frac = text.split(".")
    return Fraction(int((whole or "0") + frac), 10 ** len(frac))


def too_long(text):
    return text is not None and len(text) > 600


def ratio(a, b, name):
    if too_long(a) or too_long(b):
        raise Err(E_LIMIT, f"{name} is too large (limit 10^9)")
    v = num_frac(a)
    if b is not None:
        w = num_frac(b)
        if w == 0:
            raise Err(E_ZERO_DEN, f"{name} has a zero denominator")
        v /= w
    dotted = "." in a or (b is not None and "." in b)
    places = f"{name} has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3"
    if v.denominator > LIMIT:
        if dotted:
            raise Err(E_LIMIT, places)
        raise Err(E_LIMIT, f"{name} has a denominator over 10^9")
    if v.numerator > LIMIT:
        # The numerator of a small decimal can fail too: only a value over the limit is large.
        if dotted and v <= LIMIT:
            raise Err(E_LIMIT, places)
        raise Err(E_LIMIT, f"{name} is too large (limit 10^9)")
    return v


def scan(text):
    m = TERM.fullmatch(text)
    if not m or text == "":
        return None
    if (m["i1"] is not None) + (m["i2"] is not None) + (m["i3"] is not None) > 1:
        return None
    if m["a"] is None and m["N"] is None and m["i1"] is None:
        # The den can only follow something: "/2" and "/2i" are not terms.
        return None
    return m


def is_imag(m):
    return bool(m["i1"] or m["i2"] or m["i3"])


def term_value(m, neg, name):
    k = ratio(m["a"], m["b"], name) if m["a"] is not None else Fraction(1)
    R = 1
    zero_root = False
    s = 1
    if m["N"] is not None:
        N = int(m["N"])
        if N > LIMIT:
            raise Err(E_LIMIT, f"{name} has a root over 10^9")
        if N == 0:
            zero_root = True
        else:
            s, R = sqfree_small(N)
    if m["den"] is not None:
        w = ratio(m["den"], None, name)
        if w == 0:
            raise Err(E_ZERO_DEN, f"{name} has a zero denominator")
        k /= w
    if zero_root:
        return Fraction(0), 1
    k *= s
    if neg:
        k = -k
    if abs(k.numerator) >= FIT or k.denominator >= FIT:
        raise Err(E_LIMIT, f"{name} is too large")
    return k, (1 if k == 0 else R)


def split_terms(body):
    """Returns the term texts and the sign before each."""
    neg_first = body[:1] == "-"
    if body[:1] in ("+", "-"):
        body = body[1:]
    parts = re.split(r"[+-]", body)
    signs = [neg_first] + [c == "-" for c in re.findall(r"[+-]", body)]
    return parts, signs


def one_real(text, name, not_real):
    parts, signs = split_terms(text)
    ms = [scan(p) for p in parts]
    if any(m is None for m in ms):
        raise Err(E_SYNTAX, f"{name} is not a valid number")
    if len(ms) > 1:
        raise Err(E_TERMS, f"{name}: each part must be one term")
    if is_imag(ms[0]):
        raise Err(E_NOT_REAL, f"{name}{not_real}")
    return term_value(ms[0], signs[0], name)


def parse_real(text, name):
    if text == "":
        raise Err(E_EMPTY, f"{name} is empty")
    return one_real(text, name, " must be a real number")


class Angle:
    """pi multiple, or plain radians with `wraps` whole turns taken off."""

    def __init__(self, is_pi, v):
        self.is_pi, self.v, self.wraps = is_pi or v == 0, v, 0

    def exact(self):
        if self.is_pi:
            return dec(self.v) * PI
        return dec(self.v) - 2 * self.wraps * PI

    def text(self):
        if self.v == 0:
            return "0"
        if self.is_pi:
            n, d = self.v.numerator, self.v.denominator
            out = "-" if n < 0 else ""
            out += "" if abs(n) == 1 else str(abs(n))
            return out + PI_CH + ("" if d == 1 else f"/{d}")
        return fmt(self.exact())

    def dec_text(self):
        return fmt(self.exact())

    def normalised(self):
        out = Angle(self.is_pi, self.v)
        if self.is_pi:
            t = self.v % 2  # in [0, 2)
            out.v = t - 2 if t > 1 else t
        else:
            x = dec(self.v)
            k = int(((x + PI) / (2 * PI)).to_integral_value(rounding="ROUND_FLOOR"))
            # -pi < x - 2k pi <= pi, and equality cannot happen for a rational x != 0.
            out.wraps = k
        return out


def parse_angle(text, name, bad=" is not a valid angle"):
    if text == "":
        raise Err(E_EMPTY, f"{name} is empty")
    m = ANGLE.fullmatch(text)
    if not m or (m[2] is None and m[4] is None):
        raise Err(E_SYNTAX, f"{name}{bad}")
    k = ratio(m[2], m[3], name) if m[2] is not None else Fraction(1)
    if m[5] is not None:
        w = ratio(m[5], None, name)
        if w == 0:
            raise Err(E_ZERO_DEN, f"{name} has a zero denominator")
        k /= w
    if k.numerator > LIMIT or k.denominator > LIMIT:
        raise Err(E_LIMIT, f"{name} is too large (limit 10^9)")
    return Angle(m[4] is not None, -k if m[1] == "-" else k)


# Exact cos on the first quadrant's special angles, as (coefficient, S).
COS_TABLE = {
    Fraction(0): (Fraction(1), 1),
    Fraction(1, 6): (Fraction(1, 2), 3),
    Fraction(1, 4): (Fraction(1, 2), 2),
    Fraction(1, 3): (Fraction(1, 2), 1),
    Fraction(1, 2): (Fraction(0), 1),
}


def exact_cos(t):
    t = abs(t)
    if t > Fraction(1, 2):
        c, s = COS_TABLE[1 - t]
        return -c, s
    return COS_TABLE[t]


def exact_sin(t):
    neg = t < 0
    t = abs(t)
    c, s = COS_TABLE[abs(Fraction(1, 2) - t)]
    return (-c if neg else c), s


def mul_surd(k, R, c, S):
    if c == 0 or k == 0:
        return Fraction(0), 1
    g = math.gcd(R, S)
    return k * c * g, R * S // (g * g)


class Num:
    def __init__(self):
        self.has_rect = self.is_polar = self.has_arg = self.is_zero = False
        self.xre = self.xim = (Fraction(0), 1)
        self.xmod = None
        self.theta = None
        self.arg_pi = None
        self.re = self.im = self.mod = self.arg = D(0)

    def text(self):
        if self.has_rect:
            return rect_text(self.xre, self.xim)
        return real_text(*self.xmod) + "," + self.theta.text()

    def after_z(self):
        if self.is_zero:
            return ""
        if self.has_rect and self.xim[0] == 0:
            return ("+" if self.xre[0] < 0 else "-") + mag_text(abs(self.xre[0]), self.xre[1])
        if self.has_rect and self.xre[0] == 0:
            return ("+" if self.xim[0] < 0 else "-") + imag_mag_text(abs(self.xim[0]), self.xim[1])
        return "-(" + self.text() + ")"

    def modulus(self):
        """(k, R), or None if decimal only."""
        if self.is_polar:
            return self.xmod
        if self.xim[0] == 0 or self.xre[0] == 0:
            k, R = self.xre if self.xim[0] == 0 else self.xim
            return abs(k), R
        total = self.xre[0] ** 2 * self.xre[1] + self.xim[0] ** 2 * self.xim[1]
        if total.numerator.bit_length() > 200:
            return None
        pn = split_rule(total.numerator)
        pd = split_rule(total.denominator)
        if pn is None or pd is None:
            return None
        k = Fraction(pn[0], pd[0] * pd[1])
        R = pn[1] * pd[1]
        if k.numerator >= FIT or k.denominator >= FIT or R >= FIT:
            return None
        return k, R


def rect_arg(z):
    """Exact arg over pi, per SPEC section 4, or None."""
    a, ra = z.xre
    b, rb = z.xim
    if a == 0 and b == 0:
        return None
    if b == 0:
        return Fraction(1) if a < 0 else Fraction(0)
    if a == 0:
        return Fraction(1, 2) if b > 0 else Fraction(-1, 2)
    t2 = (b * b * rb) / (a * a * ra)
    base = {Fraction(1): Fraction(1, 4), Fraction(3): Fraction(1, 3),
            Fraction(1, 3): Fraction(1, 6)}.get(t2)
    if base is None:
        return None
    if a < 0:
        base = 1 - base
    return -base if b < 0 else base


def parse_number(text, name):
    if text == "":
        raise Err(E_EMPTY, f"{name} is empty")
    if text.count(",") > 1:
        raise Err(E_SYNTAX, f"{name} is not a valid number")
    z = Num()
    if "," in text:
        rtext, ttext = text.split(",")
        r = one_real(rtext, name, ": the modulus must be real")
        if r[0] < 0:
            raise Err(E_NEG_MOD, f"{name}: the modulus must not be negative")
        try:
            th = parse_angle(ttext, name, " is not a valid number")
        except Err as e:
            if e.code == E_EMPTY:
                raise Err(E_SYNTAX, f"{name} is not a valid number")
            raise
        th = th.normalised()
        z.is_polar = True
        z.xmod, z.theta = r, th
        z.mod = value_of(*r)
        if r[0] == 0:
            z.has_rect = z.is_zero = True
            return z
        z.arg = th.exact()
        if th.is_pi:
            z.has_arg = True
            z.arg_pi = th.v
            if th.v.denominator in (1, 2, 3, 4, 6):
                xc = mul_surd(r[0], r[1], *exact_cos(th.v))
                xs = mul_surd(r[0], r[1], *exact_sin(th.v))
                if all(abs(p[0].numerator) < FIT and p[0].denominator < FIT and p[1] < FIT
                       for p in (xc, xs)):
                    z.has_rect = True
                    z.xre, z.xim = xc, xs
        if z.has_rect:
            z.re, z.im = value_of(*z.xre), value_of(*z.xim)
        else:
            s, c = dsin_cos(z.arg)
            z.re, z.im = z.mod * c, z.mod * s
        return z

    parts, signs = split_terms(text)
    ms = [scan(p) for p in parts]
    if any(m is None for m in ms):
        raise Err(E_SYNTAX, f"{name} is not a valid number")
    if len(ms) > 2 or (len(ms) == 2 and is_imag(ms[0]) == is_imag(ms[1])):
        raise Err(E_TERMS, f"{name}: each part must be one term")
    for m, sign in zip(ms, signs):
        v = term_value(m, sign, name)
        if is_imag(m):
            z.xim = v
        else:
            z.xre = v
    z.has_rect = True
    z.is_zero = z.xre[0] == 0 and z.xim[0] == 0
    z.re, z.im = value_of(*z.xre), value_of(*z.xim)
    z.mod = (z.re * z.re + z.im * z.im).sqrt()
    z.arg_pi = rect_arg(z)
    z.has_arg = z.arg_pi is not None
    if z.has_arg:
        z.arg = dec(z.arg_pi) * PI
    elif not z.is_zero:
        z.arg = datan2(z.im, z.re)
    return z


def same_number(p, q):
    if p.has_rect and q.has_rect:
        return p.xre == q.xre and p.xim == q.xim
    if p.is_polar and q.is_polar and p.has_arg and q.has_arg:
        return p.xmod == q.xmod and p.arg_pi == q.arg_pi
    size = abs(p.re) + abs(p.im) + abs(q.re) + abs(q.im)
    return abs(p.re - q.re) + abs(p.im - q.im) <= D("1e-13") * size


# ---------- items ----------


def preview(d):
    def abs_of(text, name):
        try:
            return "|z" + parse_number(text, name).after_z() + "|"
        except Err:
            return "|z-?|"

    def arg_of(text):
        try:
            tail = parse_number(text, "a")
        except Err:
            return "arg(z-?)"
        return "arg z" if tail.is_zero else "arg(z" + tail.after_z() + ")"

    def angle_of(text, norm):
        try:
            a = parse_angle(text, "x")
        except Err:
            return "?"
        return (a.normalised() if norm else a).text()

    t, op = d["type"], d["op"]
    f = d["text"]
    if t == POINT:
        try:
            return "z = " + parse_number(f[F_Z], "z").text()
        except Err:
            return "z = ?"
    if t == CIRCLE:
        try:
            r = real_text(*parse_real(f[F_R], "r"))
        except Err:
            r = "?"
        return f"{abs_of(f[F_A], 'a')} {OP_TEXT[op]} {r}"
    if t == ARG:
        if op >= R_LT_LT:
            left = LE if op in (R_LE_LT, R_LE_LE) else "<"
            right = LE if op in (R_LT_LE, R_LE_LE) else "<"
            return (f"{angle_of(f[F_ALPHA], False)} {left} {arg_of(f[F_A])} {right} "
                    f"{angle_of(f[F_BETA], False)}")
        return f"{arg_of(f[F_A])} {OP_TEXT[op]} {angle_of(f[F_THETA], op == OP_EQ)}"
    return f"{abs_of(f[F_A], 'a')} {OP_TEXT[op]} {abs_of(f[F_B], 'b')}"


def bad(code, field, message):
    return Err(code, message, field)


def field_num(d, f):
    try:
        return parse_number(d["text"][f], FIELD[f])
    except Err as e:
        raise bad(e.code, f, e.message)


def field_angle(d, f):
    try:
        return parse_angle(d["text"][f], FIELD[f])
    except Err as e:
        raise bad(e.code, f, e.message)


def angle_order(a, b):
    """Exact comparison through high precision: pi is irrational, so equal means equal."""
    if a.is_pi == b.is_pi:
        return (a.v > b.v) - (a.v < b.v)
    x, y = a.exact(), b.exact()
    return (x > y) - (x < y)


def in_range(a, f):
    if abs(a.exact()) > PI:
        raise bad(E_ANGLE, f, f"{FIELD[f]} must be from -{PI_CH} to {PI_CH}")


def midpoint_text(p, q):
    def part(x, y):
        (a, ra), (b, rb) = x, y
        if a == 0:
            R = rb
        elif b == 0 or ra == rb:
            R = ra
        else:
            return None
        k = (a + b) / 2
        if abs(k.numerator) >= FIT or k.denominator >= FIT:
            return None
        return k, (1 if k == 0 else R)

    px = part(p.xre, q.xre) if p.has_rect and q.has_rect else None
    py = part(p.xim, q.xim) if p.has_rect and q.has_rect else None
    re_v, im_v = (p.re + q.re) / 2, (p.im + q.im) / 2
    if px and py:
        return rect_text(px, py)
    if px and not py:
        head = "" if px[0] == 0 else real_text(*px) + ("+" if im_v >= 0 else "")
        return head + ("-" if im_v < 0 else "") + dec_imag_text(im_v)
    if py and not px:
        if py[0] == 0:
            return fmt(re_v)
        return fmt(re_v) + ("+" if py[0] > 0 else "-") + imag_mag_text(abs(py[0]), py[1])
    if im_v == 0:
        return fmt(re_v)
    head = "" if re_v == 0 else fmt(re_v) + ("+" if im_v > 0 else "")
    return head + ("-" if im_v < 0 else "") + dec_imag_text(im_v)


def closeness(p, q):
    """How far apart a and b are, as a fraction of the coordinates that carry rounding."""
    rect = p.has_rect and q.has_rect
    size = D(0)
    if not rect or p.xre != q.xre:
        size += abs(p.re) + abs(q.re)
    if not rect or p.xim != q.xim:
        size += abs(p.im) + abs(q.im)
    dist = abs(q.re - p.re) + abs(q.im - p.im)
    return dist / size if size != 0 else D(1)


def too_close_to_draw(p, q):
    return closeness(p, q) <= D("1e-12")


def closeness_is_a_tie(p, q):
    """The C code's test is on doubles, so at the limit either answer is right: the rounding
    of a difference this small is up to about 1e-4 of it."""
    return abs(closeness(p, q) - D("1e-12")) <= D("1e-15")


def in_words(z):
    """A polar number has its own comma, so it gets brackets among words."""
    return z.text() if z.has_rect else f"({z.text()})"


def exact_line(p, q):
    """The exact line if its equation is rational, whatever a and b are; otherwise None.
    suite_exact_lines also checks each printed line against |z-a| = |z-b| directly."""
    def diff(x, y):
        (a, ra), (b, rb) = x, y
        if a == 0:
            R = rb
        elif b == 0 or ra == rb:
            R = ra
        else:
            return None
        k = b - a
        return k, (1 if k == 0 else R)

    def frac(v):
        return str(v.numerator) if v.denominator == 1 else f"{v.numerator}/{v.denominator}"

    if not (p.has_rect and q.has_rect):
        return None
    ex, ey = diff(p.xre, q.xre), diff(p.xim, q.xim)
    if ex is None or ey is None:
        return None
    (dx, rx), (dy, ry) = ex, ey
    # 2 dx x + 2 dy y = |b|^2 - |a|^2, and every square there is rational.
    half = ((q.xre[0] ** 2 * q.xre[1] - p.xre[0] ** 2 * p.xre[1]) +
            (q.xim[0] ** 2 * q.xim[1] - p.xim[0] ** 2 * p.xim[1])) / 2
    # Too long for one row of the Info screen (42): decimals, from the exact m and c.
    def fit(exact, decimal):
        return exact if len(exact) <= 42 else decimal

    def dec(v):
        return fmt(D(v.numerator) / D(v.denominator), 6)

    if dy == 0:
        if rx != 1 and half != 0:
            return None
        return fit("x = " + frac(half / dx), "x = " + dec(half / dx))
    if (dx != 0 and rx != ry) or (ry != 1 and half != 0):
        return None
    m = -dx / dy
    c = half / dy
    if m == 0:
        return fit("y = " + frac(c), "y = " + dec(c))
    am = abs(m)
    if am == 1:
        ms = ""
    elif am.denominator == 1:
        ms = str(am.numerator)
    else:
        ms = "(" + frac(am) + ")"
    out = "y = " + ("-" if m < 0 else "") + ms + "x"
    long_form = "y = " + ("-" if m < 0 else "") + ("" if am == 1 else dec(am)) + "x"
    if c != 0:
        out += (" + " if c > 0 else " - ") + frac(abs(c))
        long_form += (" + " if c > 0 else " - ") + dec(abs(c))
    return fit(out, long_form)


def cartesian_text(p, q):
    exact = exact_line(p, q)
    if exact is not None:
        return exact
    dx, dy = q.re - p.re, q.im - p.im
    mx, my = (p.re + q.re) / 2, (p.im + q.im) / 2
    size = abs(dx) + abs(dy)
    tiny = D("1e-13")
    if abs(dy) <= tiny * size:
        return "x = " + fmt(mx, 6)
    if abs(dx) <= tiny * size:
        return "y = " + fmt(my, 6)
    m = -dx / dy
    pmx = m * mx
    c = my - pmx
    out = "y = "
    if abs(m + 1) <= tiny:
        out += "-"
    elif abs(m - 1) > tiny:
        out += ("-" if m < 0 else "") + fmt(abs(m), 6)
    out += "x"
    aa, bb = p.re * p.re + p.im * p.im, q.re * q.re + q.im * q.im
    if abs(c) > D("1e-9") * (abs(my) + abs(pmx)) and abs(bb - aa) > D("4e-15") * (aa + bb):
        out += (" - " if c < 0 else " + ") + fmt(abs(c), 6)
    return out


def with_decimal(exact, decimal):
    return exact if exact == decimal else f"{exact} = {decimal}"


def exact_decimal(k, R):
    return fmt(value_of(k, R))


def validate(d):
    """Returns (info lines, geometry); raises Err with the field."""
    t, op = d["type"], d["op"]
    number = d["number"]
    g = dict(x=D(0), y=D(0), x2=D(0), y2=D(0), mx=D(0), my=D(0), r=D(0), a1=D(0), a2=D(0),
             c1=D(0), s1=D(0), c2=D(0), s2=D(0), region=0, outside=0, solid=0, solid1=0,
             solid2=0, full=0, side_b=0, line=0)
    pre = preview(d)
    strict = op in (OP_LT, OP_GT)
    if t == POINT:
        z = field_num(d, F_Z)
        g["x"], g["y"] = z.re, z.im
        g["line"] = 1 if d["line"] else 0
        name = f"z{number}"
        lines = [f"{name} = {z.text()}"]
        if not z.has_rect:
            lines.append(f"{name} = {fmt(z.re)}" + ("+" if z.im > 0 else "-") + dec_imag_text(z.im))
        m = z.modulus()
        if m is not None:
            lines.append(f"|{name}| = " + with_decimal(real_text(*m), exact_decimal(*m)))
        else:
            lines.append(f"|{name}| = " + fmt(z.mod))
        if z.is_zero:
            lines.append(f"arg {name} undefined")
        elif z.has_arg:
            a = Angle(True, z.arg_pi)
            lines.append(f"arg {name} = " + with_decimal(a.text(), a.dec_text()))
        else:
            lines.append(f"arg {name} = " + fmt(z.arg))
        return lines, g, [z]
    if t == CIRCLE:
        a = field_num(d, F_A)
        try:
            r = parse_real(d["text"][F_R], "r")
        except Err as e:
            raise bad(e.code, F_R, e.message)
        if r[0] <= 0:
            raise bad(E_R_RANGE, F_R, "r must be positive")
        g["x"], g["y"], g["r"] = a.re, a.im, value_of(*r)
        g["region"] = int(op != OP_EQ)
        g["outside"] = int(op in (OP_GT, OP_GE))
        g["solid"] = int(not strict)
        lines = [pre, f"Centre {in_words(a)}, radius {real_text(*r)}"]
        if op != OP_EQ:
            lines.append(("Outside" if g["outside"] else "Inside") + " the circle, boundary " +
                         ("excluded" if strict else "included"))
        return lines, g, [a]
    if t == ARG:
        a = field_num(d, F_A)
        g["x"], g["y"] = a.re, a.im
        mpi, ppi = Angle(True, Fraction(-1)), Angle(True, Fraction(1))
        if op == OP_EQ:
            th = field_angle(d, F_THETA).normalised()
            g["a1"] = th.exact()
            g["s1"], g["c1"] = dsin_cos(g["a1"])
            g["solid"] = 1
            lines = [pre, f"Half-line from {in_words(a)}, angle {th.text()}", "Vertex excluded"]
            return lines, g, [a]
        if op >= R_LT_LT:
            lo = field_angle(d, F_ALPHA)
            in_range(lo, F_ALPHA)
            hi = field_angle(d, F_BETA)
            in_range(hi, F_BETA)
            if angle_order(lo, hi) >= 0:
                raise bad(E_ORDER, F_ALPHA, f"{ALPHA} must be less than {BETA}")
            inc1, inc2 = op in (R_LE_LT, R_LE_LE), op in (R_LT_LE, R_LE_LE)
        else:
            th = field_angle(d, F_THETA)
            in_range(th, F_THETA)
            if op in (OP_LT, OP_LE):
                if th.is_pi and th.v == -1:
                    raise bad(E_EMPTY_SET, F_THETA,
                              f"{THETA} = -{PI_CH} leaves nothing: no arg is below it")
                lo, hi, inc1, inc2 = mpi, th, False, op == OP_LE
            else:
                if th.is_pi and th.v == 1:
                    # > has an empty set. >= has just the ray at pi, which is no wedge.
                    raise bad(E_EMPTY_SET, F_THETA,
                              f"{THETA} = {PI_CH} leaves nothing: no arg is above it" if op == OP_GT
                              else f"{THETA} = {PI_CH} is no wedge: use = for the half-line")
                lo, hi, inc1, inc2 = th, ppi, op == OP_GE, True
        at_lo = lo.is_pi and lo.v == -1
        at_hi = hi.is_pi and hi.v == 1
        g["region"] = 1
        g["a1"], g["a2"] = lo.exact(), hi.exact()
        g["s1"], g["c1"] = dsin_cos(g["a1"])
        g["s2"], g["c2"] = dsin_cos(g["a2"])
        g["solid1"] = int(inc1 and not at_lo)
        g["solid2"] = int(inc2)
        g["full"] = int(at_lo and at_hi)
        lines = [pre, f"Wedge from {in_words(a)}, angles {lo.text()} to {hi.text()}", "Vertex excluded"]
        return lines, g, [a]
    p = field_num(d, F_A)
    q = field_num(d, F_B)
    if same_number(p, q):
        raise bad(E_SAME, F_B, "a and b must be different")
    if too_close_to_draw(p, q):
        raise bad(E_CLOSE, F_B, "a and b are too close to draw")
    g["x"], g["y"], g["x2"], g["y2"] = p.re, p.im, q.re, q.im
    g["mx"], g["my"] = (p.re + q.re) / 2, (p.im + q.im) / 2
    g["region"] = int(op != OP_EQ)
    g["side_b"] = int(op in (OP_GT, OP_GE))
    g["solid"] = int(not strict)
    lines = [pre, "Perpendicular bisector of a and b", "Midpoint " + midpoint_text(p, q),
             cartesian_text(p, q)]
    if op != OP_EQ:
        lines.append("Side containing b" if g["side_b"] else "Side containing a")
    return lines, g, [p, q]


# ---------- the CLI ----------


class Cli:
    def __init__(self, path):
        self.path = path

    def run(self, lines):
        payload = b"".join(encode(line) + b"\n" for line in lines)
        out = subprocess.run([self.path, "--batch"], input=payload, stdout=subprocess.PIPE,
                             timeout=1800).stdout
        rows = [decode(r) for r in out.split(b"\n")]
        if rows and rows[-1] == "":
            rows.pop()
        if len(rows) != len(lines):
            raise SystemExit(f"CLI gave {len(rows)} rows for {len(lines)} lines")
        return rows


class Report:
    def __init__(self):
        self.checks = 0
        self.fails = 0
        self.ties = 0
        self.shown = 0

    def ok(self, cond, what, *detail):
        self.checks += 1
        if cond:
            return True
        self.fails += 1
        if self.shown < 40:
            self.shown += 1
            print("FAIL", what.encode("ascii", "backslashreplace").decode())
            for x in detail:
                print("   ", str(x).encode("ascii", "backslashreplace").decode())
        return False

    def decimal(self, got, true, window, what):
        """got is text; true the high-precision value. Within window of a tie, one unit off
        is allowed, and only then."""
        self.checks += 1
        want = fmt(true)
        if got == want:
            return True
        lo, hi = fmt(true * (1 - window)), fmt(true * (1 + window))
        # An exact path holding a value that terminates, such as 12345678.125, has no
        # rounding to excuse: that is a true tie, and half up decides it. Only irrational
        # values, which never terminate at this precision, may use the window.
        terminates = len(true.normalize().as_tuple().digits) <= 30
        if got in (lo, hi) and (lo != want or hi != want) and not (window <= TIE_EXACT and terminates):
            self.ties += 1
            return True
        self.fails += 1
        if self.shown < 40:
            self.shown += 1
            print("FAIL", what.encode("ascii", "backslashreplace").decode())
            print(f"    got {got} want {want} true {true:.30e}".encode("ascii", "replace").decode())
        return False

    def near(self, got, true, rel, what, floor=D(0)):
        got = D(got)
        self.checks += 1
        err = abs(got - true)
        if err <= rel * abs(true) or err <= floor or (true == 0 and got == 0):
            return True
        self.fails += 1
        if self.shown < 40:
            self.shown += 1
            print("FAIL", what.encode("ascii", "backslashreplace").decode())
            print(f"    got {got:.20e} true {true:.20e}")
        return False


REL_DOUBLE = D("1e-14")


def check_number(rep, text, row):
    f = row.split("\t")
    try:
        z = parse_number(text, "z")
    except Err as e:
        rep.ok(f[0] == "ERR" and f[1] == str(e.code) and f[2] == e.message,
               f"error for {text!r}", row, (e.code, e.message))
        return None
    if not rep.ok(f[0] == "OK" and len(f) == 14, f"expected OK for {text!r}", row):
        return None
    (_, lst, after, flags, re_t, im_t, mod_t, mod_d, arg_t, arg_d, re_g, im_g, mod_g, arg_g) = f
    rep.ok(lst == z.text(), f"list form of {text!r}", lst, z.text())
    rep.ok(after == z.after_z(), f"after z of {text!r}", after, z.after_z())
    want_flags = "%d%d%d%d" % (z.has_rect, z.is_polar, z.has_arg, z.is_zero)
    rep.ok(flags == want_flags, f"flags of {text!r}", flags, want_flags)
    if z.has_rect:
        rep.ok(re_t == real_text(*z.xre), f"re of {text!r}", re_t, real_text(*z.xre))
        rep.ok(im_t == real_text(*z.xim), f"im of {text!r}", im_t, real_text(*z.xim))
    else:
        rep.decimal(re_t, z.re, TIE_DOUBLE, f"decimal re of {text!r}")
        rep.decimal(im_t, z.im, TIE_DOUBLE, f"decimal im of {text!r}")
    m = z.modulus()
    if m is not None:
        rep.ok(mod_t == real_text(*m), f"modulus of {text!r}", mod_t, real_text(*m))
        v = value_of(*m)
        rep.decimal(mod_d, v, TIE_EXACT if m[1] == 1 else TIE_DOUBLE, f"modulus decimal of {text!r}")
    else:
        rep.ok(mod_t == "", f"modulus must be decimal for {text!r}", mod_t)
        rep.decimal(mod_d, z.mod, TIE_DOUBLE, f"modulus decimal of {text!r}")
    if z.is_zero:
        rep.ok(arg_t == "" and arg_d == "undefined", f"arg of zero {text!r}", arg_t, arg_d)
    elif z.has_arg:
        want = Angle(True, z.arg_pi)
        rep.ok(arg_t == want.text(), f"arg of {text!r}", arg_t, want.text())
        rep.decimal(arg_d, want.exact(), TIE_EXACT, f"arg decimal of {text!r}")
    else:
        rep.ok(arg_t == "", f"arg must be decimal for {text!r}", arg_t)
        rep.decimal(arg_d, z.arg, TIE_EXACT if z.is_polar else TIE_DOUBLE, f"arg decimal of {text!r}")
    rep.near(re_g, z.re, REL_DOUBLE, f"re double of {text!r}")
    rep.near(im_g, z.im, REL_DOUBLE, f"im double of {text!r}")
    rep.near(mod_g, z.mod, REL_DOUBLE, f"mod double of {text!r}")
    rep.near(arg_g, z.arg, REL_DOUBLE, f"arg double of {text!r}")
    return f


def check_angle(rep, text, row):
    f = row.split("\t")
    try:
        a = parse_angle(text, THETA)
    except Err as e:
        rep.ok(f[0] == "ERR" and f[1] == str(e.code) and f[2] == e.message,
               f"angle error for {text!r}", row, (e.code, e.message))
        return
    if not rep.ok(f[0] == "OK" and len(f) == 12, f"expected angle OK for {text!r}", row):
        return
    rep.ok(f[1] == str(int(a.is_pi)), f"is_pi {text!r}", f[1])
    rep.ok(int(f[2]) == a.v.numerator and int(f[3]) == a.v.denominator, f"n/d of {text!r}", f[2], f[3])
    rep.ok(f[4] == a.text(), f"angle text {text!r}", f[4], a.text())
    rep.decimal(f[5], a.exact(), TIE_EXACT, f"angle decimal {text!r}")
    rep.near(f[6], a.exact(), REL_DOUBLE, f"angle value {text!r}")
    b = a.normalised()
    rep.ok(f[7] == b.text(), f"normalised text {text!r}", f[7], b.text())
    rep.decimal(f[8], b.exact(), TIE_EXACT, f"normalised decimal {text!r}")
    rep.near(f[9], b.exact(), REL_DOUBLE, f"normalised value {text!r}")
    rep.ok(-PI < b.exact() <= PI, f"normalised range {text!r}", b.exact())
    s, c = dsin_cos(a.exact())
    rep.near(f[10], s, REL_DOUBLE, f"sin of {text!r}")
    rep.near(f[11], c, REL_DOUBLE, f"cos of {text!r}")


def check_real(rep, text, row):
    f = row.split("\t")
    try:
        k, R = parse_real(text, "r")
    except Err as e:
        rep.ok(f[0] == "ERR" and f[1] == str(e.code) and f[2] == e.message,
               f"real error for {text!r}", row, (e.code, e.message))
        return
    if not rep.ok(f[0] == "OK", f"expected real OK for {text!r}", row):
        return
    rep.ok(f[1] == real_text(k, R), f"real text {text!r}", f[1], real_text(k, R))
    rep.decimal(f[2], value_of(k, R), TIE_EXACT if R == 1 else TIE_DOUBLE, f"real decimal {text!r}")
    rep.near(f[3], value_of(k, R), REL_DOUBLE, f"real value {text!r}")


NUMBER_TOKEN = re.compile(r"-?[0-9]+(?:\.[0-9]+)?(?:E[+-][0-9]+)?")


LINE_FORM = re.compile(r"y = (-?)([^x]*)x(?: ([+-]) (.+))?")


def same_line(got, want, scale):
    """Two slope-intercept lines: slopes to 6 figures, intercepts also to within rounding
    of the terms they came from, which may cancel almost completely."""
    a, b = LINE_FORM.fullmatch(got), LINE_FORM.fullmatch(want)
    if not a or not b:
        return False

    def parts(m):
        slope = D(m[2]) if m[2] else D(1)
        c = D(m[4]) if m[4] else D(0)
        return (-slope if m[1] else slope), (-c if m[3] == "-" else c)

    (ma, ca), (mb, cb) = parts(a), parts(b)
    return abs(ma - mb) <= D("2e-5") * abs(mb) and abs(ca - cb) <= D("2e-5") * abs(cb) + scale


_NUM = r"[0-9]+(?:\.[0-9]+)?(?:E[+-][0-9]+)?"
_MID_RE_FIRST = re.compile(rf"Midpoint (-?)({_NUM})([+-])(\(.*\)i|[0-9]*i)")
_MID_IM_LAST = re.compile(rf"Midpoint (.+)[+-]\(({_NUM})\)i")
_MID_IM_ONLY = re.compile(rf"Midpoint -?\(({_NUM})\)i")
_MID_RE_ONLY = re.compile(rf"Midpoint -?({_NUM})")


def drop_noise_terms(line, floor):
    """A midpoint decimal part at or below floor is rounding noise, and doubles may have
    cancelled it to exactly 0, which has no term at all. Remove such a term from the text.
    Only a plain decimal part can go; exact parts contain no such small number."""
    if not line.startswith("Midpoint ") or floor <= 0:
        return line
    m = _MID_IM_LAST.fullmatch(line)
    if m and D(m[2]) <= floor:
        line = "Midpoint " + m[1]
    m = _MID_RE_FIRST.fullmatch(line)
    if m and D(m[2]) <= floor:
        line = "Midpoint " + ("-" if m[3] == "-" else "") + m[4]
    m = _MID_IM_ONLY.fullmatch(line) or _MID_RE_ONLY.fullmatch(line)
    if m and D(m[1]) <= floor:
        line = "Midpoint 0"
    return line


def loosely_same(got, want, sig6=False, floor=D(0)):
    """Same text, except that decimals may differ in their last place near a tie, or by
    floor where doubles cancel and only absolute accuracy can remain."""
    if got == want:
        return True
    got, want = drop_noise_terms(got, floor), drop_noise_terms(want, floor)
    if got == want:
        return True
    if sig6 and got.startswith("y = ") and "x" in got and "x" in want and same_line(got, want, floor):
        return True
    a, b = NUMBER_TOKEN.split(got), NUMBER_TOKEN.split(want)
    if a != b:
        return False
    for x, y in zip(NUMBER_TOKEN.findall(got), NUMBER_TOKEN.findall(want)):
        if x == y:
            continue
        if "." not in x + y and "E" not in x + y:
            return False
        vx, vy = D(x), D(y)
        unit = abs(vy) * D("2e-5" if sig6 else "2e-9")
        if abs(vx - vy) > unit + floor:
            return False
    return True


def item_line(d):
    t = d["text"]
    return "I\t%d\t%d\t%d\t%d\t%s" % (d["type"], d["op"], d["line"], d["number"], "\t".join(t))


def check_item(rep, d, row):
    want_pre = preview(d)
    f = row.split("\t")
    label = "item " + item_line(d).replace("\t", "|")
    rep.ok(f[0] == want_pre, f"preview: {label}", f[0], want_pre)
    try:
        lines, g, nums = validate(d)
    except Err as e:
        rep.ok(f[1] == "ERR" and f[2] == str(e.code) and f[3] == str(e.field) and f[4] == e.message,
               f"validation error: {label}", row, (e.code, e.field, e.message))
        return
    if not rep.ok(f[1] == "OK" and len(f) == 17, f"expected valid: {label}", row):
        return
    got_lines = f[2].split("\x1f")
    # Exact parts keep relative accuracy. Only decimal polar parts can cancel to noise.
    floor = D(0)
    if any(not z.has_rect for z in nums):
        floor = D("1e-14") * (abs(g["x"]) + abs(g["x2"]) + abs(g["y"]) + abs(g["y2"]))
    rep.ok(len(got_lines) == len(lines) and
           all(loosely_same(x, y, "Midpoint" not in y and ("x =" in y or "y =" in y), floor)
               for x, y in zip(got_lines, lines)),
           f"info: {label}", got_lines, lines)
    names = ["x", "y", "x2", "y2", "mx", "my", "r", "a1", "a2", "c1", "s1", "c2", "s2"]
    # A midpoint adds two doubles, so when they cancel only absolute accuracy remains.
    floors = {"mx": D("1e-14") * (abs(g["x"]) + abs(g["x2"])), "my": D("1e-14") * (abs(g["y"]) + abs(g["y2"]))}
    for i, name in enumerate(names):
        rep.near(f[3 + i], g[name], REL_DOUBLE, f"geometry {name}: {label}", floors.get(name, D(0)))
    want_flags = "%d%d%d%d%d%d%d%d" % (g["region"], g["outside"], g["solid"], g["solid1"], g["solid2"],
                                       g["full"], g["side_b"], g["line"])
    rep.ok(f[16] == want_flags, f"flags: {label}", f[16], want_flags)


# ---------- generators ----------

COEFS = [Fraction(0), Fraction(1), Fraction(2), Fraction(3), Fraction(4), Fraction(5), Fraction(7),
         Fraction(1, 2), Fraction(1, 3), Fraction(2, 3), Fraction(3, 4), Fraction(5, 6), Fraction(1, 4),
         Fraction(1, 7), Fraction(10), Fraction(100), Fraction(12), Fraction(1, 10), Fraction(3, 2),
         Fraction(LIMIT), Fraction(1, LIMIT), Fraction(999999937), Fraction(1, 999999937),
         Fraction(999999937, 999999929), Fraction(LIMIT - 1, LIMIT), Fraction(46341), Fraction(65537)]
RADS = [1, 1, 1, 1, 2, 3, 5, 6, 7, 8, 10, 12, 18, 27, 50, 72, 100, 1000, 999999937, LIMIT, 999950884,
        46341**2, 65537, 2 * 3 * 5 * 7 * 11 * 13 * 17 * 19 * 23]


def frac_text(rng, v):
    """Some spelling of a non-negative rational."""
    n, d = v.numerator, v.denominator
    if d == 1:
        if rng.random() < 0.1 and n <= LIMIT // 2:
            return f"{2 * n}/2"
        return str(n)
    if (d == 2 or d == 4 or d == 5 or d == 8 or d == 10) and rng.random() < 0.5:
        s = str(D(n) / D(d))
        return s
    return f"{n}/{d}"


def term_text(rng, coef, N, imag):
    """A spelling of coef * sqrt(N) (times i), with any grammar position."""
    n, d = coef.numerator, coef.denominator
    root = "" if N is None else f"{ROOT}{N}"
    forms = []
    if root:
        c = "" if coef == 1 else frac_text(rng, coef)
        forms.append(c + root + ("i" if imag else ""))
        if imag:
            forms.append(c + "i" + root)
        if d > 1 and d <= LIMIT:
            nt = "" if n == 1 else str(n)
            forms.append(nt + root + ("i" if imag else "") + f"/{d}")
            if imag:
                forms.append(nt + root + f"/{d}i")
    elif imag:
        c = "" if coef == 1 else frac_text(rng, coef)
        forms.append(c + "i")
        if d > 1:
            nt = "" if n == 1 else str(n)
            forms.append(nt + "i" + f"/{d}")
            forms.append(f"{n}/{d}i")
    else:
        forms.append(frac_text(rng, coef))
    return rng.choice(forms)


def random_real_truth(rng):
    return rng.choice(COEFS), rng.choice(RADS)


def random_rect(rng):
    """Text and the true (re, im) as Decimals, chosen before any parsing."""
    c1, n1 = random_real_truth(rng)
    c2, n2 = random_real_truth(rng)
    if rng.random() < 0.65:
        c1 = Fraction(rng.randint(0, 20), rng.randint(1, 9))
        c2 = Fraction(rng.randint(0, 20), rng.randint(1, 9))
        n1 = rng.choice([1, 1, 2, 3, 5, 6, 7, 8, 12])
        n2 = rng.choice([1, 1, 2, 3, 5, 6, 7, 8, 12])
    s1 = rng.choice([1, -1])
    s2 = rng.choice([1, -1])
    r1 = term_text(rng, c1, None if n1 == 1 else n1, False)
    r2 = term_text(rng, c2, None if n2 == 1 else n2, True)
    re_v = s1 * dec(c1) * D(n1).sqrt()
    im_v = s2 * dec(c2) * D(n2).sqrt()
    choice = rng.random()
    if choice < 0.1:
        return ("-" if s1 < 0 else "") + r1, re_v, D(0)
    if choice < 0.2:
        return ("-" if s2 < 0 else "") + r2, D(0), im_v
    a, b = ("-" if s1 < 0 else "") + r1, ("-" if s2 < 0 else "+") + r2
    if rng.random() < 0.25:
        a, b = ("-" if s2 < 0 else "") + r2, ("-" if s1 < 0 else "+") + r1
    return a + b, re_v, im_v


def random_angle_text(rng):
    """Text and true radians."""
    kind = rng.random()
    if kind < 0.6:
        q = rng.choice([1, 2, 3, 4, 5, 6, 8, 12, 7, 9, 10, 180, 360, LIMIT, 999999937])
        p = rng.randint(-4 * min(q, 1000), 4 * min(q, 1000))
        v = Fraction(p, q)
        sign = "-" if v < 0 else ""
        a = abs(v)
        n, d = a.numerator, a.denominator
        choice = rng.random()
        if n == 0:
            return sign + "0" + PI_CH, D(0)
        if choice < 0.5:
            t = ("" if n == 1 else str(n)) + PI_CH + ("" if d == 1 else f"/{d}")
        elif choice < 0.8:
            t = (str(n) if d == 1 else f"{n}/{d}") + PI_CH
        else:
            t = str(D(n) / D(d)) + PI_CH if d in (2, 4, 5, 8, 10) else f"{n}{PI_CH}/{d}"
        return sign + t, dec(v) * PI
    if kind < 0.8:
        x = D(rng.randint(-40000, 40000)) / 1000
        return str(x), x
    if kind < 0.9:
        q = rng.randint(1, 1000)
        p = rng.randint(-20000, 20000)
        return f"{p}/{q}" if p >= 0 else f"-{-p}/{q}", D(p) / D(q)
    x = rng.choice(["3.14159265", "-3.14159265", "3.14159266", "-3.14159266", "6.28318531",
                    "1000000000", "-1000000000", "411557987/131002976", "245850922/78256779",
                    "-245850922/78256779", "1/1000000000", "0", "0.0", "1.5707963"])
    return x, (D(x.split("/")[0]) / D(x.split("/")[1])) if "/" in x else D(x)


def random_polar(rng):
    c, n = random_real_truth(rng)
    if rng.random() < 0.7:
        c, n = Fraction(rng.randint(0, 9), rng.randint(1, 4)), rng.choice([1, 1, 2, 3, 5, 6, 8])
    r = term_text(rng, c, None if n == 1 else n, False)
    th, v = random_angle_text(rng)
    return f"{r},{th}", dec(c) * D(n).sqrt(), v


ALPHABET = list("0123456789") + list("..//++--ii,,") + [ROOT, ROOT, PI_CH, PI_CH, "x", " ", "(", ")", "e", THETA]


def mutate(rng, text):
    s = list(text)
    for _ in range(rng.randint(1, 2)):
        kind = rng.random()
        pos = rng.randint(0, len(s))
        if kind < 0.4:
            s.insert(pos, rng.choice(ALPHABET))
        elif kind < 0.8 and s:
            del s[min(pos, len(s) - 1)]
        elif s:
            s[min(pos, len(s) - 1)] = rng.choice(ALPHABET)
    return "".join(s)


# ---------- reading the model's own text back ----------

READ_TERM = re.compile(rf"(?P<c>[0-9]+)?(?:{ROOT}(?P<R>[0-9]+))?(?:/(?P<d>[0-9]+))?")


def read_real(text):
    """Evaluates 3, -3/4, 3√2/4, √3/2 to (k, R). Refuses anything else."""
    neg = text.startswith("-")
    body = text[1:] if neg else text
    m = READ_TERM.fullmatch(body)
    if not m or body == "":
        raise ValueError(f"unreadable real {text!r}")
    k = Fraction(int(m["c"]) if m["c"] else 1, int(m["d"]) if m["d"] else 1)
    return (-k if neg else k), int(m["R"]) if m["R"] else 1


def read_pi(text):
    """Evaluates 0, π, -π, π/3, -3π/4 to a Fraction of pi."""
    if text == "0":
        return Fraction(0)
    m = re.fullmatch(rf"(-?)([0-9]*){PI_CH}(?:/([0-9]+))?", text)
    if not m:
        raise ValueError(f"unreadable arg {text!r}")
    v = Fraction(int(m[2]) if m[2] else 1, int(m[3]) if m[3] else 1)
    return -v if m[1] else v


def is_square_free(n):
    f = 2
    while f * f <= n:
        if n % (f * f) == 0:
            return False
        if n % f == 0:
            n //= f
        f += 1 if f < 3 else 2
        if f > 100000:
            return True  # a large remainder: checked only to here
    return True


def check_truth(rep, text, f, re_v, im_v, polar):
    """f is the CLI row; re_v, im_v the generator's values, untouched by either parser."""
    (_, _, _, flags, re_t, im_t, mod_t, mod_d, arg_t, arg_d) = f[:10]
    z_true = complex(float(re_v) + 0.0, float(im_v) + 0.0)  # +0.0 clears a negative zero
    abs_true = abs(z_true)
    phase_true = cmath.phase(z_true)
    tol = 2e-12
    has_rect = flags[0] == "1"
    try:
        if has_rect:
            kr, Rr = read_real(re_t)
            ki, Ri = read_real(im_t)
            rep.near(value_of(kr, Rr), re_v, D("1e-40") if not polar else D("1e-13"), f"exact re vs true: {text!r}")
            rep.near(value_of(ki, Ri), im_v, D("1e-40") if not polar else D("1e-13"), f"exact im vs true: {text!r}")
            rep.ok(is_square_free(Rr) and is_square_free(Ri), f"R square-free: {text!r}", Rr, Ri)
            rep.ok(math.gcd(kr.numerator, kr.denominator) == 1, f"k reduced: {text!r}", kr)
        else:
            rep.ok(abs(float(re_t) - z_true.real) <= tol * max(abs_true, 1e-300) + 1e-9 * abs(z_true.real),
                   f"decimal re vs cmath: {text!r}", re_t, z_true.real)
            rep.ok(abs(float(im_t) - z_true.imag) <= tol * max(abs_true, 1e-300) + 1e-9 * abs(z_true.imag),
                   f"decimal im vs cmath: {text!r}", im_t, z_true.imag)
        if mod_t != "":
            km, Rm = read_real(mod_t)
            rep.ok(km >= 0, f"modulus not negative: {text!r}", mod_t)
            rep.ok(abs(float(value_of(km, Rm)) - abs_true) <= 1e-12 * abs_true, f"exact modulus vs cmath: {text!r}",
                   mod_t, abs_true)
            rep.ok(is_square_free(Rm), f"modulus R square-free: {text!r}", Rm)
            if has_rect:
                # An exact identity, with no floating point at all.
                rep.ok(km * km * Rm == kr * kr * Rr + ki * ki * Ri, f"|z|^2 = re^2 + im^2: {text!r}", mod_t, re_t, im_t)
        rep.ok(abs(float(mod_d) - abs_true) <= 1e-9 * abs_true, f"modulus decimal vs cmath: {text!r}", mod_d, abs_true)
        if abs_true == 0:
            rep.ok(arg_d == "undefined", f"arg of 0: {text!r}", arg_d)
        else:
            if arg_t != "":
                v = read_pi(arg_t)
                rep.ok(-1 < v <= 1, f"exact arg principal: {text!r}", arg_t)
                rep.ok(abs(float(v) * math.pi - phase_true) <= 1e-11, f"exact arg vs cmath: {text!r}", arg_t, phase_true)
            rep.ok(abs(float(arg_d) - phase_true) <= 1e-9 * abs(phase_true) + 1e-11, f"arg decimal vs cmath: {text!r}", arg_d, phase_true)
    except ValueError as e:
        rep.ok(False, f"unreadable output for {text!r}", e)


# ---------- suites ----------


def suite_math(cli, rep, rng, n):
    """Against Python's math, in units in the last place."""
    stats = {}

    def run(name, kind, xs, fn, limit):
        lines = [f"M\t{kind}\t{x!r}" for x in xs]
        rows = cli.run(lines)
        worst = 0.0
        worst_x = None
        for x, row in zip(xs, rows):
            got = float(row)
            want = fn(x)
            if want == got:
                continue
            ulp = math.ulp(want) if want != 0 else 5e-324
            e = abs(got - want) / ulp
            if e > worst:
                worst, worst_x = e, x
        stats[name] = (len(xs), worst, worst_x)
        rep.ok(worst <= limit, f"mathx {name}: worst {worst} ulp at {worst_x!r}, limit {limit}")

    def trig_inputs():
        xs = [0.0, 1.0, -1.0, 0.5, math.pi, -math.pi, math.pi / 2, -math.pi / 2, math.pi / 4, 2 * math.pi,
              1e-300, -1e-300, 5e-324, 1e-20, 1e-8, 1e22, 1e100, 1e300, 1.7976931348623157e308,
              6381956970095103.0 * 2.0**797, 5319372648326541.0 * 2.0**255, 8.0e15]
        for _ in range(n):
            xs.append(rng.uniform(-10, 10))
        for _ in range(n // 2):
            xs.append(rng.uniform(-1000, 1000))
        for _ in range(n // 2):
            xs.append(rng.uniform(-1, 1) * 10.0 ** rng.randint(-300, 308))
        for _ in range(n // 2):
            xs.append(math.ldexp(rng.uniform(0.5, 1), rng.randint(-60, 1024)) * rng.choice([1, -1]))
        for k in range(-400, 401):  # exact-ish axis cases
            xs.append(k * math.pi / 2)
            xs.append(k * math.pi)
            xs.append(k * math.pi / 3)
            xs.append(k * math.pi / 4)
            xs.append(k * math.pi / 6)
            xs.append(k * (math.pi / 2) + 1e-9)
            xs.append(math.nextafter(k * math.pi / 2, math.inf))
            xs.append(math.nextafter(k * math.pi / 2, -math.inf))
        return xs

    xs = trig_inputs()
    run("sin", "s", xs, math.sin, 3.0)
    run("cos", "c", xs, math.cos, 3.0)

    xs = [0.0, 1.0, 2.0, 4.0, 0.25, 1e300, 1e-300, 1.7976931348623157e308, 5e-324, 2.2250738585072014e-308, 1e-310]
    for _ in range(n):
        xs.append(rng.uniform(0, 1000))
    for _ in range(n):
        xs.append(math.ldexp(rng.uniform(0.5, 1), rng.randint(-1070, 1024)))
    run("sqrt", "q", xs, math.sqrt, 1.0)
    squares = [float(k * k) for k in [rng.randint(0, 94906265) for _ in range(n)]]
    rows = cli.run([f"M\tq\t{x!r}" for x in squares])
    off = sum(float(r) != math.sqrt(x) for x, r in zip(squares, rows))
    stats["sqrt of perfect squares"] = (len(squares), off, None)
    rep.ok(off == 0, f"{off} perfect squares had an inexact root")

    pairs = []
    for _ in range(n):
        pairs.append((rng.uniform(-10, 10), rng.uniform(-10, 10)))
    for _ in range(n):
        pairs.append((rng.uniform(-1, 1) * 10.0 ** rng.randint(-300, 300),
                      rng.uniform(-1, 1) * 10.0 ** rng.randint(-300, 300)))
    for a in (1.0, 1e-300, 1e300, 5e-324, 1.7976931348623157e308, 3.0, 1e-20):
        for b in (1.0, 1e-300, 1e300, 5e-324, 1.7976931348623157e308, 3.0, 1e-20, 0.0):
            for sa in (1, -1):
                for sb in (1, -1):
                    pairs.append((sa * a, sb * b))
                    pairs.append((sb * b, sa * a))
    for t in [1, 0.4375, 0.6875, 1.1875, 2.4375, 3.0, math.sqrt(3), 1 / math.sqrt(3)]:
        for dt in (0, 1e-15, -1e-15):
            for sx in (1, -1):
                for sy in (1, -1):
                    pairs.append((sy * (t + dt), sx * 1.0))
    # atan2(-0.0, x < 0) is pi here on purpose: arg is principal, so never -pi.
    pairs = [(y, x) for y, x in pairs if not (y == 0 and x == 0) and not (y == 0 and math.copysign(1, y) < 0)]
    rows = cli.run([f"M\tt\t{y!r}\t{x!r}" for y, x in pairs])
    worst = 0.0
    worst_at = None
    for (y, x), row in zip(pairs, rows):
        got = float(row)
        want = math.atan2(y, x)
        if got != want:
            e = abs(got - want) / math.ulp(want)
            if e > worst:
                worst, worst_at = e, (y, x)
    stats["atan2"] = (len(pairs), worst, worst_at)
    rep.ok(worst <= 3.0, f"mathx atan2: worst {worst} ulp at {worst_at}")

    # Multiples of pi by exact reduction, against 90-digit sine and cosine.
    fracs = [(rng.randint(-LIMIT, LIMIT), rng.randint(1, LIMIT)) for _ in range(n // 4)]
    fracs += [(p, q) for q in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 15, 24, 180) for p in range(-3 * q, 3 * q + 1)]
    fracs += [(999999999, 1000000000), (-999999999, 1000000000), (499999999, 1000000000), (1, 1000000000),
              (500000001, 1000000000), (1000000000, 999999999)]
    rows = cli.run([f"M\tp\t{p}\t{q}" for p, q in fracs])
    worst = D(0)
    for (p, q), row in zip(fracs, rows):
        gs, gc = row.split("\t")
        s, c = dsin_cos(dec(Fraction(p, q)) * PI)
        if Fraction(p, q).denominator <= 2:  # the axes are exact
            s = D(round(s))
            c = D(round(c))
            rep.ok(float(gs) == float(s) and float(gc) == float(c), f"sincospi axis {p}/{q}", row)
            continue
        if s != 0:
            worst = max(worst, abs(D(gs) - s) / abs(s))
        if c != 0:
            worst = max(worst, abs(D(gc) - c) / abs(c))
    stats["sincospi relative error"] = (len(fracs), float(worst), None)
    rep.ok(worst < D("1e-15"), f"sincospi worst relative error {worst}")
    for name, (count, w, at) in stats.items():
        print(f"  mathx {name}: {count} cases, worst {w:.3g}" + (f" at {at!r}" if at is not None else ""))


def suite_numbers(cli, rep, rng, n):
    cases = []
    for _ in range(n):
        t, re_v, im_v = random_rect(rng)
        cases.append((t, re_v, im_v, False))
    for _ in range(n // 2):
        t, r, th = random_polar(rng)
        s, c = dsin_cos(th)
        cases.append((t, r * c, r * s, True))
    cases = [c for c in cases]
    rows = cli.run(["Z\t" + c[0] for c in cases])
    ok_rows = 0
    for (t, re_v, im_v, polar), row in zip(cases, rows):
        f = check_number(rep, t, row)
        if f is not None and f[0] == "OK":
            ok_rows += 1
            check_truth(rep, t, f, re_v, im_v, polar)
    print(f"  numbers: {len(cases)} generated, {ok_rows} valid and read back against cmath")

    # Malformed: mutations of valid text must match the second parser, code and message.
    mutants = []
    for _ in range(n * 2):
        base = rng.choice(cases)[0]
        mutants.append(mutate(rng, base))
    rows = cli.run(["Z\t" + m for m in mutants])
    for m, row in zip(mutants, rows):
        check_number(rep, m, row)
    errs = sum(r.startswith("ERR") for r in rows)
    print(f"  mutated numbers: {len(mutants)}, of which {errs} refused")


def suite_angles(cli, rep, rng, n):
    cases = [random_angle_text(rng)[0] for _ in range(n)]
    cases += [mutate(rng, c) for c in cases[: n // 2]]
    rows = cli.run(["A\t" + c for c in cases])
    for c, row in zip(cases, rows):
        check_angle(rep, c, row)
    print(f"  angles: {len(cases)}, {sum(r.startswith('ERR') for r in rows)} refused")

    reals = []
    for _ in range(n):
        c, N = random_real_truth(rng)
        reals.append(("-" if rng.random() < 0.2 else "") + term_text(rng, c, None if N == 1 else N, False))
    reals += [mutate(rng, c) for c in reals[: n // 2]]
    rows = cli.run(["R\t" + c for c in reals])
    for c, row in zip(reals, rows):
        check_real(rep, c, row)
    print(f"  reals: {len(reals)}, {sum(r.startswith('ERR') for r in rows)} refused")


def random_complex_field(rng):
    k = rng.random()
    if k < 0.08:
        return rng.choice(["0", "0+0i", "0,π/5", "1", "1+i", "-i", "2,π/3", "2,π/5", "√2,π/4", "3+2i"])
    if k < 0.65:
        return random_rect(rng)[0]
    if k < 0.9:
        return random_polar(rng)[0]
    if k < 0.95:
        return ""
    return mutate(rng, random_rect(rng)[0])


SIMPLE_FIELDS = ["0", "1", "-1", "2", "i", "-i", "1+i", "1-i", "2i", "1/2", "√2", "√2i", "√2+i", "1+√2i",
                 "1/3+2/3i", "3/2i", "2+1/2i", "2,π/3", "2,π/5", "2,1", "1,0.5", "√2,π/4", "3+4i", "0.5"]


def random_draft(rng, number):
    t = rng.choice([POINT, CIRCLE, ARG, BISECT])
    if t == POINT:
        op = OP_EQ
    elif t == ARG:
        op = rng.randint(0, 8)
    else:
        op = rng.randint(0, 4)
    text = [""] * 7
    pick = (lambda: rng.choice(SIMPLE_FIELDS)) if rng.random() < 0.6 else (lambda: random_complex_field(rng))
    if t == POINT:
        text[F_Z] = pick()
    elif t == CIRCLE:
        text[F_A] = pick()
        k = rng.random()
        if k < 0.7:
            c, N = random_real_truth(rng)
            text[F_R] = term_text(rng, c, None if N == 1 else N, False)
        elif k < 0.8:
            text[F_R] = "-" + term_text(rng, Fraction(rng.randint(1, 9)), None, False)
        elif k < 0.9:
            text[F_R] = rng.choice(["", "0", "√0", "1+1", "2i", "x", "1/0"])
        else:
            text[F_R] = str(rng.randint(1, 20))
    elif t == BISECT:
        text[F_A] = pick()
        text[F_B] = pick()
        if rng.random() < 0.08:
            text[F_B] = text[F_A]
    else:
        text[F_A] = pick()
        angles = ["π", "-π", "0", "π/2", "-π/2", "π/3", "2π/3", "-3π/4", "1", "-1", "3", "-3", "4", "7π/3",
                  "0.5", "", "x", "3.14159265", "3.14159266", "-3.14159265", "-3.14159266", "π/5", "π/0"]
        if op >= R_LT_LT:
            text[F_ALPHA] = rng.choice(angles) if rng.random() < 0.8 else random_angle_text(rng)[0]
            text[F_BETA] = rng.choice(angles) if rng.random() < 0.8 else random_angle_text(rng)[0]
        else:
            text[F_THETA] = rng.choice(angles) if rng.random() < 0.8 else random_angle_text(rng)[0]
    # Unused slots hold noise, which must not matter.
    for i in range(7):
        if text[i] == "" and rng.random() < 0.2:
            text[i] = "noise"
    used = {POINT: [F_Z], CIRCLE: [F_A, F_R], BISECT: [F_A, F_B]}.get(
        t, [F_A, F_ALPHA, F_BETA] if op >= R_LT_LT else [F_A, F_THETA])
    if rng.random() < 0.05:
        text[rng.choice(used)] = ""
    text = [x[:FIELD_MAX] if len(x.encode("utf-8")) > FIELD_MAX else x for x in text]
    return dict(type=t, op=op, line=rng.randint(0, 1), number=number, text=text)


def suite_items(cli, rep, rng, n):
    drafts = [random_draft(rng, rng.randint(1, 8)) for _ in range(n)]
    # Every combination of type and sign with simple values.
    for t, ops in ((POINT, [0]), (CIRCLE, range(5)), (BISECT, range(5)), (ARG, range(9))):
        for op in ops:
            for _ in range(40):
                d = random_draft(rng, 1)
                while d["type"] != t or d["op"] != op:
                    d = random_draft(rng, 1)
                drafts.append(d)
    # Every sign at every boundary angle, which random picks reach too rarely: pi and -pi at
    # each one-sided sign, and every ordered pair for each range sign, including alpha = beta.
    edges = ["π", "-π", "0", "π/2", "-π/2", "2π/4", "3.14159265", "3.14159266", "-3.14159265", "-3.14159266",
             "411557987/131002976", "245850922/78256779", "-411557987/131002976", "-245850922/78256779"]
    grid = 0
    for a in ("0", "1+i"):
        for th in edges:
            for op in (OP_EQ, OP_LT, OP_LE, OP_GT, OP_GE):
                text = [""] * 7
                text[F_A], text[F_THETA] = a, th
                drafts.append(dict(type=ARG, op=op, line=1, number=1, text=text))
                grid += 1
        for lo in edges:
            for hi in edges:
                for op in (R_LT_LT, R_LE_LT, R_LT_LE, R_LE_LE):
                    text = [""] * 7
                    text[F_A], text[F_ALPHA], text[F_BETA] = a, lo, hi
                    drafts.append(dict(type=ARG, op=op, line=1, number=1, text=text))
                    grid += 1
    print(f"  boundary angle grid: {grid} items")
    drafts = [d for d in drafts if all(len(encode(x)) <= FIELD_MAX for x in d["text"])]
    rows = cli.run([item_line(d) for d in drafts])
    good = 0
    for d, row in zip(drafts, rows):
        check_item(rep, d, row)
        good += "\tOK\t" in row
    print(f"  items: {len(drafts)}, {good} valid, {len(drafts) - good} refused")


def suite_close_bisectors(cli, rep, rng, n):
    """Close polar a and b: equal moduli put the origin on the line, and rounding must not
    print an intercept however close they are. Unequal moduli still give the true one."""
    drafts, want_c = [], []
    for _ in range(n):
        r = rng.choice([str(rng.randint(1, 9)), str(rng.randint(10, 999999)), "1000000000",
                        f"√{rng.randint(2, 999)}", f"{rng.randint(1, 99)}/{rng.randint(2, 99)}",
                        f"0.{rng.randint(1, 999):03d}"])
        # The two angles are one part in 10^3 to 10^9 apart, in radians or as multiples of pi.
        den = 10 ** rng.randint(3, 9)
        num = rng.randint(1, min(3 * den, 10 ** 9 - 1)) * rng.choice([1, -1])
        pi = rng.choice(["", PI_CH])
        text = [""] * 7
        text[F_A], text[F_B] = f"{r},{num}{pi}/{den}", f"{r},{num + 1}{pi}/{den}"
        d = dict(type=BISECT, op=OP_EQ, line=1, number=1, text=text)
        if all(len(encode(x)) <= FIELD_MAX for x in text):
            drafts.append(d)
    rows = cli.run([item_line(d) for d in drafts])
    seen = 0
    for d, row in zip(drafts, rows):
        f = row.split("\t")
        if f[1] != "OK":
            continue
        last = f[2].split("\x1f")[-1]
        m = LINE_FORM.fullmatch(last)
        # x = ... and y = ... have no intercept to get wrong.
        if m:
            seen += 1
            rep.ok(m[3] is None, f"same modulus, no intercept: {item_line(d)!r}", last)
    print(f"  close bisectors of equal modulus: {len(drafts)} items, {seen} with a sloped line")
    rep.ok(seen >= n // 2, "close bisectors: too few were sloped lines", seen)

    # A real difference in modulus: the intercept stays, right to 6 figures.
    fixed = [("5,1", "5.001,1.0000001"), ("1,0.5", "1.000001,0.50000001"), ("1000,1", "1000.5,1.0000001")]
    text_rows = []
    for a, b in fixed:
        text = [""] * 7
        text[F_A], text[F_B] = a, b
        text_rows.append(dict(type=BISECT, op=OP_EQ, line=1, number=1, text=text))
    for d, row in zip(text_rows, cli.run([item_line(d) for d in text_rows])):
        m = LINE_FORM.fullmatch(row.split("\t")[2].split("\x1f")[-1])
        rep.ok(m is not None and m[3] is not None, f"moduli differ, so an intercept: {item_line(d)!r}", row)
        check_item(rep, d, row)


def points_on_line(line):
    """Two points, as Decimals, on an exact "x = c" or "y = (m)x + c" as printed."""
    def value(text):
        text = text.strip().strip("()")
        if not text:
            return Fraction(1)
        return Fraction(text)

    if line.startswith("x = "):
        c = value(line[4:])
        return [(D(c.numerator) / D(c.denominator), D(y)) for y in (0, 7)]
    body = line[4:]
    if "x" not in body:
        slope, c = Fraction(0), value(body)
    else:
        head, tail = body.split("x", 1)
        neg = head.startswith("-")
        slope = value(head[1:] if neg else head)
        if neg:
            slope = -slope
        tail = tail.strip()
        c = Fraction(0)
        if tail:
            c = value(tail[1:])
            if tail[0] == "-":
                c = -c
    out = []
    for x in (Fraction(0), Fraction(7)):
        y = slope * x + c
        out.append((D(x.numerator) / D(x.denominator), D(y.numerator) / D(y.denominator)))
    return out


def suite_exact_lines(cli, rep, rng, n):
    """Surds in a and b whose bisector is still rational, and near misses, in every sign."""
    drafts = []
    rs = [2, 3, 5, 6, 7, 10]
    ks = ["", "2", "3", "1/2", "3/4", "5/3"]
    res = ["", "1", "-1", "2", "1/3", "-5/7"]

    def surd():
        k = rng.choice(ks)
        return ("-" if rng.random() < 0.3 else "") + k + f"√{rng.choice(rs)}"

    def rational():
        return rng.choice(res) or "0"

    for _ in range(n):
        shape = rng.randint(0, 3)
        if shape == 0:   # same imaginary surd, rational real parts
            im = surd()
            a, b = f"{rational()}+{im}i".replace("+-", "-"), f"{rational()}+{im}i".replace("+-", "-")
        elif shape == 1:  # same real surd, opposite or other imaginary surds with one R
            re_ = surd()
            r = rng.choice(rs)
            a, b = f"{re_}+{rng.choice(ks)}√{r}i", f"{re_}-{rng.choice(ks)}√{r}i"
        elif shape == 2:  # both parts in one R: the slope is rational
            r = rng.choice(rs)
            a, b = f"{rng.choice(ks)}√{r}+{rng.choice(ks)}√{r}i", f"{rng.choice(ks)}√{r}-{rng.choice(ks)}√{r}i"
        else:            # a real surd and its negative
            r = rng.choice(rs)
            k = rng.choice(ks)
            im = rational()
            a, b = f"{k}√{r}+{im}i".replace("+-", "-"), f"-{k}√{r}+{im}i".replace("+-", "-")
        text = [""] * 7
        text[F_A], text[F_B] = a, b
        drafts.append(dict(type=BISECT, op=rng.randint(0, 4), line=1, number=1, text=text))
    rows = cli.run([item_line(d) for d in drafts])
    exact = 0
    for d, row in zip(drafts, rows):
        check_item(rep, d, row)
        if row.split("\t")[1] != "OK":
            continue
        line = row.split("\t")[2].split("\x1f")[3]
        if "." not in line:
            exact += 1
            p, q = parse_number(d["text"][F_A], "a"), parse_number(d["text"][F_B], "b")
            for x, y in points_on_line(line):
                da = (x - p.re) ** 2 + (y - p.im) ** 2
                db = (x - q.re) ** 2 + (y - q.im) ** 2
                rep.ok(abs(da - db) <= D("1e-40") * (1 + da + db), f"not equidistant: {item_line(d)!r}", line)
    print(f"  bisectors with surds: {len(drafts)} items, {exact} exact lines")
    rep.ok(exact >= n // 4, "exact lines: too few were exact", exact)


def suite_too_close(cli, rep, rng, n):
    """Pairs around the limit, exact and decimal. The refused ones must say so, and the
    accepted must have direction doubles that agree with the exact one, on-screen."""
    drafts = []
    for _ in range(n):
        den = 10 ** rng.randint(1, 9) - rng.randint(0, 9)
        step = rng.choice([1, 1, 2, 3])
        top = rng.choice([den - 1, den - step - 1, den // 2 + 1])
        if top <= step:
            top = den + step
        x1, x2 = f"{top}/{den}", f"{top + step}/{den + rng.choice([0, 1, step])}"
        if rng.random() < 0.5:
            y1, y2 = rng.choice([("", ""), ("+i", "+i"), (f"+{top}/{den}i", f"+{top + 1}/{den + 1}i")])
        else:
            y1, y2 = "", ""
        text = [""] * 7
        text[F_A], text[F_B] = x1 + y1, x2 + y2
        if all(len(encode(t)) <= FIELD_MAX for t in text):
            drafts.append(dict(type=BISECT, op=rng.randint(0, 4), line=1, number=1, text=text))
    rows = cli.run([item_line(d) for d in drafts])
    refused = 0
    for d, row in zip(drafts, rows):
        try:
            p, q = parse_number(d["text"][F_A], "a"), parse_number(d["text"][F_B], "b")
        except Err:
            check_item(rep, d, row)  # a number over the limit, refused for that
            continue
        if closeness_is_a_tie(p, q):
            continue
        check_item(rep, d, row)
        f = row.split("\t")
        if f[1] == "ERR" and f[2] == str(E_CLOSE):
            refused += 1
        elif f[1] == "OK":
            x, y, x2, y2 = [D(v) for v in (f[3], f[4], f[5], f[6])]
            tx, ty = q.re - p.re, q.im - p.im
            # The cross product of the drawn and true directions: the sine of the error.
            gx, gy = x2 - x, y2 - y
            size = (tx * tx + ty * ty).sqrt() * (gx * gx + gy * gy).sqrt()
            rep.ok(size > 0 and abs(gx * ty - gy * tx) / size < D("1e-3"),
                   f"direction of a bisector: {item_line(d)!r}", row)
    print(f"  pairs near the limit of closeness: {len(drafts)} items, {refused} refused")
    rep.ok(refused >= 1 and refused < len(drafts), "too close: both outcomes should occur", refused)


def suite_recognition(cli, rep):
    """Exact arg recognition is complete, in both directions."""
    # Polar: every multiple of pi, denominators 1 to 64, positive and negative, past +-pi.
    lines, want = [], []
    for q in range(1, 65):
        for p in range(-3 * q, 3 * q + 1):
            v = Fraction(p, q)
            lines.append("Z\t3," + (f"{p}{PI_CH}/{q}"))
            want.append(v)
    rows = cli.run(lines)
    table = 0
    for line, v, row in zip(lines, want, rows):
        f = row.split("\t")
        if not rep.ok(f[0] == "OK", f"polar {line}", row):
            continue
        principal = v - 2 * math.floor((v + 1) / 2)
        if principal == -1:
            principal = Fraction(1)
        rep.ok(read_pi(f[8]) == principal if f[8] else False, f"polar arg {line}", f[8], principal)
        rep.ok(-1 < read_pi(f[8]) <= 1, f"polar arg range {line}", f[8])
        expect_rect = principal.denominator in (1, 2, 3, 4, 6)
        table += expect_rect
        rep.ok((f[3][0] == "1") == expect_rect, f"rect iff in the table {line}", f[3])
        true_c = 3 * math.cos(float(principal) * math.pi)
        true_s = 3 * math.sin(float(principal) * math.pi)
        if expect_rect:
            kr, Rr = read_real(f[4])
            ki, Ri = read_real(f[5])
            rep.ok(abs(float(kr) * math.sqrt(Rr) - true_c) < 1e-14 and abs(float(ki) * math.sqrt(Ri) - true_s) < 1e-14,
                   f"exact rect is right {line}", f[4], f[5])
        else:
            rep.ok(f[1].startswith("3,") and f[1].endswith(Angle(True, principal).text()),
                   f"non-table lists polar {line}", f[1])
    print(f"  polar recognition: {len(lines)} multiples of pi, all recognised; "
          f"{table} landed in the table of exact rectangular parts")

    # Rectangular: all pairs of simple terms. Decide truth numerically and independently.
    coefs = [Fraction(n, d) for n, d in [(1, 1), (2, 1), (3, 1), (1, 2), (1, 3), (3, 2), (2, 3), (5, 1), (6, 1), (5, 4)]]
    rads = [1, 2, 3, 5, 6, 7, 10, 15, 30]
    terms = [(c, r) for c in coefs for r in rads]
    lines, truth = [], []
    signs = [(1, 1), (-1, 1), (-1, -1), (1, -1)]
    # A rational multiple of pi with denominator up to 720: anything else is not one.
    for ca, ra in terms:
        for cb, rb in terms:
            for sx, sy in signs:
                a, b = (sx * ca, ra), (sy * cb, rb)
                x = float(a[0]) * math.sqrt(ra)
                y = float(b[0]) * math.sqrt(rb)
                phase = math.atan2(y, x)
                ratio_ = Fraction(phase / math.pi).limit_denominator(720)
                is_mult = abs(float(ratio_) - phase / math.pi) < 1e-13
                typed = real_text(*a) + ("+" if b[0] > 0 else "-") + mag_text(abs(b[0]), rb) + "i"
                lines.append("Z\t" + typed)
                truth.append((is_mult, ratio_))
    rows = cli.run(lines)
    mult = 0
    for line, (is_mult, v), row in zip(lines, truth, rows):
        f = row.split("\t")
        if not rep.ok(f[0] == "OK", f"rect {line}", row):
            continue
        if is_mult:
            mult += 1
            rep.ok(f[8] != "" and read_pi(f[8]) == v, f"missed a multiple of pi: {line}", row, v)
        else:
            rep.ok(f[8] == "", f"false multiple of pi: {line}", row)
    print(f"  rectangular recognition: {len(lines)} surd pairs, {mult} true multiples of pi all recognised, "
          f"{len(lines) - mult} non-multiples all left decimal")

    # Axes and exact ratios with larger coefficients.
    extra = [("7", Fraction(0)), ("-7", Fraction(1)), ("7i", Fraction(1, 2)), ("-7i", Fraction(-1, 2)),
             ("1000000000+1000000000i", Fraction(1, 4)), ("-999999937-999999937i", Fraction(-3, 4)),
             ("999999937+999999937√3i", Fraction(1, 3)), ("999999937√3-999999937i", Fraction(-1, 6)),
             ("1/1000000000+1/1000000000i", Fraction(1, 4))]
    rows = cli.run(["Z\t" + t for t, _ in extra])
    for (t, v), row in zip(extra, rows):
        f = row.split("\t")
        rep.ok(f[0] == "OK" and f[8] != "" and read_pi(f[8]) == v, f"large ratio {t}", row, v)

    # The theorem: rational tan^2 only at 0, 1, 3 and 1/3.
    found = {}
    count = 0
    for q in range(1, 181):
        for p in range(1, q):
            if math.gcd(p, 2 * q) != 1 and math.gcd(p, q) != 1:
                continue
            if math.gcd(p, q) != 1 or 2 * p == q:
                continue
            s, c = dsin_cos(D(p) / D(q) * PI)
            t2 = (s / c) ** 2
            count += 1
            near = Fraction(t2).limit_denominator(100000)
            if abs(dec(near) - t2) < D("1e-60") * max(t2, D(1)):
                found[near] = found.get(near, 0) + 1
    rep.ok(set(found) <= {Fraction(1), Fraction(3), Fraction(1, 3)}, "tan^2 theorem", found)
    print(f"  tan^2 of {count} rational multiples of pi (denominator up to 180): rational only at "
          + ", ".join(str(k) for k in sorted(found)))


def fixed_cases(cli, rep):
    """Named boundaries."""
    numbers = ["0", "1", "-1", "i", "-i", "1000000000", "-1000000000", "1000000000i", "1/1000000000",
               "1000000001", "1/1000000001", "√1000000000", "√1000000001", "√4294967296", "√4294967300",
               "4294967296", "18446744073709551616", "0.000000001", "0.0000000001", "0.3333333333",
               "999999999/1000000000", "1000000000√1000000000", "1000000000√1000000000/1000000000",
               "1/1000000000/1000000000", "1000000000+1000000000i", "1/1000000000+1/1000000000i",
               "999999999+1000000000i", "999999937+999999929i", "65537+65537i", "46341+46340i",
               "1000000000√999999937+1000000000√999999929i", "√999999937+√999999929i",
               "1/999999937+1/999999929i", "√999999937/999999937+√999999929/999999929i",
               "3,π/1000000000", "3,999999999π/1000000000", "3,1000000000π", "3,-1000000000π",
               "1000000000,π/3", "1000000000√1000000000,π/4", "1/1000000000/1000000000,π/6",
               "1000000000,1000000000", "1,1000000000", "1,-1000000000", "1,3.14159265", "1,3.14159266",
               "1,-3.14159266", "1,411557987/131002976", "1,245850922/78256779", "1,-411557987/131002976",
               "1,1/1000000000", "√2,π/4", "0,0", "0,1", "0,π", "-0,π", "0.0,1", "√0,1",
               # Exact ties at the 11th significant figure, and values either side of one.
               "98765425/8", "-98765425/8", "1/32768", "3/32768", "5/32768", "7/32768", "9/32768",
               "987654249/80", "987654251/80", "98765425/8+1/32768i", "98765425/8,π/5", "1/32768,1",
               "√5/32768+1/32768i", "0.00030517578125+0.5i"]
    rows = cli.run(["Z\t" + t for t in numbers])
    for t, row in zip(numbers, rows):
        check_number(rep, t, row)
    print(f"  named boundary numbers: {len(numbers)}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cli", required=True)
    ap.add_argument("--cases", type=int, default=4000)
    ap.add_argument("--seed", type=int, default=20261104)
    args = ap.parse_args()
    cli = Cli(args.cli)
    rep = Report()
    rng = random.Random(args.seed)
    fixed_cases(cli, rep)
    suite_math(cli, rep, rng, args.cases * 5)
    suite_recognition(cli, rep)
    suite_numbers(cli, rep, rng, args.cases)
    suite_angles(cli, rep, rng, args.cases)
    suite_items(cli, rep, rng, args.cases)
    suite_close_bisectors(cli, rep, rng, args.cases)
    suite_exact_lines(cli, rep, rng, args.cases)
    suite_too_close(cli, rep, rng, args.cases)
    print(f"oracle: {rep.checks} checks, {rep.fails} failed; "
          f"{rep.ties} decimals one unit off inside a tie window")
    return 0 if rep.fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
