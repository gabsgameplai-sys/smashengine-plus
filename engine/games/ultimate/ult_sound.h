// ult_sound.h — Ultimate's sounds leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3,
// research/survey/audio.md §2 Ultimate, §4.2).
//
// The sim decides what plays and when: each motion's sound script (the lua2cpp module's sound_<motion>,
// extracted with the game and expression scripts; ult_match.c) runs on its own script thread
// (ULT_SOUND_THREAD) on the motion's clock, and only emits: its conditions read nothing and every
// gameplay op in it (the WorkModule flag writes some carry) is skipped. The few sound calls in game
// scripts emit too, and so do the hard-coded sounds the engine's statuses reach (the hit sound, a status
// change's stop of its status sounds). The presentation (ult_audio.c) resolves the labels (hash40 ->
// .tonelabel -> .nus3audio) and picks a sequence's variant: nothing here draws any RNG, and nothing is
// read back, so the traces are unchanged by it.
//
// Events (SimEvent.kind; the owner is SimEvent.entity):
//   ULT_EV_SE        a sound starts: args[USE_*] below.
//   ULT_EV_SE_STOP   the owner's sounds older than the stop end: args[0..1] a label (hash40 low, high;
//                    0/0 = any), args[2] USTOP_* flags. Applied by the presentation only once final.
//                    A weapon's removal sends one with USTOP_LOOPS (ult_article.c art_despawn).
//   ULT_EV_SE_INHIBIT SET_PLAY_INHIVIT: args[0..1] the label, args[2] frames: the owner's next plays of
//                    it within that many frames are dropped.
//   ULT_EV_HIT_SE    a hit's sound (the common bank's by the hitbox's sound attribute and level), played
//                    by the fighter hit: args[0] COLLISION_SOUND_ATTR_*, args[1] ATTACK_SOUND_LEVEL_*,
//                    args[2] the attacker's entity, args[3] UHIT_* flags.
#pragma once
#include "sm_sim.h"

#define ULT_SOUND_THREAD 2   // Entity.scripts[2]: the motion's sound script (0 game, 1 expression)

enum { ULT_EV_SE = 0x100, ULT_EV_SE_STOP = 0x101, ULT_EV_SE_INHIBIT = 0x102, ULT_EV_HIT_SE = 0x103 };

enum {
    USE_LABEL,      // hash40 of the label (low 32 bits: its CRC-32)
    USE_LABEL_HI,   // its high bits (the length)
    USE_FLAGS,      // USE_F_*
    USE_ALT,        // a second label (PLAY_FLY_VOICE's second sequence), low / high
    USE_ALT_HI,
    USE_NARGS
};
enum {
    USE_F_NO3D = 1u << 0,      // PLAY_SE_NO_3D: not placed by the owner's position
    USE_F_STATUS = 1u << 1,    // PLAY_STATUS: ends with the status
    USE_F_REMAIN = 1u << 2,    // PLAY_SE_REMAIN: outlives the owner's status stops
    USE_F_SEQUENCE = 1u << 3,  // the label is a .sqb sequence (a weighted pick of labels, silence included)
    USE_F_STEP = 1u << 4,      // PLAY_STEP / PLAY_STEP_FLIPPABLE (the side already picked)
    USE_F_LANDING = 1u << 5,   // PLAY_LANDING_SE / PLAY_DOWN_SE
    USE_F_FLY = 1u << 6,       // PLAY_FLY_VOICE
    USE_F_GAME = 1u << 7,      // from a game script (not the sound thread)
    USE_F_LUA = 1u << 8,       // from the status code (SoundModule::play_*, ult_lua_fx.c): the presentation keeps one of it and the engine's own play of that label
    USE_F_UNLESS_PLAYING = 1u << 9,   // the status code asked is_playing(_status) of the label first (answered no in the sim): dropped while the owner's earlier one plays
};
enum { USTOP_STATUS = 1u << 0, USTOP_LOW32 = 1u << 1,   // the status's sounds (PLAY_STATUS) instead of a label; LOW32: args[0] is a handle (the label's low word, ult_lua_fx.c)
       USTOP_LOOPS = 1u << 2 };    // the owner's looping sounds (a weapon removed: its fuse hiss ends with it; its last one-shot, the explosion, plays out; a fighter's special left for a common status)
enum { UHIT_SHIELD = 1u << 0, UHIT_ARTICLE = 1u << 1 };

// A sound script op (the sound thread's): emits, and says where the thread goes (SM_SOP_NEXT or an
// IF's false target). Never changes anything the sim computes.
u32 ult_sound_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
// A weapon's own sound script, run on its sound thread by its motion (ult_article_late's end, and before a removal): emits only.
void ult_sound_weapon(World *w, Entity *e);
// A game script's sound call (the handful the game scripts carry): true if `args` was one.
bool ult_sound_game_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
// A status change (ult_change_status, before the new status's motion starts): the old status's
// PLAY_STATUS sounds end.
void ult_sound_status(World *w, Entity *e, s32 old_status, s32 new_status);
// A fighter's landing (air to ground): the label its sound script registered with REG_LANDING_SE plays.
void ult_sound_landing(World *w, Entity *e);
// Every sound the owner holds (the results sandbox's taunt cancel).
void ult_sound_stop_all(World *w, Entity *e);
// Every frame: the tumble's blowaway sound (se_common_blowaway_s .. ll) once its flight reaches the size's distance (ult_sound.c).
void ult_sound_blowaway(World *w, Entity *e);
// Every frame: Luigi's plunger's shot and floor sounds in his ground grabs; at a catch its hit sound (ult_sound.c; claim ult.luigi.plunger-sounds).
void ult_sound_luigi_plunger(World *w, Entity *e);
void ult_sound_luigi_catch(World *w, Entity *e);
// Every frame, before the limbo's act: the Pokemon Trainer's ball and change sounds on his Pokemon's change (ult_sound.c; divergence ult.ptrainer.trainer-sounds).
void ult_sound_ptrainer(World *w, Entity *e);
// ATTACK's sound fields (arguments 34, 35: level, attribute) kept on the hitbox: Hitbox.sound = the
// attribute | the level << 8 (Hitbox.element stays the element: Ultimate's is its collision attr).
struct Hitbox;
void ult_sound_attack(struct Hitbox *hb, const u32 *args, u32 nargs);
// A hit connected on `victim` (the damage), from `atk`'s hitbox.
void ult_sound_hit(World *w, Entity *victim, const Entity *atk, const struct Hitbox *hb, u32 flags);
// A hit on an invincible body (claim ult.vfx.invincible-hit-mark): se_common_hit_nodamage on the victim in place of the hit's sound.
void ult_sound_hit_nodamage(World *w, Entity *victim);
// A clank's sound, se_common_offset (claim ult.audio.clank-se): its ReboundStop's, and a cross-game clank's (crossgame.md §2.13).
void ult_sound_clank(World *w, Entity *e);
