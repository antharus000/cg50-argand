/*
 * Model tests. Host only; this file may use the C library freely.
 *
 *   engine_test            run the unit tests and print a summary
 *   engine_test --batch    the CLI that tests/oracle.py drives (stdin to stdout)
 *
 * Inputs and expected strings below are UTF-8 for readability. The harness maps them
 * to and from the model's one-byte symbols.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/bigint.h"
#include "../src/cplx.h"
#include "../src/items.h"
#include "../src/mathx.h"
#include "../src/rational.h"

static int g_pass, g_fail;

/* ---------- UTF-8 <-> one-byte ---------- */

static const struct {
    int byte;
    const char *utf8;
} SYMBOLS[] = {
    {CX_CH_ROOT, "√"},  {CX_CH_DOT, "·"},   {CX_CH_PI, "π"}, {CX_CH_THETA, "θ"},
    {CX_CH_ALPHA, "α"}, {CX_CH_BETA, "β"}, {CX_CH_LE, "≤"}, {CX_CH_GE, "≥"},
};
#define NSYM ((int)(sizeof SYMBOLS / sizeof SYMBOLS[0]))

static char g_in[8][8192];
static int g_in_slot;

/* UTF-8 test text to model bytes. Several results stay alive at once. */
static const char *B(const char *s)
{
    char *out = g_in[g_in_slot];
    char *o = out;
    g_in_slot = (g_in_slot + 1) % 8;
    while (*s != '\0') {
        int i, hit = 0;
        for (i = 0; i < NSYM; i++) {
            size_t n = strlen(SYMBOLS[i].utf8);
            if (strncmp(s, SYMBOLS[i].utf8, n) == 0) {
                *o++ = (char)(unsigned char)SYMBOLS[i].byte;
                s += n;
                hit = 1;
                break;
            }
        }
        if (!hit)
            *o++ = *s++;
    }
    *o = '\0';
    return out;
}

static char g_u8[4][8192];
static int g_u8_slot;

static const char *U(const char *s)
{
    char *out = g_u8[g_u8_slot];
    char *o = out;
    g_u8_slot = (g_u8_slot + 1) % 4;
    for (; *s != '\0'; s++) {
        int c = (unsigned char)*s, i, hit = 0;
        for (i = 0; i < NSYM; i++) {
            if (SYMBOLS[i].byte == c) {
                strcpy(o, SYMBOLS[i].utf8);
                o += strlen(SYMBOLS[i].utf8);
                hit = 1;
                break;
            }
        }
        if (!hit)
            *o++ = *s;
    }
    *o = '\0';
    return out;
}

static void check_str(const char *what, const char *got, const char *want)
{
    const char *g = U(got);
    if (strcmp(g, want) == 0) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL %s\n  got : %s\n  want: %s\n", what, g, want);
    }
}

static void check_int(const char *what, long got, long want)
{
    if (got == want) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL %s: got %ld, want %ld\n", what, got, want);
    }
}

static void check_near(const char *what, double got, double want, double tol)
{
    if (fabs(got - want) <= tol) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL %s: got %.17g, want %.17g\n", what, got, want);
    }
}

/* ---------- number text ---------- */

static char t_list[512], t_re[64], t_im[64], t_mod[256], t_moddec[64], t_arg[64], t_argdec[64];

static void fill_num_text(const cx_num *z)
{
    cx_buf b;
    cx_exact m;

    cx_buf_init(&b, t_list, (int)sizeof t_list);
    cx_put_num(&b, z);
    cx_buf_finish(&b);

    cx_buf_init(&b, t_re, (int)sizeof t_re);
    if (z->has_rect)
        cx_put_exact(&b, &z->xre);
    else
        cx_put_double(&b, z->re, 10);
    cx_buf_finish(&b);

    cx_buf_init(&b, t_im, (int)sizeof t_im);
    if (z->has_rect)
        cx_put_exact(&b, &z->xim);
    else
        cx_put_double(&b, z->im, 10);
    cx_buf_finish(&b);

    t_mod[0] = '\0';
    cx_buf_init(&b, t_moddec, (int)sizeof t_moddec);
    if (cx_modulus(z, &m)) {
        cx_buf c;
        cx_buf_init(&c, t_mod, (int)sizeof t_mod);
        cx_put_exact(&c, &m);
        cx_buf_finish(&c);
        cx_put_exact_dec(&b, &m);
    } else {
        cx_put_double(&b, z->mod, 10);
    }
    cx_buf_finish(&b);

    t_arg[0] = '\0';
    cx_buf_init(&b, t_argdec, (int)sizeof t_argdec);
    if (z->is_zero) {
        cx_buf_str(&b, "undefined");
    } else if (z->has_arg) {
        cx_buf c;
        cx_angle a;
        a.is_pi = 1;
        a.n = z->arg_n;
        a.d = z->arg_d;
        a.wraps = 0;
        a.value = z->arg;
        cx_buf_init(&c, t_arg, (int)sizeof t_arg);
        cx_put_angle(&c, &a);
        cx_buf_finish(&c);
        cx_put_angle_dec(&b, &a);
    } else if (z->is_polar) {
        cx_put_angle(&b, &z->theta);
    } else {
        cx_put_double(&b, z->arg, 10);
    }
    cx_buf_finish(&b);
}

/* list form only */
static void Z(const char *in, const char *list)
{
    cx_num z;
    cx_error e;
    char name[128];
    snprintf(name, sizeof name, "z[%s]", in);
    if (!cx_parse_complex(B(in), "z", &z, &e)) {
        g_fail++;
        printf("FAIL %s: unexpected error: %s\n", name, U(e.message));
        return;
    }
    fill_num_text(&z);
    check_str(name, t_list, list);
}

/* everything: list, re, im, exact modulus, its decimal, exact arg, its decimal */
static void ZF(const char *in, const char *list, const char *re, const char *im,
               const char *mod, const char *moddec, const char *arg, const char *argdec)
{
    cx_num z;
    cx_error e;
    char name[128];
    snprintf(name, sizeof name, "z[%s]", in);
    if (!cx_parse_complex(B(in), "z", &z, &e)) {
        g_fail++;
        printf("FAIL %s: unexpected error: %s\n", name, U(e.message));
        return;
    }
    fill_num_text(&z);
    check_str(name, t_list, list);
    check_str(name, t_re, re);
    check_str(name, t_im, im);
    check_str(name, t_mod, mod);
    check_str(name, t_moddec, moddec);
    check_str(name, t_arg, arg);
    check_str(name, t_argdec, argdec);
}

static void ZERR(const char *in, cx_code code, const char *msg)
{
    cx_num z;
    cx_error e;
    char name[128];
    snprintf(name, sizeof name, "zerr[%s]", in);
    if (cx_parse_complex(B(in), "z", &z, &e)) {
        g_fail++;
        printf("FAIL %s: parsed, should be an error\n", name);
        return;
    }
    check_int(name, (long)e.code, (long)code);
    check_str(name, e.message, msg);
}

static void REAL(const char *in, const char *text, const char *dec)
{
    cx_exact x;
    cx_error e;
    cx_buf b;
    char out[128], name[128];
    snprintf(name, sizeof name, "r[%s]", in);
    if (!cx_parse_real(B(in), "r", &x, &e)) {
        g_fail++;
        printf("FAIL %s: unexpected error: %s\n", name, U(e.message));
        return;
    }
    cx_buf_init(&b, out, (int)sizeof out);
    cx_put_exact(&b, &x);
    cx_buf_finish(&b);
    check_str(name, out, text);
    cx_buf_init(&b, out, (int)sizeof out);
    cx_put_exact_dec(&b, &x);
    cx_buf_finish(&b);
    check_str(name, out, dec);
}

static void RERR(const char *in, cx_code code, const char *msg)
{
    cx_exact x;
    cx_error e;
    char name[128];
    snprintf(name, sizeof name, "rerr[%s]", in);
    if (cx_parse_real(B(in), "r", &x, &e)) {
        g_fail++;
        printf("FAIL %s: parsed, should be an error\n", name);
        return;
    }
    check_int(name, (long)e.code, (long)code);
    check_str(name, e.message, msg);
}

/* canon is before normalising, norm after */
static void ANG(const char *in, const char *canon, const char *norm)
{
    cx_angle a;
    cx_error e;
    cx_buf b;
    char out[128], name[128];
    snprintf(name, sizeof name, "angle[%s]", in);
    if (!cx_parse_angle(B(in), "\x83", &a, &e)) {
        g_fail++;
        printf("FAIL %s: unexpected error: %s\n", name, U(e.message));
        return;
    }
    cx_buf_init(&b, out, (int)sizeof out);
    cx_put_angle(&b, &a);
    cx_buf_finish(&b);
    check_str(name, out, canon);
    cx_angle_normalise(&a);
    cx_buf_init(&b, out, (int)sizeof out);
    cx_put_angle(&b, &a);
    cx_buf_finish(&b);
    check_str(name, out, norm);
}

static void AERR(const char *in, cx_code code, const char *msg)
{
    cx_angle a;
    cx_error e;
    char name[128];
    snprintf(name, sizeof name, "aerr[%s]", in);
    if (cx_parse_angle(B(in), "\x83", &a, &e)) {
        g_fail++;
        printf("FAIL %s: parsed, should be an error\n", name);
        return;
    }
    check_int(name, (long)e.code, (long)code);
    check_str(name, e.message, msg);
}

/* ---------- items ---------- */

static void field(it_draft *d, it_field f, const char *text)
{
    if (text != NULL) {
        strncpy(d->text[f], B(text), IT_FIELD_SIZE - 1);
        d->text[f][IT_FIELD_SIZE - 1] = '\0';
    }
}

static it_draft mk(it_type type, it_op op, const char *f0, const char *f1, const char *f2)
{
    it_draft d;
    it_field names[3];
    int n, i;
    const char *given[3];
    given[0] = f0;
    given[1] = f1;
    given[2] = f2;
    it_draft_clear(&d);
    d.type = type;
    d.op = op;
    n = it_fields_for(type, op, names);
    for (i = 0; i < n; i++)
        field(&d, names[i], given[i]);
    return d;
}

static void PRE(it_type type, it_op op, const char *f0, const char *f1, const char *f2,
                const char *want)
{
    it_draft d = mk(type, op, f0, f1, f2);
    char out[IT_PREVIEW_SIZE];
    it_preview(&d, out, (int)sizeof out);
    check_str(want, out, want);
}

static void INFO(int number, it_type type, it_op op, const char *f0, const char *f1,
                 const char *f2, const char *want)
{
    it_draft d = mk(type, op, f0, f1, f2);
    it_item it;
    it_error err;
    char out[IT_INFO_SIZE];
    if (!it_validate(&d, &it, &err)) {
        g_fail++;
        printf("FAIL info %s: validation error: %s\n", want, U(err.message));
        return;
    }
    it_info(&it, number, out, (int)sizeof out);
    check_str("info", out, want);
    it_list_text(&it, out, (int)sizeof out);
    {
        char pre[IT_PREVIEW_SIZE];
        it_preview(&d, pre, (int)sizeof pre);
        check_int("list text is the preview", strcmp(out, pre), 0);
    }
}

static void VERR(it_type type, it_op op, const char *f0, const char *f1, const char *f2,
                 it_code code, it_field f, const char *msg)
{
    it_draft d = mk(type, op, f0, f1, f2);
    it_item it;
    it_error err;
    if (it_validate(&d, &it, &err)) {
        g_fail++;
        printf("FAIL %s: validated, should be an error\n", msg);
        return;
    }
    check_int(msg, (long)err.code, (long)code);
    check_int(msg, (long)err.field, (long)f);
    check_str(msg, err.message, msg);
}

static it_geom GEOM(it_type type, it_op op, const char *f0, const char *f1, const char *f2)
{
    it_draft d = mk(type, op, f0, f1, f2);
    it_item it;
    it_error err;
    if (!it_validate(&d, &it, &err)) {
        g_fail++;
        printf("FAIL geom: validation error: %s\n", U(err.message));
        memset(&it.geom, 0, sizeof it.geom);
    }
    return it.geom;
}

/* ---------- number tests ---------- */

static void test_spec_numbers(void)
{
    /* SPEC section 3, every example. */
    Z("3+2i", "3+2i");
    Z("-i", "-i");
    Z("1/2-3/4i", "1/2-(3/4)i");
    Z("√2+√3i", "√2+(√3)i");
    Z("2√3i", "(2√3)i");
    Z("√3/2+i/2", "√3/2+(1/2)i");
    Z("0.25", "1/4");
    Z("3/4i", "(3/4)i");
    Z("3/4√2", "3√2/4");
    Z("2,π/3", "1+(√3)i");
    Z("√2,-3π/4", "-1-i");
    Z("5,0.927", "5,0.927");
    ZERR("1+√2", CX_ERR_TERMS, "z: each part must be one term");

    /* SPEC section 5, every compact format. */
    Z("i", "i");
    Z("3/4i", "(3/4)i");
    Z("√3/2i", "(√3/2)i");
    Z("2i", "2i");
    Z("2√3i", "(2√3)i");
    Z("0", "0");
    Z("2,π/5", "2,π/5");

    /* Readouts of SPEC section 6. */
    ZF("3+2i", "3+2i", "3", "2", "√13", "3.605551275", "", "0.5880026035");
    ZF("1+√3i", "1+(√3)i", "1", "√3", "2", "2", "π/3", "1.047197551");
    ZF("2,π/3", "1+(√3)i", "1", "√3", "2", "2", "π/3", "1.047197551");
    ZF("0", "0", "0", "0", "0", "0", "", "undefined");
    ZF("0,π/5", "0", "0", "0", "0", "0", "", "undefined");
    ZF("5,0.927", "5,0.927", "3.001180741", "3.999114172", "5", "5", "",
       "0.927");
}

