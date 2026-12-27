// brawl_pikmin_int.h — what brawl_art_pikmin.c shares with brawl_art_pikmin_kin.c (the kinetic types) and brawl_ft_olimar.c. Not for anything else.
#pragma once
#include <string.h>

#include "brawl_article_int.h"

// The weapon's constants (wnPikminPikminParamAccesser): IC-Basic 4000..4036 / 4038..4064 floats, 24000..24007 / 24009 / 24010 ints
f32 brawl_pk_f(const BrawlArticleDef *d, s32 id);
s32 brawl_pk_i(const BrawlArticleDef *d, s32 id);

#define LAI(x, n) ((x)->la_int[n])
#define LAF(x, n) ((x)->la_float[n])
static inline bool pk_la_bit(const BrawlArtExt *x, int n) { return (x->la_bit >> n) & 1u; }
static inline void pk_la_set(BrawlArtExt *x, int n, bool v) { x->la_bit = v ? x->la_bit | (1u << n) : x->la_bit & ~(1u << n); }
static inline bool pk_ra_bit(const BrawlArtExt *x, int n) { return (x->ra_bit >> n) & 1u; }
static inline void pk_ra_set(BrawlArtExt *x, int n, bool v) { x->ra_bit = v ? x->ra_bit | (1u << n) : x->ra_bit & ~(1u << n); }

// The kinetic types 32..57 (brawl_art_pikmin_kin.c): setting one up, and one frame of the main energy
void brawl_pk_kin_setup(World *w, Entity *a, s32 type);
void brawl_pk_kin_update(World *w, Entity *a);
// The sum of the enabled energies' speeds (Kinetic.getSumSpeed)
void brawl_pk_sum_speed(const BrawlArtExt *x, f32 out[2]);
