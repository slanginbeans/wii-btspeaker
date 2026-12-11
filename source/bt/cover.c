#include <stdio.h>
#include <string.h>

#include "cover.h"

/* OBEX */
#define OP_CONNECT    0x80
#define OP_GET        0x83
#define RSP_CONTINUE  0x90
#define RSP_OK        0xA0
#define HI_TYPE       0x42
#define HI_TARGET     0x46
#define HI_BODY       0x48
#define HI_END_BODY   0x49
#define HI_HANDLE     0x30
#define HI_CONNECTION 0xCB

/* L2CAP enhanced retransmission mode control field */
#define CTL_SFRAME  0x0001
#define CTL_BIT4    0x0010      /* poll */
#define CTL_BIT7    0x0080      /* final */
#define S_RR  0
#define S_REJ 1
#define SAR_WHOLE  0
#define SAR_START  1
#define SAR_END    2
#define SAR_MIDDLE 3

#define RETRY_MS  2000
#define MAX_TRIES 4

static const uint8_t cover_uuid[16] = {
	0x71, 0x63, 0xDD, 0x54, 0x4A, 0x7E, 0x11, 0xE2, 0xB4, 0x7C, 0x00, 0x50, 0xC2, 0x49, 0x00, 0x48,
};

static struct {
	const cover_io_t *io;
	uint16_t local_cid, remote_cid;

	/* sending: one frame outstanding at a time, our requests are tiny */
	uint8_t tx_seq;
	uint8_t pending[96];
	int pending_len;
	uint32_t sent_at;
	int tries;

	/* receiving */
	uint8_t expected;
	bool rejected;                   /* already asked for a resend */
	uint8_t sdu[COVER_SDU_MAX];
	int sdu_len, sdu_total;

	/* OBEX */
	bool connected, busy;
	uint32_t connection;
	char next[COVER_HANDLE_LEN + 1]; /* asked for while busy */
	uint8_t image[COVER_IMAGE_MAX];
	int image_len;
} c;

static void say(const char *msg)
{
	if (c.io && c.io->log) c.io->log(c.io->ctx, msg);
}

uint16_t cover_fcs(uint16_t crc, const uint8_t *p, int len)
{
	for (int i = 0; i < len; i++) {
		crc ^= p[i];
		for (int b = 0; b < 8; b++) crc = crc & 1 ? (crc >> 1) ^ 0xA001 : crc >> 1;
	}
	return crc;
}

/* header + checksum for a frame of control field and data, in out */
static void transmit(uint16_t control, const uint8_t *data, int len)
{
	uint8_t out[128], head[4];
	int total = 2 + len + 2;
	if (total > (int)sizeof(out) || !c.io) return;
	out[0] = control & 255;
	out[1] = control >> 8;
	if (len) memcpy(out + 2, data, (size_t)len);
	head[0] = total & 255; head[1] = total >> 8;
	head[2] = c.remote_cid & 255; head[3] = c.remote_cid >> 8;
	uint16_t fcs = cover_fcs(cover_fcs(0, head, 4), out, 2 + len);
	out[2 + len] = fcs & 255;
	out[3 + len] = fcs >> 8;
	c.io->send(c.io->ctx, out, total);
}

static void supervisory(int type, uint16_t flags)
{
	transmit((uint16_t)(CTL_SFRAME | type << 2 | flags | c.expected << 8), NULL, 0);
}

static void send_pending(void)
{
	transmit((uint16_t)(c.tx_seq << 1 | c.expected << 8), c.pending, c.pending_len);
}

static void send_obex(const uint8_t *p, int len, uint32_t now_ms)
{
	if (len > (int)sizeof(c.pending)) return;
	memcpy(c.pending, p, (size_t)len);
	c.pending_len = len;
	c.sent_at = now_ms;
	c.tries = 0;
	send_pending();
}

