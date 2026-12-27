// melee_hybrid.c — Melee's hybrid fighters (sm_hybrid.h, research/crossgame.md §19): which group each motion state
// starts, the swap at a transition (Fighter_ChangeMotionState is the funnel), the handover (Melee's own Zelda <->
// Sheik handover, ftCommon_8007EFC8, as the template), the other body entering the state itself.
#include <string.h>

#include "melee_hybrid.h"
#include "melee_specials.h"
#include "sm_split.h"

#define X(e) melee_ext(e)

// --- which group a state starts (research/crossgame.md §19.2) ---------------------------------------------------

// The state's group and what entering it means. cur: the group the body is in now (a normal landing ends a move as
// its follow-up, a free state's as the landing group's start).
static u8 classify(s32 s, u8 cur, u8 *group)
{
    *group = SM_HYG_NONE;
#define START(g) return *group = (g), (u8)SM_HYR_START
#define FOLLOW(g) return *group = (g), (u8)SM_HYR_FOLLOW
    if (s >= MS_COUNT) return SM_HYR_FOLLOW;   // a fighter's own state: its special's (a hinted start is the gate's)
    if (s <= MS_REBIRTHWAIT) return SM_HYR_STAY;   // dead, asleep, the revival
    switch (s) {
    case MS_WAIT: case MS_OTTOTTO: case MS_OTTOTTOWAIT: START(SM_HYG_WAIT);
    case MS_WALKSLOW: case MS_WALKMIDDLE: case MS_WALKFAST: START(SM_HYG_WALK);
    case MS_TURN: START(SM_HYG_TURN);
    case MS_DASH: START(SM_HYG_DASH);
    case MS_RUN: case MS_RUNDIRECT: case MS_RUNBRAKE: case MS_TURNRUN: START(SM_HYG_RUN);
    case MS_KNEEBEND: case MS_JUMPAERIALF: case MS_JUMPAERIALB: START(SM_HYG_JUMP);
    case MS_JUMPF: case MS_JUMPB: FOLLOW(SM_HYG_JUMP);   // (the squat's)
    case MS_PASS: START(SM_HYG_AIR);
    case MS_SQUAT: case MS_SQUATWAIT: case MS_SQUATRV: START(SM_HYG_CROUCH);
    case MS_LANDING:
        if (hybrid_group_free(cur)) START(SM_HYG_LANDING);
        return SM_HYR_FOLLOW;   // (a move's landing: an aerial's auto-cancel)
    case MS_LANDINGFALLSPECIAL: return SM_HYR_FOLLOW;
    case MS_ATTACK11: START(SM_HYG_JAB);
    case MS_ATTACKDASH: START(SM_HYG_DASH_ATTACK);
    case MS_ATTACKHI3: START(SM_HYG_UTILT);
    case MS_ATTACKLW3: START(SM_HYG_DTILT);
    case MS_ATTACKHI4: START(SM_HYG_USMASH);
    case MS_ATTACKLW4: START(SM_HYG_DSMASH);
    case MS_ATTACKAIRN: START(SM_HYG_NAIR);
    case MS_ATTACKAIRF: START(SM_HYG_FAIR);
    case MS_ATTACKAIRB: START(SM_HYG_BAIR);
    case MS_ATTACKAIRHI: START(SM_HYG_UAIR);
    case MS_ATTACKAIRLW: START(SM_HYG_DAIR);
    case MS_GUARDON: START(SM_HYG_SHIELD);
    case MS_GUARD: case MS_GUARDOFF: FOLLOW(SM_HYG_SHIELD);
    case MS_CATCH: case MS_CATCHDASH: START(SM_HYG_GRAB);
    case MS_ESCAPEF: case MS_ESCAPEB: START(SM_HYG_ROLL);
    case MS_ESCAPEN: START(SM_HYG_SPOTDODGE);
    case MS_ESCAPEAIR: START(SM_HYG_AIRDODGE);
    case MS_CLIFFCATCH: START(SM_HYG_LEDGE);
    case MS_APPEALSR: case MS_APPEALSL: START(SM_HYG_TAUNT);
    case MS_ENTRY: case MS_ENTRYSTART: case MS_ENTRYEND: return SM_HYR_STAY;
    default: break;
    }
    if (s >= MS_FALL && s <= MS_FALLAERIALB) START(SM_HYG_AIR);
    if (s >= MS_ATTACKS3HI && s <= MS_ATTACKS3LW) START(SM_HYG_FTILT);
    if (s >= MS_ATTACKS4HI && s <= MS_ATTACKS4LW) START(SM_HYG_FSMASH);
    if (s >= MS_DAMAGEHI1 && s <= MS_DAMAGEFLYROLL) START(SM_HYG_DAMAGE);
    if (s >= MS_CAPTUREPULLEDHI && s <= MS_CAPTUREJUMP) return SM_HYR_STAY;   // held
    if (s >= MS_THROWNF && s <= 243) return SM_HYR_STAY;                      // thrown
    if (s >= 266 && s < MS_ENTRY) return SM_HYR_STAY;                         // the specials' captures and throws
    return SM_HYR_FOLLOW;   // jab 2/3/rapid, landing lags, special fall, the grab's and the ledge's sub-states,
                            // shield stun, downs and techs, shield break, rebounds, items
#undef START
#undef FOLLOW
}

