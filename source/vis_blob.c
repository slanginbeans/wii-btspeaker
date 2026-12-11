/*
 * Liquid orb: a sphere whose surface is pushed around by moving waves. Bass
 * swells large lobes, mids twist it, treble ripples it. Lit per vertex.
 */
#include <math.h>

#include "art.h"
#include "visuals.h"

#define PI    3.14159265f
#define LATS  36
#define LONS  56

static guVector dir[LATS + 1][LONS + 1], pos[LATS + 1][LONS + 1];
static float bump[LATS + 1][LONS + 1];
static rgba_t col[LATS + 1][LONS + 1];

static void build_sphere(void)
{
	for (int i = 0; i <= LATS; i++) {
		float th = i * PI / LATS;
		for (int j = 0; j <= LONS; j++) {
			float ph = j * 2 * PI / LONS;
			dir[i][j] = (guVector){ sinf(th) * cosf(ph), cosf(th), sinf(th) * sinf(ph) };
		}
	}
}

static void sub(guVector *r, const guVector *a, const guVector *b)
{
	r->x = a->x - b->x; r->y = a->y - b->y; r->z = a->z - b->z;
}

void draw_blob(const scene_t *s)
{
	static int built;
	static float flow;
	if (!built) { build_sphere(); built = 1; }

	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	int use_art = s->art_shapes && art_ready();
	flow += s->dt * (0.5f + a->soft_mid * 1.1f + s->pulse * 1.2f);

	float big = 0.08f + a->soft_bass * 0.28f + a->soft_beat * 0.08f;
	float twist = 0.04f + a->soft_mid * 0.13f;
	float ripple = a->soft_treble * 0.08f + s->pulse * 0.09f;

	for (int i = 0; i <= LATS; i++)
		for (int j = 0; j <= LONS; j++) {
			guVector d = dir[i][j];
			float n = big * sinf(d.x * 2.3f + flow) * sinf(d.y * 2.1f - flow * 0.8f) * sinf(d.z * 2.6f + flow * 0.6f)
			        + twist * sinf(d.y * 5.0f + d.x * 3.0f + flow * 1.7f)
			        + ripple * sinf(d.x * 9.0f + flow * 1.5f) * sinf(d.z * 9.0f - flow);
			float r = 1.0f + a->soft_level * 0.12f + n;
			bump[i][j] = n;
			pos[i][j] = (guVector){ d.x * r, d.y * r, d.z * r };
		}

	/* normals from neighbours, then lighting in object space with a rotating key light */
	float lx = cosf(s->time * 0.6f - s->yaw) * 0.7f, ly = 0.55f, lz = 0.65f + sinf(s->time * 0.6f) * 0.2f;
	float ll = sqrtf(lx * lx + ly * ly + lz * lz);
	lx /= ll; ly /= ll; lz /= ll;

	for (int i = 0; i <= LATS; i++)
		for (int j = 0; j <= LONS; j++) {
			guVector du, dv, n = dir[i][j];
			if (i > 0 && i < LATS) {
				int jp = j == LONS ? 1 : j + 1, jm = j == 0 ? LONS - 1 : j - 1;
				sub(&du, &pos[i + 1][j], &pos[i - 1][j]);
				sub(&dv, &pos[i][jp], &pos[i][jm]);
				n.x = dv.y * du.z - dv.z * du.y;
				n.y = dv.z * du.x - dv.x * du.z;
				n.z = dv.x * du.y - dv.y * du.x;
				float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
				if (len > 1e-6f) {
					if (n.x * dir[i][j].x + n.y * dir[i][j].y + n.z * dir[i][j].z < 0) len = -len;
					n.x /= len; n.y /= len; n.z /= len;
				} else {
					n = dir[i][j];
				}
			}
			float diff = n.x * lx + n.y * ly + n.z * lz;
			if (diff < 0) diff = 0;
			float spec = diff * diff;
			spec *= spec;
			spec *= spec;
			rgba_t base = gfx_mix(t->low, t->high, 0.45f + bump[i][j] * 2.2f);
			/* with the picture on, only the light shades it: the colors stay its own */
			if (use_art) base = 0xFFFFFFFF;
			rgba_t lit = gfx_mix(0x000000FF, base, 0.2f + diff * 0.8f);
			col[i][j] = gfx_mix(lit, t->accent, spec * 0.8f + a->beat * 0.12f);
		}

	float dist = 3.8f / s->zoom;
	gfx_3d(0, 0, dist, 0);
	gfx_model(s->yaw * 2.5f + s->time * 0.2f, s->pitch * 1.5f);
	float su = 1, tv = 1;
	if (use_art) {
		art_extent(&su, &tv);
		art_bind();
	}
	for (int i = 0; i < LATS; i++) {
		GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, (LONS + 1) * 2);
		for (int j = 0; j <= LONS; j++) {
			float u = su * j / LONS;
			gfx_vtx_uv(pos[i][j].x, pos[i][j].y, pos[i][j].z, col[i][j], u, tv * i / LATS);
			gfx_vtx_uv(pos[i + 1][j].x, pos[i + 1][j].y, pos[i + 1][j].z, col[i + 1][j], u, tv * (i + 1) / LATS);
		}
		GX_End();
	}
	if (use_art) gfx_texture_white();

	/* glowing wire shell just outside the surface */
	gfx_additive(1);
	for (int i = 3; i < LATS; i += 3) {
		float k = 1.05f + a->soft_beat * 0.05f;
		GX_Begin(GX_LINESTRIP, GX_VTXFMT0, LONS + 1);
		for (int j = 0; j <= LONS; j++)
			gfx_vtx(pos[i][j].x * k, pos[i][j].y * k, pos[i][j].z * k, gfx_alpha(t->accent, 0.15f + a->treble * 0.5f));
		GX_End();
	}
	gfx_additive(0);
}
