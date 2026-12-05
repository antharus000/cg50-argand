/*
 * The method. All geometry is relative to the plot centre and in pixel units, with
 * X to the right and Y up, so a far-off centre or a huge radius loses nothing to
 * cancellation. Each shape is reduced once, in a few double operations, to one of:
 *
 *   a half-plane nx X + ny Y <= d, unit normal, whose crossing of each row is linear
 *     in the row: Q20 integers, no doubles per row. Rays and wedges are half-planes.
 *   a circle with a radius of at most 2^20 px, in Q8 integers. Rows and columns solve
 *     by an integer square root of an exact 64-bit value.
 *   a circle with a larger radius: across the plot it differs from its tangent by
 *     under 0.03 px, so it is the half-plane of that tangent.
 *
 * Anything further than the plot's diagonal from the centre cannot be seen, which is
 * also what keeps all those integers in range. Conversions from double clamp first.
 *
 * Curves step along the axis they change fastest in, one pixel at a time, so they
 * have no gaps at any scale. Dashes are measured along the curve, whatever its direction.
 *
 * Tints are drawn row by row: the row is cut where any region starts or ends, and
 * each run is filled with one colour, which depends only on which regions cover it.
 * So at most 2^8 mixes are ever computed, and a pixel is written once.
 */
#include "plot.h"

#include "glyph.h"
#include "mathx.h"

#define Q 20
#define Q_ONE ((int64_t)1 << Q)
#define HUGE_R 1048576.0 /* 2^20 px: above this a circle counts as straight */
#define PLOT_UPP_LIMIT 1e18 /* far beyond any number that can be typed; only for safety */

/* Dashes along the curve, in 1/256 px. */
#define DASH_ON (6 * 256)
#define DASH_PERIOD (10 * 256)

#define POINT_RADIUS2 10 /* a filled dot of radius 3 */
#define TINT_ALPHA 11    /* of 32: 34% */

#define RGB(r, g, b) \
    ((unsigned short)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((unsigned)(b) >> 3)))

#define COL_WHITE 0xFFFFu
#define COL_AXIS RGB(36, 40, 48)
#define COL_TICK RGB(64, 70, 80)

static const unsigned short g_palette[IT_MAX_ITEMS] = {
    RGB(24, 96, 200),  /* blue */
    RGB(208, 32, 32),  /* red */
    RGB(16, 148, 64),  /* green */
    RGB(232, 124, 0),  /* orange */
    RGB(136, 48, 200), /* purple */
    RGB(0, 144, 160),  /* teal */
    RGB(216, 28, 140), /* magenta */
    RGB(136, 92, 28),  /* brown */
};

#ifdef PLOT_STATS
long plot_stat_sqrt_steps, plot_stat_pixels;
#define STAT_SQRT() (plot_stat_sqrt_steps++)
#define STAT_PIXELS(n) (plot_stat_pixels += (n))
#else
#define STAT_SQRT() ((void)0)
#define STAT_PIXELS(n) ((void)0)
#endif

unsigned short plot_item_colour(int index)
{
    if (index < 0 || index >= IT_MAX_ITEMS)
        return COL_AXIS;
    return g_palette[index];
}

/* ---------- safe arithmetic ---------- */

/* Truncating conversions, in range for any double. NaN gives 0. */
static int64_t to_i64(double v)
{
    if (v >= 4e18)
        return (int64_t)4000000000000000000LL;
    if (v <= -4e18)
        return -(int64_t)4000000000000000000LL;
    if (v != v)
        return 0;
    return (int64_t)v;
}

static int64_t floor_i64(double v)
{
    int64_t t = to_i64(v);
    if ((double)t > v)
        t--;
    return t;
}

static int64_t round_i64(double v) { return floor_i64(v + 0.5); }

/* Nearest integer, kept within +-2^30 so that later int sums cannot overflow. */
static int round_int(double v)
{
    int64_t t;
    if (v >= 1073741824.0)
        return 1073741824;
    if (v <= -1073741824.0)
        return -1073741824;
    t = round_i64(v);
    return (int)t;
}

static int64_t shift_floor(int64_t v, int bits)
{
    if (v >= 0)
        return v >> bits;
    return -((-v + (((int64_t)1 << bits) - 1)) >> bits);
}

static int64_t shift_ceil(int64_t v, int bits) { return -shift_floor(-v, bits); }

static int clamp_i64(int64_t v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return (int)v;
}

/* sqrt(x^2 + y^2) that cannot overflow on the way, and its scale for the unit vector. */
static double hypot2(double x, double y)
{
    double ax = mx_fabs(x), ay = mx_fabs(y), big = ax > ay ? ax : ay;
    double t;
    if (!(big > 0.0))
        return 0.0;
    x = x / big;
    y = y / big;
    t = x * x + y * y;
    return big * mx_sqrt(t);
}

/* The floor of the square root; v >= 0. `top` is at least the root, to save steps. */
static int64_t isqrt64(uint64_t v, uint64_t top)
{
    uint64_t bit = 1, res = 0;

    while (bit <= top && bit < ((uint64_t)1 << 31))
        bit <<= 1;
    bit = bit * bit;
    while (bit > v)
        bit >>= 2;
    while (bit != 0) {
        uint64_t trial = res + bit;
        STAT_SQRT();
        res >>= 1;
        if (v >= trial) {
            v -= trial;
            res += bit;
        }
        bit >>= 2;
    }
    return (int64_t)res;
}

/* ---------- pixels ---------- */

static void put(const plot_target *t, int x, int y, unsigned short c)
{
    if (x >= 0 && x < t->w && y >= 0 && y < t->h) {
        t->buf[y * t->stride + x] = c;
        STAT_PIXELS(1);
    }
}

static unsigned int blend(unsigned int dst, unsigned int src)
{
    unsigned int r = ((dst >> 11) * (32 - TINT_ALPHA) + (src >> 11) * TINT_ALPHA + 16) >> 5;
    unsigned int g = (((dst >> 5) & 63) * (32 - TINT_ALPHA) + ((src >> 5) & 63) * TINT_ALPHA + 16) >> 5;
    unsigned int b = ((dst & 31) * (32 - TINT_ALPHA) + (src & 31) * TINT_ALPHA + 16) >> 5;
    return (r << 11) | (g << 5) | b;
}

/* A grid pixel: darker than what is under it, so a tint never hides it. 13/16 of white
 * is light grey. */
static unsigned short dim(unsigned int c)
{
    return (unsigned short)(c - ((c >> 3) & 0x18E3u) - ((c >> 4) & 0x0861u));
}

/* ---------- half-planes ---------- */

typedef enum { HP_NONE, HP_ALL, HP_COLS, HP_ROWS } hp_kind;

typedef struct {
    int kind;
    int left;      /* HP_COLS: the set is left of the crossing. HP_ROWS: above it. */
    int row;       /* HP_ROWS: the set is rows <= row (above), or >= row */
    int64_t t0, dt; /* HP_COLS: the crossing at row j is column t0 + j dt, Q20 */
} halfplane;

static void hp_make(halfplane *hp, double nx, double ny, double d, int w, int h)
{
    double half_h = (double)(h) * 0.5 - 0.5, half_w = (double)(w) * 0.5 - 0.5;

    hp->kind = HP_NONE;
    hp->left = 0;
    hp->row = 0;
    hp->t0 = hp->dt = 0;
    if (!(d == d))
        return;
    if (d >= (double)(w + h)) {
        hp->kind = HP_ALL;
        return;
    }
    if (d <= -(double)(w + h))
        return;
    if (mx_fabs(nx) < 1e-6) {
        /* Level to well under a pixel across the plot. Y <= d/ny, or >=. */
        double s = half_h - d / ny;
        hp->kind = HP_ROWS;
        if (ny > 0.0) {
            /* Y <= yc: row >= s. */
            hp->left = 0;
            hp->row = clamp_i64(-floor_i64(-s), -1, h + 1);
        } else {
            hp->left = 1;
            hp->row = clamp_i64(floor_i64(s), -1, h + 1);
        }
        return;
    }
    {
        double slope = ny / nx;
        double t0 = (d - ny * half_h) / nx + half_w;
        hp->kind = HP_COLS;
        hp->left = nx > 0.0;
        hp->t0 = to_i64(t0 * 1048576.0);
        hp->dt = to_i64(slope * 1048576.0);
    }
}

