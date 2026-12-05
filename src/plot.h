/*
 * plot: the picture on the plot screen (SPEC section 6), drawn into a caller's RGB565
 * buffer so that tests can read it. No device headers, no malloc, no recursion.
 *
 * How it stays fast with soft-float doubles: each shape is turned once into integers
 * in pixel units, relative to the plot centre, and everything per row, per column and
 * per pixel after that is integer work (see plot.c). tests/cost_test.c counts the
 * double operations a redraw really makes.
 *
 * The pixel (col, row) has its centre at the world point
 *     x = cx + (col + 0.5 - w/2) * upp
 *     y = cy - (row + 0.5 - h/2) * upp
 * with the one upp for both axes, which is what makes the scale equal by construction.
 */
#ifndef PLOT_H
#define PLOT_H

#include <stdint.h>

#include "items.h"

#define PLOT_UPP_MIN 1e-6    /* the zoom's limits, in world units per pixel */
#define PLOT_UPP_MAX 1e9
#define PLOT_CENTRE_MAX 1e15 /* pan stops here; no number that can be typed is near it */

#define PLOT_GRID_MIN_PX 24
#define PLOT_LABEL_SIZE 24   /* longest tick label with its NUL */
#define PLOT_MAX_LABELS 48

typedef struct {
    double cx, cy; /* the world point at the middle of the plot */
    double upp;    /* world units per pixel, on both axes */
} plot_view;

/* buf is the plot's top left pixel, and a row is `stride` pixels from the next. */
typedef struct {
    unsigned short *buf;
    int stride, w, h;
} plot_target;

/* What to draw. Tests read the layers apart; the screen uses PLOT_L_ALL. */
#define PLOT_L_TINT 1u     /* the white background and the region tints */
#define PLOT_L_GRID 2u
#define PLOT_L_AXES 4u
#define PLOT_L_BOUNDARY 8u /* boundaries, loci and hollow vertices */
#define PLOT_L_LINES 16u   /* the lines from 0 */
#define PLOT_L_POINTS 32u
#define PLOT_L_LABELS 64u
#define PLOT_L_ALL 127u

typedef enum {
    PLOT_OK = 0,
    PLOT_AT_LIMIT /* zoom or pan reached a limit: tell the user */
} plot_status;

/* The item's colour, by 0-based list position: also its swatch on the list. */
unsigned short plot_item_colour(int index);

/*
 * Include the origin and every item, plus a 12% margin on each side. An empty extent
 * gives -5 to 5 across the height. Containing everything wins over PLOT_UPP_MAX, which
 * limits the zoom only; PLOT_UPP_MIN still holds, since a larger view contains more.
 */
void plot_fit(plot_view *v, const it_list *list, int w, int h);

/* Double (in = 0) or halve (in != 0) the scale about the centre. */
plot_status plot_zoom(plot_view *v, int in);

/* dx, dy in {-1, 0, 1}, with dy = 1 towards larger imaginary parts; by 1/8 of the view. */
plot_status plot_pan(plot_view *v, int dx, int dy, int w, int h);

void plot_draw(const plot_target *t, const plot_view *v, const it_list *list, unsigned layers);

/* The strip's text: "grid = 2". */
void plot_grid_text(const plot_view *v, char *out, int cap);

/* The grid step as mant * 10^exp with mant in {1, 2, 5}, and its value. */
void plot_grid_step(double upp, int *mant, int *exp, double *step);

/* K * 10^e as the shortest of plain and E form: "-2.5", "0.001", "1.5E9". For one value:
 * the tick labels of an axis, which plot_labels gives, all take the same form. */
void plot_format_value(int64_t k, int e, char *out, int cap);

/* The labels plot_draw draws: the ticks that fit, the axis names and the zN of points. */
typedef struct {
    short x, y;
    unsigned short colour;
    char text[PLOT_LABEL_SIZE];
} plot_label;

int plot_labels(const plot_view *v, const it_list *list, int w, int h, plot_label *out);

#ifdef PLOT_STATS
/* Integer work, counted so that the cost test can estimate it. */
extern long plot_stat_sqrt_steps, plot_stat_pixels;
#endif

#endif
