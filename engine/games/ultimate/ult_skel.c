// ult_skel.c — the fighter's bones in world space (ModelModule's matrices), for the jostle box,
// hurtboxes, hitboxes, grab boxes and the shield.
//
// The local pose is the current motion at its frame, blended from the pose the last motion change
// left (MotionModule's interpolation, UltExt.blend_*; ult_pose_capture). The model's own space has y
// up and faces +z; it is scaled by the fighter's `scale` and set to the facing, so model z runs
// along world x times the facing, and placed at the fighter's position.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_wide.h"
#include "ult_hit.h"
#include "ult_status.h"
#include "ult_work.h"
#include "ult_math.h"
#include "ult_motion.h"

static void quat_rows(const f32 q[4], Vec3 sc, Mat43 *m)
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    // columns of the rotation matrix are the images of the basis; Mat43 keeps them as rows
    f32 r[3][3] = {
        { 1.0F - 2.0F * (y * y + z * z), 2.0F * (x * y + z * w), 2.0F * (x * z - y * w) },   // image of x
        { 2.0F * (x * y - z * w), 1.0F - 2.0F * (x * x + z * z), 2.0F * (y * z + x * w) },   // image of y
        { 2.0F * (x * z + y * w), 2.0F * (y * z - x * w), 1.0F - 2.0F * (x * x + y * y) },   // image of z
    };
    const f32 s[3] = { sc.x, sc.y, sc.z };
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) m->m[i][k] = r[i][k] * s[i];
}

// Spherical interpolation of the rotations (a damage stop's pose interpolation).
static void slerp_rotations(BonePose *out, const BonePose *a, const BonePose *b, f32 k, u16 n, const u8 *mask)
{
    for (u16 j = 0; j < n; j++) {
        if (mask && !mask[j]) continue;
        f32 qa[4], qb[4];
        if (a[j].flags & SM_BONE_QUAT) memcpy(qa, a[j].r, sizeof qa);
        else anim_euler_to_quat(a[j].r, qa);
        if (b[j].flags & SM_BONE_QUAT) memcpy(qb, b[j].r, sizeof qb);
        else anim_euler_to_quat(b[j].r, qb);
        f32 d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
        if (d < 0.0F) { d = -d; for (int i = 0; i < 4; i++) qb[i] = -qb[i]; }
        f32 wa = 1.0F - k, wb = k;
        if (d < 0.9995F) {
            f32 th = ult_atan2(sm_sqrtf(1.0F - d * d), d), s0, c0, sa, ca, sb, cb;
            ult_sincos(th, &s0, &c0);
            ult_sincos(th * (1.0F - k), &sa, &ca);
            ult_sincos(th * k, &sb, &cb);
            wa = sa / s0, wb = sb / s0;
        }
        for (int i = 0; i < 4; i++) out[j].r[i] = qa[i] * wa + qb[i] * wb;
        out[j].flags |= SM_BONE_QUAT;
    }
}

static bool g_part_jostle;   // (set while the jostle box reads the pose: see ult_pose_local_jostle)

