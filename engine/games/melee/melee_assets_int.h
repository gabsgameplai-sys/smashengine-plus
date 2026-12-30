// melee_assets_int.h — what the catalogue's parts share (melee_assets.c: stages, items, menus, the cache; melee_assets_fx.c:
// the effects). Internal to the catalogue (research/assets.md); not an interface.
#pragma once
#include "melee_assets.h"
#include "melee_dat.h"

static inline bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static inline u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static inline f32 RF(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_f32(data_ptr(a, v)) : 0.0F; }
static inline bool ptr_ok(const DataArena *a, DataAddr v) { return v && in_arena(a, v, 4); }

// HSD_Joint: +4 flags, +8 child, +C next, +10 DObj (or, with JOBJ_PTCL, the particle list). Depth-first, as hsd_model_open
// numbers joints.
#define JOBJ_INSTANCE 0x1000u
#define JOBJ_PTCL 0x20u
typedef struct TreeCount { u32 joints, dobjs; u32 *jd; u32 cap; } TreeCount;   // jd: DObjs per joint (optional)

// The catalogue being built.
typedef struct Build {
    MeleeAssetCat *c;
    u32 cap;
    char (*files)[32];
    u32 nfiles, cfiles;
    const char *roles_dir;
    struct { u32 kind; char name[40], comment[80]; } *kinds;   // items.roles
    u32 nkinds;
} Build;

void masset_dat_free(MeleeDat *d);
bool masset_load_dat(DataArena *a, const char *file, MeleeDat *d);   // the archive into a fresh arena (data_arena_free it after)
// masset_load_dat and the length of an effect bank's EF_EffectDesc table (melee_dat_eftable_count)
bool masset_load_eftable(DataArena *a, const char *file, MeleeDat *d, u32 *ndesc);
void masset_tree_walk(const DataArena *a, DataAddr j, TreeCount *t, int depth);
void masset_trim(char *s);
int masset_fields(char *line, char **f, int max);   // "a | b | c" into at most max fields, in place
MeleeAsset *masset_push(Build *b);
bool masset_has_file(const Build *b, const char *name);
// The effects (melee_assets_fx.c): every bank's model effects and particle generators, the stages' own generators, grouped
// by what spawns them. Runs after the stages (it names the stage pieces whose animations fire a generator).
void masset_index_effects(Build *b);
