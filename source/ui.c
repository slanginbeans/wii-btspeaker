#include <stdio.h>
#include <string.h>

#include "art.h"
#include "ui.h"

#define LCD_GREEN 0x40FF60FF
#define LCD_DIM   0x1C7030FF
#define SILVER    0xB8BCC8FF
#define STEEL     0x4A4E60FF
#define DARK      0x14161EFF

enum { ROW_NAME, ROW_PIN, ROW_THEME, ROW_CUSTOM, ROW_VISUAL, ROW_ART_BACK, ROW_ART_SHAPES, ROW_ART_CENTER, ROW_DEMO, ROW_FORGET, ROW_EXIT, ROW_BACK, ROWS };
enum { CROW_PART, CROW_RED, CROW_GREEN, CROW_BLUE, CROW_BRIGHT, CROW_CONTRAST, CROW_SATURATION,
       CROW_RESET, CROW_BACK, CROWS };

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
	/* not when the picture is already the main view */
	if (art_ready() && visuals[cfg->visual].draw != draw_album_art) {
		bevel(margin, y - 100, 96, 96, 0);
		art_draw(margin + 4, y - 96, 88);
	}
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
	m->colours = 0;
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

static int stepped(int v, int step, int lo, int hi)
{
	v += step;
	return v < lo ? lo : v > hi ? hi : v;
}

static void colours_input(menu_t *m, config_t *cfg, u32 down)
{
	custom_t *u = &cfg->custom;
	if (down & PAD_BUTTON_UP) m->row = (m->row + CROWS - 1) % CROWS;
	if (down & PAD_BUTTON_DOWN) m->row = (m->row + 1) % CROWS;
	int step = down & PAD_BUTTON_RIGHT ? 1 : down & PAD_BUTTON_LEFT ? -1 : 0;
	if (m->row == CROW_PART && down & PAD_BUTTON_A && !step) step = 1;
	if (step) {
		if (m->row == CROW_PART) m->part = (m->part + step + CUSTOM_PARTS) % CUSTOM_PARTS;
		if (m->row >= CROW_RED && m->row <= CROW_BLUE) {
			int *v = &u->rgb[m->part][m->row - CROW_RED];
			*v = stepped(*v, step * 8, 0, 255);
		}
		if (m->row == CROW_BRIGHT) u->brightness = stepped(u->brightness, step * 5, -50, 50);
		if (m->row == CROW_CONTRAST) u->contrast = stepped(u->contrast, step * 5, 50, 150);
		if (m->row == CROW_SATURATION) u->saturation = stepped(u->saturation, step * 10, 0, 200);
	}
	if (down & PAD_BUTTON_A && m->row == CROW_RESET) custom_defaults(u);
	if (down & (PAD_BUTTON_B | PAD_BUTTON_START) || (down & PAD_BUTTON_A && m->row == CROW_BACK)) {
		m->colours = 0;
		m->row = ROW_CUSTOM;
	}
}

menu_result_t ui_menu_input(menu_t *m, config_t *cfg, int *demo, u32 down)
{
	if (m->editing >= 0) return edit_input(m, cfg, down);
	if (m->colours) {
		colours_input(m, cfg, down);
		return MENU_NONE;
	}

	if (down & PAD_BUTTON_UP) m->row = (m->row + ROWS - 1) % ROWS;
	if (down & PAD_BUTTON_DOWN) m->row = (m->row + 1) % ROWS;
	int step = down & PAD_BUTTON_RIGHT ? 1 : down & PAD_BUTTON_LEFT ? -1 : 0;
	if (down & PAD_BUTTON_A && !step) step = 1;

	if (step) {
		if (m->row == ROW_THEME) cfg->theme = (cfg->theme + step + theme_count) % theme_count;
		if (m->row == ROW_VISUAL) cfg->visual = (cfg->visual + step + visual_count) % visual_count;
		if (m->row == ROW_DEMO) *demo = !*demo;
		if (m->row == ROW_ART_BACK) cfg->art_backdrop = !cfg->art_backdrop;
		if (m->row == ROW_ART_SHAPES) cfg->art_shapes = !cfg->art_shapes;
		if (m->row == ROW_ART_CENTER) cfg->art_center = !cfg->art_center;
	}
	if (down & PAD_BUTTON_A) {
		if (m->row == ROW_NAME || m->row == ROW_PIN) {
			m->editing = m->row;
			m->cursor = 0;
			strcpy(m->text, m->row == ROW_PIN ? cfg->pin : cfg->name);
		}
		if (m->row == ROW_CUSTOM) {
			cfg->theme = theme_count - 1;           /* so the changes can be seen */
			m->colours = 1;
			m->row = CROW_PART;
		}
		else if (m->row == ROW_FORGET) return MENU_PIN_CHANGED;
		else if (m->row == ROW_EXIT) return MENU_EXIT;
		else if (m->row == ROW_BACK) return MENU_CLOSE;
	}
	if (down & (PAD_BUTTON_B | PAD_BUTTON_START)) return MENU_CLOSE;
	return MENU_NONE;
}

