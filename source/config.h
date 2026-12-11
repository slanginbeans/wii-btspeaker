/* Saved preferences. Parsing is plain C, tested on PC. */
#ifndef CONFIG_H
#define CONFIG_H

#define APP_DIR     "sd:/apps/wiivisualizer"
#define CONFIG_PATH APP_DIR "/settings.cfg"
#define KEYS_PATH   APP_DIR "/pairings.bin"
#define LOG_PATH    APP_DIR "/log.txt"

#include "analysis.h"

#define NAME_MAX_LEN 20
#define PIN_MAX_LEN  8

enum { CUSTOM_LOW, CUSTOM_HIGH, CUSTOM_ACCENT, CUSTOM_BACKGROUND, CUSTOM_PARTS };

/* the user's own palette */
typedef struct {
	int rgb[CUSTOM_PARTS][3];   /* 0..255 */
	int brightness;             /* -50..50 */
	int contrast;               /* 50..150 percent */
	int saturation;             /* 0..200 percent */
} custom_t;

void custom_defaults(custom_t *u);

typedef struct {
	char name[NAME_MAX_LEN + 1];
	char pin[PIN_MAX_LEN + 1];
	int volume;       /* 0..100 */
	int visual;
	int theme;
	int hud;          /* player panel shown */
	int art_backdrop; /* the cover, dimmed, behind any visualizer */
	int art_shapes;   /* the cover wrapped on the orb, tunnel and terrain */
	int art_center;   /* the cover inside the Radial Burst ring */
	int card;         /* the track-change card */
	int spin;         /* Album Spin speed, percent (0 stops it) */
	int bass, treble; /* dB, -9..9 */
	int loudness;     /* lift bass and treble at low volume */
	tuning_t tune;    /* visualizer sensitivity */
	custom_t custom;
} config_t;

void config_defaults(config_t *c);
int  config_equal(const config_t *a, const config_t *b);
/* Applies "key=value" lines. Unknown or invalid lines are ignored. */
void config_parse(config_t *c, const char *text);
/* Returns the length written. */
int  config_format(const config_t *c, char *out, int size);
void config_load(config_t *c);
void config_save(const config_t *c);

#endif