/* The columns [lo, hi) of row j in the half-plane. */
static void hp_row(const halfplane *hp, int j, int w, int *lo, int *hi)
{
    *lo = 0;
    *hi = 0;
    switch (hp->kind) {
    case HP_ALL:
        *hi = w;
        break;
    case HP_ROWS:
        if (hp->left ? j <= hp->row : j >= hp->row)
            *hi = w;
        break;
    case HP_COLS: {
        int64_t t = hp->t0 + (int64_t)j * hp->dt;
        if (hp->left) {
            *hi = clamp_i64(shift_floor(t, Q) + 1, 0, w);
        } else {
            *lo = clamp_i64(shift_ceil(t, Q), 0, w);
            *hi = w;
        }
        break;
    }
    default:
        break;
    }
}

/* ---------- shapes in pixel units ---------- */

typedef enum { RG_NONE, RG_ALL, RG_HP, RG_AND, RG_OR, RG_DISC, RG_EXT } rg_kind;

typedef struct {
    int kind;
    halfplane a, b;
    int64_t cx8, cy8, r8; /* RG_DISC, RG_EXT: the centre and radius, Q8 */
} region;

/* The reduced form of a circle: seen as circle, as straight line, or not at all. */
typedef enum { CIRC_HIDDEN, CIRC_ROUND, CIRC_LINE } circ_kind;

typedef struct {
    int kind;
    int64_t cx8, cy8, r8;
    double nx, ny, d; /* CIRC_LINE: inside is nx X + ny Y <= d */
    int inside;       /* CIRC_HIDDEN: the whole plot is inside it */
} circ;

static void circ_make(circ *c, const it_geom *g, const plot_view *v, double ipp, int w, int h)
{
    double ax = g->x - v->cx, ay = g->y - v->cy, r = g->r;
    double rp = r * ipp, diag = (double)(w + h);

    c->cx8 = c->cy8 = c->r8 = 0;
    c->nx = c->ny = c->d = 0.0;
    c->inside = 0;
    if (rp > HUGE_R) {
        /* e: how far the plot centre is outside the circle, from a difference of squares
         * so that a tangent stays exact. */
        double dist = hypot2(ax, ay);
        double ex = (ax - r) * (ax + r);
        double e = (ex + ay * ay) / (dist + r) * ipp;
        if (e != e || mx_fabs(e) >= diag) {
            c->kind = CIRC_HIDDEN;
            c->inside = e < 0.0;
            return;
        }
        c->kind = CIRC_LINE;
        c->nx = -ax / dist;
        c->ny = -ay / dist;
        c->d = -e;
        return;
    }
    {
        double px = ax * ipp, py = ay * ipp, reach = rp + diag;
        if (mx_fabs(px) >= reach || mx_fabs(py) >= reach || !(rp == rp)) {
            c->kind = CIRC_HIDDEN;
            return;
        }
        c->kind = CIRC_ROUND;
        c->cx8 = round_i64(px * 256.0);
        c->cy8 = round_i64(py * 256.0);
        c->r8 = round_i64(rp * 256.0);
        if (c->r8 < 1)
            c->r8 = 1;
    }
}

/* Half-planes of a wedge's two edges. V is the vertex, world units from the plot centre. */
static void wedge_make(region *rg, const it_geom *g, double vx, double vy, double ipp, int w, int h)
{
    double width = g->angle2 - g->angle1;
    double p = -g->sin1 * vx + g->cos1 * vy;
    double q = -g->sin2 * vx + g->cos2 * vy;

    if (g->full) {
        rg->kind = RG_ALL;
        return;
    }
    /* Left of edge 1 and right of edge 2. */
    hp_make(&rg->a, g->sin1, -g->cos1, -p * ipp, w, h);
    hp_make(&rg->b, -g->sin2, g->cos2, q * ipp, w, h);
    if (mx_fabs(width - MX_PI) < 1e-12)
        rg->kind = RG_HP; /* the edges are one line */
    else
        rg->kind = width < MX_PI ? RG_AND : RG_OR;
}

/* Returns 1 if the item shades anything, and fills in rg. */
static int region_make(region *rg, const it_item *item, const plot_view *v, double ipp, int w, int h)
{
    const it_geom *g = &item->geom;

    if (!g->region)
        return 0;
    switch (item->draft.type) {
    case IT_CIRCLE: {
        circ c;
        circ_make(&c, g, v, ipp, w, h);
        if (c.kind == CIRC_HIDDEN) {
            rg->kind = c.inside != g->outside ? RG_ALL : RG_NONE;
        } else if (c.kind == CIRC_LINE) {
            rg->kind = RG_HP;
            if (g->outside)
                hp_make(&rg->a, -c.nx, -c.ny, -c.d, w, h);
            else
                hp_make(&rg->a, c.nx, c.ny, c.d, w, h);
        } else {
            rg->kind = g->outside ? RG_EXT : RG_DISC;
            rg->cx8 = c.cx8;
            rg->cy8 = c.cy8;
            rg->r8 = c.r8;
        }
        return 1;
    }
    case IT_ARG:
        wedge_make(rg, g, g->x - v->cx, g->y - v->cy, ipp, w, h);
        return 1;
    case IT_BISECT: {
        /* The side of a: n.(P - m) <= 0, with n towards b. */
        double nx = g->x2 - g->x, ny = g->y2 - g->y, len = hypot2(nx, ny);
        double d;
        nx = nx / len;
        ny = ny / len;
        d = (nx * (g->mx - v->cx) + ny * (g->my - v->cy)) * ipp;
        rg->kind = RG_HP;
        if (g->side_b)
            hp_make(&rg->a, -nx, -ny, -d, w, h);
        else
            hp_make(&rg->a, nx, ny, d, w, h);
        return 1;
    }
    default:
        return 0;
    }
}

/* The columns of row j as up to two intervals; returns how many. */
static int region_row(const region *rg, int j, int w, int h, int lo[2], int hi[2])
{
    switch (rg->kind) {
    case RG_ALL:
        lo[0] = 0;
        hi[0] = w;
        return 1;
    case RG_HP:
        hp_row(&rg->a, j, w, &lo[0], &hi[0]);
        return lo[0] < hi[0];
    case RG_AND: {
        int l2, h2;
        hp_row(&rg->a, j, w, &lo[0], &hi[0]);
        hp_row(&rg->b, j, w, &l2, &h2);
        if (l2 > lo[0])
            lo[0] = l2;
        if (h2 < hi[0])
            hi[0] = h2;
        return lo[0] < hi[0];
    }
    case RG_OR: {
        int l2, h2;
        hp_row(&rg->a, j, w, &lo[0], &hi[0]);
        hp_row(&rg->b, j, w, &l2, &h2);
        if (lo[0] >= hi[0]) {
            lo[0] = l2;
            hi[0] = h2;
            return l2 < h2;
        }
        if (l2 >= h2)
            return 1;
        if (l2 <= hi[0] && lo[0] <= h2) {
            if (l2 < lo[0])
                lo[0] = l2;
            if (h2 > hi[0])
                hi[0] = h2;
            return 1;
        }
        if (l2 < lo[0]) {
            lo[1] = lo[0];
            hi[1] = hi[0];
            lo[0] = l2;
            hi[0] = h2;
        } else {
            lo[1] = l2;
            hi[1] = h2;
        }
        return 2;
    }
    case RG_DISC:
    case RG_EXT: {
        /* Row centre Y in Q8; columns have centres X8(i) = 256 i + 128 - 128 w. */
        int64_t dy = (int64_t)(h - 2 * j - 1) * 128 - rg->cy8;
        int a = 0, b = 0, inside = 0;
        if (dy <= rg->r8 && dy >= -rg->r8) {
            int64_t s = isqrt64((uint64_t)((rg->r8 - dy) * (rg->r8 + dy)), (uint64_t)rg->r8);
            int64_t off = (int64_t)w * 128 - 128 + rg->cx8;
            a = clamp_i64(shift_ceil(off - s, 8), 0, w);
            b = clamp_i64(shift_floor(off + s, 8) + 1, 0, w);
            inside = a < b;
        }
        if (rg->kind == RG_DISC) {
            lo[0] = a;
            hi[0] = b;
            return inside;
        }
        if (!inside) {
            lo[0] = 0;
            hi[0] = w;
            return 1;
        }
        {
            int n = 0;
            if (a > 0) {
                lo[n] = 0;
                hi[n] = a;
                n++;
            }
            if (b < w) {
                lo[n] = b;
                hi[n] = w;
                n++;
            }
            return n;
        }
    }
    default:
        return 0;
    }
}

