// ult_ft_master.c — Byleth's moves that the game's C++ steers (research/ultimate/status_interpreter.md section 54d).
//
// Aymr (down special, SPECIAL_LW 479): the axe's blade meets the floor (or the fighter it strikes) in the swing's 63rd motion frame and the fighter goes on to SPECIAL_LW_HIT (497) there; no
// lua of the fighter, of the axe or of the move's game script does it (the script only raises FORBID_LANDING at 60 and PIERCE_GROUND at 64, the weapon is a "pierce" weapon whose
// ground contact the C++ answers with the parent's status change; param_special_lw has the ray the check casts, ray_check_*). The three recordings that reach it agree on the frame:
// sp_master_ground 684 (479 from 621), sp_master_dhit 414 (479 from 339 plus the 12 ticks of the hit's stop), sp_master_air 837 (479 from 767, 10 ticks, the landing, 53 ticks).
// Claim ult.master.axe-ground
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_hash.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

bool ult_master_axe_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_SPECIAL_LW || e->situation != SM_GROUND || x->frame < 62.0F) return false;
    if (strcmp(ult_char(w, e)->base.name, "master") || !ult_lua_has(w, e, UST_SPECIAL_LW) || !ult_lua_has(w, e, 0x1F1)) return false;
    ult_change_status(w, e, 0x1F1);
    return true;
}

// --- The Sword of the Creator's whip (up special, SPECIAL_HI 478; claim ult.master.sword-whip) ---------------------------------------------------------------------------
// The move's script boxes (ATTACK on the fighter's `throw` joint, offsets (2, -1, -1), (0, 2, 0.75), (0, 5.5, 2), (0, 8, 3) over motion frames 16 .. 23) ride the whip's tip in the game: the
// joint's axes stay world-aligned (Y up, Z along the facing) and its place follows the whip's chain physics, which the sim does not run. The tip's place relative to the fighter is the
// same in every recording of the same situation (the ground whip of sp_master_ground 770 .. 777 equals sp_master_uhit 354 .. 359 to the third decimal whatever the fighter stands next to; the
// air whip of sp_master_air 996 .. 1003 equals sp_master_uhit_air 362 .. 369), so the tip is a table over the motion frame: forward along the facing, up, and the z the boxes show.
// A fit on those recordings (no free-physics model): the whip hit from another stance or a different fall speed would move it.
static const f32 kWhipFwd[2][8] = {
    { 8.341F, 9.395F, 9.652F, 11.736F, 13.982F, 15.758F, 16.969F, 17.542F },
    { 8.465F, 9.779F, 10.486F, 12.568F, 14.631F, 16.161F, 17.166F, 17.673F } };
static const f32 kWhipUp[2][8] = {
    { 23.809F, 28.642F, 31.802F, 37.638F, 43.359F, 47.829F, 50.899F, 52.379F },
    { 23.861F, 28.999F, 32.473F, 38.263F, 43.785F, 48.068F, 50.974F, 52.346F } };
static const f32 kWhipZ[2][8] = {
    { -0.696F, -0.512F, 0.060F, 0.035F, 0.003F, -0.018F, -0.035F, -0.049F },
    { -0.791F, -0.622F, 0.018F, -0.003F, 0.007F, -0.014F, -0.013F, -0.049F } };

bool ult_master_whip_box(World *w, Entity *e, const Hitbox *hb, Vec3 *p)
{
    const UltExt *x = ult_cext(e);
    if (x->status != UST_SPECIAL_HI || hb->bone < 0 || strcmp(ult_char(w, e)->base.name, "master")) return false;
    if (ult_char(w, e)->bone_hash[hb->bone] != ult_h40("throw")) return false;
    s32 k = (s32)(x->frame + 0.5F) - 16;
    if (k < 0 || k > 7) return false;
    int air = e->situation == SM_GROUND ? 0 : 1;
    f32 lr = (f32)e->posture.facing;
    *p = v3(e->posture.pos.x + lr * (kWhipFwd[air][k] + hb->offset.z), e->posture.pos.y + kWhipUp[air][k] + hb->offset.y, -lr * kWhipZ[air][k]);   // (the z mirrors with the facing: sp_master_hi_far_g 576 .. 582, +0.696 facing right)
    return true;
}