// The local pose: rest, the motion at its frame, the blend from the captured pose. With `mask` only the joints it marks are sampled and
// blended (the rest keep the rest pose or a part of the work): every step is per joint, so the marked ones come out as the whole pose's.
static void pose_local_m(const World *w, const Entity *e, BonePose *b, const u8 *mask);
void ult_pose_local(const World *w, const Entity *e, BonePose *b) { pose_local_m(w, e, b, NULL); }
static void pose_local_m(const World *w, const Entity *e, BonePose *b, const u8 *mask)
{
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    u16 n = c->skel.njoints;
    if (x->pose_frozen) {
        memcpy(b, e->pose.bone, sizeof *b * n);
        return;
    }
    anim_pose_rest(&c->skel, b);
    // the joints the main motion's clip leaves alone take the second layer's pose: TRAIL_REBOUND's trail_special_lw_backward (Sora's clip, the Trans joint only) over Fox's rebound layer,
    // added with no weight (sp_trail_counter 354 .. 377: Sora's strike meets the rebound pose's upper body, hurtbox 3, and launches into damage_hi_3; claim ult.trail.counter)
    const s32 i2u = x->motion2 && m && m->clip ? ult_motion_index(c, x->motion2) : -1;
    const UltMotionDef *m2u = i2u >= 0 ? ult_motion_def(w, e, i2u) : NULL;
    if (m2u && m2u->clip && world_clip(w, m->clip)->ntracks < world_clip(w, m2u->clip)->ntracks) anim_pose_apply_mask(world_clip(w, m2u->clip), ult_anim_snap(x->sf[ULT_SF_M2_FRAME]), b, n, mask);
    if (m && m->clip) {
        f32 pf = x->frame;
        // MotionModule::set_reverse: the motion played backwards, its pose at the clip's length less the frame (DamageFall after a DamageFly in damage_fly_lw / wall_damage / a meteor smash turns
        // the other way, sp_roy_nrm_smash 842 ..; claim ult.motion.reverse)
        if (x->blend_ease & 4) pf = world_clip(w, m->clip)->length - x->frame, pf = pf < 0.0F ? 0.0F : pf;
        anim_pose_apply_mask(world_clip(w, m->clip), ult_anim_snap(pf), b, n, mask);   // (the whole-frame snap of the Trans sampler, claim ult.motion.trans-frame-snap)
    }
    // the second layer (MotionModule::add_motion_2nd + set_weight_rate: the fall's lean toward the stick, Inkling's walk and run): the main pose and the layer's mixed by the layer's
    // weight over what the fading previous motion leaves (claim ult.anim.second-layer)
    if (x->motion2 && x->sf[ULT_SF_M2_WEIGHT] > 0.0F) {
        s32 i2 = ult_motion_index(c, x->motion2);
        const UltMotionDef *m2 = ult_motion_def(w, e, i2);
        if (m2 && m2->clip) {
            f32 pw = x->blend_left > 0.0F && x->blend_total > 0.0F ? x->blend_left / x->blend_total : 0.0F;
            f32 u = pw < 1.0F ? x->sf[ULT_SF_M2_WEIGHT] / (1.0F - pw) : 0.0F;
            if (u > 1.0F) u = 1.0F;
            BonePose p2[SM_MAX_BONES], a[SM_MAX_BONES];
            anim_pose_rest(&c->skel, p2);
            anim_pose_apply_mask(world_clip(w, m2->clip), ult_anim_snap(x->sf[ULT_SF_M2_FRAME]), p2, n, mask);
            memcpy(a, b, sizeof *b * n);
            anim_pose_blend(b, p2, u, n);
            slerp_rotations(b, a, p2, u, n, mask);
        }
    }
    // Steve's limbs: his walk and run clips hold his legs and arms still; the swing is the motion "move" (a01walk, 31 frames looped) the game keeps on a
    // second layer (FighterSpecializer_Pickel re-adds it as "move" / its tool-held kinds over a change of tool, main 0xf03c90; its weight and frame are set
    // natively, not read). Ours: over WALK / DASH / RUN / their brakes and turns on the ground, the layer at a weight of his speed over 0.7 (to 1) and a
    // frame of status frame x his speed x 4.8 (to 2 a frame), fitted to the game's frames of sp_pickel_steve_platewalk_a 482 .. 502 (walk 0.27 a frame:
    // a stride of about 24 frames, the legs about 30 degrees apart). The playtest of 2026-12-21, steve-fox 1: the walk did not animate. Claim
    // ult.pickel.move-layer.
    // (his own walks too, the swings', the mining's, the redstone's and the blocks' WALK / WALK_BACK: mining while walking slid him along with his legs still, the
    // playtest report of 2026-12-31; the game's legs stride in sp_pickel_mine 661 .. 680, SPECIAL_N1_WALK_BACK)
    const bool pk_walk = x->status == 0x1E2 || x->status == 0x1E3 || x->status == 0x1EF || x->status == 0x1F0 || x->status == 0x1FD || x->status == 0x1FE ||
                         x->status == 0x215 || x->status == 0x216;
    if (((x->status <= UST_RUN_BRAKE && x->status != UST_WAIT) || pk_walk) && e->situation == SM_GROUND && !g_part_jostle && !strcmp(c->base.name, "pickel")) {
        s32 im = ult_motion_index(c, ult_h40("move"));
        const UltMotionDef *mm = im >= 0 ? ult_motion_def(w, e, im) : NULL;
        f32 sp[2];
        ult_sum_speed(e, sp);
        f32 v = sp[0] < 0.0F ? -sp[0] : sp[0], wgt = v / 0.7F, r = v * 4.8F;
        if (wgt > 1.0F) wgt = 1.0F;
        if (r > 2.0F) r = 2.0F;
        if (mm && mm->clip && wgt > 0.0F) {
            const Clip *cl = world_clip(w, mm->clip);
            f32 len = cl->length > 1.0F ? cl->length : 31.0F, f = (f32)x->status_frame * r;
            f -= len * (f32)(s32)(f / len);
            BonePose p2[SM_MAX_BONES], a[SM_MAX_BONES];
            memcpy(p2, b, sizeof *b * n);
            anim_pose_apply_mask(cl, f, p2, n, mask);
            // (only the limbs: the clip's still torso and hip would lean the walk's)
            static const char *const kLimb[] = { "legl", "legr", "kneel", "kneer", "footl", "footr", "shoulderl", "shoulderr", "arml", "armr" };
            u8 keep[SM_MAX_BONES];
            memset(keep, 1, n);
            for (u32 k = 0; k < sizeof kLimb / sizeof kLimb[0]; k++) {
                s16 j = ult_bone_find(c, ult_h40(kLimb[k]));
                if (j >= 0 && j < n) keep[j] = 0;
            }
            for (u16 j = 0; j < n; j++)
                if (keep[j]) p2[j] = b[j];
            memcpy(a, b, sizeof *b * n);
            anim_pose_blend(b, p2, wgt, n);
            slerp_rotations(b, a, p2, wgt, n, mask);
        }
    }
    if (x->blend_left > 0.0F && x->blend_total > 0.0F) {
        // the old pose's weight falls from 1 as the new motion comes in
        BonePose t[SM_MAX_BONES];
        memcpy(t, b, sizeof *t * n);
        memcpy(b, e->pose.bone, sizeof *b * n);
        f32 k = 1.0F - x->blend_left / x->blend_total;
        if (k < 0.0F) k = 0.0F;
        anim_pose_blend(b, t, k, n);
        slerp_rotations(b, e->pose.bone, t, k, n, mask);   // (the game's blend is spherical: nlerp is off by up to 3 degrees at 1/3 of a large turn, ult.motion.blend-pose)
    }
    // the partial motion over the upper body (MOTION_PART_SET_KIND_UPPER_BODY): the bones its animation moves from
    // the waist up (the set's own bone list isn't read: divergence ult.motion.partial-set)
    const UltMotionDef *pm = ult_motion_def(w, e, x->part_motion);
    // (the arm hold's ghost, ult_partial_hold: in a landing the movement's own pose shows, else Steve's right arm only keeps the swing's last pose)
    bool ghost = x->part_script == 3;
    bool ghost_on = ghost && x->status != UST_LANDING && x->status != UST_LANDING_LIGHT && x->status != UST_LANDING_ATTACK_AIR;
    if (pm && pm->clip && (!ghost || ghost_on)) {
        const Clip *cl = world_clip(w, pm->clip);
        BonePose p[SM_MAX_BONES];
        memcpy(p, b, sizeof *p * n);
        anim_pose_apply_mask(cl, ult_anim_snap(x->part_frame), p, n, mask);
        u8 tracked[SM_MAX_BONES], upper[SM_MAX_BONES];
        memset(tracked, 0, n);
        for (u16 i = 0; i < cl->ntracks; i++)
            if (cl->tracks[i].joint < n) tracked[cl->tracks[i].joint] = 1;
        s16 waist = ult_bone_find(c, ult_h40("waist"));
        // (Min Min's upper-body set starts one joint lower, at the waist's parent (the hip's child that leans the torso): the partial's lean of the torso moves the shoulders and the rope's
        // root with them, the 0.12 .. 0.17 hump of the rope root after a stand start; claim ult.tantan.partial-set-root, sp_tantan_swap 576 .. 584)
        // (the jostle box is built from the set without it: the jab's box in sp_tantan_nrm_w46b_jab 479 .. 484 stays at the old lean, no push in the game)
        if (waist > 0 && !g_part_jostle && !strcmp(c->base.name, "tantan") && c->skel.parent[waist] > 0 && c->skel.parent[waist] != c->trans) waist = c->skel.parent[waist];
        // (Steve's set starts at the hip, his legs' chain kept: his swings over Wait / Walk turn his whole torso and the hip with it, sp_pickel_steve_moves_fx 347 / 430; from
        // the waist his chest stayed facing the camera and the held tool, on WeaponR, pointed back. Claim ult.pickel.partial-hip.)
        s16 legs = -1;
        if (waist > 0 && !ghost && !g_part_jostle && !strcmp(c->base.name, "pickel") && c->skel.parent[waist] > 0 && c->skel.parent[waist] != c->trans)
            waist = c->skel.parent[waist], legs = ult_bone_find(c, ult_h40("legc"));
        if (ghost) { s16 cr = ult_bone_find(c, ult_h40("clavicler")); if (cr > 0) waist = cr; else ghost = false; }   // (the right arm's chain from its clavicle)
        for (u16 j = 0; j < n; j++) {
            s16 pj = c->skel.parent[j];
            upper[j] = waist < 0 ? (u8)((s16)j != c->trans && pj >= 0) : (u8)((s16)j == waist || (pj >= 0 && upper[pj] && (s16)j != legs));
            if (upper[j] && tracked[j]) b[j] = p[j];
        }
    }
    // Steve's head bowed while he mines (ult_pickel_head_update; claim ult.pickel.mining-head): a turn about the head's y in its parent's frame, after the swing's own
    // turn of the head.
    if (x->pk_head_angle > 0 && !strcmp(c->base.name, "pickel")) {
        s16 hj = ult_bone_find(c, ult_h40("head"));
        if (hj >= 0 && hj < n && (!mask || mask[hj])) {
            f32 q[4], s0, c0;
            if (b[hj].flags & SM_BONE_QUAT) memcpy(q, b[hj].r, sizeof q);
            else anim_euler_to_quat(b[hj].r, q);
            ult_sincos(0.5F * ((f32)x->pk_head_angle * (1.0F / 256.0F)) * (ULT_PI / 180.0F), &s0, &c0);
            // (0, 0, s0, c0) x q
            const f32 r[4] = { c0 * q[0] - s0 * q[1], c0 * q[1] + s0 * q[0], c0 * q[2] + s0 * q[3], c0 * q[3] - s0 * q[2] };
            memcpy(b[hj].r, r, sizeof r);
            b[hj].flags |= SM_BONE_QUAT;
        }
    }
}

