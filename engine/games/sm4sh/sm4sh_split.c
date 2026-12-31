// sm4sh_split.c — Smash 4's part in split matches (sm_split.h, research/crossgame.md §18): its statuses' broad
// classes and a twin waking where the player's other body was.
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_weapon.h"
#include "sm4sh_fighters.h"
#include "sm4sh_status.h"
#include "sm_split.h"
#include "sm_xhit.h"

// FIGHTER_STATUS_KIND ranges (sm4sh_game.h's S4ST_*: Ultimate's order up to the throws, then shifted)
static u8 klass(const World *w, const Entity *e)
{
    (void)w;
    s32 s = ((const Sm4shExt *)e->game_ext)->status;
    switch (s) {
    case S4ST_WAIT: case S4ST_OTTOTTO: case S4ST_OTTOTTO_WAIT: return SM_SC_WAIT;
    case S4ST_WALK: case S4ST_WALK_BRAKE: return SM_SC_WALK;
    case S4ST_DASH: return SM_SC_DASH;
    case S4ST_RUN: case S4ST_RUN_BRAKE: return SM_SC_RUN;
    case S4ST_TURN: case S4ST_TURN_DASH: case S4ST_TURN_RUN: case S4ST_TURN_RUN_BRAKE: return SM_SC_TURN;
    case S4ST_JUMP_SQUAT: return SM_SC_JUMPSQUAT;
    case S4ST_JUMP: case S4ST_FLY: return SM_SC_JUMP;
    case S4ST_JUMP_AERIAL: return SM_SC_JUMP_AIR;
    case S4ST_FALL: case S4ST_FALL_AERIAL: return SM_SC_FALL;
    case S4ST_FALL_SPECIAL: return SM_SC_FALL_SPECIAL;
    case S4ST_DEAD: case S4ST_STANDBY: return SM_SC_DEAD;
    case S4ST_REBIRTH: return SM_SC_REVIVE;
    case S4ST_APPEAL: return SM_SC_TAUNT;
    case S4ST_ENTRY: case S4ST_CREATED: return SM_SC_ENTRY;
    case S4ST_CLIFF_ROBBED: return SM_SC_DAMAGE;
    default: break;
    }
    if (s >= S4ST_SQUAT && s <= S4ST_SQUAT_RV) return SM_SC_SQUAT;
    if (s >= S4ST_LANDING && s <= 0x1A) return SM_SC_LAND;
    if (s >= S4ST_GUARD_ON && s <= S4ST_GUARD_OFF) return SM_SC_SHIELD;
    if (s == S4ST_GUARD_DAMAGE) return SM_SC_SHIELD_STUN;
    if (s >= S4ST_ESCAPE && s <= S4ST_ESCAPE_AIR) return SM_SC_DODGE;
    if (s >= S4ST_REBOUND_STOP && s <= S4ST_REBOUND) return SM_SC_DAMAGE;
    if (s >= S4ST_ATTACK && s < S4ST_ATTACK_AIR) return SM_SC_ATTACK;
    if (s == S4ST_ATTACK_AIR) return SM_SC_ATTACK_AIR;
    if ((s >= S4ST_CATCH && s <= S4ST_THROW) || s == S4ST_THROW_KIRBY) return SM_SC_CATCH;
    if (s >= S4ST_CAPTURE_PULLED && s < S4ST_THROWN) return SM_SC_CAPTURE;
    if (s == 0xEC || s == 0xED) return SM_SC_CAPTURE;   // (Egg Lay's tongue and egg, as Melee's CaptureYoshi and YoshiEgg)
    if (s == S4ST_SHOULDERED_START || s == S4ST_SHOULDERED) return SM_SC_CAPTURE;   // (Donkey Kong's cargo carry: sm4sh_cargo.c)
    if (s == S4ST_SHOULDERED_THROWN) return SM_SC_THROWN;
    if (s == S4ST_THROWN) return SM_SC_THROWN;
    if (s >= S4ST_DAMAGE && s <= S4ST_DAMAGE_AIR) return SM_SC_DAMAGE;
    if (s >= S4ST_DAMAGE_FLY && s <= S4ST_DAMAGE_FALL) return SM_SC_DAMAGE_FLY;
    if (s > S4ST_DAMAGE_FALL && s < S4ST_PASS) return SM_SC_DOWN;     // downs, techs, shield breaks, stuns
    if (s >= S4ST_CLIFF_CATCH_MOVE && s <= S4ST_CLIFF_JUMP3) return SM_SC_LEDGE;
    if (s > S4ST_ENTRY) return SM_SC_SPECIAL;                         // the fighters' own (their MSC statuses)
    return SM_SC_OTHER;                                               // Pass, items, the specials' captures
}

