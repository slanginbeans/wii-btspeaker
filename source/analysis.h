/* Turns audio samples into the numbers the visualizers draw. Plain C, tested on PC. */
#ifndef ANALYSIS_H
#define ANALYSIS_H

#include <stdint.h>

#define AN_SAMPLES 1024
#define AN_BANDS   32
#define AN_WAVE    256

/* How strongly the visuals respond, in percent (50..200, 100 = as designed). */
typedef struct {
	int overall;     /* everything */
	int bass, mid, treble;
	int beat;        /* how easily a beat is detected */
	int speed;       /* how fast the bars rise and fall */
} tuning_t;

void tuning_defaults(tuning_t *t);

typedef struct {
	float bands[AN_BANDS];   /* 0..1, log spaced low to high, smoothed */
	float peaks[AN_BANDS];   /* slowly falling maxima */
	float wave[AN_WAVE];     /* -1..1, triggered on a rising zero crossing */
	float bass, mid, treble; /* 0..1 */
	float level;             /* 0..1 overall loudness */
	float beat;              /* jumps to 1 on a bass hit, then decays */
	int   onset;             /* 1 only in the frame a beat starts */
	/* gentler copies for moving geometry, which looks broken if it jumps */
	float soft_bands[AN_BANDS];
	float soft_bass, soft_mid, soft_treble, soft_level, soft_beat;
	/* internal */
	float bass_avg, bass_prev;
	float since_beat;
} analysis_t;

void analysis_init(analysis_t *a);
/* samples: AN_SAMPLES mono samples at 'rate' Hz. dt: seconds since the last call. */
/* tune may be NULL for the defaults. */
void analysis_update(analysis_t *a, const int16_t *samples, int rate, float dt, const tuning_t *tune);

#endif
