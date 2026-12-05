/*
 * Host tests of src/plot.c.
 *
 *   plot_test render cases.txt out.bin   draw what geometry_oracle.py asks and dump it
 *   plot_test robust SEED COUNT          random views and shapes in guarded buffers
 *   plot_test unit                       limits, zoom, pan and label format
 *
 * cases.txt has one record to a line, tab separated, bytes as they are in a field:
 *   I type op line_from_0 z a b r theta alpha beta     add an item; fields may be blank
 *   V w h layers cx cy upp                             draw: view as %a hex floats
 *   F w h layers                                       auto-fit, then draw
 *   L                                                  clear the list
 *
 * Each V or F writes to out.bin, little-endian:
 *   int32 w, h, layers, stride; double cx, cy, upp; int32 w*h pixels as uint16;
 *   int32 label count, then for each int16 x, y, uint16 colour, 24 bytes of text.
 * plot_test checks each buffer's guard zone itself as it goes.
 *
 * The exit status is 0 only if there was no failure.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mathx.h"
#include "plot.h"

#define GUARD 512
#define GUARD_VALUE 0xA5C3u
#define MAX_W 512
#define MAX_H 512

static unsigned short g_block[(MAX_W + 2 * GUARD) * (MAX_H + 2 * GUARD)];
static int g_failures;

static void failf(const char *what, long a, long b)
{
    printf("FAIL: %s (%ld, %ld)\n", what, a, b);
    g_failures++;
}

/* A buffer inside g_block with a guard all round, including the stride's slack. */
static void target_make(plot_target *t, int w, int h, int stride)
{
    size_t i, total = (size_t)(stride * (h + 2 * GUARD));
    for (i = 0; i < total; i++)
        g_block[i] = (unsigned short)GUARD_VALUE;
    t->buf = g_block + (size_t)GUARD * (size_t)stride + GUARD;
    t->stride = stride;
    t->w = w;
    t->h = h;
}

static void target_check(const plot_target *t)
{
    int stride = t->stride;
    int total_rows = t->h + 2 * GUARD;
    int r, c;
    for (r = 0; r < total_rows; r++) {
        for (c = 0; c < stride; c++) {
            int inside = r >= GUARD && r < GUARD + t->h && c >= GUARD && c < GUARD + t->w;
            if (!inside && g_block[(size_t)r * (size_t)stride + (size_t)c] != GUARD_VALUE) {
                failf("wrote outside the buffer at row, col", r - GUARD, c - GUARD);
                return;
            }
        }
    }
}

static void target_white(const plot_target *t)
{
    int r, c;
    for (r = 0; r < t->h; r++)
        for (c = 0; c < t->w; c++)
            t->buf[r * t->stride + c] = 0xFFFF;
}

/* ---------- render: driven by the oracle ---------- */

static it_list g_list;

/* In-place split on tabs; returns how many fields. */
static int split(char *s, char **out, int max)
{
    int n = 0;
    out[n++] = s;
    while (*s != '\0') {
        if (*s == '\t') {
            *s = '\0';
            if (n < max)
                out[n++] = s + 1;
        }
        s++;
    }
    return n;
}

static void put32(FILE *f, int32_t v) { fwrite(&v, 4, 1, f); }

static void do_render(FILE *out, int w, int h, unsigned layers, plot_view *v)
{
    plot_target t;
    plot_label labels[PLOT_MAX_LABELS];
    int n, r;
    double d[3];

    target_make(&t, w, h, w + 2 * GUARD);
    if (!(layers & PLOT_L_TINT))
        target_white(&t);
    plot_draw(&t, v, &g_list, layers);
    target_check(&t);
    n = plot_labels(v, &g_list, w, h, labels);

    put32(out, w);
    put32(out, h);
    put32(out, (int32_t)layers);
    put32(out, t.stride);
    d[0] = v->cx;
    d[1] = v->cy;
    d[2] = v->upp;
    fwrite(d, 8, 3, out);
    for (r = 0; r < h; r++)
        fwrite(t.buf + r * t.stride, 2, (size_t)w, out);
    put32(out, n);
    for (r = 0; r < n; r++) {
        int16_t xy[2];
        uint16_t c = labels[r].colour;
        xy[0] = labels[r].x;
        xy[1] = labels[r].y;
        fwrite(xy, 2, 2, out);
        fwrite(&c, 2, 1, out);
        fwrite(labels[r].text, 1, PLOT_LABEL_SIZE, out);
    }
}

