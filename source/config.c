#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

void config_defaults(config_t *c)
{
	memset(c, 0, sizeof(*c));
	strcpy(c->name, "Wii Audio");
	strcpy(c->pin, "0000");
	c->volume = 80;
	c->hud = 1;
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
	return snprintf(out, size, "name=%s\npin=%s\nvolume=%d\nvisual=%d\ntheme=%d\nhud=%d\n",
		c->name, c->pin, c->volume, c->visual, c->theme, c->hud);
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
