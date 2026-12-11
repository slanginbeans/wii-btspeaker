/* Checks that a recorded GX display list is well formed. */
#ifndef DLCHECK_H
#define DLCHECK_H

/* vertex_size is the size of every vertex in the list. Returns -1 if every
 * command is whole and recognised, else the offset of the first bad one. */
int dlcheck(const unsigned char *list, int len, int vertex_size);

#endif
