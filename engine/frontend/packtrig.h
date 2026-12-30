// packtrig.h — when a theme's sound pack plays (themepack.h): the event detector over the World, for all five games, and the resolver that
// turns a detected event into the pack's cue (its chance, its cooldown, its clip). Presentation only: it reads the World a step just
// produced and never writes it; no SDL, no sound (app/packplay.h plays what it says; the tests drive it headless).
//
// One game-independent path over what every game's World reports: the step's HitLog (SM_HEV_HIT contacts, SM_HEV_DAMAGE outcomes with their
// knockback, hitlag and hitstun, SM_HEV_GRAB), each fighter's hitboxes, status ids, the rules' kos / stocks and the countdown. A per-game table
// (kCal in packtrig.c) holds only what needs a status id (the jumps, the dodges, the up smash, the rebirth) and the calibration of a game's
// knockback units; every constant lives in that one block.
//
// Rollback. A tick can be simulated many times, so the detector keeps no state between calls that a resimulation would not recompute: its edge
// detectors (a status entered, a swing begun, a cooldown) read the previous tick's state from a ring keyed by the World's tick, and write
// this tick's into it. A rollback to tick L resimulates L, L+1, ...: each reads the entry for the tick before it, which is the chain the
// resim itself is producing (or, for L, the one before the divergence). That entry is only there while the rollback is shorter than the
// ring: a deeper one starts L with no history (a swing whose move began before L and whose first hitbox was before it fires again on the
// move's next hitbox), so PACKTRIG_RING bounds the rollback the detector replays exactly. The draws (chance, the clip picked) are hashes of the match seed, the
// World tick, the entity and the event, so a resim chooses the same. The caller feeds the results through the fx queue (audio.c), which
// cancels what a resim doesn't repeat.
#pragma once
#include "sm_world.h"
#include "themepack.h"

#define PACKTRIG_RING 256           // ticks of state kept: the deepest rollback replayed exactly (the prediction cap is 8; tests/packtrig.c rolls back 240)
#define PACKTRIG_MAX_RAW 32         // events detected in a tick
#define PACKTRIG_MAX_OUT 3          // cue voices one tick starts (the rare events first)

// One detected event.
typedef struct PackRaw {
    u8 ev;                          // PackEvent
    s8 entity;                      // the fighter it is about (the victim of a hit, the one who jumped), -1 none
    s8 port;                        // its port, -1
    s8 attacker;                    // a hit: the fighter credited with it (an article's owner), -1 none
    f32 x, y;                       // where, in canonical units (z is dropped)
    f32 mag;                        // a hit: knockback as a share of what would KO (the game's calibration), else 0
    f32 dmg;                        // a hit: its damage; a swing: its strongest hitbox's
    f32 kb;                         // a hit: the knockback (the game's units)
    s32 hitstun;                    // a hit: the hitstun it causes (-1 none)
} PackRaw;

// One cue to play: a detected event a cue of the pack answers.
typedef struct PackOut {
    PackRaw raw;
    s16 cue;                        // the pack's cue index; -1: none (the hit marker alone)
    s16 clip;                       // the pack's clip index
    f32 gain;                       // linear (the cue's gain_db)
    u8 marker;                      // draw the hit marker here (a damage contact)
    u8 _pad[3];
} PackOut;

typedef struct PackTrigEnt {
    s32 status;                     // sm.id
    u32 frame;                      // sm.frame
    s32 swing_status;               // the status the last swing was begun in
    u32 swing_frame;
    u16 kos;
    u8 swung, dodged, sit, have;
} PackTrigEnt;

typedef struct PackTrigSlot {
    u32 tick, seed;
    u8 valid;
    u8 _pad[3];
    PackTrigEnt e[SM_MAX_PORTS];
    u32 cd[PACK_CUES_MAX];          // the tick each cue last started on, + 1 (0: never)
} PackTrigSlot;

typedef struct PackTrig {
    PackTrigSlot ring[PACKTRIG_RING];
} PackTrig;

// Forget everything (a match began, a different session).
void packtrig_reset(PackTrig *t);

// The events of the World's latest step (w->tick), detected: out[0 .. n). `t` may be NULL only for tests that want the raw hits of one step.
u32 packtrig_detect(PackTrig *t, const World *w, PackRaw out[PACKTRIG_MAX_RAW]);

// The same, resolved against the pack: each event a cue answers (its chance rolled, its cooldown checked, its clip picked), the rare ones
// first, at most PACKTRIG_MAX_OUT cue voices. A damage contact also comes out alone (cue -1, marker 1) when no cue answers it.
// `raw`, when not NULL, gets every detected event (the logs).
u32 packtrig_step(PackTrig *t, const ThemePack *p, const World *w, PackOut out[PACKTRIG_MAX_RAW], PackRaw raw[PACKTRIG_MAX_RAW], u32 *nraw);

// The draw a cue's pick uses: a hash of (seed, tick, entity, event, salt), integers only. The same on every machine and in a resim.
u32 pack_hash(u32 seed, u32 tick, s32 entity, u32 ev, u32 salt);
// A cue's clip for a hash (one of its files, by the hash), and whether its chance lets it play.
s32 pack_pick(const PackCue *c, u32 h);
bool pack_chance(const PackCue *c, u32 h);

