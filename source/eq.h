/*
 * Bass, treble and loudness for the audio on its way to the speakers.
 * Integer filters only: they run on the Bluetooth thread, and nothing there
 * should touch the floating point unit. Plain C, tested on PC.
 */
#ifndef EQ_H
#define EQ_H

#include <stdint.h>

#define EQ_RANGE 9      /* bass and treble run from -9 to +9 dB */

/* Main thread. Loudness lifts bass and treble more at lower volumes. */
void eq_set(int bass_db, int treble_db, int loudness, int volume_percent);
/* Nothing to do: the sound passes through untouched. */
int  eq_flat(void);
/* Bluetooth thread. Filters n stereo samples in place. */
void eq_process(int16_t *l, int16_t *r, int n, int rate);

#endif