static void jumps(const World *w, const Entity *e, s32 *used, s32 *max)
{
    (void)w;
    const Sm4shExt *x = (const Sm4shExt *)e->game_ext;
    *used = x->jump_count;
    *max = x->jump_count_max;
}

static f32 motion_end(const World *w, const Entity *e)
{
    const Sm4shExt *x = (const Sm4shExt *)e->game_ext;
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    return m && m->clip ? m->end : x->end_override;
}

// The motion steps (motion_update's frame += rate * speed; a change's first tick skipped) until the frame passes
// `target` (strictly when `strict`), at least 1.
static s32 steps_to(const Sm4shExt *x, f32 target, bool strict)
{
    f32 f = x->frame, step = x->rate * x->frame_speed;
    bool skip = x->motion_changed != 0;
    s32 k = 0;
    if (step <= 0.0F) return 4096;
    do {
        if (skip) skip = false;
        else f += step;
        k++;
    } while ((strict ? f <= target : f < target) && k < 4096);
    return k;
}

// Landing lag (frames until it can act: Landing / LandingLight past fighter_param 40 / 39 or their motion's end;
// LandingAttackAir's and LandingFallSpecial's motion's end), the squat's frames (its exec's frame + rate reaching the
// end), hitstun and tumble (research/crossgame.md §18.3).
static void carry(const World *w, const Entity *e, SplitCarry *c)
{
    const Sm4shExt *x = (const Sm4shExt *)e->game_ext;
    s32 s = x->status;
    f32 end = motion_end(w, e);
    if (s == S4ST_LANDING || s == S4ST_LANDING_LIGHT) {
        f32 stiff = sm4sh_fp(w, e, s == S4ST_LANDING ? SM4SH_FP_LANDING_HEAVY : SM4SH_FP_LANDING_LIGHT);
        if (x->frame > stiff || x->motion_ended) {
            c->kind = SM_SCARRY_IDLE;   // (actionable)
            return;
        }
        s32 a = steps_to(x, stiff, true), b = steps_to(x, end, false);
        c->kind = SM_SCARRY_LAND;
        c->land = SM_SLAND_NORMAL;
        c->frames = a < b ? a : b;
        return;
    }
    if (s == S4ST_LANDING_ATTACK_AIR || s == S4ST_LANDING_FALL_SPECIAL) {
        if (x->motion_ended || end <= 0.0F) return;
        c->kind = SM_SCARRY_LAND;
        c->land = s == S4ST_LANDING_ATTACK_AIR ? SM_SLAND_AIR : SM_SLAND_SPECIAL;
        c->frames = steps_to(x, end, false);
        return;
    }
    if (s == S4ST_JUMP_SQUAT) {   // (jump_squat_exec, before the step: frame + rate >= end)
        f32 f = x->frame, step = x->rate * x->frame_speed;
        bool skip = x->motion_changed != 0;
        s32 n = 1;
        while (!(f + x->rate >= end) && n < 4096) {
            if (skip) skip = false;
            else f += step;
            n++;
        }
        c->kind = SM_SCARRY_JUMPSQUAT;
        c->frames = x->sf[7] != 0.0F ? 1 : n;
        return;
    }
    if (s == S4ST_PASS) {   // (waiting to drop through: the twin's wait, or its fall without its floor)
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    bool flinch = s == S4ST_DAMAGE || s == S4ST_DAMAGE_AIR, fly = s == S4ST_DAMAGE_FLY;
    if (!flinch && !fly && s != S4ST_DAMAGE_FALL) return;
    s32 left = s == S4ST_DAMAGE_FALL ? 0 : x->hitstun;
    if (flinch && left <= 0) {
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    c->kind = SM_SCARRY_DAMAGE;
    c->tumble = !flinch;
    c->frames = left < 0 ? 0 : left;
    c->kb = (Vec2){ x->en[S4_KE_DAMAGE].speed[0], x->en[S4_KE_DAMAGE].speed[1] };
    c->self = e->situation == SM_GROUND ? (Vec2){ 0.0F, 0.0F }
                                         : (Vec2){ x->en[S4_KE_CONTROL].speed[0], x->en[S4_KE_GRAVITY].speed[1] };
}

// The motion set to reach its end in exactly n steps (the first one not skipped): half a step short at its rate,
// slowed when that is fewer than n frames away.
static void motion_left(World *w, Entity *e, s32 n)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 end = motion_end(w, e);
    if (end <= 0.0F) return;
    if (x->frame_speed <= 0.0F) x->frame_speed = 1.0F;
    f32 rate = x->rate > 0.0F ? x->rate : 1.0F, half = (f32)(n < 1 ? 1 : n) - 0.5F;
    if (half * rate * x->frame_speed > end) rate = end / (half * x->frame_speed);
    f32 f = end - half * rate * x->frame_speed;
    x->rate = rate;
    x->frame = x->prev_frame = f < 0.0F ? 0.0F : f;
    x->motion_changed = 0;
    x->motion_ended = 0;
}

static void timers(Entity *e, const SplitCarry *c)
{
    HitBody *b = &e->hit.body;
    b->intangible = c->intangible;
    b->invincible = c->invincible;
    b->timed = (u8)(SM_HURT_NORMAL + (b->intangible > 0 ? 2 : b->invincible > 0 ? 1 : 0));
}

// A fighter put down somewhere holds nobody and is held by nobody: both ends of a grab it was in let go, the other one to its Wait or
// Fall (as Ultimate's wake does, ult_split.c wake_release). The held one's flag outlived the fuzzer's place before: Dedede inhaled by
// Dedede and put down kept `captured` for good, never moved again (its env update skipped) and grabbed nobody (fuzz, sm4sh frozen_air).
static void wake_release(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s8 me = (s8)entity_index(w, e);
    if (x->catch_target >= 0 && x->catch_target < w->nentities) {
        Entity *v = &w->entities[x->catch_target];
        x->catch_target = -1;
        if (v->game != e->game) {
            xg_let_go(w, e, v, XREL_DROP);   // held across games (sm_xhit.h): its own game lets it go
        } else if (v->kind == SM_KIND_FIGHTER && sm4sh_ext(v)->captured_by == me) {
            Sm4shExt *xv = sm4sh_ext(v);
            xv->captured = 0;
            xv->captured_by = -1;
            sm4sh_change_status(w, v, v->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
        }
    }
    if (x->captured_by >= 0 && x->captured_by < w->nentities) {
        Entity *g = &w->entities[x->captured_by];
        if (g->game == e->game && g->kind == SM_KIND_FIGHTER && sm4sh_ext(g)->catch_target == me) {
            Sm4shExt *xg = sm4sh_ext(g);
            xg->catch_target = -1;
            xg->throw_pending = 0;
            sm4sh_change_status(w, g, g->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
        }
    }
    x->catch_target = x->captured_by = -1;
    x->captured = 0;
    x->throw_pending = 0;
}

static void wake(World *w, Entity *e, const SplitWake *k)
{
    Sm4shExt *x = sm4sh_ext(e);
    wake_release(w, e);
    x->sit_none = 0;   // (put down in play: a body placed out of its KO's Dead keeps no 'out of the stage' flag, as Rebirth clears it)
    e->posture.pos = e->posture.pos_prev = k->pos;
    e->posture.facing = k->facing;
    e->fighter.percent = k->percent;
    e->fighter.hitlag = e->fighter.hitstun = 0;
    e->fighter.fastfall = false;
    x->input_enabled = 1;
    // the carried speed (what the new status's kinetic setup sums): the control energy's x, the gravity's y
    for (int i = 0; i < S4_KE_COUNT; i++) memset(x->en[i].speed, 0, sizeof x->en[i].speed);
    x->en_on = 1u << S4_KE_CONTROL | 1u << S4_KE_GRAVITY;
    x->en[S4_KE_CONTROL].speed[0] = k->vel.x;
    x->en[S4_KE_GRAVITY].speed[1] = k->grounded ? 0.0F : k->vel.y;
    sm4sh_env_spawn(w, e);   // its body shape and the floor under it
    const SplitCarry *c = &k->carry;
    timers(e, c);
    x->stop_victim = x->stop_attack = 0;
    x->hitstun = 0;
    if (k->grounded) {
        if (e->coll.floor_line < 0) e->coll.floor_line = k->floor_line;
        sm4sh_set_situation(w, e, SM_GROUND);
        if (c->kind == SM_SCARRY_DAMAGE) {
            sm4sh_damage_split(w, e, c->tumble, c->frames, c->kb, c->self);
        } else if (c->kind == SM_SCARRY_LAND) {
            // its own landing with the lag left as it: LandingAttackAir (as after a neutral air) for an aerial's,
            // LandingFallSpecial otherwise (the lag to its motion's end)
            if (c->land == SM_SLAND_AIR) x->air_kind = 0;
            sm4sh_change_status(w, e, c->land == SM_SLAND_AIR ? S4ST_LANDING_ATTACK_AIR : S4ST_LANDING_FALL_SPECIAL);
            motion_left(w, e, c->frames);
        } else if (c->kind == SM_SCARRY_JUMPSQUAT) {
            sm4sh_change_status(w, e, S4ST_JUMP_SQUAT);
            motion_left(w, e, c->frames);
        } else {
            sm4sh_change_status(w, e, S4ST_WAIT);
        }
        return;
    }
    e->coll.floor_line = -1;
    sm4sh_set_situation(w, e, SM_AIR);
    // (in the air the ground jump is spent, as leaving the ground spends it: sm4sh_set_situation; a jump count of 0
    // there would play Fly's motion 0x23, which the multi-jumpers' tables mostly lack)
    x->jump_count = k->jumps_used > 1 ? k->jumps_used : 1;
    if (c->kind == SM_SCARRY_DAMAGE) {
        sm4sh_damage_split(w, e, c->tumble, c->frames, c->kb, c->self);
        return;
    }
    sm4sh_change_status(w, e, k->helpless ? S4ST_FALL_SPECIAL : (k->jumps_used >= x->jump_count_max ? S4ST_FALL_AERIAL : S4ST_FALL));
    if (k->helpless) x->jump_count = x->jump_count_max;
}

// What the body holds in its hand, and its letting go of it before it sleeps (sm_split.h SplitRules.holds / release, research/crossgame.md §18.16)
static bool holds(World *w, const Entity *e) { return sm4sh_item_held(w, e); }   // (Link's bomb, Peach's turnip or a match item)
// The Z-drop's let-go (no speed, from the hand): Link's bomb, Peach's turnip, a match item
static void release(World *w, Entity *e)
{
    if (sm4sh_artl_bomb_held(w, e)) sm4sh_artl_bomb_drop(w, e);
    else if (sm4sh_artp_turnip_held(w, e)) sm4sh_artp_turnip_drop(w, e);
    else if (sm4sh_item_of(w, e)) sm4sh_item_zdrop(w, e);
}

const SplitRules kSm4shSplitRules = { .klass = klass, .jumps = jumps, .carry = carry, .wake = wake, .holds = holds, .release = release };
