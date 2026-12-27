// ult_edge_wall.c — Sephiroth's forward air stabbing into the stage's side (FIGHTER_EDGE_STATUS_KIND_ATTACK_AIR_F_WALL 0x1E1; PB-T-TETHER, claim ult.edge.fair-wall).
//
// No lua starts the stab: the C++ per-frame code of Sephiroth (main+0x9db070, unnamed) checks, in ATTACK_AIR with the motion attack_air_f and the script's
// FIGHTER_EDGE_STATUS_ATTACK_AIR_F_WORK_FLAG_PIERCE_GROUND up (motion frames 12 .. 13), rays from the blade (param_private attack_f_raycheck_length / _angle 1 .. 5 and the line
// between two of the sword's model nodes, GroundModule::ray_check_get_line_hit_pos_ignore_any) and, on a hit inside the stage's area, changes to ATTACK_AIR_F_WALL (or
// ATTACK_AIR_F_WALL_FAILURE 0x1E4 once IW_INT_ATTACKAIR_F_WALL_COUNT reached param_attack_air_f attack_count_limit) and sets the fighter's place from the hit. The status itself
// (holding, the jump and attack out of it, the end and its fall) is the lifted lua of lua2cpp_edge.
//
// The stand-in: the sword's model nodes are not in the sim's skeleton, so the blade is the line the recorded boxes stand on at that frame, 12.6 above the place, from the
// fighter to 32 in front; the first stage line it crosses is the hit, and the fighter is put 17.86 behind it along the facing, at the height its fall reached in that frame
// (sp_edge_fairwall_a 439: the wall at x 80, the fighter at 97.86; sp_edge_fairwall_b 443 the slanted underside: the same offset). The rays' own geometry and the area check
// are not modelled (divergence ult.edge.fair-wall-rays).
#include <string.h>

#include "sm_env.h"
#include "sm_stage.h"

#include "ult_game.h"
#include "ult_lua.h"
#include "ult_status.h"
#include "ult_work.h"

enum { UST_EDGE_ATTACK_AIR_F_WALL = 0x1E1, UST_EDGE_ATTACK_AIR_F_WALL_FAILURE = 0x1E4 };
#define EDGE_FLAG_PIERCE_GROUND 0x21000011u   // FIGHTER_EDGE_STATUS_ATTACK_AIR_F_WORK_FLAG_PIERCE_GROUND
#define EDGE_INT_WALL_COUNT 0x100000C2u       // FIGHTER_EDGE_INSTANCE_WORK_ID_INT_ATTACKAIR_F_WALL_COUNT
static const f32 kBladeY = 12.6F, kBladeLen = 32.0F, kBehind = 17.86F;

void ult_edge_fair_wall(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_ATTACK_AIR || x->next_status >= 0 || x->stopped || e->situation != SM_AIR) return;
    const UltChar *c = ult_char(w, e);
    if (strcmp(c->base.name, "edge") || x->motion < 0 || ult_motion_def(w, e, x->motion)->kind != ult_h40("attack_air_f")) return;
    bool on = false;
    if (!ult_wk_get_flag(x, EDGE_FLAG_PIERCE_GROUND, &on) || !on) return;
    if (!ult_lua_has(w, e, UST_EDGE_ATTACK_AIR_F_WALL)) return;
    f32 lr = (f32)e->posture.facing;
    Vec2 p = { e->posture.pos.x, e->posture.pos.y };   // (this frame's move is done: the stab holds the place it reached, sp_edge_fairwall_a 439 y -15.52)
    Vec2 a = { p.x, p.y + kBladeY }, b = { p.x + lr * kBladeLen, p.y + kBladeY };
    bool hit = false;
    Vec2 best = b;
    f32 bd = 0.0F;
    for (u8 k = 0; k < SM_LINE_KIND_COUNT; k++) {
        Vec2 at;
        if (!env_line_sweep(w, k, a, b, &at, NULL)) continue;
        f32 d = (at.x - a.x) * lr;
        if (!hit || d < bd) hit = true, bd = d, best = at;
    }
    if (!hit) return;
    s32 n = 0;
    (void)ult_wk_get_int(x, EDGE_INT_WALL_COUNT, &n);
    if ((f32)n >= ult_vl(w, e, "param_attack_air_f", "attack_count_limit")) { ult_request_status(e, UST_EDGE_ATTACK_AIR_F_WALL_FAILURE); return; }   // (the stab after the limit bounces off: no place set)
    e->posture.pos.x = best.x - lr * kBehind;
    e->posture.pos.y = p.y;
    ult_request_status(e, UST_EDGE_ATTACK_AIR_F_WALL);
}