void ult_pose_local_jostle_mask(const World *w, const Entity *e, BonePose *b, const u8 *mask)
{
    g_part_jostle = true;
    pose_local_m(w, e, b, mask);
    g_part_jostle = false;
}

void ult_joint_chain_mark(const UltChar *c, s32 j, u8 *mask)
{
    const u16 n = c->skel.njoints;
    for (u32 guard = 0; j >= 0 && j < n && !mask[j] && guard < n; guard++) {
        mask[j] = 1;
        j = c->skel.parent[j];
    }
}

// Save the displayed pose as the blend source (a motion change with interpolation frames).
void ult_pose_capture(const World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    BonePose b[SM_MAX_BONES];
    if (!c->skel.njoints || c->skel.njoints > SM_MAX_BONES) return;
    // (every byte defined: the pose is sim state, checksummed for rollback)
    memset(b, 0, sizeof *b * c->skel.njoints);
    ult_pose_local(w, e, b);
    // (the snapshot of a motion that moved its fighter has no Trans offset: it is in the position, ult_pose_world)
    const UltMotionDef *cm = ult_motion_def(w, e, ult_cext(e)->motion);
    if (c->trans >= 0 && (!cm || (cm->flags & ULT_MF_MOVE))) b[c->trans].t = v3(0.0F, 0.0F, 0.0F);
    memcpy(e->pose.bone, b, sizeof *b * c->skel.njoints);
}

// Stance mirroring (claim ult.anim.flip): a fighter whose param_motion `flip` is set mirrors its
// model to face left (x keeps its side, so the right arm's swing becomes the left's); the others
// turn it (180 degrees about y).
bool ult_pose_flips(const World *w, const Entity *e) { return ult_pm(w, e, "flip") != 0.0F; }

// The facing a motion is placed at: the fighter's, or for a motion animated turning round (motion_list
// `turn`, or bit 0x400 in its place on the turns of fighters that don't mirror; claim
// ult.anim.turn-motion) the one it turns from.
static s32 pose_lr_at(const World *w, const Entity *e, s32 motion, s32 facing, s32 st, s32 st_lr, bool own_rule)
{
    const UltMotionDef *md = ult_motion_def(w, e, motion);
    // (not in the damage statuses: the tumble's damage_fly_top carries `turn` and the game shows it at the fighter's facing, hits_tumble_land 417 .. 463; claim ult.anim.turn-damage)
    if (st >= UST_DAMAGE && st <= UST_DAMAGE_FALL) return facing;
    // (nor the entrance: Mewtwo's entry_r / entry_l carry `turn` over j00entryr, and the game shows the whole entrance at his facing, landing facing it with
    // no snap into Wait; placed at -facing ours played it mirrored and snapped round at its end (the playtest of 2026-12-08, 115741 note 1; Eden frames of
    // Mewtwo on the left, ENTRY 35 .. 155); claim ult.anim.turn-entry)
    if (st == UST_ENTRY) return facing;
    // (the forward roll and the pivot: the model stays at the facing the status began with and turns round in its animation; the posture's facing flips later in the status, TurnRun at its second frame; claim ult.anim.escape-f-lr)
    bool turns = md && (md->flags & (ULT_MF_TURN | ULT_MF_TURN_ROT)) && !(st != UST_THROW && ult_luigi_grab_alias(ult_char(w, e), md->kind));   // (Luigi's _l catch motions carry `turn` and show at the facing; his throws keep the turn rule: ult_game.c luigi_grab_motion)
    // (a fighter-own status entered at its facing keeps the model there whatever its motion's `turn` flag says: Dedede's Jet Hammer, special_lw 0x85, shows its hammer at the
    // facing, sp_dedede_lw_hit 413; the flag turns a motion only when the status came in with the other facing; claim ult.anim.turn-own-status)
    if (ult_special_cling_turned(w, e)) return -facing;   // (Falcon Dive's cling, claim ult.captain.dive-cling-pose)
    // (Inkling's Splat Roller turns, SPECIAL_S_WALK_TURN 0x1E4 / RUN_TURN 0x1E7: the status code (lua2cpp_inkling fn_1fab0) reverses the facing when the slide stops,
    // mid-motion, and turns the model to it (PostureModule::update_rot_y_lr) only at the motion's end; the clip turns her round at the facing the status began with.
    // Placed at the new facing from the reverse she showed mirrored, back the way she came, until the run: the playtest of 2026-12-21, inkling-fox 5.
    // Claim ult.inkling.roller-turn-lr.)
    if ((st == 0x1E4 || st == 0x1E7) && st_lr && ult_char(w, e) && ult_char(w, e)->base.name && !strcmp(ult_char(w, e)->base.name, "inkling")) return st_lr;
    // (the taunts too: APPEAL and SMASH_APPEAL never turn the fighter, and Mario's appeal_s_r / _l carry the bit over a clip that starts and ends at the facing; placed at -facing the whole taunt
    // showed mirrored and snapped back at its end, appeal_s_mario; claim ult.anim.turn-appeal)
    if (own_rule && turns && (st >= 476 || st == UST_APPEAL || st == UST_APPEAL + 1) && st_lr == facing) turns = false;
    if (turns && (st == UST_ESCAPE_F || st == UST_TURN_RUN || st == UST_THROW) && st_lr) return st_lr;
    return turns ? -facing : facing;
}
s32 ult_pose_lr(const World *w, const Entity *e, s32 motion, s32 facing) { return pose_lr_at(w, e, motion, facing, ult_cext(e)->status, ult_cext(e)->st_lr, true); }

// The place of the pose a motion change blends from (ult_change_motion's turn of the captured pose): in a status's first tick the fighter-own / taunt status rule
// (ult.anim.turn-own-status: "entered at its facing, the `turn` motion stays at the facing") is not applied, for it speaks of the new status, not of the old motion's pose.
// Donkey Kong's SHOULDER_TURN -> SHOULDER_WAIT (fighter-own, entered at the new facing): with the rule, shoulder_turn's last pose (motion list `turn`) counted as "at the facing",
// the capture was not turned and he looked back for a tick, then swung round over the 6-frame blend (sp_donkey_cargo_walk 471 .. 475; claim ult.anim.turn-blend-old-status).
// A taunt's end into Wait already went this way (appeal_s_mario 377: Wait is not fighter-own).
s32 ult_pose_lr_shown(const World *w, const Entity *e, s32 motion, s32 facing)
{
    const UltExt *x = ult_cext(e);
    return pose_lr_at(w, e, motion, facing, x->status, x->st_lr, x->status_frame != 0);
}

