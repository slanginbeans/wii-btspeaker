/* Thin drawing layer over GX. */
#ifndef GFX_H
#define GFX_H

#include <gccore.h>

typedef u32 rgba_t;     /* 0xRRGGBBAA */

#define RGBA(r, g, b, a) (((u32)(r) << 24) | ((u32)(g) << 16) | ((u32)(b) << 8) | (u32)(a))

extern int gfx_w;       /* 2D canvas width: 640, or 854 on 16:9 */
#define gfx_h 480

void gfx_init(void);
void gfx_shutdown(void);
void gfx_present(void);

/* Everything drawn between these two is recorded first, checked, and then
 * handed to the graphics chip in one piece. gfx_end_frame returns NULL, or a
 * description of what was wrong with the recording. */
void gfx_begin_frame(void);
const char *gfx_end_frame(void);
extern unsigned gfx_overwritten;     /* recordings changed while being drawn */
extern unsigned gfx_wild;            /* vertices with nonsense positions */

/* Switch to pixel coordinates (no depth test). */
void gfx_2d(void);
/* Switch to a 3D camera looking at the origin (depth test on). */
void gfx_3d(float eye_x, float eye_y, float eye_z, float target_y);
/* Rotation (radians) applied to what is drawn next in 3D. */
void gfx_model(float yaw, float pitch);
void gfx_additive(int on);      /* glow blending; also stops depth writes */

/* In 3D the processor does the camera maths and hands the graphics chip screen
 * positions, so 3D and 2D drawing take the same path through the chip. */
extern int gfx_in_3d;
extern Mtx gfx_camera;          /* model to camera space */
extern float gfx_focal, gfx_centre;

static inline void gfx_vtx_uv(float x, float y, float z, rgba_t c, float u, float v)
{
	if (gfx_in_3d) {
		float ex = gfx_camera[0][0] * x + gfx_camera[0][1] * y + gfx_camera[0][2] * z + gfx_camera[0][3];
		float ey = gfx_camera[1][0] * x + gfx_camera[1][1] * y + gfx_camera[1][2] * z + gfx_camera[1][3];
		float d = -(gfx_camera[2][0] * x + gfx_camera[2][1] * y + gfx_camera[2][2] * z + gfx_camera[2][3]);
		if (d < 0.2f) d = 0.2f;                 /* at or behind the camera */
		float k = gfx_focal / d;
		x = gfx_centre + ex * k;
		y = gfx_h * 0.5f - ey * k;
		z = 4.0f - (d < 100 ? d : 100) * 0.9f;  /* nearer is larger, for the depth test */
	}
	GX_Position3f32(x, y, z);
	GX_Color1u32(c);
	GX_TexCoord2f32(u, v);
}

static inline void gfx_vtx(float x, float y, float z, rgba_t c)
{
	gfx_vtx_uv(x, y, z, c, 0, 0);
}

void gfx_texture_white(void);   /* back to plain colours after drawing with a picture */

/* a textured rectangle showing the texture up to (s, t) */
void gfx_image(GXTexObj *texture, float x, float y, float w, float h, float s, float t, rgba_t tint);
void gfx_rect(float x, float y, float w, float h, rgba_t top, rgba_t bottom);
void gfx_line(float x0, float y0, float x1, float y1, float width, rgba_t c);
/* 8x16 bitmap font. gfx_2d must be active. Returns the width drawn. */
float gfx_text(float x, float y, float scale, rgba_t c, const char *s);
float gfx_text_width(float scale, const char *s);
/* Clip drawing to a canvas rectangle; gfx_unclip restores. */
void gfx_clip(float x, float y, float w, float h);
void gfx_unclip(void);

rgba_t gfx_mix(rgba_t a, rgba_t b, float t);
rgba_t gfx_alpha(rgba_t c, float a);

#endif