// --- Byleth's Sword of the Creator: the catch (claim ult.master.sword-catch) ---------------------------------------------------------------------------------------------------
// The script's first box (frame 16, angle 368, set_vec_target_pos (18, 44) over 7 frames) carries the victim up to the whip's tip; in the record where the carry is spent (the 7th step of the
// victim's damage status) the weapon's CONNECT catch takes it: the victim goes to CAPTURE_MASTER_SWORD and the holder from SPECIAL_HI to SPECIAL_HI_HIT in the same record
// (sp_master_uhit 360: Fox 72 -> 436 at y 44.01 = 0.01 + 44, Byleth 478 -> 490). The script raises FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_ENABLE_CATCH at motion frame 20; a carry cannot end
// before frame 23, so the flag is not read.
static s32 master_cval(const char *name)
{
    bool ok = false;
    u32 v = ult_lua_cval(name, &ok);
    return ok ? (s32)v : -1;
}

void ult_master_catch_tick(World *w, Entity *v)
{
    UltExt *xv = ult_ext(v);
    if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || xv->dlog.vec_n <= 0 || !xv->dlog.pull) return;
    s32 ai = xv->dlog.attacker;
    if (ai < 0 || ai >= w->nentities) return;
    // an airborne Byleth's carry is spent one record sooner (sp_master_uhit_airfa 353: the third step of the four-frame carry, Fox at the whip's tip 42.77 = 12.85 + 29.92; the ground's seven-frame carry
    // takes its seventh step, sp_master_uhit 360): claim ult.master.sword-catch
    const u32 need = (u32)xv->dlog.vec_n - (w->entities[ai].situation != SM_GROUND ? 1u : 0u);
    if (xv->status != UST_DAMAGE_AIR || xv->status_frame < need) return;
    Entity *a = &w->entities[ai];
    UltExt *xa = ult_ext(a);
    if (a->kind != SM_KIND_FIGHTER || a->game != SM_GAME_ULTIMATE || xa->status != UST_SPECIAL_HI || strcmp(ult_char(w, a)->base.name, "master")) return;
    xv->dlog.vec_n = 0;
    s32 vi = (s32)entity_index(w, v);
    // the status code's inputs: the object the whip caught (STATUS_SPECIAL_HI_INT_TARGET_OBJECT_CATEGORY / _ID and HIT_OBJECT_*), set by the weapon's C++ at the contact
    s32 icat = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_INT_TARGET_OBJECT_CATEGORY"), iid = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_INT_TARGET_OBJECT_ID");
    s32 hcat = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_INT_HIT_OBJECT_CATEGORY"), hid = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_INT_HIT_OBJECT_ID");
    s32 cat = master_cval("BATTLE_OBJECT_CATEGORY_FIGHTER");
    if (icat < 0 || iid < 0 || hcat < 0 || hid < 0 || cat < 0) return;
    (void)ult_wk_set_int(xa, (u32)icat, cat), (void)ult_wk_set_int(xa, (u32)iid, (s32)LUA_OBJID(vi));
    (void)ult_wk_set_int(xa, (u32)hcat, cat), (void)ult_wk_set_int(xa, (u32)hid, (s32)LUA_OBJID(vi));
    // the weapon's C++ flags a victim in the air: the OVERTAKE script then hits with the CATCH kind of ATTACK_ABS (angle 114, kbg 65, bkb 65), not the ground THROW one
    s32 tair = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_AIR");
    if (tair >= 0 && v->situation != SM_GROUND) (void)ult_wk_set_flag(xa, (u32)tair, true);
    if (!ult_special_catch(w, a, vi, 436)) return;
    // the catch's hit: the script's box 1 (3.0) deals its damage as a bare no-reaction hit (3.78 = 3.0 x 1.05 x 1.2), both fighters stop (claim ult.master.sword-catch)
    f32 dealt = ult_stale_damage(w, a, &a->hit.hb[1], false);
    f32 taken = dealt * ult_damage_taken_mul(w);
    v->fighter.percent += taken;
    // TARGET_HI_DAMAGE: the victim's percent after the hold's hit is 50 or more (sp_master_uhit_p44: 45.26 + 3.78 = 49.04, the CATCH kind, 114 degrees; _p45: 46.26 + 3.78 = 50.04, the THROW_MEWTWO
    // kind, 260 degrees; the round 50 sits in the bracket; claim ult.master.sword-hi-damage)
    s32 thd = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_HI_DAMAGE");
    if (thd >= 0 && v->fighter.percent >= 50.0F) (void)ult_wk_set_flag(xa, (u32)thd, true);
    HitEvent *nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)vi);
    if (nev) {
        nev->hitbox = -1;
        nev->other = -1;
        nev->damage = taken;
        nev->source = SM_HSRC_THROW;
    }
    s32 n = ult_hitstop_frames(w, v, dealt, 1.0F);
    xv->stop_damage = n > 0 ? n - 1 : 0;
    // the holder stops for hit_stop_frame_fighter: the status's main left it in STATUS_SPECIAL_HI_INT_HIT_STOP_FRAME, which the status's fix_camera line hands to Stop.set_hit_stop_frame
    s32 hsid = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_INT_HIT_STOP_FRAME"), hs = 0;
    if (hsid >= 0 && ult_wk_get_int(xa, (u32)hsid, &hs) && hs > 0) {
        xa->stop_hit = xa->stop_hit_total = hs - 1;   // (the record shows the frames less one: hit_stop_frame_fighter 19, hitlag 18)
        xa->stop_frame0 = xa->frame;
        xa->stop_age = 0;
        (void)ult_wk_set_int(xa, (u32)hsid, 0);
    }
}

