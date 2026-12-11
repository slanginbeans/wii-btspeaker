/*
 * audio_buf.h - resampling ring buffer between the Bluetooth decoder and the
 * audio output.
 *
 * One producer (decoder thread) and one consumer (audio DMA interrupt or a
 * block-based mixer). The producer resamples incoming audio to the output
 * rate and gently adjusts the ratio to follow clock drift between the phone
 * and the Wii. Integer only: safe in interrupt context and on CPUs without
 * an FPU (Nintendont's ARM kernel).
 */
#ifndef AUDIO_BUF_H
#define AUDIO_BUF_H

#include <stdint.h>

typedef struct {
	uint32_t fill;          /* buffered frames */
	uint32_t target;        /* prebuffer target in frames */
	uint32_t underruns;
	uint32_t overflows;     /* dropped frames */
	int32_t drift_ppm;      /* current drift correction in parts per million */
} abuf_stats_t;

/* storage: ring_frames * 2 int16 (interleaved L/R), any size.
 * target_frames: how much to buffer before playing (also the level the
 * drift controller holds). */
void abuf_init(int16_t *storage, uint32_t ring_frames, int out_rate, uint32_t target_frames);
/* Change the buffering target (clamped to abuf_max_target()). */
void abuf_set_target(uint32_t frames);
uint32_t abuf_max_target(void);
/* Producer: called when a new stream starts (resets resampler state). */
void abuf_stream_start(void);
/* Producer: n frames per channel at in_rate Hz. */
void abuf_push(const int16_t *l, const int16_t *r, int n, int in_rate);
/* Consumer: fills 'frames' interleaved stereo frames (L,R). Silence on underrun.
 * Returns number of frames that came from real audio. */
int abuf_pull(int16_t *out, int frames);
/* Output volume, 0..512 (256 = unity). */
void abuf_set_volume(int vol);
void abuf_get_stats(abuf_stats_t *s);
int abuf_out_rate(void);

#endif
