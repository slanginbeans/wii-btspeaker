/* Retro media player panel and the settings menu. */
#ifndef UI_H
#define UI_H

#include "bt_wii.h"
#include "config.h"
#include "visuals.h"

typedef struct {
	int open;
	int row;
	int editing;        /* row being typed, or -1 */
	int cursor;
	int page;           /* which page of the menu: main, custom palette, sound, sensitivity, album art */
	int from;           /* the main row a page was opened from */
	int part;           /* which colour of the palette is being edited */
	char text[NAME_MAX_LEN + 1];
} menu_t;

typedef enum { MENU_NONE, MENU_CLOSE, MENU_BT_CHANGED, MENU_PIN_CHANGED, MENU_EXIT } menu_result_t;

#define PAD_REPEAT_BUTTONS (PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)

void ui_panel(const config_t *cfg, const btw_info_t *info, const analysis_t *a, float time, int demo);
/* A card with the cover and song, sliding in at the left. age: seconds since it began.
 * Returns 0 once it has finished. */
int ui_card(const char *title, const char *artist, float age);
/* A short message in the middle of the screen. */
void ui_toast(const char *text, float alpha);
void ui_menu_open(menu_t *m);
menu_result_t ui_menu_input(menu_t *m, config_t *cfg, int *demo, u32 down);
void ui_menu_draw(const menu_t *m, const config_t *cfg, const btw_info_t *info, int demo);

#endif
