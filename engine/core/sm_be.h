// sm_be.h — big-endian reads/writes of game data kept in its original byte order (importers).
#pragma once
#include <stdint.h>
#include <string.h>

static inline uint32_t be_u32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static inline uint16_t be_u16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint8_t  be_u8(const uint8_t *p)  { return p[0]; }
static inline int32_t  be_s32(const uint8_t *p) { return (int32_t)be_u32(p); }
static inline int16_t  be_s16(const uint8_t *p) { return (int16_t)be_u16(p); }
static inline int8_t   be_s8(const uint8_t *p)  { return (int8_t)p[0]; }
static inline float    be_f32(const uint8_t *p) { uint32_t u = be_u32(p); float f; memcpy(&f, &u, 4); return f; }

static inline void be_w32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static inline void be_w16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
