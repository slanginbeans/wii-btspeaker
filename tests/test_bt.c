/* Host test of the media controls: a pretend phone opens AVRCP to the stack. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "cover.h"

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

static uint8_t got[6000];
static int got_len = -1;
static void art(void *c, const uint8_t *p, int n)
{
	got_len = n;
	if (n) memcpy(got, p, n);
}

static const bt_platform_t platform = { cmd, acl, pcm, state, load, save, say, NULL, art, NULL };

#define HANDLE 0x0B

static void from_phone(int cid, const uint8_t *data, int n)
{
	assert(n <= 248);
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

/* The phone's answer, in two pieces: AVRCP 1.6 target with an OBEX channel. */
static const uint8_t answer[] = {
	0x35, 0x3C, 0x35, 0x3A,
	0x09, 0x00, 0x09, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0E, 0x09, 0x01, 0x06,
	0x09, 0x00, 0x0D, 0x35, 0x22,
	0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x1B, 0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x04,
	0x35, 0x0E, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x10, 0x03, 0x35, 0x04, 0x19, 0x00, 0x08, 0x00,
	0x09, 0x03, 0x11, 0x09, 0x01, 0x41,
};

/* index of the last SDP request we sent, or -1 */
static int sdp_request(int cid_wanted)
{
	int found = -1;
	for (int i = 0; i < count; i++) {
		int cid;
		const uint8_t *p = payload(i, &cid);
		if (cid == cid_wanted && p[0] == 0x06) found = i;
	}
	return found;
}

static void test_cover_art(int avctp);

static void test_cover_art_question(int avctp)
{
	/* find our connection request to PSM 1 (it went out when AVRCP opened) */
	int ours = 0;
	for (int i = 0; i < count; i++) {
		int cid;
		const uint8_t *p = payload(i, &cid);
		if (cid == 1 && p[0] == 0x02 && p[4] == 0x01) ours = p[6] | p[7] << 8;
	}
	assert(ours && ours != avctp);
	count = 0;
	uint8_t rsp[12] = { 0x03, 1, 8, 0, 0x60, 0, (uint8_t)ours, 0, 0, 0, 0, 0 };
	from_phone(1, rsp, 12);
	uint8_t conf_req[8] = { 0x04, 9, 4, 0, (uint8_t)ours, 0, 0, 0 };
	from_phone(1, conf_req, 8);
	uint8_t conf_rsp[10] = { 0x05, 10, 6, 0, (uint8_t)ours, 0, 0, 0, 0, 0 };
	from_phone(1, conf_rsp, 10);
	completed();

	int split = 30, tid_at;
	for (int part = 0; part < 2; part++) {
		int i = sdp_request(0x60);
		assert(i >= 0);
		int cid;
		const uint8_t *q = payload(i, &cid);
		tid_at = q[2];
		int n = part ? (int)sizeof(answer) - split : split;
		uint8_t p[128] = { 0x07, 0, (uint8_t)tid_at, 0, 0, 0, (uint8_t)n };
		memcpy(p + 7, answer + (part ? split : 0), n);
		int len = 7 + n;
		p[len++] = part ? 0 : 2;                         /* continuation state */
		if (!part) { p[len++] = 0xAB; p[len++] = 0xCD; }
		p[4] = (uint8_t)(len - 5);
		count = 0;
		from_phone(ours, p, len);
		completed();
	}

	bt_status_t st;
	bt_get_status(&st);
	assert(st.art_checked && st.avrcp_version == 0x0106);
	assert(st.cover_art_psm == 0x1003 && st.avrcp_features == 0x0141);

	test_cover_art(avctp);

	/* cut off and nonsense answers must be harmless */
	for (int n = 1; n < 24; n++) from_phone(ours, answer, n);
	completed();
}

/* ---- album art ---------------------------------------------------------- */

static int art_local;                 /* our end of the cover art channel */
static uint8_t phone_seq, our_next;

/* the last I-frame we sent on the art channel; checks its checksum */
static const uint8_t *our_obex(int *len)
{
	for (int i = count - 1; i >= 0; i--) {
		int cid;
		const uint8_t *p = payload(i, &cid);
		int n = sent[i][4] | sent[i][5] << 8;
		if (cid != 0x70 || (p[0] & 1)) continue;
		uint16_t crc = cover_fcs(0, sent[i] + 4, 4 + n - 2);
		assert(p[n - 2] == (crc & 255) && p[n - 1] == crc >> 8);
		assert((p[0] >> 1) == our_next);
		our_next++;
		*len = n - 4;
		return p + 2;
	}
	return NULL;
}

static void art_frame(const uint8_t *data, int n, int sar, int sdu_len, int spoil)
{
	uint8_t f[240], head[4];
	int o = 2;
	uint16_t control = (uint16_t)(phone_seq << 1 | our_next << 8 | sar << 14);
	f[0] = control & 255; f[1] = control >> 8;
	if (sar == 1) { f[o++] = sdu_len & 255; f[o++] = sdu_len >> 8; }
	memcpy(f + o, data, n);
	o += n;
	head[0] = (o + 2) & 255; head[1] = (o + 2) >> 8; head[2] = art_local; head[3] = art_local >> 8;
	uint16_t crc = cover_fcs(cover_fcs(0, head, 4), f, o);
	f[o++] = (crc & 255) ^ spoil; f[o++] = crc >> 8;
	count = 0;
	from_phone(art_local, f, o);
	completed();
	if (!spoil) phone_seq++;
}

