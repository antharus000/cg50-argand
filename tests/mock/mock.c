/*
 * Host mock of the fxcg calls the add-in uses. The REAL src/main.c, ui.c and gfx.c
 * link against this, built with -Dmain=device_main.
 *
 * Usage: ui_host script.txt shots_directory
 *
 * The script is read by GetKey, one action at a time. '#' starts a comment.
 *   EXE F1..F6 DEL AC EXIT UP DOWN LEFT RIGHT  a control key
 *   MINUS PMINUS DIV FRAC PLUS COMMA           the character keys by name
 *   I PI ROOT                                  SHIFT+0, SHIFT+EXP, SHIFT+x^2
 *   SHIFT                                      the SHIFT key alone; see below
 *   SHOT name                                  write shots_directory/name.png
 *   MENU                                       see below
 *   KEYS n                                     fail unless exactly n keys so far
 *   MARK                                       remember the LCD
 *   SAME                                       fail unless the LCD matches the MARK
 *   DIFFERS                                    fail if the LCD matches the MARK
 *   FRAME hex                                 fail unless the LCD frame is that colour
 *   anything else                            one key per character, where
 *                                              - is MINUS, ~ is PMINUS, / is DIV,
 *                                              | is FRAC, + is PLUS, , is COMMA,
 *                                              i is I, p is PI and r is ROOT
 *
 * MENU imitates a trip to the OS menu: it remembers the LCD, fills VRAM and LCD
 * with junk, undoes the frame, colour and status settings, and then returns
 * through GetKey. The next GetKey call must find the same picture rebuilt and
 * the settings restored, or the run fails.
 *
 * SHIFT toggles the modifier that GetSetupSetting(0x14) reads as 1, and any other key
 * clears it. It also returns KEY_CTRL_SHIFT from GetKey, which is an ASSUMPTION about the
 * device, not something known: a real GetKey that keeps SHIFT to itself gives the add-in
 * no chance to redraw, and the editor's SHIFT mark would just not appear.
 *
 * Every GetKey also checks the guard bands around VRAM and that the VRAM was
 * presented. Exit status is 0 only if there were no failures.
 */
#undef main

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fxcg/display.h>
#include <fxcg/keyboard.h>
#include <fxcg/system.h>

#define W LCD_WIDTH_PX
#define H LCD_HEIGHT_PX
#define PIXELS (W * H)
#define GUARD 4096
#define GUARD_VALUE 0xA5C3

int device_main(void);

static unsigned short g_block[GUARD + PIXELS + GUARD];
static unsigned short *const g_vram = g_block + GUARD;
static unsigned short g_lcd[PIXELS];
static unsigned short g_saved[PIXELS];
static unsigned short g_marked[PIXELS];

static int g_status_area = 0;
static int g_color_on = 0;
static unsigned short g_frame = 0;
static int g_frame_drawn = 0;
static unsigned char g_modifier = 0;

#define FRAME_MAGENTA 0xF81F

static char *g_script;
static char *g_cursor;
static const char *g_shots = ".";
static const char *g_pending; /* remaining characters of a multi-key token */
static int g_menu_check;
static int g_failures;
static long g_keys;
static int g_shots_written;

static void fail(const char *what, const char *detail)
{
    printf("FAIL: %s %s\n", what, detail);
    g_failures++;
}

/* ---- PNG with stored deflate ------------------------------------------ */

static uint32_t g_crc_table[256];