// Turn the captured pose round (180 degrees about y, at the bones under Trans): a blend from a pose
// placed at the other facing, for a fighter that turns (claim ult.anim.turn-blend; a mirroring
// fighter's is left as it is, divergence ult.anim.flip-blend).
static void bone_turn_180(BonePose *b)
{
    f32 q[4];
    if (b->flags & SM_BONE_QUAT) memcpy(q, b->r, sizeof q);
    else anim_euler_to_quat(b->r, q);
    // (0, 1, 0, 0) * q
    b->r[0] = q[2], b->r[1] = q[3], b->r[2] = -q[0], b->r[3] = -q[1];
    b->flags |= SM_BONE_QUAT;
    b->t.x = -b->t.x, b->t.z = -b->t.z;
}

void ult_pose_capture_turn(const World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    const u16 n = c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES;
    for (u16 j = 0; j < n; j++) {
        s16 p = c->skel.parent[j];
        if (c->trans >= 0 ? p != c->trans : p >= 0) continue;
        BonePose *b = &e->pose.bone[j];
        f32 q[4];
        if (b->flags & SM_BONE_QUAT) memcpy(q, b->r, sizeof q);
        else anim_euler_to_quat(b->r, q);
        // The turn goes where the clip turned the body. Fox's turn ends with Rot at 180 degrees: turned there, Rot is back at its rest and nothing
        // spins. Byleth's (master) keeps Rot at rest and turns the Hip under it: turned at Rot, the blend swung Rot through 180 degrees one way while
        // the Hip swung back the other, and the pose spun through the next motion's first frames (hurtboxes 0.77 off at gfx_turn_master 352 .. 356,
        // "flashes a bad frame at the end", the playtest of 2026-12-30). A Rot turned less than 90 degrees about y passes the turn to its children
        // (claim ult.anim.turn-blend-level).
        const f32 ay = q[1] < 0.0F ? -q[1] : q[1], aw = q[3] < 0.0F ? -q[3] : q[3];
        if (ay >= aw) {
            bone_turn_180(b);
            continue;
        }
        for (u16 k = 0; k < n; k++)
            if (c->skel.parent[k] == (s16)j) bone_turn_180(&e->pose.bone[k]);
    }
}

// The model's placement ("top", the node ATTACK and CATCH name for the fighter itself): scale, the
// facing (ult_pose_lr; mirrored or turned, ult_pose_flips), the position.
static void pose_root(const World *w, const Entity *e, Mat43 *root, s32 facing);
void ult_pose_root(const World *w, const Entity *e, Mat43 *root) { pose_root(w, e, root, ult_pose_lr(w, e, ult_cext(e)->motion, e->posture.facing)); }

// The same at the posture's facing, whatever the motion turns round: the node the ATTACK offsets name ("top") is where PostureModule puts the model, and a motion that turns the model (Kirby's hammer
// flip, whose motion list says `turn`) does so in its own animation; the box sits at the offset along the facing (sp_kirby_ground 506: 11.5 forward of x 34.43 facing left is 22.93; claim ult.hit.top-posture)
// The special catches' turned clings are the exception: the model is turned round by the status itself, and the "top" node with it (Diddy's scratch in the Monkey Flip's stick, ATTACK
// on top at z -4.4, lands 4.4 in front of him toward the held fighter: sp_diddy_s_hit 402; claim ult.diddy.cling-pose)
void ult_pose_root_posture(const World *w, const Entity *e, Mat43 *root)
{
    pose_root(w, e, root, ult_special_cling_turned(w, e) && strcmp(ult_char(w, e)->base.name, "captain") ? -e->posture.facing : e->posture.facing);
}

static bool luigi_l_turned(const World *w, const Entity *e)
{
    const UltMotionDef *md = ult_motion_def(w, e, ult_cext(e)->motion);
    return md && ult_luigi_grab_alias(ult_char(w, e), md->kind);
}

static void pose_root(const World *w, const Entity *e, Mat43 *root, s32 facing)
{
    f32 s = ult_fp(w, e, "scale"), lr = (f32)facing;
    // (Luigi mirrors to face left (param_motion flip), but his _l grab motions, catch_l .. throw_lw_l, are turned, not mirrored: mirrored, his hurtboxes' x and y equalled
    // the game's and their z was the game's negated through every one of them, CATCH 462 .. THROW 560 of sp_luigi_pt_grab_f, and the Poltergust's backpack showed on
    // his front. The clips equal the plain ones from their frame 3, the first frames turning in from the mirrored stance. Claim ult.luigi.grab-turned)
    f32 side = ult_pose_flips(w, e) && !luigi_l_turned(w, e) ? 1.0F : lr;   // the model's x goes to -z, or to +z turned left
    memset(root, 0, sizeof *root);
    root->m[0][2] = -side * s;
    root->m[1][1] = s;
    root->m[2][0] = lr * s;
    // a landing that faces the other way turns the model over the TurnModule's 8 frames (set_turn(landing)): the yaw left is 180 degrees at the first tick and the measured fractions after it
    // (sp_cloud_away 548 .. 556: 180, 145, 104, 67, 43, 27, 16, 6, 0; claim ult.anim.landing-turn); only for the turning fighters, the mirroring ones turn at once
    {
        const UltExt *tx = ult_cext(e);
        if (tx->turn_frames > 0 && (tx->status == UST_LANDING || tx->status == UST_LANDING_LIGHT) && !ult_pose_flips(w, e)) {
            static const f32 kLeft[9] = { 1.0F, 0.808F, 0.576F, 0.370F, 0.237F, 0.151F, 0.089F, 0.035F, 0.0F };
            s32 i = 8 - tx->turn_frames;
            if (i < 0) i = 0;
            if (i > 8) i = 8;
            f32 th = kLeft[i] * 3.14159265F, sn, cs;
            ult_sincos(th, &sn, &cs);
            f32 wx = root->m[2][0], wz = root->m[0][2];   // (the local z and x axes in the world's x and z)
            // rotate the xz image about y by th (the sense is the one the trace shows): local z -> (wx, ., sn wx), local x -> (-sn wz, ., wz)
            root->m[2][0] = cs * wx;
            root->m[2][2] = sn * wx;
            root->m[0][2] = cs * wz;
            root->m[0][0] = -sn * wz;
        }
    }
    {   // Nana's down smash (ult_nana.c ult_nana_entered, start_partner_turn): she faces away from Popo turned round, not mirrored -- her model is the one of
        // Popo's facing yawed 180 degrees (the Switch's hitbox depths of sp_popo_dsmash 355 / 515 are her joints' with z negated against the mirror's) -- until the
        // turn back of frame 44, 20 degrees a frame over the nine angles of special_lw_turn_angle (the lr changes at its half: ult_status.c). Claim ult.nana.dsmash-turn
        const UltExt *tx = ult_cext(e);
        const s32 st = tx->status;
        if ((st == UST_ATTACK_LW4_START || st == UST_ATTACK_LW4_HOLD || st == UST_ATTACK_LW4) && ult_pose_flips(w, e) && ult_is_nana(w, e)) {
            bool turned = false;
            (void)ult_wk_get_flag(tx, 0x21000022u, &turned);
            f32 left = !turned ? 1.0F : tx->turn_frames > 0 ? (f32)tx->turn_frames / 9.0F : 0.0F;   // (the yaw still to turn, of 180 degrees)
            if (left > 0.0F) {
                if (!turned || tx->turn_frames > 4) root->m[2][0] = -root->m[2][0];   // (before the lr change: the mirror of Popo's facing, the other side of hers)
                f32 sn, cs;
                ult_sincos(left * 3.14159265F, &sn, &cs);
                for (int a = 0; a < 3; a++) {
                    f32 ax = root->m[a][0], az = root->m[a][2];
                    root->m[a][0] = cs * ax + sn * az;
                    root->m[a][2] = -sn * ax + cs * az;
                }
            }
        }
    }
    root->m[3][0] = e->posture.pos.x;
    root->m[3][1] = e->posture.pos.y;
    root->m[3][2] = e->posture.pos.z;
    // PostureModule::rot (degrees): the model turned about its own x (pitch: positive noses its front, +z, down), then
    // its y, at the position (Steve's glide: claim ult.pickel.elytra-rot)
    const UltExt *x = ult_cext(e);
    if (x->rot[0] != 0.0F || x->rot[1] != 0.0F) {
        f32 sx, cx, sy, cy;
        ult_sincos(x->rot[0] * (ULT_PI / 180.0F), &sx, &cx);
        ult_sincos(x->rot[1] * (ULT_PI / 180.0F), &sy, &cy);
        Mat43 rx, ry, r, out;
        memset(&rx, 0, sizeof rx);
        memset(&ry, 0, sizeof ry);
        rx.m[0][0] = 1.0F, rx.m[1][1] = cx, rx.m[1][2] = sx, rx.m[2][1] = -sx, rx.m[2][2] = cx;
        ry.m[0][0] = cy, ry.m[0][2] = -sy, ry.m[1][1] = 1.0F, ry.m[2][0] = sy, ry.m[2][2] = cy;
        mat43_mul(&r, &ry, &rx);
        mat43_mul(&out, root, &r);
        *root = out;
    }
}

