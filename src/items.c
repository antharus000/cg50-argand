#include "items.h"
#include "bigint.h"
#include "mathx.h"
#include "rational.h"

static char g_msg[64];

static const char *const FIELD_NAMES[IT_F_COUNT] = {
    "z", "a", "b", "r", "\x83", "\x84", "\x85",
};

const char *it_field_name(it_field f)
{
    if (f < 0 || f >= IT_F_COUNT)
        return "";
    return FIELD_NAMES[f];
}

void it_draft_clear(it_draft *d)
{
    int i;
    d->type = IT_POINT;
    d->op = IT_OP_EQ;
    d->line_from_0 = 1;
    for (i = 0; i < IT_F_COUNT; i++)
        d->text[i][0] = '\0';
}

static int is_range_op(it_op op) { return op >= IT_OP_R_LT_LT && op <= IT_OP_R_LE_LE; }

int it_op_valid(it_type type, it_op op)
{
    if (op < 0 || op >= IT_OP_COUNT)
        return 0;
    if (type == IT_POINT)
        return op == IT_OP_EQ;
    if (type == IT_ARG)
        return 1;
    return !is_range_op(op);
}

int it_fields_for(it_type type, it_op op, it_field out[3])
{
    switch (type) {
    case IT_POINT:
        out[0] = IT_F_Z;
        return 1;
    case IT_CIRCLE:
        out[0] = IT_F_A;
        out[1] = IT_F_R;
        return 2;
    case IT_BISECT:
        out[0] = IT_F_A;
        out[1] = IT_F_B;
        return 2;
    default:
        out[0] = IT_F_A;
        if (is_range_op(op)) {
            out[1] = IT_F_ALPHA;
            out[2] = IT_F_BETA;
            return 3;
        }
        out[1] = IT_F_THETA;
        return 2;
    }
}

/* ---------- preview ---------- */

static void put_op(cx_buf *b, it_op op)
{
    switch (op) {
    case IT_OP_LT:
        cx_buf_str(b, " < ");
        break;
    case IT_OP_LE:
        cx_buf_str(b, " \x86 ");
        break;
    case IT_OP_GT:
        cx_buf_str(b, " > ");
        break;
    case IT_OP_GE:
        cx_buf_str(b, " \x87 ");
        break;
    default:
        cx_buf_str(b, " = ");
        break;
    }
}

static void put_range_op(cx_buf *b, int non_strict)
{
    cx_buf_str(b, non_strict ? " \x86 " : " < ");
}

/* |z-a|, or |z-?| when a is not a number yet. */
static void put_abs(cx_buf *b, const char *text, const char *name)
{
    cx_num a;
    cx_error err;
    cx_buf_str(b, "|z");
    if (cx_parse_complex(text, name, &a, &err))
        cx_put_after_z(b, &a);
    else
        cx_buf_str(b, "-?");
    cx_buf_ch(b, '|');
}

static void put_arg_of(cx_buf *b, const char *text, const char *name)
{
    cx_num a;
    cx_error err;
    if (cx_parse_complex(text, name, &a, &err)) {
        if (a.is_zero) {
            cx_buf_str(b, "arg z");
        } else {
            cx_buf_str(b, "arg(z");
            cx_put_after_z(b, &a);
            cx_buf_ch(b, ')');
        }
    } else {
        cx_buf_str(b, "arg(z-?)");
    }
}

static void put_angle_field(cx_buf *b, const char *text, const char *name, int normalise)
{
    cx_angle a;
    cx_error err;
    if (cx_parse_angle(text, name, &a, &err)) {
        if (normalise)
            cx_angle_normalise(&a);
        cx_put_angle(b, &a);
    } else {
        cx_buf_ch(b, '?');
    }
}

