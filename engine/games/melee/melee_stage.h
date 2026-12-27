// melee_stage.h — Melee stage importer: builds a core Stage (sm_stage.h) from a stage's
// Gr<Xx>.dat map collision (the `coll_data` root, MapCollData; ref: melee src/melee/mp/mplib.c:
// mpLibLoad).
//
// Line indices are the game's own line ids, so a traced `floor_line` compares directly. Melee
// lines are single segments; the line kind comes from the range group it sits in (floor,
// ceiling, right wall, left wall; dynamic lines by their own kind bits). Of the two link sets
// the importer keeps id0 (mpLineGetNext prefers id1 only for enabled lines within 2 units,
// which a static stage never switches on). Vertices are scaled by grGroundParam.y as the game
// does.
#pragma once
#include <stddef.h>

#include "sm_data.h"
#include "sm_stage.h"

// Melee MapLine lo_flags bits (the low byte is the material), kept in StageVertex.game_flags
// (hi_flags, the kind bits, in the low 16 bits, lo_flags in the high 16; ref: melee
// src/melee/mp/forward.h)
#define MELEE_LINE_PLATFORM 0x100u   // LINE_FLAG_PLATFORM: drop-through
#define MELEE_LINE_LEDGE 0x200u      // LINE_FLAG_LEDGE: grabbable
#define MELEE_LINE_DYN_FLOOR 0x400u  // a dynamic line that is a platform floor or nothing (mpJointUpdateDynamics)

// Loads a stage by the name the input scripts use ("last" = Final Destination, "battle",
// "story", "izumi", "pstadium", "oldpupupu"). The disc must be open (melee_open). Returns 0 on
// success, else writes err.
// The blast zones and camera bounds come from the stage's general points (the `map_head` root:
// 0x94 camera centre, 0x95/0x96 camera range, 0x97/0x98 blast range; ref: gr/ground.c
// Ground_801C39C0 / Ground_801C3BB4), in world space: Stage.blast and Stage.camera.
int melee_stage_load(Stage *st, const char *name, char *err, size_t errlen);
// The same, also saying where the stage's moving parts are (melee_ground.h) for match setup, and
// loading the files they need (Pokemon Stadium's forms).
struct MeleeStageSrc;
int melee_stage_load_src(Stage *st, const char *name, struct MeleeStageSrc *src, DataAddr *grparam,
                         char *err, size_t errlen);
// General point 0x94, the camera's centre (Stage_UnkSetVec3TCam_Offset), as a StagePoint of kind
// SM_POINT_OTHER with this game_kind.
#define MELEE_POINT_CAMERA_CENTRE 0x94
// A stage whose rebirth platforms are each player's own point (stage_info.unk8C.b4, set by
// grlast.c and grbattle.c; the others share player 0's point, 16 apart: gm_1601.c:fn_80167638)
// carries a StagePoint of kind SM_POINT_OTHER with this game_kind.
#define MELEE_POINT_REBIRTH_PER_PLAYER 0x100
// The stages melee_stage_load knows, by index into its table (a stable order the frontend's
// stage strip and the render-side importer share): name as above, Gr<Xx>.dat file.
s32 melee_stage_count(void);
const char *melee_stage_name(s32 index);
const char *melee_stage_file(s32 index);
s32 melee_stage_index(const char *name);   // -1 if unknown
s32 melee_stage_stkind(s32 index);         // the stage's StKind (-1 if unknown)
void melee_stage_free(Stage *st);