// The joint's animated rotation q turned by the set angles (degrees about its own x, y, z; Euler XYZ): q' = q * turn. x is verified as it stands (a positive turn is counter-clockwise in the xy plane:
// Wolf's Fire Wolf, 270 = 360 - 90 for up, sp_wolf_firewolf 347 .. 354; Sephiroth's Wing with the unsigned vec2_angle, sp_edge_ground 785 .. 788); y and z keep the negation they had (unverified; claim ult.lua.joint-rotate) on `rot`, and are as given on the replaced joints (Bowser's head: z verified, claim ult.w54f.koopa-head-open)
static void joint_turn(f32 q[4], const BonePose *t, bool replace)
{
    // the turn after the animation (the `rot` joint, every fit before wave 55d): y and z negated, the order not read. The replaced joints (Bowser's head) take the angles as given, in the
    // order they name (MotionNodeRotateOrder: 0 XYZ, 1 ZXY, 2 ZYX; the named axis turns first, the animation's own XYZ is q = qz * qy * qx)
    f32 sy = replace ? 1.0F : -1.0F;
    f32 r[3] = { t->r[0] * (ULT_PI / 180.0F), sy * t->r[1] * (ULT_PI / 180.0F), sy * t->r[2] * (ULT_PI / 180.0F) }, d[4], o[4];
    s32 order = replace ? (s32)t->t.y : 0;
    if (order == 1 || order == 2) {
        f32 ex[3] = { r[0], 0.0F, 0.0F }, ey[3] = { 0.0F, r[1], 0.0F }, ez[3] = { 0.0F, 0.0F, r[2] }, a[4], b[4], c[4], m[4];
        anim_euler_to_quat(ex, a), anim_euler_to_quat(ey, b), anim_euler_to_quat(ez, c);
        const f32 *first = order == 2 ? a : b, *second = order == 2 ? b : a;   // ZYX: qx * qy * qz; ZXY: qy * qx * qz
        m[0] = first[3] * second[0] + first[0] * second[3] + first[1] * second[2] - first[2] * second[1];
        m[1] = first[3] * second[1] - first[0] * second[2] + first[1] * second[3] + first[2] * second[0];
        m[2] = first[3] * second[2] + first[0] * second[1] - first[1] * second[0] + first[2] * second[3];
        m[3] = first[3] * second[3] - first[0] * second[0] - first[1] * second[1] - first[2] * second[2];
        d[0] = m[3] * c[0] + m[0] * c[3] + m[1] * c[2] - m[2] * c[1];
        d[1] = m[3] * c[1] - m[0] * c[2] + m[1] * c[3] + m[2] * c[0];
        d[2] = m[3] * c[2] + m[0] * c[1] - m[1] * c[0] + m[2] * c[3];
        d[3] = m[3] * c[3] - m[0] * c[0] - m[1] * c[1] - m[2] * c[2];
    } else anim_euler_to_quat(r, d);
    // compose kind 0 (MotionNodeRotateCompose NONE, every call seen) on a joint other than `rot`: the joint's local rotation IS the angles, the animation's own rotation for it is dropped (Bowser's head:
    // the game's local rotation of the head joint is exactly a z turn of 45 degrees whatever the clip does, sp_koopa_air 389 .. 393; claim ult.w54f.koopa-head-open). The `rot` joint keeps the turn
    // after the animation below: the recorded hitboxes of Pac-Man's Trampoline (clip rotation -90 about x, set -90) follow the sum, -180, although the joint dump of the game shows -90
    if (replace && (s32)t->t.x == 0) {
        memcpy(q, d, sizeof d);
        return;
    }
    // o = q * d (the turn in the joint's own frame, after the animation's rotation)
    o[0] = q[3] * d[0] + q[0] * d[3] + q[1] * d[2] - q[2] * d[1];
    o[1] = q[3] * d[1] - q[0] * d[2] + q[1] * d[3] + q[2] * d[0];
    o[2] = q[3] * d[2] + q[0] * d[1] - q[1] * d[0] + q[2] * d[3];
    o[3] = q[3] * d[3] - q[0] * d[0] - q[1] * d[1] - q[2] * d[2];
    memcpy(q, o, sizeof o);
}

