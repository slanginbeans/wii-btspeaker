/*
 * bt.c - minimal Bluetooth A2DP sink stack.
 *
 * Layers implemented here:
 *   HCI    controller setup, connection accept, pairing (legacy PIN and SSP "just works")
 *   L2CAP  basic mode channels, signalling commands, ACL fragmentation/reassembly
 *   SDP    server with an A2DP Audio Sink and an AVRCP Controller record
 *   AVRCP  controller: track change notifications, title/artist (over AVCTP)
 *   AVDTP  one SBC sink stream endpoint (signalling + media channel)
 *   Media  RTP + SBC payload parsing, decoding via libsbc
 */
#include "bt.h"
#include "cover.h"
#include "sbc.h"

#include <stdarg.h>
#include <stdbool.h>
#include <string.h>

#ifdef BT_KERNEL
/* Nintendont kernel: no snprintf, only an unbounded vsprintf. Our messages are short. */
int _vsprintf(char *buf, const char *fmt, va_list args);
#define BT_VSNPRINTF(buf, size, fmt, ap) _vsprintf(buf, fmt, ap)
#else
#include <stdio.h>
#define BT_VSNPRINTF(buf, size, fmt, ap) vsnprintf(buf, size, fmt, ap)
#endif

/* ------------------------------------------------------------------------- */
/* helpers                                                                   */
/* ------------------------------------------------------------------------- */

static inline uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline void put_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

static const bt_platform_t *plat;
static char dev_name[64] = "Wii Audio";
static char pin_code[17] = "0000";
/* A PIN other than 0000 turns Secure Simple Pairing off, so phones have to
 * enter it; with SSP ("just works") a PIN is never asked for. */
static bool pin_required;

