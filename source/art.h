/* The current song's album art. */
#ifndef ART_H
#define ART_H

/* Replaces the picture with a JPEG, or removes it when len is 0. Call between
 * frames. Returns 0 if the data could not be decoded. */
int art_set(const unsigned char *jpeg, int len);
int art_ready(void);
/* Draws it as a square in 2D pixel coordinates. */
void art_draw(float x, float y, float size);

#endif