static int cmd_render(const char *in_path, const char *out_path)
{
    static char line[2048];
    FILE *in = fopen(in_path, "rb");
    FILE *out = fopen(out_path, "wb");
    int count = 0;

    if (in == NULL || out == NULL) {
        puts("cannot open the case or output file");
        return 2;
    }
    while (fgets(line, sizeof line, in) != NULL) {
        char *f[16];
        int n;
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        n = split(line, f, 16);
        if (f[0][0] == 'L') {
            it_list_clear(&g_list);
        } else if (f[0][0] == 'I' && n >= 11) {
            it_draft d;
            it_item item;
            it_error err;
            it_draft_clear(&d);
            d.type = (it_type)atoi(f[1]);
            d.op = (it_op)atoi(f[2]);
            d.line_from_0 = atoi(f[3]);
            strncpy(d.text[IT_F_Z], f[4], IT_FIELD_SIZE - 1);
            strncpy(d.text[IT_F_A], f[5], IT_FIELD_SIZE - 1);
            strncpy(d.text[IT_F_B], f[6], IT_FIELD_SIZE - 1);
            strncpy(d.text[IT_F_R], f[7], IT_FIELD_SIZE - 1);
            strncpy(d.text[IT_F_THETA], f[8], IT_FIELD_SIZE - 1);
            strncpy(d.text[IT_F_ALPHA], f[9], IT_FIELD_SIZE - 1);
            strncpy(d.text[IT_F_BETA], f[10], IT_FIELD_SIZE - 1);
            if (!it_validate(&d, &item, &err) || !it_list_add(&g_list, &item, &err)) {
                printf("FAIL: item refused: %s (case %d)\n", err.message, count);
                g_failures++;
            }
        } else if (f[0][0] == 'V' && n >= 7) {
            plot_view v;
            v.cx = strtod(f[4], NULL);
            v.cy = strtod(f[5], NULL);
            v.upp = strtod(f[6], NULL);
            do_render(out, atoi(f[1]), atoi(f[2]), (unsigned)atoi(f[3]), &v);
            count++;
        } else if (f[0][0] == 'F' && n >= 4) {
            plot_view v;
            plot_fit(&v, &g_list, atoi(f[1]), atoi(f[2]));
            do_render(out, atoi(f[1]), atoi(f[2]), (unsigned)atoi(f[3]), &v);
            count++;
        } else if (f[0][0] != '\0') {
            printf("FAIL: bad record starting %s\n", f[0]);
            g_failures++;
        }
    }
    fclose(in);
    fclose(out);
    printf("rendered %d cases, failures=%d\n", count, g_failures);
    return g_failures == 0 ? 0 : 1;
}

/* ---------- robust: anything at all must stay in bounds ---------- */

static uint32_t g_seed;

static uint32_t rnd(void)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

static double rnd_unit(void) { return (double)(rnd() % 1000000u) / 1000000.0; }

/* A magnitude spread evenly over the decades from 10^lo to 10^hi, with either sign. */
static double rnd_mag(int lo, int hi)
{
    double v = 1.0 + 9.0 * rnd_unit();
    int e = lo + (int)(rnd() % (uint32_t)(hi - lo + 1)), i;
    for (i = 0; i < (e < 0 ? -e : e); i++)
        v = e < 0 ? v / 10.0 : v * 10.0;
    return (rnd() & 1u) ? -v : v;
}

static double rnd_coord(void)
{
    switch (rnd() % 6u) {
    case 0:
        return 0.0;
    case 1:
        return (double)(int)(rnd() % 21u) - 10.0;
    default:
        return rnd_mag(-9, 14);
    }
}

/* Numbers the validator could never produce too: drawing must not care. */
static double rnd_wild(void)
{
    switch (rnd() % 8u) {
    case 0:
        return 1e300;
    case 1:
        return -1e300;
    case 2:
        return 1e-300;
    default:
        return rnd_mag(-30, 30);
    }
}

