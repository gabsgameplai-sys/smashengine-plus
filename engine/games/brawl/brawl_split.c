// brawl_split.c — Brawl's part in split matches (sm_split.h, research/crossgame.md §18): its statuses' broad
// classes and a twin waking where the player's other body was.
#include <string.h>

#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_game.h"
#include "brawl_status.h"
#include "sm_split.h"

// Fighter::Status::Kind ranges (brawl_status.c's names, brawl_action_name's)
static u8 klass(const World *w, const Entity *e)
{
    (void)w;
    s32 s = ((const BrawlExt *)e->game_ext)->status;
    if (s >= BRAWL_FIRST_OWN_STATUS && s != 0x10C && s != BST_ENTRY && s != 0x10B) return SM_SC_SPECIAL;
    switch (s) {
    case BST_WAIT: return SM_SC_WAIT;
    case BST_WALK: case BST_WALK_BRAKE: return SM_SC_WALK;
    case BST_DASH: return SM_SC_DASH;
    case BST_RUN: case BST_RUN_BRAKE: return SM_SC_RUN;
    case BST_TURN: case BST_TURN_DASH: case BST_TURN_RUN: case BST_TURN_RUN_BRAKE: return SM_SC_TURN;
    case BST_JUMP_SQUAT: return SM_SC_JUMPSQUAT;
    case BST_JUMP: return SM_SC_JUMP;
    case BST_JUMP_AERIAL: case 0x0D: return SM_SC_JUMP_AIR;
    case BST_FALL: case BST_FALL_AERIAL: return SM_SC_FALL;
    case 0x10: return SM_SC_FALL_SPECIAL;
    case 0x7C: case 0x7D: return SM_SC_WAIT;   // (Ottotto, OttottoWait)
    case 0xBD: case 0x10B: return SM_SC_DEAD;
    case 0xBE: return SM_SC_REVIVE;
    case 0x10C: return SM_SC_TAUNT;
    case BST_ENTRY: return SM_SC_ENTRY;
    default: break;
    }
    if (s >= BST_SQUAT && s <= BST_SQUAT_RV) return SM_SC_SQUAT;
    if (s >= BST_LANDING && s <= 0x19) return SM_SC_LAND;
    if (s >= 0x1A && s <= 0x1C) return SM_SC_SHIELD;
    if (s == 0x1D) return SM_SC_SHIELD_STUN;
    if (s >= 0x1E && s <= 0x21) return SM_SC_DODGE;
    if (s >= 0x22 && s <= 0x23) return SM_SC_DAMAGE;
    if (s >= 0x24 && s <= 0x32) return SM_SC_ATTACK;
    if (s == 0x33) return SM_SC_ATTACK_AIR;
    if (s >= 0x34 && s <= 0x3C) return SM_SC_CATCH;
    if (s >= 0x3D && s <= 0x41) return SM_SC_CAPTURE;
    if (s == 0xEB || s == 0xEC) return SM_SC_CAPTURE;   // (Capture_Yoshi, Yoshi_Egg: Egg Lay's tongue and egg, as Melee's CaptureYoshi and YoshiEgg)
    if (s == 0x42) return SM_SC_THROWN;
    if (s >= 0x43 && s <= 0x44) return SM_SC_DAMAGE;
    if (s >= 0x45 && s <= 0x49) return SM_SC_DAMAGE_FLY;
    if (s >= 0x4A && s <= 0x5E) return SM_SC_DOWN;     // downs, shield breaks, stuns
    if (s >= 0x5F && s <= 0x71) return SM_SC_DOWN;     // techs, wall jumps and clings, footstools
    if (s >= 0x73 && s <= 0x7B) return SM_SC_LEDGE;
    return SM_SC_OTHER;                                // Pass, items, swimming, the rest
}

// The jumps used (LA-Basic 1, claim brawl.jumps.count); most fighters have two (a fighter's own count, IC-Basic's
// multijump constant, isn't read here: an approximation of the swap's fraction, research/crossgame.md §18.8)
static void jumps(const World *w, const Entity *e, s32 *used, s32 *max)
{
    (void)w;
    *used = ((const BrawlExt *)e->game_ext)->la_int[1];
    *max = 2;
}

// The motion steps (motion_update's frame += rate) until the frame reaches `end`, 0 when it is there.
static s32 steps_to(f32 f, f32 rate, f32 end)
{
    s32 k = 0;
    if (rate <= 0.0F) return 4096;
    while (f < end && k < 4096) f += rate, k++;
    return k;
}

static bool ra(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }

