/*
 * bt.h - minimal Bluetooth A2DP sink stack (HCI + L2CAP + SDP + AVDTP + SBC).
 *
 * The stack is platform independent: it never touches hardware directly.
 * The platform feeds it raw HCI event and ACL packets and supplies callbacks
 * for sending packets, playing decoded PCM and storing link keys.
 *
 * Not thread safe: the platform must serialise every call into this module.
 *
 * The header avoids <stdbool.h> on purpose so it can be included next to
 * code that defines its own bool type (Nintendont's kernel).
 */
#ifndef BT_H
#define BT_H

#include <stdint.h>

typedef struct {
	/* HCI command packet: opcode (LE16), param length, params. No H4 type byte. */
	void (*send_hci_cmd)(void *ctx, const uint8_t *pkt, int len);
	/* HCI ACL packet including the 4 byte ACL header. No H4 type byte. */
	void (*send_acl)(void *ctx, const uint8_t *pkt, int len);
	/* Decoded audio: n samples per channel at 'rate' Hz. */
	void (*pcm_out)(void *ctx, const int16_t *l, const int16_t *r, int n, int rate);
	/* Stream started (playing=true) or stopped. */
	void (*stream_state)(void *ctx, int playing, int rate);
	/* Persistent pairing storage. load returns true if a key was found. */
	int (*load_link_key)(void *ctx, const uint8_t addr[6], uint8_t key[16]);
	void (*save_link_key)(void *ctx, const uint8_t addr[6], const uint8_t key[16]);
	/* One log line, no trailing newline. */
	void (*log)(void *ctx, const char *msg);
	/* Track info from AVRCP (raw UTF-8), after bt_set_track_info(1). May be NULL. */
	void (*track_info)(void *ctx, const char *title, const char *artist);
	/* Album art for the current song, as a JPEG; len 0 means there is none.
	 * May be NULL. */
	void (*cover_art)(void *ctx, const uint8_t *jpeg, int len);
	void *ctx;
} bt_platform_t;

typedef enum {
	BT_ST_OFF,
	BT_ST_INIT,       /* configuring the controller */
	BT_ST_READY,      /* discoverable, waiting for a phone */
	BT_ST_CONNECTED,  /* phone connected, no audio */
	BT_ST_STREAMING,  /* audio stream started */
	BT_ST_ERROR,
} bt_state_t;

typedef struct {
	bt_state_t state;
	uint8_t local_addr[6];      /* stored LSB first, as on the wire */
	uint8_t hci_version;
	uint16_t manufacturer;
	int ssp;                   /* Secure Simple Pairing enabled */

	int connected;
	uint8_t peer_addr[6];
	char peer_name[64];

	int configured;            /* AVDTP stream configured */
	int sample_rate;
	const char *channel_mode;
	int blocks, subbands, min_bitpool, max_bitpool;
	const char *allocation;
	int last_bitpool;
	int play_status;            /* from AVRCP: -1 unknown, 0 stopped, 1 playing, 2 paused */

	int streaming;
	uint32_t media_packets, sbc_frames, decode_errors, lost_packets, acl_errors;
	uint32_t concealed_packets;  /* lost packets replaced by silence of the same length */

	/* the phone's remote control service, asked once per connection */
	int art_checked;            /* 1 once the phone has answered */
	uint16_t avrcp_version;     /* e.g. 0x0106; 0 if it did not say */
	uint16_t avrcp_features;
	uint16_t cover_art_psm;     /* where cover art is served; 0 if not offered */

	/* link diagnostics, refreshed by bt_request_link_info() */
	int link_info_valid;
	int rssi;                   /* dB relative to the controller's golden range, 0 = fine */
	int link_quality;           /* 0..255, vendor defined, higher is better */
	int link_mode;              /* 0 active, 1 hold, 2 sniff, 3 park */
	uint32_t mode_changes;
} bt_status_t;

void bt_init(const bt_platform_t *platform, const char *device_name, const char *pin);
void bt_start(void);
void bt_handle_event(const uint8_t *buf, int len);
void bt_handle_acl(const uint8_t *buf, int len);
void bt_disconnect(void);
/* Ask the controller for RSSI and link quality of the current connection. */
void bt_request_link_info(void);
/* Phone media controls over AVRCP. Returns 0 if the phone isn't connected
 * for remote control. "Previous" restarts the song or goes back one, as the
 * phone decides (usually: restart unless near the start). */
typedef enum { BT_MEDIA_NEXT, BT_MEDIA_PREVIOUS, BT_MEDIA_PLAY, BT_MEDIA_PAUSE } bt_media_button_t;
int bt_media_button(bt_media_button_t button);
/* Ask the phone for track titles over AVRCP. */
void bt_set_track_info(int enabled);
/* Call regularly (every few tens of ms) with a millisecond clock. */
void bt_poll(uint32_t now_ms);
/* UTF-8 to printable ASCII for game fonts. Returns the output length. */
int bt_to_ascii(const char *utf8, char *out, int outsz);
void bt_get_status(bt_status_t *out);
const char *bt_state_name(bt_state_t s);

#endif
