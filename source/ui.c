#include <stdio.h>
#include <string.h>

#include "ui.h"

#define LCD_GREEN 0x40FF60FF
#define LCD_DIM   0x1C7030FF
#define SILVER    0xB8BCC8FF
#define STEEL     0x4A4E60FF
#define DARK      0x14161EFF

enum { ROW_NAME, ROW_PIN, ROW_THEME, ROW_VISUAL, ROW_DEMO, ROW_EXIT, ROW_BACK, ROWS };

/* raised (or sunken) 2000s-style bevel */
static void bevel(float x, float y, float w, float h, int sunken)
{
	rgba_t light = sunken ? DARK : SILVER, shade = sunken ? SILVER : DARK;
	gfx_rect(x, y, w, h, light, light);
	gfx_rect(x + 2, y + 2, w - 2, h - 2, shade, shade);
	if (sunken) gfx_rect(x + 2, y + 2, w - 4, h - 4, 0x000000F0, 0x061008F0);
	else gfx_rect(x + 2, y + 2, w - 4, h - 4, 0x6A7088F0, 0x2C3044F0);
}

static void status_line(const config_t *cfg, const btw_info_t *info, int demo, char *out, int size)
{
	if (!info->usb_ok) snprintf(out, size, "BLUETOOTH NOT AVAILABLE - restart the app from the Homebrew Channel");
	else if (demo) snprintf(out, size, "DEMO SIGNAL - turn it off in the Start menu");
	else if (info->bt.state == BT_ST_ERROR) snprintf(out, size, "Bluetooth error: %s", info->last_log);
	else if (info->bt.state == BT_ST_OFF || info->bt.state == BT_ST_INIT)
		snprintf(out, size, "Starting Bluetooth... if this stays, check log.txt");
	else if (!info->bt.connected) snprintf(out, size, "Pair your phone with \"%s\"%s%s", cfg->name,
	                                       strcmp(cfg->pin, "0000") ? "  PIN " : "", strcmp(cfg->pin, "0000") ? cfg->pin : "");
	else if (info->title[0]) snprintf(out, size, "%s%s%s", info->artist, info->artist[0] ? " - " : "", info->title);
	else snprintf(out, size, "Connected: %s - press play on your phone", info->bt.peer_name[0] ? info->bt.peer_name : "phone");
}

void ui_panel(const config_t *cfg, const btw_info_t *info, const analysis_t *a, float time, int demo)
{
	static char shown[192];
	static float since;
	char line[192];
	float margin = 36, w = gfx_w - margin * 2, y = 368;

	gfx_2d();
	bevel(margin, y, w, 82, 0);
	gfx_text(margin + 10, y + 4, 1, 0xFFFFFFFF, "WII VISUALIZER");
	const char *vis = visuals[cfg->visual].name;
	gfx_text(margin + w - 10 - gfx_text_width(1, vis), y + 4, 1, 0xE0E4F0FF, vis);

	/* LCD with the scrolling title */
	float lx = margin + 8, ly = y + 22, lw = w - 16;
	bevel(lx, ly, lw, 28, 1);
	status_line(cfg, info, demo, line, sizeof(line));
	if (strcmp(line, shown)) {
		strcpy(shown, line);
		since = time;
	}
	float tw = gfx_text_width(1.5f, shown), x = lx + 8;
	gfx_clip(lx + 4, ly, lw - 8, 28);
	if (tw > lw - 16) {
		float offset = (time - since - 2) * 60;     /* wait, then marquee */
		if (offset < 0) offset = 0;
		float period = tw + 80;
		while (offset >= period) offset -= period;
		gfx_text(x - offset, ly + 3, 1.5f, LCD_GREEN, shown);
		gfx_text(x - offset + period, ly + 3, 1.5f, LCD_GREEN, shown);
	} else {
		gfx_text(x, ly + 3, 1.5f, LCD_GREEN, shown);
	}
	gfx_unclip();

	/* transport state, volume, mini spectrum */
	float by = y + 56;
	const char *state = info->bt.streaming && info->bt.play_status != 2 ? "> PLAY"
	                  : info->bt.play_status == 2 ? "|| PAUSE" : info->bt.connected ? "[] STOP" : "... WAIT";
	gfx_text(margin + 10, by + 3, 1, LCD_GREEN, state);

	float vx = margin + 90;
	gfx_text(vx, by + 3, 1, 0xFFFFFFFF, "VOL");
	for (int i = 0; i < 20; i++) {
		rgba_t c = i * 5 < cfg->volume ? LCD_GREEN : LCD_DIM;
		float h = 5 + i * 0.6f;
		gfx_rect(vx + 32 + i * 7, by + 18 - h, 5, h, c, c);
	}

	float sx = vx + 190;
	for (int i = 0; i < 16; i++) {
		float h = a->bands[i * 2] * 18;
		gfx_rect(sx + i * 7, by + 20 - h, 5, h + 1, LCD_GREEN, LCD_DIM);
	}

	const char *hint = "START menu";
	gfx_text(margin + w - 10 - gfx_text_width(1, hint), by + 3, 1, SILVER, hint);
}

void ui_toast(const char *text, float alpha)
{
	if (alpha <= 0) return;
	float w = gfx_text_width(2, text) + 32, x = (gfx_w - w) * 0.5f;
	gfx_2d();
	gfx_rect(x, 40, w, 44, gfx_alpha(STEEL, alpha * 0.85f), gfx_alpha(DARK, alpha * 0.85f));
	gfx_text(x + 16, 46, 2, gfx_alpha(0xFFFFFFFF, alpha), text);
}

void ui_menu_open(menu_t *m)
{
	m->open = 1;
	m->row = 0;
	m->editing = -1;
}

