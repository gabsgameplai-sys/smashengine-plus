// melee_effect.h — Melee's visual effects leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3),
// like its sounds (melee_sound.h). The sim says *which* effect starts *when* and *where*, at the places
// the game's code spawns one (efSync_Spawn / efAsync_Spawn and the hit pipeline's sparks); the
// presentation (melee_vfx.c) plays it: the effect banks, particles, model effects.
//
// Nothing here writes sim state or draws a random number: the game's own draws for its effects (the
// hit spark's variant, a script GFX command's jitter, the particles themselves) are the presentation's,
// from its own stream. An event only reads what the sim already computed; with no event sink attached
// (the traces, the tests) the calls return at once.
//
// Events (SimEvent.kind), besides the fighter script's own GFX (0x0A), afterimage (0x31) and
// footstep/landing (0x36/0x37) commands, which go out raw (their words; melee_game.c script_op):
//   MELEE_EV_GFX       an effect id spawns. args[0] = gfx id | MEK_* spawn kind << 16 | MEF_* << 24;
//                      args[1] = joint | second joint << 16 (0xFFFF none); args[2..4] = a vector (f32
//                      bits: MEK_WORLD a world position, the offset kinds an offset in the joint's
//                      space); args[5], args[6] = the call's float arguments in order (a facing, an
//                      angle, a scale, a damage); args[7] = a colour index (the KO blast's).
//   MELEE_EV_HIT_SPARK a hitbox connected (ftColl_8007A06C -> ftColl_80078538): args[0] = element,
//                      args[1] = sfx severity | hit_spark_variant << 8 | (kb >= ftCommonData x3F0) << 16,
//                      args[2..4] = the contact point, args[5] = damage (f32, the game's (u32) of it),
//                      args[6] = the victim's facing (f32), args[7] = ftCommonData x3F4 (the extra
//                      spark's 1-in-n).
//   MELEE_EV_MOTION    the fighter changed motion (Fighter_ChangeMotionState): args[0] = its motion
//                      flags (Ft_MF_KeepGfx keeps its state-bound effects; Ft_MF_KeepSwordTrail its
//                      sword trail), args[1] = the new motion state.
//   MELEE_EV_GFX_KILL  the fighter's effects end (ftCommon_8007DB24 / efLib_DestroyAll).
//   MELEE_EV_GFX_PAUSE the fighter's effects pause (args[0] = 1, efLib_PauseAll) or resume (0) for its
//                      hitlag, in states that ask for it (Fighter_SetEffectHitlagCallbacks).
//   MELEE_EV_COLANIM   a colour animation the game's code starts (ftcolanim.c:ftCo_800BFFD0): args[0] = its
//                      id, args[1] = the frames it lasts (0: its script's), args[2] = 1 to end it instead
//                      (ftCo_800C0200), args[3] (optional) = ticks the presentation waits before its first frame. The scripts' own (commands 0x2E ColAnim / 0x2F ColAnimReset) go out raw,
//                      and what the World shows (hit statuses, timed invincibility, the revival) the
//                      presentation reads (melee_colanim.h, melee_vfx.c).
//   MELEE_EV_QUAKE     the game's code asks for a camera quake (cm/camera.c:Camera_RequestQuake): args[0] = its kind
//                      (CmQuakeKind: 2 small, 3 medium, 4 large). The scripts' own (GFX 0x513..0x515) go out with the raw
//                      GFX command; the presentation shakes its camera (melee_quake.h).
#pragma once
#include "sm_sim.h"

enum { MELEE_EV_GFX = 0x110, MELEE_EV_HIT_SPARK = 0x111, MELEE_EV_MOTION = 0x112, MELEE_EV_GFX_KILL = 0x113,
       MELEE_EV_GFX_PAUSE = 0x114, MELEE_EV_COLANIM = 0x115, MELEE_EV_QUAKE = 0x116 };
// The raw fighter script commands the presentation reads (their SimEvent.kind is the opcode).
enum { MELEE_CMD_GFX = 0x0A, MELEE_CMD_AFTERIMAGE = 0x31, MELEE_CMD_FOOTSTEP = 0x36, MELEE_CMD_LANDING = 0x37,
       MELEE_CMD_COLANIM = 0x2E, MELEE_CMD_COLANIM_RESET = 0x2F };

