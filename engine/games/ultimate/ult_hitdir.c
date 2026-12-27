// ult_hitdir.c — the hit effects' frame (VfxHouseSetup.hit_rot, claim ult.vfx.hit-dir): the rotation the game gives SYS_HIT_CUT, its shock,
// SYS_HIT_NORMAL_SHOCK and the other attrs whose request goes through main's sub_3fc9b0, worked out at the hit's tick from the attacker's
// attack reference joint (AttackModule::set_attack_reference_joint_id, UltExt.atk_ref_*) or the hitbox's angle. The math is ult_hitdir.h.
// Presentation only: reads the sim, changes nothing (ultimatefx, libm).
#include "ult_hitdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_world.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_article.h"
#include "ult_hit.h"
#include "ult_status.h"
#include "ult_vfx.h"

// The joint's world axis named by an ATTACK_DIRECTION_* value + 1 (X 1, Y 2, Z 3, X_MINUS 4, Y_MINUS 5, Z_MINUS 6; 0 NONE -> (0, 1, 0)).
// ref: main 13.0.2 AttackModule impl slots 0x4b0 / 0x4b8 / 0x4c0 (ModelModule's joint axes, negated for the _MINUS values)
static void axis_of(const Mat43 *m, u8 ax, f32 out[3])
{
    if (!ax) {
        out[0] = 0.0F, out[1] = 1.0F, out[2] = 0.0F;
        return;
    }
    u32 r = (u32)(ax - 1u) % 3u;
    f32 s = ax >= 4u ? -1.0F : 1.0F;
    for (u32 k = 0; k < 3; k++) out[k] = s * m->m[r][k];
    ult_hitdir_norm(out);
}

// The hit's side, the game's f2 (-1 for a hit sending to the right): the attacker's facing, against it for an ATTACK_LR_CHECK_B box, away from the attacker for
// _POS; a ghost hit (atk NULL) with no launch takes the facing of the fighter it scores for, else the launch's side. The hit frame's y and SYS_HIT_SWEAT's
// turn (claim ult.vfx.hit-sweat) are f2 (-pi/2).
f32 ult_vfx_hit_side(const World *w, const HitEvent *he, const Entity *atk, const Entity *vic, Vec2 launch)
{
    const f32 lr = atk ? (f32)atk->posture.facing : 1.0F;
    if (atk && he->hitbox >= 0 && he->hitbox < SM_HITBOXES) {
        const Hitbox *hb = &atk->hit.hb[he->hitbox];
        f32 s = lr;
        if (((hb->game >> 4) & 0xFu) == 4u) s = -lr;
        if ((hb->flags & ULT_HBF_LR_POS) && vic) s = vic->posture.pos.x >= atk->posture.pos.x ? 1.0F : -1.0F;
        return -s;
    }
    if (launch.x == 0.0F && he->owner >= 0 && he->owner < w->nentities) return -(f32)w->entities[he->owner].posture.facing;   // (a ghost with no launch, the flinchless laser)
    return ult_hitdir_side(launch.x, (f32)he->angle, lr);
}

