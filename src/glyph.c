#include "glyph.h"

#include "font9x15.h"

static void put(unsigned short *buf, int stride, int w, int h, int x, int y, unsigned short color)
{
    if (x >= 0 && x < w && y >= 0 && y < h)
        buf[y * stride + x] = color;
}

static void draw_box(unsigned short *buf, int stride, int w, int h, int x, int y,
                     unsigned short color)
{
    int i;

    for (i = 1; i < 8; i++) {
        put(buf, stride, w, h, x + i, y + 2, color);
        put(buf, stride, w, h, x + i, y + 11, color);
    }
    for (i = 2; i < 12; i++) {
        put(buf, stride, w, h, x + 1, y + i, color);
        put(buf, stride, w, h, x + 7, y + i, color);
    }
}

void glyph_text(unsigned short *buf, int stride, int w, int h, int x, int y, const char *text,
                int len, unsigned short color)
{
    int i, gy, gx;

    for (i = 0; i < len; i++) {
        unsigned int c = (unsigned char)text[i];
        const unsigned short *rows;
        int cx = x + i * GLYPH_W;

        if (c >= FONT_ASCII_FIRST && c <= FONT_ASCII_LAST)
            rows = font9x15[c - FONT_ASCII_FIRST];
        else if (c >= FONT_SYM_FIRST && c <= FONT_SYM_LAST)
            rows = font9x15[FONT_IDX_SYM + (c - FONT_SYM_FIRST)];
        else {
            draw_box(buf, stride, w, h, cx, y, color);
            continue;
        }
        for (gy = 0; gy < FONT_H; gy++) {
            unsigned int bits = rows[gy];
            for (gx = 0; gx < FONT_W; gx++)
                if (bits & (0x8000u >> gx))
                    put(buf, stride, w, h, cx + gx, y + gy, color);
        }
    }
}
