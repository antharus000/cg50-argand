/*
 * How many double operations does a redraw really make? (SPEC section 7)
 *
 * src/plot.c and src/mathx.c are compiled with -msoft-float, as they are for the device,
 * so that the compiler itself turns every double operation, comparison and conversion
 * into a libgcc-style call such as __adddf3. This file, compiled with hardware floats,
 * defines those calls: each counts and then does the sum. Nothing can be missed by hand,
 * and mx_sqrt costs what its own operations cost. The two kinds of object only ever
 * pass doubles through memory or as arguments, whose ABI is the same; a value returned
 * from a soft-float function is read as its bits.
 *
 * The soft objects rename mathx with -Dmx_sqrt=sf_sqrt and so on, since items.c, built
 * with hardware floats here, needs its own mathx. Built by tests/run_plot_tests.ps1.
 *
 * Exit status 0 only if each redraw is within the target.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plot.h"

#define TARGET_OPS 150000L

/* The assumptions given for the device, in cycles. */
#define CYC_ADD_MUL 150L
#define CYC_DIV 400L
/* An integer square root step: its loop is 57 SH instructions at most, from the SDK's gcc
 * at -Os. Taken at about a cycle each, with no credit for dual issue. */
#define CYC_SQRT_STEP 50L
#define CYC_PIXEL 8L      /* an integer pixel write with its share of the loop: an estimate */

static long g_add, g_mul, g_div, g_cmp, g_conv;

typedef uint64_t bits;

static double dbl(bits b)
{
    double d;
    memcpy(&d, &b, 8);
    return d;
}

static bits raw(double d)
{
    bits b;
    memcpy(&b, &d, 8);
    return b;
}

bits __adddf3(bits a, bits b) { g_add++; return raw(dbl(a) + dbl(b)); }
bits __subdf3(bits a, bits b) { g_add++; return raw(dbl(a) - dbl(b)); }
bits __muldf3(bits a, bits b) { g_mul++; return raw(dbl(a) * dbl(b)); }
bits __divdf3(bits a, bits b) { g_div++; return raw(dbl(a) / dbl(b)); }
bits __negdf2(bits a) { return a ^ ((bits)1 << 63); }

int __eqdf2(bits a, bits b) { g_cmp++; return dbl(a) == dbl(b) ? 0 : 1; }
int __nedf2(bits a, bits b) { g_cmp++; return dbl(a) != dbl(b) ? 1 : 0; }
int __ltdf2(bits a, bits b) { g_cmp++; return dbl(a) < dbl(b) ? -1 : 1; }
int __ledf2(bits a, bits b) { g_cmp++; return dbl(a) <= dbl(b) ? -1 : 1; }
int __gtdf2(bits a, bits b) { g_cmp++; return dbl(a) > dbl(b) ? 1 : -1; }
int __gedf2(bits a, bits b) { g_cmp++; return dbl(a) >= dbl(b) ? 1 : -1; }
int __unorddf2(bits a, bits b) { g_cmp++; return dbl(a) != dbl(a) || dbl(b) != dbl(b); }

bits __floatsidf(int32_t a) { g_conv++; return raw((double)a); }
bits __floatunsidf(uint32_t a) { g_conv++; return raw((double)a); }
bits __floatdidf(int64_t a) { g_conv++; return raw((double)a); }
bits __floatundidf(uint64_t a) { g_conv++; return raw((double)a); }
int32_t __fixdfsi(bits a) { g_conv++; return (int32_t)dbl(a); }
uint32_t __fixunsdfsi(bits a) { g_conv++; return (uint32_t)dbl(a); }
int64_t __fixdfdi(bits a) { g_conv++; return (int64_t)dbl(a); }
uint64_t __fixunsdfdi(bits a) { g_conv++; return (uint64_t)dbl(a); }

/* mathx in its soft-float copy: the result comes back as bits. */
extern bits sf_sqrt(double x);

static void zero(void)
{
    g_add = g_mul = g_div = g_cmp = g_conv = 0;
    plot_stat_sqrt_steps = 0;
    plot_stat_pixels = 0;
}

static long total_ops(void) { return g_add + g_mul + g_div + g_cmp + g_conv; }

static long cycles(void)
{
    return (g_add + g_mul + g_cmp + g_conv) * CYC_ADD_MUL + g_div * CYC_DIV;
}

/* ---------- scenes ---------- */

