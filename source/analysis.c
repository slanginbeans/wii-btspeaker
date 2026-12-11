#include <math.h>
#include <string.h>

#include "analysis.h"

#define PI 3.14159265f

static float window[AN_SAMPLES];
static float tw_cos[AN_SAMPLES / 2], tw_sin[AN_SAMPLES / 2];

void tuning_defaults(tuning_t *t)
{
	t->overall = t->bass = t->mid = t->treble = t->beat = t->speed = 100;
}

void analysis_init(analysis_t *a)
{
	memset(a, 0, sizeof(*a));
	for (int i = 0; i < AN_SAMPLES; i++)
		window[i] = 0.5f - 0.5f * cosf(2 * PI * i / (AN_SAMPLES - 1));
	for (int i = 0; i < AN_SAMPLES / 2; i++) {
		tw_cos[i] = cosf(-2 * PI * i / AN_SAMPLES);
		tw_sin[i] = sinf(-2 * PI * i / AN_SAMPLES);
	}
}

/* in-place radix-2 FFT */
static void fft(float *re, float *im)
{
	for (int i = 1, j = 0; i < AN_SAMPLES; i++) {
		int bit = AN_SAMPLES >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (int len = 2; len <= AN_SAMPLES; len <<= 1) {
		int step = AN_SAMPLES / len;
		for (int i = 0; i < AN_SAMPLES; i += len)
			for (int k = 0; k < len / 2; k++) {
				float c = tw_cos[k * step], s = tw_sin[k * step];
				int x = i + k, y = x + len / 2;
				float tr = re[y] * c - im[y] * s, ti = re[y] * s + im[y] * c;
				re[y] = re[x] - tr; im[y] = im[x] - ti;
				re[x] += tr; im[x] += ti;
			}
	}
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void ease(float *v, float target, float dt, float speed)
{
	*v += (target - *v) * (1 - expf(-dt * speed * (target > *v ? 12.0f : 4.0f)));
}

static float average(const float *v, int from, int to)
{
	float s = 0;
	for (int i = from; i < to; i++) s += v[i];
	return s / (to - from);
}

/* percent to decibels */
static float percent_db(int p)
{
	if (p < 50) p = 50;
	if (p > 200) p = 200;
	return 20 * log10f(p / 100.0f);
}

void analysis_update(analysis_t *a, const int16_t *samples, int rate, float dt, const tuning_t *tune)
{
	tuning_t plain;
	if (!tune) {
		tuning_defaults(&plain);
		tune = &plain;
	}
	float speed = tune->speed < 50 ? 0.5f : tune->speed > 200 ? 2.0f : tune->speed / 100.0f;
	float beat = tune->beat < 50 ? 0.5f : tune->beat > 200 ? 2.0f : tune->beat / 100.0f;
	float overall_db = percent_db(tune->overall);
	float group_db[3] = { percent_db(tune->bass), percent_db(tune->mid), percent_db(tune->treble) };

	static float re[AN_SAMPLES], im[AN_SAMPLES];
	float energy = 0;
	for (int i = 0; i < AN_SAMPLES; i++) {
		float s = samples[i] / 32768.0f;
		energy += s * s;
		re[i] = s * window[i];
		im[i] = 0;
	}
	fft(re, im);

	/* 32 bands, logarithmic from 40 Hz to 16 kHz, each at least one bin wide */
	float lo_hz = 40, ratio = powf(16000 / lo_hz, 1.0f / AN_BANDS);
	float hz = lo_hz, bin_hz = (float)rate / AN_SAMPLES;
	int from = (int)(lo_hz / bin_hz);
	if (from < 1) from = 1;
	for (int b = 0; b < AN_BANDS; b++) {
		hz *= ratio;
		int to = (int)(hz / bin_hz);
		if (to <= from) to = from + 1;
		if (to > AN_SAMPLES / 2) to = AN_SAMPLES / 2;
		float m = 0;
		for (int i = from; i < to; i++) {
			float p = re[i] * re[i] + im[i] * im[i];
			if (p > m) m = p;
		}
		from = to < AN_SAMPLES / 2 ? to : AN_SAMPLES / 2 - 1;

		/* dB relative to a full scale sine, with a lift for the quieter highs */
		float db = 10 * log10f(m / (AN_SAMPLES * AN_SAMPLES / 16.0f) + 1e-12f) + b * 0.45f;
		db += overall_db + group_db[b < 7 ? 0 : b < 21 ? 1 : 2];
		float v = clamp01((db + 55) / 50);
		/* fast attack, slower release, independent of frame rate */
		float k = 1 - expf(-dt * (v > a->bands[b] ? 35.0f : 9.0f) * speed);
		a->bands[b] += (v - a->bands[b]) * k;
		a->peaks[b] -= dt * 0.45f;
		if (a->bands[b] > a->peaks[b]) a->peaks[b] = a->bands[b];
		if (a->peaks[b] < 0) a->peaks[b] = 0;
	}

	a->bass = average(a->bands, 0, 7);
	a->mid = average(a->bands, 7, 21);
	a->treble = average(a->bands, 21, AN_BANDS);
	a->level = clamp01(sqrtf(energy / AN_SAMPLES) * 3);

	/* beat: bass clearly above its own recent average */
	a->since_beat += dt;
	a->onset = a->bass > a->bass_avg * (1 + 0.18f / beat) + 0.03f / beat && a->bass > a->bass_prev + 0.02f / beat &&
		a->bass > 0.25f / beat && a->since_beat > 0.22f;
	a->bass_prev = a->bass;
	a->bass_avg += (a->bass - a->bass_avg) * (1 - expf(-dt * 3));
	a->beat *= expf(-dt * 6);
	if (a->onset) {
		a->beat = 1;
		a->since_beat = 0;
	}

	for (int b = 0; b < AN_BANDS; b++) ease(&a->soft_bands[b], a->bands[b], dt, speed);
	ease(&a->soft_bass, a->bass, dt, speed);
	ease(&a->soft_mid, a->mid, dt, speed);
	ease(&a->soft_treble, a->treble, dt, speed);
	ease(&a->soft_level, a->level, dt, speed);
	ease(&a->soft_beat, a->beat, dt, speed);

	/* oscilloscope: start at a rising zero crossing so the wave holds still */
	int start = 0;
	for (int i = 1; i < AN_SAMPLES / 2; i++)
		if (samples[i - 1] < 0 && samples[i] >= 0) { start = i; break; }
	for (int i = 0; i < AN_WAVE; i++)
		a->wave[i] = samples[start + i * 2] / 32768.0f;
}
