// ssb64_anim.h — SSB64 figatree animations as core Clips.
#pragma once
#include "sm_anim.h"
#include "ssb64_common.h"

// Build a Clip from a figatree file (loaded through the ROM file table). The clip's joint index
// j is fighter joint j+1, so joint 0 is TransN (root motion). max_streams bounds the header: the
// fighter's joints below TopN (SSB64Skel.njoints - 1). TraI (spline-path) tracks come out as
// sampled TraX/Y/Z tracks. Returns NULL on error.
const Clip *ssb64_clip_load(uint32_t anim_file, int max_streams);

// The same for a motion flagged SSB64_ANIM_ANIMJOINT (the Appear motions): the streams are AObjEvent32 commands
// (ref: ssb64 src/sys/objanim.c gcParseDObjAnimJoint), the header the same table of per-joint pointers. Values are
// the game's own floats. DObj SetFlags and owner-callback commands are not part of a Clip (counted, ignored).
const Clip *ssb64_clip_load_animjoint(uint32_t anim_file, int max_streams);
// The same for a table of AObjEvent32 streams in a loaded file (the attributes' shield_anim_joints[octant]; the streams
// may be in a file it references):
// `nstreams` entries at `table`, entry j driving the j-th joint of the subtree the game attaches it to, in tree order.
const Clip *ssb64_clip_load_table(vaddr32 table, uint32_t file, int nstreams);
// Clip.game_flags of a clip with a hidden DObj: SSB64_CLIP_HIDDEN | stream index | (the frame it is shown from) << 8.
#define SSB64_CLIP_HIDDEN 0x80000000u
static inline bool ssb64_clip_hidden(const Clip *c, f32 t, int *stream)
{
    if (!c || !(c->game_flags & SSB64_CLIP_HIDDEN)) return false;
    if (stream) *stream = (int)(c->game_flags & 0xFF);
    return t < (f32)((c->game_flags >> 8) & 0xFFFF);
}
