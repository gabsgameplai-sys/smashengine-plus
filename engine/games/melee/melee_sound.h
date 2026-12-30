// melee_sound.h — Melee's sounds leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3,
// research/survey/audio.md §4.2).
//
// The sim decides *what* plays and *when*, as the game's fighter code does (the subaction sound
// commands, the hard-coded calls in the states, the hit sounds of the hit pipeline); the
// presentation (engine/audio, melee_audio.c) decides how it sounds: the .sem script, the sample,
// voices, volume. Nothing here changes what the sim computes, with one exception kept on purpose:
// the random picks. Melee draws its gameplay RNG (HSD_Randi) for the smash voice (0x12), the random
// sound command (0x26), ft_PlaySFX's pitch roll on ids 332-370, the sword clank's pick, the damage
// voices and the stage music's alternate-song roll. We draw rng_cosmetic instead and emit the
// resolved choice, so a resim re-emits the same event (it confirms instead of flickering) and the
// coupling to gameplay RNG is dropped (research/melee/divergences.toml melee.audio.*).
//
// Events (SimEvent.kind; the raw cosmetic command kinds stay below 0x100: fighter script opcodes
// 0x00-0x3F, item commands 0x40 | op):
//   MELEE_EV_SFX       a sound starts. args[MSFX_*] below.
//   MELEE_EV_SFX_STOP  the owner's tracks key off: args[0] = MeleeSfxTrackBit mask,
//                      args[1] = MSTOP_* flags. Applied by the presentation only once confirmed.
//   MELEE_EV_BGM       the stage's music, once, by the match's first fighter (a match whose first fighter is another game's:
//                      the stage's own event, entity -1, on the match's first tick: melee_sfx_bgm_stage): args[0] = the cosmetic
//                      roll (u32) that Ground_801C24F8's alternate-song test reads, args[1] = the
//                      stage's StKind. The song itself is the stage file's (grGroundParam), which the
//                      presentation reads: a pure function of the event, so it confirms like the rest.
// A sound's owner is the emitting entity (SimEvent.entity): a fighter, or an item.
#pragma once
#include "sm_sim.h"

enum { MELEE_EV_SFX = 0x100, MELEE_EV_SFX_STOP = 0x101, MELEE_EV_BGM = 0x102 };

// MELEE_EV_SFX arguments.
enum {
    MSFX_ID,        // the sound id (bank * 10000 + index), after the game's remaps
    MSFX_VOL,       // 0..127, the caller's volume (lbAudioAx doubles it)
    MSFX_PAN,       // 0..127, 64 = centre (a .sem script's own pan overrides it at its first flush)
    MSFX_TRACK,     // 0: none; a per-owner track base (MeleeSfxTrack; an item's slots 0xF1, 0xF2), or a
                    // shared track number. MSFX_F_STEP: the command's 0x11 behaviour instead
    MSFX_PITCH,     // cents (s32): ft_PlaySFX's roll
    MSFX_FLAGS,     // MSFX_F_*
    MSFX_EXTRA,     // MSFX_F_STEP: (landing's cmd_flag << 10) | (0 footstep, 1 landing, 2 bound) << 8 | the floor
                    // line's material (mpLineGetFlags & 0xFF); MSFX_F_POSITIONAL: the sound object's
                    // pan mode << 24 | left pan << 16 | right pan << 8 | (direction > 0)
    MSFX_EXTRA2,    // MSFX_F_POSITIONAL: the object's frame count; a bound: its speed's tier (0..3)
    MSFX_NARGS
};
enum {
    MSFX_F_OWNER = 1u << 0,      // MSFX_TRACK is a per-owner track: a new sound on it cuts the owner's last one
    MSFX_F_SHARED = 1u << 1,     // MSFX_TRACK is a shared track (the hit sounds'): cuts anyone's last one on it
    MSFX_F_VOICE = 1u << 2,      // a voice (the owner's voice track): the local voice volume applies
    MSFX_F_STEP = 1u << 3,       // a footstep / landing command: the id comes from the floor's material
    MSFX_F_POSITIONAL = 1u << 4, // a sound object (0x27): its pan follows the owner across the screen
    MSFX_F_RANDOM = 1u << 5,     // the id is a random pick (the game's HSD_Randi, our rng_cosmetic)
    MSFX_F_HIT = 1u << 6,        // a hit sound (lbColl_80005BB0's): the presentation's per-game hit level in mixed matches
};
// Per-owner tracks: lbAudioAx_80023870's track = base + 2 * port + sub (ft_0881.c).
typedef enum MeleeSfxTrack {
    MSFX_TR_VOICE = 0x1E, MSFX_TR_2A = 0x2A, MSFX_TR_SWING = 0x36, MSFX_TR_42 = 0x42, MSFX_TR_4E = 0x4E,
    MSFX_TR_5A = 0x5A, MSFX_TR_72 = 0x72, MSFX_TR_7E = 0x7E,
} MeleeSfxTrack;
// A per-owner track's bit in a stop mask (MSFX_TR_* in the order above), -1 if not one.
s32 melee_sfx_track_bit(u32 track);
#define MSTOP_ALL 1u   // ft_80088C5C / ft_80088A50: every track of the owner, and its sound objects

