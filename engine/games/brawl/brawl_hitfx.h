// brawl_hitfx.h — the victim-side effects of a Brawl hit: the cosmetic event the hit leaves the sim as (BRAWL_EV_HIT_FX) and the plan
// the presentation (and brawlsim --fx-out) reads from it. Presentation only: the sim never reads the event back and nothing here is
// state (claims brawl.fx.hit-spark, brawl.fx.hit-body-script, brawl.fx.hit-shake, brawl.fx.hit-quake).
//
// The game spawns these at damage time from soDamageModuleImpl::notifyEventCollisionHit2nd (the hit spark by the hitbox's element,
// soDamageEffectorImpl::reqCommonEffectParam), soDamageTransactorActor::setupDamageStatusNormal (the victim's body effect script,
// ftDamageEffectorImpl::reqUniqEffect; the shake, reqShake; the camera quake, reqQuake) and ftDamageTransactorImpl::onParalyzeDamage.
// One event per hit, emitted by the sim for the victim; brawl_hitfx_plan expands it.
#pragma once
#include "sm_types.h"

#define BRAWL_EV_HIT_FX 0x10004u

enum {
    BHF_ELEM,        // the hitbox's element (attack data +0x30 & 31)
    BHF_POS,         // x y z of the hit point (f32 bits), 3 words
    BHF_DAMAGE = 4,  // f32 bits
    BHF_KB,          // knockback (f32 bits)
    BHF_LR,          // the damage's lr (f32 bits, +1 / -1)
    BHF_ANGLE,       // the hitbox's angle in degrees (f32 bits; 361 = the sakurai angle)
    BHF_HITLAG,      // the victim's hitlag frames
    BHF_LEVEL,       // the damage level 1..3
    BHF_SHAKE,       // the shake's frames (0: none)
    BHF_QUAKE,       // the camera quake (0 none, 1 weak, 2 strong)
    BHF_FLAGS,       // BHF_F_*
    BHF_ATTACKER,    // the attacker's entity
    BHF_NARGS
};
enum { BHF_F_NOREACT = 1, BHF_F_ARMOR = 2, BHF_F_VICTIM_AIR = 4, BHF_F_HELD = 8, BHF_F_THROW = 16, BHF_F_WEAPON = 32 };   // HELD: a hit on a held fighter; THROW: the Throw Applier's hit; NOREACT: a hit with no reaction (knockback 0): the hit spark only; WEAPON: a weapon's victim (King Dedede's minion): the spark only, whatever the element

#define BHF_MAX_SPAWNS 3
typedef struct BrawlHitSpawn {
    u32 id;               // file << 16 | EFLS index
    f32 rot[3];           // radians
    f32 scale;
    u32 life;             // ticks after which the effect is ended (0: it runs its own life)
} BrawlHitSpawn;

typedef struct BrawlHitPlan {
    u32 nspawn;
    BrawlHitSpawn spawn[BHF_MAX_SPAWNS];   // at the hit point (stage units)
    // the victim's body effect: `body_id` on the whole body (bone -2) `body_count` times, `body_period` ticks apart, the first now
    u32 body_id, body_count, body_period, body_index;   // body_index: the game's reqCommon script index (diagnostics)
    u32 shake, quake;
} BrawlHitPlan;

// The plan of a BRAWL_EV_HIT_FX event's args (`seed`: the cosmetic roll for the random spin).
void brawl_hitfx_plan(const u32 *args, u32 seed, BrawlHitPlan *out);