static void test_quadrants(void)
{
    /* every quadrant and axis, by exact recognition */
    ZF("1", "1", "1", "0", "1", "1", "0", "0");
    ZF("5", "5", "5", "0", "5", "5", "0", "0");
    ZF("-5", "-5", "-5", "0", "5", "5", "π", "3.141592654");
    ZF("3i", "3i", "0", "3", "3", "3", "π/2", "1.570796327");
    ZF("-3i", "-3i", "0", "-3", "3", "3", "-π/2", "-1.570796327");
    ZF("1+i", "1+i", "1", "1", "√2", "1.414213562", "π/4", "0.7853981634");
    ZF("-1+i", "-1+i", "-1", "1", "√2", "1.414213562", "3π/4", "2.35619449");
    ZF("-1-i", "-1-i", "-1", "-1", "√2", "1.414213562", "-3π/4", "-2.35619449");
    ZF("1-i", "1-i", "1", "-1", "√2", "1.414213562", "-π/4", "-0.7853981634");
    ZF("√3+i", "√3+i", "√3", "1", "2", "2", "π/6", "0.5235987756");
    ZF("-√3+i", "-√3+i", "-√3", "1", "2", "2", "5π/6", "2.617993878");
    ZF("-√3-i", "-√3-i", "-√3", "-1", "2", "2", "-5π/6", "-2.617993878");
    ZF("√3-i", "√3-i", "√3", "-1", "2", "2", "-π/6", "-0.5235987756");
    ZF("1+√3i", "1+(√3)i", "1", "√3", "2", "2", "π/3", "1.047197551");
    ZF("-1+√3i", "-1+(√3)i", "-1", "√3", "2", "2", "2π/3", "2.094395102");
    ZF("-1-√3i", "-1-(√3)i", "-1", "-√3", "2", "2", "-2π/3", "-2.094395102");
    ZF("1-√3i", "1-(√3)i", "1", "-√3", "2", "2", "-π/3", "-1.047197551");

    /* non-multiples stay decimal in every quadrant */
    ZF("3+4i", "3+4i", "3", "4", "5", "5", "", "0.927295218");
    ZF("-3+4i", "-3+4i", "-3", "4", "5", "5", "", "2.214297436");
    ZF("-3-4i", "-3-4i", "-3", "-4", "5", "5", "", "-2.214297436");
    ZF("3-4i", "3-4i", "3", "-4", "5", "5", "", "-0.927295218");
    /* tan^2 = 2, 4, 1/2: rational but not special */
    ZF("1+√2i", "1+(√2)i", "1", "√2", "√3", "1.732050808", "", "0.9553166181");
    ZF("1+2i", "1+2i", "1", "2", "√5", "2.236067977", "", "1.107148718");
    ZF("√2+i", "√2+i", "√2", "1", "√3", "1.732050808", "", "0.6154797087");

    /* special ratios with fractions and matching surds */
    Z("1/2+1/2i", "1/2+(1/2)i");
    ZF("√2/2+√6/2i", "√2/2+(√6/2)i", "√2/2", "√6/2", "√2", "1.414213562", "π/3", "1.047197551");
    ZF("√6+√2i", "√6+(√2)i", "√6", "√2", "2√2", "2.828427125", "π/6", "0.5235987756");
    ZF("√2+√2i", "√2+(√2)i", "√2", "√2", "2", "2", "π/4", "0.7853981634");
    ZF("√2-√6i", "√2-(√6)i", "√2", "-√6", "2√2", "2.828427125", "-π/3", "-1.047197551");
}

static void test_moduli(void)
{
    /* simplification */
    ZF("4√2", "4√2", "4√2", "0", "4√2", "5.656854249", "0", "0");
    ZF("√8", "2√2", "2√2", "0", "2√2", "2.828427125", "0", "0");
    ZF("√0", "0", "0", "0", "0", "0", "", "undefined");
    ZF("√1", "1", "1", "0", "1", "1", "0", "0");
    Z("√4", "2");
    Z("√12", "2√3");
    Z("√72", "6√2");
    Z("3√8", "6√2");
    Z("√8/2", "√2");
    Z("√8/4", "√2/2");
    Z("√1000000000", "10000√10");
    Z("√999999937", "√999999937"); /* a prime */
    Z("√999950884", "31622"); /* 31622^2 */
    Z("-√8", "-2√2");
    Z("0√5", "0");
    Z("√0i", "0");
    Z("0i", "0");
    Z("0+0i", "0");
    Z("-0", "0");
    Z("-0+0i", "0");
    Z("0+2i", "2i");
    Z("3+0i", "3");
    Z("0.0", "0");

    /* Sums under the root */
    ZF("1+i", "1+i", "1", "1", "√2", "1.414213562", "π/4", "0.7853981634");
    ZF("1/2+1/2i", "1/2+(1/2)i", "1/2", "1/2", "√2/2", "0.7071067812", "π/4", "0.7853981634");
    ZF("1/2+√3/2i", "1/2+(√3/2)i", "1/2", "√3/2", "1", "1", "π/3", "1.047197551");
    ZF("√2+√7i", "√2+(√7)i", "√2", "√7", "3", "3", "", "1.079913649");
    ZF("1/3+1/4i", "1/3+(1/4)i", "1/3", "1/4", "5/12", "0.4166666667", "", "0.6435011088");
    ZF("1/2+i", "1/2+i", "1/2", "1", "√5/2", "1.118033989", "", "1.107148718");
    ZF("√2/3+i/3", "√2/3+(1/3)i", "√2/3", "1/3", "√3/3", "0.5773502692", "", "0.6154797087");
    ZF("1000000000+1000000000i", "1000000000+1000000000i", "1000000000", "1000000000",
       "1000000000√2", "1414213562", "π/4", "0.7853981634");
    /* A prime-ish sum too large to rule out a large square factor: decimal modulus. */
    ZF("999999999+1000000000i", "999999999+1000000000i", "999999999", "1000000000", "",
       "1414213562", "", "0.7853981639");
    /* As large, but small factors bring what is left within reach of the test. */
    ZF("999999937+999999929i", "999999937+999999929i", "999999937", "999999929",
       "√1999999732000009010", "1414213468", "", "0.7853981594");
    /* Large, but the sum is a perfect square. */
    ZF("600000000+800000000i", "600000000+800000000i", "600000000", "800000000", "1000000000",
       "1000000000", "", "0.927295218");
}

static void test_special_angles(void)
{
    /* Table for r = 2, with what each principal angle must give. */
    static const struct {
        const char *theta;
        const char *list;
        const char *arg;
    } T[] = {
        {"0", "2", "0"},
        {"π", "-2", "π"},
        {"π/2", "2i", "π/2"},
        {"-π/2", "-2i", "-π/2"},
        {"π/3", "1+(√3)i", "π/3"},
        {"2π/3", "-1+(√3)i", "2π/3"},
        {"-π/3", "1-(√3)i", "-π/3"},
        {"-2π/3", "-1-(√3)i", "-2π/3"},
        {"π/4", "√2+(√2)i", "π/4"},
        {"3π/4", "-√2+(√2)i", "3π/4"},
        {"-π/4", "√2-(√2)i", "-π/4"},
        {"-3π/4", "-√2-(√2)i", "-3π/4"},
        {"π/6", "√3+i", "π/6"},
        {"5π/6", "-√3+i", "5π/6"},
        {"-π/6", "√3-i", "-π/6"},
        {"-5π/6", "-√3-i", "-5π/6"},
    };
    /* The same angles written beyond plus and minus pi. */
    static const struct {
        const char *theta;
        const char *list;
        const char *arg;
    } W[] = {
        {"2π", "2", "0"},
        {"-2π", "2", "0"},
        {"3π", "-2", "π"},
        {"-π", "-2", "π"},
        {"-3π", "-2", "π"},
        {"5π/2", "2i", "π/2"},
        {"-3π/2", "2i", "π/2"},
        {"3π/2", "-2i", "-π/2"},
        {"7π/3", "1+(√3)i", "π/3"},
        {"-5π/3", "1+(√3)i", "π/3"},
        {"5π/3", "1-(√3)i", "-π/3"},
        {"8π/3", "-1+(√3)i", "2π/3"},
        {"4π/3", "-1-(√3)i", "-2π/3"},
        {"9π/4", "√2+(√2)i", "π/4"},
        {"-7π/4", "√2+(√2)i", "π/4"},
        {"5π/4", "-√2-(√2)i", "-3π/4"},
        {"7π/4", "√2-(√2)i", "-π/4"},
        {"-5π/4", "-√2+(√2)i", "3π/4"},
        {"13π/6", "√3+i", "π/6"},
        {"-11π/6", "√3+i", "π/6"},
        {"7π/6", "-√3-i", "-5π/6"},
        {"-7π/6", "-√3+i", "5π/6"},
        {"11π/6", "√3-i", "-π/6"},
        {"1001π", "-2", "π"},
    };
    int i;
    char in[64];
    for (i = 0; i < (int)(sizeof T / sizeof T[0]); i++) {
        cx_num z;
        cx_error e;
        snprintf(in, sizeof in, "2,%s", T[i].theta);
        Z(in, T[i].list);
        if (cx_parse_complex(B(in), "z", &z, &e)) {
            fill_num_text(&z);
            check_str(in, t_arg, T[i].arg);
            check_str(in, t_mod, "2");
        }
    }
    for (i = 0; i < (int)(sizeof W / sizeof W[0]); i++) {
        cx_num z;
        cx_error e;
        snprintf(in, sizeof in, "2,%s", W[i].theta);
        Z(in, W[i].list);
        if (cx_parse_complex(B(in), "z", &z, &e)) {
            fill_num_text(&z);
            check_str(in, t_arg, W[i].arg);
        }
    }

    /* r with a surd. */
    Z("√2,π/4", "1+i");
    Z("√2,3π/4", "-1+i");
    Z("√3,π/6", "3/2+(√3/2)i");
    Z("√3,π/3", "√3/2+(3/2)i");
    Z("√6,π/4", "√3+(√3)i");
    Z("√2,π/6", "√6/2+(√2/2)i");
    Z("√2,π/3", "√2/2+(√6/2)i");
    Z("√2,π/2", "(√2)i");
    Z("√2,π", "-√2");
    Z("1/2,π/3", "1/4+(√3/4)i");
    Z("1/3,π/4", "√2/6+(√2/6)i");
    Z("3√2,π/4", "3+3i");

    /* Denominators outside the table: decimals, with exact modulus and arg. */
    ZF("2,π/5", "2,π/5", "1.618033989", "1.175570505", "2", "2", "π/5", "0.6283185307");
    ZF("2,2π/5", "2,2π/5", "0.6180339887", "1.902113033", "2", "2", "2π/5", "1.256637061");
    ZF("2,π/12", "2,π/12", "1.931851653", "0.5176380902", "2", "2", "π/12", "0.2617993878");
    ZF("2,5π/12", "2,5π/12", "0.5176380902", "1.931851653", "2", "2", "5π/12", "1.308996939");
    ZF("2,-7π/12", "2,-7π/12", "-0.5176380902", "-1.931851653", "2", "2", "-7π/12",
       "-1.832595715");
    ZF("√2,π/8", "√2,π/8", "1.306562965", "0.5411961001", "√2", "1.414213562", "π/8",
       "0.3926990817");
    ZF("2,11π/5", "2,π/5", "1.618033989", "1.175570505", "2", "2", "π/5", "0.6283185307");
    /* Reduced first: this denominator is really 3. */
    Z("2,2π/6", "1+(√3)i");
    Z("2,4π/12", "1+(√3)i");
    Z("2,0.5π", "2i");
    Z("2,2/3π", "-1+(√3)i");

    /* Plain radians: exact modulus only. */
    ZF("√2,1", "√2,1", "0.7641028487", "1.190019679", "√2", "1.414213562", "", "1");
    ZF("2,7", "2,0.7168146928", "1.507804509", "1.313973197", "2", "2", "", "0.7168146928");
    ZF("2,-7", "2,-0.7168146928", "1.507804509", "-1.313973197", "2", "2", "", "-0.7168146928");
    /* just past pi and just short of it */
    ZF("1,3.2", "1,-3.083185307", "-0.9982947758", "-0.05837414343", "1", "1", "",
       "-3.083185307");
    ZF("1,3.1", "1,3.1", "-0.9991351503", "0.04158066243", "1", "1", "", "3.1");
    /* A plain 0 counts as a multiple of pi. */
    Z("5,0", "5");
    Z("5,0.0", "5");
    Z("5,0π", "5");
}

