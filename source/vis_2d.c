/* Waveform, spectrum bars and radial spectrum. The sticks tilt and zoom them. */
#include <math.h>

#include "art.h"
#include "visuals.h"

#define PI 3.14159265f

void draw_waveform(const scene_t *s)
{
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	float cx = gfx_w * 0.5f, cy = 215 + s->pitch * 60;
	float width = gfx_w * 0.92f * s->zoom, amp = (140 + 60 * s->pulse) * s->zoom;

	gfx_2d();
	/* scope grid */
	rgba_t grid = gfx_alpha(t->low, 0.25f);
	for (int i = 0; i <= 10; i++) {
		float x = gfx_w * (0.04f + i * 0.092f);
		gfx_line(x, 60, x, 370, 1, grid);
	}
	for (int i = 0; i <= 6; i++) {
		float y = 60 + i * 310 / 6.0f;
		gfx_line(gfx_w * 0.04f, y, gfx_w * 0.96f, y, 1, grid);
	}

	gfx_additive(1);
	/* a wide faint pass for glow, then the trace */
	const float widths[3] = { 14, 6, 2.5f }, alphas[3] = { 0.12f, 0.3f, 1.0f };
	for (int pass = 0; pass < 3; pass++) {
		rgba_t c = gfx_alpha(gfx_mix(t->low, t->high, a->level + a->beat * 0.4f), alphas[pass]);
		float px = 0, py = 0;
		for (int i = 0; i < AN_WAVE; i++) {
			float u = (float)i / (AN_WAVE - 1) - 0.5f;
			float x = cx + u * width;
			float y = cy + a->wave[i] * amp + u * s->yaw * 120;
			if (i) gfx_line(px, py, x, y, widths[pass] * (1 + a->beat * 0.6f), c);
			px = x;
			py = y;
		}
	}
	gfx_additive(0);
}

void draw_spectrum(const scene_t *s)
{
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	float width = gfx_w * 0.9f * s->zoom;
	float left = (gfx_w - width) * 0.5f, slot = width / AN_BANDS;
	float base = 300 + s->pitch * 40, max_h = 240 * s->zoom;

	gfx_2d();
	for (int i = 0; i < AN_BANDS; i++) {
		float x = left + i * slot + slot * 0.1f, w = slot * 0.8f;
		float lean = (i - AN_BANDS / 2) * s->yaw * 2.5f;
		/* stacked LED segments */
		int lit = (int)(a->bands[i] * 24 + 0.5f);
		for (int k = 0; k < lit; k++) {
			float y = base + lean - (k + 1) * max_h / 24;
			rgba_t c = gfx_mix(t->low, t->high, k / 20.0f + s->pulse);
			gfx_rect(x, y + 2, w, max_h / 24 - 2, c, c);
			/* reflection */
			if (k < 8)
				gfx_rect(x, base + lean + 4 + k * max_h / 48, w, max_h / 48 - 1,
				         gfx_alpha(c, 0.3f - k * 0.035f), gfx_alpha(c, 0.3f - k * 0.035f));
		}
		gfx_rect(x, base + lean - a->peaks[i] * max_h - 5, w, 3, t->accent, t->accent);
	}
}

void draw_radial(const scene_t *s)
{
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	float cx = gfx_w * 0.5f + s->yaw * 80, cy = 210 + s->pitch * 60;
	float inner = (60 + 25 * a->beat + 30 * s->pulse) * s->zoom;
	float spin = s->time * 0.25f;

	gfx_2d();
	if (s->art_center && art_ready()) {
		float side = inner * 1.15f;       /* inside the waveform ring */
		art_draw(cx - side * 0.5f, cy - side * 0.5f, side);
	}
	gfx_additive(1);
	for (int i = 0; i < AN_BANDS * 2; i++) {
		/* mirrored, so the ring is symmetrical */
		int b = i < AN_BANDS ? i : AN_BANDS * 2 - 1 - i;
		float ang = spin + i * PI / AN_BANDS;
		float c = cosf(ang), sn = sinf(ang);
		float r1 = inner + 4 + a->bands[b] * 150 * s->zoom;
		rgba_t col = gfx_mix(t->low, t->high, (float)b / AN_BANDS + a->beat * 0.3f);
		gfx_line(cx + c * inner, cy + sn * inner, cx + c * r1, cy + sn * r1, 7 * s->zoom, col);
		float pr = inner + 10 + a->peaks[b] * 150 * s->zoom;
		gfx_line(cx + c * pr, cy + sn * pr, cx + c * (pr + 4), cy + sn * (pr + 4), 5, gfx_alpha(t->accent, 0.8f));
	}
	/* inner ring shaped by the waveform */
	float px = 0, py = 0;
	for (int i = 0; i <= 128; i++) {
		float ang = i * 2 * PI / 128 - spin * 2;
		float r = inner * 0.8f + a->wave[(i % 128) * 2] * inner * 0.7f;
		float x = cx + cosf(ang) * r, y = cy + sinf(ang) * r;
		if (i) gfx_line(px, py, x, y, 2.5f, t->accent);
		px = x;
		py = y;
	}
	gfx_additive(0);
}
