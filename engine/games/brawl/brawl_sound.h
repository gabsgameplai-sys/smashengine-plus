// brawl_sound.h — Brawl's sounds leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3,
// research/survey/audio.md §4.2).
//
// The sim decides what plays and when; the presentation (brawl_audio.c) decides how it sounds (the
// brsar's RWSD/RWAV data, volume, the per-player caps, 3D pan). Nothing here changes what the sim
// computes: every function only emits (sim_emit) and draws rng_cosmetic (the voice picks), and the
// sfx thread's state (BrawlSfxThread) is read by nothing else.
//
// Where the sounds come from:
//   - the subaction's sfx thread (Fit<Name>.pac subaction_sfx, ~96% of a fighter's sound events:
//     Mario 412 of 424), which the gameplay runtime doesn't run. brawl_sound steps it here, a
//     cosmetic-only interpreter on the subaction's clock (BrawlSfxThread): waits, loops, calls, gotos,
//     If/And/Or on the read-only requirements, the "Loop Rest for Goto" wait for the animation's loop;
//     it executes no gameplay op. Its timing mirrors the main thread's (brawl_change_motion starts it,
//     brawl_fix_position steps it after the main thread, a fresh one runs its first step at the end
//     of the fix-position phase as the main thread's does);
//   - the PSA sound events of the threads the runtime runs (main thread, action scripts) stay raw
//     events (kind = event >> 16, brawl_psa.c BRAWL_SOP_COSMETIC), which the presentation
//     reads as well (their args: the event word, the branch target, then the (type, value) pairs);
//   - the hit sound (soSoundModuleImpl::playHitSE from the hitbox's sound level and type), from the
//     hit's resolution.
//
// Events (SimEvent.kind). The raw cosmetic kinds are the PSA event's module << 8 | code (0x0700-0x21FF),
// so ours start at 0x10000, clear of them:
//   BRAWL_EV_SFX       a sound starts: args[BSFX_*] below.
//   BRAWL_EV_SFX_STOP  the owner's sounds stop: args[0] = BSTOP_* mode, args[1] = the sound id (BSTOP_ID).
//                      Applied by the presentation once final (a predicted stop only ducks).
//   BRAWL_EV_VOICE     a random voice clip (0C 0B / 0C 19 / 0C 1D / 0C 1E / 0C 1F): args[0] = the
//                      fighter's Misc Sound List index, args[1] = the cosmetic roll (the pick is list
//                      entry roll % count), args[2] = ftKind, args[3] = the event (module << 8 | code).
//   BRAWL_EV_HIT_SFX   a hit's sound: args[0] = the hitbox's sound type (flags bits 9-13), args[1] =
//                      its level (bits 6-7), args[2] = the attacker entity, args[3] = the flags word.
#pragma once
#include "sm_sim.h"

enum { BRAWL_EV_SFX = 0x10000, BRAWL_EV_SFX_STOP = 0x10001, BRAWL_EV_VOICE = 0x10002, BRAWL_EV_HIT_SFX = 0x10003 };

enum {
    BSFX_ID,        // the brsar sound index (PSA sound ids are brsar indices)
    BSFX_FLAGS,     // BSFX_F_*
    BSFX_EVENT,     // the PSA event (module << 8 | code): 0x0A00, 0x0A01, ...
    BSFX_KIND,      // the owner's ftKind (-1 none)
    BSFX_MOTION,    // the subaction playing (diagnostics)
    BSFX_STATUS,    // the owner's status (action): a looping sound ends when it changes
    BSFX_NARGS
};
enum {
    BSFX_F_TRANSIENT = 1u << 0,   // 0A 02: a status sound (playStatusSE), ends with the status (BSTOP_STATUS)
};
enum {
    BSTOP_ID = 0,          // 0A 03: the owner's sounds of id args[1]
    BSTOP_OWNER = 2,       // every sound of the owner (the results sandbox's taunt cancel)
    BSTOP_MOTION = 1,      // the subaction changed (args[1] = the status now): the owner's looping sounds of another
                           // status end (not the game's: a safety net, divergence brawl.sound.loop-status-net)
    BSTOP_GONE = 3,        // the owner (an article) is gone: its status and looping sounds end, its one-shots play out
    BSTOP_STATUS = 4,      // the owner's status changed (args[1] = the new status) and its data doesn't keep the status
                           // sounds: they end (soSoundModuleImpl::notifyEventChangeStatus -> stopStatusSE)
};

// The Misc Sound List each voice event draws from (claim brawl.sound.voice-lists), -1 if `event`
// (module << 8 | code) isn't a voice clip.
s32 brawl_voice_list(u32 event);

