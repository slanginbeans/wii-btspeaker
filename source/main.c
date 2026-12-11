/* Wii Visualizer: a Bluetooth speaker with visuals, run with GameCube controllers. */
#include <fat.h>
#include <gccore.h>
#include <math.h>
#include <ogc/irq.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "analysis.h"
#include "art.h"
#include "audio.h"
#include "bt/cover.h"
#include "bt_wii.h"
#include "config.h"
#include "gfx.h"
#include "ui.h"
#include "visuals.h"

typedef struct {
	u32 down;                  /* newly pressed on any port, with D-pad repeat */
	float sx, sy, cx, cy;      /* sticks, -1..1, the one pushed furthest */
} input_t;

static volatile int quit;

static void on_reset(u32 irq, void *ctx) { quit = 1; }
static void on_power(void) { quit = 2; }

static float axis(int v)
{
	if (v > -18 && v < 18) return 0;       /* dead zone */
	float f = (v > 0 ? v - 18 : v + 18) / 70.0f;
	return f > 1 ? 1 : f < -1 ? -1 : f;
}

static void furthest(float *out, float v)
{
	if (fabsf(v) > fabsf(*out)) *out = v;
}

static void read_pads(input_t *in, float dt)
{
	static u32 trig_held[PAD_CHANMAX];
	static float held_for;
	u32 held = 0;
	*in = (input_t){ 0 };
	PAD_ScanPads();
	for (int i = 0; i < PAD_CHANMAX; i++) {
		in->down |= PAD_ButtonsDown(i) & ~(PAD_TRIGGER_L | PAD_TRIGGER_R);
		held |= PAD_ButtonsHeld(i);

		/* L and R: a half press is enough */
		u32 trig = 0;
		if (PAD_TriggerL(i) > 90 || PAD_ButtonsHeld(i) & PAD_TRIGGER_L) trig |= PAD_TRIGGER_L;
		else if (PAD_TriggerL(i) > 50) trig |= trig_held[i] & PAD_TRIGGER_L;
		if (PAD_TriggerR(i) > 90 || PAD_ButtonsHeld(i) & PAD_TRIGGER_R) trig |= PAD_TRIGGER_R;
		else if (PAD_TriggerR(i) > 50) trig |= trig_held[i] & PAD_TRIGGER_R;
		in->down |= trig & ~trig_held[i];
		trig_held[i] = trig;

		furthest(&in->sx, axis(PAD_StickX(i)));
		furthest(&in->sy, axis(PAD_StickY(i)));
		furthest(&in->cx, axis(PAD_SubStickX(i)));
		furthest(&in->cy, axis(PAD_SubStickY(i)));
	}
	if (held & PAD_REPEAT_BUTTONS) {
		held_for += dt;
		if (held_for > 0.45f) {
			in->down |= held & PAD_REPEAT_BUTTONS;
			held_for -= 0.09f;
		}
	} else {
		held_for = 0;
	}
}

/* A made-up beat so the visuals can be seen (silently) without a phone. */
static void demo_signal(int16_t *out, int n, float time)
{
	float beat = time * 2.0f - floorf(time * 2.0f);         /* 120 BPM */
	float kick = expf(-beat * 9);
	static const float notes[4] = { 220, 277, 330, 440 };
	float note = notes[(int)(time * 4) & 3];
	for (int i = 0; i < n; i++) {
		float t = time + (float)i / AUDIO_RATE;
		float v = kick * sinf(2 * M_PI * 60 * t) * 0.6f
		        + sinf(2 * M_PI * note * t) * 0.18f
		        + sinf(2 * M_PI * note * 5.02f * t) * 0.08f * (0.5f + 0.5f * sinf(time * 1.7f))
		        + ((rand() & 255) - 128) / 128.0f * 0.12f * expf(-fmodf(time * 4, 1) * 12);
		out[i] = (int16_t)(v * 30000);
	}
}

