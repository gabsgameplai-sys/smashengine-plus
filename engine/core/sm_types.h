// sm_types.h — basic types and small math for the shared core (ARCHITECTURE §2).
// Sim math is f32 under -ffp-contract=off; no libm in sim paths (DESIGN §2).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The shared headers assert their layouts with C11's _Static_assert; C++ (the app's .cpp files) spells it
// static_assert. clang++ takes both, g++ only the latter.
#if defined(__cplusplus) && !defined(_Static_assert)
#define _Static_assert static_assert
#endif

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

typedef struct Vec2 { f32 x, y; } Vec2;
typedef struct Vec3 { f32 x, y, z; } Vec3;

static inline Vec3 v3(f32 x, f32 y, f32 z) { Vec3 r = { x, y, z }; return r; }
static inline Vec3 v3_add(Vec3 a, Vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline Vec3 v3_sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline f32 sm_absf(f32 x) { return x < 0.0F ? -x : x; }
static inline f32 sm_sqrtf(f32 x) { return __builtin_sqrtf(x); } // IEEE, correctly rounded

#define SM_ARRAY_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
