/* Color palettes: fixed, cycling and custom. Plain C. */
#include <math.h>
#include <stddef.h>

#include "artcolor.h"
#include "visuals.h"

static const theme_t fixed[] = {
	/* name       background top / bottom   low         high        accent */
	{ "Classic",   0x000000FF, 0x06140AFF, 0x10A030FF, 0xB8FF40FF, 0xFFE040FF },
	{ "Neon",      0x07021AFF, 0x1A0630FF, 0x2060FFFF, 0xFF30C0FF, 0x40FFF0FF },
	{ "Fire",      0x0A0200FF, 0x1E0800FF, 0xC01808FF, 0xFFC020FF, 0xFFF4C0FF },
	{ "Ice",       0x01060FFF, 0x082038FF, 0x1868B0FF, 0xA0F0FFFF, 0xFFFFFFFF },
	{ "Sunset",    0x14041EFF, 0x40101CFF, 0x7020A0FF, 0xFF7030FF, 0xFFD860FF },
	{ "Vaporwave", 0x1A0A30FF, 0x0A2838FF, 0xFF71CEFF, 0x01CDFEFF, 0xFFFB96FF },
	{ "Ocean",     0x000812FF, 0x002430FF, 0x0048A0FF, 0x20E0B0FF, 0xD0FFF0FF },
	{ "Candy",     0x1C0818FF, 0x30102CFF, 0xFF4890FF, 0x80E0FFFF, 0xFFF070FF },
	{ "Toxic",     0x040800FF, 0x101C00FF, 0x6000A0FF, 0x80FF00FF, 0xF0FF80FF },
	{ "Gold",      0x0C0800FF, 0x201400FF, 0x805010FF, 0xFFD040FF, 0xFFFFE0FF },
	{ "Mono",      0x000000FF, 0x101014FF, 0x606068FF, 0xE8E8F0FF, 0xFFFFFFFF },
};
#define NFIXED (int)(sizeof(fixed) / sizeof(fixed[0]))

typedef struct { const char *name; float seconds, saturation, spread; } cycle_t;

static const cycle_t cycles[] = {
	/* name           one turn of the wheel, colour strength, low-to-high hue gap */
	{ "Rainbow",      20, 0.95f, 0.22f },
	{ "Slow Drift",   90, 0.80f, 0.12f },
	{ "Pastel Cycle", 40, 0.45f, 0.20f },
	{ "Clash Cycle",  30, 1.00f, 0.50f },
};
#define CYCLES (int)(sizeof(cycles) / sizeof(cycles[0]))

#define TOUR   (NFIXED + CYCLES)          /* fades through the fixed palettes */
#define ALBUM  (TOUR + 1)               /* colours taken from the cover */
#define CUSTOM (ALBUM + 1)

const int theme_count = CUSTOM + 1;

const char *theme_name(int i)
{
	if (i < NFIXED) return fixed[i].name;
	if (i < TOUR) return cycles[i - NFIXED].name;
	return i == TOUR ? "Palette Tour" : i == ALBUM ? "Album Colors" : "Custom";
}

static int clamp255(float v) { return v < 0 ? 0 : v > 255 ? 255 : (int)(v + 0.5f); }

static rgba_t rgb(float r, float g, float b)
{
	return RGBA(clamp255(r), clamp255(g), clamp255(b), 255);
}

static rgba_t blend(rgba_t a, rgba_t b, float t)
{
	float out[3];
	for (int i = 0; i < 3; i++) {
		int shift = 24 - 8 * i;
		float x = (a >> shift) & 255, y = (b >> shift) & 255;
		out[i] = x + (y - x) * t;
	}
	return rgb(out[0], out[1], out[2]);
}

/* hue in turns (any value), saturation and value 0..1 */
static rgba_t hsv(float h, float s, float v)
{
	float c[3];
	h -= floorf(h);
	for (int i = 0; i < 3; i++) {
		float k = fmodf(h * 6 + (i == 0 ? 5 : i == 1 ? 3 : 1), 6);
		float m = k < 4 - k ? k : 4 - k;
		m = m < 0 ? 0 : m > 1 ? 1 : m;
		c[i] = 255 * v * (1 - s * m);
	}
	return rgb(c[0], c[1], c[2]);
}

