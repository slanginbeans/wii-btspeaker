#include <malloc.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <ogc/conf.h>

#include "camera.h"
#include "dlcheck.h"

#include "gfx.h"

#define FIFO_SIZE (512 * 1024)
#define LIST_SIZE (1024 * 1024)
#define VERTEX_SIZE 24          /* position, colour, texture coordinate */

extern u8 console_font_8x16[];          /* in libogc */

int gfx_w = 640;

static GXRModeObj *mode;
static void *xfb[2];
static int cur_fb;
static void *fifo;
static u8 *list;
static u32 list_len, list_sum;
unsigned gfx_overwritten, gfx_wild;
static u8 *font_tex;                    /* 128x256 I8: 16x16 glyphs */
static GXTexObj font_obj;
static u8 white_tex[32] ATTRIBUTE_ALIGN(32);
static GXTexObj white_obj;
static Mtx view;
int gfx_in_3d;
Mtx gfx_camera;
float gfx_focal, gfx_centre;

/* I8 textures are stored in 8x4 texel tiles. */
static void build_font(void)
{
	font_tex = memalign(32, 128 * 256);
	for (int ch = 0; ch < 256; ch++) {
		int gx = (ch % 16) * 8, gy = (ch / 16) * 16;
		for (int row = 0; row < 16; row++) {
			u8 bits = console_font_8x16[ch * 16 + row];
			for (int col = 0; col < 8; col++) {
				int x = gx + col, y = gy + row;
				int off = (y / 4) * (128 / 8) * 32 + (x / 8) * 32 + (y % 4) * 8 + (x % 8);
				font_tex[off] = (bits & (0x80 >> col)) ? 255 : 0;
			}
		}
	}
	DCFlushRange(font_tex, 128 * 256);
	GX_InitTexObj(&font_obj, font_tex, 128, 256, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjFilterMode(&font_obj, GX_LINEAR, GX_LINEAR);

	memset(white_tex, 255, sizeof(white_tex));
	DCFlushRange(white_tex, sizeof(white_tex));
	GX_InitTexObj(&white_obj, white_tex, 8, 4, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjFilterMode(&white_obj, GX_NEAR, GX_NEAR);
}

/* How vertices are laid out and coloured. Sent again at the start of every
 * frame, so that nothing the graphics chip may have lost stays lost. */
static void set_draw_state(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetAlphaUpdate(GX_TRUE);
	GX_SetCullMode(GX_CULL_NONE);
}

void gfx_init(void)
{
	VIDEO_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
		gfx_w = 854;
		mode->viWidth = 678;
		mode->viXOrigin = (VI_MAX_WIDTH_NTSC - 678) / 2;
	}
	xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	VIDEO_Configure(mode);
	VIDEO_ClearFrameBuffer(mode, xfb[0], COLOR_BLACK);
	VIDEO_ClearFrameBuffer(mode, xfb[1], COLOR_BLACK);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (mode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

	fifo = memalign(32, FIFO_SIZE);
	memset(fifo, 0, FIFO_SIZE);
	/* the graphics chip reads this memory directly: no zeros may be left in the
	 * CPU cache to be written back over commands later */
	DCFlushRange(fifo, FIFO_SIZE);
	GX_Init(fifo, FIFO_SIZE);
	GX_SetCopyClear((GXColor){ 0, 0, 0, 255 }, GX_MAX_Z24);

	f32 yscale = GX_GetYScaleFactor(mode->efbHeight, mode->xfbHeight);
	u32 xfb_h = GX_SetDispCopyYScale(yscale);
	GX_SetDispCopySrc(0, 0, mode->fbWidth, mode->efbHeight);
	GX_SetDispCopyDst(mode->fbWidth, xfb_h);
	GX_SetCopyFilter(mode->aa, mode->sample_pattern, GX_TRUE, mode->vfilter);
	GX_SetFieldMode(mode->field_rendering, (mode->viHeight == 2 * mode->xfbHeight) ? GX_ENABLE : GX_DISABLE);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetViewport(0, 0, mode->fbWidth, mode->efbHeight, 0, 1);
	GX_SetScissor(0, 0, mode->fbWidth, mode->efbHeight);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetDispCopyGamma(GX_GM_1_0);

	set_draw_state();

	list = memalign(32, LIST_SIZE);
	build_font();
	GX_InvalidateTexAll();
	gfx_2d();
}

void gfx_shutdown(void)
{
	GX_AbortFrame();
	VIDEO_SetBlack(true);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}

static u32 checksum(const u8 *p, u32 len)
{
	const u32 *w = (const u32 *)p;
	u32 sum = 2166136261u;
	for (u32 i = 0; i < len / 4; i++) sum = (sum ^ w[i]) * 16777619u;
	return sum;
}

void gfx_begin_frame(void)
{
	/* no stale cache lines: recording writes memory behind the cache's back */
	DCInvalidateRange(list, LIST_SIZE);
	GX_BeginDispList(list, LIST_SIZE);
	set_draw_state();
}

const char *gfx_end_frame(void)
{
	static char problem[64];
	list_len = GX_EndDispList();
	if (!list_len) return "frame too big to record";
	DCInvalidateRange(list, list_len);
	list_sum = checksum(list, list_len);
	unsigned wild;
	int bad = dlcheck(list, (int)list_len, VERTEX_SIZE, &wild);
	gfx_wild += wild;
	GX_CallDispList(list, list_len);
	if (bad < 0) return NULL;
	snprintf(problem, sizeof(problem), "bad command %02X at %d of %u", list[bad], bad, (unsigned)list_len);
	return problem;
}

void gfx_present(void)
{
	cur_fb ^= 1;
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);   /* so the copy clears depth */
	GX_SetColorUpdate(GX_TRUE);
	GX_CopyDisp(xfb[cur_fb], GX_TRUE);
	GX_DrawDone();
	if (list_len) {
		DCInvalidateRange(list, list_len);
		if (checksum(list, list_len) != list_sum) gfx_overwritten++;
		list_len = 0;
	}
	VIDEO_SetNextFramebuffer(xfb[cur_fb]);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}

void gfx_additive(int on)
{
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, on ? GX_BL_ONE : GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	if (on) GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	else if (gfx_in_3d) GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);   /* glow is over: solid things write depth again */
}

