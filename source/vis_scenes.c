/* Starfield warp: flying through stars that stretch with the music. */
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

