#include <math.h>

#include "eq.h"

#define Q          28            /* coefficient precision, bits */
#define BASS_HZ    120.0f
#define TREBLE_HZ  6000.0f
#define RATES      2             /* 44100 and 48000 */

typedef struct { int32_t b0, b1, b2, a1, a2; } biquad_t;
typedef struct { biquad_t stage[2]; int32_t pregain; } filter_t;   /* pregain: 14 bit fraction */
typedef struct { int32_t x1, x2, y1, y2; } memory_t;

/* the main thread fills the buffer not in use, then switches to it */
static filter_t sets[2][RATES];
static volatile int active;
static volatile int flat = 1;
static memory_t memory[2][2];    /* [channel][stage] */

static biquad_t identity(void) { return (biquad_t){ 1 << Q, 0, 0, 0, 0 }; }

static int32_t fixed(double v) { return (int32_t)floor(v * (1 << Q) + 0.5); }

/* RBJ shelving filters, slope 1. low: boost below hz, else above. */
static biquad_t shelf(int low, float hz, float db, int rate)
{
	if (db > -0.05f && db < 0.05f) return identity();
	double A = pow(10.0, db / 40.0), w = 2 * 3.14159265358979 * hz / rate;
	double cs = cos(w), sn = sin(w), alpha = sn / 2 * sqrt(2.0), k = 2 * sqrt(A) * alpha;
	double b0, b1, b2, a0, a1, a2;
	if (low) {
		b0 = A * ((A + 1) - (A - 1) * cs + k);
		b1 = 2 * A * ((A - 1) - (A + 1) * cs);
		b2 = A * ((A + 1) - (A - 1) * cs - k);
		a0 = (A + 1) + (A - 1) * cs + k;
		a1 = -2 * ((A - 1) + (A + 1) * cs);
		a2 = (A + 1) + (A - 1) * cs - k;
	} else {
		b0 = A * ((A + 1) + (A - 1) * cs + k);
		b1 = -2 * A * ((A - 1) + (A + 1) * cs);
		b2 = A * ((A + 1) + (A - 1) * cs - k);
		a0 = (A + 1) - (A - 1) * cs + k;
		a1 = 2 * ((A - 1) - (A + 1) * cs);
		a2 = (A + 1) - (A - 1) * cs - k;
	}
	return (biquad_t){ fixed(b0 / a0), fixed(b1 / a0), fixed(b2 / a0), fixed(a1 / a0), fixed(a2 / a0) };
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void eq_set(int bass_db, int treble_db, int loudness, int volume_percent)
{
	/* quieter listening lifts the extremes more, as ears are less sensitive there */
	float quiet = 1 - clampf(volume_percent / 100.0f, 0, 1);
	float bass = clampf(bass_db + (loudness ? 6 * quiet : 0), -12, 12);
	float treble = clampf(treble_db + (loudness ? 3 * quiet : 0), -12, 12);
	/* leave room for the boost so it does not clip */
	float boost = bass > treble ? bass : treble;
	float pregain = boost > 0 ? powf(10, -boost * 0.5f / 20) : 1;

	int spare = !active;
	static const int rates[RATES] = { 44100, 48000 };
	for (int r = 0; r < RATES; r++) {
		sets[spare][r].stage[0] = shelf(1, BASS_HZ, bass, rates[r]);
		sets[spare][r].stage[1] = shelf(0, TREBLE_HZ, treble, rates[r]);
		sets[spare][r].pregain = (int32_t)(pregain * (1 << 14));
	}
	flat = bass > -0.05f && bass < 0.05f && treble > -0.05f && treble < 0.05f;
	active = spare;
}

int eq_flat(void) { return flat; }

static int32_t clip(int64_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int32_t)v; }

static int32_t run(const biquad_t *c, memory_t *m, int32_t x)
{
	int64_t acc = (int64_t)c->b0 * x + (int64_t)c->b1 * m->x1 + (int64_t)c->b2 * m->x2
	            - (int64_t)c->a1 * m->y1 - (int64_t)c->a2 * m->y2;
	int32_t y = clip((acc + (1 << (Q - 1))) >> Q);
	m->x2 = m->x1; m->x1 = x;
	m->y2 = m->y1; m->y1 = y;
	return y;
}

void eq_process(int16_t *l, int16_t *r, int n, int rate)
{
	if (flat) return;
	const filter_t *f = &sets[active][rate == 48000 ? 1 : 0];
	int16_t *chan[2] = { l, r };
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < n; i++) {
			int32_t x = (int32_t)(((int64_t)chan[c][i] * f->pregain) >> 14);
			x = run(&f->stage[0], &memory[c][0], x);
			x = run(&f->stage[1], &memory[c][1], x);
			chan[c][i] = (int16_t)x;
		}
}