static void rnd_angle(double *angle, double *s, double *c)
{
    static const double specials[][3] = {
        { 0.0, 0.0, 1.0 },
        { 1.5707963267948966, 1.0, 0.0 },
        { -1.5707963267948966, -1.0, 0.0 },
        { 3.141592653589793, 0.0, -1.0 },
        { -3.141592653589793, 0.0, -1.0 },
        { 1e-12, 1e-12, 1.0 },
    };
    if (rnd() % 3u == 0) {
        const double *p = specials[rnd() % 6u];
        *angle = p[0];
        *s = p[1];
        *c = p[2];
    } else {
        extern double mx_sin(double), mx_cos(double);
        *angle = (rnd_unit() * 2.0 - 1.0) * 3.14159265;
        *s = mx_sin(*angle);
        *c = mx_cos(*angle);
    }
}

static void rnd_item(it_item *it, int wild)
{
    it_geom *g = &it->geom;
    double (*co)(void) = wild ? rnd_wild : rnd_coord;
    memset(g, 0, sizeof *g);
    it->draft.type = (it_type)(rnd() % 4u);
    g->x = co();
    g->y = co();
    switch (it->draft.type) {
    case IT_POINT:
        g->line_from_0 = (unsigned char)(rnd() & 1u);
        break;
    case IT_CIRCLE: {
        double r = co();
        g->r = r < 0.0 ? -r : r;
        if (g->r == 0.0)
            g->r = 1.0;
        g->region = (unsigned char)(rnd() & 1u);
        g->outside = (unsigned char)(rnd() & 1u);
        g->solid = (unsigned char)(rnd() & 1u);
        break;
    }
    case IT_ARG: {
        double a1, s1, c1, a2, s2, c2;
        rnd_angle(&a1, &s1, &c1);
        rnd_angle(&a2, &s2, &c2);
        if (a1 > a2) {
            double t;
            t = a1; a1 = a2; a2 = t;
            t = s1; s1 = s2; s2 = t;
            t = c1; c1 = c2; c2 = t;
        }
        g->angle1 = a1;
        g->sin1 = s1;
        g->cos1 = c1;
        g->angle2 = a2;
        g->sin2 = s2;
        g->cos2 = c2;
        g->region = (unsigned char)(rnd() & 1u);
        g->solid1 = (unsigned char)(rnd() & 1u);
        g->solid2 = (unsigned char)(rnd() & 1u);
        g->full = (unsigned char)(a1 < -3.14 && a2 > 3.14);
        break;
    }
    default:
        g->x2 = co();
        g->y2 = co();
        if (g->x2 == g->x && g->y2 == g->y)
            g->x2 = g->x + 1.0;
        g->mx = 0.5 * g->x + 0.5 * g->x2;
        g->my = 0.5 * g->y + 0.5 * g->y2;
        g->region = (unsigned char)(rnd() & 1u);
        g->side_b = (unsigned char)(rnd() & 1u);
        g->solid = (unsigned char)(rnd() & 1u);
        break;
    }
}

static void rnd_view(plot_view *v)
{
    switch (rnd() % 5u) {
    case 0:
        v->upp = PLOT_UPP_MIN;
        break;
    case 1:
        v->upp = PLOT_UPP_MAX;
        break;
    default:
        v->upp = rnd_mag(-6, 13);
        if (v->upp < 0.0)
            v->upp = -v->upp;
        break;
    }
    if (rnd() % 7u == 0) {
        v->cx = (rnd() & 1u) ? PLOT_CENTRE_MAX : -PLOT_CENTRE_MAX;
        v->cy = (rnd() & 1u) ? PLOT_CENTRE_MAX : -PLOT_CENTRE_MAX;
    } else {
        v->cx = rnd_coord();
        v->cy = rnd_coord();
    }
}

