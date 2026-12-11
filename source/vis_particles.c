/* Particle storm and ribbons. */
#include <math.h>
#include <stdlib.h>

#include "visuals.h"

#define PI     3.14159265f
#define COUNT  1600

typedef struct { float x, y, z, vx, vy, vz; int band; } particle_t;
static particle_t p[COUNT];

static float frand(void) { return (rand() & 0xFFFF) / 32768.0f - 1.0f; }

void draw_particles(const scene_t *s)
{
	static int seeded;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	if (!seeded) {
		for (int i = 0; i < COUNT; i++)
			p[i] = (particle_t){ frand() * 1.5f, frand() * 1.5f, frand() * 1.5f, 0, 0, 0, i % AN_BANDS };
		seeded = 1;
	}
	float dt = s->dt > 0.05f ? 0.05f : s->dt;
	float kick = (a->onset ? 1.2f + a->bass * 2 : 0) + (s->burst ? 4 : 0);
	float swirl = 0.8f + a->mid * 4;
	float damping = expf(-dt * 1.6f);

	gfx_3d(0, 0, 4.2f / s->zoom, 0);
	gfx_model(s->yaw * 2.5f + s->time * 0.15f, s->pitch * 1.5f);
	gfx_additive(1);
	GX_Begin(GX_LINES, GX_VTXFMT0, COUNT * 2);
	for (int i = 0; i < COUNT; i++) {
		particle_t *q = &p[i];
		float r = sqrtf(q->x * q->x + q->y * q->y + q->z * q->z) + 0.01f;
		float band = a->bands[q->band];
		/* each particle is drawn to a shell whose size follows its band */
		float shell = 0.5f + (float)q->band / AN_BANDS * 0.8f + band * 0.9f;
		float pull = (shell - r) * 3.0f / r;
		q->vx += (q->x * pull - q->z * swirl + sinf(q->y * 3 + s->time) * 0.8f) * dt;
		q->vy += (q->y * pull + sinf(q->z * 3 + s->time * 1.3f) * 0.8f) * dt;
		q->vz += (q->z * pull + q->x * swirl + sinf(q->x * 3 - s->time) * 0.8f) * dt;
		if (kick > 0) {
			q->vx += q->x / r * kick + frand() * 0.4f;
			q->vy += q->y / r * kick + frand() * 0.4f;
			q->vz += q->z / r * kick + frand() * 0.4f;
		}
		q->vx *= damping; q->vy *= damping; q->vz *= damping;
		q->x += q->vx * dt; q->y += q->vy * dt; q->z += q->vz * dt;

		rgba_t c = gfx_mix(t->low, t->high, (float)q->band / AN_BANDS + a->beat * 0.4f);
		/* a streak along the velocity */
		gfx_vtx(q->x, q->y, q->z, gfx_alpha(c, 0.45f + band * 0.55f));
		gfx_vtx(q->x - q->vx * 0.07f - 0.012f, q->y - q->vy * 0.07f, q->z - q->vz * 0.07f, gfx_alpha(c, 0.1f));
	}
	GX_End();
	gfx_additive(0);
}

#define RIBBONS 6
#define LENGTH  110

typedef struct { guVector at[LENGTH]; float width[LENGTH]; } ribbon_t;

void draw_ribbons(const scene_t *s)
{
	static ribbon_t rib[RIBBONS];
	static int head;
	static float phase, carry;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;

	/* lay down new points at a fixed rate; the heads move faster when it's loud */
	carry += s->dt * 60;
	while (carry >= 1) {
		carry -= 1;
		phase += (0.6f + a->level * 2.2f + s->pulse * 4) / 60;
		head = (head + 1) % LENGTH;
		for (int r = 0; r < RIBBONS; r++) {
			float o = r * 2 * PI / RIBBONS;
			float band = a->bands[r * (AN_BANDS / RIBBONS)];
			float rad = 0.8f + band * 1.1f;
			rib[r].at[head] = (guVector){
				cosf(phase * 1.3f + o) * rad + sinf(phase * 3.1f + o * 2) * 0.3f,
				sinf(phase * 1.7f + o * 1.5f) * (0.7f + a->mid * 0.8f),
				sinf(phase * 1.3f + o) * rad + cosf(phase * 2.3f + o) * 0.3f,
			};
			rib[r].width[head] = 0.02f + band * 0.22f + a->beat * 0.08f;
		}
	}

	gfx_3d(0, 0, 4.4f / s->zoom, 0);
	gfx_model(s->yaw * 2.5f + s->time * 0.25f, s->pitch * 1.5f);
	gfx_additive(1);
	for (int r = 0; r < RIBBONS; r++) {
		rgba_t base = gfx_mix(t->low, t->high, (float)r / (RIBBONS - 1));
		GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, LENGTH * 2);
		for (int i = 0; i < LENGTH; i++) {
			int k = (head - i + LENGTH) % LENGTH;
			float fade = 1 - (float)i / LENGTH;
			guVector v = rib[r].at[k];
			float w = rib[r].width[k] * fade;
			float twist = i * 0.09f + s->time * 2 + r;
			float wx = cosf(twist) * w * 0.6f, wy = w * sinf(twist), wz = cosf(twist) * w * 0.4f;
			rgba_t c = gfx_alpha(gfx_mix(base, t->accent, fade * fade * a->beat), fade * 0.8f);
			gfx_vtx(v.x - wx, v.y - wy, v.z - wz, c);
			gfx_vtx(v.x + wx, v.y + wy, v.z + wz, gfx_alpha(c, fade * 0.25f));
		}
		GX_End();
	}
	gfx_additive(0);
}
