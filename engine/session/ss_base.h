// ss_base.h — types and byte helpers for engine/session (FRONTEND §3.1).
//
// The session layer sits above the World and never includes engine/core: it talks to the sim only
// through SessionSimIface (session.h). These typedefs match sm_types.h exactly, and C11 allows an
// identical typedef to be repeated, so a translation unit may include both.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// As sm_types.h: C++ spells C11's _Static_assert static_assert (clang++ takes both, g++ only the latter).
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

#define SS_TICK_NONE 0xFFFFFFFFFFFFFFFFull

// Wire and file bytes are explicit little-endian, byte by byte, so nothing depends on host order or
// struct padding: a browser records and a desktop replays, a Windows peer talks to a Mac.
static inline void ss_w16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static inline void ss_w32(u8 *p, u32 v) { for (int i = 0; i < 4; ++i) p[i] = (u8)(v >> (8 * i)); }
static inline void ss_w64(u8 *p, u64 v) { for (int i = 0; i < 8; ++i) p[i] = (u8)(v >> (8 * i)); }
static inline u16 ss_r16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static inline u32 ss_r32(const u8 *p) { u32 v = 0; for (int i = 0; i < 4; ++i) v |= (u32)p[i] << (8 * i); return v; }
static inline u64 ss_r64(const u8 *p) { u64 v = 0; for (int i = 0; i < 8; ++i) v |= (u64)p[i] << (8 * i); return v; }

// FNV-1a 64. The default state checksum (slosh snapshot.c) and the asset content hash.
#define SS_FNV_BASIS 14695981039346656037ULL
static inline u64 ss_fnv1a(u64 h, const void *data, size_t n) {
    const u8 *p = (const u8 *)data;
    for (size_t i = 0; i < n; ++i) h = (h ^ (u64)p[i]) * 1099511628211ULL;
    return h;
}