/* GX_LoadPosMtxImm copies with paired singles, so write the registers by hand */
static void load_screen_matrix(void)
{
	static const float m[12] = { 1, 0, 0, 0,   0, 1, 0, 0,   0, 0, 1, -5 };
	wgPipe->U8 = 0x10;                  /* load transform registers... */
	wgPipe->U32 = (12 - 1) << 16;       /* ...twelve of them, from position matrix 0 */
	for (int i = 0; i < 12; i++) wgPipe->F32 = m[i];
}

static void screen_matrices(void)
{
	Mtx44 proj;
	guOrtho(proj, 0, gfx_h, 0, gfx_w, 0, 100);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
	load_screen_matrix();
}

void gfx_2d(void)
{
	gfx_in_3d = 0;
	screen_matrices();
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	gfx_additive(0);
	GX_LoadTexObj(&white_obj, GX_TEXMAP0);
	GX_SetLineWidth(12, GX_TO_ZERO);
	GX_SetPointSize(12, GX_TO_ZERO);
}

void gfx_3d(float eye_x, float eye_y, float eye_z, float target_y)
{
	float eye[3] = { eye_x, eye_y, eye_z }, at[3] = { 0, target_y, 0 };
	screen_matrices();
	camera_look_at(view, eye, at);
	memcpy(gfx_camera, view, sizeof(view));
	/* 55 degrees from top to bottom */
	gfx_focal = gfx_h * 0.5f / tanf(55.0f * 3.14159265f / 360.0f);
	gfx_centre = gfx_w * 0.5f;
	gfx_in_3d = 1;
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	gfx_additive(0);
	GX_LoadTexObj(&white_obj, GX_TEXMAP0);
}

void gfx_model(float yaw, float pitch)
{
	camera_rotate(gfx_camera, view, yaw, pitch);
}

void gfx_texture_white(void)
{
	GX_LoadTexObj(&white_obj, GX_TEXMAP0);
}

