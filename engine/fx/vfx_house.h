// vfx_house.h — the house effects (FRONTEND §3.5 "Visual effects"): one small shared set of hit sparks by
// element, shield hits, clanks, landing and dash dust, KO blasts and the shield bubble, drawn with the
// VFX layer for the games whose own effect data isn't played, or not all of it (SSB64, Brawl, Smash 4, Ultimate), so
// every game gives readable feedback. Melee plays its own (melee_vfx.c); a game's adapter may take the derived events
// over (VfxHouseSetup.redirect: Ultimate's, Smash 4's).
//
// Where the effects come from: nothing in the sim. After each step (vfx_house_derive, from the session's
// step hook, before vfx_step_end) the house reads the World's shared components only: this step's hit
// log (World.hitlog: contacts and damage outcomes), the hitboxes' and shields' placed positions (Hits),
// Posture, Situation, the state's name (GameModule.state_def) and the stock rules' KO counts. It turns
// what happened into cosmetic events of its own (SimEvent.game VFX_HOUSE_GAME, kinds VFXH_EV_*, keyed
// (tick, entity, VFXH_SEQ0 + n) so they never meet the sim's own seqs) and feeds them to the queue like
// the sim's events, so the rollback bookkeeping of vfx.h confirms, restarts or cancels them. Transitions
// (a landing, a dash's start, a KO) compare with the state the previous tick left, kept per tick in a
// small ring (and refreshed from a loaded snapshot, vfx_house_loaded). The shield bubble needs no event:
// the draw reads the World on display. Nothing here writes the World: the traces don't change.
//
// Presentation only, GPU-free (textures through VfxGpu; headless, the draw list is still built).
#pragma once
#include "vfx.h"

#define VFX_HOUSE_GAME VFX_GAME_STAGE_UNITS   // the adapter slot and SimEvent.game of the house's events
#define VFXH_SEQ0 0x4000u             // the house's per-entity seqs start here (the sim's are small)

enum {
    VFXH_EV_HIT = 0x7E00,             // args: element | strength << 8 | fighter size bits; pos; damage; dir
    VFXH_EV_SHIELD,                   // a hit on a shield: the shield's port colour
    VFXH_EV_CLANK,
    VFXH_EV_LAND,                     // dust at the feet
    VFXH_EV_DASH,                     // dust kicked back
    VFXH_EV_KO,                       // the blast: position, direction into the stage, port colour
};

// The house's elements (a spark's colour and shape).
enum { VFXH_EL_NORMAL, VFXH_EL_FIRE, VFXH_EL_ELEC, VFXH_EL_SLASH, VFXH_EL_ICE, VFXH_EL_DARK, VFXH_EL_AURA, VFXH_EL_WATER,
       VFXH_EL_COIN, VFXH_EL_COUNT };

// A game's hitbox element (Hitbox.element as that game stores it) as a house element.
typedef u8 (*VfxHouseElement)(GameId game, u32 native);

