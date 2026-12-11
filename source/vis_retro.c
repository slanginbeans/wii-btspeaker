/* A tape deck with VU meters, drawn flat. */
#include <math.h>
#include <stdio.h>

#include "art.h"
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

	/* with album art, the picture takes the left of the label */
	int fit = 34;
	float text_x = cx;
	if (art_ready()) {
		gfx_rect(x + 18, y + 14, 56, 56, 0xFFFFFFFF, 0xFFFFFFFF);
		art_draw(x + 20, y + 16, 52);
		fit = 28;
		text_x = cx + 34;
	}
	char line[36];
	snprintf(line, sizeof(line), "%.*s", fit, s->title && s->title[0] ? s->title : "MIXTAPE VOL. 1");
	gfx_text(text_x - gfx_text_width(1, line) * 0.5f, y + 20, 1, 0x101018FF, line);
	snprintf(line, sizeof(line), "%.*s", fit, s->artist && s->artist[0] ? s->artist : "side A");
	gfx_text(text_x - gfx_text_width(1, line) * 0.5f, y + 42, 1, 0x303040FF, line);

	gfx_rect(x + 60, y + 88, 220, 68, 0x14161CFF, 0x282C34FF);
	reel(x + 106, y + 122, turn, 46 - wound * 18);
	reel(x + 234, y + 122, turn * 0.8f, 28 + wound * 18);
	gfx_rect(x + 150, y + 106, 40, 32, 0x60402880, 0x60402880);

	gfx_rect(x + 60, y + 170, 220, 30, 0x383C46FF, 0x2A2D35FF);
	for (int i = 0; i < 4; i++) disc(x + 100 + i * 47, y + 184, 6, 0x08080AFF, 0x08080AFF);
}

/* just the cover, centred. Unzoomed it leaves a margin all round; zooming in
 * (C-stick) grows it until it covers the whole screen, cropped top and bottom. */
void draw_album_art(const scene_t *s)
{
	gfx_2d();
	if (!art_ready()) {
		const char *text = "NO ALBUM ART";
		gfx_text(gfx_w * 0.5f - gfx_text_width(2, text) * 0.5f, 232, 2, s->theme->accent, text);
		return;
	}
	const float resting = gfx_h - 56;         /* the size at zoom 1 */
	float size = s->zoom <= 1 ? resting * s->zoom
	           : resting + (gfx_w - resting) * (s->zoom - 1) / 0.5f;
	if (size > gfx_w) size = gfx_w;
	/* the left stick moves it: while smaller than the screen it may hang partly
	 * off an edge, once bigger it keeps covering the screen */
	float reach_x = size >= gfx_w ? (size - gfx_w) * 0.5f : (gfx_w - size) * 0.5f + size * 0.25f;
	float reach_y = size >= gfx_h ? (size - gfx_h) * 0.5f : (gfx_h - size) * 0.5f + size * 0.25f;
	float dx = s->yaw * reach_x, dy = s->pitch * reach_y;
	art_draw((gfx_w - size) * 0.5f + dx, (gfx_h - size) * 0.5f + dy, size);
}