void it_preview(const it_draft *d, char *out, int cap)
{
    cx_buf b;
    cx_error err;

    if (cap < 3) {
        if (cap > 0)
            out[0] = '\0';
        return;
    }
    cx_buf_init(&b, out, cap);
    switch (d->type) {
    case IT_POINT: {
        cx_num z;
        cx_buf_str(&b, "z = ");
        if (cx_parse_complex(d->text[IT_F_Z], "z", &z, &err))
            cx_put_num(&b, &z);
        else
            cx_buf_ch(&b, '?');
        break;
    }
    case IT_CIRCLE: {
        cx_exact r;
        put_abs(&b, d->text[IT_F_A], "a");
        put_op(&b, d->op);
        if (cx_parse_real(d->text[IT_F_R], "r", &r, &err))
            cx_put_exact(&b, &r);
        else
            cx_buf_ch(&b, '?');
        break;
    }
    case IT_ARG:
        if (is_range_op(d->op)) {
            put_angle_field(&b, d->text[IT_F_ALPHA], FIELD_NAMES[IT_F_ALPHA], 0);
            put_range_op(&b, d->op == IT_OP_R_LE_LT || d->op == IT_OP_R_LE_LE);
            put_arg_of(&b, d->text[IT_F_A], "a");
            put_range_op(&b, d->op == IT_OP_R_LT_LE || d->op == IT_OP_R_LE_LE);
            put_angle_field(&b, d->text[IT_F_BETA], FIELD_NAMES[IT_F_BETA], 0);
        } else {
            put_arg_of(&b, d->text[IT_F_A], "a");
            put_op(&b, d->op);
            put_angle_field(&b, d->text[IT_F_THETA], FIELD_NAMES[IT_F_THETA], d->op == IT_OP_EQ);
        }
        break;
    default:
        put_abs(&b, d->text[IT_F_A], "a");
        put_op(&b, d->op);
        put_abs(&b, d->text[IT_F_B], "b");
        break;
    }
    cx_buf_finish(&b);
}

/* ---------- validation ---------- */

static int set_err(it_error *err, it_code code, it_field field, const char *message)
{
    err->code = code;
    err->field = field;
    err->message = message;
    return 0;
}

static int from_cx(it_error *err, const cx_error *e, it_field field)
{
    /* The cx codes and the first it codes are the same numbers by construction. */
    return set_err(err, (it_code)(int)e->code, field, e->message);
}

/* "<field name><suffix>" */
static int named_err(it_error *err, it_code code, it_field field, const char *suffix)
{
    cx_buf t;
    cx_buf_init(&t, g_msg, (int)sizeof g_msg);
    cx_buf_str(&t, FIELD_NAMES[field]);
    cx_buf_str(&t, suffix);
    cx_buf_finish(&t);
    return set_err(err, code, field, g_msg);
}

static void set_pi(cx_angle *a, int32_t n)
{
    a->is_pi = 1;
    a->n = n;
    a->d = 1;
    a->wraps = 0;
    a->value = (double)n * MX_PI;
}

static int parse_num_field(const it_draft *d, it_field f, cx_num *z, it_error *err)
{
    cx_error e;
    if (!cx_parse_complex(d->text[f], FIELD_NAMES[f], z, &e))
        return from_cx(err, &e, f);
    return 1;
}

static int parse_angle_field(const it_draft *d, it_field f, cx_angle *a, it_error *err)
{
    cx_error e;
    if (!cx_parse_angle(d->text[f], FIELD_NAMES[f], a, &e))
        return from_cx(err, &e, f);
    return 1;
}

/* -pi <= a <= pi, or an error naming the field. */
static int check_range(const cx_angle *a, it_field f, it_error *err)
{
    cx_angle lim;
    set_pi(&lim, -1);
    if (cx_angle_cmp(a, &lim) < 0)
        return named_err(err, IT_ERR_ANGLE, f, " must be from -\x82 to \x82");
    set_pi(&lim, 1);
    if (cx_angle_cmp(a, &lim) > 0)
        return named_err(err, IT_ERR_ANGLE, f, " must be from -\x82 to \x82");
    return 1;
}

static int is_minus_pi(const cx_angle *a) { return a->is_pi && a->n == -1 && a->d == 1; }
static int is_plus_pi(const cx_angle *a) { return a->is_pi && a->n == 1 && a->d == 1; }

