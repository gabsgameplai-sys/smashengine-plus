// sm4sh_cargo.c — Donkey Kong's cargo carry (Smash 4).
//
// His forward throw lifts the held fighter onto his shoulders (ThrowF's script has a Throw_Specifier and no
// Throw_Applier); he then walks, turns, jumps and falls with it, and throws it with ThrowFF / FB / FHi / FLw. Ported
// from the statuses of his MSC (donkey.mscsb: his CatchWait override script_2311 picks status 0x160 for the forward
// throw; 0x160 .. 0x16E are scripts 2362 .. 2424) and the held fighter's common ones (0xBF .. 0xC1, scripts 1670 ..
// 1696 of every fighter's file). Claims sm4sh.donkey.cargo-statuses, sm4sh.donkey.cargo-anims; what is not ported is
// divergence sm4sh.donkey.cargo.
//
// Carrier                                   Held fighter
//   0x160 ShoulderStart (ThrowF)              0xBF ShoulderedDonkeyStart (the thrower's ThrownF) -> 0xC0 at its end
//   0x161 ShoulderWait, 0x162 Walk, 0x163 Turn 0xC0 ShoulderedDonkey (the thrower's ThrownZitabata, looped)
//   0x164 / 0x165 JumpSquat (stick / button), 0x166 Jump, 0x167 Fall, 0x168 Landing, 0x169 Pass (through a platform)
//   0x16B .. 0x16E ThrowFF, FB, FHi, FLw      0xC1 ShoulderedDonkeyThrown (the thrower's ThrownFF ..), let go by the throw's hit
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_motion.h"
#include "sm4sh_status.h"

// common params (fighter_param_common) the scripts read: the throw's stick thresholds (script_2360), the stick jump
// (script_2361), the short hop's stick (script_2385)
enum { CP_THROW_STICK_X = 0x31, CP_THROW_HI_Y = 0x34, CP_THROW_LW_Y = 0x35, CP_MINI_JUMP_Y = 0x22, CP_PASS_STICK_Y = 0x66, CP_PASS_FLICK = 0x67 };
enum { FP_TURN_FRAME = 0x4F };   // fighter_param 0x3000004F: the turn's facing flips after this many frames (script_2379 / 2380)
enum { M_WAIT, M_WALK_SLOW, M_WALK_MIDDLE, M_WALK_FAST, M_TURN, M_JUMP_SQUAT, M_JUMP, M_FALL, M_LANDING, M_THROW_FF, M_N };
static const char *const kMotion[M_N] = { "ShoulderWait", "ShoulderWalkSlow", "ShoulderWalkMiddle", "ShoulderWalkFast", "ShoulderTurn",
                                         "ShoulderJumpSquat", "ShoulderJump", "ShoulderFall", "ShoulderLanding", "ThrowFF" };

static void request(Entity *e, s32 s) { sm4sh_ext(e)->next_status = s; }
static f32 lr(const Entity *e) { return (f32)e->posture.facing; }

// The motion kind of that name in the fighter's table (by motion.mtable's hash, an animated one), or -1.
static s32 motion_named(const World *w, const Entity *e, const char *name)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    u32 h = sm4sh_crc32_lower(name);
    for (u32 i = 0; i < c->nmotions; i++)
        if (c->motions[i].hash == h && c->motions[i].clip) return (s32)i;
    return -1;
}

static bool is_donkey(const World *w, const Entity *e) { return e->kind == SM_KIND_FIGHTER && !strcmp(sm4sh_char(w, e)->base.name, "donkey"); }

bool sm4sh_cargo_able(const World *w, const Entity *g) { return is_donkey(w, g) && motion_named(w, g, kMotion[M_WAIT]) >= 0; }

bool sm4sh_cargo_status(const World *w, const Entity *e, s32 s)
{
    return s >= S4ST_DK_SHOULDER_START && s <= S4ST_DK_SHOULDER_THROW_LW && s != S4ST_DK_SHOULDER_PASS + 1 && is_donkey(w, e);   // (0x16A: no status of the carry goes to it)
}