static void test_cover_art(int avctp)
{
	assert(cover_fcs(0, (const uint8_t *)"123456789", 9) == 0xBB3D);
	/* let the controller take whole packets, so the test can read them */
	uint8_t buffers[] = { 0x0E, 11, 1, 0x05, 0x10, 0, 0x90, 0x01, 0, 8, 0, 0, 0 };
	bt_handle_event(buffers, sizeof(buffers));

	/* the stack asked for the channel on the PSM from the phone's record */
	for (int i = 0; i < count; i++) {
		int cid;
		const uint8_t *p = payload(i, &cid);
		if (cid == 1 && p[0] == 0x02 && p[4] == 0x03 && p[5] == 0x10) art_local = p[6] | p[7] << 8;
	}
	assert(art_local);
	count = 0;
	uint8_t rsp[12] = { 0x03, 1, 8, 0, 0x70, 0, (uint8_t)art_local, 0, 0, 0, 0, 0 };
	from_phone(1, rsp, 12);
	completed();
	uint8_t conf[19] = { 0x04, 11, 15, 0, (uint8_t)art_local, 0, 0, 0,
	                     0x04, 9, 3, 6, 3, 0, 0, 0, 0, 0xF3, 0x03 };
	count = 0;
	from_phone(1, conf, 19);
	completed();
	int cid;
	const uint8_t *p = payload(0, &cid);
	assert(p[0] == 0x05 && p[8] == 0 && p[10] == 0x04 && p[12] == 3 && p[19] == 0xF3 && p[20] == 0x03);
	uint8_t conf_rsp[10] = { 0x05, 12, 6, 0, (uint8_t)art_local, 0, 0, 0, 0, 0 };
	count = 0;
	from_phone(1, conf_rsp, 10);
	completed();

	int len;
	const uint8_t *q = our_obex(&len);
	assert(q && q[0] == 0x80 && len == 26 && q[10] == 0x71);

	/* a damaged frame is ignored */
	uint8_t hello[12] = { 0xA0, 0, 12, 0x10, 0, 0x07, 0xD0, 0xCB, 0, 0, 0, 9 };
	art_frame(hello, 12, 0, 0, 1);
	assert(count == 0);
	art_frame(hello, 12, 0, 0, 0);

	/* now connected: the song details are asked for again, with the handle */
	int i = find_avrcp(1, 0x20, 9);
	assert(i >= 0);
	const uint8_t *a = payload(i, &cid);
	assert(a[12] == 21 && a[21] == 3 && a[33] == 8);

	uint8_t attrs[] = { 0x02, 0x11, 0x0E, 0x0C, 0x48, 0x00, 0x00, 0x19, 0x58, 0x20, 0x00, 0x00, 25,
	                    2, 0, 0, 0, 1, 0, 106, 0, 1, 'x', 0, 0, 0, 8, 0, 106, 0, 7, '1', '0', '0', '0', '0', '0', '4' };
	attrs[12] = sizeof(attrs) - 13;
	got_len = -1;
	count = 0;
	from_phone(avctp, attrs, sizeof(attrs));
	completed();
	assert(got_len == -1);                     /* the old picture stays until the new one is in */
	q = our_obex(&len);
	assert(q && q[0] == 0x83 && q[3] == 0xCB && q[7] == 9 && q[8] == 0x42);
	assert(!memcmp(q + 11, "x-bt/img-thm", 13) && q[24] == 0x30 && q[28] == '1' && q[40] == '4');

	/* the picture: one reply in two frames, then the end in a third */
	uint8_t part[3 + 3 + 300] = { 0x90, 0, 0, 0x48, 0x01, 0x2F };
	int whole = 3 + 3 + 300;
	part[1] = whole >> 8; part[2] = whole & 255;
	for (int k = 0; k < 300; k++) part[6 + k] = (uint8_t)k;
	art_frame(part, 200, 1, whole, 0);
	assert(!our_obex(&len));
	art_frame(part + 200, whole - 200, 2, 0, 0);
	q = our_obex(&len);
	assert(q && q[0] == 0x83 && len == 8);

	uint8_t last[10] = { 0xA0, 0, 10, 0x49, 0, 7, 'D', 'O', 'N', 'E' };
	art_frame(last, 10, 0, 0, 0);
	assert(got_len == 304 && got[0] == 0 && got[299] == (uint8_t)299 && !memcmp(got + 300, "DONE", 4));

	/* junk must be harmless */
	for (int n = 0; n < 60; n++) {
		uint8_t junk[64];
		for (int k = 0; k < 64; k++) junk[k] = (uint8_t)(k * 7 + n);
		from_phone(art_local, junk, n);
		art_frame(junk, n, n & 3, n * 50, 0);
	}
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
	test_cover_art_question(ours);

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
	/* we also open an SDP channel to ask about cover art */
	count = 0;
	uint8_t again[4] = { 0 };
	(void)again;
	puts("bluetooth control tests passed");
	return 0;
}
