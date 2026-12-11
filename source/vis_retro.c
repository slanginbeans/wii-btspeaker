/* Kaleidoscope, a dancer, and a tape deck with VU meters. All drawn flat. */
#include <math.h>
#include <stdio.h>

#include "visuals.h"

#define PI 3.14159265f

static void disc(float x, float y, float r, rgba_t middle, rgba_t edge)
{
	GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 25 * 2);
	for (int i = 0; i <= 24; i++) {
		float a = i * 2 * PI / 24;
		gfx_vtx(x, y, 0, middle);
		gfx_vtx(x + cosf(a) * r, y + sinf(a) * r, 0, edge);
	}
	GX_End();
}

static void triangle(float x0, float y0, float x1, float y1, float x2, float y2, rgba_t c)
{
	GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 3);
	gfx_vtx(x0, y0, 0, c);
	gfx_vtx(x1, y1, 0, c);
	gfx_vtx(x2, y2, 0, c);
	GX_End();
}

#define WEDGES 12

void draw_kaleidoscope(const scene_t *s)
{
	static float spin;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	float cx = gfx_w * 0.5f + s->yaw * 60, cy = 200 + s->pitch * 50;
	spin += s->dt * (0.15f + a->soft_mid * 0.5f + s->pulse * 2);

	gfx_2d();
	gfx_additive(1);
	for (int i = 0; i < AN_BANDS; i += 2) {
		float v = a->soft_bands[i];
		float r = (16 + i * 6.5f) * s->zoom;
		float off = (0.5f + 0.45f * sinf(i * 0.7f + spin * 2) + a->wave[i * 6] * 0.2f) * PI / WEDGES;
		float size = (5 + v * 30) * s->zoom;
		rgba_t c = gfx_alpha(gfx_mix(t->low, i % 4 ? t->high : t->accent, (float)i / AN_BANDS + v * 0.3f), 0.25f + v * 0.5f);
		for (int w = 0; w < WEDGES; w++) {
			/* every second wedge is a mirror image */
			float ang = spin * (i % 4 ? 0.4f : -0.3f) + w * 2 * PI / WEDGES + (w & 1 ? -off : off);
			float ux = cosf(ang), uy = sinf(ang);
			float x = cx + ux * r, y = cy + uy * r;
			triangle(x + ux * size, y + uy * size, x - uy * size * 0.5f, y + ux * size * 0.5f,
			         x + uy * size * 0.5f, y - ux * size * 0.5f, c);
		}
	}
	disc(cx, cy, 10 + a->soft_beat * 22, t->accent, gfx_alpha(t->accent, 0));
	gfx_additive(0);
}

/* limb angles in radians from straight down; positive swings to screen right */
typedef struct { float lean, la, lf, ra, rf, lt, ls, rt, rs; } pose_t;

static const pose_t poses[] = {
	{  0.00f, -1.2f, -2.8f,  1.2f,  2.8f, -0.25f,  0.00f,  0.25f,  0.00f },
	{  0.18f, -2.6f, -2.9f,  0.5f,  1.7f, -0.10f,  0.05f,  0.55f, -0.10f },
	{ -0.18f, -0.5f, -1.7f,  2.6f,  2.9f, -0.55f,  0.10f,  0.10f, -0.05f },
	{  0.00f, -1.6f, -1.6f,  1.6f,  1.6f, -0.45f,  0.15f,  0.45f, -0.15f },
	{  0.10f,  0.6f,  2.4f,  2.3f,  3.1f, -0.20f,  0.30f,  0.20f, -0.30f },
	{ -0.10f, -2.3f, -3.1f, -0.6f, -2.4f, -0.20f,  0.30f,  0.20f, -0.30f },
};
#define POSES (int)(sizeof(poses) / sizeof(poses[0]))

/* draws a limb segment and returns its far end through x and y */
static void limb(float *x, float *y, float angle, float len, float width, rgba_t c)
{
	float nx = *x + sinf(angle) * len, ny = *y + cosf(angle) * len;
	gfx_line(*x, *y, nx, ny, width, c);
	disc(nx, ny, width * 0.5f, c, c);
	*x = nx;
	*y = ny;
}