// The thrown fighter's model constraint (LinkModule: the victim's `rot` joint on the thrower's `throw` joint, status_Thrown_common's CONSTRAINT_FLAG_OFFSET_TRANSLATE and
// FighterParamAccessor2::thrown_offset): the Rot joint takes the throw joint's orientation (times the victim's scale) and its place plus the offset in the joint's frame; the
// victim's own animation stays under it, the first level of it (the hip) a little closer (claim ult.grab.thrown-offset). The thrown_offset table is read off the traces
// (Mario throwing Fox, the only pair recorded): per throw direction f, b, hi, lw. A second pair would carry its own numbers.
// The holder's throw joint as a victim's constraint sees it (the joint's rotation times the victim's scale over the holder's): world = place + off . m (Kazuya's Demon Slayer hold, ult_ft_demon_hold.c)
bool ult_thrown_node_frame(const World *w, const Entity *e, f32 m[3][3])
{
    const UltExt *x = ult_cext(e);
    if (x->captured_by < 0 || x->captured_by >= w->nentities) return false;
    const Entity *th = &w->entities[x->captured_by];
    Mat43 tm[SM_MAX_BONES];
    u32 nt = ult_pose_world(w, th, tm);
    s16 jb = ult_bone_find(ult_char(w, th), ult_h40("throw"));
    if (jb < 0 || (u32)jb >= nt) return false;
    f32 ts = ult_fp(w, th, "scale"), vs = ult_fp(w, e, "scale");
    f32 k = ts > 0.0F ? vs / ts : 1.0F;
    for (int r = 0; r < 3; r++)
        for (int q = 0; q < 3; q++) m[r][q] = tm[jb].m[r][q] * k;
    return true;
}
bool ult_gaogaen_rope_node(const World *w, const Entity *victim, Mat43 *out, f32 off[3]);   // (ult_ft_gaogaen_art.inc)
bool ult_pikmin_chain_node(const World *w, const Entity *victim, Mat43 *out);   // (ult_ft_pikmin_art_chain.inc)
static bool thrown_rot(const World *w, const Entity *e, s16 rot, Mat43 *out)
{
    const UltExt *x = ult_cext(e);
    bool sp = ult_special_constrained(x->status);   // (a special catch's victim: the Rot joint on the holder's node, no offset; ult_catch_special.c, claim ult.catch.hold-pose)
    if ((x->status != UST_THROWN && !sp) || x->captured_by < 0 || x->captured_by >= w->nentities || rot < 0) return false;
    const Entity *th = &w->entities[x->captured_by];
    if (th->kind != SM_KIND_FIGHTER || th->game != SM_GAME_ULTIMATE || ult_cext(th)->status == UST_THROWN) return false;
    const UltChar *c = ult_char(w, e);
    if (x->motion < 0 || (u32)x->motion >= c->nmotions) return false;
    // (ref: status_Thrown_common: rv 0 thrown_f*, 1 thrown_b*, 2 thrown_hi*, 3 thrown_lw*)
    // thrown_offset(thrower kind, own kind): fighter_param_thrown.prc's table (claim ult.grab.thrown-table); Mario's numbers for Fox where the build has no table
    static const f32 kOff[4][3] = { { 1.0F, 0.0F, -0.5F }, { 1.0F, 0.0F, 0.0F }, { 2.0F, -1.0F, 1.0F }, { 1.0F, -1.0F, 1.0F } };
    const f32 (*off)[3] = kOff;
    const f32 *dlw = NULL;   // (Kazuya's Demon Slayer hold, demon_special_lw_offset: ult.demon.dive-hold)
    {
        const UltChar *vc = ult_char(w, e);
        CharId thc = th->fighter.chr;
        for (u32 i = 0; i < vc->nthrow; i++)
            if (vc->throwoff[i].thrower == thc) { off = vc->throwoff[i].off; dlw = vc->throwoff[i].has_demon_lw ? vc->throwoff[i].demon_lw : NULL; break; }
    }
    u64 kind = c->motions[x->motion].kind;
    int dir = -1;
    if (sp) dir = 0;
    else if (kind == ult_h40("thrown_f") || kind == ult_h40("thrown_f_girl") || kind == ult_h40("thrown_f_dx") || kind == ult_h40("thrown_f_big")) dir = 0;
    else if (kind == ult_h40("thrown_b") || kind == ult_h40("thrown_b_girl") || kind == ult_h40("thrown_b_dx") || kind == ult_h40("thrown_b_big")) dir = 1;
    else if (kind == ult_h40("thrown_hi") || kind == ult_h40("thrown_hi_girl") || kind == ult_h40("thrown_hi_dx") || kind == ult_h40("thrown_hi_big")) dir = 2;
    else if (kind == ult_h40("thrown_lw") || kind == ult_h40("thrown_lw_girl") || kind == ult_h40("thrown_lw_dx") || kind == ult_h40("thrown_lw_big")) dir = 3;
    if (dir < 0 && x->status == UST_THROWN && ult_special_constrained(x->prev_status)) dir = 0, sp = true;   // (thrown out of a special catch: the pose still hangs from the holder's node until the hit)
    if (dir < 0) return false;
    Mat43 tm[SM_MAX_BONES];
    Mat43 rope_node;
    f32 rope_off[3];
    // Alolan Whip's ATTACH_ROPE: the victim hangs from the rope's Throw_TR node, not the holder's (ult_ft_gaogaen_art.inc, claim ult.gaogaen.rope-node)
    const bool on_rope = sp && x->status == 0x178 && ult_gaogaen_rope_node(w, e, &rope_node, rope_off);
    // Olimar's Chain throws: the fighter hangs on the front Pikmin's Throw node (claim ult.pikmin.chain-thrown-node)
    const bool on_pikmin = !sp && !on_rope && ult_pikmin_chain_node(w, e, &rope_node);
    const Mat43 *j;
    if (on_rope || on_pikmin) {
        j = &rope_node;
    } else {
        u32 nt = ult_pose_world(w, th, tm);
        s16 jb = ult_bone_find(ult_char(w, th), ult_h40("throw"));
        if (jb < 0 || (u32)jb >= nt) return false;
        j = &tm[jb];
    }
    f32 ts = ult_fp(w, th, "scale"), vs = ult_fp(w, e, "scale");
    f32 k = ts > 0.0F && !on_rope && !on_pikmin ? vs / ts : 1.0F;
    for (int r = 0; r < 3; r++)
        for (int q = 0; q < 3; q++) out->m[r][q] = j->m[r][q] * k;
    // (the Ice Climbers throw with no offset at all: the held Fox of sp_popo_throw_f / _u equals the game's, pose and place, with zeros; the other fighters' rows are unread, claim ult.grab.thrown-offset)
    static const f32 kZero[4][3] = { { 0.0F } };
    const char *tn = ult_char(w, th)->base.name;
    if (!strcmp(tn, "popo") || !strcmp(tn, "nana")) off = kZero;   // (zero rows in the real table too: the fallback of a build without it)
    f32 spoff[4][3] = { { 0.0F } };
    if (sp) {   // (the holder's own hold offset in the node's frame, fitted per move: ult_catch_special.c)
        ult_special_hold_offset(w, th, x->status, spoff[0]);
        if (x->status == 458 && dlw) ult_demon_hold_offset(w, e, dlw, spoff[0]);
        if (on_rope) {   // (the offset is the fighter's place under the node; the Rot joint sits its rest translate further, in the node's frame: pos = Rot.t - Rot.lin . rest)
            const Vec3 rr = c->skel.rest_translate[rot];
            spoff[0][0] = rope_off[0] + rr.x;
            spoff[0][1] = rope_off[1] + rr.y;
            spoff[0][2] = rope_off[2] + rr.z;
        }
        off = (const f32 (*)[3])spoff;
    }
    for (int q = 0; q < 3; q++)
        out->m[3][q] = j->m[3][q] + off[dir][0] * j->m[0][q] + off[dir][1] * j->m[1][q] + off[dir][2] * j->m[2][q];
    if (ult_special_shouldered(x->status) && x->throw_joint.x != 0.0F) {
        // ref: LinkModule::set_constraint_rot_offset_y (SHOULDERED_DONKEY's main): the Rot joint turned about the node's y (claim ult.dk.cargo-turn)
        f32 sn, cs;
        ult_sincos(-x->throw_joint.x * (ULT_PI / 180.0F), &sn, &cs);   // (a positive offset turns the other way round: exact over 459 .. 500 of sp_donkey_cargo_walk)
        for (int q = 0; q < 3; q++) {
            f32 a = out->m[0][q], b = out->m[2][q];
            out->m[0][q] = cs * a - sn * b;
            out->m[2][q] = sn * a + cs * b;
        }
    }
    return true;
}

