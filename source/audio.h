/* Speaker output (AI DMA) and a tap of what is being played, for the visualizers. */
#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

#define AUDIO_RATE 48000

void audio_init(void);
void audio_shutdown(void);
/* BT thread */
void audio_stream_start(void);
void audio_stream_stop(void);
void audio_push(const int16_t *l, const int16_t *r, int n, int rate);
/* main thread */
void audio_set_volume(int percent);
/* Bass and treble in dB (-9..9), and loudness on/off. Cheap when nothing changed. */
void audio_set_eq(int bass_db, int treble_db, int loudness, int volume_percent);
/* The n most recently audible mono samples (before the volume control). */
void audio_tap(int16_t *out, int n);

#endif
