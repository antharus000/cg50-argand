/*
 * gfx: pixels, rectangles and 9x15 text drawn straight into the VRAM, so a host
 * screenshot matches the device pixel for pixel. Everything clips to the screen.
 */
#ifndef GFX_API_H
#define GFX_API_H

#define GFX_W 384
#define GFX_H 216
#define GFX_CHAR_W 9
#define GFX_CHAR_H 15

/* RGB565 from 8-bit channels. */
#define GFX_RGB(r, g, b) \
    ((unsigned short)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/*
 * Prepare a frame: status area off, colour on, the LCD frame round the VRAM area in
 * solid magenta, and a fresh VRAM pointer. Call before each full redraw, because the
 * OS may have changed any of these while it was in control during GetKey.
 */
void gfx_begin(void);

/* The VRAM as gfx_begin found it, GFX_W pixels to the row, for drawing plots into. */
unsigned short *gfx_vram(void);

void gfx_clear(unsigned short color);
void gfx_rect(int x, int y, int w, int h, unsigned short color);

/*
 * Draw `len` bytes at (x, y), the top left of the first cell, with a clear
 * background. One byte is one 9 px column, including the symbols 0x80 to 0x87.
 * A byte the font lacks shows as a hollow box, never as nothing.
 */
void gfx_text(int x, int y, const char *text, int len, unsigned short color);

/* Same, for a NUL-terminated string. */
void gfx_str(int x, int y, const char *text, unsigned short color);

/* Copy the VRAM to the LCD. */
void gfx_present(void);

/*
 * Whether SHIFT is waiting for its next key. Its mark in the OS's status area is off, so
 * the editor shows its own. It is seen only when something redraws: at a GetKey return.
 */
int gfx_shift_on(void);

#endif
