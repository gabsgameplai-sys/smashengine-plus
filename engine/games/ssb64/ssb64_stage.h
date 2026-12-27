// ssb64_stage.h — SSB64 stage importer: builds a core Stage (sm_stage.h) from the ROM's
// ground files, plus SSB64's environment-collision parameters (sm_env.h EnvRules).
//
// Line indices are SSB64's own line ids, so a traced `floor_line` compares directly.
#pragma once
#include <stddef.h>

#include "sm_env.h"
#include "sm_stage.h"

// SSB64 ground kinds (decomp src/gr/grdef.h, GRKind), in dMPCollisionGroundFileInfos order.
enum {
    SSB64_GR_CASTLE, SSB64_GR_SECTOR, SSB64_GR_JUNGLE, SSB64_GR_ZEBES, SSB64_GR_HYRULE,
    SSB64_GR_YOSTER, SSB64_GR_PUPUPU, SSB64_GR_YAMABUKI, SSB64_GR_INISHIE,
    SSB64_GR_PUPUPU_SMALL, SSB64_GR_PUPUPU_TEST, SSB64_GR_EXPLAIN, SSB64_GR_YOSTER_SMALL,
    SSB64_GR_METAL, SSB64_GR_ZAKO, SSB64_GR_BONUS3, SSB64_GR_LAST,
    SSB64_GR_COUNT_VS   // bonus stages (targets / platforms) follow; not imported yet
};

// SSB64 vertex flag bits (decomp src/mp/mpdef.h), kept in StageVertex.game_flags.
#define SSB64_VERTEX_PASS 0x4000u   // MAP_VERTEX_COLL_PASS
#define SSB64_VERTEX_CLIFF 0x8000u  // MAP_VERTEX_COLL_CLIFF
#define SSB64_VERTEX_MAT_MASK 0xFFu // low byte: MPMaterial

// SSB64 map-object kinds used for StagePoint.game_kind (decomp MPMapObjKind).
#define SSB64_MAPOBJ_PLAYER1 0x00
#define SSB64_MAPOBJ_PLAYER4 0x03
#define SSB64_MAPOBJ_ITEM 0x04
#define SSB64_MAPOBJ_REBIRTH 0x20

// Loads ground kind `gkind` (the ROM must be open, ssb64_rom_open). Allocates the stage's
// arrays; free them with ssb64_stage_free. Returns 0 on success, else writes err.
int ssb64_stage_load(Stage *st, int gkind, char *err, size_t errlen);
void ssb64_stage_free(Stage *st);
// The ground's MPGroundData in the ROM loader's arena (loaded if it isn't yet), 0 when there's none.
uint32_t ssb64_stage_ground_data(int gkind);

// The moving collision (ref: src/mp/mpcollision.c mpCollisionPlayYakumonoAnim, mpCollisionInitYakumonoAll). A stage
// object (StageObject.binding: its yakumono id, the index of a DObj of the ground's layer 1, gr_desc[1]) whose DObj has
// a joint stream moves with it: its lines are at the DObj's translation (x, y), and the stream plays one frame a tick
// (its first at the ground's setup: the Stage's objects start there, ssb64_stage_load). A stream's SetFlags turning the
// DObj's flags on takes its lines away (nMPYakumonoStatusHidden), off brings them back (Show). The streams' machines
// are sim state (World.stage.game). The yakumono a stage's own code drives (Status On / Off: Sector Z's Arwing,
// Yoshi's Island's clouds, Mushroom Kingdom's scales) aren't simulated: their objects stay where they start.
// ssb64_match_set_stage keeps the layer's MPGroundDesc (SSB64_WORD_GR_LAYER1); GameModule.stage_step calls this.
struct World;
void ssb64_stage_step(struct World *w);

// SSB64's environment-collision parameters for the core resolver (an initializer, so
// GameModule tables can embed it).
// On another game's stage (sm_env.h EnvRules, sm_assets.h StageView): its bodies walk polylines as they
// are; its floor materials (dMPCollisionMaterialFrictions) through the shared SM_MAT_* by their friction.
u32 ssb64_material_out(u32 native);
u32 ssb64_material_in(u32 shared);
#define SSB64_ENV_RULES                                                                        \
    {                                                                                          \
        .substep_max = 250.0F, .edge_teeter_inset = 40.0F, .edge_teeter_stick_away = 60,       \
        .edge_stop_wall_probe = 1.0F, .ledge_reach = 800.0F, .ceil_heavy_vel_y = 30.0F,        \
        .floor_follow_links = false, .ledge_occupancy = true, .polylines = true,               \
        .material_out = ssb64_material_out, .material_in = ssb64_material_in,                  \
    }
extern const EnvRules ssb64_env_rules;
