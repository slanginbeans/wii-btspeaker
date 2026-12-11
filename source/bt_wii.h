/* Runs the Bluetooth stack on the Wii's own Bluetooth module, in its own thread. */
#ifndef BT_WII_H
#define BT_WII_H

#include <stdint.h>
#include "bt/bt.h"

typedef struct {
	bt_status_t bt;
	char title[96];     /* printable ASCII, empty if unknown */
	char artist[64];
	uint32_t track_serial;  /* bumps when title or artist changes */
	int usb_ok;             /* 0: the Bluetooth module could not be opened */
	char last_log[128];
	uint32_t art_serial;    /* bumps when the album art changes */
} btw_info_t;

int  btw_init(const char *name, const char *pin);
void btw_shutdown(void);
void btw_media(bt_media_button_t button);
/* New name or PIN: drops the phone and restarts the stack. A new PIN forgets pairings. */
void btw_restart(const char *name, const char *pin, int forget_keys);
/* Adds a line to log.txt. */
void btw_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void btw_get_info(btw_info_t *out);
/* Copies the current album art (JPEG) and returns its length, 0 for none.
 * Returns -1 if it does not fit. */
int  btw_get_art(uint8_t *out, int size);
/* Writes new log lines, and pairing keys if they changed. Call from the main thread only. */
void btw_save(void);

#endif
