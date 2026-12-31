// melee_split.c — Melee's part in split matches (sm_split.h, research/crossgame.md §18): its motion states'
// broad classes and a twin waking where the player's other body was.
#include "melee_env.h"
#include "melee_item.h"
#include "melee_specials.h"
#include "sm_split.h"

#define X(e) melee_ext(e)

void melee_split_place(World *w, Entity *e, s32 floor_line);   // (melee_game.c)

// ftCommon_MotionState ranges (ref: melee src/melee/ft/ftcommon / ftCommon/forward.h)
static u8 klass(const World *w, const Entity *e)
{
    (void)w;
    s32 s = e->sm.id;
    if (s >= MS_COUNT) return SM_SC_SPECIAL;   // each fighter's own states
    if (s <= MS_SLEEP) return SM_SC_DEAD;
    if (s <= MS_REBIRTHWAIT) return SM_SC_REVIVE;
    switch (s) {
    case MS_WAIT: case MS_OTTOTTO: case MS_OTTOTTOWAIT: return SM_SC_WAIT;
    case MS_WALKSLOW: case MS_WALKMIDDLE: case MS_WALKFAST: return SM_SC_WALK;
    case MS_TURN: case MS_TURNRUN: return SM_SC_TURN;
    case MS_DASH: return SM_SC_DASH;
    case MS_RUN: case MS_RUNDIRECT: case MS_RUNBRAKE: return SM_SC_RUN;
    case MS_KNEEBEND: return SM_SC_JUMPSQUAT;
    case MS_JUMPF: case MS_JUMPB: return SM_SC_JUMP;
    case MS_JUMPAERIALF: case MS_JUMPAERIALB: return SM_SC_JUMP_AIR;
    case MS_DAMAGEFALL: return SM_SC_DAMAGE_FLY;
    case MS_SQUAT: case MS_SQUATWAIT: case MS_SQUATRV: return SM_SC_SQUAT;
    case MS_LANDING: case MS_LANDINGFALLSPECIAL: return SM_SC_LAND;
    case MS_GUARDON: case MS_GUARD: case MS_GUARDOFF: return SM_SC_SHIELD;
    case MS_GUARDSETOFF: case MS_GUARDREFLECT: return SM_SC_SHIELD_STUN;
    case MS_REBOUNDSTOP: case MS_REBOUND: return SM_SC_DAMAGE;
    case MS_APPEALSR: case MS_APPEALSL: return SM_SC_TAUNT;
    case MS_ENTRY: case MS_ENTRYSTART: case MS_ENTRYEND: return SM_SC_ENTRY;
    default: break;
    }
    if (s >= MS_FALL && s <= MS_FALLAERIALB) return SM_SC_FALL;
    if (s >= MS_FALLSPECIAL && s < MS_DAMAGEFALL) return SM_SC_FALL_SPECIAL;   // FallSpecial, F, B
    if (s >= MS_ATTACK11 && s < MS_ATTACKAIRN) return SM_SC_ATTACK;
    if (s >= MS_ATTACKAIRN && s <= MS_ATTACKAIRLW) return SM_SC_ATTACK_AIR;
    if (s >= MS_LANDINGAIRN && s <= MS_LANDINGAIRLW) return SM_SC_LAND;
    if (s >= MS_DAMAGEHI1 && s <= MS_DAMAGEAIR3) return SM_SC_DAMAGE;
    if (s >= MS_DAMAGEFLYHI && s <= MS_DAMAGEFLYROLL) return SM_SC_DAMAGE_FLY;
    if (s >= MS_DOWNBOUNDU && s <= 204) return SM_SC_DOWN;               // downs, techs (PassiveWall .. Ceil)
    if (s >= MS_SHIELDBREAKFLY && s <= MS_FURAFURA) return SM_SC_DAMAGE;
    if (s >= MS_CATCH && s <= MS_THROWLW) return SM_SC_CATCH;
    if (s >= MS_CAPTUREPULLEDHI && s <= MS_CAPTUREJUMP) return SM_SC_CAPTURE;
    if (s >= MS_ESCAPEF && s <= MS_ESCAPEAIR) return SM_SC_DODGE;
    if (s >= MS_THROWNF && s <= 243) return SM_SC_THROWN;
    if (s >= 247 && s <= 251) return SM_SC_DAMAGE;                        // FlyReflect*, StopWall/Ceil, MissFoot
    if (s >= MS_CLIFFCATCH && s <= MS_CLIFFJUMPQUICK2) return SM_SC_LEDGE;
    if (s >= 266 && s < MS_ENTRY) return SM_SC_CAPTURE;                   // the specials' captures and throws
    if (s > MS_ENTRYEND) return SM_SC_DAMAGE;                             // DamageIce and the like
    return SM_SC_OTHER;                                                   // the items' states, Pass
}