/* ---------- tints ---------- */

typedef struct {
    short x;
    short bit;
} cut;

static void draw_tints(const plot_target *t, const plot_view *v, const it_list *list, double ipp)
{
    region rg[IT_MAX_ITEMS];
    unsigned char bit_of[IT_MAX_ITEMS];
    unsigned short mix[1 << IT_MAX_ITEMS];
    unsigned char known[(1 << IT_MAX_ITEMS) / 8];
    cut cuts[IT_MAX_ITEMS * 4];
    int n = 0, i, row;

    for (i = 0; i < (int)sizeof known; i++)
        known[i] = 0;
    for (i = 0; i < list->count && i < IT_MAX_ITEMS; i++) {
        if (region_make(&rg[n], &list->items[i], v, ipp, t->w, t->h)) {
            bit_of[n] = (unsigned char)i;
            n++;
        }
    }

    for (row = 0; row < t->h; row++) {
        unsigned short *line = t->buf + row * t->stride;
        int ncut = 0, r, x = 0, c = 0;
        unsigned int mask = 0;

        for (r = 0; r < n; r++) {
            int lo[2], hi[2];
            int k, count = region_row(&rg[r], row, t->w, t->h, lo, hi);
            for (k = 0; k < count; k++) {
                int a, m;
                /* Insertion sort: there are few cuts, and they are mostly in order. */
                for (a = 0; a < 2; a++) {
                    int pos = a == 0 ? lo[k] : hi[k];
                    m = ncut++;
                    while (m > 0 && cuts[m - 1].x > pos) {
                        cuts[m] = cuts[m - 1];
                        m--;
                    }
                    cuts[m].x = (short)pos;
                    cuts[m].bit = (short)bit_of[r];
                }
            }
        }
        for (;;) {
            int end = c < ncut ? cuts[c].x : t->w;
            if (end > x) {
                unsigned int colour;
                if (known[mask >> 3] & (1u << (mask & 7))) {
                    colour = mix[mask];
                } else {
                    int b;
                    colour = COL_WHITE;
                    for (b = 0; b < IT_MAX_ITEMS; b++)
                        if (mask & (1u << b))
                            colour = blend(colour, g_palette[b]);
                    mix[mask] = (unsigned short)colour;
                    known[mask >> 3] = (unsigned char)(known[mask >> 3] | (1u << (mask & 7)));
                }
                STAT_PIXELS(end - x);
                while (x < end)
                    line[x++] = (unsigned short)colour;
            }
            if (c >= ncut)
                break;
            mask ^= 1u << cuts[c].bit;
            c++;
        }
    }
}

/* ---------- straight edges ---------- */

/*
 * Draw the line nx X + ny Y = d, for major-axis indices lo to hi: columns when it is
 * nearer level, rows when it is nearer upright. A dash pattern starts at anchor.
 */
static void draw_edge(const plot_target *t, double nx, double ny, double d, int lo, int hi,
                      int anchor, int dashed, unsigned short colour)
{
    double half_w = (double)(t->w) * 0.5 - 0.5, half_h = (double)(t->h) * 0.5 - 0.5;
    int x_major = mx_fabs(ny) >= mx_fabs(nx);
    int count = x_major ? t->w : t->h;
    int64_t pos0, dpos;
    long step;
    int i;

    if (!(mx_fabs(d) < (double)(t->w + t->h)))
        return;
    if (x_major) {
        /* Row at column i: half_h - Y, with Y = (d - nx X) / ny and X = i - half_w. */
        double sl = nx / ny;
        pos0 = to_i64((half_h - d / ny - sl * half_w) * 1048576.0);
        dpos = to_i64(sl * 1048576.0);
        step = (long)to_i64(256.0 / mx_fabs(ny));
    } else {
        /* Column at row j: X + half_w, with X = (d - ny Y) / nx and Y = half_h - j. */
        double sl = ny / nx;
        pos0 = to_i64((d / nx - sl * half_h + half_w) * 1048576.0);
        dpos = to_i64(sl * 1048576.0);
        step = (long)to_i64(256.0 / mx_fabs(nx));
    }
    if (lo < 0)
        lo = 0;
    if (hi > count - 1)
        hi = count - 1;
    if (anchor > 1048576)
        anchor = 1048576;
    if (anchor < -1048576)
        anchor = -1048576;
    for (i = lo; i <= hi; i++) {
        int m;
        if (dashed) {
            long off = (long)(i >= anchor ? i - anchor : anchor - i);
            if ((off * step) % DASH_PERIOD >= DASH_ON)
                continue;
        }
        /* The nearest pixel: floor(pos + 0.5). */
        m = clamp_i64(shift_floor(pos0 + (int64_t)i * dpos + (Q_ONE >> 1), Q), -1, 40000);
        if (x_major)
            put(t, i, m, colour);
        else
            put(t, m, i, colour);
    }
}

/* ---------- circles ---------- */

/*
 * A circle's dashes. The length of curve from where a quarter crosses its axis, moved M
 * along the quarter's major axis and m along the other, is near M + 0.2656 m: exact at
 * both ends of the octant, and under 3% out between them. So the phase of a pixel comes
 * from where it is, with nothing to walk: dashes do not move as the plot pans or depend
 * on what is clipped.
 *
 * A dash is centred on each axis crossing, and the period is cut to fit a whole number of
 * half periods into the octant, which makes each diagonal a mirror of the pattern too.
 * Then the circle has no seam, and where two quarters overlap they agree on every pixel.
 */
#define OCTANT_M_WEIGHT 68  /* of 256: 0.2656, which is (pi/4 - 1/sqrt 2) / (1 - 1/sqrt 2) */
#define OCTANT_LENGTH 51438 /* of 65536: the octant's length per unit radius, by that weight */

typedef struct {
    int dashed;
    long period, on; /* in 1/256 px */
    unsigned short colour;
} dash;

static void dash_make(dash *ds, int64_t r8, int dashed, unsigned short colour)
{
    /* Each half period needs the octant's length: r8 is at most 2^28, so all this fits. */
    long octant = (long)((r8 * OCTANT_LENGTH) >> 16);
    long k = (2 * octant + DASH_PERIOD - 1) / DASH_PERIOD;

    if (k < 1)
        k = 1;
    ds->dashed = dashed;
    ds->colour = colour;
    ds->period = 2 * octant / k;
    if (ds->period < 1)
        ds->period = 1;
    ds->on = ds->period * DASH_ON / DASH_PERIOD;
}

/* d and r8 - s are the moves from the axis crossing, in Q8. */
static int dash_at(const dash *ds, int64_t d, int64_t minor_move)
{
    long phase;

    if (!ds->dashed)
        return 1;
    phase = (long)((d < 0 ? -d : d) + ((minor_move * OCTANT_M_WEIGHT) >> 8));
    return (phase + ds->on / 2) % ds->period < ds->on;
}