static int cmd_robust(uint32_t seed, long count)
{
    long i;
    long drawn = 0, nonwhite = 0;

    g_seed = seed != 0 ? seed : 1;
    for (i = 0; i < count; i++) {
        plot_target t;
        plot_view v;
        plot_label labels[PLOT_MAX_LABELS];
        char text[40];
        int w, h, k, n, wild = (rnd() % 4u) == 0;

        switch (rnd() % 8u) {
        case 0:
            w = 1;
            h = 1;
            break;
        case 1:
            w = 1 + (int)(rnd() % 8u);
            h = 1 + (int)(rnd() % 40u);
            break;
        case 2:
            w = 384;
            h = 216;
            break;
        case 3:
            w = 384;
            h = 176;
            break;
        default:
            w = 1 + (int)(rnd() % 200u);
            h = 1 + (int)(rnd() % 120u);
            break;
        }
        g_list.count = (int)(rnd() % 9u);
        for (k = 0; k < g_list.count; k++)
            rnd_item(&g_list.items[k], wild);

        rnd_view(&v);
        if (rnd() % 4u == 0)
            plot_fit(&v, &g_list, w, h);
        target_make(&t, w, h, w + 2 * GUARD);
        plot_draw(&t, &v, &g_list, PLOT_L_ALL);
        target_check(&t);
        n = plot_labels(&v, &g_list, w, h, labels);
        if (n < 0 || n > PLOT_MAX_LABELS)
            failf("label count", n, 0);
        for (k = 0; k < n; k++) {
            int tw = (int)strlen(labels[k].text) * 9;
            if (labels[k].x < 0 || labels[k].y < 0 || labels[k].x + tw > w || labels[k].y + 15 > h)
                failf("label off the plot", labels[k].x, labels[k].y);
        }
        plot_grid_text(&v, text, (int)sizeof text);
        drawn++;
        if (t.buf[0] != 0xFFFFu)
            nonwhite++;

        /* A run of keys from there, with the reached view drawn once. */
        for (k = 0; k < 30; k++) {
            switch (rnd() % 6u) {
            case 0:
                plot_zoom(&v, 1);
                break;
            case 1:
                plot_zoom(&v, 0);
                break;
            default: {
                int dx = (int)(rnd() % 3u) - 1, dy = (int)(rnd() % 3u) - 1;
                plot_pan(&v, dx, dy, w, h);
                break;
            }
            }
            if (!(v.upp > 0.0) || !(v.cx >= -PLOT_CENTRE_MAX) || !(v.cx <= PLOT_CENTRE_MAX) ||
                !(v.cy >= -PLOT_CENTRE_MAX) || !(v.cy <= PLOT_CENTRE_MAX))
                failf("view left its limits at step, try", k, i);
        }
        plot_draw(&t, &v, &g_list, PLOT_L_ALL);
        target_check(&t);
        drawn++;
    }
    printf("robust: seed=%lu redraws=%ld corner-tinted=%ld failures=%d\n", (unsigned long)seed, drawn,
           nonwhite, g_failures);
    return g_failures == 0 ? 0 : 1;
}

/* ---------- unit ---------- */

static void expect_text(int64_t k, int e, const char *want)
{
    char got[PLOT_LABEL_SIZE];
    plot_format_value(k, e, got, (int)sizeof got);
    if (strcmp(got, want) != 0) {
        printf("FAIL: format %ld E%d gave %s, not %s\n", (long)k, e, got, want);
        g_failures++;
    }
}

#define X_LABEL_ROW 90 /* with cy = 0 on a 384 x 176 plot: the real axis's row + 2 */

/* The x labels of an empty list's view, in the order they are placed: left to right. */
static void expect_x_labels(double cx, double cy, double upp, const char *want)
{
    plot_label labels[PLOT_MAX_LABELS];
    char got[256];
    plot_view v;
    int n, k, pos = 0;

    v.cx = cx;
    v.cy = cy;
    v.upp = upp;
    g_list.count = 0;
    n = plot_labels(&v, &g_list, 384, 176, labels);
    got[0] = '\0';
    for (k = 0; k < n; k++) {
        if (labels[k].y == X_LABEL_ROW && labels[k].text[0] != 'R')
            pos += snprintf(got + pos, sizeof got - (size_t)pos, "%s%s", pos ? " " : "", labels[k].text);
    }
    if (strcmp(got, want) != 0) {
        printf("FAIL: x labels at %g %g %g are \"%s\", not \"%s\"\n", cx, cy, upp, got, want);
        g_failures++;
    }
}