// The common free states a transition can hand to another body through that body's own entry (a passive
// transition: an animation's end, a landing, running off an edge, a ledge catch, leaving the revival platform).
static bool has_entry(s32 s)
{
    return s == MS_WAIT || s == MS_OTTOTTO || s == MS_OTTOTTOWAIT || (s >= MS_FALL && s <= MS_FALLAERIALB) || s == MS_LANDING ||
           s == MS_SQUATWAIT || s == MS_RUN || s == MS_CLIFFCATCH;
}

void melee_hybrid_hint(World *w, Entity *e, u8 group)
{
    HybridPlayer *hp = hybrid_active(w, e);
    if (hp) hp->hint = group;
}

static bool held(const Entity *e)
{
    const MeleeExt *x = melee_cext(e);
    return x->h.victim >= 0 || x->h.thrown_owner >= 0 || x->h.pending_owner >= 0;
}

bool melee_hybrid_motion(World *w, Entity *e, s32 msid)
{
    HybridPlayer *hp = hybrid_active(w, e);
    if (!hp) return false;
    if (hp->swapping) return true;   // this body handed over in this callback: the rest of its change is dropped
    u8 hint = hp->hint, g;
    hp->hint = 0;
    s32 port = e->fighter.port;
    const HybridDef *d = hybrid_def(w, port);
    u8 role = classify(msid, hp->cur, &g);
    s32 raw = hybrid_raw_owner(d, msid), owner;
    if (hint && msid >= MS_COUNT) role = SM_HYR_START, g = hint;   // a gate starting the fighter's own move
    if (raw >= 0) {
        role = SM_HYR_START;
        owner = raw;
    } else {
        if (role == SM_HYR_STAY) {
            hp->cur = SM_HYG_NONE;
            return false;
        }
        if (role == SM_HYR_FOLLOW) {
            if (g != SM_HYG_NONE && hybrid_group_free(g) && hybrid_group_free(hp->cur)) hp->cur = g;
            return false;
        }
        owner = hybrid_owner(w, port, g);
    }
    hp->cur = g;
    if (hp->quiet || owner < 0 || owner == e->fighter.body) return false;
    if (g == SM_HYG_DAMAGE) {   // the hit is this body's; the swap waits for the hitlag (hybrid_step)
        hp->defer = (u8)(1 + owner);
        return false;
    }
    // never mid-hold, nor outside the body's own callbacks (another fighter's code putting it somewhere)
    if (held(e) || !hp->phase) return false;
    // a passive transition goes to the other body only through that body's own entry for the state
    if (hp->phase != MELEE_HY_INTERRUPT && !has_entry(msid)) return false;
    hp->swapping = (u8)(1 + owner);
    hp->msid = msid;
    return true;
}

