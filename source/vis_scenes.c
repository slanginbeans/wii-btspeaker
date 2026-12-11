/* Starfield warp (3D) and a synthwave drive (flat, with its own perspective). */
#include <math.h>
#include <stdlib.h>

#include "visuals.h"

#define PI    3.14159265f
#define STARS 700

typedef struct { float x, y, z; int band; } star_t;

static float unit(void) { return (rand() & 0xFFFF) / 65535.0f; }

static void respawn(star_t *s, float z)
{
	/* a ring around the flight path, so none fly straight into the camera */
	float a = unit() * 2 * PI, r = 0.35f + unit() * 4.5f;
	*s = (star_t){ cosf(a) * r, sinf(a) * r, z, rand() % AN_BANDS };
}

void draw_starfield(const scene_t *s)
{
	static star_t stars[STARS];
	static int seeded;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	if (!seeded) {
		for (int i = 0; i < STARS; i++) respawn(&stars[i], -20 + unit() * 23);
		seeded = 1;
	}
	float speed = 2.5f + a->soft_level * 7 + a->soft_beat * 4 + s->pulse * 20;
	float step = speed * (s->dt > 0.05f ? 0.05f : s->dt);
	float tail = 0.03f + speed * 0.05f;

	gfx_3d(s->yaw * 0.8f, s->pitch * 0.8f, 4.0f / s->zoom, 0);
	gfx_additive(1);
	GX_Begin(GX_LINES, GX_VTXFMT0, STARS * 2);
	for (int i = 0; i < STARS; i++) {
		star_t *p = &stars[i];
		p->z += step;
		if (p->z > 3) respawn(p, -20);
		float near = (p->z + 20) / 23;
		rgba_t c = gfx_mix(t->low, t->accent, a->soft_bands[p->band]);
		gfx_vtx(p->x, p->y, p->z, gfx_alpha(c, near));
		gfx_vtx(p->x, p->y, p->z - tail, gfx_alpha(c, 0));
	}
	GX_End();
	gfx_additive(0);
}

#define HORIZON 200.0f

/* a mountain ridge whose peaks follow the spectrum, open in the middle for the road */
static void ridge(const scene_t *s, float height, float base, rgba_t fill, rgba_t edge)
{
	const analysis_t *a = s->a;
	float x[33], y[33], shift = s->yaw * 30;
	for (int i = 0; i <= 32; i++) {
		float side = fabsf(i - 16) / 16.0f;
		int band = (int)((1 - side) * (AN_BANDS - 1));
		float rough = 0.6f + 0.4f * sinf(i * 2.7f + base);
		x[i] = i * gfx_w / 32.0f + shift;
		y[i] = base - side * (14 + rough * height * (0.35f + a->soft_bands[band]));
	}
	GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 33 * 2);
	for (int i = 0; i <= 32; i++) {
		gfx_vtx(x[i], y[i], 0, fill);
		gfx_vtx(x[i], base, 0, fill);
	}
	GX_End();
	for (int i = 0; i < 32; i++) gfx_line(x[i], y[i], x[i + 1], y[i + 1], 2, edge);
}

void draw_synthwave(const scene_t *s)
{
	static float scroll;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	float cx = gfx_w * 0.5f - s->yaw * 120;
	scroll = fmodf(scroll + s->dt * (1.2f + a->soft_level * 4 + s->pulse * 6), 1.0f);

	gfx_2d();
	/* sun, cut into stripes toward the bottom */
	float radius = (86 + a->soft_bass * 26) * s->zoom, sy = HORIZON - radius * 0.45f;
	for (float dy = -radius; dy < HORIZON - sy; dy += 4) {
		float f = (dy + radius) / (radius * 2);
		if (f > 0.5f && fmodf(dy + scroll * 12 + 400, 12) < (f - 0.5f) * 14) continue;
		float half = sqrtf(radius * radius - dy * dy);
		rgba_t c = gfx_mix(t->accent, t->high, f * 1.4f);
		gfx_rect(gfx_w * 0.5f - half - s->yaw * 40, sy + dy, half * 2, 4, c, c);
	}
	ridge(s, 90, HORIZON, gfx_mix(t->bg_bottom, t->low, 0.25f), t->low);
	ridge(s, 45, HORIZON, t->bg_top, gfx_mix(t->low, t->high, 0.5f));

	/* road grid */
	gfx_rect(0, HORIZON, gfx_w, gfx_h - HORIZON, t->bg_top, t->bg_bottom);
	rgba_t grid = gfx_mix(t->high, t->accent, a->soft_beat);
	for (int k = 1; k <= 14; k++) {
		float z = k - scroll;
		float y = HORIZON + 170 / z;
		if (y < gfx_h) gfx_line(0, y, gfx_w, y, 1 + 2 / z, gfx_alpha(grid, 1.2f - z / 14));
	}
	for (int i = -12; i <= 12; i++)
		gfx_line(cx + i * 6, HORIZON, cx + i * 95, gfx_h, 1.5f, gfx_alpha(grid, 0.55f));
	gfx_line(0, HORIZON, gfx_w, HORIZON, 3, t->accent);
}