void gfx_image(GXTexObj *texture, float x, float y, float w, float h, float s, float t, rgba_t tint)
{
	const float xs[4] = { x, x + w, x + w, x }, ys[4] = { y, y, y + h, y + h };
	const float us[4] = { 0, s, s, 0 }, vs[4] = { 0, 0, t, t };
	GX_LoadTexObj(texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	for (int i = 0; i < 4; i++) {
		GX_Position3f32(xs[i], ys[i], 0);
		GX_Color1u32(tint);
		GX_TexCoord2f32(us[i], vs[i]);
	}
	GX_End();
	GX_LoadTexObj(&white_obj, GX_TEXMAP0);
}

void gfx_rect(float x, float y, float w, float h, rgba_t top, rgba_t bottom)
{
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	gfx_vtx(x, y, 0, top);
	gfx_vtx(x + w, y, 0, top);
	gfx_vtx(x + w, y + h, 0, bottom);
	gfx_vtx(x, y + h, 0, bottom);
	GX_End();
}

void gfx_line(float x0, float y0, float x1, float y1, float width, rgba_t c)
{
	float dx = x1 - x0, dy = y1 - y0;
	float len = sqrtf(dx * dx + dy * dy);
	if (len < 0.001f) return;
	float nx = -dy / len * width * 0.5f, ny = dx / len * width * 0.5f;
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	gfx_vtx(x0 + nx, y0 + ny, 0, c);
	gfx_vtx(x1 + nx, y1 + ny, 0, c);
	gfx_vtx(x1 - nx, y1 - ny, 0, c);
	gfx_vtx(x0 - nx, y0 - ny, 0, c);
	GX_End();
}

float gfx_text_width(float scale, const char *s)
{
	return strlen(s) * 8 * scale;
}

float gfx_text(float x, float y, float scale, rgba_t c, const char *s)
{
	int n = strlen(s);
	if (!n) return 0;
	GX_LoadTexObj(&font_obj, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT0, n * 4);
	for (int i = 0; i < n; i++) {
		unsigned ch = (unsigned char)s[i];
		float u0 = (ch % 16) / 16.0f, v0 = (ch / 16) / 16.0f;
		float u1 = u0 + 1 / 16.0f, v1 = v0 + 1 / 16.0f;
		float l = x + i * 8 * scale, r = l + 8 * scale, b = y + 16 * scale;
		GX_Position3f32(l, y, 0); GX_Color1u32(c); GX_TexCoord2f32(u0, v0);
		GX_Position3f32(r, y, 0); GX_Color1u32(c); GX_TexCoord2f32(u1, v0);
		GX_Position3f32(r, b, 0); GX_Color1u32(c); GX_TexCoord2f32(u1, v1);
		GX_Position3f32(l, b, 0); GX_Color1u32(c); GX_TexCoord2f32(u0, v1);
	}
	GX_End();
	GX_LoadTexObj(&white_obj, GX_TEXMAP0);
	return n * 8 * scale;
}

void gfx_clip(float x, float y, float w, float h)
{
	float sx = (float)mode->fbWidth / gfx_w, sy = (float)mode->efbHeight / gfx_h;
	GX_SetScissor((u32)(x * sx), (u32)(y * sy), (u32)(w * sx), (u32)(h * sy));
}

void gfx_unclip(void)
{
	GX_SetScissor(0, 0, mode->fbWidth, mode->efbHeight);
}

rgba_t gfx_mix(rgba_t a, rgba_t b, float t)
{
	if (t < 0) t = 0;
	if (t > 1) t = 1;
	rgba_t out = 0;
	for (int shift = 0; shift < 32; shift += 8) {
		int ca = (a >> shift) & 255, cb = (b >> shift) & 255;
		out |= (u32)(ca + (int)((cb - ca) * t)) << shift;
	}
	return out;
}

rgba_t gfx_alpha(rgba_t c, float a)
{
	if (a < 0) a = 0;
	if (a > 1) a = 1;
	return (c & 0xFFFFFF00) | (u32)(a * 255);
}
