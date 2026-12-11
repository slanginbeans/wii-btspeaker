/*
 * USB transport and thread for the Bluetooth stack.
 *
 * The stack is not thread safe, so only the BT thread calls into it. USB read
 * callbacks (interrupt context) and a periodic alarm post tokens to its queue;
 * the main thread talks to it through flags and a mutex-protected snapshot.
 */
#include <gccore.h>
#include <ogc/usb.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bt_wii.h"
#include "audio.h"
#include "bt/cover.h"
#include "config.h"

#define BT_VID 0x057e
#define BT_PID 0x0305

#define EP_EVENT   0x81
#define EP_ACL_IN  0x82
#define EP_ACL_OUT 0x02

#define EVENT_LEN  288
#define ACL_LEN    1792
#define BULK_READS 4
#define CMD_LEN    288

#define TOKEN_TICK  1
#define TOKEN_EVENT 2
#define TOKEN_ACL   3          /* + read index */

static s32 fd = -1;
static mqbox_t queue;
static lwp_t thread;
static syswd_t alarm_id;
static mutex_t lock;
static volatile int running;

/* USB buffers live in MEM2: USB transfers into MEM1 can lose bytes. */
static u8 *event_buf, *acl_buf[BULK_READS], *cmd_buf, *acl_out;
static volatile s32 event_result, acl_result[BULK_READS];
static volatile int event_pending, acl_pending[BULK_READS];

/* requests from the main thread */
static volatile int media_request = -1;
static volatile int restart_request;
static char req_name[64], req_pin[17];
static int req_forget;

static btw_info_t info;     /* guarded by lock */
static uint8_t art_data[COVER_IMAGE_MAX];   /* guarded by lock */
static int art_len;

/* at most one tick queued, so ticks can never crowd out a read completion */
static volatile int tick_pending;

#define MAX_KEYS 8
typedef struct { u8 addr[6]; u8 key[16]; } key_entry;
static key_entry keys[MAX_KEYS];
static int keys_count;
static volatile int keys_dirty;

/* ---- log ---------------------------------------------------------------- */

#define LOG_LINES 128
#define LOG_WIDTH 160
static char log_ring[LOG_LINES][LOG_WIDTH];
static volatile unsigned log_w, log_r;   /* written under lock / by the main thread */
static unsigned events_in, acl_in, cmds_out, usb_errors, log_dropped;
static u64 started;

static void note(const char *fmt, ...)
{
	LWP_MutexLock(lock);
	if (log_w - log_r < LOG_LINES) {
		char *dst = log_ring[log_w % LOG_LINES];
		unsigned ms = (unsigned)ticks_to_millisecs(gettime() - started);
		int n = snprintf(dst, LOG_WIDTH, "[%u.%03u] ", ms / 1000, ms % 1000);
		va_list ap;
		va_start(ap, fmt);
		vsnprintf(dst + n, LOG_WIDTH - n, fmt, ap);
		va_end(ap);
		log_w++;
	} else {
		log_dropped++;
	}
	LWP_MutexUnlock(lock);
}

void btw_note(const char *fmt, ...)
{
	char line[LOG_WIDTH];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	note("%s", line);
}

/* the first few failures of each kind, so a repeating one cannot flood the log */
static void usb_failed(const char *what, s32 code)
{
	if (++usb_errors <= 12) note("USB %s failed: %d", what, (int)code);
}

/* ---- USB ---------------------------------------------------------------- */

static s32 on_event_read(s32 result, void *arg)
{
	event_result = result;
	MQ_Send(queue, (mqmsg_t)TOKEN_EVENT, MQ_MSG_NOBLOCK);
	return 0;
}

static s32 on_acl_read(s32 result, void *arg)
{
	int i = (int)(intptr_t)arg;
	acl_result[i] = result;
	MQ_Send(queue, (mqmsg_t)(intptr_t)(TOKEN_ACL + i), MQ_MSG_NOBLOCK);
	return 0;
}

