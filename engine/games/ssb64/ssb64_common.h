// ssb64_common.h — base types and macros for the SSB64 game module and importer.
// Mirrors the decomp's include/ssb_types.h, include/macros.h and PR/ultratypes.h, minus
// IDO workarounds (macros.h there defines __attribute__(x) away).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "gen/ssb64_data.h"
#include "ssb64_be.h"
#include "ssb64_rom.h"

// --- ultratypes (u32/s32 are `long` on IDO; 32-bit here) ---
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef float f32;
typedef double f64;

typedef s8 sb8;
typedef s16 sb16;
typedef s32 sb32;
typedef u8 ub8;
typedef u16 ub16;
typedef u32 ub32;

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

// --- ssb_types.h ---
typedef f32 Mtx44f[4][4];
typedef struct Vec3h { s16 x, y, z; } Vec3h;
typedef struct Vec3i { s32 x, y, z; } Vec3i;
typedef struct Vec3f { f32 x, y, z; } Vec3f;
typedef struct Vec2b { s8 x, y; } Vec2b;
typedef struct Vec2f { f32 x, y; } Vec2f;
typedef struct Vec2h { s16 x, y; } Vec2h;
typedef struct Vec2i { s32 x, y; } Vec2i;
typedef struct SYColorRGB { u8 r, g, b; } SYColorRGB;
typedef struct SYColorRGBA { u8 r, g, b, a; } SYColorRGBA;

// --- macros.h ---
#define F32_MAX 3.40282346639e+38F
#define F32_MIN (-F32_MAX)
#define QUART_PI32 0.7853982F
#define HALF_PI32 1.5707964F
#define PI32 3.1415927F
#define DOUBLE_PI32 6.2831855F
#define PI64 3.14159265358979323846
#define DTOR64 (PI64 / 180)
#define RTOD64 (180 / PI64)
#define DTOR32 ((float)DTOR64)
#define RTOD32 ((float)RTOD64)
#define F_CST_DTOR32(x) ((float)((x) * DTOR32))
#define F_CLC_DTOR32(x) ((float)(((x) * PI32) / 180.0F))
#define F_CST_RTOD32(x) ((float)((x) * RTOD32))
#define F_CLC_RTOD32(x) ((float)(((x) / PI32) * 180.0F))
#define I_CST_DTOR32(x) ((int)((x) * DTOR32))
#define I_CLC_DTOR32(x) ((int)(((x) * PI32) / 180.0F))
#define I_CST_RTOD32(x) ((int)((x) * RTOD32))
#define I_CLC_RTOD32(x) ((int)(((x) / PI32) * 180.0F))
#define F_PCT_TO_DEC(x) ((float)((x) * 0.01F))
#define I_CONTROLLER_RANGE_MAX 80
#define F_CONTROLLER_RANGE_MAX ((float)I_CONTROLLER_RANGE_MAX)
#define TAKE_MAX(a, b) if ((a) < (b)) (a) = (b)
#define TAKE_MIN(a, b) if ((a) > (b)) (a) = (b)
#define GC_BITFIELD(n) (1 << (n))
#define GC_BITMASK(len) (GC_BITFIELD(len) - 1)
#define GC_FIELDMASK(start, len) (GC_BITMASK(len) << (start))
#define UPDATE_INTERVAL (60)
#define TIME_SEC (UPDATE_INTERVAL * 1)
#define DISTANCE(a, b) (((a) < (b)) ? -((a) - (b)) : ((a) - (b)))
#define U8_MAX 0xFF
#define U16_MAX 0xFFFF
#define S16_MAX 0x7FFF
#define U32_MAX 0xFFFFFFFF
#define ARRAY_COUNT(arr) (s32)(sizeof(arr) / sizeof(arr[0]))
#ifndef ALIGN
#define ALIGN(x, align) (((x) + ((align) - 1)) & ~((align) - 1))
#endif
#define SQUARE(x) ((x) * (x))
#define CUBE(x) ((x) * (x) * (x))
#define ABS(x) ((x) < 0 ? -(x) : (x))
#define ABSF(x) ((x) < 0.0F ? -(x) : (x))

// Data pointer: a host pointer into the ROM-data arena (read-only game data). Read through
// the accessors in gen/ssb64_data.h.
typedef const u8 *DataPtr;
static inline DataPtr ssb64_data(vaddr32 v) { return ssb64_ptr(v); }
