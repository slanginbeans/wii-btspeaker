#include <gccore.h>
#include <setjmp.h>
#include <stdio.h>
#include <jpeglib.h>

#include "art.h"
#include "gfx.h"

#define SIDE 256                     /* texture size; thumbnails are 200 x 200 */

static u16 pixels[SIDE * SIDE] ATTRIBUTE_ALIGN(32);
static GXTexObj texture;
static int ready, width, height;
static art_palette_t colours;
static int have_colours;

typedef struct {
	struct jpeg_error_mgr base;
	jmp_buf out;
} errors_t;

/* the library's own handler would end the program */
static void give_up(j_common_ptr j) { longjmp(((errors_t *)j->err)->out, 1); }
static void keep_quiet(j_common_ptr j) {}

int art_set(const unsigned char *jpeg, int len)
{
	static struct jpeg_decompress_struct j;
	static errors_t errors;
	static u8 row[SIDE * 3];

	if (len <= 0) {
		ready = 0;
		return 1;
	}
	j.err = jpeg_std_error(&errors.base);
	errors.base.error_exit = give_up;
	errors.base.output_message = keep_quiet;
	if (setjmp(errors.out)) {
		ready = 0;                       /* the pixels are half written */
		jpeg_destroy_decompress(&j);
		return 0;
	}
	jpeg_create_decompress(&j);
	jpeg_mem_src(&j, jpeg, len);
	jpeg_read_header(&j, TRUE);
	j.out_color_space = JCS_RGB;
	/* shrink big pictures until they fit */
	j.scale_num = 1;
	j.scale_denom = 1;
	while (j.scale_denom < 8 && (j.image_width / j.scale_denom > SIDE || j.image_height / j.scale_denom > SIDE))
		j.scale_denom *= 2;
	jpeg_start_decompress(&j);
	width = j.output_width;
	height = j.output_height;
	if (width < 1 || height < 1 || width > SIDE || height > SIDE || j.output_components != 3) {
		ready = 0;
		jpeg_destroy_decompress(&j);
		return 0;
	}
	artcolor_t sampler;
	artcolor_begin(&sampler);
	while (j.output_scanline < j.output_height) {
		int y = j.output_scanline;
		JSAMPROW rows[1] = { row };
		jpeg_read_scanlines(&j, rows, 1);
		for (int x = 0; x < width; x++) {
			const u8 *p = row + x * 3;
			if (!(x & 1) && !(y & 1)) artcolor_add(&sampler, p[0], p[1], p[2]);
			/* RGB565 textures are stored in 4 x 4 tiles */
			pixels[(y / 4) * (SIDE / 4) * 16 + (x / 4) * 16 + (y % 4) * 4 + (x % 4)] =
				(u16)((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3);
		}
	}
	jpeg_finish_decompress(&j);
	jpeg_destroy_decompress(&j);

	have_colours = artcolor_finish(&sampler, &colours);
	DCFlushRange(pixels, sizeof(pixels));
	GX_InitTexObj(&texture, pixels, SIDE, SIDE, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjFilterMode(&texture, GX_LINEAR, GX_LINEAR);
	GX_InvalidateTexAll();
	ready = 1;
	return 1;
}

int art_ready(void) { return ready; }

int art_palette(art_palette_t *out)
{
	if (!ready || !have_colours) return 0;
	*out = colours;
	return 1;
}

void art_extent(float *s, float *t)
{
	*s = (width - 0.5f) / SIDE;
	*t = (height - 0.5f) / SIDE;
}

void art_bind(void)
{
	if (ready) GX_LoadTexObj(&texture, GX_TEXMAP0);
}

void art_draw_tint(float x, float y, float size, unsigned tint)
{
	if (!ready) return;
	float s, t;
	art_extent(&s, &t);
	gfx_image(&texture, x, y, size, size, s, t, tint);
}

void art_draw(float x, float y, float size)
{
	art_draw_tint(x, y, size, 0xFFFFFFFF);
}
