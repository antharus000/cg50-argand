/*
 * glyph: 9x15 text into any RGB565 buffer. gfx draws its text through this, and so
 * does plot, so there is one copy of the font. No device headers.
 */
#ifndef GLYPH_API_H
#define GLYPH_API_H

#define GLYPH_W 9
#define GLYPH_H 15

/*
 * Draw `len` bytes with the top left of the first cell at (x, y) of a buffer of
 * w x h visible pixels, with `stride` pixels from one row to the next. The background
 * stays clear, everything clips, and a byte the font lacks shows as a hollow box.
 * One byte is one 9 px column, including the symbols 0x80 to 0x87.
 */
void glyph_text(unsigned short *buf, int stride, int w, int h, int x, int y, const char *text,
                int len, unsigned short color);

#endif