// ref: lua2cpp_master SPECIAL_HI_HIT leave_stop (line 14): the hold's stop is over: the air hit pose's motion, the sword hung, the rewind
void ult_master_stop_leave(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != 490 || strcmp(ult_char(w, e)->base.name, "master")) return;
    (void)ult_lua_stop_line(w, e, 14);
    x->stop_hit_total = 0;   // (the new motion starts at its frame 0 in this record, no creep: sp_master_uhit 378)
    // the leave_stop sets STATUS_SPECIAL_HI_FLOAT_ATTACK_MUL from the chain's length (the distance of the sword article's joints sword37 and sword01 over the scale, clamped to 11.3 .. 50, lerped to
    // overtake_attack_mul_max): the article's joints are not modelled, but the whip's tip is always the first box's (18, 44) from the owner in this pose, so the length is one number: 33.5107
    // x scale, from the OVERTAKE throw's 12.890412 = 6.5 x 1.05 x 1.2 x 1.57392 (sp_master_uhit 394). Claim ult.master.sword-catch
    s32 mid = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLOAT_ATTACK_MUL");
    // wave 40d (claim ult.master.sword-air-pull): the length follows the geometry: the distance of the tip (the fighter on the whip) from a base point of the owner, in his facing and up: the base
    // is (5.6534, 12.8466) in the ground pose (the two ground recordings, 33.5107 and 33.4666) and (4.3770, 11.1500) in the air pose (three recordings, the first exact, the others within 2e-4)
    if (mid >= 0) {
        f32 len = 33.5107F;
        if (x->catch_target >= 0 && x->catch_target < w->nentities) {
            const Entity *v = &w->entities[x->catch_target];
            f32 dx = (v->posture.pos.x - e->posture.pos.x) * (f32)e->posture.facing - (x->air_start ? 4.37703F : 5.653436F);
            f32 dy = v->posture.pos.y - e->posture.pos.y - (x->air_start ? 11.149967F : 12.846639F);
            len = sm_sqrtf(dx * dx + dy * dy);
            len = len < 11.3F ? 11.3F : len > 50.0F ? 50.0F : len;
        }
        (void)ult_wk_set_float(x, (u32)mid, 1.0F + (len - 11.3F) / (50.0F - 11.3F) * (ult_vl(w, e, "param_special_hi", "overtake_attack_mul_max") - 1.0F));
    }
}