static rgba_t adjust(const int *c, const custom_t *u)
{
	float grey = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
	float out[3];
	for (int i = 0; i < 3; i++) {
		float v = grey + (c[i] - grey) * u->saturation / 100.0f;
		v = (v - 128) * u->contrast / 100.0f + 128;
		out[i] = v + u->brightness * 2.55f;
	}
	return rgb(out[0], out[1], out[2]);
}

static art_palette_t album_target;
static theme_t album_now;
static int album_have, album_started;
static float album_time;

void theme_set_art(const art_palette_t *p)
{
	album_have = p != NULL;
	if (p) album_target = *p;
}

static void album_theme(float time, theme_t *out)
{
	if (!album_have) {
		*out = fixed[0];
		album_started = 0;
		return;
	}
	float dt = time - album_time;
	album_time = time;
	if (!album_started || dt < 0 || dt > 0.25f) {
		album_started = 1;
		album_now.bg_top = album_target.bg_top;
		album_now.bg_bottom = album_target.bg_bottom;
		album_now.low = album_target.low;
		album_now.high = album_target.high;
		album_now.accent = album_target.accent;
	} else {
		float k = 1 - expf(-dt * 2.5f);        /* a new cover fades in over about a second */
		album_now.bg_top = blend(album_now.bg_top, album_target.bg_top, k);
		album_now.bg_bottom = blend(album_now.bg_bottom, album_target.bg_bottom, k);
		album_now.low = blend(album_now.low, album_target.low, k);
		album_now.high = blend(album_now.high, album_target.high, k);
		album_now.accent = blend(album_now.accent, album_target.accent, k);
	}
	*out = album_now;
}

void theme_get(int i, const custom_t *u, float time, theme_t *out)
{
	if (i < 0 || i >= theme_count) i = 0;
	if (i < NFIXED) {
		*out = fixed[i];
	} else if (i < TOUR) {
		const cycle_t *c = &cycles[i - NFIXED];
		float h = fmodf(time / c->seconds, 1.0f);
		out->bg_top = hsv(h + 0.6f, 0.8f, 0.04f);
		out->bg_bottom = hsv(h + 0.6f, 0.8f, 0.14f);
		out->low = hsv(h, c->saturation, 0.8f);
		out->high = hsv(h + c->spread, c->saturation, 1.0f);
		out->accent = hsv(h + c->spread * 2, c->saturation * 0.6f, 1.0f);
	} else if (i == ALBUM) {
		album_theme(time, out);
	} else if (i == TOUR) {
		float at = fmodf(time / 12.0f, NFIXED);       /* twelve seconds each */
		int from = (int)at, to = (from + 1) % NFIXED;
		float t = at - from;
		t = t < 0.5f ? 0 : (t - 0.5f) * 2;           /* hold, then fade */
		out->bg_top = blend(fixed[from].bg_top, fixed[to].bg_top, t);
		out->bg_bottom = blend(fixed[from].bg_bottom, fixed[to].bg_bottom, t);
		out->low = blend(fixed[from].low, fixed[to].low, t);
		out->high = blend(fixed[from].high, fixed[to].high, t);
		out->accent = blend(fixed[from].accent, fixed[to].accent, t);
	} else {
		out->bg_top = blend(0x000000FF, adjust(u->rgb[CUSTOM_BACKGROUND], u), 0.35f);
		out->bg_bottom = adjust(u->rgb[CUSTOM_BACKGROUND], u);
		out->low = adjust(u->rgb[CUSTOM_LOW], u);
		out->high = adjust(u->rgb[CUSTOM_HIGH], u);
		out->accent = adjust(u->rgb[CUSTOM_ACCENT], u);
	}
	out->name = theme_name(i);
}