/*
 * One of the four quarters of a circle. The major axis runs over [cen - lim, cen + lim],
 * and the curve is at other + sign * s. Rows and columns have the same form, in Q8; for
 * columns the minor index counts down as Y counts up.
 */
static void draw_arc(const plot_target *t, int x_major, int sign, int64_t cen, int64_t other, int64_t r8,
                     int64_t lim, const dash *ds)
{
    int major_n = x_major ? t->w : t->h, minor_n = x_major ? t->h : t->w;
    int64_t r2 = r8 * r8;
    int64_t base_major = (int64_t)major_n * 128 - 128; /* X8(i) = 256 i - base */
    int first, last, i;
    int64_t a, b;

    /* The indices with |major - cen| <= lim: for rows, Y8 = base - 256 j, so reversed. */
    if (x_major) {
        a = shift_ceil(cen - lim + base_major, 8);
        b = shift_floor(cen + lim + base_major, 8);
    } else {
        a = shift_ceil(base_major - cen - lim, 8);
        b = shift_floor(base_major - cen + lim, 8);
    }
    first = clamp_i64(a, 0, major_n);
    last = clamp_i64(b, -1, major_n - 1);
    if (first > last)
        return;
    for (i = first; i <= last; i++) {
        int64_t major8 = x_major ? (int64_t)256 * i - base_major : base_major - (int64_t)256 * i;
        int64_t d = major8 - cen;
        int64_t pos8, m;
        int minor;

        if (d * d <= r2) {
            int64_t s = isqrt64((uint64_t)(r2 - d * d), (uint64_t)r8);
            pos8 = other + (sign > 0 ? s : -s);
            if (x_major)
                m = shift_floor((int64_t)t->h * 128 - pos8, 8); /* the row of Y */
            else
                m = shift_floor((int64_t)t->w * 128 + pos8, 8); /* the column of X */
            minor = clamp_i64(m, -2, minor_n + 1);
            if (dash_at(ds, d, r8 - s)) {
                if (x_major)
                    put(t, i, minor, ds->colour);
                else
                    put(t, minor, i, ds->colour);
            }
        }
    }
}

static void draw_round(const plot_target *t, int64_t cx8, int64_t cy8, int64_t r8, int dashed,
                       unsigned short colour)
{
    /* Each quarter reaches one pixel past 45 degrees, so that the quarters join. */
    int64_t lim = ((r8 * 46341) >> 16) + 256;
    /* Where each quarter's curve starts: nearer the centre than this, it is not there. */
    int64_t inner = ((r8 * 46340) >> 16) - 512;
    int64_t x_lo = -(int64_t)t->w * 128 - 256, x_hi = (int64_t)t->w * 128 + 256;
    int64_t y_lo = -(int64_t)t->h * 128 - 256, y_hi = (int64_t)t->h * 128 + 256;
    dash ds;

    if (r8 < 128) {
        /* Under half a pixel: a 3 x 3 mark, as one pixel is lost on an axis or among grid
         * lines. Any larger and the curve can be too far from its centre pixel, and rows
         * and columns of the arcs below do cross it. */
        int col = clamp_i64(shift_floor(cx8 + (int64_t)t->w * 128, 8), -2, t->w + 1);
        int row = clamp_i64(shift_floor((int64_t)t->h * 128 - cy8, 8), -2, t->h + 1);
        int dx, dy;
        for (dy = -1; dy <= 1; dy++)
            for (dx = -1; dx <= 1; dx++)
                put(t, col + dx, row + dy, colour);
        return;
    }
    if (inner < 0)
        inner = 0;
    if (lim > r8)
        lim = r8;
    dash_make(&ds, r8, dashed, colour);
    if (cx8 + inner <= x_hi && cx8 + r8 >= x_lo)
        draw_arc(t, 0, 1, cy8, cx8, r8, lim, &ds); /* right */
    if (cy8 + inner <= y_hi && cy8 + r8 >= y_lo)
        draw_arc(t, 1, 1, cx8, cy8, r8, lim, &ds); /* top */
    if (cx8 - inner >= x_lo && cx8 - r8 <= x_hi)
        draw_arc(t, 0, -1, cy8, cx8, r8, lim, &ds); /* left */
    if (cy8 - inner >= y_lo && cy8 - r8 <= y_hi)
        draw_arc(t, 1, -1, cx8, cy8, r8, lim, &ds); /* bottom */
}

/* ---------- boundaries ---------- */

/* The ray from V (world units from the plot centre) along (c, s). */
static void draw_ray(const plot_target *t, double vx, double vy, double c, double s, double ipp,
                     int dashed, unsigned short colour)
{
    double d = (-s * vx + c * vy) * ipp;
    int start, lo, hi;

    if (mx_fabs(c) >= mx_fabs(s)) {
        start = round_int(vx * ipp + (double)(t->w) * 0.5 - 0.5);
        lo = c > 0.0 ? start : 0;
        hi = c > 0.0 ? t->w - 1 : start;
    } else {
        start = round_int((double)(t->h) * 0.5 - 0.5 - vy * ipp);
        lo = s > 0.0 ? 0 : start;
        hi = s > 0.0 ? start : t->h - 1;
    }
    draw_edge(t, -s, c, d, lo, hi, start, dashed, colour);
}

static void draw_hollow(const plot_target *t, int px, int py, unsigned short colour)
{
    int dx, dy;
    for (dy = -3; dy <= 3; dy++) {
        for (dx = -3; dx <= 3; dx++) {
            int r2 = dx * dx + dy * dy;
            if (r2 <= 3)
                put(t, px + dx, py + dy, COL_WHITE);
            else if (r2 <= 10)
                put(t, px + dx, py + dy, colour);
        }
    }
}

static void draw_boundary(const plot_target *t, const plot_view *v, const it_item *item, int index,
                          double ipp)
{
    const it_geom *g = &item->geom;
    unsigned short colour = g_palette[index];
    double vx = g->x - v->cx, vy = g->y - v->cy;

    switch (item->draft.type) {
    case IT_CIRCLE: {
        circ c;
        circ_make(&c, g, v, ipp, t->w, t->h);
        if (c.kind == CIRC_ROUND)
            draw_round(t, c.cx8, c.cy8, c.r8, !g->solid, colour);
        else if (c.kind == CIRC_LINE)
            draw_edge(t, c.nx, c.ny, c.d, 0, t->w + t->h, 0, !g->solid, colour);
        break;
    }
    case IT_ARG:
        if (!g->region) {
            draw_ray(t, vx, vy, g->cos1, g->sin1, ipp, 0, colour);
        } else {
            if (!g->full)
                draw_ray(t, vx, vy, g->cos1, g->sin1, ipp, !g->solid1, colour);
            draw_ray(t, vx, vy, g->cos2, g->sin2, ipp, !g->solid2, colour);
        }
        draw_hollow(t, round_int(vx * ipp + (double)(t->w) * 0.5 - 0.5),
                    round_int((double)(t->h) * 0.5 - 0.5 - vy * ipp), colour);
        break;
    case IT_BISECT: {
        double nx = g->x2 - g->x, ny = g->y2 - g->y, len = hypot2(nx, ny);
        double d;
        nx = nx / len;
        ny = ny / len;
        d = (nx * (g->mx - v->cx) + ny * (g->my - v->cy)) * ipp;
        draw_edge(t, nx, ny, d, 0, t->w + t->h, 0, !g->solid, colour);
        break;
    }
    default:
        break;
    }
}