typedef struct VfxHouse VfxHouse;
typedef struct VfxHouseSetup {
    u32 games;                        // bit g: game g's fighters get the house effects
    VfxHouseElement element;          // NULL: every hit is normal
    f32 port_rgb[4][3];               // the ports' colours (shield bubbles, KO blasts)
    // Per game: the kinds its own effects adapter plays (bit VFXH_OWN(kind), VFXH_OWN_BUBBLE): the house leaves
    // those out for its fighters (SSB64's adapter plays its own sparks, dust, KO blasts and shields).
    u32 own[SM_GAME_COUNT];
    // Per game: the kinds the house still derives for its fighters but sends to that game's own adapter (SimEvent.game = the game, kind
    // VFXH_EV_*, the same arguments) instead of playing them: a game with its own effect data (Ultimate's ult_vfx.c) draws the hit or the
    // dust itself. Ignored for a kind in `own` unless it is here too.
    u32 redirect[SM_GAME_COUNT];
    // Optional, per game: the state id of its Dead status (0: none). Where the match has no stock rules (a replayed scenario: no KO counts) the first tick of
    // that state is the KO, for the games whose KO blast the house derives.
    u32 dead_state[SM_GAME_COUNT];
    // Optional, per attacker's game: a hit's game-native description for an adapter the HIT event is redirected to (args[7], args[8]): the
    // attacker's hitbox `hitbox` (Ultimate: its collision attr's low word and its sound level; Smash 4: its element). Called when set.
    void (*native[SM_GAME_COUNT])(const Entity *atk, s32 hitbox, u32 out[2]);
    // Optional, per attacker's game: the game's own frame for the hit's effect as a rotation (x, y, z radians, R = Rz Ry Rx), args[10..12] of the
    // redirected HIT event (nargs 13; 10 without it). Called at the hit's tick with the world of that tick; atk is NULL for a ghost hit. false: none.
    // (Ultimate: the attack reference joint or the hitbox angle, ult_hitdir.c; Smash 4: the hitbox angle, sm4sh_vfx.c)
    bool (*hit_rot[SM_GAME_COUNT])(const World *w, const HitEvent *he, const Entity *atk, const Entity *vic, Vec3 contact, Vec2 launch, f32 out[3]);
    // Optional, per game: the game's own contact point of a hit between its own fighters (attacker's hitbox hb, victim's hurtbox hu, in that game's units),
    // in place of the house's (the hitbox sphere's point toward the hurtbox). false: the house's. A ghost hit passes its rebuilt sphere (state SM_HB_OFF, centre
    // and radius only). (Ultimate: the hit loop's pair contact, ult_vfx.c.)
    bool (*contact[SM_GAME_COUNT])(const World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu, Vec3 *out);
    // Optional, per victim's game: a HIT whose attacker is gone by the time the house reads the log (a single-hit weapon that spent itself on the
    // victim): the game gives the hitbox's centre, radius and native description back from the log event (in its own units), or false for none.
    // (Ultimate: ult_vfx_hit_ghost; Smash 4: sm4sh_vfx_hit_ghost.)
    bool (*ghost[SM_GAME_COUNT])(const HitEvent *he, Vec3 *centre, f32 *radius, u32 native[2]);
    // Optional, per victim's game: such a ghost's previous centre when the hit test swept its box from there (a fast bullet); the rebuilt sphere is then passed
    // to `contact` as swept (state SM_HB_SWEPT, pos_prev). false: unswept. (Ultimate: ult_vfx_hit_ghost_prev.)
    bool (*ghost_prev[SM_GAME_COUNT])(const HitEvent *he, Vec3 *prev);
    // Optional, per game: true when this fighter's shield has no bubble (Ultimate's Yoshi: his egg is the shield).
    bool (*no_bubble[SM_GAME_COUNT])(const World *w, const Entity *e);
} VfxHouseSetup;
#define VFXH_OWN(kind) (1u << ((kind) - VFXH_EV_HIT))
#define VFXH_OWN_BUBBLE (1u << 15)

VfxHouse *vfx_house_create(const VfxHouseSetup *setup, const VfxGpu *gpu);
// Its adapter, for vfx_set_game(v, VFX_HOUSE_GAME, ...) (the Vfx then owns it: destroy frees it).
VfxGame vfx_house_game(VfxHouse *h);
// After each step of session tick `tick` (the World right after it), before vfx_step_end.
void vfx_house_derive(VfxHouse *h, Vfx *v, const World *w, u64 tick);
// After a snapshot load whose next tick is `next_tick` (the World as loaded).
void vfx_house_loaded(VfxHouse *h, const World *w, u64 next_tick);

typedef struct VfxHouseStats { u32 sparks, shield_hits, clanks, dust, kos, particles, cancelled; } VfxHouseStats;
VfxHouseStats vfx_house_stats(const VfxHouse *h);
