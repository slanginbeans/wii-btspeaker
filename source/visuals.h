/* The visualizer styles. Add one by writing a draw function and listing it in visuals.c. */
#ifndef VISUALS_H
#define VISUALS_H

#include "analysis.h"
#include "gfx.h"

typedef struct {
	const char *name;
	rgba_t bg_top, bg_bottom;
	rgba_t low, high;       /* gradient from quiet/bass to loud/treble */
	rgba_t accent;          /* peaks and flashes */
} theme_t;

extern const theme_t themes[];
extern const int theme_count;

typedef struct {
	const analysis_t *a;
	const theme_t *theme;
	float time, dt;
	float yaw, pitch;       /* control stick */
	float zoom;             /* C-stick: 1 = default, bigger = closer */
	float pulse;            /* Y button effect: 1 when pressed, decays */
	int burst;              /* 1 in the frame Y was pressed */
	const char *title, *artist;  /* of the current song; may be empty or NULL */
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
void draw_synthwave(const scene_t *s);
void draw_kaleidoscope(const scene_t *s);
void draw_dancer(const scene_t *s);
void draw_tape_deck(const scene_t *s);

#endif