static int validate_arg(const it_draft *d, it_item *it, it_error *err)
{
    it_geom *g = &it->geom;
    int incl1, incl2; /* each edge's operator allows equality */

    if (d->op == IT_OP_EQ) {
        if (!parse_angle_field(d, IT_F_THETA, &it->t1, err))
            return 0;
        cx_angle_normalise(&it->t1);
        g->angle1 = it->t1.value;
        cx_angle_sincos(&it->t1, &g->sin1, &g->cos1);
        g->region = 0;
        g->solid = 1;
        return 1;
    }
    if (is_range_op(d->op)) {
        if (!parse_angle_field(d, IT_F_ALPHA, &it->t1, err) ||
            !check_range(&it->t1, IT_F_ALPHA, err))
            return 0;
        if (!parse_angle_field(d, IT_F_BETA, &it->t2, err) ||
            !check_range(&it->t2, IT_F_BETA, err))
            return 0;
        if (cx_angle_cmp(&it->t1, &it->t2) >= 0)
            return set_err(err, IT_ERR_ORDER, IT_F_ALPHA, "\x84 must be less than \x85");
        incl1 = d->op == IT_OP_R_LE_LT || d->op == IT_OP_R_LE_LE;
        incl2 = d->op == IT_OP_R_LT_LE || d->op == IT_OP_R_LE_LE;
    } else {
        cx_angle th;
        if (!parse_angle_field(d, IT_F_THETA, &th, err) || !check_range(&th, IT_F_THETA, err))
            return 0;
        if (d->op == IT_OP_LT || d->op == IT_OP_LE) {
            /* The wedge from -pi to theta. */
            if (is_minus_pi(&th))
                return named_err(err, IT_ERR_EMPTY_SET, IT_F_THETA,
                                 " = -\x82 leaves nothing: no arg is below it");
            set_pi(&it->t1, -1);
            it->t2 = th;
            incl1 = 0;
            incl2 = d->op == IT_OP_LE;
        } else {
            /* The wedge from theta to pi; arg = pi itself is above any such theta. */
            /* > leaves nothing. >= leaves only the half-line, which is not a wedge
             * (SPEC needs alpha < beta), so it is refused and the message says why. */
            if (is_plus_pi(&th))
                return named_err(err, IT_ERR_EMPTY_SET, IT_F_THETA,
                                 d->op == IT_OP_GT ? " = \x82 leaves nothing: no arg is above it"
                                                   : " = \x82 is no wedge: use = for the half-line");
            it->t1 = th;
            set_pi(&it->t2, 1);
            incl1 = d->op == IT_OP_GE;
            incl2 = 1;
        }
    }
    g->region = 1;
    g->angle1 = it->t1.value;
    g->angle2 = it->t2.value;
    cx_angle_sincos(&it->t1, &g->sin1, &g->cos1);
    cx_angle_sincos(&it->t2, &g->sin2, &g->cos2);
    /* No principal arg equals -pi, so that edge is never included. */
    g->solid1 = (unsigned char)(incl1 && !is_minus_pi(&it->t1));
    g->solid2 = (unsigned char)incl2;
    g->full = (unsigned char)(is_minus_pi(&it->t1) && is_plus_pi(&it->t2));
    return 1;
}

/*
 * A bisector is drawn from doubles, whose rounding is about 1e-16 of each coordinate. Under
 * this fraction of the coordinates, that rounding could turn the line by a visible amount;
 * at it, by well under a pixel across the plot. A part that is exactly the same in a and b
 * has no error in its difference, however large it is.
 */
#define BISECT_MIN_RATIO 1e-12

static int part_same(const cx_exact *x, const cx_exact *y)
{
    return x->n == y->n && x->d == y->d && x->R == y->R;
}

static int too_close_to_draw(const cx_num *p, const cx_num *q)
{
    int rect = p->has_rect && q->has_rect;
    double dist = mx_fabs(q->re - p->re) + mx_fabs(q->im - p->im);
    double size = 0.0;

    if (!rect || !part_same(&p->xre, &q->xre))
        size += mx_fabs(p->re) + mx_fabs(q->re);
    if (!rect || !part_same(&p->xim, &q->xim))
        size += mx_fabs(p->im) + mx_fabs(q->im);
    return dist <= BISECT_MIN_RATIO * size;
}

static void geom_clear(it_geom *g)
{
    g->x = g->y = g->x2 = g->y2 = g->mx = g->my = g->r = 0.0;
    g->angle1 = g->angle2 = g->cos1 = g->sin1 = g->cos2 = g->sin2 = 0.0;
    g->region = g->outside = g->solid = g->solid1 = g->solid2 = 0;
    g->full = g->side_b = g->line_from_0 = 0;
}