static int put_connection(uint8_t *p)
{
	p[0] = HI_CONNECTION;
	for (int i = 0; i < 4; i++) p[1 + i] = (uint8_t)(c.connection >> (24 - 8 * i));
	return 5;
}

static void get_thumbnail(const char *handle, uint32_t now_ms)
{
	static const char type[] = "x-bt/img-thm";
	uint8_t p[64];
	int n = 3;
	n += put_connection(p + n);
	p[n++] = HI_TYPE; p[n++] = 0; p[n++] = 3 + sizeof(type);
	memcpy(p + n, type, sizeof(type));
	n += sizeof(type);
	int hlen = 3 + (COVER_HANDLE_LEN + 1) * 2;
	p[n++] = HI_HANDLE; p[n++] = 0; p[n++] = (uint8_t)hlen;
	for (int i = 0; i <= COVER_HANDLE_LEN; i++) {      /* UTF-16, with its zero */
		p[n++] = 0;
		p[n++] = i < COVER_HANDLE_LEN ? (uint8_t)handle[i] : 0;
	}
	p[0] = OP_GET; p[1] = 0; p[2] = (uint8_t)n;
	c.busy = true;
	c.image_len = 0;
	send_obex(p, n, now_ms);
}

static void finished(uint32_t now_ms)
{
	c.busy = false;
	if (c.next[0]) {
		char handle[COVER_HANDLE_LEN + 1];
		memcpy(handle, c.next, sizeof(handle));
		c.next[0] = 0;
		get_thumbnail(handle, now_ms);
	}
}

void cover_request(const char *handle, uint32_t now_ms)
{
	if (!c.io || strlen(handle) != COVER_HANDLE_LEN) return;
	if (!c.connected || c.busy) memcpy(c.next, handle, sizeof(c.next));
	else get_thumbnail(handle, now_ms);
}

void cover_start(const cover_io_t *io, uint16_t local_cid, uint16_t remote_cid, uint32_t now_ms)
{
	memset(&c, 0, sizeof(c));
	c.io = io;
	c.local_cid = local_cid;
	c.remote_cid = remote_cid;

	uint8_t p[26] = { OP_CONNECT, 0, sizeof(p), 0x10, 0, COVER_SDU_MAX >> 8, COVER_SDU_MAX & 255,
	                  HI_TARGET, 0, 19 };
	memcpy(p + 10, cover_uuid, 16);
	c.busy = true;
	send_obex(p, sizeof(p), now_ms);
}

void cover_stop(void)
{
	memset(&c, 0, sizeof(c));
}

bool cover_ready(void) { return c.connected; }

/* Walks OBEX headers, collecting the connection id and the picture data. */
static void obex_headers(const uint8_t *p, int len)
{
	while (len > 0) {
		int id = p[0], size;
		if ((id & 0xC0) == 0x80) size = 2;
		else if ((id & 0xC0) == 0xC0) size = 5;
		else size = len >= 3 ? p[1] << 8 | p[2] : 0;
		if (size < 1 || ((id & 0x80) == 0 && size < 3) || size > len) return;
		if (id == HI_CONNECTION)
			c.connection = (uint32_t)p[1] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 8 | p[4];
		if (id == HI_BODY || id == HI_END_BODY) {
			int n = size - 3;
			if (c.image_len + n > COVER_IMAGE_MAX) c.image_len = COVER_IMAGE_MAX + 1;
			if (c.image_len + n <= COVER_IMAGE_MAX) {
				memcpy(c.image + c.image_len, p + 3, (size_t)n);
				c.image_len += n;
			}
		}
		p += size;
		len -= size;
	}
}