static void read_event(void)
{
	s32 r = USB_ReadIntrMsgAsync(fd, EP_EVENT, EVENT_LEN, event_buf, on_event_read, NULL);
	event_pending = r >= 0;
	if (r < 0) usb_failed("event read start", r);
}

static void read_acl(int i)
{
	s32 r = USB_ReadBlkMsgAsync(fd, EP_ACL_IN, ACL_LEN, acl_buf[i], on_acl_read, (void *)(intptr_t)i);
	acl_pending[i] = r >= 0;
	if (r < 0) usb_failed("data read start", r);
}

static void send_hci_cmd(void *ctx, const uint8_t *pkt, int len)
{
	if (fd < 0 || len > CMD_LEN) return;
	memcpy(cmd_buf, pkt, len);
	s32 r = USB_WriteCtrlMsg(fd, 0x20, 0, 0, 0, len, cmd_buf);
	if (++cmds_out <= 24) note("command %02X%02X sent (%d)", pkt[1], pkt[0], (int)r);
	if (r < 0) usb_failed("command", r);
}

static void send_acl(void *ctx, const uint8_t *pkt, int len)
{
	if (fd < 0 || len > ACL_LEN) return;
	memcpy(acl_out, pkt, len);
	s32 r = USB_WriteBlkMsg(fd, EP_ACL_OUT, len, acl_out);
	if (r < 0) usb_failed("data write", r);
}

/* ---- stack callbacks (BT thread) ---------------------------------------- */

static void on_pcm(void *ctx, const int16_t *l, const int16_t *r, int n, int rate)
{
	audio_push(l, r, n, rate);
}

static void on_stream(void *ctx, int playing, int rate)
{
	if (playing) audio_stream_start();
	else audio_stream_stop();
}

static int load_key(void *ctx, const uint8_t addr[6], uint8_t key[16])
{
	for (int i = 0; i < keys_count; i++)
		if (!memcmp(keys[i].addr, addr, 6)) {
			memcpy(key, keys[i].key, 16);
			return 1;
		}
	return 0;
}

static void save_key(void *ctx, const uint8_t addr[6], const uint8_t key[16])
{
	LWP_MutexLock(lock);
	int slot = keys_count;
	for (int i = 0; i < keys_count; i++)
		if (!memcmp(keys[i].addr, addr, 6)) slot = i;
	if (slot == MAX_KEYS) {                     /* full: drop the oldest */
		memmove(keys, keys + 1, (MAX_KEYS - 1) * sizeof(key_entry));
		slot = MAX_KEYS - 1;
	}
	memcpy(keys[slot].addr, addr, 6);
	memcpy(keys[slot].key, key, 16);
	if (slot == keys_count) keys_count++;
	keys_dirty = 1;
	LWP_MutexUnlock(lock);
}

static void on_log(void *ctx, const char *msg)
{
	LWP_MutexLock(lock);
	snprintf(info.last_log, sizeof(info.last_log), "%s", msg);
	LWP_MutexUnlock(lock);
	note("%s", msg);
}

static void on_track(void *ctx, const char *title, const char *artist)
{
	char t[sizeof(info.title)], a[sizeof(info.artist)];
	bt_to_ascii(title, t, sizeof(t));
	bt_to_ascii(artist, a, sizeof(a));
	LWP_MutexLock(lock);
	if (strcmp(t, info.title) || strcmp(a, info.artist)) {
		strcpy(info.title, t);
		strcpy(info.artist, a);
		info.track_serial++;
	}
	LWP_MutexUnlock(lock);
}

static void on_cover(void *ctx, const uint8_t *jpeg, int len)
{
	if (len < 0 || len > (int)sizeof(art_data)) return;
	LWP_MutexLock(lock);
	if (len || art_len) {
		if (len) memcpy(art_data, jpeg, len);
		art_len = len;
		info.art_serial++;
	}
	LWP_MutexUnlock(lock);
}

static const bt_platform_t platform = {
	send_hci_cmd, send_acl, on_pcm, on_stream, load_key, save_key, on_log, on_track, on_cover, NULL,
};

/* ---- thread ------------------------------------------------------------- */

