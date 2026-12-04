#ifndef GUI_FONT_ATLAS_H
#define GUI_FONT_ATLAS_H

/* 8x16 bitmap font atlas, ASCII 32..126. Original work.
 * fb points at an ARGB 32-bit framebuffer, pitch = pixels per row,
 * scale = integer multiplier (1 = 8x16, 2 = 16x32, …). */
void gui_font_draw(unsigned int *fb, int pitch, int x, int y,
                   const char *s, unsigned int color_argb, int scale);

#endif
