/* Just enough of GX to run the visualizers on a PC and record their vertices. */
#ifndef STUB_GCCORE_H
#define STUB_GCCORE_H
#include <stdint.h>
typedef struct { int unused; } GXTexObj;
typedef float Mtx[3][4];
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef float f32;
typedef struct { float x, y, z; } guVector;
#define GX_QUADS 0
#define GX_TRIANGLESTRIP 1
#define GX_LINES 2
#define GX_LINESTRIP 3
#define GX_VTXFMT0 0
void GX_Begin(u8 type, u8 fmt, u16 count);
void GX_End(void);
void GX_Position3f32(float x, float y, float z);
static inline void GX_Color1u32(u32 c) { (void)c; }
static inline void GX_TexCoord2f32(float u, float v) { (void)u; (void)v; }
#endif