bool sm4sh_cargo_held_status(s32 s) { return s == S4ST_SHOULDERED_START || s == S4ST_SHOULDERED || s == S4ST_SHOULDERED_THROWN; }

static bool throw_status(s32 s) { return s >= S4ST_DK_SHOULDER_THROW_F && s <= S4ST_DK_SHOULDER_THROW_LW; }

// The hold's timer runs on through the carry (claim sm4sh.donkey.cargo-statuses: no status of the carry reads an escape of
// its own; the catch module's timer, sm4sh_hold_tick, is what ends a hold)
#define CARGO_HOLD_BASE 131.0F
#define CARGO_HOLD_PER_PERCENT 5.0F

bool sm4sh_cargo_timed(const World *w, const Entity *e) { return sm4sh_cargo_status(w, e, sm4sh_cext(e)->status) && !throw_status(sm4sh_cext(e)->status); }

// ref: donkey.mscsb script_2311 (his CatchWait: the forward throw goes to 0x160, not to Throw); the held fighter to 0xBF
void sm4sh_cargo_start(World *w, Entity *g, Entity *v)
{
    // the carry holds longer than the grab: 131 + 5 x the percent ticks from the first CatchWait tick (the same timer, the mash counting the
    // same: Fox let go at 545 / 1045 at 0 / 100 percent from 414, sp_donkey_cargo_wait / _wait100; claim sm4sh.donkey.cargo-time)
    sm4sh_ext(g)->hold_limit = (s16)(CARGO_HOLD_BASE + CARGO_HOLD_PER_PERCENT * v->fighter.percent + 0.001F);
    sm4sh_change_status(w, g, S4ST_DK_SHOULDER_START);
    sm4sh_ext(v)->thrown_chr = (s8)g->fighter.chr;
    sm4sh_change_status(w, v, S4ST_SHOULDERED_START);
}

static Entity *held(World *w, Entity *g)
{
    s32 t = sm4sh_cext(g)->catch_target;
    return t >= 0 && t < w->nentities && w->entities[t].game == SM_GAME_SM4SH ? &w->entities[t] : NULL;
}