static void test_parse_forms(void)
{
    /* each grammar position of i, sqrt and the denominator */
    Z("3", "3");
    Z("+3", "3");
    Z("-3", "-3");
    Z("3.", "3");
    Z(".5", "1/2");
    Z("0.5", "1/2");
    Z("1.50", "3/2");
    Z("2/4", "1/2");
    Z("1/0.5", "2");
    Z("0.5/0.25", "2");
    Z("1/2/3", "1/6");
    Z("i", "i");
    Z("+i", "i");
    Z("2i", "2i");
    Z("-2i", "-2i");
    Z("1/2i", "(1/2)i");
    Z("i/2", "(1/2)i");
    Z("-i/2", "-(1/2)i");
    Z("3i/4", "(3/4)i");
    Z("3/4i", "(3/4)i");
    Z("1/2/3i", "(1/6)i");
    Z("1/2i/3", "(1/6)i");
    Z("0.5i", "(1/2)i");
    Z("√3", "√3");
    Z("2√3", "2√3");
    Z("√3/2", "√3/2");
    Z("3√2/4", "3√2/4");
    Z("3/4√2", "3√2/4");
    Z("3/4√2/5", "3√2/20");
    Z("0.5√2", "√2/2");
    Z("√3i", "(√3)i");
    Z("i√3", "(√3)i");
    Z("2i√3", "(2√3)i");
    Z("2√3i", "(2√3)i");
    Z("√3i/2", "(√3/2)i");
    Z("√3/2i", "(√3/2)i");
    Z("i√3/2", "(√3/2)i");
    Z("2√3/4i", "(√3/2)i");
    Z("-√3/2i", "-(√3/2)i");
    Z("3/4√2i", "(3√2/4)i");
    Z("1+i", "1+i");
    Z("i+1", "1+i");
    Z("2i+3", "3+2i");
    Z("2i-3", "-3+2i");
    Z("-2i-3", "-3-2i");
    Z("+1+i", "1+i");
    Z("√2-√3i", "√2-(√3)i");
    Z("√3i-√2", "-√2+(√3)i");
    Z("1/2-3/4i", "1/2-(3/4)i");
    Z("-1/2-3/4i", "-1/2-(3/4)i");
    Z("0.5+0.25i", "1/2+(1/4)i");
    Z("1000000000", "1000000000");
    Z("1/1000000000", "1/1000000000");
    Z("2000000000/2", "1000000000");
    Z("0.000000001", "1/1000000000");
    Z("1000000000√1000000000", "10000000000000√10");
    /* polar */
    Z("2,π", "-2");
    Z("+2,π", "-2");
    Z("2,+π", "-2");
    Z("2,-π", "-2");
    Z("2/1,π/2", "2i");
    Z("1/2,π", "-1/2");
    Z("√8,π/2", "(2√2)i");
    Z("0.5,π", "-1/2");
    Z("-0,π/5", "0");

    ANG("π", "π", "π");
    ANG("-π", "-π", "π");
    ANG("+π", "π", "π");
    ANG("π/3", "π/3", "π/3");
    ANG("-3π/4", "-3π/4", "-3π/4");
    ANG("2/3π", "2π/3", "2π/3");
    ANG("-2/3π", "-2π/3", "-2π/3");
    ANG("0.5π", "π/2", "π/2");
    ANG(".5π", "π/2", "π/2");
    ANG("2/3π/5", "2π/15", "2π/15");
    ANG("2π/4", "π/2", "π/2");
    ANG("3π", "3π", "π");
    ANG("-3π", "-3π", "π");
    ANG("4π", "4π", "0");
    ANG("0π", "0", "0");
    ANG("0", "0", "0");
    ANG("-0", "0", "0");
    ANG("0.927", "0.927", "0.927");
    ANG("-0.927", "-0.927", "-0.927");
    ANG("1/2", "0.5", "0.5");
    ANG("1/3", "0.3333333333", "0.3333333333");
    ANG("1/2/2", "0.25", "0.25");
    ANG("3", "3", "3");
    ANG("4", "4", "-2.283185307");
    ANG("-4", "-4", "2.283185307");
    ANG("7", "7", "0.7168146928");
    /* Close to 2pi: only exact reduction gets all ten figures. */
    ANG("6.28318531", "6.28318531", "2.820413523E-09");
    ANG("1000000000", "1000000000", "0.5773954235");

    REAL("3", "3", "3");
    REAL("√2", "√2", "1.414213562");
    REAL("3√2/2", "3√2/2", "2.121320344");
    REAL("1/2", "1/2", "0.5");
    REAL("0.1", "1/10", "0.1");
    REAL("-2", "-2", "-2");
    REAL("√8", "2√2", "2.828427125");
    REAL("1/3", "1/3", "0.3333333333");
}

