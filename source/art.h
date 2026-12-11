/* The current song's album art. */
#ifndef ART_H
#define ART_H

#include "artcolor.h"

/* Replaces the picture with a JPEG, or removes it when len is 0. Call between
 * frames. Returns 0 if the data could not be decoded. */
int art_set(const unsigned char *jpeg, int len);
int art_ready(void);
/* Draws it as a square in 2D pixel coordinates; the tint multiplies its colors. */
void art_draw(float x, float y, float size);
void art_draw_tint(float x, float y, float size, unsigned tint);
/* For drawing shapes with it: use as the texture, and the largest texture
 * coordinates it covers. Go back with gfx_texture_white. */
void art_bind(void);
void art_extent(float *s, float *t);
/* The colours of the cover. Returns 0 when there is no cover. */
int art_palette(art_palette_t *out);

#endif