int main(void)
{
	static config_t cfg;
	static analysis_t analysis;
	static btw_info_t info;
	static int16_t samples[AN_SAMPLES];
	menu_t menu = { 0 };
	char toast[64] = "", card_title[64] = "", card_artist[64] = "";
	float card_age = 99, card_wait = 0;
	int card_waiting = 0;
	float toast_time = 0, pulse = 0, pulse_to = 0, yaw = 0, pitch = 0, zoom = 1, time = 0;
	int demo = 0, dirty = 0, locked = 0;
	float save_in = 0;
	u32 track_serial = 0, art_serial = 0;
	static u8 jpeg[COVER_IMAGE_MAX];
	unsigned slowest_us = 0;
	unsigned bad_frames = 0;
	float report_in = 5;

	gfx_init();
	PAD_Init();
	SYS_SetResetCallback(on_reset);
	SYS_SetPowerCallback(on_power);

	int sd = fatInitDefault();
	if (sd) {
		mkdir("sd:/apps", 0777);
		mkdir(APP_DIR, 0777);
		config_load(&cfg);
	} else {
		config_defaults(&cfg);
	}
	cfg.visual %= visual_count;
	cfg.theme %= theme_count;

	analysis_init(&analysis);
	audio_init();
	audio_set_volume(cfg.volume);
	btw_init(cfg.name, cfg.pin);

	u64 last = gettime();
	while (!quit) {
		u64 now = gettime();
		float dt = diff_usec(last, now) / 1e6f;
		last = now;
		if (dt > 0.1f) dt = 0.1f;
		time += dt;

		input_t in;
		read_pads(&in, dt);
		btw_get_info(&info);

		int burst = 0;
		config_t before = cfg;
		if (menu.open) {
			switch (ui_menu_input(&menu, &cfg, &demo, in.down)) {
			case MENU_CLOSE: menu.open = 0; break;
			case MENU_EXIT: quit = 1; break;
			case MENU_BT_CHANGED: btw_restart(cfg.name, cfg.pin, 0); break;
			case MENU_PIN_CHANGED: btw_restart(cfg.name, cfg.pin, 1); break;
			case MENU_NONE: break;
			}
		} else {
			u32 d = in.down;
			if (d & PAD_BUTTON_START) ui_menu_open(&menu);
			if (d & PAD_BUTTON_A) {
				/* use the phone's reported state; fall back to whether audio is flowing */
				int playing = info.bt.play_status >= 0 ? info.bt.play_status == 1 : info.bt.streaming;
				btw_media(playing ? BT_MEDIA_PAUSE : BT_MEDIA_PLAY);
				snprintf(toast, sizeof(toast), playing ? "PAUSE" : "PLAY");
				toast_time = 1.5f;
			}
			if (d & (PAD_TRIGGER_L | PAD_TRIGGER_R)) {
				int next = d & PAD_TRIGGER_R;
				btw_media(next ? BT_MEDIA_NEXT : BT_MEDIA_PREVIOUS);
				snprintf(toast, sizeof(toast), next ? "NEXT >>" : "<< PREVIOUS");
				toast_time = 1.5f;
			}
			if (d & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)) {
				cfg.visual = (cfg.visual + (d & PAD_BUTTON_RIGHT ? 1 : visual_count - 1)) % visual_count;
				snprintf(toast, sizeof(toast), "%s", visuals[cfg.visual].name);
				toast_time = 1.5f;
			}
			if (d & (PAD_BUTTON_UP | PAD_BUTTON_DOWN)) {
				cfg.volume += d & PAD_BUTTON_UP ? 5 : -5;
				if (cfg.volume > 100) cfg.volume = 100;
				if (cfg.volume < 0) cfg.volume = 0;
				snprintf(toast, sizeof(toast), "VOLUME %d%%", cfg.volume);
				toast_time = 1.5f;
			}
			if (d & PAD_BUTTON_X) {
				cfg.theme = (cfg.theme + 1) % theme_count;
				snprintf(toast, sizeof(toast), "Theme: %s", theme_name(cfg.theme));
				toast_time = 1.5f;
			}
			if (d & PAD_BUTTON_Y) { pulse_to = 1; burst = 1; }
			if (d & PAD_TRIGGER_Z) cfg.hud = !cfg.hud;

			if (d & PAD_BUTTON_B) {
				locked = !locked;
				snprintf(toast, sizeof(toast), locked ? "CAMERA LOCKED" : "CAMERA UNLOCKED");
				toast_time = 1.5f;
			}

			/* sticks: the view springs back to centre when released, unless
			 * it is locked, which holds it exactly where it was */
			if (!locked) {
				float k = 1 - expf(-dt * 6);
				yaw += (in.sx - yaw) * k;
				pitch += (-in.sy - pitch) * k;
				zoom *= expf(in.cy * dt * 1.2f);
				if (zoom < 0.6f) zoom = 0.6f;
				if (zoom > 1.5f) zoom = 1.5f;        /* closer puts the camera inside the shapes */
			}
		}
		audio_set_volume(cfg.volume);
		audio_set_eq(cfg.bass, cfg.treble, cfg.loudness, cfg.volume);

		/* save preferences a moment after the last change, not on every step */
		if (!config_equal(&before, &cfg)) {
			dirty = 1;
			save_in = 2;
		}
		save_in -= dt;
		if (sd && dirty && save_in <= 0) {
			config_save(&cfg);
			dirty = 0;
		}
		if (sd) btw_save();

		if (info.art_serial != art_serial) {
			art_serial = info.art_serial;
			int n = btw_get_art(jpeg, sizeof(jpeg));
			if (!art_set(jpeg, n)) btw_note("album art: could not decode %d bytes", n);
			art_palette_t colours;
			theme_set_art(art_palette(&colours) ? &colours : NULL);
			if (card_waiting) card_wait = 0;          /* the cover is here: show the card */
		}

		if (info.track_serial != track_serial) {
			track_serial = info.track_serial;
			if (info.title[0] && cfg.card) {
				card_waiting = 1;
				card_wait = 1.5f;                       /* give the new cover a moment to arrive */
			} else if (info.title[0]) {
				snprintf(toast, sizeof(toast), "%.40s", info.title);
				toast_time = 3;
			}
		}

		if (demo) demo_signal(samples, AN_SAMPLES, time);
		else audio_tap(samples, AN_SAMPLES);
		analysis_update(&analysis, samples, AUDIO_RATE, dt, &cfg.tune);
		if (card_waiting && (card_wait -= dt) <= 0) {
			card_waiting = 0;
			card_age = 0;
			snprintf(card_title, sizeof(card_title), "%.60s", info.title);
			snprintf(card_artist, sizeof(card_artist), "%.60s", info.artist);
		}
		/* ramp into the Y effect instead of snapping to it */
		pulse_to *= expf(-dt * 3);
		pulse += (pulse_to - pulse) * (1 - expf(-dt * 12));

		theme_t theme;
		theme_get(cfg.theme, &cfg.custom, time, &theme);
		scene_t scene = {
			.a = &analysis, .theme = &theme, .time = time, .dt = dt,
			.yaw = yaw, .pitch = pitch, .zoom = zoom, .pulse = pulse, .burst = burst,
			.title = info.title, .artist = info.artist,
			.spin = cfg.spin, .art_shapes = cfg.art_shapes, .art_center = cfg.art_center,
		};
		/* Send the frame's drawing commands without interrupts, so no other
		 * thread or handler can run in the middle of them. It lasts a few
		 * milliseconds, well inside the audio and USB buffers. */
		u32 level = IRQ_Disable();
		u64 draw_start = gettime();
		gfx_begin_frame();
		gfx_2d();
		gfx_rect(0, 0, gfx_w, gfx_h, scene.theme->bg_top, scene.theme->bg_bottom);
		if (cfg.art_backdrop && art_ready() && visuals[cfg.visual].draw != draw_album_art) {
			/* dim, and brighter with the beat; the square fills the screen width */
			unsigned g = 64 + (unsigned)(analysis.soft_beat * 70);
			art_draw_tint(0, (gfx_h - gfx_w) * 0.5f, gfx_w, g << 24 | g << 16 | g << 8 | 255);
		}
		visuals[cfg.visual].draw(&scene);
		if (cfg.hud) ui_panel(&cfg, &info, &analysis, time, demo);
		if (card_age < 99) {
			if (!ui_card(card_title, card_artist, card_age)) card_age = 99;
			else card_age += dt;
		}
		if (toast_time > 0) {
			toast_time -= dt;
			ui_toast(toast, toast_time * 3);
		}
		if (menu.open) ui_menu_draw(&menu, &cfg, &info, demo);
		const char *problem = gfx_end_frame();
		unsigned draw_us = (unsigned)ticks_to_microsecs(gettime() - draw_start);
		IRQ_Restore(level);
		if (draw_us > slowest_us) slowest_us = draw_us;
		if (problem) {
			bad_frames++;
			if (bad_frames <= 20) btw_note("graphics check: %s (%s)", problem, visuals[cfg.visual].name);
		}
		report_in -= dt;
		if (report_in <= 0) {
			btw_note("drawing %s: slowest frame %u us, bad recordings %u, overwritten %u, wild vertices %u%s",
				visuals[cfg.visual].name, slowest_us, bad_frames, gfx_overwritten, gfx_wild, demo ? " (demo)" : "");
			slowest_us = 0;
			report_in = 5;
		}
		gfx_present();
	}

	if (sd && dirty) config_save(&cfg);
	btw_shutdown();
	if (sd) btw_save();
	audio_shutdown();
	gfx_shutdown();
	if (quit == 2) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
	return 0;
}
