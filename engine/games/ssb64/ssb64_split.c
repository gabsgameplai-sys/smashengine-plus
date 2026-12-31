// ssb64_split.c — SSB64's part in split matches (sm_split.h, research/crossgame.md §18): its statuses' broad
// classes and a twin waking where the player's other body was.
#include "sm_env.h"
#include "sm_split.h"
#include "ssb64_states.h"

#define ST_FALLSPECIAL 58          // nFTCommonStatusFallSpecial (ssb64_ft_tmpl.c)
#define ST_LANDINGFALLSPECIAL 59

static u8 klass(const World *w, const Entity *e)
{
    s32 s = e->sm.id;
    // each fighter's own statuses: its Appear ones are the match start's entrance (ssb64_entry.c)
    if (s >= SSB64_ST_SPECIALSTART) return ssb64_entry_state(ssb64_char(w, e)->base.kind, s) ? SM_SC_ENTRY : SM_SC_SPECIAL;
    if (s <= 6) return SM_SC_DEAD;
    if (s <= SSB64_ST_REBIRTHWAIT) return SM_SC_REVIVE;
    switch (s) {
    case SSB64_ST_WAIT: case SSB64_ST_OTTOTTO: case SSB64_ST_OTTOTTOWAIT: return SM_SC_WAIT;
    case SSB64_ST_WALKSLOW: case SSB64_ST_WALKMIDDLE: case SSB64_ST_WALKFAST: case 14: return SM_SC_WALK;
    case SSB64_ST_DASH: return SM_SC_DASH;
    case SSB64_ST_RUN: case SSB64_ST_RUNBRAKE: return SM_SC_RUN;
    case SSB64_ST_TURN: case SSB64_ST_TURNRUN: return SM_SC_TURN;
    case SSB64_ST_KNEEBEND: case SSB64_ST_GUARDKNEEBEND: return SM_SC_JUMPSQUAT;
    case SSB64_ST_JUMPF: case SSB64_ST_JUMPB: return SM_SC_JUMP;
    case SSB64_ST_JUMPAERIALF: case SSB64_ST_JUMPAERIALB: return SM_SC_JUMP_AIR;
    case SSB64_ST_FALL: case SSB64_ST_FALLAERIAL: return SM_SC_FALL;
    case SSB64_ST_SQUAT: case SSB64_ST_SQUATWAIT: case SSB64_ST_SQUATRV: return SM_SC_SQUAT;
    case SSB64_ST_LANDINGLIGHT: case SSB64_ST_LANDINGHEAVY: case ST_LANDINGFALLSPECIAL: return SM_SC_LAND;
    case ST_FALLSPECIAL: return SM_SC_FALL_SPECIAL;
    case SSB64_ST_GUARDON: case SSB64_ST_GUARD: case SSB64_ST_GUARDOFF: return SM_SC_SHIELD;
    case SSB64_ST_GUARDSETOFF: return SM_SC_SHIELD_STUN;
    case SSB64_ST_ESCAPEF: case SSB64_ST_ESCAPEB: return SM_SC_DODGE;
    case SSB64_ST_APPEAL: return SM_SC_TAUNT;
    case SSB64_ST_REBOUNDWAIT: case SSB64_ST_REBOUND: case SSB64_ST_STOPCEIL: return SM_SC_DAMAGE;
    default: break;
    }
    if (s >= SSB64_ST_DAMAGEHI1 && s <= SSB64_ST_DAMAGEE2) return SM_SC_DAMAGE;
    if (s >= SSB64_ST_DAMAGEFLYHI && s <= SSB64_ST_DAMAGEFALL) return SM_SC_DAMAGE_FLY;
    if (s >= SSB64_ST_DOWNBOUNCED && s <= SSB64_ST_PASSIVE) return SM_SC_DOWN;
    if (s >= SSB64_ST_CLIFFCATCH && s <= SSB64_ST_CLIFFESCAPESLOW2) return SM_SC_LEDGE;
    if (s >= SSB64_ST_SHIELDBREAKFLY && s <= SSB64_ST_FURAFURA) return SM_SC_DAMAGE;
    if (s >= SSB64_ST_CATCH && s <= SSB64_ST_THROWB) return SM_SC_CATCH;
    if (s >= SSB64_ST_CAPTUREPULLED && s < SSB64_ST_THROWNCOMMON) return SM_SC_CAPTURE;   // and the specials' captures
    if (s >= SSB64_ST_THROWNCOMMON && s < SSB64_ST_APPEAL) return SM_SC_THROWN;
    if (s >= SSB64_ST_ATTACK11 && s <= SSB64_ST_ATTACKLW4) return SM_SC_ATTACK;
    if (s >= SSB64_ST_ATTACKAIRN && s <= SSB64_ST_ATTACKAIRLW) return SM_SC_ATTACK_AIR;
    if (s >= SSB64_ST_LANDINGAIRN && s <= SSB64_ST_LANDINGAIRNULL) return SM_SC_LAND;
    return SM_SC_OTHER;   // the passes, items, the rest
}

