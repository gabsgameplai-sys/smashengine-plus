// nightvoid.h — the night victory screen's VOID variation (NV_VOID; nightex.h; the plan: research/ui/night_variations.md item 5): a stationary
// camera at the stage's middle, a bit in front, turned toward one edge, so what lies past the edge is black: the match's windows replayed (from
// the match log, nightrec.h) on the stage WITHOUT its background parts (models.h "The stage split"). Which parts are background: the game's own
// background passes, then a per-stage override table (<night pack>/victory/night/void_stages.toml, "[<game>:<stage>]" with `stage = ids` and
// `bg = ids` lines: part ids as the studio's picker lists them) that the studio's picker edits. Presentation only.
#pragma once
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NvVoidConfig {
    s32 edge;      // 0 the edge the fighters are nearer to, 1 left, 2 right
    f32 yaw;       // degrees, from straight at the stage's front round toward the edge
    f32 tilt;      // degrees, + looks up
    f32 front;     // the eye's distance in front of the stage's plane, in stage half widths
    f32 height;    // the eye above the fighters' middle, in canonical units
    f32 fovy;      // degrees
    s32 show;      // NV_VOID_SHOW_*: the studio's views for choosing parts
    u32 solo;      // SOLO: the part id on show
} NvVoidConfig;
enum { NV_VOID_VOID, NV_VOID_WITH_BG, NV_VOID_BG_ONLY, NV_VOID_SOLO, NV_VOID_SHOWS };

NvVoidConfig *nightvoid_config(void);
void nightvoid_defaults(NvVoidConfig *c);

// The picker (the studio): the stage's key ("melee:<name>"; "" until a void frame has drawn), and its parts as the last void frames saw them.
typedef struct NvVoidPart { u32 id; u8 pass, bg_auto, bg; s8 forced; } NvVoidPart;   // forced: -1 none, 0 stage, 1 background (the table's)
const char *nightvoid_stage(void);
s32 nightvoid_parts(NvVoidPart *out, s32 cap);
// Force part `id` (to the stage: want 0, to the background: 1; -1: back to the game's own class). The table is written by nightvoid_save.
void nightvoid_force(u32 id, s32 want);
void nightvoid_save(void);
// The split the void draws with for stage `key` (models_stage_key) and half width hw: the stage without its background (MODELS_SPLIT_STAGE), the
// table's overrides in (the lists stay the void's). Other views of the stage alone (the flat view, nightflat.c) use it.
void nightvoid_stage_split(const char *key, f32 hw, ModelsSplit *out);

#ifdef __cplusplus
}
#endif
