/* Saved preferences. Parsing is plain C, tested on PC. */
#ifndef CONFIG_H
#define CONFIG_H

#define APP_DIR     "sd:/apps/wiivisualizer"
#define CONFIG_PATH APP_DIR "/settings.cfg"
#define KEYS_PATH   APP_DIR "/pairings.bin"
#define LOG_PATH    APP_DIR "/log.txt"

#define NAME_MAX_LEN 20
#define PIN_MAX_LEN  8

typedef struct {
	char name[NAME_MAX_LEN + 1];
	char pin[PIN_MAX_LEN + 1];
	int volume;       /* 0..100 */
	int visual;
	int theme;
	int hud;          /* player panel shown */
} config_t;

void config_defaults(config_t *c);
/* Applies "key=value" lines. Unknown or invalid lines are ignored. */
void config_parse(config_t *c, const char *text);
/* Returns the length written. */
int  config_format(const config_t *c, char *out, int size);
void config_load(config_t *c);
void config_save(const config_t *c);

#endif