static void jumps(const World *w, const Entity *e, s32 *used, s32 *max)
{
    *used = e->fighter.jumps_used;
    *max = (s32)ATTR((World *)w, (Entity *)e, jumps_max);
}

// The ticks until an animation's clock reaches `end` stepping by `speed` (anim_step's sum), at least 1.
static s32 steps_to(f32 t, f32 speed, f32 end)
{
    s32 k = 0;
    if (speed <= 0.0F) return 4096;
    do {
        t += speed;
        k++;
    } while (t < end && k < 4096);
    return k;
}

// Landing lag (frames until it can act: LandingLight/Heavy's interrupt at frame 4, the others' animation's end),
// the squat's frames, hitstun and tumble (research/crossgame.md §18.3).
static void carry(const World *w, const Entity *e, SplitCarry *c)
{
    const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
    s32 s = e->sm.id;
    const Clip *clip = e->anim.clip ? world_clip(w, e->anim.clip) : NULL;
    switch (s) {
    case SSB64_ST_LANDINGLIGHT: case SSB64_ST_LANDINGHEAVY:
        if (x->anim_frame >= 4.0F) c->kind = SM_SCARRY_IDLE;   // (its interrupt is open: LANDING_INTERRUPT_BEGIN)
        else c->kind = SM_SCARRY_LAND, c->land = SM_SLAND_NORMAL, c->frames = steps_to(x->anim_frame, x->anim_speed, 4.0F);
        return;
    case SSB64_ST_KNEEBEND: case SSB64_ST_GUARDKNEEBEND:
        c->kind = SM_SCARRY_JUMPSQUAT;
        c->frames = ssb64s_kneebend_left((World *)w, e);
        return;
    case SSB64_ST_PASS: case SSB64_ST_GUARDPASS:   // dropping through a platform: airborne, the twin's fall
        c->kind = SM_SCARRY_IDLE;
        return;
    default: break;
    }
    if ((s >= SSB64_ST_LANDINGAIRN && s <= SSB64_ST_LANDINGAIRNULL) || s == ST_LANDINGFALLSPECIAL) {
        if (!clip || x->anim_phase == SSB64_ANIM_DONE) return;
        c->kind = SM_SCARRY_LAND;
        c->land = s == ST_LANDINGFALLSPECIAL ? SM_SLAND_SPECIAL : SM_SLAND_AIR;
        c->frames = steps_to(x->clip_time, x->anim_speed, clip->length);
        return;
    }
    bool flinch = s >= SSB64_ST_DAMAGEHI1 && s <= SSB64_ST_DAMAGEAIR3, fly = s >= SSB64_ST_DAMAGEFLYHI && s <= SSB64_ST_DAMAGEFLYROLL;
    if (flinch || fly || s == SSB64_ST_DAMAGEFALL) {   // (not DamageE1/E2: their reaction waits for the hitlag's end)
        s32 left = s == SSB64_ST_DAMAGEFALL ? 0 : ((const SSB64DamageVars *)e->sm.vars)->hitstun_tics;
        if (flinch && left <= 0) {
            c->kind = SM_SCARRY_IDLE;   // (no hitstun left: it may act)
            return;
        }
        c->kind = SM_SCARRY_DAMAGE;
        c->tumble = !flinch;
        c->frames = left;
        Vec3 kb = e->kin.ch[KIN_KNOCKBACK], self = e->kin.ch[KIN_SELF];
        c->kb = (Vec2){ kb.x, kb.y };
        c->self = e->situation == SM_GROUND ? (Vec2){ 0.0F, 0.0F } : (Vec2){ self.x, self.y };
    }
}

