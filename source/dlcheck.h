/* Checks that a recorded GX display list is well formed. */
#ifndef DLCHECK_H
#define DLCHECK_H

/* vertex_size is the size of every vertex in the list. Returns -1 if every
 * command is whole and recognised, else the offset of the first bad one.
 * wild counts vertices whose position (three big-endian floats at the start)
 * is not a number or absurdly far away. */
int dlcheck(const unsigned char *list, int len, int vertex_size, unsigned *wild);

#endif
