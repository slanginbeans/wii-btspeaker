#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "artcolor.h"

void artcolor_begin(artcolor_t *c) { memset(c, 0, sizeof(*c)); }

static void to_hsv(float r, float g, float b, float *h, float *s, float *v)
{
	float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
	*v = mx;
	*s = mx > 0 ? d / mx : 0;
	if (d <= 0) { *h = 0; return; }
	if (mx == r) *h = fmodf((g - b) / d + 6, 6);
	else if (mx == g) *h = (b - r) / d + 2;
	else *h = (r - g) / d + 4;
	*h /= 6;
}

static uint32_t from_hsv(float h, float s, float v)
{
	h -= floorf(h);
	s = s < 0 ? 0 : s > 1 ? 1 : s;
	v = v < 0 ? 0 : v > 1 ? 1 : v;
	float f = h * 6, k = floorf(f), p = v * (1 - s), q = v * (1 - s * (f - k)), t = v * (1 - s * (1 - (f - k)));
	float r, g, b;
	switch ((int)k % 6) {
	case 0: r = v; g = t; b = p; break;
	case 1: r = q; g = v; b = p; break;
	case 2: r = p; g = v; b = t; break;
	case 3: r = p; g = q; b = v; break;
	case 4: r = t; g = p; b = v; break;
	default: r = v; g = p; b = q; break;
	}
	return (uint32_t)(r * 255 + 0.5f) << 24 | (uint32_t)(g * 255 + 0.5f) << 16 | (uint32_t)(b * 255 + 0.5f) << 8 | 255;
}

void artcolor_add(artcolor_t *c, int r8, int g8, int b8)
{
	float r = r8 / 255.0f, g = g8 / 255.0f, b = b8 / 255.0f, h, s, v;
	to_hsv(r, g, b, &h, &s, &v);
	c->count++;
	c->lum += 0.3f * r + 0.59f * g + 0.11f * b;
	if (s < 0.25f || v < 0.2f) return;            /* greys and darks say nothing about colour */
	float w = s * v;
	int bin = (int)(h * ARTCOLOR_BINS) % ARTCOLOR_BINS;
	c->weight[bin] += w;
	c->r[bin] += r * w;
	c->g[bin] += g * w;
	c->b[bin] += b * w;
	c->colourful += 1;
}

/* hue of a bin's average colour, and how strong it is */
static void bin_colour(const artcolor_t *c, int bin, float *h, float *s)
{
	float w = c->weight[bin], v;
	if (w <= 0) { *h = bin / (float)ARTCOLOR_BINS; *s = 0; return; }
	to_hsv(c->r[bin] / w, c->g[bin] / w, c->b[bin] / w, h, s, &v);
}

int artcolor_finish(const artcolor_t *c, art_palette_t *out)
{
	if (!c->count) return 0;
	if (c->colourful < c->count * 0.03f) {
		/* a grey cover: grey tones that follow its brightness */
		float l = c->lum / c->count, top = 0.55f + l * 0.45f;
		out->bg_top = from_hsv(0, 0, 0.02f);
		out->bg_bottom = from_hsv(0, 0, 0.06f + l * 0.08f);
		out->low = from_hsv(0, 0, top * 0.45f);
		out->high = from_hsv(0, 0, top);
		out->accent = from_hsv(0, 0, 1);
		return 1;
	}
	int a = 0;
	for (int i = 1; i < ARTCOLOR_BINS; i++) if (c->weight[i] > c->weight[a]) a = i;
	/* a second colour from a different part of the wheel, if the cover has one */
	int b = -1;
	for (int i = 0; i < ARTCOLOR_BINS; i++) {
		int gap = abs(i - a);
		if (gap > ARTCOLOR_BINS / 2) gap = ARTCOLOR_BINS - gap;
		if (gap >= 2 && c->weight[i] >= c->weight[a] * 0.2f && (b < 0 || c->weight[i] > c->weight[b])) b = i;
	}
	float ha, sa, hb, sb;
	bin_colour(c, a, &ha, &sa);
	sa = sa < 0.55f ? 0.55f : sa;
	out->bg_top = from_hsv(ha, sa, 0.04f);
	out->bg_bottom = from_hsv(ha, sa, 0.15f);
	out->low = from_hsv(ha, sa, 0.62f);
	out->high = from_hsv(ha + 0.03f, sa * 0.8f, 1.0f);
	if (b >= 0) {
		bin_colour(c, b, &hb, &sb);
		out->accent = from_hsv(hb, sb < 0.6f ? 0.6f : sb, 1.0f);
	} else {
		out->accent = from_hsv(ha + 0.08f, 0.25f, 1.0f);
	}
	return 1;
}
