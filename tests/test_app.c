#include "camera.h"
#include "dlcheck.h"
/* Host tests for the parts that do not touch Wii hardware: make -C tests */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "analysis.h"
#include "config.h"

static void tone(int16_t *s, float hz, float amp)
{
	for (int i = 0; i < AN_SAMPLES; i++) s[i] = (int16_t)(amp * 32000 * sinf(6.2831853f * hz * i / 48000));
}

static int loudest(const analysis_t *a)
{
	int best = 0;
	for (int i = 1; i < AN_BANDS; i++) if (a->bands[i] > a->bands[best]) best = i;
	return best;
}

static void test_analysis(void)
{
	static analysis_t a;
	static int16_t s[AN_SAMPLES];
	analysis_init(&a);

	tone(s, 0, 0);
	for (int i = 0; i < 60; i++) analysis_update(&a, s, 48000, 1 / 60.0f);
	assert(a.level == 0 && a.bass < 0.01f && a.treble < 0.01f && !a.onset);

	/* a kick after silence is a beat, a held note is not a new one every frame */
	tone(s, 80, 0.8f);
	int beats = 0;
	for (int i = 0; i < 120; i++) { analysis_update(&a, s, 48000, 1 / 60.0f); beats += a.onset; }
	assert(beats >= 1 && beats <= 2);
	assert(a.bass > a.treble && loudest(&a) < 8);

	analysis_init(&a);
	tone(s, 8000, 0.8f);
	for (int i = 0; i < 60; i++) analysis_update(&a, s, 48000, 1 / 60.0f);
	assert(loudest(&a) > 22 && a.treble > a.bass);

	for (int i = 0; i < AN_BANDS; i++) assert(a.bands[i] >= 0 && a.bands[i] <= 1 && a.peaks[i] <= 1);
}

static void test_config(void)
{
	config_t c, d;
	config_defaults(&c);
	config_parse(&c, "name=Living Room\r\npin=1234\nvolume=35\nvisual=3\ntheme=2\nhud=0\n");
	assert(!strcmp(c.name, "Living Room") && !strcmp(c.pin, "1234"));
	assert(c.volume == 35 && c.visual == 3 && c.theme == 2 && c.hud == 0);

	char text[256];
	config_format(&c, text, sizeof(text));
	config_defaults(&d);
	config_parse(&d, text);
	assert(!memcmp(&c, &d, sizeof(c)));

	/* bad values keep what was there */
	config_parse(&d, "pin=12ab\nvolume=900\nvisual=x\nname=\nname=aaaaaaaaaaaaaaaaaaaaaaaaaaaa\njunk\n");
	assert(!memcmp(&c, &d, sizeof(c)));
}

static void test_dlcheck(void)
{
	unsigned char l[128] = { 0x61, 1, 2, 3, 4,           /* BP */
	                         0x08, 0x50, 0, 0, 0, 0,     /* CP */
	                         0x10, 0, 1, 0x10, 0x00, 0, 0, 0, 0, 0, 0, 0, 0,  /* XF, two words */
	                         0x90, 0, 3 };               /* three vertices */
	int end = 27 + 3 * 24;
	unsigned wild;
	assert(dlcheck(l, end, 24, &wild) == -1);
	assert(dlcheck(l, 128, 24, &wild) == -1);                   /* nop padding */
	assert(dlcheck(l, end - 1, 24, &wild) == 24);               /* cut short */
	assert(wild == 0);
	l[27] = 0x7F; l[28] = 0xC0;                          /* first vertex: not a number */
	l[27 + 24] = 0x49;                                   /* second: very far away */
	assert(dlcheck(l, end, 24, &wild) == -1 && wild == 2);
	l[26] = 2;                                           /* count one too small */
	l[end - 24] = 0x3F;
	assert(dlcheck(l, end, 24, &wild) == end - 24);
}

static void test_camera(void)
{
	float view[3][4], turned[3][4];
	float eye[3] = { 0, 0, 4 }, at[3] = { 0, 0, 0 };
	camera_look_at(view, eye, at);
	/* the camera looks down its own -z, so the target is 4 ahead */
	assert(view[0][0] > 0.999f && view[1][1] > 0.999f && view[2][3] < -3.999f && view[2][3] > -4.001f);
	/* a quarter turn of yaw brings +x round to the far side */
	camera_rotate(turned, view, 1.5707963f, 0);
	assert(turned[2][0] < -0.999f && turned[0][2] > 0.999f);
}

static void test_custom_config(void)
{
	config_t c, d;
	char text[512];
	config_defaults(&c);
	config_parse(&c, "color1=10A0FF\nbrightness=-20\ncontrast=130\nsaturation=0\ncolor9=FFFFFF\ncolor0=zz\n");
	assert(c.custom.rgb[1][0] == 0x10 && c.custom.rgb[1][1] == 0xA0 && c.custom.rgb[1][2] == 0xFF);
	assert(c.custom.brightness == -20 && c.custom.contrast == 130 && c.custom.saturation == 0);
	assert(config_format(&c, text, sizeof(text)) < (int)sizeof(text));
	config_defaults(&d);
	config_parse(&d, text);
	assert(!memcmp(&c.custom, &d.custom, sizeof(c.custom)));
	assert(c.art_shapes == 1 && c.art_center == 1 && c.art_backdrop == 0);
	config_parse(&c, "art_backdrop=1\nart_shapes=0\nart_center=7\n");
	assert(c.art_backdrop == 1 && c.art_shapes == 0 && c.art_center == 1);
}

int main(void)
{
	test_custom_config();
	test_camera();
	test_dlcheck();
	test_analysis();
	test_config();
	puts("app tests passed");
	return 0;
}
