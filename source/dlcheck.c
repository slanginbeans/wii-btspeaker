#include <string.h>

#include "dlcheck.h"

#define FAR_AWAY 3000.0f        /* well beyond anything on or around the screen */

static int is_wild(const unsigned char *v)
{
	for (int i = 0; i < 3; i++, v += 4) {
		unsigned u = (unsigned)v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3];
		float f;
		memcpy(&f, &u, 4);
		if (!(f > -FAR_AWAY && f < FAR_AWAY)) return 1;
	}
	return 0;
}

int dlcheck(const unsigned char *p, int len, int vertex_size, unsigned *wild)
{
	int at = 0;
	*wild = 0;
	while (at < len) {
		int op = p[at], left = len - at, size;
		if (op == 0x00 || op == 0x48) size = 1;           /* nop, invalidate vertex cache */
		else if (op == 0x08) size = 6;                    /* CP register */
		else if (op == 0x61) size = 5;                    /* BP register */
		else if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) size = 5;
		else if (op == 0x10) {                            /* XF registers */
			if (left < 5) return at;
			size = 5 + 4 * ((p[at + 1] << 8 | p[at + 2]) + 1);
		} else if (op >= 0x80 && op < 0xC0) {             /* primitive */
			if (left < 3) return at;
			size = 3 + (p[at + 1] << 8 | p[at + 2]) * vertex_size;
		} else return at;
		if (size > left) return at;
		if (op >= 0x80)
			for (int v = at + 3; v < at + size; v += vertex_size) *wild += is_wild(p + v);
		at += size;
	}
	return -1;
}
