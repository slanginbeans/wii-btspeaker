#include "visuals.h"

const theme_t themes[] = {
	{ "Classic", 0x000000FF, 0x06140AFF, 0x10A030FF, 0xB8FF40FF, 0xFFE040FF },
	{ "Neon",    0x07021AFF, 0x1A0630FF, 0x2060FFFF, 0xFF30C0FF, 0x40FFF0FF },
	{ "Fire",    0x0A0200FF, 0x1E0800FF, 0xC01808FF, 0xFFC020FF, 0xFFF4C0FF },
	{ "Ice",     0x01060FFF, 0x082038FF, 0x1868B0FF, 0xA0F0FFFF, 0xFFFFFFFF },
};
const int theme_count = sizeof(themes) / sizeof(themes[0]);

const visual_t visuals[] = {
	{ "Oscilloscope",  draw_waveform },
	{ "Spectrum Bars", draw_spectrum },
	{ "Radial Burst",  draw_radial },
	{ "Liquid Orb",    draw_blob },
	{ "Terrain",       draw_terrain },
	{ "Tunnel",        draw_tunnel },
	{ "Particle Storm", draw_particles },
	{ "Ribbons",       draw_ribbons },
	{ "Starfield Warp", draw_starfield },
	{ "Synthwave Drive", draw_synthwave },
	{ "Kaleidoscope",  draw_kaleidoscope },
	{ "Dancer",        draw_dancer },
	{ "Tape Deck",     draw_tape_deck },
};
const int visual_count = sizeof(visuals) / sizeof(visuals[0]);