// The fighter on the whip (CAPTURE_MASTER_SWORD) stands still while the holder's stop lasts: its status frame, motion and reaction count begin the tick after the holder's stop ends
// (sp_master_uhit 360 .. 378: state_frame 0, anim_frame 0, hitstun 10 through the holder's 18 ticks of hitlag, 5 / 5 at 383). Claim ult.master.sword-catch
bool ult_master_hold_stopped(const World *w, const Entity *v)
{
    const UltExt *xv = ult_cext(v);
    if (xv->status != 0x1B4 || xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    const UltExt *xa = ult_cext(&w->entities[xv->captured_by]);
    return xa->stop_hit > 0 || xa->stopped_by_hit;
}

// --- the pull (claim ult.master.sword-catch) ---------------------------------------------------------------------------------------------------------------------------------
// ref: weapon master_sword HANG_REWIND (C++): after the hold's stop the whip winds in and drags its owner toward the fighter on the tip, the owner's place following the chain; the owner is
// put on the held fighter (8.124 above it) in the record where the chain is wound (SPECIAL_HI_OVERTAKE 491, the throw). The chain's physics are not run: in the one recording (sp_master_uhit
// 379 .. 384) the owner's places for the five records of the pull are a table, the tip being always 18 ahead and 44 up of the owner's start (the first box's set_vec_target_pos), so the table
// is relative to that start (forward along the facing, up); the winding is a fit, the length of 6 records is not read from the chain (param_special_hi rewind_speed 4.1 x scale 1.02 = 4.18 a
// record in the last three)
static const f32 kPullFwd[5] = { 1.8336F, 1.9815F, 3.4322F, 4.9120F, 6.6829F };
static const f32 kPullUp[5] = { 1.0009F, 4.5632F, 8.5677F, 12.4403F, 16.2892F };
// the air's pull (sp_master_uhit_airfa 372, 373: the owner's places from his place in the hold, forward along the facing and up)
static const f32 kAirFwd[2] = { -0.195457F, 0.420386F };
static const f32 kAirUp[2] = { -0.800087F, 2.917612F };
void ult_master_hold_tick(World *w, Entity *a)
{
    UltExt *xa = ult_ext(a);
    // (the thrown fighter's own state only when it is Ultimate's: another game's victim, a mixed match's or Half n Half's, has its own block)
    const bool v_ult = xa->catch_target >= 0 && xa->catch_target < w->nentities && w->entities[xa->catch_target].game == SM_GAME_ULTIMATE;
    if (xa->status == 491 && v_ult && xa->status_frame >= 2.0F && !strcmp(ult_char(w, a)->base.name, "master")) {
        // the thrown fighter's motion stands still for overtake_stop_frame (3) records and runs from the next
        UltExt *xv = ult_ext(&w->entities[xa->catch_target]);
        if (xv->status == UST_THROWN && xv->prev_status == 0x1B4 && xv->rate == 0.0F && xa->status_frame >= ult_vl(w, a, "param_special_hi", "overtake_stop_frame")) {
            xv->rate = 1.0F;   // (the game sets it before the tick's step: the first step of 1.0 is taken in the record the rate comes)
            xv->frame += 1.0F;
        }
    }
    if (xa->status == 491 && v_ult && !strcmp(ult_char(w, a)->base.name, "master")) {
        // SPECIAL_HI_OVERTAKE: Link.set_model_constraint_joint(top) / _target_joint(throw) puts the owner's top node on the thrown fighter's throw joint, which its thrown motion carries
        // (sp_master_uhit 384 .. 393: the owner's place is the joint's to the 1e-5; the fighter itself stands at the catch's place)
        Vec3 jp;
        if (!xa->throw_pending && ult_cext(&w->entities[xa->catch_target])->status == UST_THROWN && ult_joint_world(w, &w->entities[xa->catch_target], ult_h40("throw"), &jp)) a->posture.pos.x = jp.x, a->posture.pos.y = jp.y;
    }
    if (xa->status != 490 || !v_ult || xa->status_frame < 1.0F || strcmp(ult_char(w, a)->base.name, "master")) return;
    Entity *v = &w->entities[xa->catch_target];
    if (ult_cext(v)->status != 0x1B4) return;
    f32 f = (f32)a->posture.facing, k = xa->status_frame;
    f32 sx = v->posture.pos.x - f * 18.0F, sy = v->posture.pos.y - 44.0F;   // (the owner's place at the catch)
    if (xa->air_start) {   // (SPECIAL_HI_HIT began with Byleth off the floor)
        // the pull in the air (sp_master_uhit_airfa 372 .. 374, claim ult.master.sword-air-pull): the chain is shorter (the carry stops at (14.55, 29.92) from the owner) and the winding ends after
        // two records, the owner then on the thrown fighter's throw joint; the owner's place at the catch is where he stood in the hold, recovered from the last record's step
        if (k >= 2.0F && k <= 3.0F) sx = a->posture.pos.x - f * kAirFwd[(s32)k - 2], sy = a->posture.pos.y - kAirUp[(s32)k - 2];
        else if (k < 2.0F) sx = a->posture.pos.x, sy = a->posture.pos.y;
        if (k <= 2.0F) {
            a->posture.pos.x = sx + f * kAirFwd[(s32)k - 1];
            a->posture.pos.y = sy + kAirUp[(s32)k - 1];
            return;
        }
        ult_change_status(w, a, 491);
        Vec3 jp;
        if (ult_cext(v)->status == UST_THROWN && ult_joint_world(w, v, ult_h40("throw"), &jp)) a->posture.pos.x = jp.x, a->posture.pos.y = jp.y;
        return;
    }
    if (k <= 5.0F) {
        a->posture.pos.x = sx + f * kPullFwd[(s32)k - 1];
        a->posture.pos.y = sy + kPullUp[(s32)k - 1];
    } else {
        ult_change_status(w, a, 491);
        Vec3 jp;   // (and on the thrown fighter's throw joint from the first record)
        if (ult_cext(v)->status == UST_THROWN && ult_joint_world(w, v, ult_h40("throw"), &jp)) a->posture.pos.x = jp.x, a->posture.pos.y = jp.y;
    }
}

// ref: lua2cpp_common status_end_CaptureMasterSword: STATUS_THROWN_WORK_INT_MOTION_KIND = 0xd88a289d5 in the air (0x97eacd12e on the ground), STATUS_THROWN_WORK_INT_STOP_FRAME = the holder's
// param_special_hi overtake_stop_frame; status_Thrown_common then starts that motion at rate 0 (the previous status is CAPTURE_MASTER_SWORD) and the motion stands still for the stop frames
// (sp_master_uhit 384 .. 386: anim_rate 0, 1.0 from 387). Claim ult.master.sword-catch
bool ult_master_thrown_motion(World *w, Entity *v)
{
    UltExt *xv = ult_ext(v);
    if (xv->prev_status != 0x1B4) return false;
    ult_change_motion(w, v, v->situation == SM_GROUND ? 0x97eacd12eULL : 0xd88a289d5ULL, 0.0F, 0.0F);
    return true;
}

// ref: lua2cpp_master's overtake script: ATTACK_ABS of kind THROW (260, kbg 40) and CATCH (114, kbg 65, bkb 65), then at frame 11 ATK_HIT_ABS of the kind the flags pick: THROW for a victim on the
// ground, CATCH when FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_AIR is up and TARGET_HI_DAMAGE is not (THROW_MEWTWO with both). The sim keeps one throw record: the CATCH kind takes it
// when the flags pick it (sp_master_uhit 394: launch angle 114 degrees = 1.9897 rad, knockback 86.7). Claim ult.master.sword-catch
bool ult_master_meteor_ok(const World *w, const UltDamageLog *l)
{
    // the overtake's THROW_MEWTWO kind (260 degrees) at reaction 52.65 is DamageFly in the game and goes meteor only from a larger one (59.11 is: sp_master_uhit_p75 / _p90); the shared line is 48 (Falco's dair, 270 degrees:
    // 45.8 no, 49.6 yes). A line of 56, between the two samples, stands in for the throw's own
    if (l->source != SM_HSRC_THROW || l->attacker < 0 || l->attacker >= w->nentities) return true;
    const Entity *a = &w->entities[l->attacker];
    if (a->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, a)->base.name, "master")) return true;
    return l->reaction_frame >= 56.0F;
}

