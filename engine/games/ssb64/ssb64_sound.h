// ssb64_sound.h — SSB64's sounds leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3,
// research/survey/audio.md §2 SSB64, §4.2).
//
// The sim decides *what* plays and *when*, as the game's fighter code does: the motion scripts'
// sound ops (14-20, ftMainParseMotionEvent), the hard-coded calls in the statuses, the hit sounds;
// the presentation (ssb64_audio.c) decides how it sounds (the FGM script, the waves, the mix).
// Every game-side call is func_800269C0 (start FGM script `id`, a fgm.ucd index) or its positional
// form lbCommonMakePositionFGM, and the fighter keeps three handles on what it started
// (ftparam.c): the voice (p_voice), the loop sound (p_loop_sfx) and the swing (p_sfx), which are
// stopped by the damage, the status change and a hit. The sim keeps whether each handle is held
// (SSB64Ext.sfx_slots), so it only emits the stops the game makes and refuses a second loop as
// ftParamPlayLoopSFX does; which sound a handle names is the presentation's (it binds a slot to
// the instance the event started).
//
// Nothing here changes what the sim computes, except on purpose: the smash voice (op 20) draws the
// gameplay RNG in the game (syUtilsRandIntRange); we draw rng_cosmetic and emit the chosen id, so a
// resim re-emits the same event and gameplay RNG stays the game's (divergences.toml
// ssb64.audio.smash_voice_rng).
//
// Events (SimEvent.kind, above SSB64's raw cosmetic range):
//   SSB64_EV_SFX       a sound starts: args[SSB64_SFX_*] below.
//   SSB64_EV_SFX_STOP  the owner's handles stop: args[0] = a mask of 1 << SSB64_SLOT_*. Applied by
//                      the presentation only once final (ducked while predicted).
// A sound's owner is the emitting entity (SimEvent.entity): a fighter or a weapon.
#pragma once
#include "sm_sim.h"

enum { SSB64_EV_SFX = 0x100, SSB64_EV_SFX_STOP = 0x101, SSB64_EV_BGM = 0x102 };
// SSB64_EV_BGM: the items' music (ftParamTryPlayItemMusic / ftParamTryUpdateItemMusic: syAudioPlayBGM), no entity: args[0] = the
// BGM (SSB64_BGM_HAMMER, SSB64_BGM_STAR), 0 for the stage's own again

enum {
    SSB64_SFX_ID,        // the FGM script (fgm.ucd index, nSYAudioFGM*)
    SSB64_SFX_SLOT,      // SSB64_SLOT_*: the handle it is started into
    SSB64_SFX_FLAGS,     // SSB64_SFX_F_*
    SSB64_SFX_BALANCE,   // lbCommonMakePositionFGM's balance (0..127, 64 centre), SSB64_BALANCE_NONE without
    SSB64_SFX_NARGS
};
#define SSB64_BALANCE_NONE 0x80u
enum { SSB64_SLOT_NONE, SSB64_SLOT_VOICE, SSB64_SLOT_LOOP, SSB64_SLOT_SWING, SSB64_SLOT_COUNT };
enum {
    SSB64_SFX_F_VOICE = 1u << 0,    // a voice clip: the local voice volume applies
    SSB64_SFX_F_RANDOM = 1u << 1,   // the id is a random pick (the game's gameplay RNG, our rng_cosmetic)
    SSB64_SFX_F_HIT = 1u << 2,      // a hit sound (ftMainPlayHitSFX, a weapon's)
};

// The first id that isn't a script (nSYAudioFGMVoiceEnd: func_800269C0 plays nothing).
#define SSB64_FGM_NONE 695

// --- what the sim calls ------------------------------------------------------------------------
// The motion-script sound ops 14-20 (one word, op << 26 | id). True if `word` was one.
bool ssb64_sfx_script_op(World *w, Entity *e, u32 word);
// func_800269C0: a sound with no handle.
// A sound nobody owns (the item appear actor's): no entity, no port
void ssb64_sfx_play_global(World *w, u32 id);
void ssb64_sfx_play(World *w, Entity *e, u32 id);
// ftParamPlayVoice / ftParamStopVoice (the voice handle), ftParamPlayLoopSFX / StopLoopSFX.
void ssb64_sfx_voice(World *w, Entity *e, u32 id);
void ssb64_sfx_stop_voice(World *w, Entity *e);
void ssb64_sfx_stop_loop(World *w, Entity *e);
void ssb64_sfx_stop_all(World *w, Entity *e);   // every sound the fighter holds (results sandbox)
// ftMainSetStatus: the loop sound stops unless the status keeps it (SSB64_PRESERVE_LOOPSFX).
void ssb64_sfx_status_change(World *w, Entity *e, u32 preserve);
// ftMainPlayHitSFX: the attacker's hitbox connected (its hurtbox or not): the swing it stored
// stops, and the hit sound of the hitbox's kind and level plays at the attacker's x.
// `game` is the hitbox's Hitbox.game (sound kind << 4 | level).
void ssb64_sfx_hit(World *w, Entity *atk, u32 game);
// The hit sound of a kind and level (dFTMainHitCollisionFGMs) on `e` (any entity), panned by its x, without
// ftMainPlayHitSFX's swing stop: another game's fighter hit (crossgame.md §2.13). False: none for that kind and level.
bool ssb64_sfx_hit_kind(World *w, Entity *e, u32 kind, u32 level);
// ftMainPlayHitSFX's swing stop alone (the sound itself played by the boundary's routing).
void ssb64_sfx_stop_swing(World *w, Entity *atk);
// A hit sound by FGM id (a weapon's own) on `e`, flagged as a hit. False: not a script.
bool ssb64_sfx_hit_id(World *w, Entity *e, u32 id);
// ftCommonDamageInitDamageVars: the damage voice of a launch with that much hitstun (or forced).
void ssb64_sfx_damage(World *w, Entity *e, s32 hitstun_tics, bool force);
// ftCommonDeadInitStatusVars + the Dead*SetStatus blast: the KO voices and the explosion.
void ssb64_sfx_dead(World *w, Entity *e);
// ftCommonDeadUpStarSetStatus / DeadUpFallSetStatus: the top KO's own voice (attr->deadup_sfx), when it has one.
void ssb64_sfx_deadup(World *w, Entity *e);
// ftCommonDownBounceUpdateEffects: the fighter's thud as it hits the floor.
void ssb64_sfx_downbounce(World *w, Entity *e);

// Common FGM ids the statuses play (nSYAudioFGM*, src/gm/gmsound.h, US).
enum { SSB64_FGM_GUARD_ON = 13, SSB64_FGM_GUARD_OFF = 14, SSB64_FGM_SHIELD_BREAK = 15,
       SSB64_FGM_DEAD_EXPLODE_L = 154,
       SSB64_FGM_DEAD_UP_STAR = 12 };   // nSYAudioFGMDeadUpStar: the star KO's twinkle