int it_validate(const it_draft *d, it_item *it, it_error *err)
{
    it_geom *g = &it->geom;
    int strict = d->op == IT_OP_LT || d->op == IT_OP_GT;

    err->code = IT_OK;
    err->field = IT_F_NONE;
    err->message = "";
    if (!it_op_valid(d->type, d->op))
        return set_err(err, IT_ERR_BAD_OP, IT_F_NONE, "The sign does not fit this template");
    it->draft = *d;
    geom_clear(g);
    switch (d->type) {
    case IT_POINT:
        if (!parse_num_field(d, IT_F_Z, &it->p, err))
            return 0;
        g->x = it->p.re;
        g->y = it->p.im;
        g->line_from_0 = (unsigned char)(d->line_from_0 != 0);
        return 1;
    case IT_CIRCLE: {
        cx_error e;
        if (!parse_num_field(d, IT_F_A, &it->p, err))
            return 0;
        if (!cx_parse_real(d->text[IT_F_R], FIELD_NAMES[IT_F_R], &it->radius, &e))
            return from_cx(err, &e, IT_F_R);
        if (it->radius.n <= 0)
            return set_err(err, IT_ERR_R_RANGE, IT_F_R, "r must be positive");
        g->x = it->p.re;
        g->y = it->p.im;
        g->r = cx_exact_value(&it->radius);
        g->region = (unsigned char)(d->op != IT_OP_EQ);
        g->outside = (unsigned char)(d->op == IT_OP_GT || d->op == IT_OP_GE);
        g->solid = (unsigned char)!strict;
        return 1;
    }
    case IT_ARG:
        if (!parse_num_field(d, IT_F_A, &it->p, err))
            return 0;
        g->x = it->p.re;
        g->y = it->p.im;
        return validate_arg(d, it, err);
    default:
        if (!parse_num_field(d, IT_F_A, &it->p, err))
            return 0;
        if (!parse_num_field(d, IT_F_B, &it->q, err))
            return 0;
        if (cx_equal(&it->p, &it->q))
            return set_err(err, IT_ERR_SAME, IT_F_B, "a and b must be different");
        if (too_close_to_draw(&it->p, &it->q))
            return set_err(err, IT_ERR_CLOSE, IT_F_B, "a and b are too close to draw");
        g->x = it->p.re;
        g->y = it->p.im;
        g->x2 = it->q.re;
        g->y2 = it->q.im;
        g->mx = 0.5 * (g->x + g->x2);
        g->my = 0.5 * (g->y + g->y2);
        g->region = (unsigned char)(d->op != IT_OP_EQ);
        g->side_b = (unsigned char)(d->op == IT_OP_GT || d->op == IT_OP_GE);
        g->solid = (unsigned char)!strict;
        return 1;
    }
}

void it_list_text(const it_item *item, char *out, int cap)
{
    it_preview(&item->draft, out, cap);
}

/* ---------- info ---------- */

static void put_preview_line(cx_buf *b, const it_item *item)
{
    char text[IT_PREVIEW_SIZE];
    it_preview(&item->draft, text, (int)sizeof text);
    cx_buf_str(b, text);
    cx_buf_ch(b, '\n');
}

/* Append " = <decimal>" unless the exact text is itself that decimal. */
static void put_with_decimal(cx_buf *b, const char *exact, const char *decimal)
{
    const char *p = exact, *q = decimal;
    cx_buf_str(b, exact);
    while (*p != '\0' && *p == *q) {
        p++;
        q++;
    }
    if (*p != *q) {
        cx_buf_str(b, " = ");
        cx_buf_str(b, decimal);
    }
}