static void test_malformed(void)
{
    static const char *const BAD[] = {
        "+", "-", "++1", "--1", "+-1", "1+", "1-", "1++i", "1+-i", "1--i", ".", "..", "1.2.3",
        "1..2", "/", "/2", "1/", "1/+2", "1/-2", "1//2", "1/2/", "1/2/3/4", "√", "2√", "√√2",
        "√-2", "√2.5", "√.5", "√i", "2√/2", "√2√3", "ii", "i2", "2i2", "2ii", "i√", "i√3i",
        "√3ii", "√3i/2i", "1/i", "i/i", "i/", "2i/", "√3/2/3", "√3/√2", "1 ", " 1", "1 + i", "1+ i",
        "x", "e", "1e5", "1E5", "π", "2π", "π/2", "(1)", "(3/4)i", "1+(3/4)i", "1i+", "1,2,3", ",", ",1",
        "1,", "+,1", "1,+", "1,π/", "1,/2", "1,π2", "1,2π3", "1,ππ", "1,√2", "1,√2π", "1,i", "1,1+1",
        "1,π+1", "1,3/π", "1,(π)", "*", "1*2", "^", "\x01", "\x88", "\xff",
    };
    int i;
    for (i = 0; i < (int)(sizeof BAD / sizeof BAD[0]); i++)
        ZERR(BAD[i], CX_ERR_SYNTAX, "z is not a valid number");

    ZERR("", CX_ERR_EMPTY, "z is empty");

    /* two reals, two imaginaries, more than two terms */
    ZERR("1+√2", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("1+2", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("1-2", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("i+i", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("2i-3i", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("1+2+3i", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("1+i+1", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("1+2i+3i", CX_ERR_TERMS, "z: each part must be one term");
    ZERR("1+√2,π", CX_ERR_TERMS, "z: each part must be one term");
    /* syntax of any term wins over the count */
    ZERR("1+2+", CX_ERR_SYNTAX, "z is not a valid number");
    ZERR("1+2+x", CX_ERR_SYNTAX, "z is not a valid number");

    /* zero denominators */
    ZERR("1/0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("1/0.0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("1/2/0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("√3/0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("i/0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("0/0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("1+2/0i", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("√0/0", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("1/0,π", CX_ERR_ZERO_DEN, "z has a zero denominator");
    ZERR("1,π/0", CX_ERR_ZERO_DEN, "z has a zero denominator");

    /* limits and overflow */
    ZERR("1000000001", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("-1000000001", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1/1000000001", CX_ERR_LIMIT, "z has a denominator over 10^9");
    ZERR("0.0000000001", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    ZERR("0.3333333333", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    /* A small decimal whose numerator is over the limit is not "too large". */
    ZERR("3.141592654", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    ZERR("-3.141592654", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    ZERR("3.141592654i", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    ZERR("2,7.283185307", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    ZERR("3.141592654,1", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    ZERR("3.141592654/2", CX_ERR_LIMIT,
         "z has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    /* Over the limit as a value: still too large, with a decimal point or not. */
    ZERR("1000000000.5", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1000000001.25", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1000000001.0", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("2000000000/3", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    /* At the limit, and just within it. */
    Z("1000000000.0", "1000000000");
    Z("3.14", "157/50");
    ZERR("1000000001i", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1+1000000001i", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("√1000000001", CX_ERR_LIMIT, "z has a root over 10^9");
    /* values that would wrap a 32-bit number back into range */
    ZERR("√4294967296", CX_ERR_LIMIT, "z has a root over 10^9");
    ZERR("√4294967300", CX_ERR_LIMIT, "z has a root over 10^9");
    ZERR("√8589934596", CX_ERR_LIMIT, "z has a root over 10^9");
    ZERR("4294967300", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("18446744073709551620", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1/4294967296", CX_ERR_LIMIT, "z has a denominator over 10^9");
    Z("√0000000002", "√2");
    Z("0000000000000000000005", "5");
    /* k does not fit in 62 bits */
    ZERR("1000000000√1000000000/0.000000001", CX_ERR_LIMIT, "z is too large");
    ZERR("1/1000000000/1000000000/1", CX_ERR_SYNTAX, "z is not a valid number");
    Z("1/1000000000/1000000000", "1/1000000000000000000");
    ZERR("1/1000000000/0.000000001/2", CX_ERR_SYNTAX, "z is not a valid number");

    /* very long digit strings set the overflow flag, not a wrong value */
    {
        static char big[1400];
        memset(big, '9', 1300);
        big[1300] = '\0';
        ZERR(big, CX_ERR_LIMIT, "z is too large (limit 10^9)");
        big[0] = '.';
        ZERR(big, CX_ERR_LIMIT, "z is too large (limit 10^9)");
        big[0] = '1';
        big[1] = '/';
        ZERR(big, CX_ERR_LIMIT, "z is too large (limit 10^9)");
        big[0] = '\x80';
        big[1] = '9';
        {
            cx_num z;
            cx_error e;
            check_int("huge root", cx_parse_complex(big, "z", &z, &e), 0);
            check_int("huge root code", (long)e.code, (long)CX_ERR_LIMIT);
        }
    }

    /* polar */
    ZERR("-1,π", CX_ERR_NEG_MOD, "z: the modulus must not be negative");
    ZERR("-√2,π/3", CX_ERR_NEG_MOD, "z: the modulus must not be negative");
    ZERR("-1/2,0.5", CX_ERR_NEG_MOD, "z: the modulus must not be negative");
    ZERR("i,π", CX_ERR_NOT_REAL, "z: the modulus must be real");
    ZERR("2i,π", CX_ERR_NOT_REAL, "z: the modulus must be real");
    ZERR("1000000001,π", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1,1000000001", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1,1000000001π", CX_ERR_LIMIT, "z is too large (limit 10^9)");
    ZERR("1,π/1000000001", CX_ERR_LIMIT, "z is too large (limit 10^9)");

    /* angles */
    AERR("", CX_ERR_EMPTY, "θ is empty");
    {
        static const char *const BADA[] = {
            "+", "-", ".", "√2", "2√3", "2√3π", "π√2", "i", "π/", "/π", "/2", "2/", "3/π", "ππ", "π2",
            "2π3", "π/π", "π/2/3", "1/2/3/4", "1+1", "π+1", "1+π", "1-π", "--π", "π-", "1,2",
            "1/-2", "π/-2", "x", " ", "(π)", "π/√2", "1i",
        };
        for (i = 0; i < (int)(sizeof BADA / sizeof BADA[0]); i++)
            AERR(BADA[i], CX_ERR_SYNTAX, "θ is not a valid angle");
    }
    AERR("π/0", CX_ERR_ZERO_DEN, "θ has a zero denominator");
    AERR("1/0", CX_ERR_ZERO_DEN, "θ has a zero denominator");
    AERR("1/0π", CX_ERR_ZERO_DEN, "θ has a zero denominator");
    AERR("1.047197551", CX_ERR_LIMIT,
         "θ has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    AERR("3.141592653", CX_ERR_LIMIT,
         "θ has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    AERR("3.141592654π", CX_ERR_LIMIT,
         "θ has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    AERR("1000000000.5", CX_ERR_LIMIT, "θ is too large (limit 10^9)");
    AERR("1000000001", CX_ERR_LIMIT, "θ is too large (limit 10^9)");
    AERR("1000000001π", CX_ERR_LIMIT, "θ is too large (limit 10^9)");
    AERR("π/1000000001", CX_ERR_LIMIT, "θ is too large (limit 10^9)");
    AERR("0.0000000001", CX_ERR_LIMIT,
         "θ has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
    AERR("1/1000000000/2", CX_ERR_LIMIT, "θ is too large (limit 10^9)");
    ANG("1/1000000000π/1", "π/1000000000", "π/1000000000");

    /* real fields */
    RERR("", CX_ERR_EMPTY, "r is empty");
    RERR("i", CX_ERR_NOT_REAL, "r must be a real number");
    RERR("2i", CX_ERR_NOT_REAL, "r must be a real number");
    RERR("√2i", CX_ERR_NOT_REAL, "r must be a real number");
    RERR("1+√2", CX_ERR_TERMS, "r: each part must be one term");
    RERR("1+i", CX_ERR_TERMS, "r: each part must be one term");
    RERR("1-1", CX_ERR_TERMS, "r: each part must be one term");
    RERR("1+x", CX_ERR_SYNTAX, "r is not a valid number");
    RERR("2,π", CX_ERR_SYNTAX, "r is not a valid number");
    RERR("π", CX_ERR_SYNTAX, "r is not a valid number");
    RERR("1/0", CX_ERR_ZERO_DEN, "r has a zero denominator");
    RERR("1000000001", CX_ERR_LIMIT, "r is too large (limit 10^9)");
    RERR("3.141592654", CX_ERR_LIMIT,
         "r has too many decimal places (limit 10^9). Type a fraction, e.g. 1/3");
}

static void test_angle_compare(void)
{
    cx_angle a, b;
    cx_error e;
    static const struct {
        const char *x, *y;
        int want;
    } T[] = {
        {"π/3", "π/2", -1},
        {"π/2", "π/3", 1},
        {"2π/4", "π/2", 0},
        {"-π", "π", -1},
        {"1", "π/2", -1},
        {"2", "π/2", 1},
        {"π/2", "2", -1},
        {"0", "0π", 0},
        {"0", "π", -1},
        {"-1", "0", -1},
        {"-1", "π", -1},
        {"1", "-π", 1},
        {"3.14159265", "π", -1},
        {"3.14159266", "π", 1},
        {"-3.14159266", "-π", -1},
        /* Convergents of pi, closer than a double can tell. Checked with 80 digits. */
        {"411557987/131002976", "π", 1},
        {"-411557987/131002976", "-π", -1},
        {"165707065/52746197", "π", 1},
        {"245850922/78256779", "π", -1},
        {"-245850922/78256779", "-π", 1},
        {"80143857/25510582", "π", -1},
        {"1/3", "2/6", 0},
        {"1/3", "0.3", 1},
    };
    int i;
    for (i = 0; i < (int)(sizeof T / sizeof T[0]); i++) {
        int c;
        cx_parse_angle(B(T[i].x), "x", &a, &e);
        cx_parse_angle(B(T[i].y), "y", &b, &e);
        c = cx_angle_cmp(&a, &b);
        c = c < 0 ? -1 : (c > 0 ? 1 : 0);
        check_int(T[i].x, c, T[i].want);
    }
    /* so a plain rational above pi by 2e-17 is refused, one below by 8e-17 is accepted */
    VERR(IT_ARG, IT_OP_LT, "1", "411557987/131002976", NULL, IT_ERR_ANGLE, IT_F_THETA,
         "θ must be from -π to π");
    PRE(IT_ARG, IT_OP_LT, "1", "245850922/78256779", NULL, "arg(z-1) < 3.141592654");
    {
        it_geom g = GEOM(IT_ARG, IT_OP_LT, "1", "245850922/78256779", NULL);
        check_int("just below pi is not the full wedge", g.full, 0);
    }
}

/* ---------- item tests ---------- */

static void test_previews(void)
{
    /* SPEC section 5, verbatim. */
    PRE(IT_POINT, IT_OP_EQ, "3+2i", NULL, NULL, "z = 3+2i");
    PRE(IT_CIRCLE, IT_OP_LE, "1+2i", "3", NULL, "|z-(1+2i)| ≤ 3");
    PRE(IT_CIRCLE, IT_OP_EQ, "3", "2", NULL, "|z-3| = 2");
    PRE(IT_CIRCLE, IT_OP_LT, "-2i", "1", NULL, "|z+2i| < 1");
    PRE(IT_CIRCLE, IT_OP_GE, "0", "4", NULL, "|z| ≥ 4");
    PRE(IT_ARG, IT_OP_EQ, "1", "π/3", NULL, "arg(z-1) = π/3");
    PRE(IT_ARG, IT_OP_R_LT_LE, "1", "-π/4", "π/2", "-π/4 < arg(z-1) ≤ π/2");
    PRE(IT_ARG, IT_OP_LT, "0", "2", NULL, "arg z < 2");
    PRE(IT_BISECT, IT_OP_EQ, "1", "-i", NULL, "|z-1| = |z+i|");
    PRE(IT_BISECT, IT_OP_EQ, "0", "2", NULL, "|z| = |z-2|");

    /* every sign rule for the centre */
    PRE(IT_CIRCLE, IT_OP_EQ, "-3", "1", NULL, "|z+3| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "i", "1", NULL, "|z-i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "-i", "1", NULL, "|z+i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "2i", "1", NULL, "|z-2i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "√2", "1", NULL, "|z-√2| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "-√2", "1", NULL, "|z+√2| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "1/2", "1", NULL, "|z-1/2| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "-1/2", "1", NULL, "|z+1/2| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "3/4i", "1", NULL, "|z-(3/4)i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "-3/4i", "1", NULL, "|z+(3/4)i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "√3i", "1", NULL, "|z-(√3)i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "-√3i", "1", NULL, "|z+(√3)i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "1-i", "1", NULL, "|z-(1-i)| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "-1-i", "1", NULL, "|z-(-1-i)| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "2,π/5", "1", NULL, "|z-(2,π/5)| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "2,π/2", "1", NULL, "|z-2i| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "0,π/5", "1", NULL, "|z| = 1");
    PRE(IT_CIRCLE, IT_OP_EQ, "0+0i", "1", NULL, "|z| = 1");

    /* operators */
    PRE(IT_CIRCLE, IT_OP_EQ, "3", "2", NULL, "|z-3| = 2");
    PRE(IT_CIRCLE, IT_OP_LT, "3", "2", NULL, "|z-3| < 2");
    PRE(IT_CIRCLE, IT_OP_LE, "3", "2", NULL, "|z-3| ≤ 2");
    PRE(IT_CIRCLE, IT_OP_GT, "3", "2", NULL, "|z-3| > 2");
    PRE(IT_CIRCLE, IT_OP_GE, "3", "2", NULL, "|z-3| ≥ 2");
    PRE(IT_BISECT, IT_OP_LT, "1", "2", NULL, "|z-1| < |z-2|");
    PRE(IT_BISECT, IT_OP_LE, "1", "2", NULL, "|z-1| ≤ |z-2|");
    PRE(IT_BISECT, IT_OP_GT, "1", "2", NULL, "|z-1| > |z-2|");
    PRE(IT_BISECT, IT_OP_GE, "1", "2", NULL, "|z-1| ≥ |z-2|");
    PRE(IT_ARG, IT_OP_LT, "1", "2", NULL, "arg(z-1) < 2");
    PRE(IT_ARG, IT_OP_LE, "1", "2", NULL, "arg(z-1) ≤ 2");
    PRE(IT_ARG, IT_OP_GT, "1", "2", NULL, "arg(z-1) > 2");
    PRE(IT_ARG, IT_OP_GE, "1", "2", NULL, "arg(z-1) ≥ 2");
    PRE(IT_ARG, IT_OP_R_LT_LT, "1", "0", "1", "0 < arg(z-1) < 1");
    PRE(IT_ARG, IT_OP_R_LE_LT, "1", "0", "1", "0 ≤ arg(z-1) < 1");
    PRE(IT_ARG, IT_OP_R_LT_LE, "1", "0", "1", "0 < arg(z-1) ≤ 1");
    PRE(IT_ARG, IT_OP_R_LE_LE, "1", "0", "1", "0 ≤ arg(z-1) ≤ 1");

    /* arg's centre rules and the normalisation of = only */
    PRE(IT_ARG, IT_OP_EQ, "0", "π/3", NULL, "arg z = π/3");
    PRE(IT_ARG, IT_OP_EQ, "-1", "π/3", NULL, "arg(z+1) = π/3");
    PRE(IT_ARG, IT_OP_EQ, "1+i", "π/3", NULL, "arg(z-(1+i)) = π/3");
    PRE(IT_ARG, IT_OP_EQ, "-i", "π/3", NULL, "arg(z+i) = π/3");
    PRE(IT_ARG, IT_OP_EQ, "1", "7π/3", NULL, "arg(z-1) = π/3");
    PRE(IT_ARG, IT_OP_EQ, "1", "-π", NULL, "arg(z-1) = π");
    PRE(IT_ARG, IT_OP_EQ, "1", "7", NULL, "arg(z-1) = 0.7168146928");
    PRE(IT_ARG, IT_OP_LT, "1", "7π/3", NULL, "arg(z-1) < 7π/3");
    PRE(IT_ARG, IT_OP_R_LE_LE, "0", "-π", "π", "-π ≤ arg z ≤ π");
    PRE(IT_ARG, IT_OP_LT, "1", "2/3π", NULL, "arg(z-1) < 2π/3");
    PRE(IT_ARG, IT_OP_LT, "1", "0.5", NULL, "arg(z-1) < 0.5");

    /* blanks and things that do not parse yet */
    PRE(IT_POINT, IT_OP_EQ, "", NULL, NULL, "z = ?");
    PRE(IT_POINT, IT_OP_EQ, "3+", NULL, NULL, "z = ?");
    PRE(IT_CIRCLE, IT_OP_EQ, "", "", NULL, "|z-?| = ?");
    PRE(IT_CIRCLE, IT_OP_LE, "1+2i", "", NULL, "|z-(1+2i)| ≤ ?");
    PRE(IT_CIRCLE, IT_OP_LE, "", "3", NULL, "|z-?| ≤ 3");
    PRE(IT_CIRCLE, IT_OP_LE, "1,", "√", NULL, "|z-?| ≤ ?");
    PRE(IT_ARG, IT_OP_EQ, "", "", NULL, "arg(z-?) = ?");
    PRE(IT_ARG, IT_OP_EQ, "1", "", NULL, "arg(z-1) = ?");
    PRE(IT_ARG, IT_OP_LT, "", "2", NULL, "arg(z-?) < 2");
    PRE(IT_ARG, IT_OP_R_LT_LT, "", "", "", "? < arg(z-?) < ?");
    PRE(IT_ARG, IT_OP_R_LE_LE, "1", "", "π", "? ≤ arg(z-1) ≤ π");
    PRE(IT_ARG, IT_OP_R_LE_LE, "1", "-π", "", "-π ≤ arg(z-1) ≤ ?");
    PRE(IT_BISECT, IT_OP_EQ, "", "", NULL, "|z-?| = |z-?|");
    PRE(IT_BISECT, IT_OP_EQ, "1", "", NULL, "|z-1| = |z-?|");
    PRE(IT_BISECT, IT_OP_EQ, "", "0", NULL, "|z-?| = |z|");
    /* A value that parses but will not validate still previews: the error comes later. */
    PRE(IT_CIRCLE, IT_OP_EQ, "1", "-2", NULL, "|z-1| = -2");
    PRE(IT_CIRCLE, IT_OP_EQ, "1", "0", NULL, "|z-1| = 0");
    PRE(IT_BISECT, IT_OP_EQ, "1", "1", NULL, "|z-1| = |z-1|");

    /* surd and polar in r and fields */
    PRE(IT_CIRCLE, IT_OP_EQ, "0", "√8", NULL, "|z| = 2√2");
    PRE(IT_CIRCLE, IT_OP_EQ, "0", "1/2", NULL, "|z| = 1/2");
    PRE(IT_POINT, IT_OP_EQ, "2,π/3", NULL, NULL, "z = 1+(√3)i");
    PRE(IT_POINT, IT_OP_EQ, "2,π/5", NULL, NULL, "z = 2,π/5");

    /* a small buffer cuts with .. and never overruns */
    {
        it_draft d = mk(IT_POINT, IT_OP_EQ, "3+2i", NULL, NULL);
        char small[10];
        memset(small, 'X', sizeof small);
        it_preview(&d, small, 9);
        check_str("exact fit", small, "z = 3+2i");
        check_int("exact fit stays inside", small[9], 'X');
        memset(small, 'X', sizeof small);
        it_preview(&d, small, 8);
        check_str("cut preview", small, "z = 3..");
        check_int("cut preview stays inside", small[8], 'X');
        memset(small, 'X', sizeof small);
        it_preview(&d, small, 7);
        check_str("cut preview 2", small, "z = ..");
        check_int("cut preview stays inside 2", small[7], 'X');
        it_preview(&d, small, 2);
        check_str("too small", small, "");
        it_preview(&d, small, 0);
    }
}

/* The last Info line of the bisector of a and b. */
static void expect_line(const char *a, const char *b, const char *want)
{
    static it_item item;
    static char out[IT_INFO_SIZE];
    it_draft d;
    it_error err;
    const char *last;

    it_draft_clear(&d);
    d.type = IT_BISECT;
    d.op = IT_OP_EQ;
    strcpy(d.text[IT_F_A], B(a));
    strcpy(d.text[IT_F_B], B(b));
    if (!it_validate(&d, &item, &err)) {
        check_str("bisector should be valid", err.message, "");
        return;
    }
    it_info(&item, 1, out, (int)sizeof out);
    last = strrchr(out, '\n');
    check_str(a, last != NULL ? last + 1 : out, want);
}

static void test_info(void)
{
    /* SPEC section 6, verbatim, with the lines around them. */
    INFO(1, IT_POINT, IT_OP_EQ, "3+2i", NULL, NULL,
         "z1 = 3+2i\n|z1| = √13 = 3.605551275\narg z1 = 0.5880026035");
    INFO(1, IT_POINT, IT_OP_EQ, "1+√3i", NULL, NULL,
         "z1 = 1+(√3)i\n|z1| = 2\narg z1 = π/3 = 1.047197551");
    INFO(3, IT_POINT, IT_OP_EQ, "2,π/3", NULL, NULL,
         "z3 = 1+(√3)i\n|z3| = 2\narg z3 = π/3 = 1.047197551");
    INFO(1, IT_CIRCLE, IT_OP_LE, "1+2i", "3", NULL,
         "|z-(1+2i)| ≤ 3\nCentre 1+2i, radius 3\nInside the circle, boundary included");
    INFO(1, IT_CIRCLE, IT_OP_LT, "1+2i", "3", NULL,
         "|z-(1+2i)| < 3\nCentre 1+2i, radius 3\nInside the circle, boundary excluded");
    INFO(1, IT_CIRCLE, IT_OP_GE, "3", "2", NULL,
         "|z-3| ≥ 2\nCentre 3, radius 2\nOutside the circle, boundary included");
    INFO(1, IT_CIRCLE, IT_OP_GT, "3", "2", NULL,
         "|z-3| > 2\nCentre 3, radius 2\nOutside the circle, boundary excluded");
    INFO(1, IT_CIRCLE, IT_OP_EQ, "0", "√8", NULL, "|z| = 2√2\nCentre 0, radius 2√2");
    INFO(1, IT_ARG, IT_OP_EQ, "1", "π/3", NULL,
         "arg(z-1) = π/3\nHalf-line from 1, angle π/3\nVertex excluded");
    INFO(1, IT_ARG, IT_OP_EQ, "1", "7π/3", NULL,
         "arg(z-1) = π/3\nHalf-line from 1, angle π/3\nVertex excluded");
    INFO(1, IT_ARG, IT_OP_LT, "0", "2", NULL,
         "arg z < 2\nWedge from 0, angles -π to 2\nVertex excluded");
    INFO(1, IT_ARG, IT_OP_GE, "0", "2", NULL,
         "arg z ≥ 2\nWedge from 0, angles 2 to π\nVertex excluded");
    INFO(1, IT_ARG, IT_OP_R_LT_LE, "1", "-π/4", "π/2",
         "-π/4 < arg(z-1) ≤ π/2\nWedge from 1, angles -π/4 to π/2\nVertex excluded");

    /* Exact text equal to its decimal is not repeated, and fractions do repeat. */
    INFO(1, IT_POINT, IT_OP_EQ, "5", NULL, NULL, "z1 = 5\n|z1| = 5\narg z1 = 0");
    INFO(1, IT_POINT, IT_OP_EQ, "1/2", NULL, NULL, "z1 = 1/2\n|z1| = 1/2 = 0.5\narg z1 = 0");
    INFO(1, IT_POINT, IT_OP_EQ, "-1", NULL, NULL, "z1 = -1\n|z1| = 1\narg z1 = π = 3.141592654");
    INFO(1, IT_POINT, IT_OP_EQ, "0", NULL, NULL, "z1 = 0\n|z1| = 0\narg z1 undefined");
    INFO(1, IT_POINT, IT_OP_EQ, "0,1", NULL, NULL, "z1 = 0\n|z1| = 0\narg z1 undefined");
    INFO(8, IT_POINT, IT_OP_EQ, "2,π/5", NULL, NULL,
         "z8 = 2,π/5\nz8 = 1.618033989+(1.175570505)i\n|z8| = 2\narg z8 = π/5 = 0.6283185307");
    INFO(1, IT_POINT, IT_OP_EQ, "√2,1", NULL, NULL,
         "z1 = √2,1\nz1 = 0.7641028487+(1.190019679)i\n|z1| = √2 = 1.414213562\narg z1 = 1");
    INFO(1, IT_POINT, IT_OP_EQ, "999999999+1000000000i", NULL, NULL,
         "z1 = 999999999+1000000000i\n|z1| = 1414213562\narg z1 = 0.7853981639");

    /* Bisectors: SPEC's two Cartesian examples, then the rest of the forms. */
    INFO(1, IT_BISECT, IT_OP_EQ, "3/2i", "2+1/2i", NULL,
         "|z-(3/2)i| = |z-(2+(1/2)i)|\nPerpendicular bisector of a and b\nMidpoint 1+i\ny = 2x - 1");
    INFO(1, IT_BISECT, IT_OP_EQ, "2", "4", NULL,
         "|z-2| = |z-4|\nPerpendicular bisector of a and b\nMidpoint 3\nx = 3");
    INFO(1, IT_BISECT, IT_OP_EQ, "1", "-i", NULL,
         "|z-1| = |z+i|\nPerpendicular bisector of a and b\nMidpoint 1/2-(1/2)i\ny = -x");
    INFO(1, IT_BISECT, IT_OP_EQ, "0", "2i", NULL,
         "|z| = |z-2i|\nPerpendicular bisector of a and b\nMidpoint i\ny = 1");
    INFO(1, IT_BISECT, IT_OP_EQ, "0", "1+i", NULL,
         "|z| = |z-(1+i)|\nPerpendicular bisector of a and b\nMidpoint 1/2+(1/2)i\ny = -x + 1");
    INFO(1, IT_BISECT, IT_OP_EQ, "0", "1+2i", NULL,
         "|z| = |z-(1+2i)|\nPerpendicular bisector of a and b\nMidpoint 1/2+i\n"
         "y = -(1/2)x + 5/4");
    INFO(1, IT_BISECT, IT_OP_EQ, "0", "1-2i", NULL,
         "|z| = |z-(1-2i)|\nPerpendicular bisector of a and b\nMidpoint 1/2-i\n"
         "y = (1/2)x - 5/4");
    INFO(1, IT_BISECT, IT_OP_LT, "1", "-1", NULL,
         "|z-1| < |z+1|\nPerpendicular bisector of a and b\nMidpoint 0\nx = 0\n"
         "Side containing a");
    INFO(1, IT_BISECT, IT_OP_LE, "1", "-1", NULL,
         "|z-1| ≤ |z+1|\nPerpendicular bisector of a and b\nMidpoint 0\nx = 0\n"
         "Side containing a");
    INFO(1, IT_BISECT, IT_OP_GT, "1", "-1", NULL,
         "|z-1| > |z+1|\nPerpendicular bisector of a and b\nMidpoint 0\nx = 0\n"
         "Side containing b");
    INFO(1, IT_BISECT, IT_OP_GE, "1", "-1", NULL,
         "|z-1| ≥ |z+1|\nPerpendicular bisector of a and b\nMidpoint 0\nx = 0\n"
         "Side containing b");
    INFO(1, IT_BISECT, IT_OP_EQ, "1/3", "2/3", NULL,
         "|z-1/3| = |z-2/3|\nPerpendicular bisector of a and b\nMidpoint 1/2\nx = 1/2");
    /* Same R: exact midpoint part, and otherwise decimal; Cartesian in decimals. */
    /* Close polar numbers of one modulus: the line is through 0, with no noise for c. */
    expect_line("1,0.5", "1,0.50000001", "y = 0.546303x");
    expect_line("1000000000,0.5", "1000000000,0.50000001", "y = 0.546303x");
    expect_line("5,1", "5,1.0000001", "y = 1.55741x");
    expect_line("5,1", "5,1.000001", "y = 1.55741x");
    expect_line("5,\x82/7", "5,10000001\x82/70000000", "y = 0.481575x");
    /* Moduli that do differ keep their intercept, however close the arguments. */
    expect_line("5,1", "5.001,1.0000001", "y = -0.641387x + 5.94066");
    INFO(1, IT_BISECT, IT_OP_EQ, "√2", "3√2", NULL,
         "|z-√2| = |z-3√2|\nPerpendicular bisector of a and b\nMidpoint 2√2\nx = 2.82843");
    INFO(1, IT_BISECT, IT_OP_EQ, "√2", "√3", NULL,
         "|z-√2| = |z-√3|\nPerpendicular bisector of a and b\nMidpoint 1.573132185\nx = 1.57313");
    INFO(1, IT_BISECT, IT_OP_EQ, "√2", "√2i", NULL,
         "|z-√2| = |z-(√2)i|\nPerpendicular bisector of a and b\n"
         "Midpoint √2/2+(√2/2)i\ny = x");
    INFO(1, IT_BISECT, IT_OP_EQ, "1", "√3i", NULL,
         "|z-1| = |z-(√3)i|\nPerpendicular bisector of a and b\n"
         "Midpoint 1/2+(√3/2)i\ny = 0.57735x + 0.57735");
    INFO(1, IT_BISECT, IT_OP_EQ, "1+√2i", "2+i", NULL,
         "|z-(1+(√2)i)| = |z-(2+i)|\nPerpendicular bisector of a and b\n"
         "Midpoint 3/2+(1.207106781)i\ny = 2.41421x - 2.41421");
    INFO(1, IT_BISECT, IT_OP_EQ, "√2+i", "1+i", NULL,
         "|z-(√2+i)| = |z-(1+i)|\nPerpendicular bisector of a and b\n"
         "Midpoint 1.207106781+i\nx = 1.20711");
    INFO(1, IT_BISECT, IT_OP_EQ, "2,π/5", "0", NULL,
         "|z-(2,π/5)| = |z|\nPerpendicular bisector of a and b\n"
         "Midpoint 0.8090169944+(0.5877852523)i\ny = -1.37638x + 1.7013");
    /* Surds in a and b, but a rational equation: it stays exact, as the midpoint does. */
    INFO(1, IT_BISECT, IT_OP_EQ, "1+√2i", "2+√2i", NULL,
         "|z-(1+(√2)i)| = |z-(2+(√2)i)|\nPerpendicular bisector of a and b\n"
         "Midpoint 3/2+(√2)i\nx = 3/2");
    INFO(1, IT_BISECT, IT_OP_EQ, "1/3+√2i", "2/3+√2i", NULL,
         "|z-(1/3+(√2)i)| = |z-(2/3+(√2)i)|\nPerpendicular bisector of a and b\n"
         "Midpoint 1/2+(√2)i\nx = 1/2");
    expect_line("1/7+√2i", "2/7+√2i", "x = 3/14");
    expect_line("√2+i", "√2-i", "y = 0");
    expect_line("1+√2i", "1-√2i", "y = 0");
    expect_line("-√3+i", "√3+i", "x = 0");
    expect_line("√2+1/3i", "-√2+1/3i", "x = 0");
    expect_line("√2", "√2+2i", "y = 1");
    /* The two imaginary parts do not combine: decimal. */
    expect_line("3+√2i", "3+1/2i", "y = 0.957107");
    /* The slope is rational and the intercept is not: all decimal, as one equation. */
    expect_line("1+√2i", "2+2√2i", "y = -0.707107x + 3.18198");
    expect_line("√2", "3√2", "x = 2.82843");
    expect_line("√2+i", "3√2+i", "x = 2.82843");
    /* An exact line is kept while it fits one row of 42, and is decimal beyond that. */
    expect_line("999999937/200000003", "999999892/999999929",
                "x = 1199999847400004149/399999977599999574");
    expect_line("999999000/999999937", "999999893/999999929", "x = 1");
    expect_line("99999937/9999929+99999893/9999989i", "99999883/9999877-99999871/9999983i",
                "y = 2.33004E-06x - 2.52007E-05");
    /* So close that the doubles of a and b would give -180144000: decimals from the exact line. */
    expect_line("99999997/99999998+99999997/99999998i", "99999999/99999998+99999998/99999999i",
                "y = -200000000x + 200000000");
    /* A rational slope with a surd intercept is decimal; with intercept 0, it is exact. */
    expect_line("√2+√2i", "2√2", "y = x - 1.41421");
    expect_line("√2", "√2i", "y = x");
    expect_line("√2", "-√2i", "y = -x");
    /* A polar number has its own comma, so among words it is bracketed. */
    INFO(1, IT_CIRCLE, IT_OP_EQ, "2,π/5", "1", NULL, "|z-(2,π/5)| = 1\nCentre (2,π/5), radius 1");
    INFO(1, IT_ARG, IT_OP_EQ, "2,π/5", "1", NULL,
         "arg(z-(2,π/5)) = 1\nHalf-line from (2,π/5), angle 1\nVertex excluded");
    INFO(1, IT_ARG, IT_OP_LT, "2,π/5", "1", NULL,
         "arg(z-(2,π/5)) < 1\nWedge from (2,π/5), angles -π to 1\nVertex excluded");
    /* One with an exact rectangular form lists as that, with no comma to bracket. */
    INFO(1, IT_CIRCLE, IT_OP_EQ, "2,π/3", "1", NULL, "|z-(1+(√3)i)| = 1\nCentre 1+(√3)i, radius 1");
}

static void test_validation(void)
{
    static const it_op ALL5[] = {IT_OP_EQ, IT_OP_LT, IT_OP_LE, IT_OP_GT, IT_OP_GE};
    int i;

    /* Empty and unparsable: each field, by name. */
    VERR(IT_POINT, IT_OP_EQ, "", NULL, NULL, IT_ERR_EMPTY, IT_F_Z, "z is empty");
    VERR(IT_POINT, IT_OP_EQ, "x", NULL, NULL, IT_ERR_SYNTAX, IT_F_Z, "z is not a valid number");
    VERR(IT_CIRCLE, IT_OP_EQ, "", "1", NULL, IT_ERR_EMPTY, IT_F_A, "a is empty");
    VERR(IT_CIRCLE, IT_OP_EQ, "x", "1", NULL, IT_ERR_SYNTAX, IT_F_A, "a is not a valid number");
    VERR(IT_CIRCLE, IT_OP_EQ, "1", "", NULL, IT_ERR_EMPTY, IT_F_R, "r is empty");
    VERR(IT_CIRCLE, IT_OP_EQ, "1", "x", NULL, IT_ERR_SYNTAX, IT_F_R, "r is not a valid number");
    VERR(IT_ARG, IT_OP_EQ, "", "1", NULL, IT_ERR_EMPTY, IT_F_A, "a is empty");
    VERR(IT_ARG, IT_OP_EQ, "1", "", NULL, IT_ERR_EMPTY, IT_F_THETA, "θ is empty");
    VERR(IT_ARG, IT_OP_EQ, "1", "x", NULL, IT_ERR_SYNTAX, IT_F_THETA, "θ is not a valid angle");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "", "1", IT_ERR_EMPTY, IT_F_ALPHA, "α is empty");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "x", "1", IT_ERR_SYNTAX, IT_F_ALPHA, "α is not a valid angle");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "0", "", IT_ERR_EMPTY, IT_F_BETA, "β is empty");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "0", "x", IT_ERR_SYNTAX, IT_F_BETA, "β is not a valid angle");
    VERR(IT_BISECT, IT_OP_EQ, "", "1", NULL, IT_ERR_EMPTY, IT_F_A, "a is empty");
    VERR(IT_BISECT, IT_OP_EQ, "1", "", NULL, IT_ERR_EMPTY, IT_F_B, "b is empty");
    VERR(IT_BISECT, IT_OP_EQ, "1", "x", NULL, IT_ERR_SYNTAX, IT_F_B, "b is not a valid number");
    /* errors come in row order */
    VERR(IT_CIRCLE, IT_OP_EQ, "", "", NULL, IT_ERR_EMPTY, IT_F_A, "a is empty");
    VERR(IT_BISECT, IT_OP_EQ, "x", "", NULL, IT_ERR_SYNTAX, IT_F_A, "a is not a valid number");

    /* Each cx error reaches the item. */
    VERR(IT_POINT, IT_OP_EQ, "1+√2", NULL, NULL, IT_ERR_TERMS, IT_F_Z, "z: each part must be one term");
    VERR(IT_POINT, IT_OP_EQ, "1/0", NULL, NULL, IT_ERR_ZERO_DEN, IT_F_Z, "z has a zero denominator");
    VERR(IT_POINT, IT_OP_EQ, "1000000001", NULL, NULL, IT_ERR_LIMIT, IT_F_Z, "z is too large (limit 10^9)");
    VERR(IT_POINT, IT_OP_EQ, "-1,π", NULL, NULL, IT_ERR_NEG_MOD, IT_F_Z, "z: the modulus must not be negative");
    VERR(IT_CIRCLE, IT_OP_EQ, "-1,π", "1", NULL, IT_ERR_NEG_MOD, IT_F_A, "a: the modulus must not be negative");
    VERR(IT_CIRCLE, IT_OP_EQ, "1", "2i", NULL, IT_ERR_NOT_REAL, IT_F_R, "r must be a real number");
    VERR(IT_CIRCLE, IT_OP_EQ, "1", "1+√2", NULL, IT_ERR_TERMS, IT_F_R, "r: each part must be one term");
    VERR(IT_BISECT, IT_OP_EQ, "1", "-1,π", NULL, IT_ERR_NEG_MOD, IT_F_B, "b: the modulus must not be negative");

    /* r <= 0, at every sign */
    for (i = 0; i < 5; i++) {
        VERR(IT_CIRCLE, ALL5[i], "1", "0", NULL, IT_ERR_R_RANGE, IT_F_R, "r must be positive");
        VERR(IT_CIRCLE, ALL5[i], "1", "-2", NULL, IT_ERR_R_RANGE, IT_F_R, "r must be positive");
        VERR(IT_CIRCLE, ALL5[i], "1", "-√2", NULL, IT_ERR_R_RANGE, IT_F_R, "r must be positive");
    }
    VERR(IT_CIRCLE, IT_OP_EQ, "1", "√0", NULL, IT_ERR_R_RANGE, IT_F_R, "r must be positive");
    VERR(IT_CIRCLE, IT_OP_EQ, "1", "0/5", NULL, IT_ERR_R_RANGE, IT_F_R, "r must be positive");

    /* a = b, including in different spellings */
    VERR(IT_BISECT, IT_OP_EQ, "1", "1", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_LT, "1+i", "i+1", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_EQ, "0.5", "1/2", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_EQ, "√8", "2√2", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_EQ, "1+√3i", "2,π/3", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_EQ, "2,π/5", "2,11π/5", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_EQ, "2,1", "2,1", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    VERR(IT_BISECT, IT_OP_EQ, "0", "0,π/5", NULL, IT_ERR_SAME, IT_F_B, "a and b must be different");
    /* very close but different stays valid: the equal real parts have no rounding in them */
    {
        it_geom g = GEOM(IT_BISECT, IT_OP_EQ, "1000000000", "1000000000+1/1000000000i", NULL);
        check_near("close bisector", g.y2, 1e-9, 1e-20);
    }
    /* Too close for doubles to give the line: refused, at every sign, not drawn wrongly. */
    for (i = 0; i < 5; i++) {
        VERR(IT_BISECT, ALL5[i], "999999999/1000000000", "999999998/999999999", NULL, IT_ERR_CLOSE, IT_F_B,
             "a and b are too close to draw");
    }
    VERR(IT_BISECT, IT_OP_EQ, "99999999/100000000+99999999/100000000i",
         "99999997/99999998+99999998/99999999i", NULL, IT_ERR_CLOSE, IT_F_B, "a and b are too close to draw");
    VERR(IT_BISECT, IT_OP_EQ, "99999999/100000000+i", "100000000/100000001+i", NULL, IT_ERR_CLOSE, IT_F_B,
         "a and b are too close to draw");
    /* Decimal parts too, past where they count as the same number. */
    VERR(IT_BISECT, IT_OP_EQ, "5,999999/1000000", "5,999998/999999", NULL, IT_ERR_CLOSE, IT_F_B,
         "a and b are too close to draw");
    /* Close, and fine: about 5e-11 of the coordinates, and part of one parallel to the line. */
    {
        it_geom g = GEOM(IT_BISECT, IT_OP_EQ, "99999/100000", "100000/100001", NULL);
        check_near("close but drawable", g.x2 - g.x, 1.0 / (100000.0 * 100001.0), 1e-14);
        g = GEOM(IT_BISECT, IT_OP_EQ, "999999999/1000000000+i", "999999998/999999999+2i", NULL);
        check_near("rounded x, far apart in y", g.y2 - g.y, 1.0, 1e-15);
    }

    /* Inequality angles are not normalised, so the range is checked. */
    VERR(IT_ARG, IT_OP_LT, "1", "4", NULL, IT_ERR_ANGLE, IT_F_THETA, "θ must be from -π to π");
    VERR(IT_ARG, IT_OP_LE, "1", "-4", NULL, IT_ERR_ANGLE, IT_F_THETA, "θ must be from -π to π");
    VERR(IT_ARG, IT_OP_GT, "1", "7π/3", NULL, IT_ERR_ANGLE, IT_F_THETA, "θ must be from -π to π");
    VERR(IT_ARG, IT_OP_GE, "1", "-3π/2", NULL, IT_ERR_ANGLE, IT_F_THETA, "θ must be from -π to π");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "-4", "1", IT_ERR_ANGLE, IT_F_ALPHA, "α must be from -π to π");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "0", "4", IT_ERR_ANGLE, IT_F_BETA, "β must be from -π to π");
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "4", "1", IT_ERR_ANGLE, IT_F_ALPHA, "α must be from -π to π");

    /* Empty sets */
    VERR(IT_ARG, IT_OP_LT, "1", "-π", NULL, IT_ERR_EMPTY_SET, IT_F_THETA,
         "θ = -π leaves nothing: no arg is below it");
    VERR(IT_ARG, IT_OP_LE, "1", "-π", NULL, IT_ERR_EMPTY_SET, IT_F_THETA,
         "θ = -π leaves nothing: no arg is below it");
    VERR(IT_ARG, IT_OP_GT, "1", "π", NULL, IT_ERR_EMPTY_SET, IT_F_THETA,
         "θ = π leaves nothing: no arg is above it");
    VERR(IT_ARG, IT_OP_GE, "1", "π", NULL, IT_ERR_EMPTY_SET, IT_F_THETA,
         "θ = π is no wedge: use = for the half-line");

    /* alpha >= beta */
    VERR(IT_ARG, IT_OP_R_LT_LT, "1", "1", "1", IT_ERR_ORDER, IT_F_ALPHA, "α must be less than β");
    VERR(IT_ARG, IT_OP_R_LE_LE, "1", "π/2", "π/3", IT_ERR_ORDER, IT_F_ALPHA, "α must be less than β");
    VERR(IT_ARG, IT_OP_R_LE_LE, "1", "π/2", "2π/4", IT_ERR_ORDER, IT_F_ALPHA, "α must be less than β");
    VERR(IT_ARG, IT_OP_R_LE_LE, "1", "2", "π/2", IT_ERR_ORDER, IT_F_ALPHA, "α must be less than β");
    VERR(IT_ARG, IT_OP_R_LE_LE, "1", "π", "π", IT_ERR_ORDER, IT_F_ALPHA, "α must be less than β");
    VERR(IT_ARG, IT_OP_R_LE_LE, "1", "-π", "-π", IT_ERR_ORDER, IT_F_ALPHA, "α must be less than β");

    /* signs that do not belong */
    VERR(IT_CIRCLE, IT_OP_R_LT_LT, "1", "1", NULL, IT_ERR_BAD_OP, IT_F_NONE, "The sign does not fit this template");
    VERR(IT_BISECT, IT_OP_R_LE_LE, "1", "1", NULL, IT_ERR_BAD_OP, IT_F_NONE, "The sign does not fit this template");

    /* The list. */
    {
        static it_list list;
        static it_item it;
        it_draft d = mk(IT_POINT, IT_OP_EQ, "1", NULL, NULL);
        it_error err;
        check_int("validates", it_validate(&d, &it, &err), 1);
        it_list_clear(&list);
        for (i = 0; i < 8; i++)
            check_int("add", it_list_add(&list, &it, &err), 1);
        check_int("full", it_list_add(&list, &it, &err), 0);
        check_int("full code", (long)err.code, (long)IT_ERR_FULL);
        check_int("full field", (long)err.field, (long)IT_F_NONE);
        check_str("full message", err.message, "List is full (8 items)");
        check_int("count", list.count, 8);
        check_int("remove", it_list_remove(&list, 0), 1);
        check_int("count after", list.count, 7);
        check_int("add after remove", it_list_add(&list, &it, &err), 1);
        check_int("remove out of range", it_list_remove(&list, 8), 0);
        check_int("remove negative", it_list_remove(&list, -1), 0);
        check_int("set out of range", it_list_set(&list, 8, &it), 0);
        d = mk(IT_POINT, IT_OP_EQ, "2", NULL, NULL);
        it_validate(&d, &it, &err);
        check_int("set", it_list_set(&list, 3, &it), 1);
        check_str("set kept", list.items[3].draft.text[IT_F_Z], "2");
        check_int("remove moves up", it_list_remove(&list, 2), 1);
        check_str("moved", list.items[2].draft.text[IT_F_Z], "2");
        it_list_clear(&list);
        check_int("clear", list.count, 0);
    }

    /* The draft keeps the text as typed. */
    {
        it_draft d = mk(IT_POINT, IT_OP_EQ, "2,π/3", NULL, NULL);
        it_item it;
        it_error err;
        it_validate(&d, &it, &err);
        check_str("as typed", it.draft.text[IT_F_Z], "2,π/3");
    }

    /* Field lists per template */
    {
        it_field f[3];
        check_int("point fields", it_fields_for(IT_POINT, IT_OP_EQ, f), 1);
        check_int("point field", f[0], IT_F_Z);
        check_int("arg fields", it_fields_for(IT_ARG, IT_OP_LT, f), 2);
        check_int("arg field", f[1], IT_F_THETA);
        check_int("range fields", it_fields_for(IT_ARG, IT_OP_R_LE_LT, f), 3);
        check_int("range field", f[2], IT_F_BETA);
        check_int("bisect fields", it_fields_for(IT_BISECT, IT_OP_GE, f), 2);
        check_int("bisect field", f[1], IT_F_B);
        check_int("circle field", (it_fields_for(IT_CIRCLE, IT_OP_GE, f), f[1]), IT_F_R);
    }
}

static void test_geometry(void)
{
    it_geom g;
    const double EPS = 1e-14;

    g = GEOM(IT_POINT, IT_OP_EQ, "3+2i", NULL, NULL);
    check_near("point x", g.x, 3.0, 0);
    check_near("point y", g.y, 2.0, 0);
    check_int("point line default", g.line_from_0, 1);
    {
        it_draft d = mk(IT_POINT, IT_OP_EQ, "1", NULL, NULL);
        it_item it;
        it_error err;
        d.line_from_0 = 0;
        it_validate(&d, &it, &err);
        check_int("point no line", it.geom.line_from_0, 0);
    }

    g = GEOM(IT_CIRCLE, IT_OP_EQ, "1+2i", "√2", NULL);
    check_near("circle r", g.r, sqrt(2.0), EPS);
    check_int("= is a curve", g.region, 0);
    check_int("= is solid", g.solid, 1);
    g = GEOM(IT_CIRCLE, IT_OP_LT, "1", "2", NULL);
    check_int("< region", g.region, 1);
    check_int("< inside", g.outside, 0);
    check_int("< dashed", g.solid, 0);
    g = GEOM(IT_CIRCLE, IT_OP_LE, "1", "2", NULL);
    check_int("<= region", g.region, 1);
    check_int("<= inside", g.outside, 0);
    check_int("<= solid", g.solid, 1);
    g = GEOM(IT_CIRCLE, IT_OP_GT, "1", "2", NULL);
    check_int("> outside", g.outside, 1);
    check_int("> dashed", g.solid, 0);
    g = GEOM(IT_CIRCLE, IT_OP_GE, "1", "2", NULL);
    check_int(">= outside", g.outside, 1);
    check_int(">= solid", g.solid, 1);

    /* half-line, normalised, exact axes */
    g = GEOM(IT_ARG, IT_OP_EQ, "1", "π/2", NULL);
    check_int("half-line", g.region, 0);
    check_int("half-line solid", g.solid, 1);
    check_near("half-line cos", g.cos1, 0.0, 0);
    check_near("half-line sin", g.sin1, 1.0, 0);
    g = GEOM(IT_ARG, IT_OP_EQ, "1", "-π", NULL);
    check_near("normalised to pi", g.angle1, MX_PI, 0);
    check_near("pi cos", g.cos1, -1.0, 0);
    check_near("pi sin", g.sin1, 0.0, 0);
    g = GEOM(IT_ARG, IT_OP_EQ, "1", "9π/4", NULL);
    check_near("wrapped", g.angle1, MX_PI / 4, EPS);
    g = GEOM(IT_ARG, IT_OP_EQ, "1", "7", NULL);
    check_near("wrapped plain", g.angle1, 7.0 - 2 * MX_PI, EPS);
    check_near("wrapped plain cos", g.cos1, cos(7.0), EPS);
    check_near("wrapped plain sin", g.sin1, sin(7.0), EPS);

    /* the edge rules of SPEC section 2 */
    g = GEOM(IT_ARG, IT_OP_LT, "0", "1", NULL);
    check_near("< from -pi", g.angle1, -MX_PI, 0);
    check_near("< to theta", g.angle2, 1.0, 0);
    check_int("-pi edge dashed", g.solid1, 0);
    check_int("strict edge dashed", g.solid2, 0);
    check_int("not full", g.full, 0);
    g = GEOM(IT_ARG, IT_OP_LE, "0", "1", NULL);
    check_int("-pi edge dashed 2", g.solid1, 0);
    check_int("non-strict edge solid", g.solid2, 1);
    g = GEOM(IT_ARG, IT_OP_GT, "0", "1", NULL);
    check_near("> from theta", g.angle1, 1.0, 0);
    check_near("> to pi", g.angle2, MX_PI, 0);
    check_int("strict from edge", g.solid1, 0);
    check_int("pi edge of > is included", g.solid2, 1);
    g = GEOM(IT_ARG, IT_OP_GE, "0", "1", NULL);
    check_int("non-strict from edge", g.solid1, 1);
    check_int("pi edge of >= is included", g.solid2, 1);

    /* the two examples named by the spec */
    g = GEOM(IT_ARG, IT_OP_LE, "0", "π", NULL);
    check_int("<= pi solid", g.solid2, 1);
    check_int("<= pi full", g.full, 1);
    g = GEOM(IT_ARG, IT_OP_LT, "0", "π", NULL);
    check_int("< pi dashed", g.solid2, 0);
    check_int("< pi full", g.full, 1);

    g = GEOM(IT_ARG, IT_OP_GT, "0", "-π", NULL);
    check_int("> -pi full", g.full, 1);
    check_int("> -pi: arg = pi is in", g.solid2, 1);
    check_int("> -pi: -pi edge dashed", g.solid1, 0);
    g = GEOM(IT_ARG, IT_OP_GE, "0", "-π", NULL);
    check_int(">= -pi full", g.full, 1);
    check_int(">= -pi: -pi edge still dashed", g.solid1, 0);
    check_int(">= -pi: arg = pi is in", g.solid2, 1);

    /* ranges: every operator pair, and the ends */
    g = GEOM(IT_ARG, IT_OP_R_LT_LT, "0", "0", "1");
    check_int("<,< 1", g.solid1, 0);
    check_int("<,< 2", g.solid2, 0);
    g = GEOM(IT_ARG, IT_OP_R_LE_LT, "0", "0", "1");
    check_int("<=,< 1", g.solid1, 1);
    check_int("<=,< 2", g.solid2, 0);
    g = GEOM(IT_ARG, IT_OP_R_LT_LE, "0", "0", "1");
    check_int("<,<= 1", g.solid1, 0);
    check_int("<,<= 2", g.solid2, 1);
    g = GEOM(IT_ARG, IT_OP_R_LE_LE, "0", "0", "1");
    check_int("<=,<= 1", g.solid1, 1);
    check_int("<=,<= 2", g.solid2, 1);
    check_int("range region", g.region, 1);
    g = GEOM(IT_ARG, IT_OP_R_LE_LE, "0", "-π", "π");
    check_int("-pi to pi full", g.full, 1);
    check_int("-pi to pi: -pi dashed though <=", g.solid1, 0);
    check_int("-pi to pi: pi solid", g.solid2, 1);
    g = GEOM(IT_ARG, IT_OP_R_LT_LT, "0", "-π", "π");
    check_int("-pi to pi strict full", g.full, 1);
    check_int("-pi to pi strict: pi dashed", g.solid2, 0);
    g = GEOM(IT_ARG, IT_OP_R_LE_LE, "0", "-π", "0");
    check_int("not full, from -pi", g.full, 0);
    check_int("from -pi dashed", g.solid1, 0);
    g = GEOM(IT_ARG, IT_OP_R_LE_LE, "0", "0", "π");
    check_int("not full, to pi", g.full, 0);
    check_int("to pi solid", g.solid2, 1);
    g = GEOM(IT_ARG, IT_OP_R_LE_LT, "0", "0", "π");
    check_int("to pi strict dashed", g.solid2, 0);

    /* bisector */
    g = GEOM(IT_BISECT, IT_OP_EQ, "1", "3i", NULL);
    check_near("mid x", g.mx, 0.5, 0);
    check_near("mid y", g.my, 1.5, 0);
    check_int("= no region", g.region, 0);
    check_int("= solid", g.solid, 1);
    g = GEOM(IT_BISECT, IT_OP_LT, "1", "3i", NULL);
    check_int("< side a", g.side_b, 0);
    check_int("< dashed", g.solid, 0);
    check_int("< region", g.region, 1);
    g = GEOM(IT_BISECT, IT_OP_LE, "1", "3i", NULL);
    check_int("<= side a", g.side_b, 0);
    check_int("<= solid", g.solid, 1);
    g = GEOM(IT_BISECT, IT_OP_GT, "1", "3i", NULL);
    check_int("> side b", g.side_b, 1);
    check_int("> dashed", g.solid, 0);
    g = GEOM(IT_BISECT, IT_OP_GE, "1", "3i", NULL);
    check_int(">= side b", g.side_b, 1);
    check_int(">= solid", g.solid, 1);
}

static void test_values(void)
{
    cx_num z;
    cx_error e;
    double s, c;

    /* doubles alongside the exact forms */
    cx_parse_complex(B("2,π/3"), "z", &z, &e);
    check_near("polar re", z.re, 1.0, 1e-15);
    check_near("polar im", z.im, sqrt(3.0), 1e-15);
    check_near("polar mod", z.mod, 2.0, 0);
    check_near("polar arg", z.arg, MX_PI / 3, 1e-15);
    cx_parse_complex(B("2,π/5"), "z", &z, &e);
    check_near("polar decimal re", z.re, 2 * cos(MX_PI / 5), 1e-15);
    check_near("polar decimal im", z.im, 2 * sin(MX_PI / 5), 1e-15);
    check_int("no rect", z.has_rect, 0);
    check_int("exact arg", z.has_arg, 1);
    cx_parse_complex(B("5,0.927"), "z", &z, &e);
    check_near("radians re", z.re, 5 * cos(0.927), 1e-14);
    check_near("radians im", z.im, 5 * sin(0.927), 1e-14);
    check_int("radians no arg", z.has_arg, 0);
    check_int("radians no rect", z.has_rect, 0);
    check_int("radians polar", z.is_polar, 1);
    cx_parse_complex(B("0,π/5"), "z", &z, &e);
    check_near("zero re", z.re, 0.0, 0);
    check_int("zero", z.is_zero, 1);
    check_int("zero no arg", z.has_arg, 0);

    /*
     * Exact ties at the 11th significant figure round up in size. Random values almost
     * never land here: 12345678.125, 3.0517578125E-05 and 9.1552734375E-05 are exact.
     */
    ZF("98765425/8", "98765425/8", "98765425/8", "0", "98765425/8", "12345678.13", "0", "0");
    ZF("-98765425/8", "-98765425/8", "-98765425/8", "0", "98765425/8", "12345678.13", "π",
       "3.141592654");
    ZF("1/32768", "1/32768", "1/32768", "0", "1/32768", "3.051757813E-05", "0", "0");
    ZF("3/32768", "3/32768", "3/32768", "0", "3/32768", "9.155273438E-05", "0", "0");
    /* 12345678.1125 and .1375, either side of that tie, so "always up" fails too. */
    ZF("987654249/80", "987654249/80", "987654249/80", "0", "987654249/80", "12345678.11", "0",
       "0");
    ZF("987654251/80", "987654251/80", "987654251/80", "0", "987654251/80", "12345678.14", "0",
       "0");

    /* spot values of mathx; tests/oracle.py runs the large samples */
    {
        /* Huge arguments use different parts of the 2/pi table. Values from Python's math. */
        static const struct {
            double x, s, c;
        } H[] = {
            {1e22, -0.8522008497671888, 0.523214785395139},
            {1e100, -0.3806377310050287, 0.9247242387519338},
            {1e200, -0.6439687185395058, 0.7650518214752429},
            {-1e200, 0.6439687185395058, 0.7650518214752429},
            {1e250, -0.89993527491024, 0.43602350965542075},
            {1e300, -0.8178819121159085, -0.5753861119575491},
            {1.7976931348623157e308, 0.004961954789184062, -0.9999876894265599},
        };
        int i;
        for (i = 0; i < (int)(sizeof H / sizeof H[0]); i++) {
            check_near("sin huge", mx_sin(H[i].x), H[i].s, 1e-15);
            check_near("cos huge", mx_cos(H[i].x), H[i].c, 1e-15);
        }
        /* All quadrants, both signs, against libm. SPEC's accuracy is 1e-13. */
        for (i = -4000; i <= 4000; i++) {
            double x = i * 0.0123 + (i < 0 ? -1e-3 : 1e-3);
            double y = (i % 97) * 0.31 - 1.1;
            check_near("sin sweep", mx_sin(x), sin(x), 1e-13);
            check_near("cos sweep", mx_cos(x), cos(x), 1e-13);
            check_near("atan2 sweep", mx_atan2(y, x), atan2(y, x), 1e-13);
            check_near("sqrt sweep", mx_sqrt(x * x), fabs(x), 1e-13 * fabs(x));
        }
    }
    check_near("sqrt 2", mx_sqrt(2.0), 1.4142135623730951, 5e-16);
    check_near("sqrt 0", mx_sqrt(0.0), 0.0, 0);
    check_near("sqrt 1e300", mx_sqrt(1e300), 1e150, 1e135);
    check_near("sin pi", mx_sin(MX_PI), 1.2246467991473532e-16, 1e-30);
    check_near("cos pi/2", mx_cos(MX_PI_2), 6.123233995736766e-17, 1e-30);
    check_near("sin 1e22", mx_sin(1e22), -0.8522008497671888, 3e-16);
    check_near("atan2 1 1", mx_atan2(1.0, 1.0), MX_PI / 4, 2e-16);
    check_near("atan2 0 -1", mx_atan2(0.0, -1.0), MX_PI, 0);
    check_near("atan2 -0 -1", mx_atan2(-0.0, -1.0), MX_PI, 0);
    check_near("atan2 0 0", mx_atan2(0.0, 0.0), 0.0, 0);
    check_near("atan2 1 0", mx_atan2(1.0, 0.0), MX_PI_2, 0);
    check_near("atan2 -1 0", mx_atan2(-1.0, 0.0), -MX_PI_2, 0);
    mx_sincospi(1, 2, &s, &c);
    check_near("sinpi 1/2", s, 1.0, 0);
    check_near("cospi 1/2", c, 0.0, 0);
    mx_sincospi(1, 6, &s, &c);
    check_near("sinpi 1/6", s, 0.5, 0);
    mx_sincospi(1, 3, &s, &c);
    check_near("cospi 1/3", c, 0.5, 0);
    mx_sincospi(-1, 1, &s, &c);
    check_near("sinpi -1", s, 0.0, 0);
    check_near("cospi -1", c, -1.0, 0);
    /* just off the axis, relative accuracy survives */
    mx_sincospi(999999999, 1000000000, &s, &c);
    check_near("near pi", s, sin(1e-9 * MX_PI), 1e-20);
    check_near("near pi cos", c, -cos(1e-9 * MX_PI), 1e-15);
}

/*
 * The longest text the buffers must hold, from fields as full as the editor allows. A
 * buffer that is too small would cut with .., which no other test here would notice.
 */
static void test_worst_case_text(void)
{
    static const struct {
        it_type type;
        it_op op;
        const char *f0, *f1, *f2;
    } T[] = {
        /* large coprime rationals: the exact Cartesian form is the longest line */
        {IT_BISECT, IT_OP_GE, "999999937/99999989+999999929/99999971i",
         "99999989/999999937+99999971/999999929i", NULL},
        {IT_BISECT, IT_OP_LT, "-999999937/99999989-999999929/99999971i",
         "99999971/999999937-99999989/999999893i", NULL},
        /* large surds, with parts that cannot be combined */
        {IT_BISECT, IT_OP_LE, "99999989√999999937/97+99991√999999929i",
         "99999971√999999893/89+99989√999999883i", NULL},
        {IT_BISECT, IT_OP_LE, "1000000000√999999937/999999929,π/4",
         "1000000000√999999929/999999937,3π/4", NULL},
        {IT_POINT, IT_OP_EQ, "1000000000√999999937/999999929,π/4", NULL, NULL},
        {IT_POINT, IT_OP_EQ, "99999989√999999937/97+99991√999999929i", NULL, NULL},
        {IT_POINT, IT_OP_EQ, "1000000000√999999937/999999929,1/99999", NULL, NULL},
        {IT_CIRCLE, IT_OP_GE, "99999989√999999937/97+99991√999999929i",
         "1000000000√999999937/999999929", NULL},
        {IT_ARG, IT_OP_R_LE_LE, "99999989√999999937/97+99991√999999929i",
         "-999999999π/1000000000", "999999937π/1000000000"},
        {IT_ARG, IT_OP_R_LE_LE, "9999989√999999937/97,999999937π/9999989",
         "-3.14159265", "3.14159265"},
    };
    int i, longest_pre = 0, longest_info = 0;
    char label[32];

    for (i = 0; i < (int)(sizeof T / sizeof T[0]); i++) {
        static it_item it;
        it_draft d = mk(T[i].type, T[i].op, T[i].f0, T[i].f1, T[i].f2);
        it_error err;
        char pre[IT_PREVIEW_SIZE], info[IT_INFO_SIZE];
        int n;

        /* Each input must fit the editor: mk would cut it otherwise, and silently. */
        check_int("worst case input fits", (long)(strlen(B(T[i].f0)) < IT_FIELD_SIZE), 1);
        if (T[i].f1 != NULL)
            check_int("worst case input fits", (long)(strlen(B(T[i].f1)) < IT_FIELD_SIZE), 1);
        if (T[i].f2 != NULL)
            check_int("worst case input fits", (long)(strlen(B(T[i].f2)) < IT_FIELD_SIZE), 1);
        snprintf(label, sizeof label, "worst case %d valid", i);
        check_int(label, it_validate(&d, &it, &err), 1);
        it_preview(&d, pre, (int)sizeof pre);
        it_info(&it, 8, info, (int)sizeof info);
        n = (int)strlen(pre);
        if (n > longest_pre)
            longest_pre = n;
        snprintf(label, sizeof label, "worst case %d preview cut", i);
        check_int(label, (long)(n >= 2 && pre[n - 1] == '.' && pre[n - 2] == '.'), 0);
        n = (int)strlen(info);
        if (n > longest_info)
            longest_info = n;
        snprintf(label, sizeof label, "worst case %d info cut", i);
        check_int(label, (long)(n >= 2 && info[n - 1] == '.' && info[n - 2] == '.'), 0);
    }
    printf("worst case text: preview %d of %d bytes, info %d of %d bytes\n", longest_pre,
           IT_PREVIEW_SIZE - 1, longest_info, IT_INFO_SIZE - 1);
}

static void run_tests(void)
{
    test_spec_numbers();
    test_quadrants();
    test_moduli();
    test_special_angles();
    test_parse_forms();
    test_malformed();
    test_angle_compare();
    test_previews();
    test_info();
    test_validation();
    test_geometry();
    test_values();
    test_worst_case_text();
    printf("engine_test: %d passed, %d failed\n", g_pass, g_fail);
}

/* ---------- the batch CLI ---------- */

/* Splits on tab in place. Empty fields are kept. */
static int split_tabs(char *line, char **out, int max)
{
    int n = 0;
    char *p = line;
    for (;;) {
        char *t = strchr(p, '\t');
        if (n < max)
            out[n++] = p;
        if (t == NULL)
            break;
        *t = '\0';
        p = t + 1;
    }
    return n;
}

static void newlines_to_us(char *s)
{
    for (; *s != '\0'; s++) {
        if (*s == '\n')
            *s = '\x1f';
    }
}

static void put_g(double v) { printf("\t%.17g", v); }

static void cli_number(const char *text)
{
    cx_num z;
    cx_error e;
    char after[256];
    cx_buf b;

    if (!cx_parse_complex(text, "z", &z, &e)) {
        printf("ERR\t%d\t%s\n", (int)e.code, e.message);
        return;
    }
    fill_num_text(&z);
    cx_buf_init(&b, after, (int)sizeof after);
    cx_put_after_z(&b, &z);
    cx_buf_finish(&b);
    printf("OK\t%s\t%s\t%d%d%d%d\t%s\t%s\t%s\t%s\t%s\t%s", t_list, after, z.has_rect, z.is_polar,
           z.has_arg, z.is_zero, t_re, t_im, t_mod, t_moddec, t_arg, t_argdec);
    put_g(z.re);
    put_g(z.im);
    put_g(z.mod);
    put_g(z.arg);
    printf("\n");
}

static void cli_angle(const char *text)
{
    cx_angle a;
    cx_error e;
    char canon[128], dec[64], ncanon[128], ndec[64];
    cx_buf b;
    double s, c;

    if (!cx_parse_angle(text, "\x83", &a, &e)) {
        printf("ERR\t%d\t%s\n", (int)e.code, e.message);
        return;
    }
    cx_buf_init(&b, canon, (int)sizeof canon);
    cx_put_angle(&b, &a);
    cx_buf_finish(&b);
    cx_buf_init(&b, dec, (int)sizeof dec);
    cx_put_angle_dec(&b, &a);
    cx_buf_finish(&b);
    printf("OK\t%d\t%ld\t%ld\t%s\t%s", a.is_pi, (long)a.n, (long)a.d, canon, dec);
    put_g(a.value);
    cx_angle_sincos(&a, &s, &c);
    cx_angle_normalise(&a);
    cx_buf_init(&b, ncanon, (int)sizeof ncanon);
    cx_put_angle(&b, &a);
    cx_buf_finish(&b);
    cx_buf_init(&b, ndec, (int)sizeof ndec);
    cx_put_angle_dec(&b, &a);
    cx_buf_finish(&b);
    printf("\t%s\t%s", ncanon, ndec);
    put_g(a.value);
    put_g(s);
    put_g(c);
    printf("\n");
}

static void cli_real(const char *text)
{
    cx_exact x;
    cx_error e;
    char t[128], d[64];
    cx_buf b;

    if (!cx_parse_real(text, "r", &x, &e)) {
        printf("ERR\t%d\t%s\n", (int)e.code, e.message);
        return;
    }
    cx_buf_init(&b, t, (int)sizeof t);
    cx_put_exact(&b, &x);
    cx_buf_finish(&b);
    cx_buf_init(&b, d, (int)sizeof d);
    cx_put_exact_dec(&b, &x);
    cx_buf_finish(&b);
    printf("OK\t%s\t%s", t, d);
    put_g(cx_exact_value(&x));
    printf("\n");
}

/* I type op line number z a b r theta alpha beta */
static void cli_item(char **f, int n)
{
    static it_draft d;
    static it_item it;
    it_error err;
    char pre[IT_PREVIEW_SIZE], info[IT_INFO_SIZE];
    int i, number;

    if (n < 11) {
        printf("BADLINE\n");
        return;
    }
    it_draft_clear(&d);
    d.type = (it_type)atoi(f[0]);
    d.op = (it_op)atoi(f[1]);
    d.line_from_0 = atoi(f[2]);
    number = atoi(f[3]);
    for (i = 0; i < IT_F_COUNT; i++) {
        strncpy(d.text[i], f[4 + i], IT_FIELD_SIZE - 1);
        d.text[i][IT_FIELD_SIZE - 1] = '\0';
    }
    it_preview(&d, pre, (int)sizeof pre);
    printf("%s", pre);
    if (!it_validate(&d, &it, &err)) {
        printf("\tERR\t%d\t%d\t%s\n", (int)err.code, (int)err.field, err.message);
        return;
    }
    it_info(&it, number, info, (int)sizeof info);
    newlines_to_us(info);
    printf("\tOK\t%s", info);
    {
        const it_geom *g = &it.geom;
        put_g(g->x);
        put_g(g->y);
        put_g(g->x2);
        put_g(g->y2);
        put_g(g->mx);
        put_g(g->my);
        put_g(g->r);
        put_g(g->angle1);
        put_g(g->angle2);
        put_g(g->cos1);
        put_g(g->sin1);
        put_g(g->cos2);
        put_g(g->sin2);
        printf("\t%d%d%d%d%d%d%d%d\n", g->region, g->outside, g->solid, g->solid1, g->solid2,
               g->full, g->side_b, g->line_from_0);
    }
}

static void cli_math(char **f, int n)
{
    double x = n > 1 ? strtod(f[1], NULL) : 0.0;
    switch (f[0][0]) {
    case 'q':
        printf("%.17g\n", mx_sqrt(x));
        break;
    case 's':
        printf("%.17g\n", mx_sin(x));
        break;
    case 'c':
        printf("%.17g\n", mx_cos(x));
        break;
    case 't':
        printf("%.17g\n", mx_atan2(x, strtod(f[2], NULL)));
        break;
    case 'p': {
        double s, c;
        mx_sincospi((int32_t)atol(f[1]), (int32_t)atol(f[2]), &s, &c);
        printf("%.17g\t%.17g\n", s, c);
        break;
    }
    case 'd': {
        cx_buf b;
        char out[64];
        cx_buf_init(&b, out, (int)sizeof out);
        cx_put_double(&b, strtod(f[2], NULL), atoi(f[1]));
        cx_buf_finish(&b);
        printf("%s\n", out);
        break;
    }
    default:
        printf("BADLINE\n");
        break;
    }
}

static int run_batch(void)
{
    static char line[8192];
    char *f[16];

#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    while (fgets(line, sizeof line, stdin) != NULL) {
        size_t len = strlen(line);
        int n;
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        n = split_tabs(line, f, 16);
        if (n < 1) {
            printf("BADLINE\n");
        } else if (strcmp(f[0], "Z") == 0 && n >= 2) {
            cli_number(f[1]);
        } else if (strcmp(f[0], "A") == 0 && n >= 2) {
            cli_angle(f[1]);
        } else if (strcmp(f[0], "R") == 0 && n >= 2) {
            cli_real(f[1]);
        } else if (strcmp(f[0], "I") == 0) {
            cli_item(f + 1, n - 1);
        } else if (strcmp(f[0], "M") == 0 && n >= 2) {
            cli_math(f + 1, n - 1);
        } else {
            printf("BADLINE\n");
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--batch") == 0)
        return run_batch();
    run_tests();
    return g_fail == 0 ? 0 : 1;
}