bool sm4sh_cargo_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (status) {
    case S4ST_SHOULDERED_START:   // ref: msc script_1670 (pre: air, kinetic 0x33), 1671 (ThrownF; its end -> 0xC0)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, S4M_THROWN_F, 0.0F, 1.0F);
        return true;
    case S4ST_SHOULDERED:   // ref: msc script_1675, 1677 (ShoulderedDonkey, 0x96)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, S4M_SHOULDERED, 0.0F, 1.0F);
        return true;
    case S4ST_SHOULDERED_THROWN:   // ref: msc script_1680, 1681 (the motion the carrier's throw names: set with the status, cargo_throw)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        return true;
    default:
        break;
    }
    if (!sm4sh_cargo_status(w, e, status)) return false;
    switch (status) {
    case S4ST_DK_SHOULDER_START:   // ref: script_2363 (pre: ground, kinetic 0xF), 2364 (ThrowF at rate 1)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        x->throw_set = 0;   // (before the motion: its script's frame-0 Throw_Specifier runs with the change)
        sm4sh_change_motion(w, e, S4M_THROW_F, 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_WAIT:   // ref: script_2368, 2369
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_WAIT]), 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_WALK: {   // ref: script_2372 (kinetic 0xE), 2376 (the common walk's init, script_768, with his three motions)
        const s32 k[3] = { motion_named(w, e, kMotion[M_WALK_SLOW]), motion_named(w, e, kMotion[M_WALK_MIDDLE]), motion_named(w, e, kMotion[M_WALK_FAST]) };
        sm4sh_change_kinetic(w, e, S4KT_MOTION_LOOP);
        sm4sh_walk_init_with(w, e, k);
        break;
    }
    case S4ST_DK_SHOULDER_TURN:   // ref: script_2378 (kinetic 0x35), 2379 (the turn frame into float 0x1000007, flag 0xF off, ShoulderTurn)
        sm4sh_change_kinetic(w, e, S4KT_TURN);
        x->sf[1] = sm4sh_fp(w, e, FP_TURN_FRAME);
        sm4sh_sflag_set(x, S4_SF_0F, false);
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_TURN]), 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_JUMP_SQUAT: case S4ST_DK_SHOULDER_JUMP_SQUAT_B:   // ref: script_2383 / 2388, 2384
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_sflag_set(x, S4_SF_JUMP_MINI, false);
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_JUMP_SQUAT]), 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_JUMP:   // ref: script_2391 (air, kinetic JUMP: set by the squat's last frame, as the common JumpSquat), 2392
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_JUMP]), 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_FALL:   // ref: script_2395 (air, kinetic 0x13), 2396
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_FALL]), 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_PASS:   // ref: script_2403 (pre: air, kinetic 0x13), 2404: the floor dropped through (GroundModule 0x2715), then the fall's init (2396)
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        e->coll.ignore_line = e->coll.floor_line;
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_FALL]), 0.0F, 1.0F);
        break;
    case S4ST_DK_SHOULDER_LANDING:   // ref: script_2399, 2400
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, motion_named(w, e, kMotion[M_LANDING]), 0.0F, 1.0F);
        break;
    default: {   // the throws: ref script_2362 (the motion ThrowFF + k), 2413 / 2416 .. (pre), 2409 (it plays at rate 1), 2411 (the held
                 // fighter's ShoulderedDonkeyThrown motion 0x99 + k)
        s32 k = status - S4ST_DK_SHOULDER_THROW_F;
        s32 ff = motion_named(w, e, kMotion[M_THROW_FF]);
        sm4sh_change_kinetic(w, e, e->situation == SM_AIR ? S4KT_SPECIAL_AIR : S4KT_SPECIAL_GROUND);   // (thrown from the air too: script_2410's kinetics)
        x->throw_set = 0;   // (before the motion: its script's frame-0 Throw_Specifier runs with the change)
        x->attack_instance++;
        if (ff >= 0) sm4sh_change_motion(w, e, ff + k, 0.0F, 1.0F);
        Entity *v = held(w, e);
        if (v) {
            sm4sh_change_status(w, v, S4ST_SHOULDERED_THROWN);
            sm4sh_change_motion(w, v, S4M_SHOULDERED_THROWN_F + k, 0.0F, 1.0F);
        }
        break;
    }
    }
    return true;
}

bool sm4sh_cargo_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_cargo_held_status(x->status)) return true;
    if (!sm4sh_cargo_status(w, e, x->status)) return false;
    switch (x->status) {
    case S4ST_DK_SHOULDER_WALK: {   // ref: script_2377 (the common walk's exec, script_770)
        const s32 k[3] = { motion_named(w, e, kMotion[M_WALK_SLOW]), motion_named(w, e, kMotion[M_WALK_MIDDLE]), motion_named(w, e, kMotion[M_WALK_FAST]) };
        sm4sh_walk_exec_with(w, e, k);
        break;
    }
    case S4ST_DK_SHOULDER_TURN:   // ref: script_2380: the count runs down, then the facing flips once
        if (x->sf[1] >= 0.0F) {
            x->sf[1] -= 1.0F;
        } else if (!sm4sh_sflag(x, S4_SF_0F)) {
            sm4sh_sflag_set(x, S4_SF_0F, true);
            e->posture.facing = -e->posture.facing;
        }
        break;
    case S4ST_DK_SHOULDER_JUMP_SQUAT: case S4ST_DK_SHOULDER_JUMP_SQUAT_B: {   // ref: script_2385 (the short hop), then the common squat's take-off
        if (x->status == S4ST_DK_SHOULDER_JUMP_SQUAT_B ? !(x->pad.button & 0x4) : x->pad.stick[1] < sm4sh_cp(w, e, CP_MINI_JUMP_Y))
            sm4sh_sflag_set(x, S4_SF_JUMP_MINI, true);
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        if (m && x->frame + x->rate >= m->end) {
            sm4sh_set_situation(w, e, SM_AIR);
            sm4sh_change_kinetic(w, e, S4KT_JUMP);
        }
        break;
    }
    default:
        // the throws: ref script_2410: a situation change switches the kinetics, 6 on the ground, 0xA in the air
        if (throw_status(x->status)) {
            s32 kt = e->situation == SM_AIR ? S4KT_SPECIAL_AIR : S4KT_SPECIAL_GROUND;
            if (x->kinetic_type != kt) sm4sh_change_kinetic(w, e, kt);
        }
        break;
    }
    return true;
}

