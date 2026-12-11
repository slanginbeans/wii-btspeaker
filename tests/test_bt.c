/* Host test of the media controls: a pretend phone opens AVRCP to the stack. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"

static uint8_t sent[64][256];
static int sent_len[64], count;

static void cmd(void *c, const uint8_t *p, int n) {}
static void acl(void *c, const uint8_t *p, int n)
{
	assert(count < 64 && n <= 256);
	memcpy(sent[count], p, n);
	sent_len[count++] = n;
}
static void pcm(void *c, const int16_t *l, const int16_t *r, int n, int rate) {}
static void state(void *c, int p, int rate) {}
static int load(void *c, const uint8_t a[6], uint8_t k[16]) { return 0; }
static void save(void *c, const uint8_t a[6], const uint8_t k[16]) {}
static void say(void *c, const char *m) {}

static const bt_platform_t platform = { cmd, acl, pcm, state, load, save, say, NULL, NULL };

#define HANDLE 0x0B

static void from_phone(int cid, const uint8_t *data, int n)
{
	uint8_t p[256] = { HANDLE, 0x20, (uint8_t)(n + 4), 0, (uint8_t)n, 0, (uint8_t)cid, (uint8_t)(cid >> 8) };
	memcpy(p + 8, data, n);
	bt_handle_acl(p, n + 8);
}

/* L2CAP payload and channel of a packet we sent */
static const uint8_t *payload(int i, int *cid) { *cid = sent[i][6] | sent[i][7] << 8; return sent[i] + 8; }

/* "controller completed n packets" keeps the ACL queue moving */
static void completed(void)
{
	uint8_t e[7] = { 0x13, 5, 1, HANDLE, 0, 8, 0 };
	for (int i = 0; i < 4; i++) bt_handle_event(e, 7);
}

static int find_avrcp(int ctype, int op_or_pdu, int at)
{
	for (int i = 0; i < count; i++) {
		int cid;
		const uint8_t *p = payload(i, &cid);
		if (sent_len[i] > 8 + at && p[1] == 0x11 && p[2] == 0x0E && p[3] == ctype && p[at] == op_or_pdu) return i;
	}
	return -1;
}

int main(void)
{
	bt_status_t st;
	bt_init(&platform, "Test", "0000");
	bt_set_track_info(1);

	uint8_t request[12] = { 0x04, 10, 1, 2, 3, 4, 5, 6, 0x0C, 0x02, 0x5A, 0x01 };
	bt_handle_event(request, 12);
	uint8_t complete[13] = { 0x03, 11, 0, HANDLE, 0, 1, 2, 3, 4, 5, 6, 1, 0 };
	bt_handle_event(complete, 13);

	assert(!bt_media_button(BT_MEDIA_PLAY));          /* no remote control channel yet */
	bt_get_status(&st);
	assert(st.play_status == -1);

	/* phone opens AVCTP (PSM 0x17) from its channel 0x50 */
	uint8_t conn[8] = { 0x02, 1, 4, 0, 0x17, 0, 0x50, 0 };
	count = 0;
	from_phone(1, conn, 8);
	completed();
	int ours = 0;
	for (int i = 0; i < count; i++) {
		int cid;
		const uint8_t *p = payload(i, &cid);
		if (cid == 1 && p[0] == 0x03) ours = p[4] | p[5] << 8;
	}
	assert(ours);
	uint8_t conf_req[8] = { 0x04, 2, 4, 0, (uint8_t)ours, 0, 0, 0 };
	from_phone(1, conf_req, 8);
	uint8_t conf_rsp[10] = { 0x05, 3, 6, 0, (uint8_t)ours, 0, 0, 0, 0, 0 };
	from_phone(1, conf_rsp, 10);
	completed();

	/* registered for playback status (PDU 0x31, event 0x01) */
	int reg = find_avrcp(0x03, 0x31, 9);
	assert(reg >= 0);

	/* phone: interim "playing", then changed "paused" */
	uint8_t playing[] = { 0x02, 0x11, 0x0E, 0x0F, 0x48, 0x00, 0x00, 0x19, 0x58, 0x31, 0x00, 0x00, 0x02, 0x01, 0x01 };
	from_phone(ours, playing, sizeof(playing));
	bt_get_status(&st);
	assert(st.play_status == 1);
	uint8_t paused[] = { 0x02, 0x11, 0x0E, 0x0D, 0x48, 0x00, 0x00, 0x19, 0x58, 0x31, 0x00, 0x00, 0x02, 0x01, 0x02 };
	from_phone(ours, paused, sizeof(paused));
	completed();
	bt_get_status(&st);
	assert(st.play_status == 2);

	/* play and pause go out as press + release pass-through commands */
	const struct { bt_media_button_t b; int op; } buttons[] = {
		{ BT_MEDIA_NEXT, 0x4B }, { BT_MEDIA_PREVIOUS, 0x4C }, { BT_MEDIA_PLAY, 0x44 }, { BT_MEDIA_PAUSE, 0x46 },
	};
	for (int i = 0; i < 4; i++) {
		count = 0;
		assert(bt_media_button(buttons[i].b));
		completed();
		assert(find_avrcp(0x00, 0x7C, 5) >= 0);
		assert(find_avrcp(0x00, buttons[i].op, 6) >= 0);
		assert(find_avrcp(0x00, buttons[i].op | 0x80, 6) >= 0);
	}
	puts("bluetooth control tests passed");
	return 0;
}
