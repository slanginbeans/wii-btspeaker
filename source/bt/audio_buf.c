/*
 * audio_buf.c - resampling single-producer/single-consumer ring buffer.
 * Integer arithmetic only.
 */
#include "audio_buf.h"

#include <string.h>

static int16_t *ring;
static uint32_t ring_frames = 1;           /* any size: indices wrap by comparison, no modulo */
static volatile uint32_t wpos, rpos;       /* monotonically increasing frame counters */
static uint32_t widx, ridx;                /* positions inside the ring (producer / consumer) */

static int out_rate = 48000;
static uint32_t target = 9600;
static volatile int primed;
static volatile uint32_t underruns, overflows;
static volatile int volume = 256;

#define FADE_FRAMES 256                    /* ~5-8 ms ramps instead of hard cuts */
static int fade_in;                        /* frames of fade-in left (consumer only) */

/* resampler state (producer only) */
static uint64_t frac;                      /* read position relative to prev input sample, 32.32 fixed point;
                                              can exceed 1.0 when downsampling (input samples get skipped) */
static uint64_t step;                      /* input samples per output sample, 32.32 fixed point */
static int step_rate;
static int32_t step_ppm;
static int16_t prev_l, prev_r;
static int64_t fill_avg_q8;                /* smoothed fill level, frames * 256 */
static int32_t drift_ppm;

#define MAX_PPM 3000                       /* +-0.3%, about 5 cents */

void abuf_init(int16_t *storage, uint32_t frames, int rate, uint32_t target_frames)
{
	ring = storage;
	ring_frames = frames;
	out_rate = rate;
	wpos = rpos = 0;
	widx = ridx = 0;
	primed = 0;
	fade_in = 0;
	abuf_set_target(target_frames);
	underruns = overflows = 0;
	memset(ring, 0, (size_t)frames * 4);
	abuf_stream_start();
}

int abuf_out_rate(void) { return out_rate; }

uint32_t abuf_max_target(void)
{
	/* leave room for the drift controller's overshoot */
	return ring_frames - ring_frames / 4;
}

void abuf_set_target(uint32_t frames)
{
	uint32_t max = abuf_max_target();
	target = frames > max ? max : frames;
}

void abuf_stream_start(void)
{
	frac = 0;
	prev_l = prev_r = 0;
	fill_avg_q8 = (int64_t)target << 8;
	drift_ppm = 0;
	step_rate = 0;
}

void abuf_set_volume(int vol)
{
	if (vol < 0) vol = 0;
	if (vol > 512) vol = 512;
	volume = vol;
}

static inline void put_frame(int16_t l, int16_t r)
{
	uint32_t w = wpos;
	if (w - rpos >= ring_frames) {
		overflows++;
		return;
	}
	ring[widx * 2] = l;
	ring[widx * 2 + 1] = r;
	if (++widx == ring_frames) widx = 0;
	wpos = w + 1;
}

static void update_step(int in_rate)
{
	if (in_rate == step_rate && drift_ppm == step_ppm) return;
	step_rate = in_rate;
	step_ppm = drift_ppm;
	/* step = in_rate / out_rate * (1 + ppm / 1e6), in 32.32 */
	uint64_t base = ((uint64_t)in_rate << 32) / (uint32_t)out_rate;
	int64_t corr = (int64_t)(base >> 12) * drift_ppm / 1000000 * 4096;
	step = (uint64_t)((int64_t)base + corr);
}

void abuf_push(const int16_t *l, const int16_t *r, int n, int in_rate)
{
	if (n <= 0 || in_rate <= 0 || !ring) return;

	/* Drift control: keep the buffer around the target fill level.
	 * Heavily smoothed so block-wise consumers (big bursty pulls) average out. */
	uint32_t fill = wpos - rpos;
	fill_avg_q8 += (((int64_t)fill << 8) - fill_avg_q8) / 256;
	/* full correction when 25% off target */
	int64_t err_ppm = ((fill_avg_q8 >> 8) - (int64_t)target) * MAX_PPM * 4 / (int64_t)target;
	if (err_ppm > MAX_PPM) err_ppm = MAX_PPM;
	if (err_ppm < -MAX_PPM) err_ppm = -MAX_PPM;
	drift_ppm = (int32_t)err_ppm;            /* buffer too full -> consume input faster */
	update_step(in_rate);

	for (int i = 0; i < n; i++) {
		int cl = l[i], cr = r[i];
		/* emit outputs while the read position is between prev and current sample */
		uint64_t pos = frac;
		while (pos < ((uint64_t)1 << 32)) {
			int32_t t = (int32_t)(pos >> 17);  /* 0..32767; keeps the product within 32 bits */
			int ol = prev_l + (((cl - prev_l) * t) >> 15);
			int orr = prev_r + (((cr - prev_r) * t) >> 15);
			put_frame((int16_t)ol, (int16_t)orr);
			pos += step;
		}
		frac = pos - ((uint64_t)1 << 32);
		prev_l = (int16_t)cl;
		prev_r = (int16_t)cr;
	}
}

static inline int16_t scale(int16_t s, int vol)
{
	if (vol == 256) return s;
	int v = (s * vol) >> 8;
	if (v > 32767) v = 32767;
	if (v < -32768) v = -32768;
	return (int16_t)v;
}

int abuf_pull(int16_t *out, int frames)
{
	if (!ring) {
		memset(out, 0, (size_t)frames * 4);
		return 0;
	}
	uint32_t r = rpos;
	uint32_t avail = wpos - r;

	if (!primed) {
		if (avail >= target) {
			primed = 1;
			fade_in = FADE_FRAMES;
		} else {
			memset(out, 0, (size_t)frames * 4);
			return 0;
		}
	}

	int n = (int)avail < frames ? (int)avail : frames;
	int vol = volume;
	uint32_t idx = ridx;
	for (int i = 0; i < n; i++) {
		int v = vol;
		if (fade_in > 0) {
			v = vol * (FADE_FRAMES - fade_in) / FADE_FRAMES;
			fade_in--;
		}
		out[i * 2] = scale(ring[idx * 2], v);
		out[i * 2 + 1] = scale(ring[idx * 2 + 1], v);
		if (++idx == ring_frames) idx = 0;
	}
	ridx = idx;
	rpos = r + (uint32_t)n;

	if (n < frames) {
		/* underrun: fade out the tail instead of cutting mid-waveform */
		int f = n < FADE_FRAMES ? n : FADE_FRAMES;
		for (int i = 0; i < f; i++) {
			int k = n - f + i;
			out[k * 2] = (int16_t)(out[k * 2] * (f - i) / f);
			out[k * 2 + 1] = (int16_t)(out[k * 2 + 1] * (f - i) / f);
		}
		memset(out + n * 2, 0, (size_t)(frames - n) * 4);
		primed = 0;
		underruns++;
	}
	return n;
}

void abuf_get_stats(abuf_stats_t *s)
{
	s->fill = wpos - rpos;
	s->target = target;
	s->underruns = underruns;
	s->overflows = overflows;
	s->drift_ppm = drift_ppm;
}
