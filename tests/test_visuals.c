/*
 * Runs the 3D visualizers on loud, beat-heavy sound and checks that every shape
 * stays where the camera can see it and moves a little at a time.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "visuals.h"

#define MAX_V 60000
static guVector now_v[MAX_V], prev_v[MAX_V];
static int nv, np, expected, got, in_3d;
/* the camera maths stays off here, so the test sees model positions */
int gfx_in_3d;
int art_ready(void) { return 1; }
void art_draw(float x, float y, float size) {}
void art_draw_tint(float x, float y, float size, unsigned tint) {}
void art_bind(void) {}
void art_extent(float *s, float *t) { *s = *t = 0.8f; }
void gfx_texture_white(void) {}
Mtx gfx_camera;
float gfx_focal, gfx_centre;

void GX_Begin(u8 type, u8 fmt, u16 count) { expected = count; got = 0; }
void GX_End(void) { assert(got == expected); }
void GX_Position3f32(float x, float y, float z)
{
	assert(nv < MAX_V && isfinite(x) && isfinite(y) && isfinite(z));
	now_v[nv++] = (guVector){ x, y, z };
	got++;
}

int gfx_w = 640;
void gfx_2d(void) {}
void gfx_3d(float x, float y, float z, float t) { in_3d = 1; }
float gfx_text(float x, float y, float s, rgba_t c, const char *str) { return 0; }
float gfx_text_width(float s, const char *str) { return strlen(str) * 8 * s; }
void gfx_model(float yaw, float pitch) {}
void gfx_additive(int on) {}
void gfx_rect(float x, float y, float w, float h, rgba_t a, rgba_t b) {}
void gfx_line(float a, float b, float c, float d, float w, rgba_t col) {}
rgba_t gfx_mix(rgba_t a, rgba_t b, float t) { return a; }
rgba_t gfx_alpha(rgba_t c, float a) { return c; }

static int cmp(const void *a, const void *b) { float d = *(const float *)a - *(const float *)b; return (d > 0) - (d < 0); }

static void test_palettes(void)
{
	custom_t u = { { { 200, 100, 50 }, { 0, 0, 0 }, { 255, 255, 255 }, { 40, 40, 40 } }, 0, 100, 100 };
	theme_t t, next;
	for (int i = 0; i < theme_count; i++)
		for (float time = 0; time < 200; time += 0.7f) {
			theme_get(i, &u, time, &t);
			theme_get(i, &u, time + 1.0f / 60, &next);
			assert((t.low & 255) == 255 && t.name == theme_name(i));
			/* cycling palettes move smoothly */
			for (int shift = 8; shift < 32; shift += 8)
				assert(abs((int)((t.low >> shift) & 255) - (int)((next.low >> shift) & 255)) < 24);
		}
	theme_get(theme_count - 1, &u, 0, &t);
	assert(t.low == 0xC86432FF);
	u.saturation = 0;
	theme_get(theme_count - 1, &u, 0, &t);
	assert((t.low >> 24) == ((t.low >> 16) & 255) && (t.low >> 24) == ((t.low >> 8) & 255));
}

int main(void)
{
	test_palettes();
	static analysis_t a;
	static int16_t s[AN_SAMPLES];
	static float step[MAX_V];
	int failed = 0;
	float pulse = 0, pulse_to = 0;

	for (int v = 0; v < visual_count; v++) {
		in_3d = 0;
		float flat_far = 0;
		analysis_init(&a);
		srand(1);
		float reach = 0, worst = 0;
		for (int f = 0; f < 900; f++) {
			float time = f / 60.0f, kick = expf(-fmodf(time, 0.5f) * 9);
			for (int i = 0; i < AN_SAMPLES; i++) {
				float t = time + i / 48000.0f;
				float x = kick * sinf(6.283f * 60 * t) * 0.8f + sinf(6.283f * 440 * t) * 0.15f
				        + (rand() % 2001 - 1000) / 1000.0f * 0.3f * expf(-fmodf(time, 0.25f) * 12);
				s[i] = (int16_t)(fmaxf(-1, fminf(1, x)) * 32000);
			}
			analysis_update(&a, s, 48000, 1 / 60.0f, NULL);
			if (f % 200 == 0) pulse_to = 1;          /* the Y button, ramped as in main.c */
			pulse_to *= expf(-3 / 60.0f);
			pulse += (pulse_to - pulse) * (1 - expf(-12 / 60.0f));
			theme_t theme0;
			theme_get(0, NULL, 0, &theme0);
			scene_t scene = { .spin = 100, .art_shapes = 1, .art_center = 1, .a = &a, .theme = &theme0, .time = time, .dt = 1 / 60.0f, .zoom = 1,
			                  .pulse = pulse, .burst = f % 200 == 0 };
			nv = 0;
			visuals[v].draw(&scene);
			/* flat styles draw in screen pixels; only check nothing runs off to infinity */
			if (!in_3d) {
				for (int i = 0; i < nv; i++) {
					float far = fmaxf(fabsf(now_v[i].x), fabsf(now_v[i].y));
					if (far > flat_far) flat_far = far;
				}
				continue;
			}
			if (f > 120) {
				assert(nv == np);
				for (int i = 0; i < nv; i++) {
					float dx = now_v[i].x - prev_v[i].x, dy = now_v[i].y - prev_v[i].y, dz = now_v[i].z - prev_v[i].z;
					step[i] = sqrtf(dx * dx + dy * dy + dz * dz);
					float r = sqrtf(now_v[i].x * now_v[i].x + now_v[i].y * now_v[i].y + now_v[i].z * now_v[i].z);
					if (r > reach) reach = r;
				}
				qsort(step, nv, sizeof(float), cmp);
				float p99 = step[nv * 99 / 100];
				if (p99 > worst) worst = p99;
			}
			memcpy(prev_v, now_v, nv * sizeof(guVector));
			np = nv;
		}
		if (!in_3d) {
			printf("%-15s drawn flat, furthest point %.0f px\n", visuals[v].name, flat_far);
			if (flat_far > 2500) failed = 1;
			continue;
		}
		printf("%-15s reach %5.2f  fastest movement per frame %5.3f\n", visuals[v].name, reach, worst);
		/* the terrain and tunnel are long on purpose; round shapes must stay in front of the camera */
		int round = !strcmp(visuals[v].name, "Liquid Orb") || !strcmp(visuals[v].name, "Particle Storm") ||
		            !strcmp(visuals[v].name, "Ribbons");
		if (round && (reach > 2.4f || worst > 0.1f)) failed = 1;
		/* a vertex of these steps along by up to one row when history advances */
		/* stars jump back to the far end on purpose */
		if (!round && strcmp(visuals[v].name, "Starfield Warp") && worst > 0.7f) failed = 1;
	}
	if (failed) { puts("visual motion test FAILED"); return 1; }
	puts("visual motion tests passed");
	return 0;
}