static void draw_line_from_0(const plot_target *t, const plot_view *v, const it_geom *g, double ipp,
                             unsigned short colour)
{
    double len = hypot2(g->x, g->y), ox = -v->cx, oy = -v->cy;
    double ux, uy, d;
    int a, b;

    if (!(len > 0.0))
        return;
    ux = g->x / len;
    uy = g->y / len;
    d = (-uy * ox + ux * oy) * ipp;
    if (mx_fabs(ux) >= mx_fabs(uy)) {
        a = round_int(ox * ipp + (double)(t->w) * 0.5 - 0.5);
        b = round_int((g->x - v->cx) * ipp + (double)(t->w) * 0.5 - 0.5);
    } else {
        a = round_int((double)(t->h) * 0.5 - 0.5 - oy * ipp);
        b = round_int((double)(t->h) * 0.5 - 0.5 - (g->y - v->cy) * ipp);
    }
    draw_edge(t, -uy, ux, d, a < b ? a : b, a < b ? b : a, 0, 0, colour);
}

/* Where a point's dot goes; 0 if its centre is off the plot. */
static int point_pixel(const it_geom *g, const plot_view *v, double ipp, int w, int h, int *px, int *py)
{
    *px = round_int((g->x - v->cx) * ipp + (double)(w) * 0.5 - 0.5);
    *py = round_int((double)(h) * 0.5 - 0.5 - (g->y - v->cy) * ipp);
    return *px >= 0 && *px < w && *py >= 0 && *py < h;
}

/* ---------- grid ---------- */

static double ten_power(int e)
{
    double p = 1.0;
    int i, n = e < 0 ? -e : e;
    for (i = 0; i < n; i++)
        p = p * 10.0;
    return e < 0 ? 1.0 / p : p;
}

static double scaled(int mant, int e)
{
    /* mant / 10^n, not mant * 10^-n: a single rounding. */
    if (e < 0) {
        double p = ten_power(-e);
        return (double)(mant) / p;
    }
    return (double)(mant) * ten_power(e);
}

void plot_grid_step(double upp, int *mant, int *exp, double *step)
{
    static const signed char mants[3] = { 1, 2, 5 };
    double target = upp * (double)PLOT_GRID_MIN_PX;
    int e = 0, i;

    /* Below the answer first; then the first of 1, 2, 5 x 10^e that is big enough. */
    while (e > -40 && scaled(1, e) >= target)
        e--;
    while (e < 40 && scaled(1, e + 1) < target)
        e++;
    for (;;) {
        for (i = 0; i < 3; i++) {
            double s = scaled(mants[i], e);
            if (s >= target || e >= 40) {
                *mant = mants[i];
                *exp = e;
                *step = s;
                return;
            }
        }
        e++;
    }
}

#define MAX_TICKS 40

typedef struct {
    int64_t k;
    int pos;
} tick;

/*
 * The ticks k * step on an axis of n pixels. dir is 1 if the pixel index grows with the
 * value, -1 if not. With a step too fine for the centre's own rounding there are no
 * ticks, as they could not be placed or told apart.
 */
static int make_ticks(double c, double upp, double ipp, double step, int n, int dir, tick *out)
{
    double half = (double)(n) * 0.5;
    double lo = c - half * upp, hi = c + half * upp;
    double reach = mx_fabs(c) + half * upp;
    double mid = half - 0.5;
    int64_t k;
    int count = 0, i;

    if (reach >= step * 1125899906842624.0) /* 2^50 */
        return 0;
    k = floor_i64(lo / step);
    if ((double)k * step < lo)
        k++;
    for (i = 0; i < MAX_TICKS; i++, k++) {
        double val = (double)k * step;
        double off;
        int pos;
        if (val > hi)
            break;
        off = (val - c) * ipp;
        pos = dir > 0 ? round_int(off + mid) : round_int(mid - off);
        if (pos >= 0 && pos < n) {
            out[count].k = k;
            out[count].pos = pos;
            count++;
        }
    }
    return count;
}

/* ---------- text ---------- */