bool ult_master_abs_hi(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->status != 491 || strcmp(ult_char(w, e)->base.name, "master")) return false;
    s32 ta = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_AIR"), hd = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_HI_DAMAGE");
    bool a = false, h = false;
    if (ta < 0 || hd < 0 || !ult_wk_get_flag(x, (u32)ta, &a) || !ult_wk_get_flag(x, (u32)hd, &h)) return false;
    return a && h;
}

bool ult_master_abs_catch(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->status != 491 || strcmp(ult_char(w, e)->base.name, "master")) return false;
    s32 ta = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_AIR"), hd = master_cval("FIGHTER_MASTER_STATUS_SPECIAL_HI_FLAG_TARGET_HI_DAMAGE");
    bool a = false, h = false;
    if (ta < 0 || hd < 0 || !ult_wk_get_flag(x, (u32)ta, &a) || !ult_wk_get_flag(x, (u32)hd, &h)) return false;
    return a && !h;
}

// SPECIAL_HI_OVERTAKE's throw hit lets the fighter go where it hangs on the tip (sp_master_uhit 394: Fox at the catch's place, -36.806 / 44.010, in the record of the hit)
bool ult_master_overtake_release(const World *w, const Entity *e, const Entity *v)
{
    return ult_cext(e)->status == 491 && ult_cext(v)->prev_status == 0x1B4 && !strcmp(ult_char(w, e)->base.name, "master");
}
