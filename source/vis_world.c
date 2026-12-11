/* Terrain and tunnel: the spectrum's recent history, flowing toward you. */
#include <math.h>

#include "art.h"
#include "visuals.h"

#define PI    3.14159265f
#define ROWS  40
#define COLS  AN_BANDS

/* history[head] is the newest row */
static float history[ROWS][COLS];
static float beats[ROWS];
static int head;
static float scroll;
static int with_art;                 /* drawing with the cover as the surface */
static float art_s, art_t;

static rgba_t grey(float v)
{
	unsigned g = (unsigned)(255 * (v < 0 ? 0 : v > 1 ? 1 : v));
	return g << 24 | g << 16 | g << 8 | 255;
}

static void advance(const scene_t *s)
{
	scroll += s->dt * 14;                /* rows per second */
	while (scroll >= 1) {
		scroll -= 1;
		head = (head + 1) % ROWS;
		for (int i = 0; i < COLS; i++) history[head][i] = s->a->soft_bands[i];
		beats[head] = s->a->beat;
	}
}

/* age 0 = newest */
static int row(int age) { return (head - age + ROWS) % ROWS; }

static void terrain_vtx(const scene_t *s, int age, int c, int wire)
{
	/* mirrored: bass in the middle, treble at both edges */
	int band = c < COLS ? COLS - 1 - c : c - COLS;
	float h = history[row(age)][band];
	float x = (c - COLS + 0.5f) * 0.14f;
	/* rows are born far away and travel toward the camera */
	float z = -7.5f + (age + scroll) * 0.25f;
	float y = h * h * (1.3f + s->pulse) - 0.9f + (wire ? 0.01f : 0);
	float far = (float)(ROWS - 1 - age) / ROWS;
	float fade = 1 - far * far * 0.9f;   /* far rows (just born) are dim */
	rgba_t colr = gfx_mix(s->theme->low, s->theme->high, h * 1.3f);
	if (wire) colr = gfx_mix(colr, s->theme->accent, beats[row(age)] * 0.7f);
	else colr = gfx_mix(0x000000FF, colr, 0.15f + h * 0.4f);
	if (with_art && !wire) {
		/* the picture is the ground: light and distance shade it */
		float v = 1 - (age + scroll) / ROWS;
		gfx_vtx_uv(x, y, z, grey((0.3f + h * 0.7f) * fade), art_s * c / (COLS * 2), art_t * v);
		return;
	}
	gfx_vtx(x, y, z, gfx_mix(s->theme->bg_bottom, colr, fade));
}

void draw_terrain(const scene_t *s)
{
	advance(s);
	gfx_3d(s->yaw * 3, 0.9f + s->pitch * 1.2f, 4.2f / s->zoom, -0.5f);
	with_art = s->art_shapes && art_ready();
	if (with_art) {
		art_extent(&art_s, &art_t);
		art_bind();
	}

	for (int age = 0; age < ROWS - 1; age++) {
		GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, COLS * 4);
		for (int c = 0; c < COLS * 2; c++) {
			terrain_vtx(s, age, c, 0);
			terrain_vtx(s, age + 1, c, 0);
		}
		GX_End();
	}
	if (with_art) gfx_texture_white();
	for (int age = 0; age < ROWS; age++) {
		GX_Begin(GX_LINESTRIP, GX_VTXFMT0, COLS * 2);
		for (int c = 0; c < COLS * 2; c++) terrain_vtx(s, age, c, 1);
		GX_End();
	}
}

#define SEGS 48

static void tunnel_vtx(const scene_t *s, int age, int k, float shade, int wire)
{
	/* mirrored around the circle so there is no seam */
	int m = k % SEGS;
	int band = m < SEGS / 2 ? m : SEGS - 1 - m;
	float h = history[row(age)][band];
	float depth = (age + scroll);                      /* newest ring is nearest */
	float z = 1.5f - depth * 0.45f;
	float ang = k * 2 * PI / SEGS + depth * 0.05f + s->time * 0.2f;
	float r = 1.7f - h * h * 0.9f + sinf(depth * 0.3f + s->time) * 0.12f;
	float bend_x = sinf(s->time * 0.5f + depth * 0.12f) * depth * 0.03f - s->yaw * depth * 0.08f;
	float bend_y = cosf(s->time * 0.4f + depth * 0.1f) * depth * 0.02f + s->pitch * depth * 0.08f;
	float fade = 1 - depth / ROWS;
	rgba_t colr = gfx_mix(s->theme->low, s->theme->high, h * 1.4f);
	colr = gfx_mix(colr, s->theme->accent, beats[row(age)] * (wire ? 0.8f : 0.2f));
	colr = gfx_mix(s->theme->bg_top, colr, fade * shade);
	if (with_art && !wire) {
		/* stretched over the walls; the stripes and the beat still light it */
		float level = fade * (shade + 0.5f) * (1 + beats[row(age)] * 0.4f);
		gfx_vtx_uv(cosf(ang) * r + bend_x, sinf(ang) * r + bend_y, z, grey(level),
		           art_s * k / SEGS, art_t * (1 - depth / ROWS));
		return;
	}
	gfx_vtx(cosf(ang) * r + bend_x, sinf(ang) * r + bend_y, z, colr);
}

void draw_tunnel(const scene_t *s)
{
	advance(s);
	gfx_3d(0, 0, 2.4f / s->zoom, 0);
	with_art = s->art_shapes && art_ready();
	if (with_art) {
		art_extent(&art_s, &art_t);
		art_bind();
	}

	for (int age = 0; age < ROWS - 1; age++) {
		float shade = (head - age) & 4 ? 0.5f : 0.3f;     /* stripes give a sense of speed */
		GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, (SEGS + 1) * 2);
		for (int k = 0; k <= SEGS; k++) {
			tunnel_vtx(s, age, k, shade, 0);
			tunnel_vtx(s, age + 1, k, shade, 0);
		}
		GX_End();
	}
	if (with_art) gfx_texture_white();
	gfx_additive(1);
	for (int age = 0; age < ROWS; age += 2) {
		GX_Begin(GX_LINESTRIP, GX_VTXFMT0, SEGS + 1);
		for (int k = 0; k <= SEGS; k++) tunnel_vtx(s, age, k, 0.9f, 1);
		GX_End();
	}
	gfx_additive(0);
}
