/* Picks a palette out of the album cover. Plain C, tested on PC. */
#ifndef ARTCOLOR_H
#define ARTCOLOR_H

#include <stdint.h>

#define ARTCOLOR_BINS 12

typedef struct { uint32_t bg_top, bg_bottom, low, high, accent; } art_palette_t;  /* 0xRRGGBBAA */

typedef struct {
	float weight[ARTCOLOR_BINS], r[ARTCOLOR_BINS], g[ARTCOLOR_BINS], b[ARTCOLOR_BINS];
	float colourful, lum;
	long count;
} artcolor_t;

void artcolor_begin(artcolor_t *c);
void artcolor_add(artcolor_t *c, int r, int g, int b);
/* Always fills 'out' (grey tones for a grey cover). Returns 0 if nothing was added. */
int  artcolor_finish(const artcolor_t *c, art_palette_t *out);

#endif