bool ult_thrown_rot_active(const World *w, const Entity *e)
{
    Mat43 m;
    return thrown_rot(w, e, ult_bone_find(ult_char(w, e), ult_h40("rot")), &m);
}

// Bowser Jr.'s Clown Kart Dash and its spin turn: the game's `throw` joint lies on the floor under the Trans joint, level, whatever the clip says (the clip hangs it 3.75 over the
// floor, Rot 8.30 less 4.55, and in the spin draws it back by the root motion's z). The game's joint dump of sp_koopajr_kart_turn (378 .. 392, model buffer B/+88/*/+1b8/*) has it at
// (Trans x, the position's y, z 0) with the facing's axes in both motions; the spin's ATTACK (offset (0, 6, 6) .. (0, 6, 0.5)) is placed from it. Claim ult.koopajr.kart-throw-floor
static void kart_throw_pin(const World *w, const Entity *e, const UltChar *c, const UltMotionDef *cm, Mat43 *out, u32 n)
{
    if (!cm || (cm->kind != ult_h40("special_s") && cm->kind != ult_h40("special_s_spin")) || strcmp(c->base.name, "koopajr")) return;
    s16 th = ult_bone_find(c, ult_h40("throw"));
    if (th < 0 || (u32)th >= n || c->trans < 0 || (u32)c->trans >= n) return;
    Mat43 m = out[c->trans];
    m.m[3][1] = e->posture.pos.y, m.m[3][2] = e->posture.pos.z;
    out[th] = m;
}

static u32 pose_world_m(const World *w, const Entity *e, Mat43 *out, const u8 *mask);
static u32 pose_world_raw(const World *w, const Entity *e, Mat43 *out) { return pose_world_m(w, e, out, NULL); }
// With `mask` (the joints a caller reads, with their parents: ult_joint_chain_mark) only those joints' matrices are built. Only when
// nothing reaches across joints: no thrown constraint (the Rot joint on the holder's), no leg IK this tick (it turns the legs by the
// feet's places), no Clown Kart pin (the throw joint from the Trans bone's); joint_world checks that before it asks.
static u32 pose_world_m(const World *w, const Entity *e, Mat43 *out, const u8 *mask)
{
    const UltChar *c = ult_char(w, e);
    u16 n = c->skel.njoints;
    if (!n || n > SM_MAX_BONES) return 0;
    s16 trot = ult_bone_find(c, ult_h40("rot"));
    Mat43 rot_new;
    bool thrown = thrown_rot(w, e, trot, &rot_new);
    // the retargeted thrown clip's hip translation is scaled by the victim's Rot height over 10.69 (fitted on Fox 0.7474, Link 0.976, Donkey Kong 1.2358 under Mario's throws; claim ult.grab.thrown-hip)
    s16 thip = thrown ? ult_bone_find(c, ult_h40("hip")) : -1;
    f32 hip_k = thrown && trot >= 0 ? c->skel.rest_translate[trot].y * ult_fp(w, e, "scale") / 10.69F : 1.0F;
    BonePose b[SM_MAX_BONES];
    pose_local_m(w, e, b, mask);
    const UltMotionDef *cm = ult_motion_def(w, e, ult_cext(e)->motion);
    bool moves = !cm || (cm->flags & ULT_MF_MOVE) != 0;
    Mat43 root;
    ult_pose_root(w, e, &root);
    // Mr. Game & Watch's model is flat: the game's joints sit at 0.01 of the model's depth about the fighter's z (the hurtboxes' world z is exactly 0.01 of the unflattened one, sp_gamewatch_chef;
    // claim ult.gamewatch.flat-z). The root's output z column is scaled; the position's own z stays.
    if (c->flat_z)
        for (int r = 0; r < 3; r++) root.m[r][2] *= 0.01F;
    for (u16 j = 0; j < n; j++) {
        if (mask && !mask[j]) continue;
        Mat43 l;
        f32 q[4] = { 0, 0, 0, 1 };
        if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
        else anim_euler_to_quat(b[j].r, q);
        anim_quat_normalize(q);
        if (e->pose.target[j].flags & SM_BONE_GAME0) joint_turn(q, &e->pose.target[j], (s16)j != trot);   // (ModelModule::set_joint_rotate)
        quat_rows(q, b[j].s, &l);
        l.m[3][0] = b[j].t.x, l.m[3][1] = b[j].t.y, l.m[3][2] = b[j].t.z;
        if (e->pose.target[j].flags & ULT_BONE_TRANS) l.m[3][0] = e->pose.target[j].s.x, l.m[3][1] = e->pose.target[j].s.y, l.m[3][2] = e->pose.target[j].s.z;   // (a joint's translation set: Piranha Plant's stalk)
        // root motion: the Trans bone's translation is already in the position -- of a motion that moves its fighter (the motion list's `move`); another motion's Trans translation
        // displaces the model only: Ryu's Hadoken (special_n, no move) shows the body 1 x scale further along each frame while its position stays (sp_ryu_ground 482 .. 487;
        // claim ult.anim.trans-pose)
        if ((s16)j == c->trans && moves) l.m[3][0] = l.m[3][1] = l.m[3][2] = 0.0F;
        s16 p = c->skel.parent[j];
        // a joint whose track compensates scale does not inherit its parent's own scale: Wario's side smash scales ShoulderR 1.338, ArmR 1.378 and HandR 3.14 each, and the game's
        // world matrices show the fist 3.14 (not their product 5.79) with the hand 1.378 x its offset from the arm (sp_wario_nrm_dashatk_fsmash 839; claim ult.anim.compensate-scale)
        if (p >= 0 && cm && (cm->comp_scale[j >> 5] >> (j & 31) & 1u)) {
            const f32 ps[3] = { b[p].s.x, b[p].s.y, b[p].s.z };
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 3; k++)
                    if (ps[k] != 0.0F) l.m[r][k] /= ps[k];
        }
        if (thrown && (s16)j == trot) { out[j] = rot_new; continue; }
        // (the hip hangs hip_k of its animated distance from the Rot joint in the game's thrown pose: claims ult.grab.thrown-offset, ult.grab.thrown-hip)
        if (thrown && (s16)j == thip) l.m[3][0] *= hip_k, l.m[3][1] *= hip_k, l.m[3][2] *= hip_k;
        mat43_mul(&out[j], p < 0 ? &root : &out[p], &l);
    }
    // the legs' IK after the animation, on the world matrices (ult_ik.c)
    if (mask) return n;   // (neither applies to a masked pose: joint_world)
    ult_leg_ik(w, e, out, n);
    kart_throw_pin(w, e, c, cm, out, n);
    return n;
}

u32 ult_pose_world_raw(const World *w, const Entity *e, Mat43 *out) { return pose_world_raw(w, e, out); }

// --- the wide rule (sm_wide.h, research/ui/weeb_wide.md) ----------------------------------------------------

f32 ult_wide_k(const World *w, const Entity *e)
{
    const f32 k = sm_wide_k_of(w->rules.wide);
    if (k == 1.0F || e->kind != SM_KIND_FIGHTER) return 1.0F;
    // a fighter hanging from its grabber (the Rot joint on the throw joint) keeps the shape the model constraint gives it: stretching it about its own place would pull it off the hand
    if (ult_thrown_rot_active(w, e)) return 1.0F;
    return k;
}

