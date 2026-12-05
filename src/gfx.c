#include "gfx.h"

#include <fxcg/display.h>
#include <fxcg/system.h>

#include "glyph.h"

/* The setup setting that holds the keyboard's modifier state, and its SHIFT value. */
#define SETUP_MODIFIER 0x14
#define MODIFIER_SHIFT 0x01

/* The LCD frame round the VRAM area: a solid magenta border. */
#define FRAME_COLOR GFX_RGB(255, 0, 255)

static unsigned short *g_vram;

void gfx_begin(void)
{
    EnableStatusArea(3);
    Bdisp_EnableColor(1);
    FrameColor(1, FRAME_COLOR);
    DrawFrame(FRAME_COLOR);
    g_vram = (unsigned short *)GetVRAMAddress();
}

unsigned short *gfx_vram(void)
{
    return g_vram;
}

void gfx_rect(int x, int y, int w, int h, unsigned short color)
{
    int x1 = x + w;
    int y1 = y + h;
    int row, col;

    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x1 > GFX_W)
        x1 = GFX_W;
    if (y1 > GFX_H)
        y1 = GFX_H;
    for (row = y; row < y1; row++) {
        unsigned short *line = g_vram + row * GFX_W;
        for (col = x; col < x1; col++)
            line[col] = color;
    }
}

void gfx_clear(unsigned short color)
{
    gfx_rect(0, 0, GFX_W, GFX_H, color);
}

void gfx_text(int x, int y, const char *text, int len, unsigned short color)
{
    glyph_text(g_vram, GFX_W, GFX_W, GFX_H, x, y, text, len, color);
}

void gfx_str(int x, int y, const char *text, unsigned short color)
{
    int len = 0;

    while (text[len] != '\0')
        len++;
    gfx_text(x, y, text, len, color);
}

void gfx_present(void)
{
    Bdisp_PutDisp_DD();
}

int gfx_shift_on(void)
{
    return GetSetupSetting(SETUP_MODIFIER) == MODIFIER_SHIFT;
}