static void info_point(cx_buf *b, const it_item *item, int number)
{
    const cx_num *z = &item->p;
    char name[8], exact[CX_TEXT_SIZE], dec[CX_DEC_SIZE];
    cx_buf t;
    cx_exact m;

    cx_buf_init(&t, name, (int)sizeof name);
    cx_buf_ch(&t, 'z');
    cx_buf_ch(&t, '0' + number);
    cx_buf_finish(&t);

    cx_buf_str(b, name);
    cx_buf_str(b, " = ");
    cx_put_num(b, z);
    cx_buf_ch(b, '\n');
    if (!z->has_rect) {
        cx_buf_str(b, name);
        cx_buf_str(b, " = ");
        cx_put_decimal_rect(b, z);
        cx_buf_ch(b, '\n');
    }

    cx_buf_ch(b, '|');
    cx_buf_str(b, name);
    cx_buf_str(b, "| = ");
    if (cx_modulus(z, &m)) {
        cx_buf_init(&t, exact, (int)sizeof exact);
        cx_put_exact(&t, &m);
        cx_buf_finish(&t);
        cx_buf_init(&t, dec, (int)sizeof dec);
        cx_put_exact_dec(&t, &m);
        cx_buf_finish(&t);
        put_with_decimal(b, exact, dec);
    } else {
        cx_put_double(b, z->mod, 10);
    }
    cx_buf_ch(b, '\n');

    cx_buf_str(b, "arg ");
    cx_buf_str(b, name);
    if (z->is_zero) {
        cx_buf_str(b, " undefined");
    } else if (z->has_arg) {
        cx_angle a;
        a.is_pi = 1;
        a.n = z->arg_n;
        a.d = z->arg_d;
        a.wraps = 0;
        a.value = z->arg;
        cx_buf_str(b, " = ");
        cx_buf_init(&t, exact, (int)sizeof exact);
        cx_put_angle(&t, &a);
        cx_buf_finish(&t);
        cx_buf_init(&t, dec, (int)sizeof dec);
        cx_put_angle_dec(&t, &a);
        cx_buf_finish(&t);
        put_with_decimal(b, exact, dec);
    } else {
        cx_buf_str(b, " = ");
        if (z->is_polar)
            cx_put_angle(b, &z->theta); /* plain radians, exactly rounded */
        else
            cx_put_double(b, z->arg, 10);
    }
}

/* A polar number has a comma of its own, so it gets brackets among words, as in a preview. */
static void put_num_in_words(cx_buf *b, const cx_num *z)
{
    if (!z->has_rect)
        cx_buf_ch(b, '(');
    cx_put_num(b, z);
    if (!z->has_rect)
        cx_buf_ch(b, ')');
}

static void info_circle(cx_buf *b, const it_item *item)
{
    put_preview_line(b, item);
    cx_buf_str(b, "Centre ");
    put_num_in_words(b, &item->p);
    cx_buf_str(b, ", radius ");
    cx_put_exact(b, &item->radius);
    if (item->geom.region) {
        cx_buf_ch(b, '\n');
        cx_buf_str(b, item->geom.outside ? "Outside the circle" : "Inside the circle");
        cx_buf_str(b, item->geom.solid ? ", boundary included" : ", boundary excluded");
    }
}

static void info_arg(cx_buf *b, const it_item *item)
{
    put_preview_line(b, item);
    if (item->geom.region) {
        cx_buf_str(b, "Wedge from ");
        put_num_in_words(b, &item->p);
        cx_buf_str(b, ", angles ");
        cx_put_angle(b, &item->t1);
        cx_buf_str(b, " to ");
        cx_put_angle(b, &item->t2);
    } else {
        cx_buf_str(b, "Half-line from ");
        put_num_in_words(b, &item->p);
        cx_buf_str(b, ", angle ");
        cx_put_angle(b, &item->t1);
    }
    cx_buf_str(b, "\nVertex excluded");
}

static void put_bi(cx_buf *b, const bigint *v)
{
    char digits[BI_DEC_BUF];
    bi_to_dec(v, digits);
    cx_buf_str(b, digits);
}

static void put_rat_mag(cx_buf *b, const rat *v)
{
    put_bi(b, &v->n);
    if (!rat_is_int(v)) {
        cx_buf_ch(b, '/');
        put_bi(b, &v->d);
    }
}

static void set_rat(rat *out, const cx_exact *x)
{
    bi_set_i64(&out->n, x->n);
    bi_set_i64(&out->d, x->d);
}

/* q - p as k sqrt(R), or 0 if the two terms do not combine. */
static int part_diff(const cx_exact *p, const cx_exact *q, rat *k, int64_t *R)
{
    rat a, c;

    if (p->n == 0)
        *R = q->R;
    else if (q->n == 0 || p->R == q->R)
        *R = p->R;
    else
        return 0;
    set_rat(&a, p);
    set_rat(&c, q);
    rat_sub(k, &c, &a);
    if (rat_is_zero(k))
        *R = 1;
    return 1;
}

