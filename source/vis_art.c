/* Styles that are about the album cover. */
#include <math.h>

#include "art.h"
#include "visuals.h"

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

/* The cover as a record sleeve turning on a glossy floor. */
void draw_album_spin(const scene_t *s)
{
	static float angle;
	const analysis_t *a = s->a;
	const theme_t *t = s->theme;

	gfx_2d();
	if (!art_ready()) {
		const char *text = "NO ALBUM ART";
		gfx_text(gfx_w * 0.5f - gfx_text_width(2, text) * 0.5f, 232, 2, t->accent, text);
		return;
	}
	/* turns steadily, with a kick on each beat */
	angle += s->dt * (0.5f + a->soft_level * 1.2f + s->pulse * 5);
	float size = 0.85f + a->soft_bass * 0.12f + a->soft_beat * 0.06f;
	float su, tv;
	art_extent(&su, &tv);

	gfx_3d(0, 0.35f + s->pitch * 1.2f, 4.4f / s->zoom, 0.2f);
	gfx_model(angle + s->yaw * 1.5f, 0);

	/* glow behind */
	gfx_additive(1);
	float g = size * 1.12f;
	rgba_t glow = gfx_alpha(t->accent, 0.18f + a->soft_beat * 0.3f);
	GX_Begin(GX_QUADS, GX_VTXFMT0, 8);
	for (int back = 0; back < 2; back++)
		for (int k = 0; k < 4; k++) {
			float x = (k == 0 || k == 3 ? -g : g) * (back ? -1 : 1), y = (k < 2 ? g : -g) + 0.3f;
			gfx_vtx(x, y, back ? 0.02f : -0.02f, glow);
		}
	GX_End();
	gfx_additive(0);

	const float floor_y = 0.3f - size;
	art_bind();
	/* front, then its reflection fading into the floor */
	GX_Begin(GX_QUADS, GX_VTXFMT0, 8);
	for (int k = 0; k < 4; k++) {
		float x = (k == 0 || k == 3 ? -size : size), y = (k < 2 ? size : -size) + 0.3f;
		gfx_vtx_uv(x, y, 0, 0xFFFFFFFF, k == 0 || k == 3 ? 0 : su, k < 2 ? 0 : tv);
	}
	for (int k = 0; k < 4; k++) {
		float x = (k == 0 || k == 3 ? -size : size), y = floor_y - (k < 2 ? 0 : size * 2 * 0.55f);
		gfx_vtx_uv(x, y, 0, k < 2 ? 0x606060C0 : 0x00000000, k == 0 || k == 3 ? 0 : su, k < 2 ? tv : tv * 0.45f);
	}
	GX_End();
	/* back of the sleeve */
	gfx_texture_white();
	rgba_t back = gfx_mix(t->bg_bottom, 0xFFFFFFFF, 0.25f);
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	for (int k = 0; k < 4; k++) {
		float x = (k == 0 || k == 3 ? size : -size), y = (k < 2 ? size : -size) + 0.3f;
		gfx_vtx(x, y, -0.01f, back);
	}
	GX_End();
}
