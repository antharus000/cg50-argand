/*
 * items: the list of points, loci and regions (SPEC sections 2, 5 and the Info
 * screen of section 6). No device headers, no malloc, no recursion.
 *
 * An editor keeps an it_draft: the raw text of every field, as typed. Then:
 *
 *     it_preview(&draft, text, sizeof text);        any time; blanks show as ?
 *     if (!it_validate(&draft, &item, &err))
 *         show(err.message), focus(err.field);
 *     else if (!it_list_add(&list, &item, &err))
 *         show(err.message);
 *
 * Fields have separate slots by name, so switching template keeps what matches.
 * The geometry a plot needs is in item.geom, computed once at validation.
 */
#ifndef ITEMS_H
#define ITEMS_H

#include "cplx.h"

#define IT_MAX_ITEMS 8
#define IT_FIELD_SIZE 40    /* typed text, with its NUL */
#define IT_PREVIEW_SIZE 340 /* room for any preview */
#define IT_INFO_SIZE 1024   /* room for any item's info */

typedef enum { IT_POINT, IT_CIRCLE, IT_ARG, IT_BISECT } it_type;

/* The Sign row's values. CIRCLE and BISECT use the first five, ARG all nine. */
typedef enum {
    IT_OP_EQ,
    IT_OP_LT,
    IT_OP_LE,
    IT_OP_GT,
    IT_OP_GE,
    IT_OP_R_LT_LT, /* alpha <  arg <  beta */
    IT_OP_R_LE_LT, /* alpha <= arg <  beta */
    IT_OP_R_LT_LE, /* alpha <  arg <= beta */
    IT_OP_R_LE_LE, /* alpha <= arg <= beta */
    IT_OP_COUNT
} it_op;

typedef enum {
    IT_F_NONE = -1,
    IT_F_Z = 0,
    IT_F_A,
    IT_F_B,
    IT_F_R,
    IT_F_THETA,
    IT_F_ALPHA,
    IT_F_BETA,
    IT_F_COUNT
} it_field;

typedef enum {
    IT_OK = 0,
    IT_ERR_EMPTY,
    IT_ERR_SYNTAX,
    IT_ERR_ZERO_DEN,
    IT_ERR_LIMIT,
    IT_ERR_TERMS,
    IT_ERR_NOT_REAL,
    IT_ERR_NEG_MOD,  /* the first eight match cx_code */
    IT_ERR_R_RANGE,  /* r <= 0 */
    IT_ERR_SAME,     /* a = b in a bisector */
    IT_ERR_ANGLE,    /* an inequality's angle is outside -pi to pi */
    IT_ERR_EMPTY_SET,/* such as arg(z-a) < -pi */
    IT_ERR_ORDER,    /* alpha >= beta */
    IT_ERR_FULL,     /* the list already has 8 items */
    IT_ERR_BAD_OP,   /* the sign does not belong to the template */
    IT_ERR_CLOSE     /* a and b differ, but too little for doubles to give the line */
} it_code;

typedef struct {
    it_code code;
    it_field field;      /* where to put the cursor; IT_F_NONE for a full list */
    const char *message; /* static text; the next error overwrites it */
} it_error;

typedef struct {
    it_type type;
    it_op op;
    int line_from_0; /* POINT only */
    char text[IT_F_COUNT][IT_FIELD_SIZE];
} it_draft;

/*
 * Numbers for drawing, all in world units and radians.
 *
 *   POINT:  x, y; line_from_0.
 *   CIRCLE: x, y (centre), r; region (else a curve); outside (else the disc); solid.
 *   ARG:    x, y (the vertex, always a hollow circle).
 *           Half-line (!region): angle1, with cos1 and sin1; solid = 1.
 *           Wedge (region): from angle1 to angle2, counter-clockwise, with cos and
 *           sin of each, and solid1 and solid2 for the edges. full means -pi to pi:
 *           shade everything and draw only edge 2, whose ray is also edge 1.
 *   BISECT: x, y (a), x2, y2 (b), mx, my (the midpoint); region; side_b (else the
 *           side of a); solid. The line is through (mx, my), perpendicular to b - a.
 */
typedef struct {
    double x, y, x2, y2, mx, my, r;
    double angle1, angle2, cos1, sin1, cos2, sin2;
    unsigned char region, outside, solid, solid1, solid2, full, side_b, line_from_0;
} it_geom;

typedef struct {
    it_draft draft;
    cx_num p, q;     /* z or a, then b */
    cx_exact radius; /* r */
    cx_angle t1, t2; /* the half-line's angle, normalised, or a wedge's two angles */
    it_geom geom;
} it_item;

typedef struct {
    it_item items[IT_MAX_ITEMS];
    int count;
} it_list;

void it_draft_clear(it_draft *d);

/* Which fields a template uses, in row order (Line from 0 and Sign are not fields). */
int it_fields_for(it_type type, it_op op, it_field out[3]);

int it_op_valid(it_type type, it_op op);

/* "a", "r", or the one-byte theta, alpha or beta. */
const char *it_field_name(it_field f);

/* Any text at all is safe; fields that are blank or do not parse show as ?. */
void it_preview(const it_draft *d, char *out, int cap);

int it_validate(const it_draft *d, it_item *out, it_error *err);

/* The item's text for the list: the same as its preview. */
void it_list_text(const it_item *item, char *out, int cap);

/* The Info lines, separated by '\n'. number is the item's 1-based list position. */
void it_info(const it_item *item, int number, char *out, int cap);

void it_list_clear(it_list *l);
int it_list_add(it_list *l, const it_item *item, it_error *err);
int it_list_set(it_list *l, int index, const it_item *item); /* 0-based */
int it_list_remove(it_list *l, int index);                   /* later items move up */

#endif
