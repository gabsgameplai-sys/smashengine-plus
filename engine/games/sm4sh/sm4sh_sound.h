// sm4sh_sound.h — Smash 4's sounds leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3,
// research/survey/audio.md §2 Smash 4, §4.2).
//
// The sim decides what plays and when: each motion's sound script (script/animcmd/body/sound.bin, loaded
// with the game and expression scripts; sm4sh_match.c) runs on its own script thread (SM4SH_SOUND_THREAD)
// on the motion's clock and only emits: its tests only read (IS_FLAG and the compares peek the state, IS_RANDOM a hash)
// and nothing in it reaches gameplay. The sound calls in game scripts emit too, and so do the hard-coded
// sounds the engine reaches (the hit sound; a motion change's end of its transient sounds; a status
// change's). The presentation (sm4sh_audio.c) resolves the ids (soundlabeltable.bin -> the bank's TONE)
// and picks a sequence's variant: nothing here draws any RNG or is read back, so traces don't change.
//
// A sound id (claim sm4sh.audio.sound-id): soundlabeltable.bin row (slot) << 16 | the row's entry, or
// 0x800000NN: sequence NN of the fighter's soundseq_<Name>.sqb.
//
// Events (SimEvent.kind; the owner is SimEvent.entity):
//   S4_EV_SE          a sound starts: args[0] the id, args[1] S4SE_F_*, args[2] a second id (PLAY_FLY_VOICE's; S4SE_F_UNIQUE's tested id),
//                     args[3] the owner's fighter kind (CharData.kind: whose soundseq a sequence id names).
//   S4_EV_SE_STOP     the owner's older sounds end: args[0] an id (0 = by flags), args[1] S4STOP_* flags.
//                     Applied by the presentation only once final.
//   S4_EV_SE_INHIBIT  args[0] an id, args[1] frames: the owner's replays of it within them are dropped.
//   S4_EV_HIT_SE      a hit's sound, played by the fighter hit: args[0] the hitbox's SFX type, args[1] its
//                     SFX level, args[2] the attacker's entity, args[3] 0. A fire or electric box's hit sends a second one,
//                     args[0] S4_HIT_SE_ELEMENT | its element (5, 3): the victim's fire_<level>_Damage / Elec_<level>_Damage.
//   S4_EV_COMMON_SE   a sound the game's code plays, not a script: args[0] S4_COMMON_* (the presentation
//                     names its common tone: S4_COMMON_CLANK snd_se_common_Sousatu), args[1] S4_COMMON_KO_VOICE's
//                     entry (0 .. 2), args[2] the owner's fighter kind (CharData.kind; S4_COMMON_KO_VOICE).
#pragma once
#include "sm_sim.h"

#define SM4SH_SOUND_THREAD 2   // Entity.scripts[2]: the motion's sound script (0 game, 1 expression)

enum { S4_HIT_SE_ELEMENT = 0x100 };
enum { S4_EV_SE = 0x100, S4_EV_SE_STOP = 0x101, S4_EV_SE_INHIBIT = 0x102, S4_EV_HIT_SE = 0x103, S4_EV_COMMON_SE = 0x104 };
// S4_COMMON_CLANK: a clank (ReboundStop entered). S4_COMMON_KO_VOICE: the KO's voice, the MSC's SoundModule 0x2727 (n), the fighter's KO voice
// list's entry n (0 and 1 the blast's two screams, 2 the star KO's): the presentation plays the owner's voice bank's tone of that list by name
// (_MissFoot01, _MissFoot02, _Damage_hoshikie; claim sm4sh.dead.ko-voice)
enum { S4_COMMON_CLANK = 1, S4_COMMON_KO_VOICE = 2 };
enum {
    S4SE_F_NO3D = 1u << 0,        // PLAY_SE_NO_3D
    S4SE_F_TRANSIENT = 1u << 1,   // Transient_Sound_Effect: ends with the motion
    S4SE_F_REMAIN = 1u << 2,      // PLAY_SE_REMAIN: outlives the status's stop
    S4SE_F_STEP = 1u << 3,        // a footstep (unk_01A5A27C, the side already picked)
    S4SE_F_GAME = 1u << 4,        // from a game script
    S4SE_F_WEAPON = 1u << 8,      // a weapon script's unk_5FC8FA49 (claim sm4sh.weapon.sound-op): dropped when the same sound started within 3 ticks
    S4SE_F_UNIQUE = 1u << 10,     // after the unique test (unk_A0FA2515, claim sm4sh.audio.se-unique-test): dropped while the owner's sound args[2] plays
    S4SE_F_SLOT = 1u << 9,        // the MSC's 0x2717: the status's one held sound, ended by 0x2718 with no id (S4STOP_SLOT) or the status's end
    S4SE_F_VARIANT = 0xF0u,       // Sound_Effect / 2 / 3 / 4: which of them (bits 4..7: 1..4), kept for the record
};
enum {
    S4STOP_STATUS = 1u << 0,      // a status change / STOP_SE_STATUS: the transient sounds and the held one (S4SE_F_SLOT)
    S4STOP_TRANSIENT = 1u << 1,   // a motion change: the transient sounds
    S4STOP_ALL = 1u << 2,         // STOP_SE_ALL
    S4STOP_LOOPS = 1u << 3,       // a weapon going: the owner's looping sounds (a one-shot plays out)
    S4STOP_SLOT = 1u << 4,        // the MSC's 0x2718 with no id: the owner's S4SE_F_SLOT sound
    S4STOP_SPECIAL_END = 1u << 5, // a fighter left its specials' statuses for a common one: its looping sounds but PLAY_SE_REMAIN ones
};