static void crc_init(void)
{
    uint32_t i, j, c;

    for (i = 0; i < 256; i++) {
        c = i;
        for (j = 0; j < 8; j++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        g_crc_table[i] = c;
    }
}

static uint32_t crc_add(uint32_t crc, const unsigned char *p, size_t n)
{
    while (n-- > 0)
        crc = g_crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return crc;
}

static void put_be32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static void write_chunk(FILE *f, const char *tag, const unsigned char *data, size_t n)
{
    unsigned char b[4];
    uint32_t crc = 0xFFFFFFFFu;

    put_be32(b, (uint32_t)n);
    fwrite(b, 1, 4, f);
    fwrite(tag, 1, 4, f);
    fwrite(data, 1, n, f);
    crc = crc_add(crc, (const unsigned char *)tag, 4);
    crc = crc_add(crc, data, n);
    put_be32(b, crc ^ 0xFFFFFFFFu);
    fwrite(b, 1, 4, f);
}

static void write_png(const char *name)
{
    static unsigned char raw[(1 + W * 3) * H];
    static unsigned char idat[2 + sizeof raw + (sizeof raw / 65535 + 1) * 5 + 4];
    static const unsigned char sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    unsigned char ihdr[13];
    char path[1024];
    FILE *f;
    size_t pos = 0, left, off = 0, out = 0;
    uint32_t s1 = 1, s2 = 0;
    int x, y;

    for (y = 0; y < H; y++) {
        raw[pos++] = 0;
        for (x = 0; x < W; x++) {
            unsigned int c = g_lcd[y * W + x];
            unsigned int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
            raw[pos++] = (unsigned char)((r << 3) | (r >> 2));
            raw[pos++] = (unsigned char)((g << 2) | (g >> 4));
            raw[pos++] = (unsigned char)((b << 3) | (b >> 2));
        }
    }

    idat[out++] = 0x78;
    idat[out++] = 0x01;
    left = pos;
    while (left > 0) {
        size_t n = left > 65535 ? 65535 : left;
        idat[out++] = left == n ? 1 : 0;
        idat[out++] = (unsigned char)(n & 0xFF);
        idat[out++] = (unsigned char)(n >> 8);
        idat[out++] = (unsigned char)(~n & 0xFF);
        idat[out++] = (unsigned char)((~n >> 8) & 0xFF);
        memcpy(idat + out, raw + off, n);
        out += n;
        off += n;
        left -= n;
    }
    for (off = 0; off < pos; off++) {
        s1 = (s1 + raw[off]) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    put_be32(idat + out, (s2 << 16) | s1);
    out += 4;

    put_be32(ihdr, W);
    put_be32(ihdr + 4, H);
    ihdr[8] = 8;
    ihdr[9] = 2;
    ihdr[10] = ihdr[11] = ihdr[12] = 0;

    snprintf(path, sizeof path, "%s/%s.png", g_shots, name);
    f = fopen(path, "wb");
    if (f == NULL) {
        fail("cannot write", path);
        return;
    }
    fwrite(sig, 1, 8, f);
    write_chunk(f, "IHDR", ihdr, sizeof ihdr);
    write_chunk(f, "IDAT", idat, out);
    write_chunk(f, "IEND", ihdr, 0);
    fclose(f);
    g_shots_written++;
}

/* ---- Device API -------------------------------------------------------- */

void *GetVRAMAddress(void)
{
    return g_vram;
}

void Bdisp_PutDisp_DD(void)
{
    memcpy(g_lcd, g_vram, sizeof g_lcd);
}

void EnableStatusArea(int mode)
{
    g_status_area = mode;
}

void Bdisp_EnableColor(int n)
{
    g_color_on = n;
}

unsigned short FrameColor(int mode, unsigned short color)
{
    if (mode == 1)
        g_frame = color;
    return g_frame;
}

void DrawFrame(int color)
{
    g_frame = (unsigned short)color;
    g_frame_drawn = 1;
}

unsigned char GetSetupSetting(unsigned int number)
{
    if (number != 0x14)
        fail("unexpected setup setting read", "");
    return g_modifier;
}

static void check_invariants(const char *where)
{
    int i;

    for (i = 0; i < GUARD; i++) {
        if (g_block[i] != GUARD_VALUE || g_block[GUARD + PIXELS + i] != GUARD_VALUE) {
            fail("VRAM guard band overwritten at", where);
            break;
        }
    }
    if (memcmp(g_lcd, g_vram, sizeof g_lcd) != 0)
        fail("VRAM not presented at", where);
    if (g_status_area != 3 || g_color_on != 1 || g_frame != FRAME_MAGENTA || !g_frame_drawn)
        fail("frame setup is wrong at", where);
}

static void do_menu(void)
{
    unsigned int seed = 12345;
    int i;

    memcpy(g_saved, g_lcd, sizeof g_lcd);
    for (i = 0; i < PIXELS; i++) {
        seed = seed * 1103515245u + 12345u;
        g_vram[i] = (unsigned short)(seed >> 16);
    }
    memcpy(g_lcd, g_vram, sizeof g_lcd);
    g_status_area = 0;
    g_color_on = 0;
    g_frame = 0x001F;
    g_frame_drawn = 0;
    g_menu_check = 1;
}

/* The next whitespace-separated token of the script, skipping comments. */
static char *next_token(void)
{
    static char token[256];
    int n = 0;

    for (;;) {
        while (*g_cursor == ' ' || *g_cursor == '\t' || *g_cursor == '\r' || *g_cursor == '\n')
            g_cursor++;
        if (*g_cursor != '#')
            break;
        while (*g_cursor != '\0' && *g_cursor != '\n')
            g_cursor++;
    }
    if (*g_cursor == '\0')
        return NULL;
    while (*g_cursor != '\0' && *g_cursor != ' ' && *g_cursor != '\t' && *g_cursor != '\r'
           && *g_cursor != '\n') {
        if (n < (int)sizeof token - 1)
            token[n++] = *g_cursor;
        g_cursor++;
    }
    token[n] = '\0';
    return token;
}

static int named_key(const char *t)
{
    static const struct {
        const char *name;
        int key;
    } names[] = {
        { "EXE", KEY_CTRL_EXE },     { "DEL", KEY_CTRL_DEL },     { "AC", KEY_CTRL_AC },
        { "EXIT", KEY_CTRL_EXIT },   { "UP", KEY_CTRL_UP },       { "DOWN", KEY_CTRL_DOWN },
        { "LEFT", KEY_CTRL_LEFT },   { "RIGHT", KEY_CTRL_RIGHT }, { "F1", KEY_CTRL_F1 },
        { "F2", KEY_CTRL_F2 },       { "F3", KEY_CTRL_F3 },       { "F4", KEY_CTRL_F4 },
        { "F5", KEY_CTRL_F5 },       { "F6", KEY_CTRL_F6 },       { "MINUS", KEY_CHAR_MINUS },
        { "PMINUS", KEY_CHAR_PMINUS }, { "DIV", KEY_CHAR_DIV },   { "FRAC", KEY_CHAR_FRAC },
        { "PLUS", KEY_CHAR_PLUS },   { "COMMA", KEY_CHAR_COMMA }, { "I", KEY_CHAR_IMGNRY },
        { "PI", KEY_CHAR_PI },       { "ROOT", KEY_CHAR_ROOT },   { "SHIFT", KEY_CTRL_SHIFT },
    };
    size_t i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(t, names[i].name) == 0)
            return names[i].key;
    return 0;
}

static int char_key(char c)
{
    switch (c) {
    case '-':
        return KEY_CHAR_MINUS;
    case '~':
        return KEY_CHAR_PMINUS;
    case '/':
        return KEY_CHAR_DIV;
    case '|':
        return KEY_CHAR_FRAC;
    case '+':
        return KEY_CHAR_PLUS;
    case ',':
        return KEY_CHAR_COMMA;
    case 'i':
        return KEY_CHAR_IMGNRY;
    case 'p':
        return KEY_CHAR_PI;
    case 'r':
        return KEY_CHAR_ROOT;
    default:
        return (unsigned char)c;
    }
}

static void finish(void)
{
    printf("keys=%ld shots=%d failures=%d\n", g_keys, g_shots_written, g_failures);
    exit(g_failures == 0 ? 0 : 1);
}

int GetKey(int *key)
{
    check_invariants("GetKey");
    if (g_menu_check) {
        g_menu_check = 0;
        if (memcmp(g_saved, g_lcd, sizeof g_lcd) != 0)
            fail("screen differs after return from MENU", "");
    }

    for (;;) {
        char *t;
        int named;

        if (g_pending != NULL) {
            if (*g_pending != '\0') {
                *key = char_key(*g_pending++);
                g_modifier = 0;
                g_keys++;
                return 1;
            }
            /* It points into next_token's buffer, so it must not outlive the token. */
            g_pending = NULL;
        }
        t = next_token();
        if (t == NULL)
            finish();
        if (strcmp(t, "SHOT") == 0) {
            t = next_token();
            if (t == NULL) {
                fail("SHOT with no name", "");
                finish();
            }
            write_png(t);
            continue;
        }
        if (strcmp(t, "KEYS") == 0) {
            t = next_token();
            if (t == NULL || strtol(t, NULL, 10) != g_keys) {
                char got[32];
                snprintf(got, sizeof got, "%ld", g_keys);
                fail("key count differs, actual", got);
            }
            continue;
        }
        if (strcmp(t, "MARK") == 0) {
            memcpy(g_marked, g_lcd, sizeof g_lcd);
            continue;
        }
        if (strcmp(t, "SAME") == 0) {
            if (memcmp(g_marked, g_lcd, sizeof g_lcd) != 0)
                fail("screen differs from the MARK", "");
            continue;
        }
        if (strcmp(t, "DIFFERS") == 0) {
            if (memcmp(g_marked, g_lcd, sizeof g_lcd) == 0)
                fail("screen should differ from the MARK", "");
            continue;
        }
        if (strcmp(t, "FRAME") == 0) {
            t = next_token();
            if (t == NULL || strtol(t, NULL, 16) != g_frame) {
                char got[32];
                snprintf(got, sizeof got, "%04X", g_frame);
                fail("frame colour differs, actual", got);
            }
            continue;
        }
        if (strcmp(t, "MENU") == 0) {
            do_menu();
            *key = 0; /* no key: the add-in only regains control */
            return 1;
        }
        named = named_key(t);
        if (named != 0) {
            *key = named;
            g_modifier = named == KEY_CTRL_SHIFT ? (unsigned char)!g_modifier : 0;
            g_keys++;
            return 1;
        }
        g_pending = t;
    }
}

/* ---- Entry -------------------------------------------------------------- */

int main(int argc, char **argv)
{
    FILE *f;
    long size;
    int i;

    if (argc < 3) {
        puts("usage: ui_host script.txt shots_directory");
        return 2;
    }
    g_shots = argv[2];
    f = fopen(argv[1], "rb");
    if (f == NULL) {
        printf("cannot read %s\n", argv[1]);
        return 2;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    g_script = (char *)malloc((size_t)size + 1);
    if (g_script == NULL || fread(g_script, 1, (size_t)size, f) != (size_t)size) {
        puts("cannot load the script");
        return 2;
    }
    g_script[size] = '\0';
    fclose(f);
    g_cursor = g_script;

    crc_init();
    for (i = 0; i < GUARD; i++)
        g_block[i] = g_block[GUARD + PIXELS + i] = GUARD_VALUE;

    device_main();
    puts("FAIL: device_main returned");
    return 1;
}

/* The frame timer of gfx.c: nothing fires here, so installing it must simply succeed. */
int Timer_Install(int id, void (*handler)(void), int elapse)
{
    (void)id;
    (void)handler;
    (void)elapse;
    return 0;
}

int Timer_Deinstall(int id)
{
    (void)id;
    return 0;
}

int Timer_Start(int id)
{
    (void)id;
    return 0;
}

int Timer_Stop(int id)
{
    (void)id;
    return 0;
}

void SetQuitHandler(void (*handler)(void))
{
    (void)handler;
}
