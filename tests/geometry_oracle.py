#!/usr/bin/env python3
"""Independent oracle for src/plot.c.

Works out what each plot pixel should show from SPEC sections 2 and 6 alone, using
pixel-centre world coordinates, and judges what `plot_test render` really drew:

  tint      each pixel's region membership, for every kind and sign; only a pixel
            within 1 px of a true boundary may differ. Overlaps must be the blend, in
            list order, of the regions that cover the pixel. Bisector sides are also
            checked at a and b themselves.
  boundary  every drawn pixel is within 1 px of the true curve, and a solid curve has a
            drawn pixel at every point along it, at random large and small scales, far
            off the plot, and tangent to it. Dashes have short gaps and short dashes.
            Solid or dashed is per the conventions in SPEC section 2.
  scale     measured from pixels: circles are round, a unit is the same in x and y, the
            grid has equal spacing both ways. Auto-fit contains everything listed.
  layers    grid, axes, labels, vertices, points and lines from 0.

Numbers go to the C side as text, through the real validator. Views go as hex floats,
so the view used here is the view used there, bit for bit. Standard library only.

Usage: geometry_oracle.py --cli plot_test.exe --work DIR [--seed S] [--quick]
"""
import argparse
import math
import os
import random
import struct
import subprocess
import sys
from decimal import Context, Decimal, getcontext
from fractions import Fraction

getcontext().prec = 80

POINT, CIRCLE, ARG, BISECT = 0, 1, 2, 3
EQ, LT, LE, GT, GE, R_LT_LT, R_LE_LT, R_LT_LE, R_LE_LE = range(9)
L_TINT, L_GRID, L_AXES, L_BOUNDARY, L_LINES, L_POINTS, L_LABELS = 1, 2, 4, 8, 16, 32, 64
L_ALL = 127
PI_BYTE = "\x82"
ROOT_BYTE = "\x80"

UPP_MIN = 1e-6
UPP_MAX = 1e9
ALPHA = 11  # of 32, per channel, in RGB565
TOL_TINT = 1.0  # a pixel this near a true boundary may go either way (px)
TOL_DRAWN = 1.0  # how far a drawn pixel may be from the curve (px)
TOL_COVER = 1.25  # how near a drawn pixel must be, all along a solid curve (px)
TOL_DASH = 0.75  # how near counts as on a dash, when measuring dashes (px)
# The pattern is 6 on and 4 off along the curve, in whole pixels a step s apart, 1 <= s <=
# sqrt 2. A dash's pixels span at most 6 + s, and a true point counts as on it from
# TOL_DASH beyond each end, with one sample's slack: at most 9.2 px, so two merged dashes
# fail. A gap's pixels are at most 4 + 2s centre to centre, less the same reach at each
# end, which is at least 0.56 px at s = 1 and 0.65 px at the worst slope; again one
# sample's slack: at most about 6 px.
MAX_DASH_ON = 9.25
MAX_DASH_GAP = 6.0
MIN_DASH_ON = 2.0
SPECK = 0.75  # an off-run this short is not a gap: real gaps are at least about 1 px

failures = []
stats = {}


def fail(msg):
    failures.append(msg)
    if len(failures) <= 40:
        print("FAIL:", msg)


def stat_max(name, value):
    if name not in stats or value > stats[name]:
        stats[name] = value


def stat_min(name, value):
    if name not in stats or value < stats[name]:
        stats[name] = value


def stat_add(name, value=1):
    stats[name] = stats.get(name, 0) + value


def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


PALETTE = [
    rgb565(24, 96, 200),
    rgb565(208, 32, 32),
    rgb565(16, 148, 64),
    rgb565(232, 124, 0),
    rgb565(136, 48, 200),
    rgb565(0, 144, 160),
    rgb565(216, 28, 140),
    rgb565(136, 92, 28),
]
WHITE = 0xFFFF
AXIS = rgb565(36, 40, 48)


def blend(dst, src):
    def ch(d, s):
        return (d * (32 - ALPHA) + s * ALPHA + 16) >> 5

    r = ch(dst >> 11, src >> 11)
    g = ch((dst >> 5) & 63, (src >> 5) & 63)
    b = ch(dst & 31, src & 31)
    return (r << 11) | (g << 5) | b


def mix(mask):
    c = WHITE
    for i in range(8):
        if mask & (1 << i):
            c = blend(c, PALETTE[i])
    return c


MIX = {}


def mix_of(mask):
    if mask not in MIX:
        MIX[mask] = mix(mask)
    return MIX[mask]


def dim(c):
    r, g, b = c >> 11, (c >> 5) & 63, c & 31
    return ((r - (r >> 3) - (r >> 4)) << 11) | ((g - (g >> 3) - (g >> 4)) << 5) | (b - (b >> 3) - (b >> 4))


# ---------- numbers as text and as exact values ----------