// Landing lag (frames until it can act: Landing / Landing_Light's RA-Bit 16 at IC 3074 / 3073, which their exec
// tests before the motion steps unless LA-Bit 3 holds the lag to the motion's end; the others' motion's end), the
// squat's frames (its motion's end), hitstun (LA-Basic 56, spent with RA-Bit 17) and tumble (research/crossgame.md §18.3).
static void carry(const World *w, const Entity *e, SplitCarry *c)
{
    const BrawlExt *x = (const BrawlExt *)e->game_ext;
    s32 s = x->status;
    if (s == BST_LANDING || s == BST_LANDING_LIGHT) {
        if (ra(x, 16)) {
            c->kind = SM_SCARRY_IDLE;   // (actionable)
            return;
        }
        f32 g = brawl_ic_basic_f((World *)w, (Entity *)e, s == BST_LANDING ? 3074 : 3073);
        c->kind = SM_SCARRY_LAND;
        c->land = SM_SLAND_NORMAL;
        c->frames = (x->la_bit[0] & (1u << 3)) || g == -1.0F ? steps_to(x->frame, x->rate, x->end) : 1 + steps_to(x->frame, x->rate, g);
        return;
    }
    if (s == 0x18 || s == 0x19 || s == BST_JUMP_SQUAT) {
        if (x->motion_ended) return;
        c->kind = s == BST_JUMP_SQUAT ? SM_SCARRY_JUMPSQUAT : SM_SCARRY_LAND;
        c->land = s == 0x18 ? SM_SLAND_AIR : SM_SLAND_SPECIAL;
        c->frames = steps_to(x->frame, x->rate, x->end);
        return;
    }
    if (s == BST_PASS) {   // dropping through a platform: airborne, the twin's fall
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    bool flinch = s == BST_DAMAGE || s == BST_DAMAGE_AIR, fly = s == BST_DAMAGE_FLY || s == 0x46;
    if (!flinch && !fly && s != BST_DAMAGE_FALL) return;
    s32 left = s == BST_DAMAGE_FALL || ra(x, 17) ? 0 : x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME];
    if (flinch && left <= 0) {
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    c->kind = SM_SCARRY_DAMAGE;
    c->tumble = !flinch;
    c->frames = left < 0 ? 0 : left;
    c->kb = (Vec2){ x->en[BRAWL_KE_DAMAGE].speed[0], x->en[BRAWL_KE_DAMAGE].speed[1] };
    c->self = e->situation == SM_GROUND ? (Vec2){ 0.0F, 0.0F }
                                         : (Vec2){ x->en[BRAWL_KE_CONTROL].speed[0], x->en[BRAWL_KE_GRAVITY].speed[1] };
}

// A twin taking over another body's hitstun: its Damage / Damage_Air (the level by the frames left) or Damage_Fly
// (Damage_Fall once none are left), the frames as LA-Basic 56, the knockback exactly as its damage energy (not the
// launch's IC 3289 lift), its gravity's speed the fall; its control energy is off in damage, as after any hit.
static void damage_split(World *w, Entity *e, const SplitCarry *c)
{
    BrawlExt *x = brawl_ext(e);
    bool tumble = c->tumble;
    if (tumble && e->situation == SM_GROUND) brawl_set_situation(w, e, SM_AIR);
    bool air = e->situation != SM_GROUND;
    memset(&x->dmg, 0, sizeof x->dmg);
    x->dmg.attacker = -1;
    x->dmg.hurtbox = -1;
    x->dmg.hitstun = (f32)c->frames;
    x->dmg.level = (u8)(tumble ? 3 : brawl_damage_level(w, e, (f32)c->frames) > 2 ? 2 : brawl_damage_level(w, e, (f32)c->frames));
    x->dmg.lr = (f32)-e->posture.facing;
    x->dmg.launch = c->kb;
    x->dmg.flags = air ? 0 : BRAWL_DMG_GROUNDED;
    f32 brake = brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3293);
    if (tumble && c->frames <= 0) {
        brawl_change_status(w, e, BST_DAMAGE_FALL);
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 2, c->kb.x, c->kb.y, brake);
    } else {
        brawl_change_status(w, e, tumble ? BST_DAMAGE_FLY : air ? BST_DAMAGE_AIR : BST_DAMAGE);
        x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = c->frames;
        x->ra_bit[0] |= 1u << 23;   // (Damage_Fly's DI: taken when the hit launched)
        x->en[BRAWL_KE_DAMAGE].speed[0] = c->kb.x;
        x->en[BRAWL_KE_DAMAGE].speed[1] = air ? c->kb.y : 0.0F;
    }
    if (air) x->en[BRAWL_KE_GRAVITY].speed[1] = c->self.y;
}

// A landing whose lag ends after exactly n ticks: Landing_Fall_Special (its motion's end; Landing_Attack_Air keeps
// the aerial's motion here, and Landing's interrupt bit is the exec's), its frame half a step short of n steps from
// the end (slowed when that is fewer than n frames away). The squat the same way to its jump.
static void motion_left(World *w, Entity *e, s32 n)
{
    BrawlExt *x = brawl_ext(e);
    f32 rate = x->rate > 0.0F ? x->rate : 1.0F, half = (f32)(n < 1 ? 1 : n) - 0.5F;
    if (half * rate > x->end) rate = x->end / half;
    f32 f = x->end - half * rate;
    x->rate = rate;
    brawl_set_motion_frame(w, e, f < 0.0F ? 0.0F : f);
}

