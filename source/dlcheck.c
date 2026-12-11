#include "dlcheck.h"

int dlcheck(const unsigned char *p, int len, int vertex_size)
{
	int at = 0;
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
		at += size;
	}
	return -1;
}