bool ult_vfx_hit_rot(const World *w, const HitEvent *he, const Entity *atk, const Entity *vic, Vec3 contact, Vec2 launch, f32 out[3])
{
    if (!he) return false;
    // only the attrs whose sets the game frames this way (sub_3fb290: normal's shock, cutup's set and shock, cutup_poison, the sting's / pierce's ...): the
    // weapons' own attrs go other ways (Fox's laser shock logs (0, pi/2, -pi/2), not this rule; open)
    u32 attr = 0;
    if (!atk) attr = (u32)he->game[ULT_EV_GHOST_ATTR];
    else if (he->hitbox >= 0 && he->hitbox < SM_HITBOXES) attr = (u32)(atk->kind == SM_KIND_ARTICLE ? ult_cart(atk)->hb_attr[he->hitbox] : ult_cext(atk)->hb_attr[he->hitbox]);
    static u32 k_attr[7];
    if (!k_attr[0]) {
        const char *nm[7] = { "collision_attr_normal", "collision_attr_cutup", "collision_attr_cutup_poison", "collision_attr_sting", "collision_attr_pierce",
                              "collision_attr_blaster_throw_up", "collision_attr_blaster_throw_down" };
        for (u32 i = 0; i < 7; i++) k_attr[i] = (u32)ult_hash40(nm[i]);
    }
    // (Fox's and Falco's blaster bullets take their own branch: (0, f2 pi/2, -pi/2), sp_fox_blaster 358 / 398 / 448 / 571 all four; every other attr's normal / cut shock
    // follows the rule below: the water pummel's too)
    const bool blaster = attr == k_attr[5] || attr == k_attr[6];
    UltHitDirIn in;
    memset(&in, 0, sizeof in);
    f32 lr = atk ? (f32)atk->posture.facing : 1.0F;
    in.lr = lr;
    in.angle_deg = (f32)he->angle;
    // the hit's side (the game's f2): the attacker's facing, against it for an ATTACK_LR_CHECK_B box, away from the attacker for _POS (the launch's side
    // for a ghost hit, whose box is gone); f2 = -side (Zelda's back air: (0, +pi/2, 0) facing left; Hero's 180-degree boxes keep the facing's)
    in.side = ult_vfx_hit_side(w, he, atk, vic, launch);
    in.contact[0] = contact.x, in.contact[1] = contact.y, in.contact[2] = contact.z;
    if (blaster) {
        out[0] = 0.0F, out[1] = in.side * 1.5707964F, out[2] = -1.5707964F;
        if (getenv("SM_ULT_HITDIR_LOG")) fprintf(stderr, "hitdir: blaster side %.0f contact %.2f victim %.2f launch %.3f\n", (double)in.side, (double)contact.x, vic ? (double)vic->posture.pos.x : 0.0, (double)launch.x);
        return true;
    }
    if (atk && atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE) {
        const UltExt *x = ult_cext(atk);
        if (x->atk_ref_ax[0] && (x->atk_ref_bone >= 0 || x->atk_ref_bone == -2)) {
            Mat43 m[SM_MAX_BONES], top;
            u32 nb = x->atk_ref_bone >= 0 ? ult_pose_world(w, atk, m) : 0;
            // "top": the object's frame, its z forward along the facing and y up (x = y cross z), at the fighter's position
            memset(&top, 0, sizeof top);
            top.m[0][2] = -lr, top.m[1][1] = 1.0F, top.m[2][0] = lr;
            top.m[3][0] = atk->posture.pos.x, top.m[3][1] = atk->posture.pos.y, top.m[3][2] = atk->posture.pos.z;
            if (x->atk_ref_bone == -2 || (u32)x->atk_ref_bone < nb) {
                const Mat43 *j = x->atk_ref_bone == -2 ? &top : &m[x->atk_ref_bone];
                in.ref = true;
                axis_of(j, x->atk_ref_ax[0], in.a);
                axis_of(j, x->atk_ref_ax[1], in.u);
                axis_of(j, x->atk_ref_ax[2], in.v);
                in.ref_pos[0] = j->m[3][0], in.ref_pos[1] = j->m[3][1], in.ref_pos[2] = j->m[3][2];
                in.atk_x = atk->posture.pos.x;
                in.t = ult_bo_hash(w, atk, 0x239cfe6de5ull);
                in.max_down_deg = ult_bo(w, atk, attr == k_attr[3] || attr == k_attr[4] ? "attack_direction_max_down_angle_sting" : "attack_direction_max_down_angle");
                in.passable = vic && vic->situation == SM_GROUND && (vic->coll.floor_flags & SM_SURF_PASS) != 0;
                if (in.max_down_deg <= 0.0F) in.max_down_deg = 105.0F;   // (battle_object.prc not loaded)
            }
        }
    }
    ult_hitdir_rot(&in, out);
    if (getenv("SM_ULT_HITDIR_LOG")) {
        fprintf(stderr, "hitdir: atk %d ref %d angle %d side %.0f rot %.4f %.4f %.4f\n", atk ? (int)(atk - w->entities) : -1, (int)in.ref, (int)he->angle, (double)in.side,
                (double)out[0], (double)out[1], (double)out[2]);
        if (in.ref)   // (the inputs, for a synthetic test: engine/games/ultimate/tests/hit_dir.c)
            fprintf(stderr, "hitdir:  a %.5f %.5f %.5f u %.5f %.5f %.5f v %.5f %.5f %.5f ref %.4f %.4f %.4f atk_x %.4f contact %.4f %.4f %.4f lr %.0f t %.3f max %.1f pass %d\n",
                    (double)in.a[0], (double)in.a[1], (double)in.a[2], (double)in.u[0], (double)in.u[1], (double)in.u[2], (double)in.v[0], (double)in.v[1], (double)in.v[2],
                    (double)in.ref_pos[0], (double)in.ref_pos[1], (double)in.ref_pos[2], (double)in.atk_x, (double)in.contact[0], (double)in.contact[1], (double)in.contact[2],
                    (double)in.lr, (double)in.t, (double)in.max_down_deg, (int)in.passable);
    }
    return true;
}
