// ssb64_aobj.h — SSB64's AObjEvent32 animation streams: a DObj's joint stream or an MObj's material stream
// walked the way the game walks it every frame (ref: ssb64 src/sys/objanim.c gcParseDObjAnimJoint /
// gcParseMObjMatAnimJoint, gcPlayDObjAnimJoint / gcPlayMObjMatAnim). Used by the stage layers
// (ssb64_model.c), the model effects (ssb64_vfx.c) and the sim's moving stage collision (ssb64_stage.c:
// the yakumono, whose AMach is sim state there). Plain f32 arithmetic, no libm: sim-safe.
#pragma once
#include "ssb64_mem.h"

#define ANIM_NULL (-3.4028235e38F)      // AOBJ_ANIM_NULL (F32_MIN): no animation (any more)
#define ANIM_CHANGED (ANIM_NULL / 2.0F) // AOBJ_ANIM_CHANGED: just attached
#define ANIM_END (ANIM_NULL / 3.0F)     // AOBJ_ANIM_END: the stream ended this frame
enum { AK_NONE, AK_STEP, AK_LINEAR, AK_CUBIC };   // nGCAnimKind*
#define AM_TRACKS 15                    // 10 joint or material tracks, then 5 material colours

// Tracks: a joint stream's 0..2 rotation x/y/z, 3 TraI, 4..6 translation, 7..9 scale; a material stream's
// 0 texture id, 1/2 TraU/V, 3/4 ScaU/V, 5 next texture id, 6/7 ScrU/V, 8 LFrac, 9 palette id, then the
// colours 10 prim, 11 env, 12 blend, 13/14 the lights (nGCAnimTrack*).
enum { AM_PRIM = 10, AM_ENV = 11, AM_BLEND = 12 };

// One AObj (a track's interpolation state; ref: src/sys/objtypes.h AObj).
typedef struct AObjT { u8 kind, used; f32 linv, len, vb, vt, rb, rt; } AObjT;
// A DObj's or MObj's stream as the game walks it (the two differ only in the extra ops each accepts).
// `frame` is the object's anim_frame (<= 0 once the stream ended: what the effects' updates test).
// `speed` is the object's anim_speed (1; Pikachu's ground Thunder Jolt plays at 0.5: gcSetAllAnimSpeed); `dflags` the
// DObj flags the stream's SetFlags set (DOBJ_FLAG_NOTEXTURE 1, DOBJ_FLAG_HIDDEN 2).
typedef struct AMach { u32 pc; f32 wait, frame; bool mat; f32 speed; u16 dflags; AObjT t[AM_TRACKS]; } AMach;

void ssb64_am_init(AMach *a, u32 script, bool mat);
// One gcPlayAnimAll frame of a stream: parse, then advance the tracks.
void ssb64_am_step(const GbiMem *m, AMach *a);
// A track's value where its interpolation stands now. False: the track isn't animated.
bool ssb64_am_value(const AMach *a, int i, f32 *v);
// A colour track's RGBA now (tracks AM_PRIM..).
void ssb64_am_color(const AMach *a, int i, u8 out[4]);