void draw_dancer(const scene_t *s)
{
	static pose_t now;
	static int pose, beats;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;

	if (a->onset || s->burst) pose = (pose + 1 + (beats++ & 1) * 2) % POSES;
	/* glide into the new pose instead of snapping */
	float k = 1 - expf(-s->dt * 11);
	float *v = &now.lean;
	const float *to = &poses[pose].lean;
	for (int i = 0; i < 9; i++) v[i] += (to[i] - v[i]) * k;

	gfx_2d();
	/* spotlights */
	gfx_additive(1);
	for (int i = 0; i < 4; i++) {
		float top = gfx_w * (0.12f + i * 0.253f);
		float aim = top + sinf(s->time * (0.7f + i * 0.23f) + i * 2) * 170;
		rgba_t c = gfx_alpha(i & 1 ? t->high : t->low, 0.08f + a->soft_bands[i * 8] * 0.2f);
		triangle(top, 0, aim - 55, 345, aim + 55, 345, c);
	}
	gfx_additive(0);
	/* light-up dance floor */
	for (int row = 0; row < 2; row++)
		for (int col = 0; col < 12; col++) {
			float w = gfx_w / 12.0f;
			float h = a->soft_bands[(col * 5 + row * 13) % AN_BANDS];
			rgba_t c = gfx_mix(t->bg_bottom, (col + row) & 1 ? t->high : t->low, h);
			gfx_rect(col * w + 2, 308 + row * 28, w - 4, 25, c, c);
		}

	float size = s->zoom;
	float hip_x = gfx_w * 0.5f + s->yaw * 150 + sinf(now.lean) * 30;
	float hip_y = 318 - 112 * size + a->soft_beat * 14;
	rgba_t skin = gfx_mix(t->accent, 0xFFFFFFFF, 0.2f), shirt = t->high, legs = t->low;

	float sx = hip_x + sinf(now.lean) * 80 * size, sy = hip_y - cosf(now.lean) * 80 * size;
	gfx_line(hip_x, hip_y, sx, sy, 30 * size, shirt);
	disc(hip_x, hip_y, 15 * size, legs, legs);
	disc(sx, sy, 15 * size, shirt, shirt);
	disc(sx + sinf(now.lean) * 34 * size, sy - cosf(now.lean) * 34 * size, 22 * size, skin, skin);

	float x = sx, y = sy;
	limb(&x, &y, now.la, 46 * size, 14 * size, shirt);
	limb(&x, &y, now.lf, 44 * size, 11 * size, skin);
	x = sx; y = sy;
	limb(&x, &y, now.ra, 46 * size, 14 * size, shirt);
	limb(&x, &y, now.rf, 44 * size, 11 * size, skin);
	x = hip_x - 8 * size; y = hip_y;
	limb(&x, &y, now.lt, 58 * size, 18 * size, legs);
	limb(&x, &y, now.ls, 56 * size, 14 * size, legs);
	x = hip_x + 8 * size; y = hip_y;
	limb(&x, &y, now.rt, 58 * size, 18 * size, legs);
	limb(&x, &y, now.rs, 56 * size, 14 * size, legs);
}

static void vu_meter(float x, float y, float w, float level, const char *name, const theme_t *t)
{
	gfx_rect(x, y, w, 104, 0xF0E8C8FF, 0xC8BC90FF);
	float cx = x + w * 0.5f, cy = y + 112;
	for (int i = 0; i <= 12; i++) {
		float a = -0.8f + i * 1.6f / 12;
		rgba_t c = i > 9 ? 0xC02010FF : 0x302818FF;
		gfx_line(cx + sinf(a) * 82, cy - cosf(a) * 82, cx + sinf(a) * 92, cy - cosf(a) * 92, 3, c);
	}
	float a = -0.8f + level * 1.6f;
	gfx_line(cx, cy - 14, cx + sinf(a) * 88, cy - cosf(a) * 88, 2.5f, 0x101010FF);
	gfx_text(cx - gfx_text_width(1, name) * 0.5f, y + 82, 1, 0x302818FF, name);
	gfx_line(x, y + 104, x + w, y + 104, 4, t->low);
}

static void reel(float x, float y, float turn, float tape)
{
	disc(x, y, tape, 0x3A2418FF, 0x28180FFF);
	disc(x, y, 24, 0xE8E8E8FF, 0xB0B0B8FF);
	disc(x, y, 9, 0x101014FF, 0x101014FF);
	for (int i = 0; i < 3; i++) {
		float a = turn + i * 2 * PI / 3;
		gfx_line(x + cosf(a) * 9, y + sinf(a) * 9, x + cosf(a) * 22, y + sinf(a) * 22, 5, 0x404048FF);
	}
}

void draw_tape_deck(const scene_t *s)
{
	static float turn, wound, low, high;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;
	float cx = gfx_w * 0.5f;

	/* the reels only turn while there is sound */
	if (a->level > 0.02f) {
		turn += s->dt * (2.5f + s->pulse * 10);
		wound = fmodf(wound + s->dt / 240, 1.0f);
	}
	/* needles have some weight */
	low += (a->bass - low) * (1 - expf(-s->dt * 14));
	high += (a->treble - high) * (1 - expf(-s->dt * 14));

	gfx_2d();
	float meter = 190;
	vu_meter(cx - meter - 14, 36, meter, low, "BASS", t);
	vu_meter(cx + 14, 36, meter, high, "TREBLE", t);

	float x = cx - 170, y = 158 + a->soft_beat * 3;
	gfx_rect(x, y, 340, 200, 0x50545EFF, 0x202228FF);
	gfx_rect(x + 14, y + 12, 312, 150, gfx_mix(t->high, 0xFFFFFFFF, 0.55f), gfx_mix(t->low, 0xFFFFFFFF, 0.4f));
	gfx_rect(x + 14, y + 66, 312, 10, t->low, t->low);
	gfx_rect(x + 14, y + 76, 312, 10, t->high, t->high);

	char line[36];
	snprintf(line, sizeof(line), "%.34s", s->title && s->title[0] ? s->title : "MIXTAPE VOL. 1");
	gfx_text(cx - gfx_text_width(1, line) * 0.5f, y + 20, 1, 0x101018FF, line);
	snprintf(line, sizeof(line), "%.34s", s->artist && s->artist[0] ? s->artist : "side A");
	gfx_text(cx - gfx_text_width(1, line) * 0.5f, y + 42, 1, 0x303040FF, line);

	gfx_rect(x + 60, y + 88, 220, 68, 0x14161CFF, 0x282C34FF);
	reel(x + 106, y + 122, turn, 46 - wound * 18);
	reel(x + 234, y + 122, turn * 0.8f, 28 + wound * 18);
	gfx_rect(x + 150, y + 106, 40, 32, 0x60402880, 0x60402880);

	gfx_rect(x + 60, y + 170, 220, 30, 0x383C46FF, 0x2A2D35FF);
	for (int i = 0; i < 4; i++) disc(x + 100 + i * 47, y + 184, 6, 0x08080AFF, 0x08080AFF);
}