static void obex_packet(const uint8_t *p, int len, uint32_t now_ms)
{
	if (len < 3 || !c.busy) return;
	int rsp = p[0];

	if (!c.connected) {
		if (rsp != RSP_OK || len < 7) { say("Album art: the phone refused the connection"); return; }
		obex_headers(p + 7, len - 7);
		c.connected = true;
		say("Album art: connected");
		finished(now_ms);
		if (c.io->connected) c.io->connected(c.io->ctx);
		return;
	}

	obex_headers(p + 3, len - 3);
	if (rsp == RSP_CONTINUE) {
		uint8_t q[8] = { OP_GET, 0, sizeof(q) };
		put_connection(q + 3);
		send_obex(q, sizeof(q), now_ms);
		return;
	}
	if (rsp == RSP_OK && c.image_len > 0 && c.image_len <= COVER_IMAGE_MAX) {
		char msg[48];
		snprintf(msg, sizeof(msg), "Album art: received %d bytes", c.image_len);
		say(msg);
		/* if another song is already waiting, this picture is out of date */
		if (!c.next[0] && c.io->image) c.io->image(c.io->ctx, c.image, c.image_len);
	} else {
		char msg[48];
		snprintf(msg, sizeof(msg), "Album art: request failed (%02X)", rsp);
		say(msg);
	}
	finished(now_ms);
}

void cover_receive(const uint8_t *p, int len, uint32_t now_ms)
{
	if (!c.io || len < 4) return;

	uint8_t head[4] = { len & 255, len >> 8, c.local_cid & 255, c.local_cid >> 8 };
	uint16_t fcs = cover_fcs(cover_fcs(0, head, 4), p, len - 2);
	if ((fcs & 255) != p[len - 2] || fcs >> 8 != p[len - 1]) {
		say("Album art: bad checksum, frame dropped");
		return;
	}
	uint16_t control = (uint16_t)(p[0] | p[1] << 8);
	uint8_t req_seq = (control >> 8) & 0x3F;
	p += 2;
	len -= 4;

	/* what the phone has received from us */
	if (c.pending_len && req_seq == ((c.tx_seq + 1) & 0x3F)) {
		c.pending_len = 0;
		c.tx_seq = req_seq;
	}

	if (control & CTL_SFRAME) {
		int type = (control >> 2) & 3;
		if (control & CTL_BIT4) supervisory(S_RR, CTL_BIT7);    /* answer a poll */
		if (c.pending_len && (type == S_REJ || control & CTL_BIT7)) send_pending();
		return;
	}

	uint8_t seq = (control >> 1) & 0x3F;
	if (seq != c.expected) {
		if (!c.rejected) supervisory(S_REJ, 0);
		c.rejected = true;
		return;
	}
	c.rejected = false;
	c.expected = (c.expected + 1) & 0x3F;

	int sar = control >> 14;
	if (sar == SAR_START) {
		if (len < 2) return;
		c.sdu_total = p[0] | p[1] << 8;
		c.sdu_len = 0;
		p += 2;
		len -= 2;
	} else if (sar == SAR_WHOLE) {
		c.sdu_total = len;
		c.sdu_len = 0;
	}
	if (c.sdu_len + len > COVER_SDU_MAX) {
		say("Album art: packet too large");
		c.sdu_len = c.sdu_total = 0;
	} else {
		memcpy(c.sdu + c.sdu_len, p, (size_t)len);
		c.sdu_len += len;
	}
	supervisory(S_RR, 0);
	if ((sar == SAR_WHOLE || sar == SAR_END) && c.sdu_len && c.sdu_len == c.sdu_total) {
		int n = c.sdu_len;
		c.sdu_len = 0;
		obex_packet(c.sdu, n, now_ms);
	}
}

void cover_poll(uint32_t now_ms)
{
	if (!c.io || !c.pending_len || now_ms - c.sent_at < RETRY_MS) return;
	c.sent_at = now_ms;
	if (++c.tries > MAX_TRIES) {
		say("Album art: the phone stopped answering");
		c.pending_len = 0;
		c.connected = c.busy = false;
		c.io = NULL;
		return;
	}
	supervisory(S_RR, CTL_BIT4);        /* poll; the answer triggers a resend */
}