// The sfx thread of a fighter's subaction (in BrawlExt; brawl_game.h). Compact: the translated sfx
// scripts are short and flat (the whole cast: at most one call and one loop deep).
#define BRAWL_SFX_STACK 2
typedef struct BrawlSfxThread {
    u8 on;                  // running
    u8 fresh;               // started this frame: its first step is at the end of fix position
    u8 wait_loop;           // waiting for the animation to loop (01 00 "Loop Rest 1 for Goto")
    u8 skip;                // this step executes without emitting (a start part-way into the animation)
    u16 pc;                 // word index into the subaction's sfx script
    u8 sp, lsp;
    f32 timer;
    u16 ret[BRAWL_SFX_STACK];
    u16 loop_pc[BRAWL_SFX_STACK];
    s16 loop_n[BRAWL_SFX_STACK];
} BrawlSfxThread;

// Article sfx threads a fighter runs at once (BrawlExt.art_sfx).
#define BRAWL_ART_SFX 1   // (BrawlExt is near its block's size: the latest article's thread wins)

// --- what the sim calls ------------------------------------------------------------------------------
// brawl_change_motion: the new subaction's sfx thread starts (at `frame`), and a change from a
// subaction (`old_motion` >= 0) emits BSTOP_MOTION.
void brawl_sound_motion(World *w, Entity *e, s32 old_motion, s32 sub, f32 frame);
// The fix-position phase: after the main thread's step (fresh = false: the running thread steps at the
// motion's rate) and at its end (fresh = true: a thread started this frame runs its first step).
void brawl_sound_step(World *w, Entity *e, bool fresh);
void brawl_gfx_step(World *w, Entity *e);
// A PSA sound or voice event (0A xx, 0C 0B/19/1D/1E/1F), `pr` its (type, value) pairs: emitted as
// the structured events above. True if it was one.
bool brawl_sound_op(World *w, Entity *e, u32 ev, const u32 *pr, u32 np);
// A fighter's article event (PSA module 10), after the gameplay handled it: Generate Article and Set
// (Anchored / Remote) Article SubAction start that article subaction's sfx thread on the fighter,
// Remove Article ends it. The thread runs on the article's own clock (rate 1) until its script ends,
// the article goes, or the fighter's status changes.
void brawl_sound_article(World *w, Entity *e, u32 ev, const u32 *pr, u32 np);
// A hit connected: `victim` plays the attacker's hitbox's sound (soSoundModuleImpl::playHitSE),
// `flags` the hitbox's flags word (PSA 06 00 argument 12).
void brawl_sound_hit(World *w, Entity *victim, s32 attacker, u32 flags, f32 power);

// A sound the sim decides on itself (the held item's get and throw): the brsar sound `id` for entity `e`, as a PSA 0A 00.
void brawl_sound_play(World *w, Entity *e, u32 id);
// The sim plays a status sound (playStatusSE) of brsar id `id` for entity `e`.
void brawl_sound_status(World *w, Entity *e, u32 id);
// The sim stops the owner's sounds of brsar id `id` (a code's Sound.stopSEHandle of the handle playSE returned).
void brawl_sound_stop(World *w, Entity *e, u32 id);
void brawl_sound_stop_all(World *w, Entity *e);   // every sound of the owner (the results sandbox's taunt cancel)
// An article's subaction changed (a Subspace enemy's 04 09): its transient sounds (0A 02) end, and its looping ones started in another status (BSTOP_MOTION).
void brawl_sound_motion_stop(World *w, Entity *e, u32 status);
// An article is removed: its status (0A 02) and looping sounds end with it (BSTOP_GONE).
void brawl_sound_gone(World *w, Entity *e);
// The owner's status changed to `to`, `d3` its status data's word 3: the status sounds (0A 02) end unless bit 4 keeps them (BSTOP_STATUS).
void brawl_sound_status_changed(World *w, Entity *e, s32 to, u32 d3);
// The KO's sounds (Dead's initStatus): the common sound and the fighter's voice.
enum { BSND_KO = 71, BRAWL_VOICE_LIST_KO = 3 };
void brawl_sound_ko(World *w, Entity *e);
void brawl_sound_ko_star(World *w, Entity *e);     // the star KO's voice (Dead_Mode 1)
void brawl_sound_ko_screen(World *w, Entity *e);   // the screen KO's voice as it hits the camera (Dead_Mode 2)
// The brsar sounds of an item taken in the hand and thrown (snd_se_item_Item_Get, snd_se_item_Item_throw; claim brawl.peach.turnip-sound).
enum { BSND_ITEM_GET = 8109, BSND_ITEM_THROW = 8112, BSND_ITEM_LANDING = 8114, BSND_ITEM_VANISH = 8111 };   // (the last two: the item's floor contact and the start of its end motion; claim brawl.peach.turnip-sound)