static void timers(Entity *e, const SplitCarry *c)
{
    HitBody *b = &e->hit.body;
    b->intangible = c->intangible;
    b->invincible = c->invincible;
    b->timed = b->intangible > 0 ? 2 : b->invincible > 0 ? 1 : 0;   // (Brawl's states: 1 invincible, 2 intangible)
}

static void wake_into(World *w, Entity *e, const SplitWake *k)
{
    BrawlExt *x = brawl_ext(e);
    e->posture.pos = e->posture.pos_prev = k->pos;
    e->posture.facing = k->facing;
    e->fighter.percent = k->percent;
    e->fighter.hitlag = e->fighter.hitstun = 0;
    e->fighter.fastfall = false;
    x->input_enabled = 1;
    // the carried speed: every energy at rest but the control's x and the gravity's y (what a status's kinetic
    // setup takes over, as a form swap's does: brawl_players.c)
    for (int i = 0; i < BRAWL_KE_COUNT; i++) memset(x->en[i].speed, 0, sizeof x->en[i].speed);
    x->en[BRAWL_KE_CONTROL].speed[0] = k->vel.x;
    x->en[BRAWL_KE_GRAVITY].speed[1] = k->grounded ? 0.0F : k->vel.y;
    brawl_env_spawn(w, e);   // its body shape and the floor under it
    const SplitCarry *c = &k->carry;
    timers(e, c);
    x->frozen = 0;
    x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = 0;
    if (k->grounded) {
        if (e->coll.floor_line < 0) e->coll.floor_line = k->floor_line;
        brawl_set_situation(w, e, SM_GROUND);
        if (c->kind == SM_SCARRY_DAMAGE) {
            damage_split(w, e, c);
            return;
        }
        if (c->kind == SM_SCARRY_LAND) {
            x->la_float[0] = 0.0F;   // (no special lag: the frames are set below)
            brawl_change_status(w, e, 0x19);
            motion_left(w, e, c->frames);
        } else if (c->kind == SM_SCARRY_JUMPSQUAT) {
            brawl_change_status(w, e, BST_JUMP_SQUAT);
            motion_left(w, e, c->frames);
        } else {
            brawl_change_status(w, e, BST_WAIT);
        }
        x->en[BRAWL_KE_CONTROL].speed[0] = k->vel.x;
        return;
    }
    e->coll.floor_line = -1;
    brawl_set_situation(w, e, SM_AIR);
    x->la_int[1] = k->jumps_used;
    if (c->kind == SM_SCARRY_DAMAGE) {
        damage_split(w, e, c);
        return;
    }
    brawl_change_status(w, e, k->helpless ? 0x10 : (k->jumps_used >= 2 ? BST_FALL_AERIAL : BST_FALL));
    if (k->helpless) x->la_int[1] = 2;
    x->en[BRAWL_KE_CONTROL].speed[0] = k->vel.x;
    x->en[BRAWL_KE_GRAVITY].speed[1] = k->vel.y;
}

// The facing carries (research/crossgame.md §18.4), but the wake's status change would lose it two ways:
// - it runs its transition check at once (brawl_change_status, as soStatusModuleImpl::changeStatus does) on the
//   controller the twin went dormant with: a stick held back then turned a body woken into its Wait. The twin acts on
//   the pad from its next tick, so the wake sees a neutral controller with an empty log; its own is put back after,
//   as it left it.
// - it ends the status the twin went dormant in, running that status's exit script: a twin that slept mid-Turn has
//   its lr reversed by Turn's. The carried facing is put back after.
static void wake(World *w, Entity *e, const SplitWake *k)
{
    BrawlExt *x = brawl_ext(e);
    BrawlPad pad = x->pad;
    s32 log_count = x->log_count, view = x->pad_view;
    memset(&x->pad, 0, sizeof x->pad);
    for (int ax = 0; ax < 2; ax++) x->pad.flick[ax] = x->pad.flick_nr[ax] = x->pad.flick_after[ax] = x->pad.hold[ax] = 254;
    for (int i = 0; i < 17; i++) x->pad.count[i][0] = x->pad.count[i][1] = 254;
    x->log_count = 0;
    x->pad_view = 0;
    wake_into(w, e, k);
    e->posture.facing = k->facing;
    // (a body woken at a floor's end teeters at once, and Ottoto's init puts it back from the end (brawl_env.c brawl_ottotto_recover): the
    // place carries instead, research/crossgame.md §18.11)
    if (x->status == 0x7C) e->posture.pos = e->posture.pos_prev = k->pos;
    x->pad = pad;
    x->log_count = log_count;
    x->pad_view = view;
}

// What the body holds in its hand, and its letting go of it before it sleeps (sm_split.h SplitRules.holds / release, research/crossgame.md §18.16)
static bool holds(World *w, const Entity *e)
{
    s32 k, wk;
    u32 tr;
    return brawl_item_held(w, e, &k, &wk, &tr);   // (ItemManage.haveItem's answer: a query)
}
static void release(World *w, Entity *e) { brawl_item_release(w, e); }

const SplitRules kBrawlSplitRules = { .klass = klass, .jumps = jumps, .carry = carry, .wake = wake, .holds = holds, .release = release };