static void logf_(const char *fmt, ...)
{
	static char buf[256];
	va_list ap;
	if (!plat || !plat->log) return;
	va_start(ap, fmt);
	BT_VSNPRINTF(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	plat->log(plat->ctx, buf);
}
#define LOG(...) logf_(__VA_ARGS__)

static const char *addr_str(const uint8_t a[6])
{
	static const char hex[] = "0123456789ABCDEF";
	static char s[2][18];
	static int i;
	i ^= 1;
	for (int k = 0; k < 6; k++) {
		s[i][k * 3] = hex[a[5 - k] >> 4];
		s[i][k * 3 + 1] = hex[a[5 - k] & 15];
		s[i][k * 3 + 2] = k < 5 ? ':' : 0;
	}
	return s[i];
}

/* ------------------------------------------------------------------------- */
/* HCI constants                                                             */
/* ------------------------------------------------------------------------- */

#define OP(ogf, ocf) ((uint16_t)(((ogf) << 10) | (ocf)))

#define OP_INQUIRY_CANCEL        OP(0x01, 0x0002)
#define OP_DISCONNECT            OP(0x01, 0x0006)
#define OP_ACCEPT_CONN           OP(0x01, 0x0009)
#define OP_REJECT_CONN           OP(0x01, 0x000A)
#define OP_LINK_KEY_REPLY        OP(0x01, 0x000B)
#define OP_LINK_KEY_NEG_REPLY    OP(0x01, 0x000C)
#define OP_PIN_REPLY             OP(0x01, 0x000D)
#define OP_REMOTE_NAME_REQ       OP(0x01, 0x0019)
#define OP_IO_CAP_REPLY          OP(0x01, 0x002B)
#define OP_USER_CONFIRM_REPLY    OP(0x01, 0x002C)
#define OP_USER_PASSKEY_NEG      OP(0x01, 0x002F)
#define OP_WRITE_DEF_LINK_POLICY OP(0x02, 0x000F)
#define OP_SET_EVENT_MASK        OP(0x03, 0x0001)
#define OP_RESET                 OP(0x03, 0x0003)
#define OP_WRITE_LOCAL_NAME      OP(0x03, 0x0013)
#define OP_WRITE_SCAN_ENABLE     OP(0x03, 0x001A)
#define OP_WRITE_COD             OP(0x03, 0x0024)
#define OP_WRITE_SSP_MODE        OP(0x03, 0x0056)
#define OP_READ_LOCAL_VERSION    OP(0x04, 0x0001)
#define OP_READ_BUFFER_SIZE      OP(0x04, 0x0005)
#define OP_READ_BD_ADDR          OP(0x04, 0x0009)
#define OP_GET_LINK_QUALITY      OP(0x05, 0x0003)
#define OP_READ_RSSI             OP(0x05, 0x0005)

#define EV_CONN_COMPLETE         0x03
#define EV_CONN_REQUEST          0x04
#define EV_DISCONN_COMPLETE      0x05
#define EV_AUTH_COMPLETE         0x06
#define EV_REMOTE_NAME           0x07
#define EV_ENCRYPT_CHANGE        0x08
#define EV_CMD_COMPLETE          0x0E
#define EV_CMD_STATUS            0x0F
#define EV_HW_ERROR              0x10
#define EV_ROLE_CHANGE           0x12
#define EV_NUM_COMPLETED         0x13
#define EV_MODE_CHANGE           0x14
#define EV_PIN_REQUEST           0x16
#define EV_LINK_KEY_REQUEST      0x17
#define EV_LINK_KEY_NOTIFY       0x18
#define EV_IO_CAP_REQUEST        0x31
#define EV_IO_CAP_RESPONSE       0x32
#define EV_USER_CONFIRM_REQUEST  0x33
#define EV_USER_PASSKEY_REQUEST  0x34
#define EV_SSP_COMPLETE          0x36

/* Class of Device: Audio + Rendering services, Audio/Video major, Loudspeaker minor */
#define LOCAL_COD 0x240414

/* ------------------------------------------------------------------------- */
/* state                                                                     */
/* ------------------------------------------------------------------------- */

static bt_status_t st;

/* HCI command queue (controller usually accepts one command at a time) */
#define CMDQ_LEN 12
static struct { uint8_t data[260]; int len; } cmdq[CMDQ_LEN];
static int cmdq_head, cmdq_count;
static int cmd_credits;

/* ACL output queue, used when the controller has no free buffers */
#define ACLQ_LEN 16
#define ACL_FRAG_MAX 400     /* fragments may be smaller than the controller allows */
static struct { uint8_t data[ACL_FRAG_MAX + 4]; int len; } aclq[ACLQ_LEN];
static int aclq_head, aclq_count;
static int acl_mtu = 27;      /* controller ACL payload size */
static int acl_credits = 1;   /* free controller ACL buffers */
static int acl_in_flight;     /* sent, not yet completed */

/* single ACL connection */
static struct {
	bool active;
	bool pending;             /* accepted, waiting for Connection Complete */
	uint16_t handle;
	uint8_t addr[6];
} conn;

#define RX_BUF_SIZE 2048    /* > LOCAL_MTU + L2CAP header */
#define TX_FRAME_SIZE 1024
static uint8_t rx_buf[RX_BUF_SIZE];
static int rx_len;

/* in-RAM link key cache in case the platform has no persistent storage */
#define KEY_CACHE 4
static struct { bool used; uint8_t addr[6]; uint8_t key[16]; } key_cache[KEY_CACHE];
static int key_cache_next;

/* ------------------------------------------------------------------------- */
/* HCI command sending                                                       */
/* ------------------------------------------------------------------------- */

static void hci_pump(void)
{
	while (cmd_credits > 0 && cmdq_count > 0) {
		int i = cmdq_head;
		cmdq_head = (cmdq_head + 1) % CMDQ_LEN;
		cmdq_count--;
		cmd_credits--;
		plat->send_hci_cmd(plat->ctx, cmdq[i].data, cmdq[i].len);
	}
}

static void hci_cmd(uint16_t opcode, const void *params, int plen)
{
	if (cmdq_count >= CMDQ_LEN) {
		LOG("HCI cmd queue full, dropping %04X", opcode);
		return;
	}
	int i = (cmdq_head + cmdq_count) % CMDQ_LEN;
	put_le16(cmdq[i].data, opcode);
	cmdq[i].data[2] = (uint8_t)plen;
	if (plen) memcpy(cmdq[i].data + 3, params, (size_t)plen);
	cmdq[i].len = plen + 3;
	cmdq_count++;
	hci_pump();
}

static void hci_cmd_addr(uint16_t opcode, const uint8_t addr[6])
{
	hci_cmd(opcode, addr, 6);
}

/* ------------------------------------------------------------------------- */
/* ACL sending                                                               */
/* ------------------------------------------------------------------------- */

static void acl_pump(void)
{
	while (acl_credits > 0 && aclq_count > 0) {
		int i = aclq_head;
		aclq_head = (aclq_head + 1) % ACLQ_LEN;
		aclq_count--;
		acl_credits--;
		acl_in_flight++;
		plat->send_acl(plat->ctx, aclq[i].data, aclq[i].len);
	}
}

/* Send one L2CAP frame on 'cid', fragmenting to the controller's ACL size. */
static void l2cap_send(uint16_t cid, const uint8_t *data, int len)
{
	static uint8_t frame[TX_FRAME_SIZE];
	if (!conn.active || len + 4 > (int)sizeof(frame)) return;
	put_le16(frame, (uint16_t)len);
	put_le16(frame + 2, cid);
	memcpy(frame + 4, data, (size_t)len);

	int total = len + 4, off = 0;
	int frag = acl_mtu < ACL_FRAG_MAX ? acl_mtu : ACL_FRAG_MAX;
	while (off < total) {
		int n = total - off < frag ? total - off : frag;
		if (aclq_count >= ACLQ_LEN) {
			LOG("ACL queue full, dropping data");
			st.acl_errors++;
			return;
		}
		int i = (aclq_head + aclq_count) % ACLQ_LEN;
		uint16_t pb = off == 0 ? 0x2000 : 0x1000;
		put_le16(aclq[i].data, (uint16_t)(conn.handle | pb));
		put_le16(aclq[i].data + 2, (uint16_t)n);
		memcpy(aclq[i].data + 4, frame + off, (size_t)n);
		aclq[i].len = n + 4;
		aclq_count++;
		off += n;
	}
	acl_pump();
}

/* ------------------------------------------------------------------------- */
/* link keys                                                                 */
/* ------------------------------------------------------------------------- */

static bool key_lookup(const uint8_t addr[6], uint8_t key[16])
{
	for (int i = 0; i < KEY_CACHE; i++)
		if (key_cache[i].used && !memcmp(key_cache[i].addr, addr, 6)) {
			memcpy(key, key_cache[i].key, 16);
			return true;
		}
	if (plat->load_link_key && plat->load_link_key(plat->ctx, addr, key))
		return true;
	return false;
}

static void key_store(const uint8_t addr[6], const uint8_t key[16])
{
	int slot = -1;
	for (int i = 0; i < KEY_CACHE; i++)
		if (key_cache[i].used && !memcmp(key_cache[i].addr, addr, 6)) slot = i;
	if (slot < 0) {
		slot = key_cache_next;
		key_cache_next = (key_cache_next + 1) % KEY_CACHE;
	}
	key_cache[slot].used = true;
	memcpy(key_cache[slot].addr, addr, 6);
	memcpy(key_cache[slot].key, key, 16);
	if (plat->save_link_key) plat->save_link_key(plat->ctx, addr, key);
}

/* ------------------------------------------------------------------------- */
/* AVDTP / media state                                                       */
/* ------------------------------------------------------------------------- */

#define LOCAL_SEID 1

static struct {
	bool configured;
	bool open;
	bool streaming;
	uint8_t int_seid;
	uint8_t sbc[4];          /* configured SBC codec information element */
	bool have_seq;
	uint16_t last_seq;
	uint32_t next_ts;        /* RTP timestamp the next packet should carry */
	int last_rate;
	bool warned_frag;
} sep;

static sbc_t sbc_dec;
static int16_t pcm_l[SBC_MAX_SAMPLES], pcm_r[SBC_MAX_SAMPLES];

static void stream_stop(const char *why)
{
	if (sep.streaming) {
		LOG("Audio stream stopped (%s)", why);
		if (plat->stream_state) plat->stream_state(plat->ctx, 0, st.sample_rate);
	}
	sep.streaming = false;
	st.streaming = false;
	if (conn.active) st.state = BT_ST_CONNECTED;
}

static void sep_reset(void)
{
	stream_stop("reset");
	memset(&sep, 0, sizeof(sep));
	st.configured = false;
}

/* ------------------------------------------------------------------------- */
/* L2CAP                                                                     */
/* ------------------------------------------------------------------------- */

#define PSM_SDP   0x0001
#define PSM_AVDTP 0x0019
#define L2CAP_SIG_CID 0x0001
#define LOCAL_MTU 1024

#define PSM_AVCTP 0x0017

enum { ROLE_NONE, ROLE_SDP, ROLE_AVDTP_SIG, ROLE_AVDTP_MEDIA, ROLE_AVCTP, ROLE_SDP_CLIENT, ROLE_COVER };

static void avrcp_on_open(void);
static void avrcp_reset(void);
static void l2cap_connect(uint16_t psm, int role);
static void sdp_query_send(const uint8_t *cont, int cont_len);
static void avrcp_request_attributes(void);

static const cover_io_t cover_io;
static char art_handle[COVER_HANDLE_LEN + 1];   /* of the picture last asked for */

static void art_none(void)
{
	art_handle[0] = 0;
	if (plat && plat->cover_art) plat->cover_art(plat->ctx, NULL, 0);
}

/* answer to our question about the phone's remote control service */
static struct {
	bool asked;
	uint16_t tid;
	int len;
	uint8_t data[1024];
} query;

static struct {
	bool wanted;               /* platform asked for track info */
	uint8_t label;
	bool attempted;            /* we already tried to open the channel ourselves */
	uint32_t configured_ms;    /* when the A2DP stream was configured */
	char title[96], artist[96];
} avrcp;
static uint32_t bt_now_ms;


typedef struct {
	bool used;
	uint16_t lcid, rcid, psm, rmtu;
	uint8_t cfg;     /* bit0: we accepted their config, bit1: they accepted ours */
	int role;
	bool outgoing;   /* we sent the Connection Request; rcid unknown until the response */
} l2ch_t;

#define MAX_CHANNELS 6
static l2ch_t chans[MAX_CHANNELS];
static void sdp_query_response(l2ch_t *ch, const uint8_t *p, int len);
static uint16_t next_lcid = 0x0040;
static uint8_t sig_ident = 1;

static l2ch_t *ch_by_lcid(uint16_t lcid)
{
	for (int i = 0; i < MAX_CHANNELS; i++)
		if (chans[i].used && chans[i].lcid == lcid) return &chans[i];
	return NULL;
}

static l2ch_t *ch_by_role(int role)
{
	for (int i = 0; i < MAX_CHANNELS; i++)
		if (chans[i].used && chans[i].role == role) return &chans[i];
	return NULL;
}

static const char *role_name(int r)
{
	switch (r) {
	case ROLE_SDP: return "SDP";
	case ROLE_AVDTP_SIG: return "AVDTP signalling";
	case ROLE_AVDTP_MEDIA: return "AVDTP media";
	case ROLE_AVCTP: return "AVRCP";
	case ROLE_SDP_CLIENT: return "SDP query";
	case ROLE_COVER: return "album art";
	default: return "?";
	}
}

static void ch_free(l2ch_t *ch)
{
	if (ch->role == ROLE_AVDTP_SIG) {
		/* losing the signalling channel tears down the stream */
		sep_reset();
	} else if (ch->role == ROLE_AVDTP_MEDIA) {
		stream_stop("media channel closed");
		sep.open = false;
	} else if (ch->role == ROLE_AVCTP) {
		avrcp_reset();
	} else if (ch->role == ROLE_COVER) {
		cover_stop();
		art_none();
	}
	LOG("L2CAP %s channel closed", role_name(ch->role));
	memset(ch, 0, sizeof(*ch));
}

static void l2cap_sig_send(uint8_t code, uint8_t ident, const uint8_t *data, int len)
{
	uint8_t buf[64];
	if (len + 4 > (int)sizeof(buf)) return;
	buf[0] = code;
	buf[1] = ident;
	put_le16(buf + 2, (uint16_t)len);
	if (len) memcpy(buf + 4, data, (size_t)len);
	l2cap_send(L2CAP_SIG_CID, buf, len + 4);
}

static uint8_t new_ident(void)
{
	uint8_t id = sig_ident++;
	if (sig_ident == 0) sig_ident = 1;
	return id;
}

/* Retransmission mode option: window, tries, timeouts and largest piece */
static void put_ertm_option(uint8_t *d, int window, int retransmit_ms, int monitor_ms, int mps)
{
	d[0] = 0x04;
	d[1] = 9;
	d[2] = 3;                /* enhanced retransmission mode */
	d[3] = (uint8_t)window;
	d[4] = 3;                /* how often a frame may be sent */
	put_le16(d + 5, (uint16_t)retransmit_ms);
	put_le16(d + 7, (uint16_t)monitor_ms);
	put_le16(d + 9, (uint16_t)mps);
}

static void l2cap_send_config_req(l2ch_t *ch)
{
	uint8_t d[19];
	int n = 8;
	put_le16(d, ch->rcid);
	put_le16(d + 2, 0);      /* flags */
	d[4] = 0x01;             /* option: MTU */
	d[5] = 2;
	put_le16(d + 6, LOCAL_MTU);
	if (ch->role == ROLE_COVER) {
		put_le16(d + 6, COVER_SDU_MAX);
		put_ertm_option(d + 8, 3, 0, 0, COVER_MPS);   /* what we can take */
		n = 19;
	}
	l2cap_sig_send(0x04, new_ident(), d, n);
}

static void ch_check_open(l2ch_t *ch)
{
	if (ch->cfg != 3) return;
	LOG("L2CAP %s channel open (remote MTU %u)", role_name(ch->role), ch->rmtu);
	if (ch->role == ROLE_COVER) {
		cover_start(&cover_io, ch->lcid, ch->rcid, bt_now_ms);
	} else if (ch->role == ROLE_AVCTP) {
		avrcp_on_open();
		if (!query.asked && avrcp.wanted) {
			query.asked = true;
			l2cap_connect(PSM_SDP, ROLE_SDP_CLIENT);
		}
	} else if (ch->role == ROLE_SDP_CLIENT) {
		query.len = 0;
		sdp_query_send(NULL, 0);
	}
}

static l2ch_t *ch_alloc(void)
{
	for (int i = 0; i < MAX_CHANNELS; i++)
		if (!chans[i].used) {
			memset(&chans[i], 0, sizeof(chans[i]));
			chans[i].used = true;
			chans[i].lcid = next_lcid++;
			if (next_lcid < 0x0040) next_lcid = 0x0040;
			chans[i].rmtu = 672;
			return &chans[i];
		}
	return NULL;
}

/* Open a channel ourselves (used for AVRCP when the phone doesn't). */
static void l2cap_connect(uint16_t psm, int role)
{
	l2ch_t *ch = ch_alloc();
	if (!ch) return;
	ch->psm = psm;
	ch->role = role;
	ch->outgoing = true;
	uint8_t d[4];
	put_le16(d, psm);
	put_le16(d + 2, ch->lcid);
	l2cap_sig_send(0x02, new_ident(), d, 4);
	LOG("L2CAP: connecting to PSM 0x%04X (%s)", psm, role_name(role));
}

static void l2cap_handle_signal(const uint8_t *p, int len)
{
	while (len >= 4) {
		uint8_t code = p[0], ident = p[1];
		int clen = le16(p + 2);
		const uint8_t *d = p + 4;
		if (clen + 4 > len) {
			LOG("L2CAP: truncated signalling command");
			return;
		}
		uint8_t r[16];

		switch (code) {
		case 0x01: /* Command Reject */
			LOG("L2CAP: remote rejected command (reason %u)", clen >= 2 ? le16(d) : 0);
			break;

		case 0x02: { /* Connection Request */
			if (clen < 4) break;
			uint16_t psm = le16(d), scid = le16(d + 2);
			int role = ROLE_NONE;
			uint16_t result = 0x0002; /* PSM not supported */
			if (psm == PSM_SDP) role = ROLE_SDP;
			else if (psm == PSM_AVDTP) {
				if (!ch_by_role(ROLE_AVDTP_SIG)) role = ROLE_AVDTP_SIG;
				else if (!ch_by_role(ROLE_AVDTP_MEDIA)) role = ROLE_AVDTP_MEDIA;
				else result = 0x0004; /* no resources */
			} else if (psm == PSM_AVCTP) {
				if (!ch_by_role(ROLE_AVCTP)) role = ROLE_AVCTP;
				else result = 0x0004; /* we are already connecting ourselves */
			}
			l2ch_t *ch = NULL;
			if (role != ROLE_NONE) {
				ch = ch_alloc();
				if (!ch) { result = 0x0004; role = ROLE_NONE; }
			}
			if (ch) {
				ch->rcid = scid;
				ch->psm = psm;
				ch->role = role;
				result = 0;
			}
			put_le16(r, ch ? ch->lcid : 0);
			put_le16(r + 2, scid);
			put_le16(r + 4, result);
			put_le16(r + 6, 0);
			l2cap_sig_send(0x03, ident, r, 8);
			if (ch) {
				LOG("L2CAP: connect PSM 0x%04X -> %s", psm, role_name(role));
				l2cap_send_config_req(ch);
			} else {
				LOG("L2CAP: refused connection to PSM 0x%04X", psm);
			}
			break;
		}

		case 0x04: { /* Configuration Request */
			if (clen < 4) break;
			uint16_t dcid = le16(d), flags = le16(d + 2);
			l2ch_t *ch = ch_by_lcid(dcid);
			if (!ch) {
				uint8_t rej[6];
				put_le16(rej, 0x0002); /* invalid CID */
				put_le16(rej + 2, dcid);
				put_le16(rej + 4, 0);
				l2cap_sig_send(0x01, ident, rej, 6);
				break;
			}
			int o = 4, mode = 0, window = 1;
			while (o + 2 <= clen) {
				uint8_t type = d[o] & 0x7F, olen = d[o + 1];
				if (o + 2 + olen > clen) break;
				if (type == 0x01 && olen == 2) ch->rmtu = le16(d + o + 2);
				if (type == 0x04 && olen == 9) { mode = d[o + 2]; window = d[o + 3]; }
				o += 2 + olen;
			}
			uint8_t out[17];
			int n = 6;
			bool wrong = ch->role != ROLE_COVER && mode != 0;
			put_le16(out, ch->rcid);
			put_le16(out + 2, flags & 1); /* echo continuation flag */
			put_le16(out + 4, wrong ? 1 : 0);   /* unacceptable, or success */
			if (ch->role == ROLE_COVER) {
				put_ertm_option(out + 6, window, 2000, 12000, mode == 3 ? le16(d + 4) : 0);
				/* repeat their largest piece back, wherever the option was */
				for (int k = 4; k + 11 <= clen; k += 2 + d[k + 1])
					if ((d[k] & 0x7F) == 0x04) { put_le16(out + 6 + 9, le16(d + k + 9)); break; }
				n = 17;
			} else if (wrong) {
				memset(out + 6, 0, 11);
				out[6] = 0x04; out[7] = 9;      /* we do basic mode */
				n = 17;
			}
			l2cap_sig_send(0x05, ident, out, n);
			if (!(flags & 1) && !wrong) {
				ch->cfg |= 1;
				ch_check_open(ch);
			}
			break;
		}

		case 0x05: { /* Configuration Response */
			if (clen < 6) break;
			uint16_t scid = le16(d), result = le16(d + 4);
			l2ch_t *ch = ch_by_lcid(scid);
			if (!ch) break;
			if (result == 0) {
				ch->cfg |= 2;
				ch_check_open(ch);
			} else {
				LOG("L2CAP: remote rejected our config (result %u)", result);
			}
			break;
		}

		case 0x06: { /* Disconnection Request */
			if (clen < 4) break;
			uint16_t dcid = le16(d), scid = le16(d + 2);
			put_le16(r, dcid);
			put_le16(r + 2, scid);
			l2cap_sig_send(0x07, ident, r, 4);
			l2ch_t *ch = ch_by_lcid(dcid);
			if (ch) ch_free(ch);
			break;
		}

		case 0x07: { /* Disconnection Response */
			if (clen < 4) break;
			l2ch_t *ch = ch_by_lcid(le16(d + 2));
			if (ch) ch_free(ch);
			break;
		}

		case 0x08: { /* Echo Request */
			uint8_t buf[48];
			int n = clen < (int)sizeof(buf) ? clen : (int)sizeof(buf);
			memcpy(buf, d, (size_t)n);
			l2cap_sig_send(0x09, ident, buf, n);
			break;
		}

		case 0x0A: { /* Information Request */
			if (clen < 2) break;
			uint16_t type = le16(d);
			put_le16(r, type);
			if (type == 0x0001) {        /* connectionless MTU */
				put_le16(r + 2, 0);
				put_le16(r + 4, 48);
				l2cap_sig_send(0x0B, ident, r, 6);
			} else if (type == 0x0002) { /* extended features */
				put_le16(r + 2, 0);
				memset(r + 4, 0, 4);
				r[4] = 0x28;             /* retransmission mode, checksum option */
				l2cap_sig_send(0x0B, ident, r, 8);
			} else {
				put_le16(r + 2, 1);      /* not supported */
				l2cap_sig_send(0x0B, ident, r, 4);
			}
			break;
		}

		case 0x03: { /* Connection Response, for channels we opened */
			if (clen < 8) break;
			uint16_t dcid = le16(d), scid = le16(d + 2), result = le16(d + 4);
			l2ch_t *ch = ch_by_lcid(scid);
			if (!ch || !ch->outgoing) break;
			if (result == 0) {
				ch->rcid = dcid;
				l2cap_send_config_req(ch);
			} else if (result != 1) {          /* 1 = pending, wait for the final answer */
				LOG("L2CAP: phone refused %s channel (result %u)", role_name(ch->role), result);
				memset(ch, 0, sizeof(*ch));
			}
			break;
		}

		case 0x09: /* Echo Response */
		case 0x0B: /* Information Response */
			break;

		default: {
			uint8_t rej[2];
			put_le16(rej, 0x0000); /* command not understood */
			l2cap_sig_send(0x01, ident, rej, 2);
			LOG("L2CAP: unknown signalling code 0x%02X", code);
			break;
		}
		}
		p += clen + 4;
		len -= clen + 4;
	}
}

/* ------------------------------------------------------------------------- */
/* SDP server                                                                */
/* ------------------------------------------------------------------------- */

/* Two records: the A2DP Audio Sink, and an AVRCP Controller (needed for the
 * phone to send track titles). Attributes are stored pre-encoded. */
typedef struct { uint16_t id; uint8_t val[40]; uint8_t len; } sdp_attr_t;
typedef struct {
	uint32_t handle;
	uint32_t uuids[6];         /* everything a search pattern may match on */
	int nuuids;
	sdp_attr_t attrs[8];
	int count;
	const char *what;
} sdp_record_t;

#define SDP_RECORDS 2
static sdp_record_t records[SDP_RECORDS];

static void sdp_add_attr(sdp_record_t *r, uint16_t id, const uint8_t *val, int len)
{
	sdp_attr_t *a = &r->attrs[r->count++];
	a->id = id;
	memcpy(a->val, val, (size_t)len);
	a->len = (uint8_t)len;
}

static int sdp_name(uint8_t *out, const char *suffix)
{
	int nlen = (int)strlen(dev_name), slen = suffix ? (int)strlen(suffix) : 0;
	if (nlen > 24) nlen = 24;
	out[0] = 0x25;
	out[1] = (uint8_t)(nlen + slen);
	memcpy(out + 2, dev_name, (size_t)nlen);
	if (slen) memcpy(out + 2 + nlen, suffix, (size_t)slen);
	return nlen + slen + 2;
}

static void sdp_build_record(void)
{
	static const uint8_t browse[] = { 0x35, 0x03, 0x19, 0x10, 0x02 };
	uint8_t name[40];
	sdp_record_t *r;

	/* A2DP Audio Sink */
	static const uint8_t a_handle[] = { 0x0A, 0x00, 0x01, 0x00, 0x01 };
	static const uint8_t a_classes[] = { 0x35, 0x03, 0x19, 0x11, 0x0B };
	static const uint8_t a_protos[] = {
		0x35, 0x10,
		0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x19,   /* L2CAP, PSM=AVDTP */
		0x35, 0x06, 0x19, 0x00, 0x19, 0x09, 0x01, 0x03,   /* AVDTP v1.3 */
	};
	static const uint8_t a_profiles[] = { 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0D, 0x09, 0x01, 0x03 };
	static const uint8_t a_features[] = { 0x09, 0x00, 0x02 }; /* speaker */
	r = &records[0];
	memset(r, 0, sizeof(*r));
	r->handle = 0x00010001u;
	r->what = "A2DP sink";
	r->uuids[0] = 0x110B; r->uuids[1] = 0x0100; r->uuids[2] = 0x0019; r->uuids[3] = 0x110D; r->uuids[4] = 0x1002;
	r->nuuids = 5;
	sdp_add_attr(r, 0x0000, a_handle, sizeof(a_handle));
	sdp_add_attr(r, 0x0001, a_classes, sizeof(a_classes));
	sdp_add_attr(r, 0x0004, a_protos, sizeof(a_protos));
	sdp_add_attr(r, 0x0005, browse, sizeof(browse));
	sdp_add_attr(r, 0x0009, a_profiles, sizeof(a_profiles));
	sdp_add_attr(r, 0x0100, name, sdp_name(name, NULL));
	sdp_add_attr(r, 0x0311, a_features, sizeof(a_features));

	/* AVRCP Controller (we receive track info from the phone, the target) */
	static const uint8_t c_handle[] = { 0x0A, 0x00, 0x01, 0x00, 0x02 };
	static const uint8_t c_classes[] = { 0x35, 0x06, 0x19, 0x11, 0x0E, 0x19, 0x11, 0x0F };
	static const uint8_t c_protos[] = {
		0x35, 0x10,
		0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x17,   /* L2CAP, PSM=AVCTP */
		0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x03,   /* AVCTP v1.3 */
	};
	static const uint8_t c_profiles[] = { 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0E, 0x09, 0x01, 0x06 }; /* AVRCP 1.6 */
	static const uint8_t c_features[] = { 0x09, 0x03, 0x81 }; /* player/recorder, and takes cover art */
	r = &records[1];
	memset(r, 0, sizeof(*r));
	r->handle = 0x00010002u;
	r->what = "AVRCP controller";
	r->uuids[0] = 0x110E; r->uuids[1] = 0x110F; r->uuids[2] = 0x0100; r->uuids[3] = 0x0017; r->uuids[4] = 0x1002;
	r->nuuids = 5;
	sdp_add_attr(r, 0x0000, c_handle, sizeof(c_handle));
	sdp_add_attr(r, 0x0001, c_classes, sizeof(c_classes));
	sdp_add_attr(r, 0x0004, c_protos, sizeof(c_protos));
	sdp_add_attr(r, 0x0005, browse, sizeof(browse));
	sdp_add_attr(r, 0x0009, c_profiles, sizeof(c_profiles));
	sdp_add_attr(r, 0x0100, name, sdp_name(name, " Remote"));
	sdp_add_attr(r, 0x0311, c_features, sizeof(c_features));
}

/* Parse a data element header. Returns header length, or -1. */
static int de_header(const uint8_t *p, int avail, uint8_t *type, uint32_t *size)
{
	if (avail < 1) return -1;
	*type = p[0] >> 3;
	uint8_t idx = p[0] & 7;
	if (*type == 0) { *size = 0; return 1; }
	if (idx <= 4) { *size = 1u << idx; return 1; }
	if (idx == 5) { if (avail < 2) return -1; *size = p[1]; return 2; }
	if (idx == 6) { if (avail < 3) return -1; *size = be16(p + 1); return 3; }
	if (avail < 5) return -1;
	*size = be32(p + 1);
	return 5;
}

/* Parse a sequence header (type 6). Returns header length or -1. */
static int de_seq(const uint8_t *p, int avail, uint32_t *size)
{
	uint8_t type;
	int h = de_header(p, avail, &type, size);
	if (h < 0 || type != 6 || (int)(h + *size) > avail) return -1;
	return h;
}

static const uint8_t base_uuid_tail[12] = { 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB };

/* Parses a UUID search pattern. Returns number of bytes consumed or -1. */
static int sdp_parse_pattern(const uint8_t *p, int avail, uint32_t *uuids, int *count)
{
	uint32_t size;
	int h = de_seq(p, avail, &size);
	if (h < 0) return -1;
	const uint8_t *q = p + h, *end = q + size;
	*count = 0;
	while (q < end) {
		uint8_t type;
		uint32_t esz;
		int eh = de_header(q, (int)(end - q), &type, &esz);
		if (eh < 0 || type != 3 || q + eh + esz > end) return -1;
		uint32_t u = 0xFFFFFFFFu;
		if (esz == 2) u = be16(q + eh);
		else if (esz == 4) u = be32(q + eh);
		else if (esz == 16 && !memcmp(q + eh + 4, base_uuid_tail, 12)) u = be32(q + eh);
		if (*count < 12) uuids[(*count)++] = u;
		q += eh + esz;
	}
	return h + (int)size;
}

static bool sdp_record_matches(const sdp_record_t *r, const uint32_t *uuids, int count)
{
	if (count == 0) return false;
	for (int i = 0; i < count; i++) {
		bool found = false;
		for (int j = 0; j < r->nuuids; j++)
			if (uuids[i] == r->uuids[j]) found = true;
		if (!found) return false;
	}
	return true;
}

typedef struct { uint16_t lo, hi; } attr_range_t;

static int sdp_parse_attr_ids(const uint8_t *p, int avail, attr_range_t *ranges, int *count)
{
	uint32_t size;
	int h = de_seq(p, avail, &size);
	if (h < 0) return -1;
	const uint8_t *q = p + h, *end = q + size;
	*count = 0;
	while (q < end) {
		uint8_t type;
		uint32_t esz;
		int eh = de_header(q, (int)(end - q), &type, &esz);
		if (eh < 0 || type != 1 || q + eh + esz > end) return -1;
		if (*count < 16) {
			if (esz == 2) {
				ranges[*count].lo = ranges[*count].hi = be16(q + eh);
				(*count)++;
			} else if (esz == 4) {
				ranges[*count].lo = be16(q + eh);
				ranges[*count].hi = be16(q + eh + 2);
				(*count)++;
			} else {
				return -1;
			}
		}
		q += eh + esz;
	}
	return h + (int)size;
}

/* Write a sequence header for 'len' bytes of content. Returns header size. */
static int put_seq_header(uint8_t *out, int len)
{
	if (len < 256) { out[0] = 0x35; out[1] = (uint8_t)len; return 2; }
	out[0] = 0x36;
	put_be16(out + 1, (uint16_t)len);
	return 3;
}

/* Build one record's attribute list filtered by ranges. Returns length. */
static int sdp_build_attr_list(const sdp_record_t *r, const attr_range_t *ranges, int nranges, uint8_t *out)
{
	static uint8_t body[240];
	int blen = 0;
	for (int i = 0; i < r->count; i++) {
		bool want = false;
		for (int k = 0; k < nranges; k++)
			if (r->attrs[i].id >= ranges[k].lo && r->attrs[i].id <= ranges[k].hi) want = true;
		if (!want) continue;
		body[blen++] = 0x09;
		put_be16(body + blen, r->attrs[i].id);
		blen += 2;
		memcpy(body + blen, r->attrs[i].val, r->attrs[i].len);
		blen += r->attrs[i].len;
	}
	int h = put_seq_header(out, blen);
	memcpy(out + h, body, (size_t)blen);
	return h + blen;
}

static void sdp_send(l2ch_t *ch, uint8_t pdu, uint16_t tid, const uint8_t *params, int plen)
{
	static uint8_t buf[600];
	if (plen + 5 > (int)sizeof(buf)) return;
	buf[0] = pdu;
	put_be16(buf + 1, tid);
	put_be16(buf + 3, (uint16_t)plen);
	memcpy(buf + 5, params, (size_t)plen);
	l2cap_send(ch->rcid, buf, plen + 5);
}

static void sdp_error(l2ch_t *ch, uint16_t tid, uint16_t code)
{
	uint8_t e[2];
	put_be16(e, code);
	sdp_send(ch, 0x01, tid, e, 2);
}

/* Send part of a complete attribute response, with continuation if needed. */
static void sdp_send_chunked(l2ch_t *ch, uint8_t pdu, uint16_t tid, const uint8_t *full, int full_len,
	int max_bytes, const uint8_t *cont, int cont_avail)
{
	int offset = 0;
	if (cont_avail < 1) { sdp_error(ch, tid, 0x0003); return; }
	if (cont[0] == 2 && cont_avail >= 3) offset = be16(cont + 1);
	else if (cont[0] != 0) { sdp_error(ch, tid, 0x0005); return; }
	if (offset > full_len) { sdp_error(ch, tid, 0x0005); return; }

	int limit = ch->rmtu - 5 - 2 - 3; /* PDU header, byte count, continuation */
	if (max_bytes > limit) max_bytes = limit;
	if (max_bytes < 1) max_bytes = 1;
	int n = full_len - offset;
	if (n > max_bytes) n = max_bytes;

	static uint8_t params[600];
	put_be16(params, (uint16_t)n);
	memcpy(params + 2, full + offset, (size_t)n);
	int plen = 2 + n;
	if (offset + n < full_len) {
		params[plen++] = 2;
		put_be16(params + plen, (uint16_t)(offset + n));
		plen += 2;
	} else {
		params[plen++] = 0;
	}
	sdp_send(ch, pdu, tid, params, plen);
}

static void sdp_handle(l2ch_t *ch, const uint8_t *p, int len)
{
	if (len < 5) return;
	uint8_t pdu = p[0];
	uint16_t tid = be16(p + 1);
	int plen = be16(p + 3);
	const uint8_t *q = p + 5;
	if (plen + 5 > len) { sdp_error(ch, tid, 0x0004); return; }

	uint32_t uuids[12];
	int nuuids, n;
	attr_range_t ranges[16];
	int nranges;
	static uint8_t full[512];

	switch (pdu) {
	case 0x02: { /* ServiceSearchRequest */
		n = sdp_parse_pattern(q, plen, uuids, &nuuids);
		if (n < 0 || n + 2 > plen) { sdp_error(ch, tid, 0x0003); return; }
		int max_count = be16(q + n);
		uint8_t r[24];
		int found = 0, rl = 4;
		for (int i = 0; i < SDP_RECORDS && found < max_count; i++) {
			if (!sdp_record_matches(&records[i], uuids, nuuids)) continue;
			uint32_t h = records[i].handle;
			r[rl++] = (h >> 24) & 0xFF;
			r[rl++] = (h >> 16) & 0xFF;
			r[rl++] = (h >> 8) & 0xFF;
			r[rl++] = h & 0xFF;
			found++;
		}
		put_be16(r, (uint16_t)found);
		put_be16(r + 2, (uint16_t)found);
		r[rl++] = 0;
		sdp_send(ch, 0x03, tid, r, rl);
		LOG("SDP: service search -> %d record(s)", found);
		break;
	}

	case 0x04: { /* ServiceAttributeRequest */
		if (plen < 6) { sdp_error(ch, tid, 0x0003); return; }
		uint32_t handle = be32(q);
		int max_bytes = be16(q + 4);
		n = sdp_parse_attr_ids(q + 6, plen - 6, ranges, &nranges);
		if (n < 0) { sdp_error(ch, tid, 0x0003); return; }
		const sdp_record_t *rec = NULL;
		for (int i = 0; i < SDP_RECORDS; i++)
			if (records[i].handle == handle) rec = &records[i];
		if (!rec) { sdp_error(ch, tid, 0x0002); return; }
		int flen = sdp_build_attr_list(rec, ranges, nranges, full);
		sdp_send_chunked(ch, 0x05, tid, full, flen, max_bytes, q + 6 + n, plen - 6 - n);
		LOG("SDP: attribute request answered");
		break;
	}

	case 0x06: { /* ServiceSearchAttributeRequest */
		n = sdp_parse_pattern(q, plen, uuids, &nuuids);
		if (n < 0 || n + 2 > plen) { sdp_error(ch, tid, 0x0003); return; }
		int max_bytes = be16(q + n);
		int n2 = sdp_parse_attr_ids(q + n + 2, plen - n - 2, ranges, &nranges);
		if (n2 < 0) { sdp_error(ch, tid, 0x0003); return; }
		/* outer sequence of one attribute list per matching record */
		static uint8_t inner[480];
		int ilen = 0;
		const char *what = "no match";
		for (int i = 0; i < SDP_RECORDS; i++) {
			if (!sdp_record_matches(&records[i], uuids, nuuids)) continue;
			ilen += sdp_build_attr_list(&records[i], ranges, nranges, inner + ilen);
			what = records[i].what;
		}
		int h = put_seq_header(full, ilen);
		memcpy(full + h, inner, (size_t)ilen);
		int flen = h + ilen;
		sdp_send_chunked(ch, 0x07, tid, full, flen, max_bytes, q + n + 2 + n2, plen - n - 2 - n2);
		LOG("SDP: search+attribute -> %s", what);
		break;
	}

	default:
		sdp_error(ch, tid, 0x0003);
		break;
	}
}

/* ------------------------------------------------------------------------- */
/* AVDTP                                                                     */
/* ------------------------------------------------------------------------- */

#define AVDTP_DISCOVER           0x01
#define AVDTP_GET_CAPABILITIES   0x02
#define AVDTP_SET_CONFIGURATION  0x03
#define AVDTP_GET_CONFIGURATION  0x04
#define AVDTP_RECONFIGURE        0x05
#define AVDTP_OPEN               0x06
#define AVDTP_START              0x07
#define AVDTP_CLOSE              0x08
#define AVDTP_SUSPEND            0x09
#define AVDTP_ABORT              0x0A
#define AVDTP_SECURITY_CONTROL   0x0B
#define AVDTP_GET_ALL_CAPS       0x0C
#define AVDTP_DELAYREPORT        0x0D

#define MT_COMMAND  0
#define MT_GEN_REJ  1
#define MT_ACCEPT   2
#define MT_REJECT   3

#define ERR_BAD_ACP_SEID          0x12
#define ERR_SEP_IN_USE            0x13
#define ERR_SEP_NOT_IN_USE        0x14
#define ERR_BAD_STATE             0x31
#define ERR_INVALID_CAPABILITIES  0x1A
#define ERR_UNSUPPORTED_CONFIG    0x29

/* SBC capabilities we advertise: everything, bitpool 2..53 */
static const uint8_t sbc_caps[4] = { 0xFF, 0xFF, 2, 53 };

static void avdtp_send(l2ch_t *ch, uint8_t tl, uint8_t mt, uint8_t sig, const uint8_t *payload, int plen)
{
	uint8_t buf[64];
	if (plen + 2 > (int)sizeof(buf)) return;
	buf[0] = (uint8_t)((tl << 4) | mt);   /* single packet */
	buf[1] = sig;
	if (plen) memcpy(buf + 2, payload, (size_t)plen);
	l2cap_send(ch->rcid, buf, plen + 2);
}

static int sbc_rate(uint8_t b0)
{
	if (b0 & 0x80) return 16000;
	if (b0 & 0x40) return 32000;
	if (b0 & 0x20) return 44100;
	if (b0 & 0x10) return 48000;
	return 0;
}

static bool one_bit(uint8_t v) { return v && !(v & (v - 1)); }

static void apply_sbc_config(void)
{
	const uint8_t *c = sep.sbc;
	st.configured = true;
	st.sample_rate = sbc_rate(c[0]);
	st.channel_mode = (c[0] & 0x08) ? "mono" : (c[0] & 0x04) ? "dual" : (c[0] & 0x02) ? "stereo" : "joint stereo";
	st.blocks = (c[1] & 0x80) ? 4 : (c[1] & 0x40) ? 8 : (c[1] & 0x20) ? 12 : 16;
	st.subbands = (c[1] & 0x08) ? 4 : 8;
	st.allocation = (c[1] & 0x02) ? "SNR" : "loudness";
	st.min_bitpool = c[2];
	st.max_bitpool = c[3];
	LOG("Stream configured: SBC %d Hz %s, %d blocks, %d subbands, bitpool %d-%d",
		st.sample_rate, st.channel_mode, st.blocks, st.subbands, st.min_bitpool, st.max_bitpool);
}

/* Parse configuration capabilities. On error fills bad_cat and err, returns false. */
static bool parse_config(const uint8_t *p, int len, uint8_t *bad_cat, uint8_t *err)
{
	bool have_codec = false;
	while (len >= 2) {
		uint8_t cat = p[0], clen = p[1];
		if (clen + 2 > len) { *bad_cat = cat; *err = ERR_INVALID_CAPABILITIES; return false; }
		if (cat == 0x07) {
			if (clen < 6 || p[3] != 0x00 /* SBC */) { *bad_cat = cat; *err = ERR_UNSUPPORTED_CONFIG; return false; }
			const uint8_t *c = p + 4;
			if (!one_bit(c[0] & 0xF0) || !one_bit(c[0] & 0x0F) || !one_bit(c[1] & 0xF0) ||
				!one_bit(c[1] & 0x0C) || !one_bit(c[1] & 0x03) || c[2] < 2 || c[3] > 250 || c[2] > c[3]) {
				*bad_cat = cat;
				*err = ERR_UNSUPPORTED_CONFIG;
				return false;
			}
			memcpy(sep.sbc, c, 4);
			have_codec = true;
		}
		p += clen + 2;
		len -= clen + 2;
	}
	if (!have_codec) { *bad_cat = 0x07; *err = ERR_INVALID_CAPABILITIES; return false; }
	return true;
}

static void avdtp_handle(l2ch_t *ch, const uint8_t *p, int len)
{
	if (len < 2) return;
	uint8_t tl = p[0] >> 4, pt = (p[0] >> 2) & 3, mt = p[0] & 3, sig = p[1] & 0x3F;
	if (pt != 0) { LOG("AVDTP: fragmented signalling not supported"); return; }
	if (mt != MT_COMMAND) return; /* we never send commands */
	const uint8_t *d = p + 2;
	int dlen = len - 2;
	uint8_t seid = dlen >= 1 ? d[0] >> 2 : 0;
	uint8_t r[16];

	switch (sig) {
	case AVDTP_DISCOVER:
		r[0] = (uint8_t)((LOCAL_SEID << 2) | (sep.configured ? 0x02 : 0));
		r[1] = (0 << 4) | (1 << 3); /* audio, sink */
		avdtp_send(ch, tl, MT_ACCEPT, sig, r, 2);
		LOG("AVDTP: discover");
		break;

	case AVDTP_GET_CAPABILITIES:
	case AVDTP_GET_ALL_CAPS:
		if (seid != LOCAL_SEID) { r[0] = ERR_BAD_ACP_SEID; avdtp_send(ch, tl, MT_REJECT, sig, r, 1); break; }
		r[0] = 0x01; r[1] = 0;                 /* media transport */
		r[2] = 0x07; r[3] = 6;                 /* media codec */
		r[4] = 0x00; r[5] = 0x00;              /* audio, SBC */
		memcpy(r + 6, sbc_caps, 4);
		avdtp_send(ch, tl, MT_ACCEPT, sig, r, 10);
		LOG("AVDTP: get capabilities");
		break;

	case AVDTP_SET_CONFIGURATION: {
		if (dlen < 2) break;
		if (seid != LOCAL_SEID) { r[0] = 0; r[1] = ERR_BAD_ACP_SEID; avdtp_send(ch, tl, MT_REJECT, sig, r, 2); break; }
		if (sep.configured) { r[0] = 0; r[1] = ERR_SEP_IN_USE; avdtp_send(ch, tl, MT_REJECT, sig, r, 2); break; }
		uint8_t bad_cat = 0, err = 0;
		if (!parse_config(d + 2, dlen - 2, &bad_cat, &err)) {
			r[0] = bad_cat; r[1] = err;
			avdtp_send(ch, tl, MT_REJECT, sig, r, 2);
			LOG("AVDTP: rejected configuration (error 0x%02X)", err);
			break;
		}
		sep.int_seid = d[1] >> 2;
		sep.configured = true;
		avrcp.configured_ms = bt_now_ms;
		avrcp.attempted = false;
		apply_sbc_config();
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		break;
	}

	case AVDTP_RECONFIGURE: {
		if (seid != LOCAL_SEID) { r[0] = 0; r[1] = ERR_BAD_ACP_SEID; avdtp_send(ch, tl, MT_REJECT, sig, r, 2); break; }
		if (!sep.configured || sep.streaming) { r[0] = 0; r[1] = ERR_BAD_STATE; avdtp_send(ch, tl, MT_REJECT, sig, r, 2); break; }
		uint8_t bad_cat = 0, err = 0;
		if (!parse_config(d + 1, dlen - 1, &bad_cat, &err)) {
			r[0] = bad_cat; r[1] = err;
			avdtp_send(ch, tl, MT_REJECT, sig, r, 2);
			break;
		}
		apply_sbc_config();
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		break;
	}

	case AVDTP_GET_CONFIGURATION:
		if (seid != LOCAL_SEID || !sep.configured) { r[0] = ERR_BAD_ACP_SEID; avdtp_send(ch, tl, MT_REJECT, sig, r, 1); break; }
		r[0] = 0x01; r[1] = 0;
		r[2] = 0x07; r[3] = 6; r[4] = 0x00; r[5] = 0x00;
		memcpy(r + 6, sep.sbc, 4);
		avdtp_send(ch, tl, MT_ACCEPT, sig, r, 10);
		break;

	case AVDTP_OPEN:
		if (seid != LOCAL_SEID || !sep.configured) { r[0] = ERR_BAD_STATE; avdtp_send(ch, tl, MT_REJECT, sig, r, 1); break; }
		sep.open = true;
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		LOG("AVDTP: open");
		break;

	case AVDTP_START: {
		/* payload: list of SEIDs; we only have one */
		if (seid != LOCAL_SEID || !sep.configured) { r[0] = seid << 2; r[1] = ERR_BAD_ACP_SEID; avdtp_send(ch, tl, MT_REJECT, sig, r, 2); break; }
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		sbc_reset(&sbc_dec);
		sep.have_seq = false;
		if (!sep.streaming) {
			sep.streaming = true;
			st.streaming = true;
			st.state = BT_ST_STREAMING;
			LOG("Audio stream started");
			if (plat->stream_state) plat->stream_state(plat->ctx, 1, st.sample_rate);
		}
		break;
	}

	case AVDTP_SUSPEND:
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		stream_stop("suspended by phone");
		break;

	case AVDTP_CLOSE:
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		stream_stop("closed by phone");
		sep.configured = false;
		sep.open = false;
		st.configured = false;
		break;

	case AVDTP_ABORT:
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		stream_stop("aborted");
		sep.configured = false;
		sep.open = false;
		st.configured = false;
		break;

	case AVDTP_DELAYREPORT:
		avdtp_send(ch, tl, MT_ACCEPT, sig, NULL, 0);
		break;

	default:
		/* includes SECURITY_CONTROL: not supported */
		avdtp_send(ch, tl, MT_GEN_REJ, sig, NULL, 0);
		LOG("AVDTP: unsupported signal 0x%02X", sig);
		break;
	}
}

/* ------------------------------------------------------------------------- */
/* AVRCP controller (over AVCTP)                                             */
/* ------------------------------------------------------------------------- */

#define AVRCP_PID           0x110E
#define AVC_CTYPE_CONTROL   0x00
#define AVC_CTYPE_STATUS    0x01
#define AVC_CTYPE_NOTIFY    0x03
#define AVC_NOT_IMPLEMENTED 0x08
#define AVC_REJECTED        0x0A
#define AVC_STABLE          0x0C
#define AVC_CHANGED         0x0D
#define AVC_INTERIM         0x0F
#define AVRCP_PDU_GET_ELEMENT_ATTRS  0x20
#define AVRCP_PDU_REGISTER_NOTIFY    0x31
#define AVRCP_PDU_ABORT_CONTINUING   0x41
#define AVRCP_EVENT_PLAYBACK_STATUS  0x01
#define AVRCP_EVENT_TRACK_CHANGED    0x02
#define AVRCP_ATTR_TITLE  1
#define AVRCP_ATTR_ARTIST 2


static void avrcp_reset(void)
{
	avrcp.title[0] = avrcp.artist[0] = 0;
}

static void avrcp_vendor_cmd(uint8_t ctype, uint8_t pdu, const uint8_t *params, int plen)
{
	l2ch_t *ch = ch_by_role(ROLE_AVCTP);
	uint8_t b[48];
	if (!ch || ch->cfg != 3 || plen + 13 > (int)sizeof(b)) return;
	b[0] = (uint8_t)((avrcp.label++ & 0x0F) << 4);     /* command, single packet */
	put_be16(b + 1, AVRCP_PID);
	b[3] = ctype;
	b[4] = 0x48;                                        /* panel subunit */
	b[5] = 0x00;                                        /* vendor dependent */
	b[6] = 0x00; b[7] = 0x19; b[8] = 0x58;              /* Bluetooth SIG company id */
	b[9] = pdu;
	b[10] = 0x00;                                       /* single packet */
	put_be16(b + 11, (uint16_t)plen);
	if (plen) memcpy(b + 13, params, (size_t)plen);
	l2cap_send(ch->rcid, b, plen + 13);
}

/* Remote control buttons (AV/C PASS THROUGH, panel subunit): press + release. */
static int avrcp_passthrough(uint8_t op)
{
	l2ch_t *ch = ch_by_role(ROLE_AVCTP);
	if (!ch || ch->cfg != 3) return 0;
	for (int release = 0; release < 2; release++) {
		uint8_t b[8];
		b[0] = (uint8_t)((avrcp.label++ & 0x0F) << 4);   /* command, single packet */
		put_be16(b + 1, AVRCP_PID);
		b[3] = AVC_CTYPE_CONTROL;
		b[4] = 0x48;                                    /* panel subunit */
		b[5] = 0x7C;                                    /* PASS THROUGH */
		b[6] = (uint8_t)(op | (release ? 0x80 : 0x00)); /* state flag: 1 = released */
		b[7] = 0;                                       /* no operation data */
		l2cap_send(ch->rcid, b, 8);
	}
	return 1;
}

static void avrcp_register_track_changed(void)
{
	uint8_t p[5] = { AVRCP_EVENT_TRACK_CHANGED, 0, 0, 0, 0 };
	avrcp_vendor_cmd(AVC_CTYPE_NOTIFY, AVRCP_PDU_REGISTER_NOTIFY, p, 5);
}

static void avrcp_request_attributes(void)
{
	uint8_t p[21];
	memset(p, 0, 8);                                    /* identifier 0: now playing */
	p[8] = cover_ready() ? 3 : 2;                       /* and the picture's handle */
	p[9] = 0; p[10] = 0; p[11] = 0; p[12] = AVRCP_ATTR_TITLE;
	p[13] = 0; p[14] = 0; p[15] = 0; p[16] = AVRCP_ATTR_ARTIST;
	memset(p + 17, 0, 4);
	p[20] = 8;                                          /* default cover art */
	avrcp_vendor_cmd(AVC_CTYPE_STATUS, AVRCP_PDU_GET_ELEMENT_ATTRS, p, cover_ready() ? 21 : 17);
}

static void avrcp_register_play_status(void)
{
	uint8_t p[5] = { AVRCP_EVENT_PLAYBACK_STATUS, 0, 0, 0, 0 };
	avrcp_vendor_cmd(AVC_CTYPE_NOTIFY, AVRCP_PDU_REGISTER_NOTIFY, p, 5);
}

static void avrcp_on_open(void)
{
	if (!avrcp.wanted) return;
	avrcp_register_track_changed();
	avrcp_register_play_status();
	avrcp_request_attributes();
}

static void avrcp_parse_attributes(const uint8_t *p, int len)
{
	if (len < 1) return;
	int n = p[0], off = 1;
	avrcp.title[0] = avrcp.artist[0] = 0;   /* never mix fields from different tracks */
	char handle[COVER_HANDLE_LEN + 1] = "";
	for (int i = 0; i < n && off + 8 <= len; i++) {
		uint32_t id = be32(p + off);
		int vlen = be16(p + off + 6);
		const uint8_t *v = p + off + 8;
		if (id == 8 && vlen == COVER_HANDLE_LEN && off + 8 + vlen <= len) memcpy(handle, v, COVER_HANDLE_LEN);
		int avail = len - off - 8;
		if (vlen > avail) vlen = avail;                  /* truncated (fragmented) response */
		char *dst = id == AVRCP_ATTR_TITLE ? avrcp.title : id == AVRCP_ATTR_ARTIST ? avrcp.artist : NULL;
		if (dst) {
			int c = vlen < 95 ? vlen : 95;
			memcpy(dst, v, (size_t)c);
			dst[c] = 0;
		}
		off += 8 + vlen;
	}
	{
		char t[64], ar[48];
		bt_to_ascii(avrcp.title, t, sizeof(t));
		bt_to_ascii(avrcp.artist, ar, sizeof(ar));
		LOG("Now playing: %s - %s", ar, t);
	}
	if (plat->track_info) plat->track_info(plat->ctx, avrcp.title, avrcp.artist);
	if (cover_ready() && strcmp(handle, art_handle)) {
		if (handle[0]) {
			/* the old picture stays up until the new one arrives */
			memcpy(art_handle, handle, sizeof(art_handle));
			cover_request(handle, bt_now_ms);
		} else {
			art_none();                 /* this song has no picture */
		}
	}
}

static void avctp_handle(l2ch_t *ch, const uint8_t *p, int len)
{
	if (len < 3) return;
	uint8_t label = p[0] >> 4, ptype = (p[0] >> 2) & 3, cr = (p[0] >> 1) & 1;
	uint16_t pid = be16(p + 1);
	if (ptype != 0) return;                             /* fragmented AVCTP: not used for metadata */
	const uint8_t *b = p + 3;
	int blen = len - 3;

	if (!cr) {
		/* A command from the phone. We are only a controller: say so. */
		uint8_t r[48];
		if (pid != AVRCP_PID) {
			r[0] = (uint8_t)((label << 4) | 0x03);          /* response, invalid profile */
			put_be16(r + 1, pid);
			l2cap_send(ch->rcid, r, 3);
			return;
		}
		int n = blen < (int)sizeof(r) - 3 ? blen : (int)sizeof(r) - 3;
		r[0] = (uint8_t)((label << 4) | 0x02);
		put_be16(r + 1, pid);
		memcpy(r + 3, b, (size_t)n);
		if (n > 0) r[3] = AVC_NOT_IMPLEMENTED;
		l2cap_send(ch->rcid, r, n + 3);
		return;
	}

	/* response to one of our commands */
	if (blen < 10 || b[2] != 0x00 || b[3] != 0x00 || b[4] != 0x19 || b[5] != 0x58) return;
	uint8_t ctype = b[0], pdu = b[6], pkt = b[7] & 3;
	int plen = be16(b + 8);
	const uint8_t *params = b + 10;
	if (plen > blen - 10) plen = blen - 10;

	if (pdu == AVRCP_PDU_REGISTER_NOTIFY && plen >= 2 && params[0] == AVRCP_EVENT_PLAYBACK_STATUS) {
		if (ctype == AVC_CHANGED || ctype == AVC_INTERIM) {
			st.play_status = params[1];
			if (ctype == AVC_CHANGED) avrcp_register_play_status();
		}
	} else if (pdu == AVRCP_PDU_REGISTER_NOTIFY && plen >= 1 && params[0] == AVRCP_EVENT_TRACK_CHANGED) {
		if (ctype == AVC_CHANGED) {
			avrcp_request_attributes();
			avrcp_register_track_changed();             /* notifications are one-shot */
		} else if (ctype == AVC_INTERIM) {
			LOG("AVRCP: track change notifications on");
		} else {
			LOG("AVRCP: phone refused track notifications (0x%02X)", ctype);
		}
	} else if (pdu == AVRCP_PDU_GET_ELEMENT_ATTRS) {
		if (ctype == AVC_STABLE) {
			avrcp_parse_attributes(params, plen);
			if (pkt == 1) {                                 /* more fragments: we have enough */
				uint8_t a = AVRCP_PDU_GET_ELEMENT_ATTRS;
				avrcp_vendor_cmd(AVC_CTYPE_CONTROL, AVRCP_PDU_ABORT_CONTINUING, &a, 1);
			}
		} else {
			LOG("AVRCP: phone refused track info (0x%02X)", ctype);
		}
	}
}

/* ------------------------------------------------------------------------- */
/* SDP query: does the phone offer cover art?                                */
/* ------------------------------------------------------------------------- */

typedef struct { uint8_t type; const uint8_t *body; int len, total; } element_t;

static bool element(const uint8_t *p, int avail, element_t *e)
{
	uint32_t size;
	int h = de_header(p, avail, &e->type, &size);
	if (h < 0 || size > (uint32_t)(avail - h)) return false;
	e->body = p + h;
	e->len = (int)size;
	e->total = h + (int)size;
	return true;
}

/* 16-bit value of an unsigned integer or UUID element, or -1 */
static long short_value(const element_t *e)
{
	if (e->type != 1 && e->type != 3) return -1;
	if (e->len == 2) return be16(e->body);
	if (e->len == 4 || (e->len == 16 && e->type == 3)) return (long)(be32(e->body) & 0xFFFF);
	return -1;
}

/* ProfileDescriptorList: { { AVRCP uuid, version } } */
static void read_profile(const element_t *list)
{
	element_t d, id, version;
	for (int o = 0; o < list->len && element(list->body + o, list->len - o, &d); o += d.total) {
		if (d.type != 6 || !element(d.body, d.len, &id) || short_value(&id) != 0x110E) continue;
		if (element(d.body + id.total, d.len - id.total, &version) && short_value(&version) >= 0)
			st.avrcp_version = (uint16_t)short_value(&version);
	}
}

/* AdditionalProtocolDescriptorLists: one stack per extra channel. Cover art is
 * the one that runs OBEX over L2CAP. */
static void read_protocols(const element_t *list)
{
	element_t stack, proto, id, param;
	for (int o = 0; o < list->len && element(list->body + o, list->len - o, &stack); o += stack.total) {
		long psm = 0;
		bool obex = false;
		if (stack.type != 6) continue;
		for (int k = 0; k < stack.len && element(stack.body + k, stack.len - k, &proto); k += proto.total) {
			if (proto.type != 6 || !element(proto.body, proto.len, &id)) continue;
			if (short_value(&id) == 0x0008) obex = true;
			if (short_value(&id) == 0x0100 &&
				element(proto.body + id.total, proto.len - id.total, &param) && short_value(&param) > 0)
				psm = short_value(&param);
		}
		if (obex && psm) st.cover_art_psm = (uint16_t)psm;
	}
}

static void read_records(const uint8_t *p, int len)
{
	element_t all, record, id, value;
	if (!element(p, len, &all) || all.type != 6) return;
	for (int o = 0; o < all.len && element(all.body + o, all.len - o, &record); o += record.total) {
		if (record.type != 6) continue;
		for (int k = 0; k < record.len; k += id.total + value.total) {
			if (!element(record.body + k, record.len - k, &id) ||
				!element(record.body + k + id.total, record.len - k - id.total, &value)) break;
			long attr = short_value(&id);
			if (attr == 0x0009 && value.type == 6) read_profile(&value);
			if (attr == 0x000D && value.type == 6) read_protocols(&value);
			if (attr == 0x0311 && short_value(&value) >= 0) st.avrcp_features = (uint16_t)short_value(&value);
		}
	}
}

/* ServiceSearchAttributeRequest for "AVRCP target", all attributes */
static void sdp_query_send(const uint8_t *cont, int cont_len)
{
	l2ch_t *ch = ch_by_role(ROLE_SDP_CLIENT);
	static const uint8_t body[] = {
		0x35, 0x03, 0x19, 0x11, 0x0C,                    /* search for UUID 0x110C */
		0x02, 0x00,                                      /* up to 512 bytes at a time */
		0x35, 0x05, 0x0A, 0x00, 0x00, 0xFF, 0xFF,        /* attributes 0x0000-0xFFFF */
	};
	uint8_t pdu[5 + sizeof(body) + 17];
	if (!ch || cont_len > 16) return;
	int plen = (int)sizeof(body) + 1 + cont_len;
	pdu[0] = 0x06;
	put_be16(pdu + 1, ++query.tid);
	put_be16(pdu + 3, (uint16_t)plen);
	memcpy(pdu + 5, body, sizeof(body));
	pdu[5 + sizeof(body)] = (uint8_t)cont_len;
	if (cont_len) memcpy(pdu + 6 + sizeof(body), cont, (size_t)cont_len);
	l2cap_send(ch->rcid, pdu, plen + 5);
}

static void sdp_query_done(l2ch_t *ch)
{
	uint8_t d[4];
	put_le16(d, ch->rcid);
	put_le16(d + 2, ch->lcid);
	l2cap_sig_send(0x06, new_ident(), d, 4);
}

static void sdp_query_response(l2ch_t *ch, const uint8_t *p, int len)
{
	if (len < 7 || p[0] != 0x07 || be16(p + 1) != query.tid) {
		LOG("Album art check: the phone did not answer the question");
		sdp_query_done(ch);
		return;
	}
	int bytes = be16(p + 5);
	if (7 + bytes + 1 > len || query.len + bytes > (int)sizeof(query.data)) {
		LOG("Album art check: answer too long or cut off");
		sdp_query_done(ch);
		return;
	}
	memcpy(query.data + query.len, p + 7, (size_t)bytes);
	query.len += bytes;

	int cont_len = p[7 + bytes];
	if (cont_len) {
		if (cont_len <= 16 && 8 + bytes + cont_len <= len && bytes > 0)
			sdp_query_send(p + 8 + bytes, cont_len);
		else
			sdp_query_done(ch);
		return;
	}
	read_records(query.data, query.len);
	st.art_checked = 1;
	LOG("Album art check: phone AVRCP version %u.%u, features %04X", st.avrcp_version >> 8,
		st.avrcp_version & 0xFF, st.avrcp_features);
	if (st.cover_art_psm) LOG("Album art check: phone OFFERS cover art on PSM 0x%04X", st.cover_art_psm);
	else LOG("Album art check: phone does not list a cover art service");
	if (st.cover_art_psm && plat->cover_art && !ch_by_role(ROLE_COVER))
		l2cap_connect(st.cover_art_psm, ROLE_COVER);
	sdp_query_done(ch);
}

/* ------------------------------------------------------------------------- */
/* media (RTP + SBC)                                                         */
/* ------------------------------------------------------------------------- */

static void media_handle(const uint8_t *p, int len)
{
	if (!sep.configured) return;
	if (len < 13 || (p[0] >> 6) != 2) { st.decode_errors++; return; }

	int cc = p[0] & 0x0F;
	int off = 12 + cc * 4;
	int end = len;
	if (p[0] & 0x10) { /* header extension */
		if (off + 4 > len) { st.decode_errors++; return; }
		off += 4 + be16(p + off + 2) * 4;
	}
	if (p[0] & 0x20) end -= p[len - 1]; /* padding */
	if (off >= end) { st.decode_errors++; return; }

	uint16_t seq = be16(p + 2);
	uint32_t ts = be32(p + 4);
	if (sep.have_seq) {
		uint16_t gap = (uint16_t)(seq - sep.last_seq - 1);
		if (gap && gap < 1000) {
			st.lost_packets += gap;
			/* Packet loss concealment: play silence for exactly the audio
			 * that went missing (from the RTP timestamps, in samples), so the
			 * buffer keeps its timing and a loss is a short gap, not an
			 * underrun. Up to half a second; beyond that it's a real stall. */
			uint32_t missing = ts - sep.next_ts;
			if (sep.last_rate > 0 && missing > 0 && missing <= (uint32_t)sep.last_rate / 2 && plat->pcm_out) {
				memset(pcm_l, 0, sizeof(pcm_l));
				memset(pcm_r, 0, sizeof(pcm_r));
				while (missing > 0) {
					int n = missing > SBC_MAX_SAMPLES ? SBC_MAX_SAMPLES : (int)missing;
					plat->pcm_out(plat->ctx, pcm_l, pcm_r, n, sep.last_rate);
					missing -= (uint32_t)n;
				}
				st.concealed_packets += gap;
			}
		}
	}
	sep.have_seq = true;
	sep.next_ts = ts;
	sep.last_seq = seq;
	st.media_packets++;

	uint8_t hdr = p[off++];
	if (hdr & 0x80) {
		if (!sep.warned_frag) LOG("Media: fragmented SBC frames not supported");
		sep.warned_frag = true;
		return;
	}
	int frames = hdr & 0x0F;

	for (int f = 0; f < frames && off + SBC_HEADER_SIZE <= end; f++) {
		struct sbc_frame fr;
		if (sbc_probe(p + off, &fr) < 0) { st.decode_errors++; return; }
		int fsize = (int)sbc_get_frame_size(&fr);
		if (fsize <= 0 || off + fsize > end) { st.decode_errors++; return; }
		if (sbc_decode(&sbc_dec, p + off, (unsigned)fsize, &fr, pcm_l, 1, pcm_r, 1) < 0) {
			st.decode_errors++;
			off += fsize;
			continue;
		}
		int n = fr.nblocks * fr.nsubbands;
		if (fr.mode == SBC_MODE_MONO) memcpy(pcm_r, pcm_l, (size_t)n * sizeof(int16_t));
		st.sbc_frames++;
		st.last_bitpool = fr.bitpool;
		sep.last_rate = sbc_get_freq_hz(fr.freq);
		sep.next_ts += (uint32_t)n;
		if (plat->pcm_out) plat->pcm_out(plat->ctx, pcm_l, pcm_r, n, sep.last_rate);
		off += fsize;
	}
}

/* ------------------------------------------------------------------------- */
/* ACL receive                                                               */
/* ------------------------------------------------------------------------- */

static void l2cap_dispatch(uint16_t cid, const uint8_t *p, int len)
{
	if (cid == L2CAP_SIG_CID) { l2cap_handle_signal(p, len); return; }
	l2ch_t *ch = ch_by_lcid(cid);
	if (!ch) return;
	switch (ch->role) {
	case ROLE_SDP: sdp_handle(ch, p, len); break;
	case ROLE_SDP_CLIENT: sdp_query_response(ch, p, len); break;
	case ROLE_COVER: cover_receive(p, len, bt_now_ms); break;
	case ROLE_AVDTP_SIG: avdtp_handle(ch, p, len); break;
	case ROLE_AVDTP_MEDIA: media_handle(p, len); break;
	case ROLE_AVCTP: avctp_handle(ch, p, len); break;
	}
}

static void art_send(void *ctx, const uint8_t *data, int len)
{
	l2ch_t *ch = ch_by_role(ROLE_COVER);
	if (ch) l2cap_send(ch->rcid, data, len);
}

static void art_connected(void *ctx) { avrcp_request_attributes(); }

static void art_image(void *ctx, const uint8_t *jpeg, int len)
{
	if (plat && plat->cover_art) plat->cover_art(plat->ctx, jpeg, len);
}

static void art_log(void *ctx, const char *msg) { LOG("%s", msg); }

static const cover_io_t cover_io = { art_send, art_connected, art_image, art_log, NULL };

void bt_handle_acl(const uint8_t *buf, int len)
{
	if (len < 4) return;
	uint16_t hdr = le16(buf);
	uint16_t handle = hdr & 0x0FFF;
	int pb = (hdr >> 12) & 3;
	int dlen = le16(buf + 2);
	if (dlen + 4 > len) { st.acl_errors++; return; }
	if (!conn.active || handle != conn.handle) return;
	const uint8_t *d = buf + 4;

	if (pb == 0x02 || pb == 0x00) {        /* start of L2CAP frame */
		if (rx_len) st.acl_errors++;      /* previous frame incomplete */
		rx_len = 0;
	} else if (pb == 0x01) {               /* continuation */
		if (rx_len == 0) { st.acl_errors++; return; }
	} else {
		return;
	}
	if (rx_len + dlen > RX_BUF_SIZE) { st.acl_errors++; rx_len = 0; return; }
	memcpy(rx_buf + rx_len, d, (size_t)dlen);
	rx_len += dlen;

	if (rx_len >= 4) {
		int l2len = le16(rx_buf);
		if (rx_len >= l2len + 4) {
			if (rx_len > l2len + 4) st.acl_errors++;
			rx_len = 0;
			l2cap_dispatch(le16(rx_buf + 2), rx_buf + 4, l2len);
		}
	}
}

/* ------------------------------------------------------------------------- */
/* HCI events                                                                */
/* ------------------------------------------------------------------------- */

static void connection_reset(void)
{
	sep_reset();
	avrcp_reset();
	cover_stop();
	art_none();
	avrcp.attempted = false;
	query.asked = false;
	st.art_checked = 0;
	st.avrcp_version = st.avrcp_features = st.cover_art_psm = 0;
	for (int i = 0; i < MAX_CHANNELS; i++) memset(&chans[i], 0, sizeof(chans[i]));
	rx_len = 0;
	/* packets in flight for this handle are implicitly completed */
	acl_credits += acl_in_flight;
	acl_in_flight = 0;
	aclq_count = 0;
	conn.active = false;
	conn.pending = false;
	st.connected = false;
	st.peer_name[0] = 0;
	st.play_status = -1;
}

static void init_step(uint16_t opcode, uint8_t status, const uint8_t *ret, int rlen)
{
	uint8_t b[248];
	switch (opcode) {
	case OP_RESET:
		if (status) { LOG("HCI reset failed (0x%02X)", status); st.state = BT_ST_ERROR; return; }
		hci_cmd(OP_READ_BUFFER_SIZE, NULL, 0);
		break;
	case OP_READ_BUFFER_SIZE:
		if (!status && rlen >= 7) {
			acl_mtu = le16(ret);
			acl_credits = le16(ret + 3);
			acl_in_flight = 0;
			LOG("Controller ACL buffers: %d x %d bytes", acl_credits, acl_mtu);
			if (acl_mtu < 27) acl_mtu = 27;
			if (acl_credits < 1) acl_credits = 1;
		}
		hci_cmd(OP_READ_BD_ADDR, NULL, 0);
		break;
	case OP_READ_BD_ADDR:
		if (!status && rlen >= 6) memcpy(st.local_addr, ret, 6);
		hci_cmd(OP_READ_LOCAL_VERSION, NULL, 0);
		break;
	case OP_READ_LOCAL_VERSION:
		if (!status && rlen >= 8) {
			st.hci_version = ret[0];
			st.manufacturer = le16(ret + 4);
			LOG("Controller: HCI version %u, manufacturer %u", st.hci_version, st.manufacturer);
		}
		b[0] = LOCAL_COD & 0xFF;
		b[1] = (LOCAL_COD >> 8) & 0xFF;
		b[2] = (LOCAL_COD >> 16) & 0xFF;
		hci_cmd(OP_WRITE_COD, b, 3);
		break;
	case OP_WRITE_COD:
		memset(b, 0, sizeof(b));
		strncpy((char *)b, dev_name, sizeof(b) - 1);
		hci_cmd(OP_WRITE_LOCAL_NAME, b, 248);
		break;
	case OP_WRITE_LOCAL_NAME:
		put_le16(b, 0x0005); /* allow role switch and sniff */
		hci_cmd(OP_WRITE_DEF_LINK_POLICY, b, 2);
		break;
	case OP_WRITE_DEF_LINK_POLICY:
		if (pin_required) {
			LOG("PIN set: phones must enter it to pair");
			b[0] = 0x03; /* inquiry + page scan */
			hci_cmd(OP_WRITE_SCAN_ENABLE, b, 1);
		} else if (st.hci_version >= 4) { /* Bluetooth 2.1+: try Secure Simple Pairing */
			b[0] = 1;
			hci_cmd(OP_WRITE_SSP_MODE, b, 1);
		} else {
			b[0] = 0x03; /* inquiry + page scan */
			hci_cmd(OP_WRITE_SCAN_ENABLE, b, 1);
		}
		break;
	case OP_WRITE_SSP_MODE:
		if (!status) {
			static const uint8_t mask[8] = { 0xFF, 0xFF, 0xFB, 0xFF, 0x07, 0xF8, 0xBF, 0x3D };
			st.ssp = true;
			hci_cmd(OP_SET_EVENT_MASK, mask, 8);
		} else {
			LOG("SSP not supported, using PIN pairing");
			b[0] = 0x03;
			hci_cmd(OP_WRITE_SCAN_ENABLE, b, 1);
		}
		break;
	case OP_SET_EVENT_MASK:
		b[0] = 0x03;
		hci_cmd(OP_WRITE_SCAN_ENABLE, b, 1);
		break;
	case OP_WRITE_SCAN_ENABLE:
		if (status) { LOG("Enabling discoverable mode failed (0x%02X)", status); st.state = BT_ST_ERROR; return; }
		if (st.state == BT_ST_INIT) {
			st.state = BT_ST_READY;
			LOG("Discoverable as \"%s\" (%s)", dev_name, addr_str(st.local_addr));
		}
		break;
	case OP_READ_RSSI:
		if (!status && rlen >= 3) {
			st.rssi = (int8_t)ret[2];
			st.link_info_valid = 1;
		}
		break;
	case OP_GET_LINK_QUALITY:
		if (!status && rlen >= 3) {
			st.link_quality = ret[2];
			st.link_info_valid = 1;
		}
		break;
	default:
		if (status) LOG("HCI command %04X failed (0x%02X)", opcode, status);
		break;
	}
}

void bt_handle_event(const uint8_t *buf, int len)
{
	if (len < 2) return;
	uint8_t code = buf[0];
	int plen = buf[1];
	const uint8_t *p = buf + 2;
	if (plen + 2 > len) return;
	uint8_t r[32];

	switch (code) {
	case EV_CMD_COMPLETE: {
		if (plen < 3) break;
		cmd_credits = p[0];
		uint16_t op = le16(p + 1);
		if (op != 0) init_step(op, plen >= 4 ? p[3] : 0, p + 4, plen - 4);
		hci_pump();
		break;
	}

	case EV_CMD_STATUS: {
		if (plen < 4) break;
		cmd_credits = p[1];
		uint16_t op = le16(p + 2);
		if (p[0]) LOG("HCI command %04X status 0x%02X", op, p[0]);
		if (op == OP_ACCEPT_CONN && p[0]) conn.pending = false;
		hci_pump();
		break;
	}

	case EV_CONN_REQUEST: {
		if (plen < 10) break;
		const uint8_t *addr = p;
		uint8_t link_type = p[9];
		memcpy(r, addr, 6);
		if (link_type != 0x01 || conn.active || conn.pending) {
			r[6] = 0x0D; /* limited resources */
			hci_cmd(OP_REJECT_CONN, r, 7);
			LOG("Rejected connection from %s", addr_str(addr));
		} else {
			r[6] = 0x01; /* remain slave */
			conn.pending = true;
			hci_cmd(OP_ACCEPT_CONN, r, 7);
			LOG("Accepting connection from %s", addr_str(addr));
		}
		break;
	}

	case EV_CONN_COMPLETE: {
		if (plen < 11) break;
		conn.pending = false;
		if (p[0] != 0) { LOG("Connection failed (0x%02X)", p[0]); break; }
		if (p[9] != 0x01) break; /* not ACL */
		connection_reset();
		st.media_packets = st.sbc_frames = st.decode_errors = st.lost_packets = st.acl_errors = 0;
		st.concealed_packets = 0;
		st.link_info_valid = 0;
		st.link_mode = 0;
		st.mode_changes = 0;
		conn.active = true;
		conn.handle = le16(p + 1) & 0x0FFF;
		memcpy(conn.addr, p + 3, 6);
		st.connected = true;
		memcpy(st.peer_addr, conn.addr, 6);
		st.state = BT_ST_CONNECTED;
		LOG("Connected to %s", addr_str(conn.addr));
		memcpy(r, conn.addr, 6);
		r[6] = 0x01; /* page scan repetition mode R1 */
		r[7] = 0x00;
		put_le16(r + 8, 0);
		hci_cmd(OP_REMOTE_NAME_REQ, r, 10);
		break;
	}

	case EV_DISCONN_COMPLETE: {
		if (plen < 4 || p[0] != 0) break;
		uint16_t handle = le16(p + 1) & 0x0FFF;
		if (conn.active && handle == conn.handle) {
			LOG("Disconnected (reason 0x%02X)", p[3]);
			connection_reset();
			if (st.state != BT_ST_ERROR) st.state = BT_ST_READY;
		}
		break;
	}

	case EV_REMOTE_NAME: {
		if (plen < 7 || p[0] != 0) break;
		if (conn.active && !memcmp(p + 1, conn.addr, 6)) {
			int n = plen - 7;
			if (n > (int)sizeof(st.peer_name) - 1) n = sizeof(st.peer_name) - 1;
			memcpy(st.peer_name, p + 7, (size_t)n);
			st.peer_name[n] = 0;
			LOG("Phone name: %s", st.peer_name);
		}
		break;
	}

	case EV_PIN_REQUEST: {
		if (plen < 6) break;
		uint8_t b[23];
		memset(b, 0, sizeof(b));
		memcpy(b, p, 6);
		b[6] = (uint8_t)strlen(pin_code);
		memcpy(b + 7, pin_code, b[6]);
		hci_cmd(OP_PIN_REPLY, b, 23);
		LOG("Pairing: answered PIN request with %s", pin_code);
		break;
	}

	case EV_LINK_KEY_REQUEST: {
		if (plen < 6) break;
		uint8_t b[22];
		memcpy(b, p, 6);
		if (key_lookup(p, b + 6)) {
			hci_cmd(OP_LINK_KEY_REPLY, b, 22);
			LOG("Pairing: using stored key for %s", addr_str(p));
		} else {
			hci_cmd_addr(OP_LINK_KEY_NEG_REPLY, p);
			LOG("Pairing: no stored key for %s, new pairing", addr_str(p));
		}
		break;
	}

	case EV_LINK_KEY_NOTIFY:
		if (plen < 22) break;
		key_store(p, p + 6);
		LOG("Pairing: saved link key for %s", addr_str(p));
		break;

	case EV_IO_CAP_REQUEST:
		if (plen < 6) break;
		memcpy(r, p, 6);
		r[6] = 0x03; /* NoInputNoOutput */
		r[7] = 0x00; /* no OOB data */
		r[8] = 0x04; /* general bonding, no MITM */
		hci_cmd(OP_IO_CAP_REPLY, r, 9);
		break;

	case EV_USER_CONFIRM_REQUEST:
		if (plen < 6) break;
		hci_cmd_addr(OP_USER_CONFIRM_REPLY, p);
		LOG("Pairing: confirmed (just works)");
		break;

	case EV_USER_PASSKEY_REQUEST:
		if (plen < 6) break;
		hci_cmd_addr(OP_USER_PASSKEY_NEG, p);
		break;

	case EV_SSP_COMPLETE:
		if (plen >= 1 && p[0]) LOG("Pairing failed (0x%02X)", p[0]);
		break;

	case EV_AUTH_COMPLETE:
		if (plen >= 1) LOG("Authentication %s (0x%02X)", p[0] ? "failed" : "ok", p[0]);
		break;

	case EV_ENCRYPT_CHANGE:
		if (plen >= 4 && !p[0]) LOG("Encryption %s", p[3] ? "on" : "off");
		break;

	case EV_NUM_COMPLETED: {
		if (plen < 1) break;
		int n = p[0];
		for (int i = 0; i < n && 1 + i * 4 + 4 <= plen; i++) {
			int cnt = le16(p + 1 + i * 4 + 2);
			acl_credits += cnt;
			acl_in_flight -= cnt;
			if (acl_in_flight < 0) acl_in_flight = 0;
		}
		acl_pump();
		break;
	}

	case EV_MODE_CHANGE:
		if (plen >= 6 && !p[0]) {
			static const char *const modes[] = { "active", "hold", "sniff", "park" };
			st.link_mode = p[3] & 3;
			st.mode_changes++;
			LOG("Link mode: %s (interval %u slots)", modes[st.link_mode], le16(p + 4));
		}
		break;

	case EV_ROLE_CHANGE:
		if (plen >= 8 && !p[0]) LOG("Role change: Wii is now %s", p[7] ? "slave" : "master");
		break;

	case EV_HW_ERROR:
		LOG("Controller hardware error 0x%02X", plen ? p[0] : 0);
		break;

	default:
		break;
	}
}

/* ------------------------------------------------------------------------- */
/* public API                                                                */
/* ------------------------------------------------------------------------- */

void bt_init(const bt_platform_t *platform, const char *device_name, const char *pin)
{
	plat = platform;
	if (device_name) {
		strncpy(dev_name, device_name, sizeof(dev_name) - 1);
		dev_name[sizeof(dev_name) - 1] = 0;
	}
	if (pin) {
		strncpy(pin_code, pin, sizeof(pin_code) - 1);
		pin_code[sizeof(pin_code) - 1] = 0;
	}
	pin_required = pin_code[0] && strcmp(pin_code, "0000") != 0;
	memset(&st, 0, sizeof(st));
	memset(&conn, 0, sizeof(conn));
	memset(&sep, 0, sizeof(sep));
	memset(&avrcp, 0, sizeof(avrcp));
	memset(&query, 0, sizeof(query));
	memset(chans, 0, sizeof(chans));
	memset(key_cache, 0, sizeof(key_cache));
	key_cache_next = 0;
	cmdq_head = cmdq_count = 0;
	aclq_head = aclq_count = 0;
	cmd_credits = 1;
	acl_credits = 1;
	acl_in_flight = 0;
	acl_mtu = 27;
	rx_len = 0;
	sdp_build_record();
	sbc_reset(&sbc_dec);
	st.state = BT_ST_OFF;
	st.play_status = -1;
}

void bt_start(void)
{
	st.state = BT_ST_INIT;
	LOG("Resetting Bluetooth controller");
	hci_cmd(OP_RESET, NULL, 0);
}

void bt_disconnect(void)
{
	if (!conn.active) return;
	uint8_t b[3];
	put_le16(b, conn.handle);
	b[2] = 0x13; /* remote user terminated connection */
	hci_cmd(OP_DISCONNECT, b, 3);
}

int bt_media_button(bt_media_button_t button)
{
	static const uint8_t ops[] = { 0x4B, 0x4C, 0x44, 0x46 };   /* forward, backward, play, pause */
	static const char *const names[] = { "next", "previous", "play", "pause" };
	uint8_t op = ops[button];
	if (!avrcp_passthrough(op)) {
		LOG("Media button: phone has no AVRCP connection");
		return 0;
	}
	LOG("Media button: %s", names[button]);
	return 1;
}

void bt_set_track_info(int enabled)
{
	avrcp.wanted = enabled != 0;
}

void bt_poll(uint32_t now_ms)
{
	bt_now_ms = now_ms;
	cover_poll(now_ms);
	/* Most phones open AVRCP themselves right after A2DP. If one doesn't within
	 * 2 s of configuring the stream, open it from our side. */
	if (avrcp.wanted && conn.active && sep.configured && !avrcp.attempted &&
		!ch_by_role(ROLE_AVCTP) && now_ms - avrcp.configured_ms > 2000) {
		avrcp.attempted = true;
		l2cap_connect(PSM_AVCTP, ROLE_AVCTP);
	}
}

/* UTF-8 to the printable ASCII that game fonts have. Accented Latin letters
 * lose their accents, typographic punctuation becomes plain, everything else
 * becomes a single '?' per run. Returns the output length. */
int bt_to_ascii(const char *in, char *out, int outsz)
{
	static const char latin1[] =   /* U+00C0 .. U+00FF */
		"AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiii" "dnooooo/ouuuuyty";
	const unsigned char *p = (const unsigned char *)in;
	int o = 0;
	while (*p && o < outsz - 1) {
		uint32_t c = *p;
		int extra = 0;
		if (c < 0x80) extra = 0;
		else if ((c & 0xE0) == 0xC0) { c &= 0x1F; extra = 1; }
		else if ((c & 0xF0) == 0xE0) { c &= 0x0F; extra = 2; }
		else if ((c & 0xF8) == 0xF0) { c &= 0x07; extra = 3; }
		else { p++; continue; }                        /* stray continuation byte */
		p++;
		for (int i = 0; i < extra; i++) {
			if ((*p & 0xC0) != 0x80) { c = '?'; break; }
			c = (c << 6) | (*p++ & 0x3F);
		}
		const char *rep = NULL;
		char one[2] = { 0, 0 };
		if (c == '\t' || c == '\n' || c == '\r') one[0] = ' ';
		else if (c >= 0x20 && c < 0x7F) one[0] = (char)c;
		else if (c >= 0xC0 && c <= 0xFF) one[0] = latin1[c - 0xC0];
		else if (c == 0x2018 || c == 0x2019 || c == 0x00B4 || c == 0x2032) one[0] = '\'';
		else if (c == 0x201C || c == 0x201D || c == 0x00AB || c == 0x00BB) one[0] = '"';
		else if (c == 0x2010 || c == 0x2011 || c == 0x2012 || c == 0x2013 || c == 0x2014) one[0] = '-';
		else if (c == 0x2026) rep = "...";
		else if (c == 0x00A0) one[0] = ' ';
		else if (c < 0x20 || c == 0x7F) continue;      /* control characters */
		else one[0] = '?';
		if (!rep) rep = one;
		if (rep[0] == '?' && rep[1] == 0 && o > 0 && out[o - 1] == '?') continue;
		for (; *rep && o < outsz - 1; rep++) out[o++] = *rep;
	}
	out[o] = 0;
	return o;
}

void bt_request_link_info(void)
{
	uint8_t b[2];
	if (!conn.active) return;
	put_le16(b, conn.handle);
	hci_cmd(OP_READ_RSSI, b, 2);
	hci_cmd(OP_GET_LINK_QUALITY, b, 2);
}

void bt_get_status(bt_status_t *out)
{
	*out = st;
}

const char *bt_state_name(bt_state_t s)
{
	switch (s) {
	case BT_ST_OFF: return "off";
	case BT_ST_INIT: return "starting";
	case BT_ST_READY: return "waiting for phone";
	case BT_ST_CONNECTED: return "connected";
	case BT_ST_STREAMING: return "playing";
	case BT_ST_ERROR: return "error";
	}
	return "?";
}
