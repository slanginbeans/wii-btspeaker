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
#include <stdio.h>
#include <string.h>

#include "bt_wii.h"
#include "audio.h"
#include "config.h"

#define BT_VID 0x057e
#define BT_PID 0x0305

#define EP_EVENT   0x81
#define EP_ACL_IN  0x82
#define EP_ACL_OUT 0x02

#define EVENT_LEN  288
#define ACL_LEN    1792
#define BULK_READS 4

#define TOKEN_TICK  1
#define TOKEN_EVENT 2
#define TOKEN_ACL   3          /* + read index */

static s32 fd = -1;
static mqbox_t queue;
static lwp_t thread;
static syswd_t alarm_id;
static mutex_t lock;
static volatile int running;

static u8 event_buf[EVENT_LEN] ATTRIBUTE_ALIGN(32);
static u8 acl_buf[BULK_READS][ACL_LEN] ATTRIBUTE_ALIGN(32);
static u8 cmd_buf[288] ATTRIBUTE_ALIGN(32);
static u8 acl_out[ACL_LEN] ATTRIBUTE_ALIGN(32);
static volatile s32 event_result, acl_result[BULK_READS];
static volatile int event_pending, acl_pending[BULK_READS];

/* requests from the main thread */
static volatile int media_request = -1;
static volatile int restart_request;
static char req_name[64], req_pin[17];
static int req_forget;

static btw_info_t info;     /* guarded by lock */

/* at most one tick queued, so ticks can never crowd out a read completion */
static volatile int tick_pending;

#define MAX_KEYS 8
typedef struct { u8 addr[6]; u8 key[16]; } key_entry;
static key_entry keys[MAX_KEYS];
static int keys_count;
static volatile int keys_dirty;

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
	event_pending = USB_ReadIntrMsgAsync(fd, EP_EVENT, EVENT_LEN, event_buf, on_event_read, NULL) >= 0;
}

static void read_acl(int i)
{
	acl_pending[i] = USB_ReadBlkMsgAsync(fd, EP_ACL_IN, ACL_LEN, acl_buf[i], on_acl_read, (void *)(intptr_t)i) >= 0;
}

static void send_hci_cmd(void *ctx, const uint8_t *pkt, int len)
{
	if (fd < 0 || len > (int)sizeof(cmd_buf)) return;
	memcpy(cmd_buf, pkt, len);
	USB_WriteCtrlMsg(fd, 0x20, 0, 0, 0, len, cmd_buf);
}

static void send_acl(void *ctx, const uint8_t *pkt, int len)
{
	if (fd < 0 || len > (int)sizeof(acl_out)) return;
	memcpy(acl_out, pkt, len);
	USB_WriteBlkMsg(fd, EP_ACL_OUT, len, acl_out);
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

static const bt_platform_t platform = {
	send_hci_cmd, send_acl, on_pcm, on_stream, load_key, save_key, on_log, on_track, NULL,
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

	while (running) {
		mqmsg_t msg;
		if (!MQ_Receive(queue, &msg, MQ_MSG_BLOCK)) continue;
		int token = (int)(intptr_t)msg;
		if (token == TOKEN_TICK) tick_pending = 0;

		if (token == TOKEN_EVENT) {
			event_pending = 0;
			if (event_result >= 2) bt_handle_event(event_buf, event_result);
			if (event_result >= 0 && running) read_event();   /* errors retry on the next tick */
		} else if (token >= TOKEN_ACL && token < TOKEN_ACL + BULK_READS) {
			int i = token - TOKEN_ACL;
			acl_pending[i] = 0;
			if (acl_result[i] >= 4) bt_handle_acl(acl_buf[i], acl_result[i]);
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

	if (USB_Initialize() < 0) return -1;
	if (USB_OpenDevice(USB_OH1_DEVICE_ID, BT_VID, BT_PID, &fd) < 0) {
		fd = -1;
		return -1;
	}
	info.usb_ok = 1;

	MQ_Init(&queue, 32);
	running = 1;
	LWP_CreateThread(&thread, bt_thread, NULL, NULL, 32 * 1024, 100);

	struct timespec period = { 0, 20 * 1000 * 1000 };
	SYS_CreateAlarm(&alarm_id);
	SYS_SetPeriodicAlarm(alarm_id, &period, &period, on_tick, NULL);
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

void btw_save(void)
{
	static key_entry copy[MAX_KEYS];
	int n;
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