// --- the handover -----------------------------------------------------------------------------------------------

// ftCommon_8007EFC8 (melee_transform) and what a hybrid carries besides (research/crossgame.md §19.3): `dst` takes
// `src`'s place, velocity, input, collision, percent, timers and credit, and becomes the player's active body.
static void handover(World *w, Entity *src, Entity *dst)
{
    s32 jumps = hybrid_handover(w, src, dst);   // (dst is the active body now)
    MeleeExt *s = X(src), *d = X(dst);
    melee_reset_body(w, dst);
    dst->posture.pos = src->posture.pos;
    dst->posture.pos_prev = src->posture.pos_prev;
    d->pos_delta = s->pos_delta;
    d->prev_pos = s->prev_pos;
    dst->posture.facing = src->posture.facing;
    d->facing_prev = src->posture.facing;
    dst->fighter.percent = src->fighter.percent;
    dst->kin = src->kin;   // every channel: the self velocities, the knockback still decaying, the pushes
    dst->situation = src->situation;
    dst->fighter.fastfall = src->fighter.fastfall;
    dst->fighter.jumps_used = jumps;
    d->walljump_used = s->walljump_used;
    d->x2227_b0 = s->x2227_b0;
    d->ledge_cooldown = s->ledge_cooldown;
    d->rebirth_ko = s->rebirth_ko;
    d->in = s->in;
    dst->input = src->input;
    // the credit for a KO (dmg.x18c4_source_ply) and the combo bookkeeping
    d->h.source = s->h.source;
    d->h.time_since_hit = s->h.time_since_hit;
    d->h.combo_timer = s->h.combo_timer;
    d->h.combo_victim = s->h.combo_victim;
    d->h.combo_move = s->h.combo_move;
    d->h.combo_count = s->h.combo_count;
    // shield health as a fraction of the most: Melee's is the common x260 for every fighter, so it carries as is
    dst->hit.shield.health = src->hit.shield.health;
    // timed intangibility and invincibility (a respawn's)
    dst->hit.body.intangible = src->hit.body.intangible;
    dst->hit.body.invincible = src->hit.body.invincible;
    dst->hit.body.timed = src->hit.body.timed;
    // ft_800849EC: mpCopyCollData
    dst->coll = src->coll;
    d->ecb_desired = s->ecb_desired;
    d->coll_last = s->coll_last;
    d->coll_cur = s->coll_cur;
    d->env_flags = s->env_flags;
    d->ecb_locked = s->ecb_locked;
    d->ecb_lock = s->ecb_lock;
    d->ledge_left = s->ledge_left;
    d->ledge_right = s->ledge_right;
    d->coll_facing = s->coll_facing;
    d->cliff_hold = s->cliff_hold;
    dst->pose.bone[0].t = dst->posture.pos;
}

// The free common states another body can stand in for a rerun of the interrupt (its gates are the ones the
// active body's state ran).
static bool primeable(s32 s)
{
    return s == MS_WAIT || (s >= MS_WALKSLOW && s <= MS_RUNBRAKE) || (s >= MS_KNEEBEND && s <= MS_FALLAERIALB) ||
           (s >= MS_SQUAT && s <= MS_LANDING) || s == MS_GUARDON || s == MS_GUARD || s == MS_OTTOTTO || s == MS_OTTOTTOWAIT;
}

