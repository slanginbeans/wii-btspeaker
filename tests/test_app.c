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

int main(void)
{
	test_dlcheck();
	test_analysis();
	test_config();
	puts("app tests passed");
	return 0;
}