// ref: script_2360: A or B throws, by the stick: forward / back past common 0x31 (ThrowFF / FB), up past 0x34 (FHi), down past
// 0x35 (FLw), neutral ThrowFF
static bool throws(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!(x->pad.trigger & 0x3)) return false;
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    s32 s = S4ST_DK_SHOULDER_THROW_F;
    if (sm_absf(sx) >= sm4sh_cp(w, e, CP_THROW_STICK_X) && sx * lr(e) != 0.0F) s = sx * lr(e) > 0.0F ? S4ST_DK_SHOULDER_THROW_F : S4ST_DK_SHOULDER_THROW_F + 1;
    else if (sy >= sm4sh_cp(w, e, CP_THROW_HI_Y)) s = S4ST_DK_SHOULDER_THROW_F + 2;
    else if (sy <= sm4sh_cp(w, e, CP_THROW_LW_Y)) s = S4ST_DK_SHOULDER_THROW_F + 3;
    sm4sh_pad_clear_commands(e);
    request(e, s);
    return true;
}

// ref: script_2370 / 2374: the stick down past common 0x66 within common 0x67 frames of its flick, on a floor that can be dropped
// through (GroundModule 0xE), drops through it with the fighter held (0x169)
static bool passes(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_GROUND || !(e->coll.floor_flags & SM_SURF_PASS)) return false;
    if (x->pad.stick[1] > sm4sh_cp(w, e, CP_PASS_STICK_Y) || (f32)x->pad.flick[1] >= sm4sh_cp(w, e, CP_PASS_FLICK)) return false;
    request(e, S4ST_DK_SHOULDER_PASS);
    return true;
}

// ref: script_2361: the jump button on the ground (0x165), or the stick flicked up past common 0x1F within 0x20 frames with
// tap jump on (0x164)
static bool jumps(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_GROUND) return false;
    if (x->pad.trigger & 0x4) { request(e, S4ST_DK_SHOULDER_JUMP_SQUAT_B); return true; }
    if (x->pad.stick[1] >= sm4sh_cp(w, e, SM4SH_CP_JUMP_STICK_Y) && (f32)x->pad.flick[1] < sm4sh_cp(w, e, SM4SH_CP_JUMP_FLICK_Y) && (x->pad.button & 0x8000)) {
        request(e, S4ST_DK_SHOULDER_JUMP_SQUAT);
        return true;
    }
    return false;
}

