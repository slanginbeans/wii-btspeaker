#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

void custom_defaults(custom_t *u)
{
	static const int start[CUSTOM_PARTS][3] = { { 32, 96, 255 }, { 255, 48, 192 }, { 64, 255, 240 }, { 26, 6, 48 } };
	memcpy(u->rgb, start, sizeof(start));
	u->brightness = 0;
	u->contrast = u->saturation = 100;
}

void config_defaults(config_t *c)
{
	memset(c, 0, sizeof(*c));
	strcpy(c->name, "Wii Audio");
	strcpy(c->pin, "0000");
	c->volume = 80;
	c->hud = 1;
	c->art_shapes = c->art_center = 1;
	custom_defaults(&c->custom);
}

static int number(const char *v, int lo, int hi, int fallback)
{
	char *end;
	long n = strtol(v, &end, 10);
	if (end == v || *end || n < lo || n > hi) return fallback;
	return (int)n;
}

static void apply(config_t *c, const char *key, const char *v)
{
	size_t len = strlen(v);
	if (!strcmp(key, "name")) {
		if (len >= 1 && len <= NAME_MAX_LEN) strcpy(c->name, v);
	} else if (!strcmp(key, "pin")) {
		if (len >= 1 && len <= PIN_MAX_LEN && strspn(v, "0123456789") == len) strcpy(c->pin, v);
	} else if (!strcmp(key, "volume")) {
		c->volume = number(v, 0, 100, c->volume);
	} else if (!strcmp(key, "visual")) {
		c->visual = number(v, 0, 99, c->visual);
	} else if (!strcmp(key, "theme")) {
		c->theme = number(v, 0, 99, c->theme);
	} else if (!strcmp(key, "hud")) {
		c->hud = number(v, 0, 1, c->hud);
	} else if (!strcmp(key, "art_backdrop")) {
		c->art_backdrop = number(v, 0, 1, c->art_backdrop);
	} else if (!strcmp(key, "art_shapes")) {
		c->art_shapes = number(v, 0, 1, c->art_shapes);
	} else if (!strcmp(key, "art_center")) {
		c->art_center = number(v, 0, 1, c->art_center);
	} else if (!strcmp(key, "brightness")) {
		c->custom.brightness = number(v, -50, 50, c->custom.brightness);
	} else if (!strcmp(key, "contrast")) {
		c->custom.contrast = number(v, 50, 150, c->custom.contrast);
	} else if (!strcmp(key, "saturation")) {
		c->custom.saturation = number(v, 0, 200, c->custom.saturation);
	} else if (len == 6 && strlen(key) == 6 && !strncmp(key, "color", 5) && key[5] >= '0' && key[5] < '0' + CUSTOM_PARTS
	           && strspn(v, "0123456789ABCDEFabcdef") == 6) {
		unsigned long rgb = strtoul(v, NULL, 16);
		for (int i = 0; i < 3; i++) c->custom.rgb[key[5] - '0'][i] = (rgb >> (16 - 8 * i)) & 255;
	}
}

void config_parse(config_t *c, const char *text)
{
	char line[64];
	while (*text) {
		size_t n = strcspn(text, "\r\n");
		if (n < sizeof(line)) {
			memcpy(line, text, n);
			line[n] = 0;
			char *eq = strchr(line, '=');
			if (eq) {
				*eq = 0;
				apply(c, line, eq + 1);
			}
		}
		text += n;
		text += strspn(text, "\r\n");
	}
}

int config_format(const config_t *c, char *out, int size)
{
	int n = snprintf(out, size, "name=%s\npin=%s\nvolume=%d\nvisual=%d\ntheme=%d\nhud=%d\n"
		"brightness=%d\ncontrast=%d\nsaturation=%d\nart_backdrop=%d\nart_shapes=%d\nart_center=%d\n",
		c->name, c->pin, c->volume, c->visual, c->theme, c->hud,
		c->custom.brightness, c->custom.contrast, c->custom.saturation,
		c->art_backdrop, c->art_shapes, c->art_center);
	for (int i = 0; i < CUSTOM_PARTS && n < size; i++) {
		const int *v = c->custom.rgb[i];
		n += snprintf(out + n, size - n, "color%d=%02X%02X%02X\n", i, v[0], v[1], v[2]);
	}
	return n;
}

void config_load(config_t *c)
{
	char text[512];
	config_defaults(c);
	FILE *f = fopen(CONFIG_PATH, "rb");
	if (!f) return;
	size_t n = fread(text, 1, sizeof(text) - 1, f);
	fclose(f);
	text[n] = 0;
	config_parse(c, text);
}

void config_save(const config_t *c)
{
	char text[512];
	int n = config_format(c, text, sizeof(text));
	FILE *f = fopen(CONFIG_PATH, "wb");
	if (!f) return;
	fwrite(text, 1, n, f);
	fclose(f);
}
