#include "visuals.h"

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
	{ "Tape Deck",     draw_tape_deck },
	{ "Album Art",     draw_album_art },
	{ "Album Spin",    draw_album_spin },
};
const int visual_count = sizeof(visuals) / sizeof(visuals[0]);