def dec_text(fr):
    """A decimal fraction as plain text, with no exponent."""
    neg = fr < 0
    fr = abs(fr)
    den = fr.denominator
    k = 0
    while (10**k) % den != 0:
        k += 1
    n = fr.numerator * (10**k // den)
    s = str(n).rjust(k + 1, "0")
    if k > 0:
        s = s[:-k] + "." + s[-k:]
        s = s.rstrip("0").rstrip(".")
    return ("-" if neg else "") + s


class Num:
    """A complex number: exact parts, and the text that enters it."""

    def __init__(self, re, im=Fraction(0), text=None):
        self.re = Fraction(re)
        self.im = Fraction(im)
        if text is not None:
            self.text = text
        elif self.im == 0:
            self.text = dec_text(self.re)
        else:
            im_t = dec_text(abs(self.im)) + "i"
            if self.re == 0:
                self.text = ("-" if self.im < 0 else "") + im_t
            else:
                self.text = dec_text(self.re) + ("-" if self.im < 0 else "+") + im_t


def surd_value(k, n):
    d = Decimal(k) * Decimal(n).sqrt()
    return Fraction(d)


class Angle:
    def __init__(self, value, text):
        self.value = value
        self.text = text


def pi_angle(n, d):
    g = math.gcd(abs(n), d)
    n //= g
    d //= g
    if n == 0:
        return Angle(0.0, "0")
    t = ("-" if n < 0 else "") + ("" if abs(n) == 1 else str(abs(n))) + PI_BYTE
    if d != 1:
        t += "/" + str(d)
    return Angle(n * math.pi / d, t)


class Item:
    def __init__(self, kind, op=EQ, z=None, a=None, b=None, r=None, r_text=None, th=None, al=None, be=None, line=0):
        self.kind, self.op, self.z, self.a, self.b, self.r = kind, op, z, a, b, r
        self.r_text = r_text
        self.th, self.al, self.be, self.line = th, al, be, line

    def record(self):
        f = [
            "I",
            str(self.kind),
            str(self.op),
            str(self.line),
            self.z.text if self.z else "",
            self.a.text if self.a else "",
            self.b.text if self.b else "",
            self.r_text if self.r_text else (dec_text(self.r) if self.r is not None else ""),
            self.th.text if self.th else "",
            self.al.text if self.al else "",
            self.be.text if self.be else "",
        ]
        return "\t".join(f)

    def is_region(self):
        return self.op != EQ and self.kind != POINT

    def wedge_angles(self):
        """(alpha, beta) of the wedge, for a region of kind ARG."""
        if self.op in (LT, LE):
            return -math.pi, self.th.value
        if self.op in (GT, GE):
            return self.th.value, math.pi
        return self.al.value, self.be.value

    def edge_solid(self):
        """(lower edge, upper edge): solid or not, per SPEC section 2."""
        al, be = self.wedge_angles()
        op = self.op
        low = op in (GE, R_LE_LT, R_LE_LE)
        high = op in (LE, GT, GE, R_LT_LE, R_LE_LE)
        if al <= -math.pi + 1e-15:
            low = False  # no principal arg equals -pi
        return low, high


def frac(x):
    return Fraction(x)


class Pix:
    """Pixel-centre coordinates relative to the plot centre, in px, Y upward."""

    def __init__(self, w, h, view):
        self.w, self.h = w, h
        self.cx, self.cy, self.upp = frac(view[0]), frac(view[1]), frac(view[2])

    def X(self, col):
        return col + 0.5 - self.w / 2

    def Y(self, row):
        return self.h / 2 - row - 0.5

    def to_px(self, re, im):
        """An exact world point in exact px."""
        return (re - self.cx) / self.upp, (im - self.cy) / self.upp


# ---------- true shapes in pixel space ----------


class TrueCircle:
    def __init__(self, item, pix):
        ax, ay = pix.to_px(item.a.re, item.a.im)
        self.exact = ax, ay, item.r / pix.upp
        self.ax, self.ay, self.rp = float(ax), float(ay), float(self.exact[2])
        self.outside = item.op in (GT, GE)
        self.big = self.rp > 1e9 or abs(self.ax) > 1e9 or abs(self.ay) > 1e9

    def signed(self, X, Y):
        """Distance from the circle: negative inside."""
        if not self.big:
            return math.hypot(X - self.ax, Y - self.ay) - self.rp
        ax, ay, r = self.exact
        fx, fy = Fraction(X) - ax, Fraction(Y) - ay
        num = fx * fx + fy * fy - r * r
        den = math.hypot(float(fx), float(fy)) + float(r)
        return float(num) / den if den > 0 else 0.0

    def eval(self, X, Y):
        s = self.signed(X, Y)
        return (s > 0) if self.outside else (s < 0), abs(s)

    def dist(self, X, Y):
        return abs(self.signed(X, Y))


class TrueBisect:
    def __init__(self, item, pix):
        ax, ay = pix.to_px(item.a.re, item.a.im)
        bx, by = pix.to_px(item.b.re, item.b.im)
        self.ax, self.ay, self.bx, self.by = float(ax), float(ay), float(bx), float(by)
        nx, ny = bx - ax, by - ay
        ln = math.sqrt(float(nx * nx + ny * ny))
        self.nx, self.ny = float(nx) / ln, float(ny) / ln
        self.d = float((ax + bx) / 2 * Fraction(self.nx) + (ay + by) / 2 * Fraction(self.ny))
        self.small = max(abs(self.ax), abs(self.ay), abs(self.bx), abs(self.by)) < 1e9
        self.b_side = item.op in (GT, GE)

    def eval(self, X, Y):
        s = self.nx * X + self.ny * Y - self.d  # > 0 on the side of b
        if self.small:
            # The definition itself, not the line.
            da = math.hypot(X - self.ax, Y - self.ay)
            db = math.hypot(X - self.bx, Y - self.by)
            inside = db < da if self.b_side else da < db
        else:
            inside = s > 0 if self.b_side else s < 0
        return inside, abs(s)

    def dist(self, X, Y):
        return abs(self.nx * X + self.ny * Y - self.d)


def ray_dist(X, Y, vx, vy, ux, uy):
    dx, dy = X - vx, Y - vy
    t = dx * ux + dy * uy
    if t <= 0:
        return math.hypot(dx, dy)
    return abs(dx * uy - dy * ux)


class TrueWedge:
    def __init__(self, item, pix):
        vx, vy = pix.to_px(item.a.re, item.a.im)
        self.vx, self.vy = float(vx), float(vy)
        self.al, self.be = item.wedge_angles()
        self.full = self.al <= -math.pi + 1e-15 and self.be >= math.pi - 1e-15
        self.u1 = (math.cos(self.al), math.sin(self.al))
        self.u2 = (math.cos(self.be), math.sin(self.be))

    def eval(self, X, Y):
        if self.full:
            return True, 1e9
        ang = math.atan2(Y - self.vy, X - self.vx)
        d1 = ray_dist(X, Y, self.vx, self.vy, *self.u1)
        d2 = ray_dist(X, Y, self.vx, self.vy, *self.u2)
        return self.al < ang < self.be, min(d1, d2)


def true_shape(item, pix):
    if item.kind == CIRCLE:
        return TrueCircle(item, pix)
    if item.kind == BISECT:
        return TrueBisect(item, pix)
    return TrueWedge(item, pix)


# ---------- talking to the C side ----------


class Job:
    def __init__(self, items, frames, check):
        self.items, self.frames, self.check = items, frames, check


class Frame:
    __slots__ = ("w", "h", "layers", "view", "px", "labels")


def read_frames(path, count):
    with open(path, "rb") as f:
        for _ in range(count):
            fr = Frame()
            w, h, layers, stride = struct.unpack("<iiii", f.read(16))
            view = struct.unpack("<ddd", f.read(24))
            raw = f.read(w * h * 2)
            fr.w, fr.h, fr.layers, fr.view = w, h, layers, view
            fr.px = struct.unpack("<%dH" % (w * h), raw)
            n = struct.unpack("<i", f.read(4))[0]
            fr.labels = []
            for _ in range(n):
                x, y, c = struct.unpack("<hhH", f.read(6))
                text = f.read(24).split(b"\0")[0].decode("latin-1")
                fr.labels.append((x, y, c, text))
            yield fr


def run_jobs(cli, work, jobs, name):
    cases = os.path.join(work, "geo_%s.txt" % name)
    out = os.path.join(work, "geo_%s.bin" % name)
    total = 0
    with open(cases, "wb") as f:
        for job in jobs:
            lines = ["L"] + [it.record() for it in job.items]
            for frame in job.frames:
                w, h, layers, view = frame
                if view is None:
                    lines.append("F\t%d\t%d\t%d" % (w, h, layers))
                else:
                    lines.append("V\t%d\t%d\t%d\t%s\t%s\t%s" % (w, h, layers, view[0].hex(), view[1].hex(), view[2].hex()))
                total += 1
            f.write(("\n".join(lines) + "\n").encode("latin-1"))
    res = subprocess.run([cli, "render", cases, out], capture_output=True, text=True)
    if res.returncode != 0:
        fail("render %s: %s %s" % (name, res.returncode, res.stdout[-600:]))
        return
    frames = read_frames(out, total)
    for job in jobs:
        got = [next(frames) for _ in job.frames]
        job.check(job, got)
    frames.close()
    os.remove(out)


def describe(items):
    return " ; ".join(it.record().replace("\t", "|").encode("ascii", "backslashreplace").decode() for it in items)


# ---------- 1. tint membership ----------


def check_tints(job, frames):
    fr = frames[0]
    items = job.items
    pix = Pix(fr.w, fr.h, fr.view)
    regions = [(i, true_shape(it, pix)) for i, it in enumerate(items) if it.is_region()]
    allowed_cache = {}
    px = fr.px
    pos = 0
    bad = 0
    for row in range(fr.h):
        Y = pix.Y(row)
        for col in range(fr.w):
            X = pix.X(col)
            mask = 0
            strict = 0
            free = []
            for bit, shape in regions:
                inside, d = shape.eval(X, Y)
                if inside:
                    strict |= 1 << bit
                if d <= TOL_TINT:
                    free.append((bit, d))
                elif inside:
                    mask |= 1 << bit
            got = px[pos]
            pos += 1
            if not free:
                if got != mix_of(mask):
                    bad += 1
                    if bad == 1:
                        fail("tint at col %d row %d: got %04X, want %04X (mask %02X), view %r, %s"
                             % (col, row, got, mix_of(mask), mask, fr.view, describe(items)))
                continue
            if got == mix_of(strict):
                stat_add("tint: boundary pixels exactly right")
                continue
            # Which of the free bits were decided the other way?
            n = len(free)
            ok = False
            for sub in range(1 << n):
                m = mask
                for k in range(n):
                    if sub & (1 << k):
                        m |= 1 << free[k][0]
                if mix_of(m) == got:
                    ok = True
                    worst = 0.0
                    for k in range(n):
                        if ((m ^ strict) >> free[k][0]) & 1:
                            worst = max(worst, free[k][1])
                    stat_max("tint: furthest pixel from a boundary that differs (px)", worst)
                    stat_add("tint: boundary pixels the other way")
                    break
            if not ok:
                bad += 1
                if bad == 1:
                    fail("tint near boundary at col %d row %d: got %04X, view %r, %s" % (col, row, got, fr.view, describe(items)))
    stat_add("tint: plots", 1)
    stat_add("tint: pixels", fr.w * fr.h)


def rand_coord(rng, span):
    return Fraction(rng.randint(-int(span * 8), int(span * 8)), 8)


def rand_num(rng, span):
    return Num(rand_coord(rng, span), rand_coord(rng, span))


def rand_angle(rng):
    c = rng.random()
    if c < 0.7:
        d = rng.choice([1, 2, 3, 4, 5, 6, 8, 12])
        n = rng.randint(-d, d)
        return pi_angle(n, d)
    v = Fraction(rng.randint(-3141, 3141), 1000)
    return Angle(float(v), dec_text(v))


def rand_region(rng, span, kinds=(CIRCLE, ARG, BISECT)):
    kind = rng.choice(kinds)
    if kind == CIRCLE:
        r = Fraction(rng.randint(1, int(span * 8)), 8)
        return Item(CIRCLE, rng.choice([LT, LE, GT, GE]), a=rand_num(rng, span), r=r)
    if kind == BISECT:
        a = rand_num(rng, span)
        b = rand_num(rng, span)
        while b.re == a.re and b.im == a.im:
            b = rand_num(rng, span)
        return Item(BISECT, rng.choice([LT, LE, GT, GE]), a=a, b=b)
    if rng.random() < 0.5:
        op = rng.choice([LT, LE, GT, GE])
        th = rand_angle(rng)
        while (op in (LT, LE) and th.value <= -math.pi + 1e-9) or (op in (GT, GE) and th.value >= math.pi - 1e-9):
            th = rand_angle(rng)
        return Item(ARG, op, a=rand_num(rng, span), th=th)
    x, y = rand_angle(rng), rand_angle(rng)
    while x.value == y.value:
        y = rand_angle(rng)
    if x.value > y.value:
        x, y = y, x
    return Item(ARG, rng.choice([R_LT_LT, R_LE_LT, R_LT_LE, R_LE_LE]), a=rand_num(rng, span), al=x, be=y)


def tint_jobs(rng, n):
    jobs = []
    # Every kind and sign, plainly.
    plain = []
    for op in (LT, LE, GT, GE):
        plain.append([Item(CIRCLE, op, a=Num(1, 1), r=Fraction(5, 2))])
        plain.append([Item(BISECT, op, a=Num(-2, 1), b=Num(3, -1))])
        plain.append([Item(BISECT, op, a=Num(3, -1), b=Num(-2, 1))])
        plain.append([Item(BISECT, op, a=Num(0, 2), b=Num(0, -2))])
        plain.append([Item(BISECT, op, a=Num(2, 0), b=Num(-2, 0))])
    # Wedges with their edges in each quadrant and at the cut.
    pts = [Angle(-math.pi, "-" + PI_BYTE)] + [pi_angle(n_, 4) for n_ in range(-3, 4)] + [Angle(math.pi, PI_BYTE)]
    for i, al in enumerate(pts):
        for be in pts[i + 1:]:
            for op in (R_LT_LT, R_LE_LT, R_LT_LE, R_LE_LE):
                plain.append([Item(ARG, op, a=Num(1, -1), al=al, be=be)])
    for th in pts:
        if th.value > -math.pi:
            for op in (LT, LE):
                plain.append([Item(ARG, op, a=Num(-1, 1), th=th)])
        if th.value < math.pi:
            for op in (GT, GE):
                plain.append([Item(ARG, op, a=Num(0), th=th)])
    for items in plain:
        v = (rng.uniform(-3, 3), rng.uniform(-3, 3), rng.uniform(0.04, 0.2))
        jobs.append(Job(items, [(64, 48, L_TINT, v)], check_tints))
    # Overlaps, at any size.
    for _ in range(n):
        count = rng.randint(1, 8)
        span = rng.choice([4, 10, 100, 1000])
        items = [rand_region(rng, span) for _ in range(count)]
        w, h = rng.choice([(96, 64), (64, 96), (128, 48), (40, 40)])
        mode = rng.random()
        if mode < 0.25:
            view = None  # auto-fit
        else:
            upp = span * 2.5 / h * rng.uniform(0.2, 2)
            view = (float(rng.uniform(-span, span)), float(rng.uniform(-span, span)), upp)
        jobs.append(Job(items, [(w, h, L_TINT, view)], check_tints))
    # Large screens, exactly as the device.
    for _ in range(max(2, n // 40)):
        items = [rand_region(rng, 8) for _ in range(8)]
        jobs.append(Job(items, [(384, 176, L_TINT, None)], check_tints))
    return jobs


def check_bisect_side(job, frames):
    """The pixel at a and the pixel at b: is the tint on the side the spec says?"""
    fr = frames[0]
    it = job.items[0]
    pix = Pix(fr.w, fr.h, fr.view)
    tinted = mix_of(1)
    def at(num):
        x, y = pix.to_px(num.re, num.im)
        col = int(math.floor(float(x) + fr.w / 2))
        row = int(math.floor(fr.h / 2 - float(y)))
        return fr.px[row * fr.w + col]
    a, b = at(it.a), at(it.b)
    want_a = it.op in (LT, LE)
    if (a == tinted) != want_a or (b == tinted) != (not want_a):
        fail("bisector side: pixel at a %04X, at b %04X, %s" % (a, b, describe(job.items)))
    stat_add("bisector sides checked")


def bisect_jobs(rng, n):
    jobs = []
    for _ in range(n):
        for op in (LT, LE, GT, GE):
            a = rand_num(rng, 4)
            b = rand_num(rng, 4)
            while abs(float(a.re - b.re)) + abs(float(a.im - b.im)) < 2:
                b = rand_num(rng, 4)
            # Both orders of the same pair: the side must follow a and b.
            jobs.append(Job([Item(BISECT, op, a=a, b=b)], [(96, 96, L_TINT, (0.0, 0.0, 0.125))], check_bisect_side))
            jobs.append(Job([Item(BISECT, op, a=b, b=a)], [(96, 96, L_TINT, (0.0, 0.0, 0.125))], check_bisect_side))
    return jobs


def check_mix(job, frames):
    """Tints are near 35%, overlaps differ from each part, and the order is the list's."""
    fr = frames[0]
    for bit in range(8):
        c = mix_of(1 << bit)
        for (shift, width) in ((11, 31), (5, 63), (0, 31)):
            pal = (PALETTE[bit] >> shift) & width
            got = (c >> shift) & width
            if pal < width - 8:
                alpha = (width - got) / (width - pal)
                stat_max("tint alpha measured, largest", alpha)
                if not 0.30 <= alpha <= 0.40:
                    fail("tint alpha %.3f on colour %d" % (alpha, bit))
    for i in range(8):
        for j in range(i + 1, 8):
            m = mix_of((1 << i) | (1 << j))
            if m == mix_of(1 << i) or m == mix_of(1 << j):
                fail("overlap of %d and %d does not show" % (i, j))
    # Two discs drawn in view: the overlap must be blend(blend(white, 0), 1).
    want = blend(blend(WHITE, PALETTE[0]), PALETTE[1])
    if fr.px[fr.h // 2 * fr.w + fr.w // 2] != want:
        fail("overlap colour %04X, want %04X" % (fr.px[fr.h // 2 * fr.w + fr.w // 2], want))
    stat_add("overlap colours checked")


# ---------- 2. boundaries ----------


def lb_range(px0, py0, ux, uy, x0, x1, y0, y1, tmin=-1e30, tmax=1e30):
    """The part of the line p0 + t u inside the box, or None."""
    for p, u, lo, hi in ((px0, ux, x0, x1), (py0, uy, y0, y1)):
        if abs(u) < 1e-18:
            if p < lo or p > hi:
                return None
            continue
        a, b = (lo - p) / u, (hi - p) / u
        if a > b:
            a, b = b, a
        tmin = max(tmin, a)
        tmax = min(tmax, b)
    if tmin > tmax:
        return None
    return tmin, tmax


def line_samples(w, h, px0, py0, ux, uy, tmin=-1e30, tmax=1e30, step=0.25):
    m = 1.5
    r = lb_range(px0, py0, ux, uy, -w / 2 + m, w / 2 - m, -h / 2 + m, h / 2 - m, tmin, tmax)
    if r is None:
        return []
    out = []
    t = r[0]
    while t <= r[1]:
        out.append((px0 + ux * t, py0 + uy * t))
        t += step
    return out


def circle_samples(shape, w, h):
    """Points on the circle, in order along it, from solving each column and each row."""
    m = 1.5
    pts = []
    x_lo, x_hi, y_lo, y_hi = -w / 2 + m, w / 2 - m, -h / 2 + m, h / 2 - m
    if not shape.big:
        ax, ay, r = shape.ax, shape.ay, shape.rp
        steps = max(1, int(4))
        for k in range((w - 3) * steps + 1):
            x = x_lo + k / steps
            s2 = r * r - (x - ax) ** 2
            if s2 >= 0:
                s = math.sqrt(s2)
                for y in (ay + s, ay - s):
                    if y_lo <= y <= y_hi:
                        pts.append((x, y))
        for k in range((h - 3) * steps + 1):
            y = y_lo + k / steps
            s2 = r * r - (y - ay) ** 2
            if s2 >= 0:
                s = math.sqrt(s2)
                for x in (ax + s, ax - s):
                    if x_lo <= x <= x_hi:
                        pts.append((x, y))
        pts.sort(key=lambda p: math.atan2(p[1] - ay, p[0] - ax))
        return pts
    ax, ay, r = shape.exact
    D = lambda fr: Decimal(fr.numerator) / Decimal(fr.denominator)
    dax, day, dr = D(ax), D(ay), D(r)
    for k in range((w - 3) * 2 + 1):
        x = x_lo + k / 2
        dx = Decimal(x) - dax
        s2 = dr * dr - dx * dx
        if s2 >= 0:
            s = s2.sqrt()
            for y in (day + s, day - s):
                if y_lo <= y <= y_hi:
                    pts.append((x, float(y)))
    for k in range((h - 3) * 2 + 1):
        y = y_lo + k / 2
        dy = Decimal(y) - day
        s2 = dr * dr - dy * dy
        if s2 >= 0:
            s = s2.sqrt()
            for x in (dax + s, dax - s):
                if x_lo <= x <= x_hi:
                    pts.append((float(x), y))
    # It is straight across the plot: order along the tangent at the plot centre.
    nx, ny = float(dax), float(day)
    pts.sort(key=lambda p: p[0] * ny - p[1] * nx)
    return pts


def drawn_set(fr, colour=None):
    s = set()
    pos = 0
    for row in range(fr.h):
        for col in range(fr.w):
            c = fr.px[pos]
            pos += 1
            if c != WHITE:
                s.add((col, row))
    return s


def near_drawn(drawn, w, h, x, y):
    """The distance to the nearest drawn pixel, and that pixel."""
    col = x + w / 2 - 0.5
    row = h / 2 - 0.5 - y
    c0, r0 = int(math.floor(col)), int(math.floor(row))
    best = 1e9
    where = None
    for r in range(r0 - 1, r0 + 3):
        for c in range(c0 - 1, c0 + 3):
            if (c, r) in drawn:
                d = math.hypot(c - col, r - row)
                if d < best:
                    best, where = d, (c, r)
    return best, where


def component_map(drawn):
    """Each drawn pixel's 8-connected component."""
    label = {}
    n = 0
    for p in drawn:
        if p in label:
            continue
        n += 1
        label[p] = n
        stack = [p]
        while stack:
            c, r = stack.pop()
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    q = (c + dc, r + dr)
                    if q in drawn and q not in label:
                        label[q] = n
                        stack.append(q)
    return label


def walk(samples, drawn, w, h, solid, what):
    """Judge the order of points along a curve: coverage, and the dash pattern."""
    if not samples:
        return
    if solid:
        # Every true point has a drawn pixel near it, and those pixels touch, piece by piece.
        label = component_map(drawn)
        worst = 0.0
        piece = None
        prev = None
        for p in samples:
            if prev is not None and math.hypot(p[0] - prev[0], p[1] - prev[1]) > 3.0:
                piece = None
            prev = p
            d, where = near_drawn(drawn, w, h, p[0], p[1])
            worst = max(worst, d)
            if d > TOL_COVER:
                fail("solid curve: no pixel within %.2f px of a true point: %s" % (d, what))
                return
            if piece is None:
                piece = label[where]
            elif label[where] != piece:
                fail("solid curve is broken at (%.1f, %.1f): %s" % (p[0], p[1], what))
                return
        stat_max("solid curve: furthest true point from a drawn pixel (px)", worst)
        stat_add("solid curves walked")
        return
    # The runs of each piece of curve between the plot's edges, as [on, length].
    pieces = []
    cur = []
    prev = None
    for p in samples:
        if prev is not None:
            step = math.hypot(p[0] - prev[0], p[1] - prev[1])
            if step > 3.0:
                # The curve left the plot and came back.
                pieces.append(cur)
                cur = []
            elif cur:
                cur[-1][1] += step
        on = near_drawn(drawn, w, h, p[0], p[1])[0] <= TOL_DASH
        if not cur or cur[-1][0] != on:
            cur.append([on, 0.0])
        prev = p
    pieces.append(cur)
    covered_runs, gap_runs, inner_dashes = [], [], []
    for piece in pieces:
        runs = []
        for on, length in piece:
            # A true point midway between diagonal neighbours can be just over TOL_DASH from
            # both. That speck is not a gap: it joins the dash on each side of it.
            if on and len(runs) >= 2 and not runs[-1][0] and runs[-1][1] <= SPECK:
                speck = runs.pop()
                runs[-1][1] += speck[1] + length
            else:
                runs.append([on, length])
        for i, (on, length) in enumerate(runs):
            if not on:
                gap_runs.append(length)
                continue
            covered_runs.append(length)
            # The first and last run of a piece are cut by the plot's edge.
            if 0 < i < len(runs) - 1:
                inner_dashes.append(length)
    inner_gaps = gap_runs
    if inner_gaps:
        stat_max("dashed curve: largest gap measured (px)", max(inner_gaps))
        if max(inner_gaps) > MAX_DASH_GAP:
            fail("dash gap of %.2f px: %s" % (max(inner_gaps), what))
    if inner_dashes:
        stat_max("dashed curve: longest dash measured (px)", max(inner_dashes))
        if max(inner_dashes) > MAX_DASH_ON:
            fail("dash of %.2f px: %s" % (max(inner_dashes), what))
        total_len = sum(covered_runs) + sum(gap_runs)
        for d in inner_dashes:
            stat_add("dashes measured")
            # A whole dash on a curve of any length is a dash, not a speck. Dashes are cut
            # short only on tiny circles, whose period has to fit their octant.
            if total_len > 30.0:
                stat_min("dashed curve: shortest whole dash on a long curve (px)", d)
                if d < MIN_DASH_ON:
                    fail("dash of only %.2f px: %s" % (d, what))
    total = sum(covered_runs) + sum(gap_runs)
    if total > 30.0 and not gap_runs:
        fail("dashed curve has no gaps over %.1f px: %s" % (total, what))
    if total > 30.0:
        share = sum(covered_runs) / total
        stat_max("dashed curve: largest covered share", share)
        stat_add("dashed curves walked")
        if not 0.4 < share < 0.95:
            fail("dashed curve covers %.2f of its length: %s" % (share, what))


def check_boundary_circle(job, frames):
    fr = frames[0]
    it = job.items[0]
    pix = Pix(fr.w, fr.h, fr.view)
    shape = TrueCircle(it, pix)
    drawn = drawn_set(fr)
    worst = 0.0
    for col, row in drawn:
        d = shape.dist(pix.X(col), pix.Y(row))
        worst = max(worst, d)
    # Under half a pixel it is a 3 x 3 mark, whose corner is 2.13 px from the centre of the pixel
    # holding the centre, itself up to 0.71 px from the centre.
    mark = float(it.r) / float(fr.view[2]) < 0.5
    if mark and len(drawn) > 9:
        fail("a tiny circle is more than its mark: %d pixels, view %r, %s" % (len(drawn), fr.view, describe(job.items)))
    if not mark:
        stat_max("circle: furthest drawn pixel from the curve (px)", worst)
    if worst > (2.84 if mark else TOL_DRAWN):
        fail("circle pixel %.3f px off, view %r, %s" % (worst, fr.view, describe(job.items)))
    solid = it.op in (EQ, LE, GE)
    samples = circle_samples(shape, fr.w, fr.h)
    walk(samples, drawn, fr.w, fr.h, solid, "view %r, %s" % (fr.view, describe(job.items)))
    if not samples:
        stat_add("circles off the plot")


def check_boundary_bisect(job, frames):
    fr = frames[0]
    it = job.items[0]
    pix = Pix(fr.w, fr.h, fr.view)
    shape = TrueBisect(it, pix)
    drawn = drawn_set(fr)
    worst = 0.0
    for col, row in drawn:
        worst = max(worst, shape.dist(pix.X(col), pix.Y(row)))
    stat_max("bisector: furthest drawn pixel from the line (px)", worst)
    if worst > TOL_DRAWN:
        fail("bisector pixel %.3f px off, view %r, %s" % (worst, fr.view, describe(job.items)))
    fx, fy = shape.nx * shape.d, shape.ny * shape.d
    samples = line_samples(fr.w, fr.h, fx, fy, -shape.ny, shape.nx)
    walk(samples, drawn, fr.w, fr.h, it.op in (EQ, LE, GE), "view %r, %s" % (fr.view, describe(job.items)))


def check_boundary_ray(job, frames):
    """Half-lines and wedges: each edge, its style, the hollow vertex, nothing else."""
    fr = frames[0]
    it = job.items[0]
    pix = Pix(fr.w, fr.h, fr.view)
    vx, vy = pix.to_px(it.a.re, it.a.im)
    vx, vy = float(vx), float(vy)
    drawn = drawn_set(fr)
    if it.op == EQ:
        edges = [(it.th.value, True)]
    else:
        al, be = it.wedge_angles()
        low, high = it.edge_solid()
        if al <= -math.pi + 1e-15 and be >= math.pi - 1e-15:
            edges = [(be, high)]
        else:
            edges = [(al, low), (be, high)]
    rays = [(math.cos(a), math.sin(a), s) for a, s in edges]
    worst = 0.0
    for col, row in drawn:
        X, Y = pix.X(col), pix.Y(row)
        if math.hypot(X - vx, Y - vy) <= 5.0:
            continue
        d = min(ray_dist(X, Y, vx, vy, u, v) for u, v, _ in rays)
        worst = max(worst, d)
    stat_max("ray: furthest drawn pixel from an edge (px)", worst)
    if worst > TOL_DRAWN:
        fail("ray pixel %.3f px off, view %r, %s" % (worst, fr.view, describe(job.items)))
    for u, v, solid in rays:
        samples = [p for p in line_samples(fr.w, fr.h, vx, vy, u, v, tmin=8.0)]
        # Where two edges are close, one edge's pixels can pass for the other's.
        other = [o for o in rays if o[0] != u or o[1] != v]
        samples = [p for p in samples if all(ray_dist(p[0], p[1], vx, vy, o[0], o[1]) > 2.5 for o in other)]
        walk(samples, drawn, fr.w, fr.h, solid, "edge at (%.3f, %.3f), view %r, %s" % (u, v, fr.view, describe(job.items)))
    # The hollow vertex, when it is well on the plot: colour round it, white in it.
    col = int(math.floor(vx + fr.w / 2))
    row = int(math.floor(fr.h / 2 - vy))
    if 5 <= col < fr.w - 5 and 5 <= row < fr.h - 5:
        # A vertex on a pixel's edge may round either way, by a parsing's last bit.
        found = False
        for c0, r0 in ((col + dc, row + dr) for dc in (0, -1, 1) for dr in (0, -1, 1)):
            centre = fr.px[r0 * fr.w + c0]
            ring = sum(1 for dc, dr in ((3, 0), (-3, 0), (0, 3), (0, -3)) if fr.px[(r0 + dr) * fr.w + c0 + dc] != WHITE)
            if centre == WHITE and ring == 4:
                found = True
                stat_max("hollow vertex: pixels from where the maths puts it", abs(c0 - col) + abs(r0 - row))
        if not found:
            fail("hollow vertex not found at col %d row %d, %s" % (col, row, describe(job.items)))
        stat_add("hollow vertices checked")


def check_pan_stable(job, frames):
    """A dashed circle, panned by whole pixels: the same pixels, moved, wherever it is clipped."""
    a, b = frames
    w, h = a.w, a.h
    dc = round((b.view[0] - a.view[0]) / a.view[2])
    dr = round((b.view[1] - a.view[1]) / a.view[2])
    # Going right by dc moves the picture left by dc; going up by dr moves it down by dr.
    shared = 0
    for r in range(h):
        for c in range(w):
            c2, r2 = c - dc, r + dr
            if 0 <= c2 < w and 0 <= r2 < h:
                if a.px[r * w + c] != WHITE:
                    shared += 1
                if a.px[r * w + c] != b.px[r2 * w + c2]:
                    fail("a pan moved the dashes at col %d row %d: %r to %r, %s" % (c, r, a.view, b.view, describe(job.items)))
                    return
    stat_add("dashes stay put under a pan: pairs of views")
    stat_add("dashes stay put under a pan: drawn pixels compared", shared)


def pan_stable_jobs(rng, n):
    jobs = []
    for _ in range(n):
        upp = 2.0 ** rng.randint(-8, 2)
        rp = rng.uniform(5.0, 400.0)
        r = Fraction(max(1, round(rp * upp * 256)), 256)
        it = Item(CIRCLE, rng.choice([LT, GT]), a=Num(Fraction(rng.randint(-64, 64), 8), Fraction(rng.randint(-64, 64), 8)), r=r)
        x, y = float(it.a.re) + rng.randint(-60, 60) * upp, float(it.a.im) + rng.randint(-60, 60) * upp
        dx, dy = rng.randint(-40, 40), rng.randint(-40, 40)
        views = [(x, y, upp), (x + dx * upp, y + dy * upp, upp)]
        jobs.append(Job([it], [(160, 120, L_BOUNDARY, views[0]), (160, 120, L_BOUNDARY, views[1])], check_pan_stable))
    return jobs


def point_on_circle_view(rng, it, upp, jitter_px=30.0):
    ang = rng.uniform(-math.pi, math.pi)
    rx = float(it.a.re) + float(it.r) * math.cos(ang)
    ry = float(it.a.im) + float(it.r) * math.sin(ang)
    return (rx + rng.uniform(-jitter_px, jitter_px) * upp, ry + rng.uniform(-jitter_px, jitter_px) * upp, upp)


def boundary_jobs(rng, n):
    jobs = []
    ops = [EQ, LT, LE, GT, GE]
    # Circles across all scales, through the plot.
    for _ in range(n):
        upp = 10 ** rng.uniform(-6, 9)
        rpx = 10 ** rng.uniform(0, 11) if rng.random() < 0.8 else rng.uniform(1.2, 60)
        r = Fraction(rpx * upp).limit_denominator(10**6)
        if r <= 0 or r > 10**9:
            r = Fraction(rng.randint(1, 10**9))
        if r.numerator > 10**9 or r.denominator > 10**9 or 10**9 % r.denominator != 0:
            r = Fraction(max(1, min(10**9, int(r))))
        if r > 10**9:
            r = Fraction(10**9)
        a = Num(Fraction(rng.randint(-10**6, 10**6)), Fraction(rng.randint(-10**6, 10**6)))
        it = Item(CIRCLE, rng.choice(ops), a=a, r=r)
        v = point_on_circle_view(rng, it, upp)
        if max(abs(v[0]), abs(v[1])) / upp > 2e12:
            v = (v[0], v[1], max(abs(v[0]), abs(v[1])) / 2e12)
        jobs.append(Job([it], [(rng.choice([96, 128, 200]), rng.choice([64, 96]), L_BOUNDARY, v)], check_boundary_circle))
        if it.is_region():
            jobs.append(Job([it], [(48, 32, L_TINT, v)], check_tints))
    # Whole small circles on the plot.
    for _ in range(n // 2):
        rp = rng.uniform(1.0, 45)
        r = Fraction(rng.randint(1, 800), 16)
        upp = float(r) / rp
        it = Item(CIRCLE, rng.choice(ops), a=rand_num(rng, 8), r=r)
        v = (float(it.a.re) + rng.uniform(-2, 2) * upp, float(it.a.im) + rng.uniform(-2, 2) * upp, upp)
        jobs.append(Job([it], [(128, 110, L_BOUNDARY, v)], check_boundary_circle))
    # Circles about a pixel across, at every sub-pixel offset: at a radius of nearly a pixel
    # the far side of the curve is out of reach of any one pixel.
    for _ in range(max(40, n // 2)):
        rp = rng.uniform(0.5, 1.5)
        upp = 1.0 / rp
        it = Item(CIRCLE, rng.choice(ops), a=rand_num(rng, 8), r=Fraction(1))
        v = (float(it.a.re) + rng.uniform(-6, 6) * upp, float(it.a.im) + rng.uniform(-6, 6) * upp, upp)
        jobs.append(Job([it], [(48, 32, L_BOUNDARY, v)], check_boundary_circle))
    # Exact tangents at the extremes: they pass exactly through the origin of the view.
    big = 10**9
    for r_int, centres in ((big, [(big, 0), (-big, 0), (0, big), (0, -big)]), (1000, [(1000, 0), (0, -1000)])):
        for cx, cy in centres:
            for op in ops:
                for upp in (1e-6, 1e-3, 1.0):
                    it = Item(CIRCLE, op, a=Num(cx, cy), r=Fraction(r_int))
                    jobs.append(Job([it], [(120, 80, L_BOUNDARY, (0.0, 0.0, upp))], check_boundary_circle))
                    jobs.append(Job([it], [(120, 80, L_TINT, (0.0, 0.0, upp))], check_tints))
    # The largest numbers there are: k sqrt(N) with both at the limit.
    k, N = 1000000000, 999999937
    val = surd_value(k, N)
    text = "%d%s%d" % (k, ROOT_BYTE, N)
    for op in ops:
        for upp in (1e-6, 1.0, 1e6):
            it = Item(CIRCLE, op, a=Num(val, 0, text), r=val, r_text=text)
            jobs.append(Job([it], [(120, 80, L_BOUNDARY, (0.0, 0.0, upp))], check_boundary_circle))
            jobs.append(Job([it], [(64, 48, L_TINT, (0.0, 0.0, upp))], check_tints))
    # Tangent to the plot's own edges, and just clear of them.
    for _ in range(n // 4):
        upp = 10 ** rng.uniform(-3, 3)
        w, h = 120, 80
        rp = rng.choice([20.0, 500.0, 4e6, 1e9])
        r = Fraction(max(1, round(rp * upp)))
        rp = float(r) / upp
        gap = rng.choice([-1.5, -0.5, 0.0, 0.5, 1.5])
        side = rng.randrange(4)
        off = {0: (w / 2 + gap + rp, 0.0), 1: (-w / 2 - gap - rp, 0.0), 2: (0.0, h / 2 + gap + rp), 3: (0.0, -h / 2 - gap - rp)}[side]
        cx = Fraction(round(off[0] * upp))
        cy = Fraction(round(off[1] * upp))
        if abs(cx) > 10**9 or abs(cy) > 10**9 or r > 10**9:
            continue
        it = Item(CIRCLE, rng.choice(ops), a=Num(cx, cy), r=r)
        jobs.append(Job([it], [(w, h, L_BOUNDARY, (0.0, 0.0, upp))], check_boundary_circle))
    # Far off the plot: nothing to draw, and all or none of the tint.
    for _ in range(n // 4):
        for op in (LE, GE):
            a = Num(Fraction(rng.randint(10**7, 10**9) * rng.choice([-1, 1])), Fraction(rng.randint(10**7, 10**9) * rng.choice([-1, 1])))
            it = Item(CIRCLE, op, a=a, r=Fraction(rng.randint(1, 1000)))
            jobs.append(Job([it], [(64, 48, L_BOUNDARY, (0.0, 0.0, 10 ** rng.uniform(-6, 2)))], check_boundary_circle))
            jobs.append(Job([it], [(64, 48, L_TINT, (0.0, 0.0, 10 ** rng.uniform(-6, 2)))], check_tints))
    # Bisectors at all scales.
    for _ in range(n):
        upp = 10 ** rng.uniform(-6, 9)
        a = Num(Fraction(rng.randint(-10**8, 10**8), 100), Fraction(rng.randint(-10**8, 10**8), 100))
        b = Num(Fraction(rng.randint(-10**8, 10**8), 100), Fraction(rng.randint(-10**8, 10**8), 100))
        if a.re == b.re and a.im == b.im:
            continue
        it = Item(BISECT, rng.choice(ops), a=a, b=b)
        mx, my = float(a.re + b.re) / 2, float(a.im + b.im) / 2
        v = (mx + rng.uniform(-30, 30) * upp, my + rng.uniform(-30, 30) * upp, upp)
        jobs.append(Job([it], [(rng.choice([96, 200]), rng.choice([64, 96]), L_BOUNDARY, v)], check_boundary_bisect))
        if it.is_region():
            jobs.append(Job([it], [(48, 32, L_TINT, v)], check_tints))
    # Every direction for lines, with dashes: including nearly level and upright.
    for k_ in range(0, 73):
        ang = k_ * math.pi / 36 + (0.0003 if k_ % 9 == 0 else 0.0)
        a = Num(Fraction(round(math.cos(ang) * 1000), 100), Fraction(round(math.sin(ang) * 1000), 100))
        b = Num(-a.re, -a.im)
        if a.re == 0 and a.im == 0:
            continue
        for op in (EQ, LT):
            jobs.append(Job([Item(BISECT, op, a=a, b=b)], [(200, 150, L_BOUNDARY, (0.0, 0.0, 0.05))], check_boundary_bisect))
    # Rays and wedges: all quadrants, on and off the plot, at all scales.
    for _ in range(n):
        upp = 10 ** rng.uniform(-6, 8)
        vx = Fraction(rng.randint(-10**6, 10**6), 100)
        vy = Fraction(rng.randint(-10**6, 10**6), 100)
        d = rng.choice([1, 2, 3, 4, 6, 8, 12])
        if rng.random() < 0.3:
            th = rand_angle(rng)
            it = Item(ARG, EQ, a=Num(vx, vy), th=th)
        else:
            it = rand_region(rng, 4, kinds=(ARG,))
            it.a = Num(vx, vy)
        off = rng.choice([0.0, 0.0, 30.0, 300.0, 1e5])
        v = (float(vx) + rng.uniform(-1, 1) * off * upp, float(vy) + rng.uniform(-1, 1) * off * upp, upp)
        if max(abs(v[0]), abs(v[1])) / upp > 1e11:
            continue
        jobs.append(Job([it], [(rng.choice([96, 160]), rng.choice([64, 96]), L_BOUNDARY, v)], check_boundary_ray))
        if it.is_region():
            jobs.append(Job([it], [(48, 32, L_TINT, v)], check_tints))
    # The conventions at the cut, spelled out.
    minus_pi, plus_pi = Angle(-math.pi, "-" + PI_BYTE), Angle(math.pi, PI_BYTE)
    conv = [
        Item(ARG, LT, a=Num(0), th=plus_pi),
        Item(ARG, LE, a=Num(0), th=plus_pi),
        Item(ARG, LE, a=Num(0), th=pi_angle(1, 2)),
        Item(ARG, GE, a=Num(0), th=pi_angle(1, 2)),
        Item(ARG, GT, a=Num(0), th=pi_angle(-1, 2)),
        Item(ARG, GT, a=Num(0), th=minus_pi),
        Item(ARG, R_LE_LE, a=Num(0), al=minus_pi, be=pi_angle(1, 3)),
        Item(ARG, R_LE_LE, a=Num(0), al=minus_pi, be=plus_pi),
        Item(ARG, R_LT_LT, a=Num(0), al=minus_pi, be=plus_pi),
        Item(ARG, EQ, a=Num(0), th=plus_pi),
    ]
    for it in conv:
        jobs.append(Job([it], [(160, 120, L_BOUNDARY, (0.0, 0.0, 0.05))], check_boundary_ray))
        jobs.append(Job([it], [(96, 64, L_TINT, (0.5, 0.25, 0.08))], check_tints))
    return jobs


# ---------- 3. equal scale and auto-fit ----------


def extent_of(items):
    xs, ys = [Fraction(0)], [Fraction(0)]
    for it in items:
        if it.kind == POINT:
            xs.append(it.z.re)
            ys.append(it.z.im)
        elif it.kind == CIRCLE:
            xs += [it.a.re - it.r, it.a.re + it.r]
            ys += [it.a.im - it.r, it.a.im + it.r]
        elif it.kind == ARG:
            xs.append(it.a.re)
            ys.append(it.a.im)
        else:
            xs += [it.a.re, it.b.re, (it.a.re + it.b.re) / 2]
            ys += [it.a.im, it.b.im, (it.a.im + it.b.im) / 2]
    return min(xs), max(xs), min(ys), max(ys)


def check_fit(job, frames):
    fr = frames[0]
    w, h = fr.w, fr.h
    cx, cy, upp = frac(fr.view[0]), frac(fr.view[1]), frac(fr.view[2])
    hw, hh = upp * w / 2, upp * h / 2
    x0, x1, y0, y1 = extent_of(job.items)
    if x0 == x1 and y0 == y1:
        span = float(upp) * h
        if abs(span - 10.0) > 1e-9 or cx != 0 or cy != 0:
            fail("empty extent should be -5 to 5 across the height, got %r" % (fr.view,))
        stat_add("fit: empty extents")
        return
    # Rounding of a double value aside, everything is inside, with room.
    room = min(x0 - (cx - hw), (cx + hw) - x1, y0 - (cy - hh), (cy + hh) - y1)
    big = max(abs(x0), abs(x1), abs(y0), abs(y1))
    if room < -big * Fraction(1, 10**13):
        fail("fit leaves something out by %g: view %r, %s" % (float(room), fr.view, describe(job.items)))
    # The margin: the tighter axis has about 12% of its size on each side.
    sx, sy = x1 - x0, y1 - y0
    tx = float((hw * 2 - sx) / 2 / sx) if sx > 0 else 1e9
    ty = float((hh * 2 - sy) / 2 / sy) if sy > 0 else 1e9
    m = min(tx, ty)
    if float(upp) > UPP_MIN:
        if not 0.115 <= m <= 0.125:
            fail("fit margin %.4f: view %r, %s" % (m, fr.view, describe(job.items)))
        stat_max("fit: margin each side on the tighter axis, largest seen", m)
    stat_add("fit: lists checked")


def rand_item_any(rng, span):
    k = rng.choice([POINT, CIRCLE, ARG, BISECT])
    if k == POINT:
        return Item(POINT, EQ, z=rand_num(rng, span), line=rng.randint(0, 1))
    if k == CIRCLE and rng.random() < 0.3:
        return Item(CIRCLE, EQ, a=rand_num(rng, span), r=Fraction(rng.randint(1, max(1, int(span * 8))), 8))
    if k == BISECT and rng.random() < 0.3:
        return Item(BISECT, EQ, a=Num(1, 1), b=rand_num(rng, span) if rng.random() < 0.9 else Num(0, 0))
    return rand_region(rng, span, kinds=(k,) if k != POINT else (CIRCLE,))


def fit_jobs(rng, n):
    jobs = [
        Job([], [(384, 176, L_ALL, None)], check_fit),
        Job([Item(POINT, EQ, z=Num(0))], [(384, 176, L_ALL, None)], check_fit),
        Job([Item(ARG, EQ, a=Num(0), th=pi_angle(1, 3))], [(384, 176, L_ALL, None)], check_fit),
        Job([Item(POINT, EQ, z=Num(5, 0))], [(384, 176, L_ALL, None)], check_fit),
        Job([Item(POINT, EQ, z=Num(0, 5))], [(384, 176, L_ALL, None)], check_fit),
        Job([Item(CIRCLE, LE, a=Num(0), r=Fraction(1, 1000000000))], [(384, 176, L_ALL, None)], check_fit),
    ]
    for _ in range(n):
        span = rng.choice([1, 5, 40, 1000, 1000000, 100000000])
        items = []
        for _ in range(rng.randint(1, 8)):
            it = rand_item_any(rng, span)
            if it.kind == BISECT and it.a.re == it.b.re and it.a.im == it.b.im:
                continue
            items.append(it)
        jobs.append(Job(items, [(rng.choice([384, 200, 96]), rng.choice([176, 216, 64]), L_ALL, None)], check_fit))
    return jobs


def check_round(job, frames):
    """A whole circle measured from its pixels alone: is it round, and the right size?"""
    fr = frames[0]
    it = job.items[0]
    upp = fr.view[2]
    drawn = sorted(drawn_set(fr))
    if not drawn:
        fail("round: nothing drawn, %s" % describe(job.items))
        return
    xs = [c for c, _ in drawn]
    ys = [r for _, r in drawn]
    width, height = max(xs) - min(xs) + 1, max(ys) - min(ys) + 1
    stat_max("round: largest width minus height (px)", abs(width - height))
    if abs(width - height) > 1:
        fail("circle is %d by %d px: view %r, %s" % (width, height, fr.view, describe(job.items)))
    ccol = (max(xs) + min(xs)) / 2
    crow = (max(ys) + min(ys)) / 2
    radii = [math.hypot(c - ccol, r - crow) for c, r in drawn]
    want = float(it.r) / upp
    dev = max(abs(q - want) for q in radii)
    stat_max("round: largest radius error, measured from pixels (px)", dev)
    if dev > 1.6:
        fail("circle radius off by %.2f px: view %r, %s" % (dev, fr.view, describe(job.items)))
    stat_add("round: circles measured")


def round_jobs(rng, n):
    jobs = []
    for _ in range(n):
        rp = rng.uniform(4.0, 70.0)
        r = Fraction(rng.randint(1, 10**6), 1000)
        upp = float(r) / rp
        c = Num(Fraction(rng.randint(-10**4, 10**4), 16), Fraction(rng.randint(-10**4, 10**4), 16))
        it = Item(CIRCLE, EQ, a=c, r=r)
        v = (float(c.re) + rng.uniform(-3, 3) * upp, float(c.im) + rng.uniform(-3, 3) * upp, upp)
        jobs.append(Job([it], [(200, 160, L_BOUNDARY, v)], check_round))
    return jobs


def dots_of(fr):
    """Centroids of the 8-connected dots in a points-only frame."""
    drawn = drawn_set(fr)
    seen = set()
    out = []
    for p in sorted(drawn):
        if p in seen:
            continue
        stack = [p]
        seen.add(p)
        pts = []
        while stack:
            c, r = stack.pop()
            pts.append((c, r))
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    q = (c + dc, r + dr)
                    if q in drawn and q not in seen:
                        seen.add(q)
                        stack.append(q)
        out.append((sum(c for c, _ in pts) / len(pts), sum(r for _, r in pts) / len(pts), len(pts)))
    return out


def check_units(job, frames):
    """Three points a unit-square apart: the pixel offsets are the same in x and y."""
    fr = frames[0]
    dots = dots_of(fr)
    upp = fr.view[2]
    if len(dots) != 3:
        fail("units: %d dots, not 3: %r %s" % (len(dots), fr.view, describe(job.items)))
        return
    z = job.items[0].z
    d = job.items[1].z.re - z.re
    want = float(d) / upp
    # Order by position: bottom-left, bottom-right, top-left.
    dots.sort(key=lambda t: (t[0], -t[1]))
    bl, tl, br = dots[0], dots[1], dots[2]
    dx = br[0] - bl[0]
    dy = bl[1] - tl[1]
    stat_max("units: largest difference of x and y scale, from dots (px)", abs(dx - dy))
    if abs(dx - dy) > 1.0 or abs(dx - want) > 1.0:
        fail("units: x %.2f px, y %.2f px, want %.2f, view %r" % (dx, dy, want, fr.view))
    stat_add("units: views measured")


def unit_jobs(rng, n):
    jobs = []
    for _ in range(n):
        upp = 10 ** rng.uniform(-6, 9)
        d = Fraction(max(1, int(rng.uniform(20, 60) * upp)))
        if upp < 1:
            d = Fraction(int(rng.uniform(20, 60) * upp * 2**24), 2**24)
            d = d.limit_denominator(1000000)
            if d <= 0:
                continue
            n_d = 10**6
            d = Fraction(max(1, round(float(d) * n_d)), n_d)
            upp = float(d) / rng.uniform(20, 60)
        # A view below the zoom's limit is drawn at the limit, which is not this test's point.
        if d > 10**8 or upp < UPP_MIN:
            continue
        x = Fraction(rng.randint(-1000, 1000))
        y = Fraction(rng.randint(-1000, 1000))
        items = [Item(POINT, EQ, z=Num(x, y)), Item(POINT, EQ, z=Num(x + d, y)), Item(POINT, EQ, z=Num(x, y + d))]
        v = (float(x + d / 2), float(y + d / 2), upp)
        jobs.append(Job(items, [(200, 200, L_POINTS, v)], check_units))
    return jobs


# ---------- 4. grid, axes and labels ----------


def nice_step(upp):
    """The smallest 1, 2 or 5 x 10^k that is at least 24 px, exactly."""
    target = Fraction(upp) * 24
    k = -60
    best = None
    while k < 40:
        for m in (1, 2, 5):
            s = m * Fraction(10) ** k
            if s >= target:
                best = (m, k, s)
                return best
        k += 1
    return best


def expected_ticks(c, upp, n, flip):
    """(k, pixel index) of each tick that falls on the plot."""
    m, e, step = nice_step(upp)
    c_f, u_f = Fraction(c), Fraction(upp)
    lo = c_f - u_f * n / 2
    hi = c_f + u_f * n / 2
    k = math.ceil(lo / step)
    out = []
    raws = []
    while k * step <= hi:
        off = (k * step - c_f) / u_f
        raw = (Fraction(n, 2) - Fraction(1, 2) + (-off if flip else off))
        pos = math.floor(raw + Fraction(1, 2))
        if 0 <= pos < n:
            out.append((k, pos))
            raws.append(float(raw))
        k += 1
    return out, m, e, step, sorted(raws)


def place_tol(c, upp, n):
    """How far a position in px can be moved by the rounding of doubles, at this view."""
    return max(1e-6, 8 * (abs(c) + n * upp) * 2.0**-53 / upp)


def check_grid(job, frames):
    tint, grid, axes, full = frames
    w, h = tint.w, tint.h
    cx, cy, upp = tint.view
    xt, m, e, step, x_raw = expected_ticks(cx, upp, w, False)
    yt, _, _, _, y_raw = expected_ticks(cy, upp, h, True)
    # The spacing is equal both ways and at least 24 px.
    spacing = float(step) / upp
    stat_max("grid: largest spacing in px", spacing)
    if spacing < 24.0:
        fail("grid spacing %.3f px" % spacing)
    resolved = abs(cx) + w * upp < float(step) * 2**49 and abs(cy) + h * upp < float(step) * 2**49
    # Which columns and rows did the grid change? It must change exactly those.
    cols = {}
    rows = {}
    pos = 0
    for r in range(h):
        for c in range(w):
            t, g = tint.px[pos], grid.px[pos]
            pos += 1
            if t != g:
                cols[c] = cols.get(c, 0) + 1
                rows[r] = rows.get(r, 0) + 1
                if g != dim(t):
                    fail("grid pixel is %04X over %04X, want %04X" % (g, t, dim(t)))
                    return
    full_cols = sorted(c for c, n in cols.items() if n >= h - len(yt) - 1 and n > 0)
    full_rows = sorted(r for r, n in rows.items() if n >= w - len(xt) - 1 and n > 0)
    if resolved:
        for name, want, got, tol in (("column", x_raw, full_cols, place_tol(cx, upp, w)), ("row", y_raw, full_rows, place_tol(cy, upp, h))):
            if len(want) != len(got) or any(abs(a - b) > 0.5 + tol for a, b in zip(want, got)):
                fail("grid %ss %r, want %r, view %r" % (name, got, want, tint.view))
                return
            stat_add("grid lines placed exactly", len(got))
    # Axes on the plot where the origin says, dark, and over the tint.
    col0 = math.floor(Fraction(w, 2) - Fraction(cx) / Fraction(upp))
    row0 = math.floor(Fraction(h, 2) + Fraction(cy) / Fraction(upp))
    axis_cols = [c for c in range(w) if all(axes.px[r * w + c] == AXIS for r in range(h))]
    axis_rows = [r for r in range(h) if all(axes.px[r * w + c] == AXIS for c in range(w))]
    col_raw = float(Fraction(w, 2) - Fraction(1, 2) - Fraction(cx) / Fraction(upp))
    row_raw = float(Fraction(h, 2) - Fraction(1, 2) + Fraction(cy) / Fraction(upp))
    for name, at, n, got, raw, tol in (("imaginary", col0, w, axis_cols, col_raw, place_tol(cx, upp, w)), ("real", row0, h, axis_rows, row_raw, place_tol(cy, upp, h))):
        if 0 <= at < n:
            # A full line of the axis colour, in the pixel that holds zero.
            if not any(abs(g - raw) <= 0.5 + tol for g in got):
                fail("%s axis not in pixel %d: %r, view %r" % (name, at, got, tint.view))
            stat_add("axes placed exactly")
        elif at < -1 or at > n:
            if got:
                fail("%s axis drawn at %r though off the plot, view %r" % (name, got, tint.view))
    stat_add("grid and axes: views checked")
    check_labels(full, xt, yt, m, e, step, col0, row0)


def check_labels(fr, xt, yt, m, e, step, col0, row0):
    w, h = fr.w, fr.h
    rects = []
    names = set()
    xpos = {k * m: p for k, p in xt}
    ypos = {k * m: p for k, p in yt}
    xlab_row = 0 if row0 < 0 else h - 15 if row0 + 2 + 15 > h else row0 + 2
    x_labelled, x_widest = [], 0
    for x, y, colour, text in fr.labels:
        tw = len(text) * 9
        if x < 0 or y < 0 or x + tw > w or y + 15 > h:
            fail("label %r at %d,%d is off the plot: view %r" % (text, x, y, fr.view))
        rects.append((x, y, tw, text))
        if text in ("Re", "Im") or text[0] == "z":
            names.add(text)
            continue
        # The label says the value of a tick that is on the plot, exactly.
        try:
            v = Fraction(Decimal(text))
        except Exception:
            fail("label %r is not a number" % text)
            continue
        unit = Fraction(10) ** e
        K = v / unit
        if K.denominator != 1:
            fail("label %r is not a tick value, view %r" % (text, fr.view))
            continue
        K = int(K)
        on_x = K in xpos and abs(x + tw / 2 - xpos[K]) <= tw / 2 + 12
        on_y = K in ypos and abs(y + 7 - ypos[K]) <= 8
        if K in xpos and K in ypos and not (on_x or on_y):
            fail("label %r at %d,%d is at neither of its ticks, view %r" % (text, x, y, fr.view))
        elif K not in xpos and K not in ypos:
            fail("label %r has no tick on the plot, view %r" % (text, fr.view))
        # Off-plot axes: labels stay at the edge.
        if on_x and not on_y and not (0 <= row0 < h):
            if y not in (0, h - 15):
                fail("x label %r not at the edge: y=%d, view %r" % (text, y, fr.view))
        if on_y and not on_x and not (0 <= col0 < w):
            if x not in (1, w - tw - 1):
                fail("y label %r not at the edge: x=%d, view %r" % (text, x, fr.view))
        # A label on the real axis's row sits on its tick: dropped if it would not fit, never moved.
        if y == xlab_row and K in xpos:
            pos = xpos[K]
            if K != 0:
                if x != pos - tw // 2:
                    fail("x label %r at x=%d is not centred on its tick at %d, view %r" % (text, x, pos, fr.view))
            elif x != pos - tw - 2 and not (pos - tw - 2 < 0 and x == pos + 2):
                fail("x label 0 at x=%d is not beside the axis at %d, view %r" % (x, pos, fr.view))
            x_labelled.append(K // m)
            x_widest = max(x_widest, tw)
            stat_add("labels: x labels on their ticks")
        stat_add("labels: tick values checked")
    # The labelled ticks are every S-th, for a round S that makes room for the text.
    if len(xt) >= 2 and any(x_labelled):
        g = 0
        for k in x_labelled:
            g = math.gcd(g, abs(k))
        spacing = xt[1][1] - xt[0][1]
        best, scale = 0, 1
        while scale <= g:
            for s in (1, 2, 4 if m == 5 else 5):
                if g % (s * scale) == 0:
                    best = s * scale
            scale *= 10
        if best * spacing < x_widest + 9:
            fail("x labels at every %d-th tick (grid mantissa %d) are not at a round stride, view %r"
                 % (g, m, fr.view))
        stat_add("labels: x label strides checked")
    for i, a in enumerate(rects):
        for b in rects[i + 1:]:
            if a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + 15 and b[1] < a[1] + 15:
                fail("labels %r and %r collide, view %r" % (a[3], b[3], fr.view))
    if w >= 200 and h >= 100 and ("Re" not in names or "Im" not in names):
        fail("axis names missing: %r, view %r" % (sorted(names), fr.view))


def grid_jobs(rng, n):
    jobs = []
    for _ in range(n):
        items = [rand_region(rng, 5) for _ in range(rng.randint(0, 3))]
        upp = 10 ** rng.uniform(-6, 9)
        mode = rng.randrange(4)
        if mode == 0:
            v = (0.0, 0.0, upp)
        elif mode == 1:
            v = (rng.uniform(-100, 100) * upp, rng.uniform(-60, 60) * upp, upp)
        elif mode == 2:
            # An axis off the plot.
            v = (rng.uniform(300, 2000) * upp * rng.choice([-1, 1]), rng.uniform(100, 500) * upp * rng.choice([-1, 1]), upp)
        else:
            v = (rng.uniform(-1, 1) * 1000.0, rng.uniform(-1, 1) * 1000.0, min(upp, 1.0))
        w, h = rng.choice([(384, 176), (200, 100)])
        frames = [(w, h, L_TINT, v), (w, h, L_TINT | L_GRID, v), (w, h, L_AXES, v), (w, h, L_ALL, v)]
        jobs.append(Job(items, frames, check_grid))
    return jobs


# ---------- 5. points, labels and lines from 0 ----------


def check_dot(fr, colour):
    """A points-only frame of one point: a filled dot of radius 3, wholly on the plot."""
    got = {(c, r) for r in range(fr.h) for c in range(fr.w) if fr.px[r * fr.w + c] == colour}
    if not got:
        return
    c0, c1 = min(c for c, _ in got), max(c for c, _ in got)
    r0, r1 = min(r for _, r in got), max(r for _, r in got)
    if c0 == 0 or r0 == 0 or c1 == fr.w - 1 or r1 == fr.h - 1:
        return  # clipped by the plot's edge
    ccol, crow = (c0 + c1) // 2, (r0 + r1) // 2
    want = {(ccol + dc, crow + dr) for dc in range(-3, 4) for dr in range(-3, 4) if dc * dc + dr * dr <= 10}
    stat_add("point dots measured")
    if got != want:
        fail("the dot is %d by %d px with %d pixels, not filled radius 3 (%d), view %r" % (c1 - c0 + 1, r1 - r0 + 1, len(got), len(want), fr.view))


def check_points(job, frames):
    dots, lines = frames[0], frames[1]
    if len(frames) > 2:
        check_dot(frames[2], PALETTE[0])
    w, h = dots.w, dots.h
    pix = Pix(w, h, dots.view)
    labels = {t: (x, y, c) for x, y, c, t in dots.labels}
    drawn = set()
    expected_labels = set()
    for i, it in enumerate(job.items):
        if it.kind != POINT:
            continue
        x, y = pix.to_px(it.z.re, it.z.im)
        x, y = float(x), float(y)
        col = math.floor(x + w / 2)
        row = math.floor(h / 2 - y)
        name = "z%d" % (i + 1)
        if 0 <= col < w and 0 <= row < h:
            expected_labels.add(name)
            colour = PALETTE[i]
            # Another point's dot or a label, drawn later, may cover it.
            covered = any(
                other.kind == POINT
                and math.hypot(float((other.z.re - it.z.re) / pix.upp), float((other.z.im - it.z.im) / pix.upp)) < 9
                for other in job.items[i + 1:]
            ) or any(x_ - 2 <= col <= x_ + 9 * len(t_) + 1 and y_ - 2 <= row <= y_ + 16 for x_, y_, _, t_ in dots.labels)
            if not covered and dots.px[row * w + col] != colour and not any(
                dots.px[(row + dr) * w + col + dc] == colour
                for dr in (-1, 0, 1)
                for dc in (-1, 0, 1)
                if 0 <= row + dr < h and 0 <= col + dc < w
            ):
                fail("point %s is not at col %d row %d, view %r" % (name, col, row, dots.view))
            if name not in labels:
                # Only a name with nowhere to go may be left out: any corner by the dot that
                # is on the plot and clear of other names, however the pixel rounded, would do.
                def clear(cx, cy):
                    return 0 <= cx and 0 <= cy and cx + 18 <= w and cy + 15 <= h and not any(
                        cx < x_ + 9 * len(t_) + 3 and x_ < cx + 21 and cy < y_ + 15 and y_ < cy + 15
                        for x_, y_, _, t_ in dots.labels)
                if any(all(clear(ox + dc, oy + dr) for dc in (-1, 0, 1) for dr in (-1, 0, 1))
                       for ox in (col + 5, col - 23) for oy in (row - 16, row + 3)):
                    fail("point %s has no label, and a free corner, view %r, %d,%d, %r" % (name, dots.view, col, row, sorted((x_, y_, t_) for x_, y_, _, t_ in dots.labels)))
                stat_add("points: names left out, with nowhere to go")
            elif labels[name][2] != colour:
                fail("label %s is the wrong colour" % name)
            stat_add("points: on the plot, checked")
        else:
            if name in labels:
                fail("off-plot point %s has a label, view %r" % (name, dots.view))
            for row_ in range(h):
                for col_ in range(w):
                    if dots.px[row_ * w + col_] == PALETTE[i]:
                        fail("off-plot point %s has a dot, view %r" % (name, dots.view))
                        return
            stat_add("points: off the plot, checked")
    # Lines from 0: within a pixel of the segment, and no gap along it.
    only = [(i, it) for i, it in enumerate(job.items) if it.kind == POINT]
    for i, it in only:
        colour = PALETTE[i]
        seg = set()
        pos = 0
        for r in range(h):
            for c in range(w):
                if lines.px[pos] == colour:
                    seg.add((c, r))
                pos += 1
        if not it.line or (it.z.re == 0 and it.z.im == 0):
            if seg and len(job.items) == 1:
                fail("point %d has a line it should not, %s" % (i, describe(job.items)))
            continue
        ox, oy = pix.to_px(Fraction(0), Fraction(0))
        zx, zy = pix.to_px(it.z.re, it.z.im)
        ox, oy, zx, zy = float(ox), float(oy), float(zx), float(zy)
        length = math.hypot(zx - ox, zy - oy)
        if length < 1.0:
            continue
        ux, uy = (zx - ox) / length, (zy - oy) / length
        worst = 0.0
        for c, r in seg:
            X, Y = pix.X(c), pix.Y(r)
            t = (X - ox) * ux + (Y - oy) * uy
            t = min(max(t, 0.0), length)
            worst = max(worst, math.hypot(X - ox - ux * t, Y - oy - uy * t))
        stat_max("line from 0: furthest pixel (px)", worst)
        if worst > TOL_DRAWN + 0.5:
            fail("line from 0 pixel %.2f px off, view %r, %s" % (worst, lines.view, describe(job.items)))
        if len(job.items) == 1:
            walk(line_samples(w, h, ox, oy, ux, uy, tmin=0.0, tmax=length), seg, w, h, True, "line from 0, view %r" % (lines.view,))


def point_jobs(rng, n):
    jobs = []
    for _ in range(n):
        items = [Item(POINT, EQ, z=rand_num(rng, 8), line=rng.randint(0, 1)) for _ in range(rng.randint(1, 8))]
        upp = rng.choice([0.02, 0.05, 0.1, 0.5])
        v = (rng.uniform(-5, 5), rng.uniform(-5, 5), upp)
        w, h = 200, 120
        jobs.append(Job(items, [(w, h, L_POINTS | L_LABELS, v), (w, h, L_LINES, v)], check_points))
    for _ in range(n // 2):
        item = Item(POINT, EQ, z=rand_num(rng, 8), line=1)
        upp = rng.choice([0.02, 0.05, 0.1])
        v = (rng.uniform(-5, 5), rng.uniform(-5, 5), upp)
        jobs.append(Job([item], [(200, 120, L_POINTS | L_LABELS, v), (200, 120, L_LINES, v), (200, 120, L_POINTS, v)], check_points))
    # A point near the middle of the plot, to measure its dot.
    for _ in range(max(20, n // 2)):
        item = Item(POINT, EQ, z=rand_num(rng, 8), line=0)
        upp = rng.choice([0.02, 0.05, 0.1])
        v = (float(item.z.re) + rng.uniform(-40, 40) * upp, float(item.z.im) + rng.uniform(-30, 30) * upp, upp)
        jobs.append(Job([item], [(200, 120, L_POINTS | L_LABELS, v), (200, 120, L_LINES, v), (200, 120, L_POINTS, v)], check_points))
    # A point in each corner: its label stays on the plot.
    for corner in ((-9.9, 9.9), (9.9, 9.9), (-9.9, -9.9), (9.9, -9.9)):
        it = Item(POINT, EQ, z=Num(Fraction(corner[0]).limit_denominator(10), Fraction(corner[1]).limit_denominator(10)))
        jobs.append(Job([it], [(200, 200, L_POINTS | L_LABELS, (0.0, 0.0, 0.1)), (200, 200, L_LINES, (0.0, 0.0, 0.1))], check_points))
    return jobs


# ---------- main ----------


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cli", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--quick", action="store_true")
    args = ap.parse_args()
    rng = random.Random(args.seed)
    scale = 1 if args.quick else 4

    # The one spelled-out overlap.
    both = [Item(CIRCLE, LE, a=Num(-1), r=Fraction(2)), Item(CIRCLE, LE, a=Num(1), r=Fraction(2))]
    run_jobs(args.cli, args.work, [Job(both, [(100, 100, L_TINT, (0.0, 0.0, 0.05))], check_mix)], "mix")

    groups = [
        ("tint", tint_jobs(rng, 60 * scale)),
        ("bisect", bisect_jobs(rng, 10 * scale)),
        ("boundary", boundary_jobs(rng, 80 * scale)),
        ("panned", pan_stable_jobs(rng, 40 * scale)),
        ("fit", fit_jobs(rng, 100 * scale)),
        ("round", round_jobs(rng, 60 * scale)),
        ("units", unit_jobs(rng, 60 * scale)),
        ("grid", grid_jobs(rng, 30 * scale)),
        ("points", point_jobs(rng, 40 * scale)),
    ]
    for name, jobs in groups:
        before = len(failures)
        run_jobs(args.cli, args.work, jobs, name)
        print("%-9s %5d jobs, %d failures" % (name, len(jobs), len(failures) - before))
    for key in sorted(stats):
        v = stats[key]
        print("  %s: %s" % (key, ("%.4f" % v) if isinstance(v, float) else v))
    print("geometry oracle: seed=%d failures=%d" % (args.seed, len(failures)))
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