// A sound script op (the sound thread's): emits, and says where the thread goes. Changes nothing the sim
// computes.
u32 sm4sh_sound_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
u32 sm4sh_sound_thread_op(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs, bool prop);
// A game script's sound call: true if it was one.
bool sm4sh_sound_game_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
// The MSC's SoundModule requests (sys 0x1E; claim sm4sh.audio.msc-sound): selector 0x2710 (id, ...), 0x2716 (id) and 0x2717 (id) play a sound,
// 0x2714 (id) and 0x2718 (id) end the emitter's sounds of that id, 0x2715 (handle) the one 0x2710 answered that handle, 0x2718 with no
// id the one 0x2717 played (claim sm4sh.audio.msc-handle: the handle answered is the sound's id, so the stop needs no state). `kind` is whose sequences a sequence id
// names (the fighter's, or an article's owner's). True if the selector is one of them; emits only (and answers *ret).
bool sm4sh_sound_msc(World *w, Entity *e, u32 kind, u32 sel, const u32 *a, u32 n, u32 *ret);
// A weapon goes (despawned): its looping sounds end.
// A weapon's sound its code plays (no script of ours runs it: Villager's balloons' pop, sm4sh_art_dhj.c).
void sm4sh_sound_weapon_se(World *w, Entity *e, u32 id);
void sm4sh_sound_weapon_gone(World *w, Entity *e);
// A motion change (before the new motion's scripts start): its transient sounds end.
void sm4sh_sound_motion(World *w, Entity *e);
// A smash's charge (claim sm4sh.smash.hold-motion: a motion of its own in the game, the sim keeping the start motion at rate 0): `hold`, the
// charge entered, the sound thread plays the hold motion's sound script (the charge sound, snd_se_common_smash_start*; sm4sh_game.c steps it on
// the charge's frame); !hold, the charge let go, the smash motion's script again from the held frame, its earlier sounds skipped.
void sm4sh_hold_sound(World *w, Entity *e, bool hold);
// A status change (Sm4shExt.prev_status -> .status): the old status's sounds end; leaving the specials' statuses for a common one, the
// fighter's loops (claim sm4sh.audio.special-end-loops).
void sm4sh_sound_status(World *w, Entity *e);
void sm4sh_sound_stop_all(World *w, Entity *e);
// A sound the game's own code plays (flags S4SE_F_*, alt as S4_EV_SE's args[2]) or stops by id, as e's.
void sm4sh_sound_play(World *w, Entity *e, u32 id, u32 flags, u32 alt);
void sm4sh_sound_stop(World *w, Entity *e, u32 id);   // every sound the owner holds (the results sandbox's taunt cancel)
// The hitbox's sound fields (Hitbox arguments 19 SFXLevel, 20 SFX), kept in Hitbox.sound (level | type << 8).
void sm4sh_sound_hitbox(Hitbox *hb, s32 level, s32 type);
// A hit connected on `victim` from `atk`'s hitbox.
void sm4sh_sound_hit(World *w, Entity *victim, const Entity *atk, const Hitbox *hb);
// The KO's voice (S4_COMMON_KO_VOICE): entry n of the fighter's KO voice list.
void sm4sh_sound_ko_voice(World *w, Entity *e, u32 n);