static void start_stack(void)
{
	bt_init(&platform, req_name, req_pin);
	bt_set_track_info(1);
	bt_start();
}

static void *bt_thread(void *arg)
{
	read_event();
	for (int i = 0; i < BULK_READS; i++) read_acl(i);
	start_stack();

	u64 beat = gettime();
	while (running) {
		mqmsg_t msg;
		if (!MQ_Receive(queue, &msg, MQ_MSG_BLOCK)) continue;
		int token = (int)(intptr_t)msg;
		if (token == TOKEN_TICK) tick_pending = 0;

		if (token == TOKEN_EVENT) {
			event_pending = 0;
			if (event_result >= 2) {
				if (++events_in <= 24)
					note("event %02X, %d bytes: %02X %02X %02X %02X %02X %02X", event_buf[0], (int)event_result,
					     event_buf[2], event_buf[3], event_buf[4], event_buf[5], event_buf[6], event_buf[7]);
				bt_handle_event(event_buf, event_result);
			} else if (event_result < 0) {
				usb_failed("event read", event_result);
			}
			if (event_result >= 0 && running) read_event();   /* errors retry on the next tick */
		} else if (token >= TOKEN_ACL && token < TOKEN_ACL + BULK_READS) {
			int i = token - TOKEN_ACL;
			acl_pending[i] = 0;
			if (acl_result[i] >= 4) {
				acl_in++;
				bt_handle_acl(acl_buf[i], acl_result[i]);
			} else if (acl_result[i] < 0) {
				usb_failed("data read", acl_result[i]);
			}
			if (acl_result[i] >= 0 && running) read_acl(i);
		} else if (token == TOKEN_TICK && running) {
			if (!event_pending) read_event();
			for (int i = 0; i < BULK_READS; i++)
				if (!acl_pending[i]) read_acl(i);
		}

		if (media_request >= 0) {
			bt_media_button((bt_media_button_t)media_request);
			media_request = -1;
		}
		if (restart_request) {
			restart_request = 0;
			LWP_MutexLock(lock);
			if (req_forget) { keys_count = 0; keys_dirty = 1; }
			info.title[0] = info.artist[0] = 0;
			info.track_serial++;
			LWP_MutexUnlock(lock);
			start_stack();
		}

		bt_poll((uint32_t)ticks_to_millisecs(gettime()));

		bt_status_t st;
		bt_get_status(&st);
		LWP_MutexLock(lock);
		if (!st.connected && info.title[0]) {
			info.title[0] = info.artist[0] = 0;
			info.track_serial++;
		}
		info.bt = st;
		LWP_MutexUnlock(lock);

		if (diff_msec(beat, gettime()) >= 5000) {
			beat = gettime();
			note("state: %s; events %u, data packets %u, commands %u, USB errors %u",
			     bt_state_name(st.state), events_in, acl_in, cmds_out, usb_errors);
		}
	}
	return NULL;
}

static void on_tick(syswd_t id, void *arg)
{
	if (tick_pending) return;
	tick_pending = 1;
	MQ_Send(queue, (mqmsg_t)TOKEN_TICK, MQ_MSG_NOBLOCK);
}

/* ---- public ------------------------------------------------------------- */

static u8 *mem2_alloc(u32 size)
{
	u8 *p = (u8 *)(((u32)SYS_GetArena2Lo() + 31) & ~31u);
	size = (size + 31) & ~31u;
	SYS_SetArena2Lo(p + size);
	memset(p, 0, size);
	DCFlushRange(p, size);
	return p;
}

static void alloc_buffers(void)
{
	event_buf = mem2_alloc(EVENT_LEN);
	cmd_buf = mem2_alloc(CMD_LEN);
	acl_out = mem2_alloc(ACL_LEN);
	for (int i = 0; i < BULK_READS; i++) acl_buf[i] = mem2_alloc(ACL_LEN);
}

static void load_keys(void)
{
	FILE *f = fopen(KEYS_PATH, "rb");
	if (!f) return;
	keys_count = (int)fread(keys, sizeof(key_entry), MAX_KEYS, f);
	fclose(f);
}

