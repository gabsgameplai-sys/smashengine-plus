// progset.h — a game's program set: every model-pass program (and the draw states it is drawn in) the game's fighters, costumes,
// stages, items and effects need, as mesh.h records with who needs them (docs/sdl_gpu_port.md "The shader job";
// research/perf/shader_bg.md). Platform-independent: made from the game files once and kept in the import cache, then read by the
// shader job (shaderjob.h), which builds them ahead on each machine.
//
// Two entries a game (game "gpu", kind "progset", keyed by the game image's fingerprint and the record's version):
//   <game>.scan  portraitbake --progset: every fighter x costume and every stage of the content, loaded one by one;
//   <game>.run   what the app's uploads met that the scan didn't (items, effects, articles a match loads, the select screen's).
// The records' owners order the shader job (most likely needed first): the classes below, lowest first.
#pragma once
#include <stdbool.h>

#include "mesh.h"
#include "sm_types.h"

enum {
    PS_SHARED,     // needed by every match of the game whoever plays (effects, items, HUD models met at run time)
    PS_FIGHTER0,   // a fighter's default costume (costume 0)
    PS_STAGE1,     // a stage the game's competitive play uses (progset_stage_class)
    PS_FIGHTER,    // another costume
    PS_STAGE,      // any other stage
    PS_CLASSES
};

// The observer's tag (mesh_programs_tag): who the next uploads are for. 0: nobody said (PS_SHARED of no game).
#define PS_TAG(game, cls, kind, costume) \
    (0x80000000u | ((u32)((game) & 7) << 28) | ((u32)((cls) & 15) << 24) | ((u32)((kind) & 0xFFF) << 12) | (u32)((costume) & 0xFFF))
static inline s32 ps_tag_game(u32 t) { return t ? (s32)((t >> 28) & 7) : -1; }
static inline s32 ps_tag_cls(u32 t) { return t ? (s32)((t >> 24) & 15) : PS_SHARED; }
static inline s32 ps_tag_kind(u32 t) { return (s32)((t >> 12) & 0xFFF); }
static inline s32 ps_tag_costume(u32 t) { return (s32)(t & 0xFFF); }
static inline s32 ps_fighter_cls(s32 costume) { return costume == 0 ? PS_FIGHTER0 : PS_FIGHTER; }

typedef struct ProgsetEnt {
    MeshProgRec rec;
    u64 h;          // mesh_progrec_hash
    u64 kh;         // mesh_progrec_key_hash (the program's)
    u8 cls;
    s16 kind, costume;   // the fighter's (kind, costume), the stage's content index (kind; costume -1), -1 none
} ProgsetEnt;

typedef struct Progset {
    s32 game;
    ProgsetEnt *e;
    u32 n, cap;
    u32 *ix;         // open addressing over e by h (ix entries are index + 1; 0 empty)
    u32 ixcap;
    bool dirty;
} Progset;

void progset_init(Progset *s, s32 game);
void progset_free(Progset *s);
// Add a record (deduplicated by its hash; a record met again by a likelier owner moves to that owner). True when new.
bool progset_add(Progset *s, const MeshProgRec *r, s32 cls, s32 kind, s32 costume);
bool progset_has(const Progset *s, const MeshProgRec *r);
// The cache entry: which "scan" or "run" (game -1: "shared.run", the records no game claimed). load replaces s's contents (false: none, or another image's); save writes if dirty.
bool progset_load(Progset *s, const char *which);
bool progset_save(Progset *s, const char *which);
bool progset_have(s32 game, const char *which);   // the entry is there (not read)
u32 progset_programs(const Progset *s);   // distinct programs (keys) in it
// A content stage's class: PS_STAGE1 for the game's competitive set (a short list of names in progset.c), else PS_STAGE.
s32 progset_stage_class(s32 game, const char *stage_name);