/* characters offered when typing */
static const char *charset(int row)
{
	return row == ROW_PIN ? "0123456789"
	     : " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_'!.";
}

static menu_result_t edit_input(menu_t *m, config_t *cfg, u32 down)
{
	const char *set = charset(m->editing);
	int count = strlen(set), len = strlen(m->text);
	int max = m->editing == ROW_PIN ? PIN_MAX_LEN : NAME_MAX_LEN;

	if (down & PAD_BUTTON_LEFT && m->cursor > 0) m->cursor--;
	if (down & PAD_BUTTON_RIGHT && m->cursor < len && m->cursor < max - 1) m->cursor++;
	if (down & (PAD_BUTTON_UP | PAD_BUTTON_DOWN)) {
		const char *at = m->cursor < len ? strchr(set, m->text[m->cursor]) : NULL;
		int step = down & PAD_BUTTON_UP ? 1 : -1;
		int i = at ? ((int)(at - set) + step + count) % count : 0;
		if (m->cursor >= len) m->text[m->cursor + 1] = 0;
		m->text[m->cursor] = set[i];
	}
	if (down & PAD_BUTTON_X && len > 0) {          /* delete */
		if (m->cursor >= len) m->cursor = len - 1;
		memmove(m->text + m->cursor, m->text + m->cursor + 1, len - m->cursor);
	}
	if (down & PAD_BUTTON_B) m->editing = -1;
	if (down & PAD_BUTTON_A) {
		int row = m->editing;
		len = strlen(m->text);
		while (len > 0 && m->text[len - 1] == ' ') m->text[--len] = 0;
		m->editing = -1;
		if (!len) return MENU_NONE;
		char *dst = row == ROW_PIN ? cfg->pin : cfg->name;
		if (!strcmp(dst, m->text)) return MENU_NONE;
		strcpy(dst, m->text);
		return row == ROW_PIN ? MENU_PIN_CHANGED : MENU_BT_CHANGED;
	}
	return MENU_NONE;
}

menu_result_t ui_menu_input(menu_t *m, config_t *cfg, int *demo, u32 down)
{
	if (m->editing >= 0) return edit_input(m, cfg, down);

	if (down & PAD_BUTTON_UP) m->row = (m->row + ROWS - 1) % ROWS;
	if (down & PAD_BUTTON_DOWN) m->row = (m->row + 1) % ROWS;
	int step = down & PAD_BUTTON_RIGHT ? 1 : down & PAD_BUTTON_LEFT ? -1 : 0;
	if (down & PAD_BUTTON_A && !step) step = 1;

	if (step) {
		if (m->row == ROW_THEME) cfg->theme = (cfg->theme + step + theme_count) % theme_count;
		if (m->row == ROW_VISUAL) cfg->visual = (cfg->visual + step + visual_count) % visual_count;
		if (m->row == ROW_DEMO) *demo = !*demo;
	}
	if (down & PAD_BUTTON_A) {
		if (m->row == ROW_NAME || m->row == ROW_PIN) {
			m->editing = m->row;
			m->cursor = 0;
			strcpy(m->text, m->row == ROW_PIN ? cfg->pin : cfg->name);
		}
		if (m->row == ROW_EXIT) return MENU_EXIT;
		if (m->row == ROW_BACK) return MENU_CLOSE;
	}
	if (down & (PAD_BUTTON_B | PAD_BUTTON_START)) return MENU_CLOSE;
	return MENU_NONE;
}

void ui_menu_draw(const menu_t *m, const config_t *cfg, const btw_info_t *info, int demo)
{
	static const char *const labels[ROWS] = {
		"Bluetooth name", "Bluetooth PIN", "Color theme", "Visualizer", "Demo signal",
		"Exit to Homebrew Channel", "Back",
	};
	float w = 520, h = 380, x = (gfx_w - w) * 0.5f, y = 44;

	gfx_2d();
	bevel(x, y, w, h, 0);
	gfx_text(x + 12, y + 8, 1.5f, 0xFFFFFFFF, "SETTINGS");
	bevel(x + 8, y + 38, w - 16, ROWS * 32 + 12, 1);

	for (int i = 0; i < ROWS; i++) {
		float ry = y + 46 + i * 32;
		if (i == m->row) gfx_rect(x + 12, ry - 2, w - 24, 30, 0x2848A0FF, 0x182868FF);
		gfx_text(x + 20, ry + 2, 1.5f, LCD_GREEN, labels[i]);

		const char *value = i == ROW_NAME ? cfg->name : i == ROW_PIN ? cfg->pin
		                  : i == ROW_THEME ? themes[cfg->theme].name : i == ROW_VISUAL ? visuals[cfg->visual].name
		                  : i == ROW_DEMO ? (demo ? "On" : "Off") : "";
		if (m->editing == i) value = m->text;
		float vx = x + w - 24 - 12 * NAME_MAX_LEN;
		if (m->editing == i)
			gfx_rect(vx + m->cursor * 12, ry + 24, 12, 3, 0xFFFFFFFF, 0xFFFFFFFF);
		gfx_text(vx, ry + 2, 1.5f, 0xFFFFFFFF, value);
	}

	const char *help = m->editing >= 0 ? "Up/Down letter  Left/Right move  X delete  A save  B cancel"
	                                   : "Up/Down select  Left/Right change  A choose  B back";
	gfx_text(x + 16, y + h - 74, 1, 0xFFFFFFFF, help);
	gfx_text(x + 16, y + h - 54, 1, SILVER, "A new PIN forgets paired phones.");
	char log[64];
	snprintf(log, sizeof(log), "BT: %.55s", info->last_log);
	gfx_text(x + 16, y + h - 30, 1, SILVER, log);
}