// Spawn kinds (ef/types.h EF_SpawnKind, plus a world position)
enum {
    MEK_ATTACH = 0,              // on the joint (it follows it)
    MEK_POS = 1,                 // at the joint's world position now
    MEK_POS_OFFSET = 2,          // at the joint's matrix times the offset
    MEK_ATTACH_PARAM = 3,        // on the joint, with float arguments
    MEK_POS_PARAM = 4,
    MEK_POS_OFFSET_PARAM = 5,
    MEK_POS_OFFSET_PARAM2 = 6,
    MEK_ATTACH_OFFSET = 7,       // on the joint, with a vector argument
    MEK_WORLD = 9,               // at a world position (the vector)
};
enum {
    MEF_DESTROY_ON_CHANGE = 1 << 0,   // ends at the owner's next motion change unless it keeps its GFX
    MEF_FREE = 1 << 1,                // no parent (the game's gobj NULL): the event's entity only keys it
    MEF_ANGLE_OF = 1 << 2,            // the float argument is atan2f(-f1, f2), taken by the presentation
                                      // (the sim has no libm): the launch smoke's trajectory
};
#define MELEE_MF_KEEP_SWORD_TRAIL (1u << 17)   // Ft_MF_KeepSwordTrail (the sword trail's reset)

// Whether anything listens (an event sink is attached): callers skip the work of an event's arguments
// otherwise.
static inline bool melee_gfx_live(const World *w) { return sim_ofc(w)->events.emit != NULL; }
// An effect id at a world position with no parent (efSync_Spawn(id, NULL, &pos, ...)), keyed by `key`
// (the fighter the event belongs to: every event needs one, for its (tick, entity, seq) key).
void melee_gfx_at(World *w, const Entity *key, u32 gfx, Vec3 pos, f32 f1, f32 f2);
// An effect id on or at a joint (spawn kind MEK_*), offset in the joint's space, float arguments.
void melee_gfx_joint(World *w, const Entity *owner, u32 gfx, u32 kind, s32 joint, Vec3 off, f32 f1, f32 f2, u32 flags);
// The same with a second joint (efSync_Spawn's two-joint effects: Falcon Punch's trail, 0x48F / 0x50B).
void melee_gfx_joints(World *w, const Entity *owner, u32 gfx, u32 kind, s32 joint, s32 joint2, Vec3 off, f32 f1, f32 f2,
                      u32 flags);
// The KO blast (ft_0D31.c spawnDeadEffect): 0x42B (0x42C wireframes) at pos, angle, scale, colour index.
void melee_gfx_ko(World *w, const Entity *e, u32 gfx, Vec3 pos, f32 angle, f32 scale, u32 colour);
// The shield bubble (ftCo_Guard.c ftCo_80092158: efSync_Spawn(id, gobj, shield joint, the colour)):
// 0x417 (GuardOn), 0x418 (Guard), 0x419 (GuardSetOff) on `joint`, ended by the next motion change;
// args[7] the colour index (Player_GetUnk45: the port). Its alpha follows the light shield in the
// presentation (efLib_Cb_ApplyStoredAlpha), its size the shield joint's scale.
void melee_gfx_shield(World *w, const Entity *e, u32 gfx, s32 joint);
// The hit pipeline's spark for one damage-log entry (ftColl_8007A06C's spawnHitEffect).
void melee_gfx_hit_spark(World *w, const Entity *victim, u32 element, u32 severity, Vec3 pos, f32 damage, bool strong);
void melee_gfx_motion(World *w, const Entity *e, u32 mflags, s32 msid);
void melee_gfx_kill(World *w, const Entity *e);
// A colour animation the game's code starts (ftCo_800BFFD0(fp, id, frames)) or ends (ftCo_800C0200(fp, id)).
void melee_gfx_colanim(World *w, const Entity *e, s32 id, s32 frames);
void melee_gfx_colanim_reset(World *w, const Entity *e, s32 id);
// The same as melee_gfx_colanim, first shown a tick later: one a fighter's input phase starts (the smash charge: traced, tests/melee_gfx/
// gfx_smash_charge.txt) shows its first frame on the next tick, where the hits' and scripts' show it on their own.
void melee_gfx_colanim_late(World *w, const Entity *e, s32 id, s32 frames);
// A camera quake the game's code requests (Camera_RequestQuake(kind, pos); the camera does not use the position).
enum { MELEE_QK_SMALL = 2, MELEE_QK_MEDIUM = 3, MELEE_QK_LARGE = 4 };   // CmQuakeKind
void melee_gfx_quake(World *w, const Entity *e, s32 kind);
