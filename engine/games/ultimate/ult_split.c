// ult_split.c — Ultimate's part in split matches (sm_split.h, research/crossgame.md §18): its statuses' broad
// classes and a twin waking where the player's other body was.
#include <string.h>

#include "sm_split.h"
#include "ult_article.h"
#include "ult_game.h"
#include "ult_hit.h"
#include "ult_status.h"

// FIGHTER_STATUS_KIND ranges (ult_game.h's UST_*)
static u8 klass(const World *w, const Entity *e)
{
    (void)w;
    s32 s = ((const UltExt *)e->game_ext)->status;
    // Steve's swings, mining, building and redstone ride the movement statuses here (ult_ft_pickel.c's overlay); the game's are their own status
    // families (ATTACK_WAIT .. ATTACK_LANDING_LIGHT, SPECIAL_N1_* / N3_*, SPECIAL_LW_WAIT ..; ult_pickel_trace_lw): a swing in FALL is an aerial, not a
    // fall a swap may put to sleep or a woken body's free state (FUZZ.md §11, hnh_wake_hitbox seed 6: the nair's and up air's boxes in "FALL")
    const s32 ov = ult_pickel_overlay(e);
    if (ov == 1) return e->situation == SM_GROUND ? SM_SC_ATTACK : SM_SC_ATTACK_AIR;
    if (ov == 2) return SM_SC_SPECIAL;
    switch (s) {
    case UST_WAIT: case UST_OTTOTTO: case UST_OTTOTTO_WAIT: return SM_SC_WAIT;
    case UST_WALK: case UST_WALK_BRAKE: return SM_SC_WALK;
    case UST_DASH: return SM_SC_DASH;
    case UST_RUN: case UST_RUN_BRAKE: return SM_SC_RUN;
    case UST_TURN: case UST_TURN_DASH: case UST_TURN_RUN: case UST_TURN_RUN_BRAKE: return SM_SC_TURN;
    case UST_JUMP_SQUAT: return SM_SC_JUMPSQUAT;
    case UST_JUMP: case UST_FLY: return SM_SC_JUMP;
    case UST_JUMP_AERIAL: return SM_SC_JUMP_AIR;
    case UST_FALL: case UST_FALL_AERIAL: return SM_SC_FALL;
    case UST_FALL_SPECIAL: return SM_SC_FALL_SPECIAL;
    case UST_DEAD: case UST_STANDBY: return SM_SC_DEAD;
    case UST_REBIRTH: return SM_SC_REVIVE;
    case UST_APPEAL: return SM_SC_TAUNT;
    case UST_ENTRY: case UST_DEMO: return SM_SC_ENTRY;
    case UST_CLIFF_ROBBED: return SM_SC_DAMAGE;
    case UST_CATCHED_PICKEL_TROLLEY: return SM_SC_CAPTURE;
    default: break;
    }
    if (s >= UST_SQUAT && s <= UST_SQUAT_RV) return SM_SC_SQUAT;
    if (s >= UST_LANDING && s <= 0x1A) return SM_SC_LAND;
    if (s >= UST_GUARD_ON && s <= UST_GUARD_OFF) return SM_SC_SHIELD;
    if (s == UST_GUARD_DAMAGE) return SM_SC_SHIELD_STUN;
    if (s >= UST_ESCAPE && s <= 0x23) return SM_SC_DODGE;
    if (s >= UST_REBOUND_STOP && s <= 0x26) return SM_SC_DAMAGE;
    if (s >= UST_ATTACK && s < UST_ATTACK_AIR) return SM_SC_ATTACK;
    if (s == UST_ATTACK_AIR) return SM_SC_ATTACK_AIR;
    if (s >= UST_CATCH && s <= UST_THROW) return SM_SC_CATCH;
    if (s >= UST_CAPTURE_PULLED && s < UST_THROWN) return SM_SC_CAPTURE;
    if (s == 0xF3 || s == 0xF4) return SM_SC_CAPTURE;   // (CAPTURE_YOSHI, YOSHI_EGG: Egg Lay's tongue and egg, as Melee's CaptureYoshi and YoshiEgg)
    if (s == UST_THROWN) return SM_SC_THROWN;
    if (s >= UST_DAMAGE && s <= UST_DAMAGE_AIR) return SM_SC_DAMAGE;
    if (s >= UST_DAMAGE_FLY && s <= UST_DAMAGE_FALL) return SM_SC_DAMAGE_FLY;
    if (s > UST_DAMAGE_FALL && s < UST_PASS) return SM_SC_DOWN;     // downs, techs, shield breaks, stuns
    if (s >= UST_CLIFF_CATCH_MOVE && s <= UST_CLIFF_JUMP3) return SM_SC_LEDGE;
    if (s > UST_ENTRY) return SM_SC_SPECIAL;                        // the specials and the fighters' own statuses
    return SM_SC_OTHER;                                             // Pass, items, the specials' captures
}