// dst stands where `was` stood before its interrupt: the same free state at the same frame (its vars, the script's
// flags, the interrupt window), else its wait or its fall.
static void prime(World *w, Entity *dst, const Entity *was)
{
    s32 s = was->sm.id;
    const MeleeExt *x = melee_cext(was);
    if (primeable(s)) {   // (its situation came with the handover: the state's own)
        melee_change_motion(w, dst, s, MF_KEEP_FASTFALL | MF_UPDATE_CMD, x->anim_frame, x->anim_rate, -1.0F);
        dst->sm.frame = was->sm.frame;
        memcpy(dst->sm.vars, was->sm.vars, sizeof dst->sm.vars);
        memcpy(dst->sm.script_flags, was->sm.script_flags, sizeof dst->sm.script_flags);
        X(dst)->anim_frame = x->anim_frame;
        X(dst)->allow_interrupt = x->allow_interrupt;
        return;
    }
    if (dst->situation == SM_GROUND) {
        melee_wait_enter(w, dst, 0.0F);
        return;
    }
    if (dst->situation == SM_LEDGE) melee_to_air(dst);
    melee_fall_enter(w, dst);
}

static _Thread_local Entity s_was;   // the active body as it was before its interrupt (one callback's scratch)

static HybridPlayer *begin(World *w, Entity *e, u8 phase)
{
    HybridPlayer *hp = hybrid_active(w, e);
    if (!hp) return NULL;
    hp->phase = phase;
    if (phase == MELEE_HY_INTERRUPT) s_was = *e;
    return hp;
}

void melee_hybrid_begin(World *w, Entity *e, u8 phase) { (void)begin(w, e, phase); }

void melee_hybrid_end(World *w, Entity *e, u8 phase)
{
    HybridPlayer *hp = hybrid_active(w, e);
    if (!hp || hp->phase != phase) return;
    hp->phase = 0;
    if (!hp->swapping) return;
    s32 to = hp->swapping - 1, msid = hp->msid;
    hp->swapping = 0;
    hp->msid = 0;
    Entity *d = player_body(w, e->fighter.port, to);
    if (!d || d == e) return;
    hp->quiet = 1;
    if (phase == MELEE_HY_INTERRUPT && !has_entry(msid)) {
        // a decision (a move, a jump, a dodge, a shield): the body is put back as it was before its interrupt, the
        // other takes its place in the same free state and its own interrupt decides with the same input
        *e = s_was;
        handover(w, e, d);
        prime(w, d, &s_was);
        const StateDef *sd = entity_state(w, d);
        if (sd && sd->interrupt) sd->interrupt(w, d);
    } else {
        // a passive transition: the other body takes the state as it is now and enters it through its own entry
        handover(w, e, d);
        melee_hybrid_enter(w, d, msid);
    }
    hp->quiet = 0;
    hp->woke = phase;
}

bool melee_hybrid_skip(World *w, const Entity *e, u8 phase)
{
    HybridPlayer *hp = hybrid_active(w, e);
    return hp && hp->woke == phase;
}

// --- the game's hooks (HybridRules) -----------------------------------------------------------------------------

static void jumps(const World *w, const Entity *e, s32 *used, s32 *max)
{
    *used = e->fighter.jumps_used;
    *max = (s32)ATTR((World *)w, (Entity *)e, max_jumps);
}

// A mapped damage group: once out of hitlag, the hitstun carries to `to` as a split's twin takes it (§18.11).
extern const SplitRules kMeleeSplitRules;
static bool defer(World *w, Entity *e, Entity *to)
{
    if (X(e)->h.in_hitlag || held(e)) return false;
    SplitCarry c;
    memset(&c, 0, sizeof c);
    kMeleeSplitRules.carry(w, e, &c);
    if (c.kind != SM_SCARRY_DAMAGE) return true;   // (the hitstun is spent: nothing left to hand over)
    HybridPlayer *hp = hybrid_active(w, e);
    handover(w, e, to);
    hp->quiet = 1;
    melee_damage_split(w, to, c.tumble, c.frames, c.kb, c.self);
    hp->quiet = 0;
    hp->cur = SM_HYG_DAMAGE;
    hp->deferred++;
    return true;
}

const HybridRules kMeleeHybridRules = { .defer = defer, .jumps = jumps };
