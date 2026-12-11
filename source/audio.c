#include <gccore.h>
#include <string.h>

#include "audio.h"
#include "eq.h"
#include "bt/audio_buf.h"

#define DMA_FRAMES   1024               /* ~21 ms per block */
#define RING_FRAMES  (AUDIO_RATE * 2)
#define START_TARGET (AUDIO_RATE / 4)   /* 250 ms of jitter buffer */
#define TARGET_STEP  (AUDIO_RATE / 20)  /* +50 ms after each dropout */
#define TAP_SIZE     8192               /* power of two */

static int16_t ring[RING_FRAMES * 2];
static int16_t dma[2][DMA_FRAMES * 2] ATTRIBUTE_ALIGN(32);
static int16_t tap[TAP_SIZE];
static volatile uint32_t tap_pos;
static volatile int gain = 256;
static uint32_t target = START_TARGET, seen_underruns;
static int next;
static volatile int streaming;

/* DMA interrupt: the block queued last time has just started playing. */
static void on_dma(void)
{
	int16_t *out = dma[next];
	next ^= 1;
	abuf_pull(out, DMA_FRAMES);

	abuf_stats_t s;
	abuf_get_stats(&s);
	if (s.underruns != seen_underruns) {
		seen_underruns = s.underruns;
		/* draining after a pause is not a dropout */
		if (streaming && target + TARGET_STEP <= AUDIO_RATE) {
			target += TARGET_STEP;
			abuf_set_target(target);
		}
	}

	uint32_t p = tap_pos;
	int g = gain;
	for (int i = 0; i < DMA_FRAMES; i++) {
		int l = out[i * 2], r = out[i * 2 + 1];
		tap[p++ & (TAP_SIZE - 1)] = (int16_t)((l + r) / 2);
		/* the Wii's audio DMA takes the right channel first */
		out[i * 2] = (int16_t)((r * g) >> 8);
		out[i * 2 + 1] = (int16_t)((l * g) >> 8);
	}
	tap_pos = p;

	DCFlushRange(out, sizeof(dma[0]));
	AUDIO_InitDMA((u32)out, sizeof(dma[0]));
}

void audio_init(void)
{
	abuf_init(ring, RING_FRAMES, AUDIO_RATE, target);
	AUDIO_Init(NULL);
	AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
	memset(dma, 0, sizeof(dma));
	DCFlushRange(dma, sizeof(dma));
	AUDIO_RegisterDMACallback(on_dma);
	AUDIO_InitDMA((u32)dma[1], sizeof(dma[0]));
	AUDIO_StartDMA();
}

void audio_shutdown(void)
{
	AUDIO_StopDMA();
	AUDIO_RegisterDMACallback(NULL);
}

void audio_stream_start(void)
{
	abuf_stream_start();
	streaming = 1;
}

void audio_stream_stop(void)
{
	streaming = 0;
}

void audio_push(const int16_t *l, const int16_t *r, int n, int rate)
{
	if (eq_flat()) {
		abuf_push(l, r, n, rate);
		return;
	}
	int16_t left[256], right[256];
	while (n > 0) {
		int c = n < 256 ? n : 256;
		memcpy(left, l, c * sizeof(int16_t));
		memcpy(right, r, c * sizeof(int16_t));
		eq_process(left, right, c, rate);
		abuf_push(left, right, c, rate);
		l += c; r += c; n -= c;
	}
}

void audio_set_eq(int bass_db, int treble_db, int loudness, int volume_percent)
{
	static int last[4] = { 0, 0, 0, -1 };
	/* volume only matters while loudness is on */
	int v = loudness ? volume_percent : 0;
	if (last[0] == bass_db && last[1] == treble_db && last[2] == loudness && last[3] == v) return;
	last[0] = bass_db; last[1] = treble_db; last[2] = loudness; last[3] = v;
	eq_set(bass_db, treble_db, loudness, volume_percent);
}

void audio_set_volume(int percent)
{
	/* squared curve: even steps sound even */
	gain = percent * percent * 256 / 10000;
}

void audio_tap(int16_t *out, int n)
{
	/* The newest block in the tap is still queued and the one before it is
	 * playing now, so start two back. */
	uint32_t end = tap_pos - DMA_FRAMES * 2;
	/* and follow the playback position within it */
	uint32_t played = (DMA_FRAMES * 4 - AUDIO_GetDMABytesLeft()) / 4;
	if (played > DMA_FRAMES) played = DMA_FRAMES;
	end += played;
	for (int i = 0; i < n; i++)
		out[i] = tap[(end - n + i) & (TAP_SIZE - 1)];
}