// The hold's time-out in the carry: the carrier lets go as from CatchWait (CatchCut on the ground, Fall in the air), the held
// fighter CaptureCut (sm4sh_hold_cut's rule; divergence sm4sh.donkey.cargo: the game's escape from the carry is not read)
static bool cut(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (throw_status(x->status)) return false;   // (the throw lets go itself)
    Entity *v = held(w, e);
    if (!v) {   // nothing held any more (hit away, KO'd): the carry ends
        request(e, e->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
        return true;
    }
    if (x->hold_t <= x->hold_limit) return false;
    request(e, e->situation == SM_GROUND ? S4ST_CATCH_CUT : S4ST_FALL);
    sm4sh_cargo_let_go(w, e, v);
    x->catch_target = -1;
    return true;
}

// The carried fighter let go of (the hold's time-out, the victim's mash, or its carrier hit out of the carry): ThrowF's released-grab
// hit (Throw_Specifier 1: 6, its damage alone), then CaptureCut in the air from where it rides on the shoulders, whether the carrier
// stands or not (sp_donkey_cargo_mash 470, _wait 545: Fox at 79.32, 13.06 over Donkey Kong's CatchCut on the floor; claim
// sm4sh.donkey.cargo-release); the hit out of the carry is not recorded and is taken as the same release
void sm4sh_cargo_let_go(World *w, Entity *g, Entity *v)
{
    sm4sh_release_damage(w, g, v);
    sm4sh_set_situation(w, v, SM_AIR);
    sm4sh_capture_cut(w, g, v);
}

bool sm4sh_cargo_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (x->status) {
    case S4ST_SHOULDERED_START:   // ref: msc script_1672: the motion's end -> 0xC0
        if (x->motion_ended) request(e, S4ST_SHOULDERED);
        return true;
    case S4ST_SHOULDERED: case S4ST_SHOULDERED_THROWN:
        return true;
    default:
        break;
    }
    if (!sm4sh_cargo_status(w, e, x->status)) return false;
    bool air = e->situation == SM_AIR;
    f32 s = x->pad.stick[0] * lr(e);
    if (x->status != S4ST_DK_SHOULDER_START && cut(w, e)) return true;
    switch (x->status) {
    case S4ST_DK_SHOULDER_START:   // ref: script_2365: the motion's end -> Wait on the ground, Fall in the air
        if (held(w, e) == NULL) { request(e, air ? S4ST_FALL : S4ST_WAIT); break; }
        if (x->motion_ended) request(e, air ? S4ST_DK_SHOULDER_FALL : S4ST_DK_SHOULDER_WAIT);
        break;
    case S4ST_DK_SHOULDER_WAIT:   // ref: script_2370
        if (throws(w, e) || jumps(w, e) || passes(w, e)) break;
        if (air) { request(e, S4ST_DK_SHOULDER_FALL); break; }
        if (s <= sm4sh_cp(w, e, SM4SH_CP_TURN_STICK_X)) request(e, S4ST_DK_SHOULDER_TURN);
        else if (s >= sm4sh_cp(w, e, SM4SH_CP_WALK_STICK_X)) request(e, S4ST_DK_SHOULDER_WALK);
        break;
    case S4ST_DK_SHOULDER_WALK:   // ref: script_2374
        if (throws(w, e) || jumps(w, e) || passes(w, e)) break;
        if (air) { request(e, S4ST_DK_SHOULDER_FALL); break; }
        if (s < sm4sh_cp(w, e, SM4SH_CP_WALK_STICK_X)) request(e, S4ST_DK_SHOULDER_WAIT);
        break;
    case S4ST_DK_SHOULDER_TURN:   // ref: script_2381
        if (throws(w, e) || jumps(w, e)) break;
        if (air) request(e, S4ST_DK_SHOULDER_FALL);
        else if (x->motion_ended) request(e, S4ST_DK_SHOULDER_WAIT);
        break;
    case S4ST_DK_SHOULDER_JUMP_SQUAT: case S4ST_DK_SHOULDER_JUMP_SQUAT_B:   // ref: script_2386
        if (x->motion_ended || air) request(e, S4ST_DK_SHOULDER_JUMP);
        else throws(w, e);
        break;
    case S4ST_DK_SHOULDER_JUMP:   // ref: script_2393: the motion's end -> Fall (the landing is Fall's)
        if (throws(w, e)) break;
        if (x->motion_ended) request(e, S4ST_DK_SHOULDER_FALL);
        break;
    case S4ST_DK_SHOULDER_FALL: case S4ST_DK_SHOULDER_PASS:   // ref: script_2397 (the pass's main is the fall's)
        if (throws(w, e)) break;
        if (!air) request(e, S4ST_DK_SHOULDER_LANDING);
        break;
    case S4ST_DK_SHOULDER_LANDING:   // ref: script_2401
        if (air) request(e, S4ST_DK_SHOULDER_FALL);
        else if (x->motion_ended) request(e, S4ST_DK_SHOULDER_WAIT);
        break;
    default:   // the throws: ref script_2410: the motion's end -> Wait on the ground, Fall in the air
        if (x->motion_ended) request(e, air ? S4ST_FALL : S4ST_WAIT);
        break;
    }
    return true;
}