static int x_ticks_none(const plot_view *v)
{
    int m, e;
    double s;

    plot_grid_step(v->upp, &m, &e, &s);
    return (v->cx < 0 ? -v->cx : v->cx) + 192.0 * v->upp >= s * 1125899906842624.0;
}

static int cmd_unit(void)
{
    plot_view v;
    char text[32];
    int i, limited;

    expect_text(0, 5, "0");
    expect_text(1, 0, "1");
    expect_text(-2, 0, "-2");
    expect_text(5, -1, "0.5");
    expect_text(25, -1, "2.5");
    expect_text(-25, -1, "-2.5");
    expect_text(1, -4, "0.0001");
    expect_text(1, -5, "1E-5");
    expect_text(-5, -6, "-5E-6");
    expect_text(100000, 0, "100000");
    expect_text(1, 6, "1E6");
    expect_text(15, 8, "1.5E9");
    expect_text(2000000, 3, "2E9");
    expect_text(120, -1, "12");
    expect_text(1000000005, -1, "100000000.5");
    expect_text(5, 40, "5E40");

    /* Zoom limits. */
    v.cx = v.cy = 0.0;
    v.upp = 1.0;
    limited = 0;
    for (i = 0; i < 200; i++)
        limited = plot_zoom(&v, 1) == PLOT_AT_LIMIT;
    if (!limited || v.upp != PLOT_UPP_MIN)
        failf("zoom in should stop at the limit with a notice", limited, 0);
    v.upp = 1.0;
    for (i = 0; i < 200; i++)
        limited = plot_zoom(&v, 0) == PLOT_AT_LIMIT;
    if (!limited || v.upp != PLOT_UPP_MAX)
        failf("zoom out should stop at the limit with a notice", limited, 0);
    /* Zoom is exactly doubling or halving away from the limits, and keeps the centre. */
    v.cx = 3.25;
    v.cy = -7.5;
    v.upp = 0.125;
    plot_zoom(&v, 0);
    if (v.upp != 0.25 || v.cx != 3.25 || v.cy != -7.5)
        failf("zoom out", 0, 0);
    plot_zoom(&v, 1);
    plot_zoom(&v, 1);
    if (v.upp != 0.0625 || v.cx != 3.25 || v.cy != -7.5)
        failf("zoom in", 0, 0);

    /* Pan by 1/8 of the view, with Im up. */
    v.cx = 0.0;
    v.cy = 0.0;
    v.upp = 0.5;
    plot_pan(&v, 1, 0, 384, 176);
    if (v.cx != 24.0 || v.cy != 0.0)
        failf("pan right", 0, 0);
    plot_pan(&v, 0, 1, 384, 176);
    if (v.cy != 11.0)
        failf("pan up", 0, 0);
    v.upp = PLOT_UPP_MAX;
    limited = 0;
    for (i = 0; i < 100000; i++)
        limited = plot_pan(&v, 1, -1, 384, 176) == PLOT_AT_LIMIT;
    if (!limited || v.cx != PLOT_CENTRE_MAX || v.cy != -PLOT_CENTRE_MAX)
        failf("pan should stop at its limit with a notice", limited, 0);
    /* A step lost to the rounding of a far centre is a limit as well, not a silent no-op. */
    v.cx = 1e14;
    v.cy = 0.0;
    v.upp = PLOT_UPP_MIN;
    if (plot_pan(&v, 1, 0, 384, 176) != PLOT_AT_LIMIT || v.cx != 1e14)
        failf("a pan that cannot move should say so", 0, 0);
    v.cx = 0.0;
    if (plot_pan(&v, 1, 0, 384, 176) != PLOT_OK)
        failf("a pan that moves should not report a limit", 0, 0);

    /* The strip's text. */
    v.upp = 2.0 / 24.0;
    plot_grid_text(&v, text, (int)sizeof text);
    if (strcmp(text, "grid = 2") != 0) {
        printf("FAIL: strip says %s\n", text);
        g_failures++;
    }
    v.upp = PLOT_UPP_MIN;
    plot_grid_text(&v, text, (int)sizeof text);
    if (strcmp(text, "grid = 5E-5") != 0) {
        printf("FAIL: strip at the fine limit says %s\n", text);
        g_failures++;
    }
    v.upp = PLOT_UPP_MAX;
    plot_grid_text(&v, text, (int)sizeof text);
    if (strcmp(text, "grid = 5E10") != 0) {
        printf("FAIL: strip at the coarse limit says %s\n", text);
        g_failures++;
    }

    /* Every step in the range is 1, 2 or 5 x 10^e, and the smallest one at least 24 px. */
    {
        double u;
        for (u = 1e-6; u < 1e14; u *= 1.0371) {
            int m, e;
            double s, spacing;
            plot_grid_step(u, &m, &e, &s);
            spacing = s / u;
            if (!(m == 1 || m == 2 || m == 5) || spacing < 24.0)
                failf("grid step", m, e);
            /* The next step down would be under 24 px: at most 2.5 times too large. */
            if (spacing >= 24.0 * 2.5000001)
                failf("grid step is not the smallest", m, e);
        }
    }

    /* x labels: round strides, each on its tick, and always some on a full-width plot. */
    expect_x_labels(0.0, 0.0, 50000.0 / 24.0, "-200000 0 200000");
    expect_x_labels(1000000.0, 0.0, 50000.0 / 24.0, "8E5 1E6 1.2E6");
    expect_x_labels(0.0, 0.0, 5e-5 / 24.0, "-2E-4 0 2E-4");
    expect_x_labels(1120000000.0, 0.0, 2.0 / 24.0, "1119999990 1120000000 1120000010");
    expect_x_labels(500000000.0, 0.0, 2.0 / 24.0, "499999990 500000000 500000010");
    /* Ticks too near an edge lose their labels; the others stay on their own ticks. */
    expect_x_labels(0.55, 0.0, 0.01 / 40.0, "0.52 0.54 0.56 0.58");
    expect_x_labels(3.0, 0.0, 0.1, "-10 -5 0 5 10 15 20");
    /* With the imaginary axis at the left edge, 0 goes on its other side. */
    expect_x_labels(19.0, 0.0, 0.1, "0 5 10 15 20 25 30 35");
    {
        static const double centres[] = { 0.0, 3.0, -7.25, 1000.5, 123456.0, -1e6, 1e9, -1e9, 1e12 };
        double u;
        size_t c;
        for (u = 1e-6; u < 1e9; u *= 1.37) {
            for (c = 0; c < sizeof centres / sizeof centres[0]; c++) {
                plot_label labels[PLOT_MAX_LABELS];
                int n, k, count = 0;
                plot_view w;
                w.cx = centres[c];
                w.cy = 0.0;
                w.upp = u;
                n = plot_labels(&w, &g_list, 384, 176, labels);
                for (k = 0; k < n; k++) {
                    if (labels[k].y == X_LABEL_ROW && labels[k].text[0] != 'R')
                        count++;
                }
                if (count == 0 && !x_ticks_none(&w)) {
                    printf("FAIL: no x labels at cx=%g upp=%g\n", w.cx, w.upp);
                    g_failures++;
                }
            }
        }
    }

    /* With 0 near the top right, "Re" fills the usual spots for "Im": it still appears. */
    {
        plot_label labels[PLOT_MAX_LABELS];
        int n, k, im = 0;
        v.cx = -158.5;
        v.cy = -62.5;
        v.upp = 1.0;
        n = plot_labels(&v, &g_list, 384, 176, labels);
        for (k = 0; k < n; k++)
            im += strcmp(labels[k].text, "Im") == 0;
        if (im != 1)
            failf("Im should appear with 0 near the top right corner", im, n);
    }

    /* The default view keeps its top tick: "Im" goes to the left of the axis instead. */
    {
        plot_label labels[PLOT_MAX_LABELS];
        int n, k, im_x = -1, four = 0, minus_four = 0;
        g_list.count = 0;
        plot_fit(&v, &g_list, 384, 176);
        n = plot_labels(&v, &g_list, 384, 176, labels);
        for (k = 0; k < n; k++) {
            if (strcmp(labels[k].text, "Im") == 0)
                im_x = labels[k].x;
            /* Only the imaginary axis's: the real axis's labels are on the row below it. */
            if (labels[k].y != X_LABEL_ROW) {
                four += strcmp(labels[k].text, "4") == 0;
                minus_four += strcmp(labels[k].text, "-4") == 0;
            }
        }
        if (four != 1 || minus_four != 1)
            failf("the default view should label 4 and -4", four, minus_four);
        if (im_x < 0 || im_x + 18 > 191)
            failf("Im should be left of the axis on the default view", im_x, n);
    }

    /* Crowded points: every name is drawn, and no two names touch. */
    {
        static const double runs[][8] = {
            { 1, 2, 3, 4, 5, 6, 79, 8 },          /* the case found by review: about 4 px apart */
            { 0, 0, 0, 0, 0, 0, 0, 0 },           /* all on one pixel, at the origin of the view */
            { 1, 1.1, 1.2, 1.3, 1.4, 1.5, 1.6, 1.7 },
        };
        size_t r;
        for (r = 0; r < sizeof runs / sizeof runs[0]; r++) {
            plot_label labels[PLOT_MAX_LABELS];
            int n, a, b, names = 0, i;
            memset(&g_list, 0, sizeof g_list);
            g_list.count = 8;
            for (i = 0; i < 8; i++) {
                g_list.items[i].draft.type = IT_POINT;
                g_list.items[i].geom.x = runs[r][i];
                g_list.items[i].geom.y = 0.0;
            }
            plot_fit(&v, &g_list, 384, 176);
            n = plot_labels(&v, &g_list, 384, 176, labels);
            for (a = 0; a < n; a++) {
                if (labels[a].text[0] == 'z')
                    names++;
                for (b = a + 1; b < n; b++) {
                    int wa = (int)strlen(labels[a].text) * 9, wb = (int)strlen(labels[b].text) * 9;
                    if (labels[a].x < labels[b].x + wb && labels[b].x < labels[a].x + wa &&
                        labels[a].y < labels[b].y + 15 && labels[b].y < labels[a].y + 15) {
                        printf("FAIL: labels %s and %s overlap, run %d\n", labels[a].text, labels[b].text,
                               (int)r);
                        g_failures++;
                    }
                }
            }
            if (names != 8)
                failf("all 8 points should keep a readable name", names, (long)r);
        }
        g_list.count = 0;
    }

    /* An axis has one form of label, from the coarsest zoom to the finest, wherever it is. */
    {
        static const double centres[] = { 0.0, 3.0, 1000.5, 123456.0, 1e6, 999999.0, 5e8, 1e9, 1.12e9 };
        double u;
        size_t c, d;
        for (u = 1e-6; u < 1e9; u *= 1.37) {
            for (c = 0; c < sizeof centres / sizeof centres[0]; c++) {
                for (d = 0; d < sizeof centres / sizeof centres[0]; d++) {
                    plot_label labels[PLOT_MAX_LABELS];
                    plot_view w;
                    int n, k, m;
                    w.cx = centres[c];
                    w.cy = centres[d];
                    w.upp = u;
                    n = plot_labels(&w, &g_list, 384, 176, labels);
                    /* Same row: x labels. Otherwise same column and neither name: y labels. */
                    for (k = 0; k < n; k++) {
                        for (m = k + 1; m < n; m++) {
                            int ek = strchr(labels[k].text, 'E') != NULL;
                            int em = strchr(labels[m].text, 'E') != NULL;
                            if (ek == em || !isdigit((unsigned char)labels[k].text[0]) ||
                                !isdigit((unsigned char)labels[m].text[0]) ||
                                strcmp(labels[k].text, "0") == 0 || strcmp(labels[m].text, "0") == 0)
                                continue;
                            if (labels[k].y == labels[m].y || labels[k].x == labels[m].x) {
                                printf("FAIL: %s and %s on one axis at %g,%g upp %g\n", labels[k].text,
                                       labels[m].text, w.cx, w.cy, w.upp);
                                g_failures++;
                            }
                        }
                    }
                }
            }
        }
    }

    /* A circle far under a pixel is still a visible mark, at the centre and in its colour. */
    {
        static const char *const texts[3] = { "0", "3+i", "1000" };
        int t;
        for (t = 0; t < 3; t++) {
            static unsigned short pix[384 * 174];
            static it_item one;
            it_draft d;
            it_error err;
            plot_target target;
            int x, y, marks = 0, left = 384, right = -1, top = 174, bottom = -1;
            it_draft_clear(&d);
            d.type = IT_CIRCLE;
            d.op = t == 0 ? IT_OP_LT : IT_OP_EQ;
            strcpy(d.text[IT_F_A], texts[t]);
            strcpy(d.text[IT_F_R], "1/1000000000");
            if (!it_validate(&d, &one, &err)) {
                failf("tiny circle should be valid", t, 0);
                continue;
            }
            g_list.count = 0;
            it_list_add(&g_list, &one, &err);
            plot_fit(&v, &g_list, 384, 174);
            target.buf = pix;
            target.stride = 384;
            target.w = 384;
            target.h = 174;
            plot_draw(&target, &v, &g_list, PLOT_L_ALL);
            for (y = 0; y < 174; y++) {
                for (x = 0; x < 384; x++) {
                    if (pix[y * 384 + x] == plot_item_colour(0)) {
                        marks++;
                        if (x < left)
                            left = x;
                        if (x > right)
                            right = x;
                        if (y < top)
                            top = y;
                        if (y > bottom)
                            bottom = y;
                    }
                }
            }
            if (marks != 9 || right - left != 2 || bottom - top != 2)
                failf("tiny circle should be a 3 x 3 mark", marks, t);
            g_list.count = 0;
        }
    }

    /* A close pair that is accepted is drawn by its true line: a slope from doubles. */
    {
        static unsigned short pix[384 * 174];
        static it_item one;
        it_draft d;
        it_error err;
        plot_target target;
        int x, y, count = 0, off = 0;
        /* b - a = (1, 2) / (3e5 * 300001): the line has slope -1/2, about 1e-5 from (1, 1). */
        it_draft_clear(&d);
        d.type = IT_BISECT;
        d.op = IT_OP_EQ;
        strcpy(d.text[IT_F_A], "299999/300000+149999/150000i");
        strcpy(d.text[IT_F_B], "300000/300001+299999/300001i");
        if (!it_validate(&d, &one, &err)) {
            printf("FAIL: close pair refused: %s\n", err.message);
            g_failures++;
        } else {
            g_list.count = 0;
            it_list_add(&g_list, &one, &err);
            v.cx = 1.0;
            v.cy = 1.0;
            v.upp = 0.01;
            target.buf = pix;
            target.stride = 384;
            target.w = 384;
            target.h = 174;
            memset(pix, 0xFF, sizeof pix);
            plot_draw(&target, &v, &g_list, PLOT_L_BOUNDARY);
            for (x = 0; x < 384; x++) {
                for (y = 0; y < 174; y++) {
                    if (pix[y * 384 + x] == plot_item_colour(0)) {
                        /* In pixels from the plot's centre, Y up: Y = -X / 2 to within a pixel. */
                        double px = (double)x + 0.5 - 192.0, py = 87.0 - (double)y - 0.5;
                        double miss = py + 0.5 * px;
                        count++;
                        off += mx_fabs(miss) > 1.5;
                    }
                }
            }
            if (count < 300 || off != 0)
                failf("close pair should draw its true line", count, off);
            g_list.count = 0;
        }
    }

    /* The palette is 8 different colours. */
    {
        int a, b;
        for (a = 0; a < IT_MAX_ITEMS; a++)
            for (b = a + 1; b < IT_MAX_ITEMS; b++)
                if (plot_item_colour(a) == plot_item_colour(b))
                    failf("palette repeats", a, b);
    }

    printf("unit: failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc >= 4 && strcmp(argv[1], "render") == 0)
        return cmd_render(argv[2], argv[3]);
    if (argc >= 4 && strcmp(argv[1], "robust") == 0)
        return cmd_robust((uint32_t)strtoul(argv[2], NULL, 10), atol(argv[3]));
    if (argc >= 2 && strcmp(argv[1], "unit") == 0)
        return cmd_unit();
    puts("usage: plot_test render cases.txt out.bin | robust SEED COUNT | unit");
    return 2;
}