/* narrow and to one side, so the colours can be watched while changing them */
static void colours_draw(const menu_t *m, const config_t *cfg)
{
	static const char *const parts[CUSTOM_PARTS] = { "Low", "High", "Accent", "Background" };
	static const char *const labels[CROWS] = {
		"Color", "Red", "Green", "Blue", "Brightness", "Contrast", "Saturation", "Reset", "Back",
	};
	const custom_t *u = &cfg->custom;
	float x = 24, y = 40, w = 300;

	gfx_2d();
	bevel(x, y, w, 330, 0);
	gfx_text(x + 12, y + 8, 1.5f, 0xFFFFFFFF, "CUSTOM PALETTE");
	bevel(x + 8, y + 38, w - 16, CROWS * 26 + 12, 1);
	for (int i = 0; i < CROWS; i++) {
		float ry = y + 44 + i * 26;
		if (i == m->row) gfx_rect(x + 12, ry - 2, w - 24, 25, 0x2848A0FF, 0x182868FF);
		gfx_text(x + 20, ry, 1.5f, LCD_GREEN, labels[i]);
		char value[16] = "";
		if (i == CROW_PART) snprintf(value, sizeof(value), "%s", parts[m->part]);
		if (i >= CROW_RED && i <= CROW_BLUE) snprintf(value, sizeof(value), "%d", u->rgb[m->part][i - CROW_RED]);
		if (i == CROW_BRIGHT) snprintf(value, sizeof(value), "%+d", u->brightness);
		if (i == CROW_CONTRAST) snprintf(value, sizeof(value), "%d%%", u->contrast);
		if (i == CROW_SATURATION) snprintf(value, sizeof(value), "%d%%", u->saturation);
		gfx_text(x + w - 20 - gfx_text_width(1.5f, value), ry, 1.5f, 0xFFFFFFFF, value);
	}
	const int *c = u->rgb[m->part];
	rgba_t swatch = RGBA(c[0], c[1], c[2], 255);
	gfx_rect(x + w - 56, y + 8, 40, 22, swatch, swatch);
}

void ui_menu_draw(const menu_t *m, const config_t *cfg, const btw_info_t *info, int demo)
{
	static const char *const labels[ROWS] = {
		"Bluetooth name", "Bluetooth PIN", "Color palette", "Edit custom palette", "Visualizer",
		"Art backdrop", "Art on shapes", "Art in center", "Demo signal", "Forget paired phones", "Exit to Homebrew Channel", "Back",
	};
	if (m->colours) {
		colours_draw(m, cfg);
		return;
	}
	float w = 520, h = 450, x = (gfx_w - w) * 0.5f, y = 14;

	gfx_2d();
	bevel(x, y, w, h, 0);
	gfx_text(x + 12, y + 8, 1.5f, 0xFFFFFFFF, "SETTINGS");
	bevel(x + 8, y + 38, w - 16, ROWS * 26 + 12, 1);

	for (int i = 0; i < ROWS; i++) {
		float ry = y + 44 + i * 26;
		if (i == m->row) gfx_rect(x + 12, ry - 2, w - 24, 25, 0x2848A0FF, 0x182868FF);
		gfx_text(x + 20, ry + 2, 1.5f, LCD_GREEN, labels[i]);

		const char *value = i == ROW_NAME ? cfg->name : i == ROW_PIN ? cfg->pin
		                  : i == ROW_THEME ? theme_name(cfg->theme) : i == ROW_VISUAL ? visuals[cfg->visual].name
		                  : i == ROW_DEMO ? (demo ? "On" : "Off")
		                  : i == ROW_ART_BACK ? (cfg->art_backdrop ? "On" : "Off")
		                  : i == ROW_ART_SHAPES ? (cfg->art_shapes ? "On" : "Off")
		                  : i == ROW_ART_CENTER ? (cfg->art_center ? "On" : "Off") : "";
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