void ult_wide_apply(const UltChar *c, f32 k, f32 ox, f32 oz, Mat43 *m, u32 n)
{
    if (k == 1.0F) return;
    const s32 neck = c->neck;
    if (neck < 0 || (u32)neck >= n || !c->wide_head) {   // (no neck: the whole body stretches)
        for (u32 j = 0; j < n; j++) sm_wide_mat43_body(&m[j], k, ox, oz);
        return;
    }
    const f32 sx = sm_wide_shift(k, ox, m[neck].m[3][0]), sz = sm_wide_shift(k, oz, m[neck].m[3][2]);
    for (u32 j = 0; j < n; j++) {
        if (j < c->skel.njoints && c->wide_head[j]) sm_wide_mat43_head(&m[j], sx, sz);
        else sm_wide_mat43_body(&m[j], k, ox, oz);
    }
}

Vec3 ult_wide_point(const World *w, const Entity *e, const Mat43 *raw, u32 n, s32 bone, Vec3 p)
{
    const f32 k = ult_wide_k(w, e);
    if (k == 1.0F) return p;
    const UltChar *c = ult_char(w, e);
    const f32 ox = e->posture.pos.x, oz = e->posture.pos.z;
    if (bone >= 0 && (u32)bone < n && bone < c->skel.njoints && c->wide_head && c->wide_head[bone]) {
        const s32 neck = c->neck;
        return v3(p.x + sm_wide_shift(k, ox, raw[neck].m[3][0]), p.y, p.z + sm_wide_shift(k, oz, raw[neck].m[3][2]));
    }
    return v3(sm_wide_px(k, ox, p.x), p.y, sm_wide_px(k, oz, p.z));
}

u32 ult_pose_world(const World *w, const Entity *e, Mat43 *out)
{
    const u32 n = pose_world_raw(w, e, out);
    const f32 k = n ? ult_wide_k(w, e) : 1.0F;
    if (k != 1.0F) ult_wide_apply(ult_char(w, e), k, e->posture.pos.x, e->posture.pos.z, out, n);
    return n;
}

// ModelModule::set_joint_rotate: the angles (degrees) of a joint kept in the entity's second pose (Pose.target[j].r, flag SM_BONE_GAME0 set; t.x the compose kind, t.y the order);
// ult_pose_world turns the joint by them. Not a pose blend source: Ultimate doesn't use `target` otherwise.
void ult_joint_rotate_set(World *w, Entity *e, u64 joint, const f32 deg[3], s32 compose, s32 order)
{
    const UltChar *c = ult_char(w, e);
    s16 j = ult_bone_find(c, joint);
    if (j < 0 || j >= SM_MAX_BONES) return;
    BonePose *b = &e->pose.target[j];
    b->r[0] = deg[0], b->r[1] = deg[1], b->r[2] = deg[2], b->r[3] = 0.0F;
    b->t.x = (f32)compose, b->t.y = (f32)order;
    b->flags |= SM_BONE_GAME0;
}

// A joint's local translation replaced (Piranha Plant's stalk: Neck3 / 5 / 7 / 9 each at the work float JOINT_NECK_TRANS along x, claim ult.packun.stalk-neck); kept in Pose.target[j].s
// with flag ULT_BONE_TRANS, cleared with the rotation by clear_joint_srt.
void ult_joint_translate_set(World *w, Entity *e, u64 joint, f32 x, f32 y, f32 z)
{
    const UltChar *c = ult_char(w, e);
    s16 j = ult_bone_find(c, joint);
    if (j < 0 || j >= SM_MAX_BONES) return;
    BonePose *b = &e->pose.target[j];
    b->s = v3(x, y, z);
    b->flags |= ULT_BONE_TRANS;
}

// every joint's rotation override (the translate overrides, Piranha Plant's stalk, stay)
void ult_joint_rotate_clear_all(Entity *e)
{
    for (u32 j = 0; j < SM_MAX_BONES; j++) {
        BonePose *b = &e->pose.target[j];
        if (!(b->flags & SM_BONE_GAME0)) continue;
        b->r[0] = b->r[1] = b->r[2] = b->r[3] = 0.0F;
        b->t.x = b->t.y = 0.0F;
        b->flags &= ~(u32)SM_BONE_GAME0;
    }
}

void ult_joint_rotate_clear(World *w, Entity *e, u64 joint)
{
    const UltChar *c = ult_char(w, e);
    s16 j = ult_bone_find(c, joint);
    if (j < 0 || j >= SM_MAX_BONES) return;
    memset(&e->pose.target[j], 0, sizeof e->pose.target[j]);
}

s16 ult_bone_find(const UltChar *c, u64 hash)
{
    for (u32 b = 0; b < c->skel.njoints; b++)
        if (c->bone_hash[b] == hash) return (s16)b;
    return -1;
}

// A joint's world position by name hash (false when the skeleton has none).
static bool joint_world_at(const World *w, const Entity *e, u64 hash, Vec3 off, Vec3 *out, bool wide);
static bool joint_world(const World *w, const Entity *e, u64 hash, Vec3 *out, bool wide) { return joint_world_at(w, e, hash, v3(0.0F, 0.0F, 0.0F), out, wide); }
bool ult_joint_world(const World *w, const Entity *e, u64 hash, Vec3 *out) { return joint_world(w, e, hash, out, true); }
bool ult_joint_world_raw(const World *w, const Entity *e, u64 hash, Vec3 *out) { return joint_world(w, e, hash, out, false); }
// A point given in the joint's own frame, in the world (ModelModule::joint_global_position_with_offset: Long-Stem Strike's CENTER, 5 up the "throw" joint)
bool ult_joint_world_offset(const World *w, const Entity *e, u64 hash, Vec3 off, Vec3 *out) { return joint_world_at(w, e, hash, off, out, true); }
static bool joint_world_at(const World *w, const Entity *e, u64 hash, Vec3 off, Vec3 *out, bool wide)
{
    const UltChar *c = ult_char(w, e);
    Mat43 m[SM_MAX_BONES];
    s16 b = ult_bone_find(c, hash);
    // one joint's matrix needs its chain only, when nothing in the pose reaches across joints (pose_world_m): not held (the thrown constraint and a
    // held victim's motion alternates read the holder), no leg IK this tick, not the Clown Kart's pinned throw joint, the wide rule off
    const u16 nj = c->skel.njoints;
    if (b >= 0 && nj && nj <= SM_MAX_BONES && ult_cext(e)->captured_by < 0 && ult_leg_ik_idle(w, e) && strcmp(c->base.name, "koopajr") &&
        (!wide || ult_wide_k(w, e) == 1.0F)) {
        u8 mask[SM_MAX_BONES];
        memset(mask, 0, nj);
        ult_joint_chain_mark(c, b, mask);
        const u32 nb = pose_world_m(w, e, m, mask);
        if ((u32)b >= nb) return false;
        *out = mat43_apply(&m[b], off);
        return true;
    }
    u32 nb = wide ? ult_pose_world(w, e, m) : pose_world_raw(w, e, m);
    if (b < 0 || (u32)b >= nb) return false;
    *out = mat43_apply(&m[b], off);
    return true;
}