/* sum += k^2 R, which is rational. */
static void add_square(rat *sum, const cx_exact *x)
{
    rat t;
    bigint R;

    set_rat(&t, x);
    rat_mul(&t, &t, &t);
    bi_set_i64(&R, x->R);
    bi_mul(&t.n, &t.n, &R);
    rat_normalise(&t);
    rat_add(sum, sum, &t);
}

/* A rational's magnitude, or a signed one, to the 6 figures of a decimal equation. */
static void put_rat_6(cx_buf *b, const rat *v, int with_sign)
{
    double d = rat_to_double(v);
    cx_put_double(b, with_sign ? d : mx_fabs(d), 6);
}

/*
 * The decimal form of an exact equation. From the exact m and c, not the doubles of a and b:
 * with a and b close, the differences of those doubles lose all their digits.
 */
static void put_cartesian_exact_dec(cx_buf *b, int vertical, const rat *m, const rat *c)
{
    if (vertical) {
        cx_buf_str(b, "x = ");
        put_rat_6(b, c, 1);
        return;
    }
    cx_buf_str(b, "y = ");
    if (rat_is_zero(m)) {
        put_rat_6(b, c, 1);
        return;
    }
    if (!rat_is_int(m) || !bi_is_abs_one(&m->n))
        put_rat_6(b, m, 1);
    else if (rat_is_neg(m))
        cx_buf_ch(b, '-');
    cx_buf_ch(b, 'x');
    if (!rat_is_zero(c)) {
        cx_buf_str(b, rat_is_neg(c) ? " - " : " + ");
        put_rat_6(b, c, 0);
    }
}

/*
 * The line through the midpoint perpendicular to b - a, when its equation is rational, even
 * if a or b are not. From |z-a|^2 = |z-b|^2: 2 dx x + 2 dy y = n, with n = |b|^2 - |a|^2,
 * always rational. So y = m x + c with m = -dx/dy and c = n/(2 dy), or x = n/(2 dx) if dy = 0.
 * Too long to read as one row of the Info screen, it is written in decimals from those exact
 * values. Returns 0, having written nothing, if not rational or too large to carry.
 */
#define CARTESIAN_MAX_COLS 42

static int put_cartesian_exact(cx_buf *b, const cx_num *p, const cx_num *q)
{
    rat dx, dy, n, t, m, c;
    int64_t rx, ry;
    int ok = 1, start = b->len, was_cut = b->trunc;

    bi_overflow_clear();
    if (!part_diff(&p->xre, &q->xre, &dx, &rx) || !part_diff(&p->xim, &q->xim, &dy, &ry)) {
        bi_overflow_clear();
        return 0;
    }
    rat_set_i32(&n, 0, 1);
    add_square(&n, &q->xre);
    add_square(&n, &q->xim);
    rat_set_i32(&t, 0, 1);
    add_square(&t, &p->xre);
    add_square(&t, &p->xim);
    rat_sub(&n, &n, &t);
    if (rat_is_zero(&dy)) {
        if (rx != 1 && !rat_is_zero(&n))
            ok = 0;
        if (ok) {
            rat_add(&t, &dx, &dx);
            rat_div(&c, &n, &t);
            ok = !bi_overflowed();
        }
        if (ok) {
            cx_buf_str(b, "x = ");
            if (rat_is_neg(&c))
                cx_buf_ch(b, '-');
            put_rat_mag(b, &c);
        }
    } else {
        if ((rx != ry && !rat_is_zero(&dx)) || (ry != 1 && !rat_is_zero(&n)))
            ok = 0;
        if (ok) {
            rat_div(&m, &dx, &dy);
            if (!rat_is_zero(&m))
                m.n.neg = !m.n.neg;
            rat_add(&t, &dy, &dy);
            rat_div(&c, &n, &t);
            ok = !bi_overflowed();
        }
        if (ok) {
            cx_buf_str(b, "y = ");
            if (rat_is_zero(&m)) {
                if (rat_is_neg(&c))
                    cx_buf_ch(b, '-');
                put_rat_mag(b, &c);
            } else {
                if (rat_is_neg(&m))
                    cx_buf_ch(b, '-');
                if (!rat_is_int(&m)) {
                    cx_buf_ch(b, '(');
                    put_rat_mag(b, &m);
                    cx_buf_ch(b, ')');
                } else if (!bi_is_abs_one(&m.n)) {
                    put_bi(b, &m.n);
                }
                cx_buf_ch(b, 'x');
                if (!rat_is_zero(&c)) {
                    cx_buf_str(b, rat_is_neg(&c) ? " - " : " + ");
                    put_rat_mag(b, &c);
                }
            }
        }
    }
    bi_overflow_clear();
    if (ok && b->len - start > CARTESIAN_MAX_COLS) {
        b->len = start;
        b->trunc = was_cut;
        put_cartesian_exact_dec(b, rat_is_zero(&dy), &m, &c);
    }
    return ok;
}