// Sound ids that aren't sounds: "none" (lbAudioAx_800237A8) and "key the track off" (80023870).
#define MELEE_SFX_NONE 0x83D60
#define MELEE_SFX_KEYOFF 0x83D61

// --- what the sim calls ------------------------------------------------------------------------
// The subaction sound commands (ftaction.c): 0x11 SFX, 0x12 SmashVoice, 0x26 RandomSFX,
// 0x27 PositionalSFX, 0x36 FootstepFX, 0x37 LandingFX. `args` are the command's raw words. True if
// `op` was one of them (it is then not emitted raw).
bool melee_sfx_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
// An item's sound command (itanimlist.c:it_8027978C, item op 0x10). True if handled.
void melee_sfx_item_play(World *w, Entity *it, s32 id, u32 vol, u32 pan);
bool melee_sfx_item_op(World *w, Entity *it, u32 op, const u32 *args, u32 nargs);
// ft_PlaySFX (ft_0877.c): track 0, the pitch roll on ids 332-370.
void melee_sfx_play(World *w, Entity *e, s32 id, u32 vol, u32 pan);
// The stage's own sound (ref: ground.c:Ground_801C53EC, lbAudioAx_800237A8(id, 0x7F, 0x40)): no fighter or item owns it.
void melee_sfx_stage(World *w, s32 id);
// ft_800881D8 (the voice track, cutting 0x2A) and the other per-track wrappers (ft_0881.c).
void melee_sfx_play_track(World *w, Entity *e, s32 id, u32 vol, u32 pan, MeleeSfxTrack base);
// A random voice of an FtSFXArr (ft_800889F4): `arr` its address in the Melee arena, 0 = none.
void melee_sfx_play_random(World *w, Entity *e, DataAddr arr);
// The owner's tracks key off (mask of melee_sfx_track_bit bits; MSTOP_ALL in flags for all).
void melee_sfx_stop(World *w, Entity *e, u32 mask, u32 flags);
// Fighter_ChangeMotionState: without Ft_MF_KeepSfx the 0x42, 0x4E and 0x2A tracks key off.
void melee_sfx_motion_change(World *w, Entity *e, u32 mflags);
// The fighter's FtSFX (ftData.x4C) field at `off` (an id), or MELEE_SFX_NONE without one.
s32 melee_sfx_field(const World *w, const Entity *e, u32 off);
DataAddr melee_sfx_array(const World *w, const Entity *e, u32 off);

// The hit sound of a hitbox that connected (ftColl_80078C70 after ftColl_80076ED8): played by the
// fighter hit. `invincible`: the target's hurtbox didn't take it (the 141-143 "tink").
// True if it played a sound (an id past the table, or one of the game's silent ones, plays none).
bool melee_sfx_hit(World *w, Entity *victim, u32 sfx_kind, u32 sfx_severity, bool invincible);
// The clank of two hitboxes (ftColl_800784B4): the sword pair's pick is random.
void melee_sfx_clank(World *w, Entity *e, bool both_slash);
// ftCo_8008DCE0's damage sounds, decided at the launch (0: none, 1: x1C tier, 2: x20 tier), and
// ftCo_80090718, which plays them when hitlag ends (or at once with no hitlag).
void melee_sfx_damage_set(World *w, Entity *e, f32 scaled_kb, bool may_voice);
void melee_sfx_damage_play(World *w, Entity *e);
// ftCo_DownBound.c:ftCo_800976A4: a fighter hitting the floor (DownBound): the thud by the speed's
// tier (ftCo_80097630) from the floor's material and the common table (MSFX_F_STEP kind 2).
void melee_sfx_bound(World *w, Entity *e);
// The stage music's roll (MELEE_EV_BGM), on the match's first tick.
void melee_sfx_bgm(World *w, Entity *e, u32 stkind);
// The same for a Melee stage whose match has no Melee fighter first (entity 0 another game's, or none): the stage emits it
// (melee_ground_step on the match's first tick). Without it a cross-game match there had no music (PT-MUSICFIX, 2026-12-29).
void melee_sfx_bgm_stage(World *w);