// Starts a landing whose lag ends after exactly n ticks: LandingLight (its interrupt opening at frame 4) for a
// normal one, LandingAirN for an aerial's, LandingFallSpecial for a helpless or air dodge one (their motion's end);
// its clock set half a step short of n steps from there (slowed when that is fewer than n frames away).
static void landing_split(World *w, Entity *e, u8 land, s32 n)
{
    s32 st = land == SM_SLAND_AIR ? SSB64_ST_LANDINGAIRN : land == SM_SLAND_NORMAL ? SSB64_ST_LANDINGLIGHT : ST_LANDINGFALLSPECIAL;
    ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    if (st == SSB64_ST_LANDINGLIGHT) {
        *(s32 *)e->sm.vars = 1;   // (LandingVars.is_allow_interrupt)
        SSB64Ext *x = ssb64_ext(e);
        f32 rate = 1.0F, half = (f32)n - 0.5F;
        if (half > 4.0F) rate = 4.0F / half;
        f32 t = 4.0F - half * rate;
        x->anim_frame = x->clip_time = t < 0.0F ? 0.0F : t;
        x->anim_speed = rate;
        x->anim_phase = SSB64_ANIM_RUNNING;
        return;
    }
    const Clip *clip = e->anim.clip ? world_clip(w, e->anim.clip) : NULL;
    if ((!clip || clip->length <= 0.0F) && st != ST_LANDINGFALLSPECIAL) {
        ssb64_set_status(w, e, ST_LANDINGFALLSPECIAL, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
        clip = e->anim.clip ? world_clip(w, e->anim.clip) : NULL;
    }
    if (!clip || clip->length <= 0.0F) {
        ssb64s_wait_set(w, e);
        return;
    }
    SSB64Ext *x = ssb64_ext(e);
    f32 len = clip->length, rate = 1.0F, half = (f32)n - 0.5F;
    if (half * rate > len) rate = len / half;
    f32 t = len - half * rate;
    x->anim_frame = x->clip_time = t < 0.0F ? 0.0F : t;
    x->anim_speed = rate;
    x->anim_phase = SSB64_ANIM_RUNNING;
}

static void timers(Entity *e, const SplitCarry *c)
{
    HitBody *b = &e->hit.body;
    b->intangible = c->intangible;
    b->invincible = c->invincible;
    b->timed = b->intangible ? SM_HURT_INTANGIBLE : b->invincible ? SM_HURT_INVINCIBLE : SM_HURT_NORMAL;
}

// A fighter put down somewhere holds nobody and is held by nobody: both ends of a grab it was in let go (as
// ftCommonCatchCaptureSetStatusRelease does), the other one to its Wait or Fall. A link left behind made the next grab
// between the two drop itself (ftCommonCapturePulledProcCapture's lose-grip of the stale holder).
static void wake_release(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    s8 me = (s8)entity_index(w, e);
    Entity *o = ssb64_partner(w, x->catch_partner);
    if (o && ssb64_ext(o)->capture_partner == me) {
        ssb64_ext(o)->capture_partner = -1;
        ssb64s_wait_or_fall(w, o);
    }
    o = ssb64_partner(w, x->capture_partner);
    if (o && ssb64_ext(o)->catch_partner == me) {
        ssb64_ext(o)->catch_partner = -1;
        ssb64_ext(o)->capture_immune_mask = SSB64_CATCH_MASK_NONE;
        ssb64s_wait_or_fall(w, o);
    }
    Entity *xv = ssb64_xg_held(w, e, x->catch_partner);
    x->catch_partner = -1;
    if (xv) xg_let_go(w, e, xv, XREL_DROP);   // held across games (sm_xhit.h): its own game lets it go
    x->capture_partner = -1;
    x->is_catch_or_capture = 0;
    x->capture_immune_mask = SSB64_CATCH_MASK_NONE;
}

static void wake_status(World *w, Entity *e, const SplitWake *k)
{
    // A place takes the fighter out of a live status from outside, as a capture or a KO does: the status's proc_damage first
    // (ftParamStopVoiceRunProcDamage; Link's Spin Attack weapon goes with it, which a place in the move left behind for good:
    // the fuzzer's obj_stuck article kind 8, 2026-11-20)
    if (k->placed) ssb64_run_proc_damage(w, e);
    wake_release(w, e);
    ssb64s_stop_vel_all(e);
    e->posture.pos = e->posture.pos_prev = k->pos;
    e->posture.facing = k->facing;
    e->fighter.percent = (f32)(s32)(k->percent + 0.999F);   // whole, rounded up as another game's damage (§11.1)
    e->fighter.hitlag = e->fighter.hitstun = 0;
    e->fighter.fastfall = false;
    ssb64_ext(e)->damage_player = k->source;   // (KO credit: the player's last attacker, research/crossgame.md §20.4.1)
    CollState *c = &e->coll;
    c->ceil_line = c->lwall_line = c->rwall_line = c->cliff_line = c->ignore_line = -1;
    c->mask_prev = c->mask_curr = c->mask_stat = 0;
    c->floor_line = -1;
    if (k->grounded) {
        Vec2 n = { 0.0F, 1.0F };
        u32 flags = 0;
        f32 dy = 0.0F;
        if (env_floor_project(w, k->floor_line, (Vec2){ k->pos.x, k->pos.y }, &dy, &n, &flags)) {
            c->floor_line = k->floor_line;
            c->floor_normal = n;
            c->floor_flags = flags;
        }
        e->situation = SM_GROUND;
        e->fighter.jumps_used = 0;
        if (k->carry.kind == SM_SCARRY_DAMAGE) ssb64_damage_split(w, e, k->carry.tumble, k->carry.frames, k->carry.kb, k->carry.self);
        else if (k->carry.kind == SM_SCARRY_LAND) landing_split(w, e, k->carry.land, k->carry.frames);
        else if (k->carry.kind == SM_SCARRY_JUMPSQUAT) ssb64s_kneebend_split(w, e, k->carry.frames);
        else ssb64s_wait_set(w, e);
        if (k->carry.kind != SM_SCARRY_DAMAGE) S64_VEL_GROUND(e).x = k->vel.x * (f32)k->facing;   // (along the facing)
        timers(e, &k->carry);
        return;
    }
    e->situation = SM_AIR;
    // In the air the game counts the ground jump as used (ref: mpCommonSetFighterAir: jumps_used = 1); a place from the
    // ground carried 0 here, and Kirby's and Jigglypuff's air jump read its table at jumps_used - 2 (one before it).
    e->fighter.jumps_used = k->jumps_used < 1 ? 1 : k->jumps_used;
    S64_VEL_AIR(e) = (Vec3){ k->vel.x, k->vel.y, 0.0F };
    if (k->carry.kind == SM_SCARRY_DAMAGE) ssb64_damage_split(w, e, k->carry.tumble, k->carry.frames, k->carry.kb, k->carry.self);
    else if (k->helpless) ssb64_split_fallspecial(w, e);
    else ssb64s_fall_set(w, e);   // (FallAerial once its jumps are used; the air speed clamped to its own)
    timers(e, &k->carry);
}

// The twin woken where the old body stood: its joints' world matrices are put there at once. They were still where it went
// dormant until its next tick placed them, and what reads them on the swap's tick (the new status's effects: a landing's dust,
// ftParamMakeEffect on a joint) stood at the old place (the playtest of 2026-12-23: the dust on Dream Land's top platform).
static void wake(World *w, Entity *e, const SplitWake *k)
{
    wake_status(w, e, k);
    ssb64_place_joints(w, e);
}

static s32 source(const World *w, const Entity *e)
{
    (void)w;
    return ((const SSB64Ext *)e->game_ext)->damage_player;
}

// What the body holds in its hand, and its letting go of it before it sleeps (sm_split.h SplitRules.holds / release, research/crossgame.md §18.16)
static bool holds(World *w, const Entity *e) { return ssb64_held_item(w, (Entity *)e) != NULL; }   // (fp->item_gobj: a query, nothing changed)
static void release(World *w, Entity *e) { ssb64_item_drop(w, e); }   // ftSetupDropItem: let go with no speed

const SplitRules kSSB64SplitRules = { .klass = klass, .jumps = jumps, .carry = carry, .wake = wake, .source = source, .holds = holds, .release = release };