/* The same with doubles, to 6 significant figures. */
static void put_cartesian_decimal(cx_buf *b, const it_geom *g)
{
    double dx = g->x2 - g->x, dy = g->y2 - g->y;
    double size = mx_fabs(dx) + mx_fabs(dy);

    if (mx_fabs(dy) <= 1e-13 * size) {
        cx_buf_str(b, "x = ");
        cx_put_double(b, g->mx, 6);
    } else if (mx_fabs(dx) <= 1e-13 * size) {
        cx_buf_str(b, "y = ");
        cx_put_double(b, g->my, 6);
    } else {
        double m = -dx / dy, pmx = m * g->mx, c = g->my - pmx;
        double diff1 = m - 1.0, diff2 = m + 1.0;
        double aa = g->x * g->x + g->y * g->y, bb = g->x2 * g->x2 + g->y2 * g->y2;
        cx_buf_str(b, "y = ");
        if (mx_fabs(diff2) <= 1e-13) {
            cx_buf_ch(b, '-');
        } else if (mx_fabs(diff1) > 1e-13) {
            if (m < 0.0)
                cx_buf_ch(b, '-');
            cx_put_double(b, mx_fabs(m), 6);
        }
        cx_buf_ch(b, 'x');
        /*
         * Below the first test c is rounding noise, and too small to matter at 6 figures.
         * The second covers a and b so close that the noise in m is large: c is
         * (|b|^2 - |a|^2) / (2 dy), so when the moduli agree to rounding the line passes
         * through the origin, however small dy is.
         */
        if (mx_fabs(c) > 1e-9 * (mx_fabs(g->my) + mx_fabs(pmx)) &&
            mx_fabs(bb - aa) > 4e-15 * (aa + bb)) {
            cx_buf_str(b, c < 0.0 ? " - " : " + ");
            cx_put_double(b, mx_fabs(c), 6);
        }
    }
}

static void info_bisect(cx_buf *b, const it_item *item)
{
    const cx_num *p = &item->p, *q = &item->q;

    put_preview_line(b, item);
    cx_buf_str(b, "Perpendicular bisector of a and b\nMidpoint ");
    cx_put_midpoint(b, p, q);
    cx_buf_ch(b, '\n');
    if (!p->has_rect || !q->has_rect || !put_cartesian_exact(b, p, q))
        put_cartesian_decimal(b, &item->geom);
    if (item->geom.region)
        cx_buf_str(b, item->geom.side_b ? "\nSide containing b" : "\nSide containing a");
}

void it_info(const it_item *item, int number, char *out, int cap)
{
    cx_buf b;

    if (cap < 3) {
        if (cap > 0)
            out[0] = '\0';
        return;
    }
    cx_buf_init(&b, out, cap);
    switch (item->draft.type) {
    case IT_POINT:
        info_point(&b, item, number);
        break;
    case IT_CIRCLE:
        info_circle(&b, item);
        break;
    case IT_ARG:
        info_arg(&b, item);
        break;
    default:
        info_bisect(&b, item);
        break;
    }
    cx_buf_finish(&b);
}

/* ---------- the list ---------- */

void it_list_clear(it_list *l) { l->count = 0; }

int it_list_add(it_list *l, const it_item *item, it_error *err)
{
    if (l->count >= IT_MAX_ITEMS)
        return set_err(err, IT_ERR_FULL, IT_F_NONE, "List is full (8 items)");
    l->items[l->count++] = *item;
    return 1;
}

int it_list_set(it_list *l, int index, const it_item *item)
{
    if (index < 0 || index >= l->count)
        return 0;
    l->items[index] = *item;
    return 1;
}

int it_list_remove(it_list *l, int index)
{
    int i;
    if (index < 0 || index >= l->count)
        return 0;
    for (i = index + 1; i < l->count; i++)
        l->items[i - 1] = l->items[i];
    l->count--;
    return 1;
}
