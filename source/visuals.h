/* The visualizer styles. Add one by writing a draw function and listing it in visuals.c. */
#ifndef VISUALS_H
#define VISUALS_H

#include "analysis.h"
#include "artcolor.h"
#include "config.h"
#include "gfx.h"

typedef struct {
	const char *name;
	rgba_t bg_top, bg_bottom;
	rgba_t low, high;       /* gradient from quiet/bass to loud/treble */
	rgba_t accent;          /* peaks and flashes */
} theme_t;

/* The palettes: fixed ones, ones that drift through colours, and last the
 * user's own. */
extern const int theme_count;
const char *theme_name(int i);
void theme_get(int i, const custom_t *custom, float time, theme_t *out);
/* The colours of the current cover, for the Album Colors palette; NULL for none. */
void theme_set_art(const art_palette_t *p);

typedef struct {
	const analysis_t *a;
	const theme_t *theme;
	float time, dt;
	float yaw, pitch;       /* control stick */
	float zoom;             /* C-stick: 1 = default, bigger = closer */
	float pulse;            /* Y button effect: 1 when pressed, decays */
	int burst;              /* 1 in the frame Y was pressed */
	const char *title, *artist;  /* of the current song; may be empty or NULL */
	int spin;                    /* Album Spin speed, percent */
	int art_shapes, art_center;  /* the user wants the cover on shapes / in the ring */
} scene_t;

typedef struct {
	const char *name;
	void (*draw)(const scene_t *s);
} visual_t;

extern const visual_t visuals[];
extern const int visual_count;

void draw_waveform(const scene_t *s);
void draw_spectrum(const scene_t *s);
void draw_radial(const scene_t *s);
void draw_blob(const scene_t *s);
void draw_terrain(const scene_t *s);
void draw_tunnel(const scene_t *s);
void draw_particles(const scene_t *s);
void draw_ribbons(const scene_t *s);
void draw_starfield(const scene_t *s);
void draw_tape_deck(const scene_t *s);
void draw_album_art(const scene_t *s);
void draw_album_spin(const scene_t *s);

#endif