static void jumps(const World *w, const Entity *e, s32 *used, s32 *max)
{
    *used = e->fighter.jumps_used;
    *max = (s32)ATTR((World *)w, (Entity *)e, max_jumps);
}

// Landing lag (frames until it can act: Landing's interrupt at normal_landing_lag when allowed, else the motion's
// end; the aerials' and LandingFallSpecial's (a wavedash's too) the motion's end), the squat's frames (to
// jump_startup_time or the motion's end), hitstun and tumble (research/crossgame.md §18.3).
static void carry(const World *w, const Entity *e, SplitCarry *c)
{
    s32 s = e->sm.id;
    if (s == MS_LANDING || s == MS_LANDINGFALLSPECIAL || (s >= MS_LANDINGAIRN && s <= MS_LANDINGAIRLW)) {
        f32 target = melee_anim_end(e);
        if (s == MS_LANDING && melee_landing_allowed(e)) {
            target = ATTR((World *)w, (Entity *)e, normal_landing_lag);
            if (X((Entity *)e)->anim_frame >= target) {
                c->kind = SM_SCARRY_IDLE;   // (its interrupt is open)
                return;
            }
        }
        s32 n = melee_split_anim_steps(e, target);
        if (n <= 0) return;
        c->kind = SM_SCARRY_LAND;
        c->land = s == MS_LANDING ? SM_SLAND_NORMAL : s == MS_LANDINGFALLSPECIAL ? SM_SLAND_SPECIAL : SM_SLAND_AIR;
        c->frames = n;
        return;
    }
    if (s == MS_KNEEBEND) {
        c->kind = SM_SCARRY_JUMPSQUAT;
        c->frames = melee_split_anim_steps(e, ATTR((World *)w, (Entity *)e, jump_startup_time));
        return;
    }
    if (s == MS_PASS) {   // dropping through a platform: airborne and free, the twin's fall
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    bool flinch = s >= MS_DAMAGEHI1 && s <= MS_DAMAGEAIR3, fly = s >= MS_DAMAGEFLYHI && s <= MS_DAMAGEFLYROLL;
    if (!flinch && !fly && s != MS_DAMAGEFALL) return;
    f32 hs = s == MS_DAMAGEFALL ? 0.0F : melee_damage_split_hitstun(e);
    s32 left = (s32)hs;
    if ((f32)left < hs) left++;   // (the counter takes 1 a frame: whole frames left)
    if (flinch && left <= 0) {
        c->kind = SM_SCARRY_IDLE;
        return;
    }
    c->kind = SM_SCARRY_DAMAGE;
    c->tumble = !flinch;
    c->frames = left;
    Vec3 kb = e->kin.ch[KIN_KNOCKBACK], self = e->kin.ch[KIN_SELF];
    c->kb = (Vec2){ kb.x, kb.y };
    c->self = e->situation == SM_GROUND ? (Vec2){ 0.0F, 0.0F } : (Vec2){ self.x, self.y };
}

static void timers(Entity *e, const SplitCarry *c)
{
    HitBody *b = &e->hit.body;
    b->intangible = c->intangible;
    b->invincible = c->invincible;
    b->timed = b->intangible ? SM_HURT_INTANGIBLE : b->invincible ? SM_HURT_INVINCIBLE : SM_HURT_NORMAL;
}

// A fighter woken in the middle of a grab (a playtest's or the fuzzer's place, sim_place_fighter; a swap) parts the pair
// first, as a grab's own end does (ftCo_800DC920: both sides' links cleared). Otherwise the links outlive the grab: the
// other fighter, put somewhere else, still names it as its hitlag partner and victim (a placed Ice Climber stood frozen
// in DamageFlyTop for good once its old victim hit it: fuzzer PB-X-MELEE, melee --interact all, pstadium).
static bool grab_state(const Entity *e)
{
    s32 s = e->sm.id;
    return (s >= MS_CATCH && s <= MS_THROWLW) || (s >= MS_CAPTUREPULLEDHI && s <= MS_CAPTUREJUMP);
}
static void part_grab(World *w, Entity *e)
{
    MeleeHit *h = &X(e)->h;
    s32 v = h->victim;
    if (v < 0 || v >= w->nentities) return;
    Entity *o = &w->entities[v];
    if (o->kind != SM_KIND_FIGHTER || !grab_state(e)) return;
    if (o->game != e->game) {
        if (e->sm.id >= MS_CATCH && e->sm.id <= MS_THROWLW) melee_catch_release(w, e, o);   // (its own side; the other game lets go)
        return;
    }
    if (melee_cext(o)->h.victim != entity_index(w, e)) return;
    if (e->sm.id >= MS_CATCH && e->sm.id <= MS_THROWLW) melee_catch_release(w, e, o);
    else melee_catch_release(w, o, e);
}

static void wake(World *w, Entity *e, const SplitWake *k)
{
    MeleeExt *x = X(e);
    part_grab(w, e);
    e->posture.pos = e->posture.pos_prev = k->pos;
    e->posture.facing = k->facing;
    x->facing_prev = k->facing;
    x->pos_delta = (Vec3){ 0.0F, 0.0F, 0.0F };
    x->prev_pos = e->posture.pos;
    e->fighter.percent = k->percent;
    e->fighter.hitlag = e->fighter.hitstun = 0;
    e->fighter.fastfall = false;
    x->h.source = k->source;   // (KO credit: the player's last attacker, dmg.x18c4_source_ply; research/crossgame.md §20.4.1)
    for (int c = 0; c < KIN_COUNT; c++) e->kin.ch[c] = (Vec3){ 0.0F, 0.0F, 0.0F };
    e->kin.ch[KIN_SELF] = (Vec3){ k->vel.x, k->grounded ? 0.0F : k->vel.y, 0.0F };
    // its joints at rest and its collision afresh where it stands: on the floor the swap found, else airborne
    melee_split_place(w, e, k->grounded ? k->floor_line : -1);
    const SplitCarry *c = &k->carry;
    timers(e, c);
    if (k->grounded && e->situation == SM_GROUND) {
        e->kin.ch[KIN_SELF_GROUND].x = k->vel.x;   // (gr_vel: melee_land took self_vel.x)
        if (c->kind == SM_SCARRY_DAMAGE) {
            melee_damage_split(w, e, c->tumble, c->frames, c->kb, c->self);
        } else if (c->kind == SM_SCARRY_LAND) {
            // its own landing, the lag left as it: Landing's interrupt (normal_landing_lag) or the motion's end
            s32 msid = c->land == SM_SLAND_AIR ? MS_LANDINGAIRN : c->land == SM_SLAND_SPECIAL ? MS_LANDINGFALLSPECIAL : MS_LANDING;
            melee_landing_split(w, e, msid, msid == MS_LANDING);
            melee_split_anim_left(e, msid == MS_LANDING ? ATTR(w, e, normal_landing_lag) : melee_anim_end(e), c->frames);
        } else if (c->kind == SM_SCARRY_JUMPSQUAT) {
            melee_kneebend_split(w, e, c->frames);
        } else {
            melee_wait_enter(w, e, 0.0F);
        }
        return;
    }
    e->kin.ch[KIN_SELF] = (Vec3){ k->vel.x, k->vel.y, 0.0F };
    e->fighter.jumps_used = k->jumps_used;
    if (c->kind == SM_SCARRY_DAMAGE) melee_damage_split(w, e, c->tumble, c->frames, c->kb, c->self);
    else if (k->helpless) melee_fallspecial_enter(w, e, 0, 0, false, 1.0F, 30.0F);
    else melee_fall_enter(w, e);
}

static s32 source(const World *w, const Entity *e)
{
    (void)w;
    return melee_cext(e)->h.source;
}

// What the body holds in its hand, and its letting go of it before it sleeps (sm_split.h SplitRules.holds / release, research/crossgame.md §18.16)
static bool holds(World *w, const Entity *e) { return melee_held_item(w, e) != NULL; }
// Item_8026ABD8: let go where the hand is, no speed (as a launch knocks one loose, melee_held_on_damage)
static void release(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (it) melee_item_release(w, it, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_PLACE);
}

const SplitRules kMeleeSplitRules = { .klass = klass, .jumps = jumps, .carry = carry, .wake = wake, .source = source, .holds = holds, .release = release };