static void jumps(const World *w, const Entity *e, s32 *used, s32 *max)
{
    (void)w;
    const UltExt *x = (const UltExt *)e->game_ext;
    *used = x->jump_count;
    *max = x->jump_count_max;
}

static f32 motion_end(const World *w, const Entity *e)
{
    const UltMotionDef *m = ult_motion_def(w, e, ((const UltExt *)e->game_ext)->motion);
    return m ? m->end : 0.0F;
}

static f32 motion_step(const UltExt *x) { return x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F); }

// The motion steps (motion_update's; a change's skip is cleared before it runs) until the frame reaches `target`,
// at least 1.
static s32 steps_to(const UltExt *x, f32 target)
{
    f32 f = x->frame, step = motion_step(x);
    s32 k = 0;
    if (step <= 0.0F) return 4096;
    do {
        f += step;
        k++;
    } while (f < target && k < 4096);
    return k;
}

// Landing lag (frames until it can act: Landing / LandingLight at landing_frame / _light unless the early cancel is
// off (an air dodge's landing), else their motion's end; LandingAttackAir's and LandingFallSpecial's motion's end),
// the squat's frames (its exec's frame + rate reaching the end), hitstun (the reaction count, its speed-up
// counted) and tumble (research/crossgame.md §18.3).
static void carry(const World *w, const Entity *e, SplitCarry *c)
{
    const UltExt *x = (const UltExt *)e->game_ext;
    s32 s = x->status;
    f32 end = motion_end(w, e);
    if (s == UST_LANDING || s == UST_LANDING_LIGHT) {
        if (x->motion_ended || ult_sflag(x, ULT_SF_0C)) {
            c->kind = SM_SCARRY_IDLE;   // (actionable)
            return;
        }
        c->kind = SM_SCARRY_LAND;
        if (x->sf[0] != 0.0F) {
            c->land = SM_SLAND_SPECIAL;
            c->frames = steps_to(x, end);
            return;
        }
        f32 stiff = ult_fp(w, e, s == UST_LANDING ? "landing_frame" : "landing_frame_light");
        s32 a = steps_to(x, stiff), b = steps_to(x, end);
        c->land = SM_SLAND_NORMAL;
        c->frames = a < b ? a : b;
        return;
    }
    if (s == UST_LANDING_ATTACK_AIR || s == UST_LANDING_FALL_SPECIAL) {
        if (x->motion_ended || end <= 0.0F) return;
        c->kind = SM_SCARRY_LAND;
        c->land = s == UST_LANDING_ATTACK_AIR ? SM_SLAND_AIR : SM_SLAND_SPECIAL;
        c->frames = steps_to(x, end);
        return;
    }
    if (s == UST_JUMP_SQUAT) {   // (jump_squat_exec, before the step: end <= frame + rate)
        f32 f = x->frame, step = motion_step(x);
        s32 n = 1;
        while (!(end <= f + x->rate) && n < 4096) f += step, n++;
        c->kind = SM_SCARRY_JUMPSQUAT;
        c->frames = n;
        return;
    }
    if (s == UST_PASS) {   // (waiting to drop through: the twin's wait, or its fall without its floor)
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    bool flinch = s == UST_DAMAGE || s == UST_DAMAGE_AIR, fly = ULT_DFLY(s) || s == UST_DAMAGE_FLY_ROLL;
    if (!flinch && !fly && s != UST_DAMAGE_FALL) return;
    s32 left = s == UST_DAMAGE_FALL ? 0 : ult_damage_split_left((World *)w, e);
    if (flinch && left <= 0) {
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    c->kind = SM_SCARRY_DAMAGE;
    c->tumble = !flinch;
    c->frames = left;
    c->kb = (Vec2){ x->en[ULT_KE_DAMAGE].speed[0], x->en[ULT_KE_DAMAGE].speed[1] };
    c->self = e->situation == SM_GROUND ? (Vec2){ 0.0F, 0.0F }
                                         : (Vec2){ x->en[ULT_KE_CONTROL].speed[0], x->en[ULT_KE_GRAVITY].speed[1] };
}

// The motion set to reach its end in exactly n steps: half a step short at its rate, slowed when that is fewer
// than n frames away.
static void motion_left(World *w, Entity *e, s32 n)
{
    UltExt *x = ult_ext(e);
    f32 end = motion_end(w, e);
    if (end <= 0.0F) return;
    f32 mul = x->rate_mul > 0.0F ? x->rate_mul : 1.0F;
    f32 rate = x->rate > 0.0F ? x->rate : 1.0F, half = (f32)(n < 1 ? 1 : n) - 0.5F;
    if (half * rate * mul > end) rate = end / (half * mul);
    f32 f = end - half * rate * mul;
    x->rate = rate;
    x->frame = x->prev_frame = f < 0.0F ? 0.0F : f;
    x->motion_ended = 0;
}

static void timers(Entity *e, const SplitCarry *c)
{
    HitBody *b = &e->hit.body;
    b->intangible = c->intangible;
    b->invincible = c->invincible;
    b->timed = (u8)(SM_HURT_NORMAL + (b->intangible > 0 ? 2 : b->invincible > 0 ? 1 : 0));
}

// A fighter put down somewhere holds nobody and is held by nobody: both ends of a grab it was in let go, the other one
// to its Wait or Fall (as SSB64's wake does). A link left behind kept the next grab between the two from catching (the
// held fighter still marked captured: Mario's grab of Fox whiffed, Yoshi's Egg Lay missed), where the game's place lets
// it go and the next grab catches again (divergence ult.playtest.place-capture-stale, now closed).
static void wake_release(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const s8 me = (s8)entity_index(w, e);
    if (x->catch_target >= 0 && x->catch_target < w->nentities) {
        Entity *v = &w->entities[x->catch_target];
        x->catch_target = -1;
        if (v->game != e->game) {
            xg_let_go(w, e, v, XREL_DROP);   // held across games (sm_xhit.h): its own game lets it go
        } else if (ult_ext(v)->captured_by == me) {
            UltExt *xv = ult_ext(v);
            xv->captured = 0;
            xv->captured_by = -1;
            xv->capture_timer = 0;
            ult_change_status(w, v, v->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        }
    }
    if (x->captured_by >= 0 && x->captured_by < w->nentities) {
        Entity *g = &w->entities[x->captured_by];
        if (g->game == e->game && ult_ext(g)->catch_target == me) {
            UltExt *xg = ult_ext(g);
            xg->catch_target = -1;
            xg->throw_pending = 0;
            ult_change_status(w, g, g->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        }
    }
    x->catch_target = x->captured_by = -1;
    x->captured = 0;
    x->capture_timer = 0;
    x->throw_pending = 0;
}

static void wake(World *w, Entity *e, const SplitWake *k)
{
    UltExt *x = ult_ext(e);
    wake_release(w, e);
    e->posture.pos = e->posture.pos_prev = k->pos;
    e->posture.facing = k->placed ? ult_spcmd_place_facing(w, e, k->facing) : k->facing;   // (Ryu, Ken, Terry, Kazuya: Wait's main of the place's frame may turn them)
    x->lr_prev = (s8)e->posture.facing;
    e->fighter.percent = k->percent;
    e->fighter.hitlag = e->fighter.hitstun = 0;
    e->fighter.fastfall = false;
    x->input_enabled = 1;
    x->sit_none = 0;
    // the carried speed (what the new status's kinetic setup sums, ult_change_kinetic): the control energy's x,
    // the gravity's y
    for (int i = 0; i < ULT_KE_COUNT; i++) {
        memset(x->en[i].speed, 0, sizeof x->en[i].speed);
        x->en[i].has_disp = 0;
    }
    x->en_on = 0;
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    x->en[ULT_KE_CONTROL].speed[0] = k->vel.x;
    x->en[ULT_KE_GRAVITY].speed[1] = k->grounded ? 0.0F : k->vel.y;
    ult_env_spawn(w, e);   // its body shape and the floor under it
    const SplitCarry *c = &k->carry;
    timers(e, c);
    x->stop_damage = x->stop_hit = x->stop_hit_total = 0;
    x->reaction_frame = 0.0F;
    x->speed_up = 0;
    if (k->grounded) {
        if (e->coll.floor_line < 0) e->coll.floor_line = k->floor_line;
        ult_set_situation(w, e, SM_GROUND);
        if (c->kind == SM_SCARRY_DAMAGE) {
            ult_damage_split(w, e, c->tumble, c->frames, c->kb, c->self);
        } else if (c->kind == SM_SCARRY_LAND) {
            // its own landing with the lag left as it: LandingAttackAir (as after a neutral air) for an aerial's,
            // else Landing without its early cancel (an air dodge's landing: the lag to the motion's end)
            if (c->land == SM_SLAND_AIR) x->air_kind = 0;
            x->landing_frame = 0.0F;
            ult_change_status(w, e, c->land == SM_SLAND_AIR ? UST_LANDING_ATTACK_AIR : UST_LANDING);
            if (c->land != SM_SLAND_AIR) x->sf[0] = 1.0F;
            // (the landing happened to the other body: no landing turn from the stick it last read)
            e->posture.facing = k->facing;
            x->lr_prev = (s8)k->facing;
            x->turn_frames = 0;
            motion_left(w, e, c->frames);
        } else if (c->kind == SM_SCARRY_JUMPSQUAT) {
            ult_change_status(w, e, UST_JUMP_SQUAT);
            e->posture.facing = k->facing;   // (the jump squat began on the other body: the interpreted status's stick turn must not act on this one's pad; frontend_beat)
            x->lr_prev = (s8)k->facing;
            motion_left(w, e, c->frames);
        } else {
            ult_change_status(w, e, UST_WAIT);
        }
        return;
    }
    e->coll.floor_line = -1;
    ult_set_situation(w, e, SM_AIR);
    x->jump_count = k->jumps_used;
    if (c->kind == SM_SCARRY_DAMAGE) {
        ult_damage_split(w, e, c->tumble, c->frames, c->kb, c->self);
        return;
    }
    // a place mark in the air (the playtest's / a trace script's `place`): the probe's place is the game's own WAIT request with the situation set to the
    // ground; the ground module finds no floor, so the WAIT record shows the mark with the first jump counted as spent (lost footing) and WAIT's own air
    // check makes FALL in the next record, which does not move yet (sp_gekkouga_cling_hold 301 WAIT at (-74, -40) jumps 1, 302 FALL frame 0 at the same
    // place; ult_game.c collide finishes it: the air after WAIT's first update). Claim ult.playtest.place-air
    if (k->placed && c->kind == SM_SCARRY_NONE && !k->helpless) {
        ult_set_situation(w, e, SM_GROUND);   // (as the probe: WAIT's first update sees the ground, the step's ground pass finds no floor)
        ult_change_status(w, e, UST_WAIT);
        return;
    }
    ult_change_status(w, e, k->helpless ? UST_FALL_SPECIAL : (k->jumps_used >= x->jump_count_max ? UST_FALL_AERIAL : UST_FALL));
    if (k->helpless) x->jump_count = x->jump_count_max;
}

// What the body holds in its hand, and its letting go of it before it sleeps (sm_split.h SplitRules.holds / release, research/crossgame.md §18.16)
static bool holds(World *w, const Entity *e) { return ult_item_held_peek(w, e) != NULL; }
// The Z-drop (MA_MSC_CMD_ITEM_THROW_DROP_ITEM, ult_item_drop): let go where it is, no speed
static void release(World *w, Entity *e) { ult_item_drop(w, e); }

const SplitRules kUltSplitRules = { .klass = klass, .jumps = jumps, .carry = carry, .wake = wake, .holds = holds, .release = release };