int btw_init(const char *name, const char *pin)
{
	snprintf(req_name, sizeof(req_name), "%s", name);
	snprintf(req_pin, sizeof(req_pin), "%s", pin);
	LWP_MutexInit(&lock, false);
	info.bt.play_status = -1;
	load_keys();
	alloc_buffers();
	started = gettime();
	FILE *f = fopen(LOG_PATH, "w");         /* a fresh log each run */
	if (f) fclose(f);
	note("Wii Visualizer built " __DATE__ " " __TIME__ ", IOS%d, %d saved pairing(s)",
	     (int)IOS_GetVersion(), keys_count);
	note("name \"%s\"", req_name);
	note("USB buffers at %p", event_buf);

	s32 r = USB_Initialize();
	note("USB_Initialize: %d", (int)r);
	if (r < 0) return -1;
	r = USB_OpenDevice(USB_OH1_DEVICE_ID, BT_VID, BT_PID, &fd);
	note("open Bluetooth module: %d, handle %d", (int)r, (int)fd);
	if (r < 0) {
		fd = -1;
		return -1;
	}
	info.usb_ok = 1;

	MQ_Init(&queue, 32);
	running = 1;
	r = LWP_CreateThread(&thread, bt_thread, NULL, NULL, 32 * 1024, 100);
	if (r < 0) note("could not start the Bluetooth thread: %d", (int)r);

	struct timespec period = { 0, 20 * 1000 * 1000 };
	SYS_CreateAlarm(&alarm_id);
	r = SYS_SetPeriodicAlarm(alarm_id, &period, &period, on_tick, NULL);
	if (r < 0) note("could not start the timer: %d", (int)r);
	return 0;
}

void btw_shutdown(void)
{
	static const u8 reset[3] = { 0x03, 0x0C, 0x00 };
	if (fd < 0) return;
	running = 0;
	MQ_Send(queue, (mqmsg_t)TOKEN_TICK, MQ_MSG_NOBLOCK);
	LWP_JoinThread(thread, NULL);
	SYS_RemoveAlarm(alarm_id);
	/* HCI reset drops the phone and leaves the module clean for the next app */
	send_hci_cmd(NULL, reset, 3);
	USB_CloseDevice(&fd);
	fd = -1;
}

void btw_media(bt_media_button_t button)
{
	media_request = (int)button;
}

void btw_restart(const char *name, const char *pin, int forget_keys)
{
	snprintf(req_name, sizeof(req_name), "%s", name);
	snprintf(req_pin, sizeof(req_pin), "%s", pin);
	req_forget = forget_keys;
	restart_request = 1;
}

void btw_get_info(btw_info_t *out)
{
	LWP_MutexLock(lock);
	*out = info;
	LWP_MutexUnlock(lock);
}

int btw_get_art(uint8_t *out, int size)
{
	LWP_MutexLock(lock);
	int n = art_len;
	if (n > size) n = -1;
	else if (n) memcpy(out, art_data, n);
	LWP_MutexUnlock(lock);
	return n;
}

void btw_save(void)
{
	static key_entry copy[MAX_KEYS];
	int n;
	if (log_r != log_w) {
		FILE *log = fopen(LOG_PATH, "a");
		if (log) {
			/* a few lines per frame; closing after each batch keeps them if the app hangs */
			for (int i = 0; i < 16 && log_r != log_w; i++, log_r++)
				fprintf(log, "%s\n", log_ring[log_r % LOG_LINES]);
			if (log_dropped) {
				fprintf(log, "(%u lines dropped)\n", log_dropped);
				log_dropped = 0;
			}
			fclose(log);
		} else {
			log_r = log_w;
		}
	}
	if (!keys_dirty) return;
	LWP_MutexLock(lock);
	keys_dirty = 0;
	n = keys_count;
	memcpy(copy, keys, sizeof(copy));
	LWP_MutexUnlock(lock);
	FILE *f = fopen(KEYS_PATH, "wb");
	if (!f) return;
	fwrite(copy, sizeof(key_entry), n, f);
	fclose(f);
}