static it_list g_list;

static void add(int type, int op, const char *z, const char *a, const char *b, const char *r,
                const char *th, const char *al, const char *be)
{
    it_draft d;
    it_item item;
    it_error err;
    it_draft_clear(&d);
    d.type = (it_type)type;
    d.op = (it_op)op;
    strcpy(d.text[IT_F_Z], z);
    strcpy(d.text[IT_F_A], a);
    strcpy(d.text[IT_F_B], b);
    strcpy(d.text[IT_F_R], r);
    strcpy(d.text[IT_F_THETA], th);
    strcpy(d.text[IT_F_ALPHA], al);
    strcpy(d.text[IT_F_BETA], be);
    if (!it_validate(&d, &item, &err) || !it_list_add(&g_list, &item, &err)) {
        printf("FAIL: cost scene item refused: %s\n", err.message);
        g_list.count = -1;
    }
}

static void scene(int which)
{
    static const char *const centres[8] = {
        "1", "-1", "i", "-i", "1+i", "-1-i", "1-i", "-1+i",
    };
    int i;
    it_list_clear(&g_list);
    for (i = 0; i < 8; i++) {
        const char *c = centres[i];
        switch (which) {
        case 0: /* discs, solid, all on screen */
            add(IT_CIRCLE, IT_OP_LE, "", c, "", "4", "", "", "");
            break;
        case 1: /* exteriors, dashed */
            add(IT_CIRCLE, IT_OP_GT, "", c, "", "2", "", "", "");
            break;
        case 2: /* wedges with both edges dashed */
            add(IT_ARG, IT_OP_R_LT_LT, "", c, "", "", "", "-3\x82/4", "\x82/2");
            break;
        case 3: /* bisectors */
            add(IT_BISECT, IT_OP_LT, "", c, "2+3i", "", "", "", "");
            break;
        case 4: /* radii over the straight limit at the zoom used */
            add(IT_CIRCLE, IT_OP_LE, "", i & 1 ? "1000000000" : "1000000000i", "", "1000000000", "", "", "");
            break;
        case 5: /* a mixture */
            switch (i % 4) {
            case 0:
                add(IT_CIRCLE, IT_OP_GE, "", c, "", "3", "", "", "");
                break;
            case 1:
                add(IT_ARG, IT_OP_LT, "", c, "", "", "1", "", "");
                break;
            case 2:
                add(IT_BISECT, IT_OP_GT, "", c, "4-i", "", "", "", "");
                break;
            default:
                add(IT_CIRCLE, IT_OP_LT, "", c, "", "1.5", "", "", "");
                break;
            }
            break;
        case 6: /* points with their lines */
            add(IT_POINT, IT_OP_EQ, c, "", "", "", "", "", "");
            break;
        case 7: /* surds in the numbers, so no value is a tidy one */
            add(IT_CIRCLE, IT_OP_LT, "", "\x80" "2+\x80" "3i", "", "\x80" "5", "", "", "");
            break;
        case 9: /* large dashed circles, through the origin on the diagonal: every column
                 * and row of the plot solves a square root, for spans and for the curve */
            add(IT_CIRCLE, IT_OP_GT, "", "1000+1000i", "", "1000\x80" "2", "", "", "");
            break;
        default:
            break;
        }
    }
    if (which == 8)
        it_list_clear(&g_list); /* no items: grid and axes alone */
}

static const char *const g_scene_names[] = {
    "8 discs", "8 dashed exteriors", "8 dashed wedges", "8 bisectors",
    "8 huge discs", "8 mixed", "8 points+lines", "8 surd discs", "empty", "8 large arcs",
};

#define SCENES 10
#define VIEWS 6

static unsigned short g_screen[384 * 176], g_screen2[384 * 176];

/* plot.c compiled again with hardware floats and these names. */
extern void hd_plot_draw(const plot_target *t, const plot_view *v, const it_list *list, unsigned layers);

