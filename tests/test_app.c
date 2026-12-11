#include "camera.h"
#include "eq.h"
#include "artcolor.h"
#include <math.h>
#include <stdlib.h>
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
	for (int i = 0; i < 60; i++) analysis_update(&a, s, 48000, 1 / 60.0f, NULL);
	assert(a.level == 0 && a.bass < 0.01f && a.treble < 0.01f && !a.onset);

	/* a kick after silence is a beat, a held note is not a new one every frame */
	tone(s, 80, 0.8f);
	int beats = 0;
	for (int i = 0; i < 120; i++) { analysis_update(&a, s, 48000, 1 / 60.0f, NULL); beats += a.onset; }
	assert(beats >= 1 && beats <= 2);
	assert(a.bass > a.treble && loudest(&a) < 8);

	analysis_init(&a);
	tone(s, 8000, 0.8f);
	for (int i = 0; i < 60; i++) analysis_update(&a, s, 48000, 1 / 60.0f, NULL);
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
	config_parse(&c, "bass=-5\ntreble=12\nloudness=1\ncard=0\nsens_overall=150\nsens_beat=20\nsens_speed=75\n");
	config_parse(&c, "spin=40\n");
	assert(c.spin == 40);
	config_parse(&c, "spin=900\n");
	assert(c.spin == 40);
	assert(c.bass == -5 && c.treble == 0 && c.loudness == 1 && c.card == 0);
	assert(c.tune.overall == 150 && c.tune.beat == 100 && c.tune.speed == 75 && c.tune.bass == 100);
	config_format(&c, text, sizeof(text));
	config_defaults(&d);
	config_parse(&d, text);
	assert(config_equal(&c, &d));
	d.tune.mid = 60;
	assert(!config_equal(&c, &d));
}

static double tone_rms(int hz, int rate, int bass, int treble, int loudness, int volume)
{
	static int16_t l[4800], r[4800];
	eq_set(bass, treble, loudness, volume);
	for (int i = 0; i < 4800; i++) l[i] = r[i] = (int16_t)(12000 * sin(2 * 3.14159265 * hz * i / rate));
	eq_process(l, r, 4800, rate);
	double sum = 0;
	for (int i = 2400; i < 4800; i++) sum += (double)l[i] * l[i];      /* after it has settled */
	return sqrt(sum / 2400) / (12000 / sqrt(2.0));
}

static void test_eq(void)
{
	for (int rate = 44100; rate <= 48000; rate += 3900) {
		assert(tone_rms(1000, rate, 0, 0, 0, 100) > 0.999);
		assert(eq_flat());
		double lift = tone_rms(50, rate, 9, 0, 0, 100), mid = tone_rms(1000, rate, 9, 0, 0, 100);
		assert(!eq_flat() && lift > 1.4 && mid > 0.5 && mid < 0.7);   /* boost leaves headroom */
		assert(tone_rms(10000, rate, 0, -9, 0, 100) < 0.5);
		assert(tone_rms(10000, rate, 0, 9, 0, 100) > 1.4);
		assert(tone_rms(50, rate, -9, 0, 0, 100) < 0.5);
		/* loudness lifts more when quiet */
		assert(tone_rms(50, rate, 0, 0, 1, 20) > tone_rms(50, rate, 0, 0, 1, 90));
	}
	/* full scale in, full boost: saturates, never wraps */
	static int16_t l[2000], r[2000];
	eq_set(9, 9, 1, 0);
	for (int i = 0; i < 2000; i++) l[i] = r[i] = (i / 20) & 1 ? 32767 : -32768;
	eq_process(l, r, 2000, 48000);
	for (int i = 1; i < 2000; i++) assert(abs(l[i] - l[i - 1]) < 60000);
	eq_set(0, 0, 0, 100);
}

static double band_peak(const tuning_t *tune, int hz)
{
	static int16_t s[AN_SAMPLES];
	analysis_t a;
	analysis_init(&a);
	for (int i = 0; i < AN_SAMPLES; i++) s[i] = (int16_t)(3000 * sin(2 * 3.14159265 * hz * i / 48000.0));
	for (int i = 0; i < 90; i++) analysis_update(&a, s, 48000, 1 / 60.0f, tune);
	double top = 0;
	for (int b = 0; b < AN_BANDS; b++) if (a.bands[b] > top) top = a.bands[b];
	return top;
}

static void test_tuning(void)
{
	tuning_t quiet, loud, same;
	tuning_defaults(&same);
	quiet = loud = same;
	quiet.overall = 50;
	loud.overall = 200;
	assert(band_peak(&quiet, 440) < band_peak(&same, 440) && band_peak(&same, 440) < band_peak(&loud, 440));
	assert(fabs(band_peak(NULL, 440) - band_peak(&same, 440)) < 1e-6);
	/* each group only changes its own part of the spectrum */
	tuning_t no_bass = same, no_treble = same;
	no_bass.bass = 50;
	no_treble.treble = 50;
	assert(band_peak(&no_bass, 60) < band_peak(&same, 60) && fabs(band_peak(&no_bass, 8000) - band_peak(&same, 8000)) < 1e-6);
	assert(band_peak(&no_treble, 8000) < band_peak(&same, 8000) && fabs(band_peak(&no_treble, 60) - band_peak(&same, 60)) < 1e-6);
}

static uint32_t colour_of(int r, int g, int b)
{
	artcolor_t c;
	art_palette_t p;
	artcolor_begin(&c);
	for (int i = 0; i < 400; i++) artcolor_add(&c, r, g, b);
	assert(artcolor_finish(&c, &p));
	return p.high;
}

static void test_artcolor(void)
{
	art_palette_t p;
	artcolor_t c;
	artcolor_begin(&c);
	assert(!artcolor_finish(&c, &p));                       /* nothing added */
	uint32_t red = colour_of(220, 20, 20), green = colour_of(20, 200, 30), blue = colour_of(20, 30, 230);
	assert((red >> 24) > 200 && ((red >> 16) & 255) < 130 && ((red >> 8) & 255) < 130);
	assert(((green >> 16) & 255) > 200 && (green >> 24) < 130);
	assert(((blue >> 8) & 255) > 200 && (blue >> 24) < 130);
	/* a mostly red cover with a patch of blue: red is the base, blue the accent */
	artcolor_begin(&c);
	for (int i = 0; i < 300; i++) artcolor_add(&c, 220, 20, 20);
	for (int i = 0; i < 120; i++) artcolor_add(&c, 20, 40, 230);
	assert(artcolor_finish(&c, &p));
	assert((p.low >> 24) > ((p.low >> 8) & 255) && ((p.accent >> 8) & 255) > (p.accent >> 24));
	/* grey and black cover: grey tones, no tint */
	artcolor_begin(&c);
	for (int i = 0; i < 400; i++) artcolor_add(&c, 120, 120, 120);
	assert(artcolor_finish(&c, &p));
	assert((p.high >> 24) == ((p.high >> 16) & 255) && ((p.high >> 16) & 255) == ((p.high >> 8) & 255));
	/* the background stays dark so the shapes show */
	assert((red >> 24) > 0 && (p.bg_top >> 24) < 40 && (p.bg_bottom >> 24) < 90);
}

int main(void)
{
	test_artcolor();
	test_eq();
	test_tuning();
	test_custom_config();
	test_camera();
	test_dlcheck();
	test_analysis();
	test_config();
	puts("app tests passed");
	return 0;
}