static int text_len(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

#define VALUE_PLAIN_SIZE 72
#define VALUE_SCI_SIZE 48
#define VALUE_PLAIN_SHORT 6 /* plain digits this few are never replaced by E-notation */

/* K * 10^e in both forms. Their lengths, returned through the pointers, leave out any sign. */
static void value_forms(int64_t k, int e, char *plain, int *plain_len, char *sci, int *sci_len)
{
    char digits[24];
    int n = 0, neg = k < 0, pos = 0, spos = 0, i;
    uint64_t m = neg ? (uint64_t)0 - (uint64_t)k : (uint64_t)k;

    if (m == 0) {
        digits[n++] = '0';
        e = 0;
    } else {
        while (m % 10u == 0) {
            m /= 10u;
            e++;
        }
        while (m != 0 && n < (int)sizeof digits) {
            digits[n++] = (char)('0' + (int)(m % 10u));
            m /= 10u;
        }
    }
    /* digits[] is least significant first. The value is 0.d... form via e and n. */
    if (neg)
        plain[pos++] = '-';
    if (e >= 0) {
        for (i = n - 1; i >= 0; i--)
            plain[pos++] = digits[i];
        for (i = 0; i < e && pos < 40; i++)
            plain[pos++] = '0';
    } else if (n + e > 0) {
        for (i = n - 1; i >= 0; i--) {
            plain[pos++] = digits[i];
            if (i == -e && i != 0)
                plain[pos++] = '.';
        }
    } else {
        plain[pos++] = '0';
        plain[pos++] = '.';
        for (i = 0; i < -e - n && pos < 40; i++)
            plain[pos++] = '0';
        for (i = n - 1; i >= 0; i--)
            plain[pos++] = digits[i];
    }
    plain[pos] = '\0';
    *plain_len = pos - neg;

    if (digits[0] == '0') {
        /* Only zero ends in a 0 here, and it is 0 in either form. */
        sci[0] = '0';
        sci[1] = '\0';
        *sci_len = 1;
        return;
    }
    if (neg)
        sci[spos++] = '-';
    sci[spos++] = digits[n - 1];
    if (n > 1) {
        sci[spos++] = '.';
        for (i = n - 2; i >= 0; i--)
            sci[spos++] = digits[i];
    }
    {
        int x = e + n - 1, ax = x < 0 ? -x : x;
        sci[spos++] = 'E';
        if (x < 0)
            sci[spos++] = '-';
        if (ax >= 100)
            sci[spos++] = (char)('0' + ax / 100);
        if (ax >= 10)
            sci[spos++] = (char)('0' + (ax / 10) % 10);
        sci[spos++] = (char)('0' + ax % 10);
        sci[spos] = '\0';
    }
    *sci_len = spos - neg;
}

static void copy_text(char *out, int cap, const char *src)
{
    int i;

    for (i = 0; src[i] != '\0' && i < cap - 1; i++)
        out[i] = src[i];
    out[i] = '\0';
}

void plot_format_value(int64_t k, int e, char *out, int cap)
{
    char plain[VALUE_PLAIN_SIZE], sci[VALUE_SCI_SIZE];
    int plain_len, sci_len;

    if (cap < 1)
        return;
    value_forms(k, e, plain, &plain_len, sci, &sci_len);
    /* The sign does not count, so that a value and its negative take the same form. */
    copy_text(out, cap, plain_len <= VALUE_PLAIN_SHORT || plain_len <= sci_len ? plain : sci);
}

void plot_grid_text(const plot_view *v, char *out, int cap)
{
    static const char head[] = "grid = ";
    int mant, e, i;
    double step;
    char value[PLOT_LABEL_SIZE];
    const char *p;

    if (cap < 1)
        return;
    plot_grid_step(v->upp, &mant, &e, &step);
    plot_format_value(mant, e, value, (int)sizeof value);
    i = 0;
    for (p = head; *p != '\0' && i < cap - 1; p++)
        out[i++] = *p;
    for (p = value; *p != '\0' && i < cap - 1; p++)
        out[i++] = *p;
    out[i] = '\0';
}

/* ---------- labels ---------- */

typedef struct {
    plot_label *out;
    int count, w, h;
} label_set;

static int label_fits(const label_set *ls, int x, int y, int tw)
{
    int i;
    if (x < 0 || y < 0 || x + tw > ls->w || y + GLYPH_H > ls->h)
        return 0;
    for (i = 0; i < ls->count; i++) {
        const plot_label *o = &ls->out[i];
        int ow = text_len(o->text) * GLYPH_W;
        if (x < o->x + ow + 3 && o->x < x + tw + 3 && y < o->y + GLYPH_H && o->y < y + GLYPH_H)
            return 0;
    }
    return 1;
}

static void label_add(label_set *ls, int x, int y, const char *text, unsigned short colour)
{
    int i;
    plot_label *l;
    if (ls->count >= PLOT_MAX_LABELS)
        return;
    l = &ls->out[ls->count++];
    l->x = (short)x;
    l->y = (short)y;
    l->colour = colour;
    for (i = 0; text[i] != '\0' && i < PLOT_LABEL_SIZE - 1; i++)
        l->text[i] = text[i];
    l->text[i] = '\0';
}

static int clamp_int(int v, int lo, int hi)
{
    if (v > hi)
        v = hi;
    if (v < lo)
        v = lo;
    return v;
}

static void view_safe(plot_view *out, const plot_view *v)
{
    *out = *v;
    if (!(out->upp >= PLOT_UPP_MIN))
        out->upp = PLOT_UPP_MIN;
    if (out->upp > PLOT_UPP_LIMIT)
        out->upp = PLOT_UPP_LIMIT;
    if (!(out->cx >= -PLOT_CENTRE_MAX))
        out->cx = -PLOT_CENTRE_MAX;
    if (out->cx > PLOT_CENTRE_MAX)
        out->cx = PLOT_CENTRE_MAX;
    if (!(out->cy >= -PLOT_CENTRE_MAX))
        out->cy = -PLOT_CENTRE_MAX;
    if (out->cy > PLOT_CENTRE_MAX)
        out->cy = PLOT_CENTRE_MAX;
}

/* The ticks of both axes and where the axes are; shared by grid, axes and labels. */
typedef struct {
    int mant, exp;
    double step;
    int nx, ny;
    tick xt[MAX_TICKS], yt[MAX_TICKS];
    int axis_col, axis_row; /* the pixel of the axis, which may be off the plot */
} grid_info;

static void grid_make(grid_info *gi, const plot_view *v, double ipp, int w, int h)
{
    plot_grid_step(v->upp, &gi->mant, &gi->exp, &gi->step);
    gi->nx = make_ticks(v->cx, v->upp, ipp, gi->step, w, 1, gi->xt);
    gi->ny = make_ticks(v->cy, v->upp, ipp, gi->step, h, -1, gi->yt);
    gi->axis_col = round_int(-v->cx * ipp + (double)(w) * 0.5 - 0.5);
    gi->axis_row = round_int((double)(h) * 0.5 - 0.5 + v->cy * ipp);
}

/*
 * The smallest stride of at least `need` ticks that keeps labels at round values. With
 * a grid of 1 or 2 x 10^e that is 1, 2, 5 or 10 times a power of 10; with 5 x 10^e, a
 * stride of 4 stands in for 5, as 20 is rounder than 25. A stride of 3 is never round.
 */
static int label_stride(int need, int mant)
{
    int scale = 1;

    for (;;) {
        int fours = mant == 5 ? 4 : 5;
        if (need <= scale)
            return scale;
        if (need <= 2 * scale)
            return 2 * scale;
        if (need <= fours * scale)
            return fours * scale;
        scale *= 10;
    }
}

/*
 * One form for all the labels of an axis, so that 499999998 never sits next to 5E8: E-notation
 * if the longest plain label is long and the longest in E-notation is shorter.
 */
static int axis_uses_sci(const tick *ticks, int count, int mant, int e)
{
    char plain[VALUE_PLAIN_SIZE], sci[VALUE_SCI_SIZE];
    int i, max_plain = 0, max_sci = 0;

    for (i = 0; i < count; i++) {
        int plain_len, sci_len;
        value_forms(ticks[i].k * mant, e, plain, &plain_len, sci, &sci_len);
        if (plain_len > max_plain)
            max_plain = plain_len;
        if (sci_len > max_sci)
            max_sci = sci_len;
    }
    return max_plain > VALUE_PLAIN_SHORT && max_plain > max_sci;
}

static void tick_text(int64_t value, int e, int use_sci, char *out, int cap)
{
    char plain[VALUE_PLAIN_SIZE], sci[VALUE_SCI_SIZE];
    int plain_len, sci_len;

    value_forms(value, e, plain, &plain_len, sci, &sci_len);
    copy_text(out, cap, use_sci ? sci : plain);
}

/* The top row of the real axis's labels. */
static int xlabel_row(const grid_info *gi, int h)
{
    if (gi->axis_row < 0)
        return 0;
    if (gi->axis_row + 2 + GLYPH_H > h)
        return h - GLYPH_H;
    return gi->axis_row + 2;
}

/* Where the label of y tick i goes, tw wide; 0 if that tick is not to have one. */
static int ytick_spot(const grid_info *gi, int i, int tw, int w, int h, int *out_x, int *out_y)
{
    int xlab_row = xlabel_row(gi, h);
    int x, y;

    if (gi->yt[i].k == 0 && gi->axis_row >= 0 && gi->axis_row < h)
        return 0;
    if (gi->axis_col < 0)
        x = 1;
    else if (gi->axis_col >= w)
        x = w - tw - 1;
    else if (gi->axis_col + 4 + tw <= w)
        x = gi->axis_col + 4;
    else
        x = gi->axis_col - 3 - tw;
    x = clamp_int(x, 0, w - tw);
    y = clamp_int(gi->yt[i].pos - GLYPH_H / 2, 0, h - GLYPH_H);
    /* On the row of the real axis's labels it would read as one of them. */
    if (y < xlab_row + GLYPH_H && xlab_row < y + GLYPH_H)
        return 0;
    *out_x = x;
    *out_y = y;
    return 1;
}

/* Would a two-letter name at (x, y) take the place of a y tick's label? */
static int name_hides_ytick(const grid_info *gi, int w, int h, int x, int y)
{
    char text[PLOT_LABEL_SIZE];
    int use_sci = axis_uses_sci(gi->yt, gi->ny, gi->mant, gi->exp);
    int i;

    for (i = 0; i < gi->ny; i++) {
        int tw, tx, ty;
        tick_text(gi->yt[i].k * (int64_t)gi->mant, gi->exp, use_sci, text, (int)sizeof text);
        tw = text_len(text) * GLYPH_W;
        if (ytick_spot(gi, i, tw, w, h, &tx, &ty) && x < tx + tw + 3 && tx < x + 2 * GLYPH_W + 3 &&
            y < ty + GLYPH_H && ty < y + GLYPH_H)
            return 1;
    }
    return 0;
}

/* Every stride-th tick is labelled, so that labels stay at round values. */
static void tick_labels(label_set *ls, const grid_info *gi)
{
    int w = ls->w, h = ls->h;
    char text[PLOT_LABEL_SIZE];
    int xlab_row = xlabel_row(gi, h);
    int i, maxw = 0, stride = 1;
    int64_t mant = gi->mant;
    int x_sci = axis_uses_sci(gi->xt, gi->nx, gi->mant, gi->exp);
    int y_sci = axis_uses_sci(gi->yt, gi->ny, gi->mant, gi->exp);

    /* Labels along the real axis. */
    for (i = 0; i < gi->nx; i++) {
        int n;
        tick_text(gi->xt[i].k * mant, gi->exp, x_sci, text, (int)sizeof text);
        n = text_len(text) * GLYPH_W;
        if (n > maxw)
            maxw = n;
    }
    if (gi->nx >= 2) {
        int spacing = gi->xt[1].pos - gi->xt[0].pos;
        if (spacing < 1)
            spacing = 1;
        stride = label_stride((maxw + GLYPH_W + spacing - 1) / spacing, gi->mant);
    }
    for (i = 0; i < gi->nx; i++) {
        int64_t k = gi->xt[i].k;
        int tw, x;
        if (k % stride != 0)
            continue;
        tick_text(k * mant, gi->exp, x_sci, text, (int)sizeof text);
        tw = text_len(text) * GLYPH_W;
        /*
         * Zero sits to the left of the imaginary axis, or to its right at the plot's left
         * edge; others are centred. One that does not fit there is dropped, not moved: a
         * label pushed along the axis is under no tick, and pushes out its neighbour.
         */
        x = k == 0 ? gi->xt[i].pos - tw - 2 : gi->xt[i].pos - tw / 2;
        if (k == 0 && x < 0)
            x = gi->xt[i].pos + 2;
        if (label_fits(ls, x, xlab_row, tw))
            label_add(ls, x, xlab_row, text, COL_TICK);
    }

    /* Labels along the imaginary axis. */
    for (i = 0; i < gi->ny; i++) {
        int tw, x, y;
        tick_text(gi->yt[i].k * mant, gi->exp, y_sci, text, (int)sizeof text);
        tw = text_len(text) * GLYPH_W;
        if (ytick_spot(gi, i, tw, w, h, &x, &y) && label_fits(ls, x, y, tw))
            label_add(ls, x, y, text, COL_TICK);
    }
}

/*
 * Where a point's name goes; returns 0 if there is nowhere it can be read. The candidates
 * are the four corners by the dot, then the same a row further up or down, then a name's
 * width further out. First one free of other names and of other dots; if there is none,
 * one free of other names alone, as a name stays readable over a dot and not over a name.
 * Then, on a plot too small for those, up and to the right nudged inside, if that is free.
 */
static int point_label_place(const label_set *ls, int index, int count, const int *shown,
                             const int *pxs, const int *pys, int *out_x, int *out_y)
{
    int w = ls->w, h = ls->h, px = pxs[index], py = pys[index];
    int tw = 2 * GLYPH_W, pass, tier, corner, i, x, y;

    for (pass = 0; pass < 2; pass++) {
        for (tier = 0; tier < 3; tier++) {
            for (corner = 0; corner < 4; corner++) {
                int free_spot;
                x = corner & 1 ? px - 5 - tw : px + 5;
                y = corner & 2 ? py + 3 : py - GLYPH_H - 1;
                if (tier == 1)
                    y += corner & 2 ? GLYPH_H + 1 : -GLYPH_H - 1;
                else if (tier == 2)
                    x += corner & 1 ? -tw - 5 : tw + 5;
                free_spot = label_fits(ls, x, y, tw);
                for (i = 0; pass == 0 && i < count && free_spot; i++)
                    if (i != index && shown[i] && x <= pxs[i] + 3 && pxs[i] - 3 < x + tw &&
                        y <= pys[i] + 3 && pys[i] - 3 < y + GLYPH_H)
                        free_spot = 0;
                if (free_spot) {
                    *out_x = x;
                    *out_y = y;
                    return 1;
                }
            }
        }
    }
    x = px + 5;
    y = py - GLYPH_H - 1;
    if (x + tw > w)
        x = px - 5 - tw;
    if (y < 0)
        y = py + 3;
    x = clamp_int(x, 0, w - tw);
    y = clamp_int(y, 0, h - GLYPH_H);
    *out_x = x;
    *out_y = y;
    return label_fits(ls, x, y, tw);
}

static void collect_labels(label_set *ls, const plot_view *v, const it_list *list, const grid_info *gi,
                           double ipp)
{
    int w = ls->w, h = ls->h, i;
    int shown[IT_MAX_ITEMS], pxs[IT_MAX_ITEMS], pys[IT_MAX_ITEMS];
    int count = list->count < IT_MAX_ITEMS ? list->count : IT_MAX_ITEMS;

    for (i = 0; i < count; i++) {
        const it_item *item = &list->items[i];
        shown[i] = item->draft.type == IT_POINT &&
                   point_pixel(&item->geom, v, ipp, w, h, &pxs[i], &pys[i]);
    }

    /* The points first: nothing may push out the name of a point. */
    for (i = 0; i < count; i++) {
        if (shown[i]) {
            char name[3];
            int x, y;
            name[0] = 'z';
            name[1] = (char)('1' + i);
            name[2] = '\0';
            if (point_label_place(ls, i, count, shown, pxs, pys, &x, &y) && 2 * GLYPH_W <= w &&
                GLYPH_H <= h)
                label_add(ls, x, y, name, g_palette[i]);
        }
    }
    {
        /* The axis names, at the far ends, on the plot even with the axis off it. */
        int x = w - 2 * GLYPH_W - 2;
        int y = clamp_int(gi->axis_row - GLYPH_H, 0, h - GLYPH_H);
        if (label_fits(ls, x, y, 2 * GLYPH_W))
            label_add(ls, x, y, "Re", COL_AXIS);
        x = clamp_int(gi->axis_col + 4, 0, w - 2 * GLYPH_W);
        y = 1;
        if (x > 0 && gi->axis_col + 4 + 2 * GLYPH_W > w)
            x = clamp_int(gi->axis_col - 3 - 2 * GLYPH_W, 0, w - 2 * GLYPH_W);
        /* Beside the axis it can take the place of the top tick's label: then the other side. */
        if (gi->axis_col >= 0 && gi->axis_col < w && name_hides_ytick(gi, w, h, x, y)) {
            int left = gi->axis_col - 3 - 2 * GLYPH_W;
            if (left >= 0 && xlabel_row(gi, h) >= y + GLYPH_H &&
                !name_hides_ytick(gi, w, h, left, y) && label_fits(ls, left, y, 2 * GLYPH_W))
                x = left;
        }
        if (!label_fits(ls, x, y, 2 * GLYPH_W))
            y = GLYPH_H + 2; /* "Re" is in that corner, when both axes are off the plot */
        if (!label_fits(ls, x, y, 2 * GLYPH_W)) {
            /* "Re" fills both spots when 0 is near the top right: go left of the axis and it. */
            x = gi->axis_col - 3 - 2 * GLYPH_W;
            if (x > w - 2 - 4 * GLYPH_W - 3)
                x = w - 2 - 4 * GLYPH_W - 3;
            x = clamp_int(x, 0, w - 2 * GLYPH_W);
            y = 1;
        }
        if (label_fits(ls, x, y, 2 * GLYPH_W))
            label_add(ls, x, y, "Im", COL_AXIS);
    }
    tick_labels(ls, gi);
}

int plot_labels(const plot_view *view, const it_list *list, int w, int h, plot_label *out)
{
    plot_view v;
    double ipp;
    grid_info gi;
    label_set ls;

    view_safe(&v, view);
    ipp = 1.0 / v.upp;
    grid_make(&gi, &v, ipp, w, h);
    ls.out = out;
    ls.count = 0;
    ls.w = w;
    ls.h = h;
    collect_labels(&ls, &v, list, &gi, ipp);
    return ls.count;
}

/* ---------- the whole picture ---------- */

void plot_draw(const plot_target *t, const plot_view *view, const it_list *list, unsigned layers)
{
    plot_view v;
    double ipp;
    grid_info gi;
    int i;

    if (t->w <= 0 || t->h <= 0)
        return;
    view_safe(&v, view);
    ipp = 1.0 / v.upp;
    grid_make(&gi, &v, ipp, t->w, t->h);

    if (layers & PLOT_L_TINT) {
        draw_tints(t, &v, list, ipp);
    }

    if (layers & PLOT_L_GRID) {
        int c, r;
        /* Rows first, then the columns, skipping their crossings, which are dimmed once. */
        for (i = 0; i < gi.ny; i++) {
            unsigned short *line = t->buf + gi.yt[i].pos * t->stride;
            for (c = 0; c < t->w; c++)
                line[c] = dim(line[c]);
            STAT_PIXELS(t->w);
        }
        for (i = 0; i < gi.nx; i++) {
            int col = gi.xt[i].pos, n = gi.ny - 1;
            for (r = 0; r < t->h; r++) {
                /* yt runs from the bottom row up, so walk it backwards. */
                while (n >= 0 && gi.yt[n].pos < r)
                    n--;
                if (n < 0 || gi.yt[n].pos != r)
                    t->buf[r * t->stride + col] = dim(t->buf[r * t->stride + col]);
            }
            STAT_PIXELS(t->h);
        }
    }

    if (layers & PLOT_L_AXES) {
        int ar = gi.axis_row, ac = gi.axis_col;
        if (ar >= 0 && ar < t->h) {
            for (i = 0; i < t->w; i++)
                put(t, i, ar, COL_AXIS);
            for (i = 0; i < gi.nx; i++) {
                put(t, gi.xt[i].pos, ar - 2, COL_AXIS);
                put(t, gi.xt[i].pos, ar - 1, COL_AXIS);
                put(t, gi.xt[i].pos, ar + 1, COL_AXIS);
                put(t, gi.xt[i].pos, ar + 2, COL_AXIS);
            }
        }
        if (ac >= 0 && ac < t->w) {
            for (i = 0; i < t->h; i++)
                put(t, ac, i, COL_AXIS);
            for (i = 0; i < gi.ny; i++) {
                put(t, ac - 2, gi.yt[i].pos, COL_AXIS);
                put(t, ac - 1, gi.yt[i].pos, COL_AXIS);
                put(t, ac + 1, gi.yt[i].pos, COL_AXIS);
                put(t, ac + 2, gi.yt[i].pos, COL_AXIS);
            }
        }
    }

    if (layers & PLOT_L_BOUNDARY)
        for (i = 0; i < list->count && i < IT_MAX_ITEMS; i++)
            draw_boundary(t, &v, &list->items[i], i, ipp);

    if (layers & PLOT_L_LINES)
        for (i = 0; i < list->count && i < IT_MAX_ITEMS; i++)
            if (list->items[i].draft.type == IT_POINT && list->items[i].geom.line_from_0)
                draw_line_from_0(t, &v, &list->items[i].geom, ipp, g_palette[i]);

    if (layers & PLOT_L_POINTS) {
        for (i = 0; i < list->count && i < IT_MAX_ITEMS; i++) {
            int px, py, dx, dy;
            if (list->items[i].draft.type != IT_POINT ||
                !point_pixel(&list->items[i].geom, &v, ipp, t->w, t->h, &px, &py))
                continue;
            for (dy = -3; dy <= 3; dy++)
                for (dx = -3; dx <= 3; dx++)
                    if (dx * dx + dy * dy <= POINT_RADIUS2)
                        put(t, px + dx, py + dy, g_palette[i]);
        }
    }

    if (layers & PLOT_L_LABELS) {
        plot_label labels[PLOT_MAX_LABELS];
        label_set ls;
        ls.out = labels;
        ls.count = 0;
        ls.w = t->w;
        ls.h = t->h;
        collect_labels(&ls, &v, list, &gi, ipp);
        for (i = 0; i < ls.count; i++) {
            const char *s = labels[i].text;
            int n = text_len(s), x = labels[i].x, y = labels[i].y;
            /* A one pixel white edge keeps the text readable where a line or tint meets it. */
            glyph_text(t->buf, t->stride, t->w, t->h, x - 1, y, s, n, COL_WHITE);
            glyph_text(t->buf, t->stride, t->w, t->h, x + 1, y, s, n, COL_WHITE);
            glyph_text(t->buf, t->stride, t->w, t->h, x, y - 1, s, n, COL_WHITE);
            glyph_text(t->buf, t->stride, t->w, t->h, x, y + 1, s, n, COL_WHITE);
            glyph_text(t->buf, t->stride, t->w, t->h, x, y, s, n, labels[i].colour);
        }
    }
}

/* ---------- views ---------- */

typedef struct {
    double x0, x1, y0, y1;
} extent;

static void extent_add(extent *e, double x, double y)
{
    if (x < e->x0)
        e->x0 = x;
    if (x > e->x1)
        e->x1 = x;
    if (y < e->y0)
        e->y0 = y;
    if (y > e->y1)
        e->y1 = y;
}

static double centre_limit(double c)
{
    if (!(c >= -PLOT_CENTRE_MAX))
        return -PLOT_CENTRE_MAX;
    return c > PLOT_CENTRE_MAX ? PLOT_CENTRE_MAX : c;
}

void plot_fit(plot_view *v, const it_list *list, int w, int h)
{
    extent e;
    double sx, sy, ux, uy;
    int i;

    e.x0 = e.x1 = e.y0 = e.y1 = 0.0;
    for (i = 0; i < list->count && i < IT_MAX_ITEMS; i++) {
        const it_geom *g = &list->items[i].geom;
        switch (list->items[i].draft.type) {
        case IT_CIRCLE:
            extent_add(&e, g->x - g->r, g->y - g->r);
            extent_add(&e, g->x + g->r, g->y + g->r);
            break;
        case IT_BISECT:
            extent_add(&e, g->x, g->y);
            extent_add(&e, g->x2, g->y2);
            extent_add(&e, g->mx, g->my);
            break;
        default:
            extent_add(&e, g->x, g->y);
            break;
        }
    }
    sx = e.x1 - e.x0;
    sy = e.y1 - e.y0;
    if (!(sx > 0.0) && !(sy > 0.0)) {
        v->cx = 0.0;
        v->cy = 0.0;
        v->upp = 10.0 / (double)(h);
        return;
    }
    /* With a margin of 12% of the size on each side. */
    ux = sx * 1.24 / (double)(w);
    uy = sy * 1.24 / (double)(h);
    v->upp = ux > uy ? ux : uy;
    if (v->upp < PLOT_UPP_MIN)
        v->upp = PLOT_UPP_MIN;
    if (!(v->upp <= PLOT_UPP_LIMIT))
        v->upp = PLOT_UPP_LIMIT;
    v->cx = centre_limit(0.5 * e.x0 + 0.5 * e.x1);
    v->cy = centre_limit(0.5 * e.y0 + 0.5 * e.y1);
}

plot_status plot_zoom(plot_view *v, int in)
{
    double u;

    if (in) {
        if (v->upp <= PLOT_UPP_MIN)
            return PLOT_AT_LIMIT;
        u = v->upp * 0.5;
        if (u <= PLOT_UPP_MIN) {
            v->upp = PLOT_UPP_MIN;
            return PLOT_AT_LIMIT;
        }
        v->upp = u;
        return PLOT_OK;
    }
    if (v->upp >= PLOT_UPP_MAX)
        return PLOT_AT_LIMIT;
    u = v->upp * 2.0;
    if (u >= PLOT_UPP_MAX) {
        v->upp = PLOT_UPP_MAX;
        return PLOT_AT_LIMIT;
    }
    v->upp = u;
    return PLOT_OK;
}

static double pan_axis(double c, int dir, double amount, int *limited)
{
    double n = c + (double)(dir) * amount;
    if (n > PLOT_CENTRE_MAX) {
        *limited = 1;
        return PLOT_CENTRE_MAX;
    }
    if (n < -PLOT_CENTRE_MAX) {
        *limited = 1;
        return -PLOT_CENTRE_MAX;
    }
    /* So far out and so far in that the step is lost to the centre's rounding: the view
     * cannot move, and that is a limit too. */
    if (n == c)
        *limited = 1;
    return n;
}

plot_status plot_pan(plot_view *v, int dx, int dy, int w, int h)
{
    int limited = 0;
    if (dx != 0)
        v->cx = pan_axis(v->cx, dx, (double)(w) * 0.125 * v->upp, &limited);
    if (dy != 0)
        v->cy = pan_axis(v->cy, dy, (double)(h) * 0.125 * v->upp, &limited);
    return limited ? PLOT_AT_LIMIT : PLOT_OK;
}