int main(void)
{
    plot_target t, t2;
    int compared = 0;
    long worst = 0;
    long worst_cyc = 0, worst_sqrt = 0, worst_px = 0;
    int worst_scene = 0, worst_view = 0, failed = 0, s, v;

    t.buf = g_screen;
    t.stride = 384;
    t.w = 384;
    t.h = 176;
    t2 = t;
    t2.buf = g_screen2;

    /* A calibration: the counters do see operations, and a sqrt is what it costs. */
    {
        double inputs[4] = { 2.0, 1e-6, 12345.678, 3e28 };
        int i;
        for (i = 0; i < 4; i++) {
            bits b;
            zero();
            b = sf_sqrt(inputs[i]);
            (void)b;
            printf("mx_sqrt(%g): add %ld mul %ld div %ld cmp %ld conv %ld = %ld ops\n", inputs[i], g_add,
                   g_mul, g_div, g_cmp, g_conv, total_ops());
            if (total_ops() == 0) {
                puts("FAIL: the counters saw nothing");
                failed++;
            }
        }
    }

    for (s = 0; s < SCENES; s++) {
        scene(s);
        if (g_list.count < 0)
            failed++;
        for (v = 0; v < VIEWS; v++) {
            plot_view view;
            long ops;
            int i;

            plot_fit(&view, &g_list, t.w, t.h);
            switch (v) {
            case 1: /* zoomed well in on it */
                for (i = 0; i < 3; i++)
                    plot_zoom(&view, 1);
                break;
            case 2: /* far out */
                for (i = 0; i < 5; i++)
                    plot_zoom(&view, 0);
                break;
            case 3: /* the fine limit, and panned */
                for (i = 0; i < 100; i++)
                    plot_zoom(&view, 1);
                plot_pan(&view, 1, 1, t.w, t.h);
                break;
            case 4: /* panned so that the axes leave */
                for (i = 0; i < 12; i++)
                    plot_pan(&view, 1, 1, t.w, t.h);
                break;
            case 5: /* the origin, with a radius that passes through it filling the plot */
                view.cx = 0.0;
                view.cy = 0.0;
                view.upp = s == 9 ? 0.01 : 1e-3;
                break;
            default:
                break;
            }
            zero();
            plot_draw(&t, &view, &g_list, PLOT_L_ALL);
            ops = total_ops();
            printf("%-20s view %d: add %5ld mul %5ld div %4ld cmp %5ld conv %4ld = %6ld ops; "
                   "isqrt steps %7ld, pixels %6ld\n",
                   g_scene_names[s], v, g_add, g_mul, g_div, g_cmp, g_conv, ops,
                   plot_stat_sqrt_steps, plot_stat_pixels);
            if (ops > worst) {
                worst = ops;
                worst_cyc = cycles();
                worst_scene = s;
                worst_view = v;
            }
            if (plot_stat_sqrt_steps * CYC_SQRT_STEP + plot_stat_pixels * CYC_PIXEL >
                worst_sqrt * CYC_SQRT_STEP + worst_px * CYC_PIXEL) {
                worst_sqrt = plot_stat_sqrt_steps;
                worst_px = plot_stat_pixels;
            }
            if (ops > TARGET_OPS) {
                printf("FAIL: %s view %d takes %ld double operations\n", g_scene_names[s], v, ops);
                failed++;
            }
            /* What was counted must be the real drawing, not some broken soft-float copy. */
            hd_plot_draw(&t2, &view, &g_list, PLOT_L_ALL);
            if (memcmp(g_screen, g_screen2, sizeof g_screen) != 0) {
                printf("FAIL: %s view %d: the counted soft-float build drew a different picture\n",
                       g_scene_names[s], v);
                failed++;
            }
            compared++;
        }
    }

    {
        long int_cyc = worst_sqrt * CYC_SQRT_STEP + worst_px * CYC_PIXEL;
        printf("worst double ops: %ld (%s, view %d), target %ld\n", worst, g_scene_names[worst_scene],
               worst_view, TARGET_OPS);
        printf("double work at 150/400 cycles: %ld cycles = %.1f ms at 58 MHz, %.1f ms at 118 MHz\n",
               worst_cyc, (double)worst_cyc / 58000.0, (double)worst_cyc / 118000.0);
        printf("worst integer work: %ld isqrt steps, %ld pixels; at %ld and %ld cycles: %ld cycles "
               "= %.1f ms at 58 MHz, %.1f ms at 118 MHz\n",
               worst_sqrt, worst_px, CYC_SQRT_STEP, CYC_PIXEL, int_cyc, (double)int_cyc / 58000.0,
               (double)int_cyc / 118000.0);
    }
    printf("soft-float and hardware-float pictures compared: %d\n", compared);
    printf("cost test: failures=%d\n", failed);
    return failed == 0 ? 0 : 1;
}
