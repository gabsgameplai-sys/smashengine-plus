// bakeseq.h — the select screen's live fighter after a baked still (FRONTEND §3.13 "The pose studio"): the
// animation a fighter's data/css/portrait_bake.toml spec (bakeport.h BakeSpec) asks for, as a small state machine,
// and the spec file written back by the pose studio. GPU-free (library smuiart); the drawing is models.c's.
//
//   hover   the baked still shows at once and the model is asked for (LOADING);
//   loaded  the live model appears exactly at the still's pose and camera, plays the still's motion on for
//           `still_play` frames (or to its end), then blends into the idle loop (`blend[0]` frames);
//           The two loops (idle, select_idle) play their part of the motion ([from, to], idle_frames) closed by their
//           mode (wrap with an optional crossfade seam, pingpong, hold), bake_seq_loop_frame;
//   press   (the player locks the fighter in) idle blends into the select motion's [from, to] (`blend[1]`); at its
//           end it goes on into the `select_idle` loop (`blend[2]`) while the fighter stays locked in, or, without
//           one (SSB64), blends back into idle (`blend[2]`); a release from either blends back to idle (`blend[0]`);
//   leave   hovering another fighter (another key) starts over.
//   late    a press while it loads (the lock-in's voice already playing): when the model arrives it cuts to where the
//           select motion would be by now, `press_age` frames after the press (into its select_idle loop, or back to idle,
//           when it would be over), not the still's motion and idle with the select started late or never.
// With `spin` the live model also turns as SSB64's select screen turns it (css_spin_step): 2 degrees a frame while
// hovered, and on a press 20 a frame to the front before the select motion starts.
//
// Presentation only: nothing here reaches the sim, the session or netplay. Times are 60 Hz frames.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "bakeport.h"
#include "sm_types.h"

// SSB64's turntable (ref: src/mn/mnplayers/mnplayersvs.c mnPlayersVSFighterProcUpdate; the rule models.c's
// select-screen panels have always used): unselected, `rot` turns 2 degrees a frame; selected and not yet `posed`,
// 20 a frame until it passes 360 (then 0, posed), at once when already front (< 0.1). The caller clears `posed`
// when the selection changes.
void css_spin_step(f32 *rot, bool *posed, bool selected, f32 dt);

enum { BSEQ_STILL, BSEQ_IDLE, BSEQ_SELECT, BSEQ_SELECT_IDLE, BSEQ_TRACKS };   // the motions a sequence plays
enum { BSEQ_OFF, BSEQ_LOADING, BSEQ_PLAY, BSEQ_LOOP, BSEQ_SPIN, BSEQ_SELECTING, BSEQ_HELD, BSEQ_PHASES };   // phases
#define BSEQ_CATCHUP_MAX 1200.0F   // a late model's catch-up, at most (frames: 20 s; the loops past it look the same)
extern const char *const kBakeSeqPhaseNames[BSEQ_PHASES];

// The tracks' motions' lengths (their last frame; <= 0: a single frame; < 0 for the select and select_idle tracks: none).
typedef struct BakeSeqLens { f32 len[BSEQ_TRACKS]; } BakeSeqLens;

typedef struct BakeSeq {
    u64 key;                       // what it plays for (the caller's: game, fighter, costume)
    u8 phase;                      // BSEQ_*
    bool pressed;                  // the press as last seen (edges start and end the select motion)
    s8 cur, prev;                  // the track playing and the one it blends from (-1: no blend)
    f32 cur_t, prev_t;             // each one's clock: frames into its motion; a loop's frames since it began
                                   // (< 0: the lead-in before its `from`; bake_seq_loop_frame maps it to a frame)
    f32 cur_f[3], prev_f[3];       // what they show (bake_seq_step's last): frame, the seam's frame, its weight
    f32 blend_t, blend_len;
    f32 played;                    // frames of the still's motion played
    f32 live;                      // frames since the live model showed (0 while loading)
    f32 rot;                       // the spin, degrees
    bool posed;                    // the spin: facing front after a press
    f32 press_age;                 // while loading: frames since the press (< 0: none, or it arrived pressed: no press); the
                                   // caller may set it (a costume change carrying the old one's press: models.c)
} BakeSeq;

void bake_seq_reset(BakeSeq *q, u64 key);
// One step of dt frames. key: what is hovered (a change starts over); loaded: the model can be drawn now; pressed:
// the player has the fighter locked in.
void bake_seq_step(BakeSeq *q, const BakeSpec *s, const BakeSeqLens *len, u64 key, bool loaded, bool pressed, f32 dt);
// The pose to draw: track[1] at t[1] over track[0] at t[0] by weight w (track[0] -1: track[1] alone), turned by rot.
// A loop at its wrap seam is itself two frames: track k's pose is its frame t[k] blended toward t2[k] by w2[k].
typedef struct BakeSeqPose { s8 track[2]; f32 t[2]; f32 w; f32 rot; f32 t2[2], w2[2]; } BakeSeqPose;
void bake_seq_pose(const BakeSeq *q, BakeSeqPose *out);
// A loop's frame (loop BAKE_LOOP_IDLE or BAKE_LOOP_SELECT_IDLE of the spec, its motion's last frame len) at clock u
// (frames since the loop began; u < 0 the lead-in, from + u): f, and at a wrap's seam the head's frame f2 it blends
// toward by w (0 elsewhere). wrap: [from, to] then back to from, a seam of N frames starting the head (from ..
// from + N) under the tail's last N, so after the first pass it runs from + N .. to; pingpong: from .. to .. from;
// hold: from .. to, then to.
typedef struct BakeLoopFrame { f32 f, f2, w; } BakeLoopFrame;
void bake_seq_loop_frame(const BakeSpec *s, s32 loop, f32 len, f32 u, BakeLoopFrame *out);
// A game's own animation name made readable, the one way every game's is ("Win2Wait" -> "win2_wait", "AppealHiR" ->
// "appeal_hi_r", "AppealSR" -> "appeal_s_r", "SpecialNLoop" -> "special_n_loop", "AttackS4S" -> "attack_s4_s", as
// Ultimate spells its motion kinds): lower case, a '_' before each capital (digits stay with the word before them);
// '_', ' ', '-' kept as one '_'. The pose names of portrait_bake.toml and the pose studio's list.
void bake_motion_name(const char *raw, char *out, size_t n);
// A frame within a motion whose last frame is len: t >= 0 from its start, t < 0 from its end (-1: its last frame).
f32 bake_seq_frame(f32 t, f32 len);
// The select track's end frame under the spec.
f32 bake_seq_select_end(const BakeSpec *s, f32 len);
// The motions a spec's tracks play: the still's (spec motion), the idle loop's ("wait" when unset), the select's
// (bake_seq_select_default when unset) and the select_idle loop's ("" for none).
const char *bake_seq_motion(const BakeSpec *s, s32 game, s32 track);
// The select motion when a spec names none: SSB64's and Melee's select-screen pose ("selected"), the others' up taunt
// ("appeal_hi", as their 3D panels always played).
const char *bake_seq_select_default(s32 game);

// --- a fighter without some of the spec's motions (some fighters lack win2/win3 or "selected"); models.c models_seq_resolve picks, portraitbake bakes the result, so the still and the sequence agree ----
// The motions to try in turn for a missing `name`, best first, into out (at most max): another win of the same kind
// ("win2" -> win1, win3, ...; "win2_wait" -> win1_wait, win3_wait, ...; SSB64 up to win4), then the taunts, the
// wins, the wait and "selected" (each once, never `name`). Ultimate's spelling ("win_2_wait") is kept. Returns the count.
s32 bake_motion_fallbacks(s32 game, const char *name, char (*out)[BAKE_NAME], s32 max);
// Every one of the spec's motion fields (still, face, idle, select, select_idle) naming `from` names `to` instead.
void bake_spec_rename_motion(BakeSpec *s, const char *from, const char *to);
// What a bake actually shows (portraitbake's pose: the spec's, or a fallback's when the fighter lacks it): its still.
typedef struct BakeStill { char motion[BAKE_NAME]; f32 frame, yaw; char face[BAKE_NAME]; f32 face_frame; } BakeStill;
// The sequence starting from a bake's still that isn't the spec's (an older bake's fallback): the still is the bake's,
// and an idle that was the still's own motion loops the bake's motion whole instead (the linked select idle with it; a
// select that stopped where that loop started plays to its end and blends). False: the still was the spec's already.
bool bake_spec_rebase_still(BakeSpec *s, const BakeStill *b);

// --- the spec file written back ----------------------------------------------------------------------------------------
// Whether two tables say the same (their set fields and those fields' values).
bool bake_spec_table_equal(const BakeSpecTable *a, const BakeSpecTable *b);
// One table as the file writes it: its header and its set keys in a fixed order. Returns the length.
size_t bake_spec_table_text(const BakeSpecTable *t, char *buf, size_t n);
// `text` (a file that parsed as `was`) with the tables that differ in `now` rewritten in place, key by key (an unchanged
// key's line as written, a changed one in its place with its comment, a key no longer set dropped, a new one after the
// table's last key, comment and blank lines where they were), the ones `now` lacks (or has empty) removed, and new ones
// inserted after the nearest table of their game that sorts before them (else at the end): everything else, comments
// included, stays byte for byte. malloc'd; NULL when text doesn't parse.
char *bake_specs_rewrite(const char *text, const BakeSpecs *now);
// A table of s (made if missing, NULL if full); bake_specs_prune drops the empty ones.
BakeSpecTable *bake_specs_table(BakeSpecs *s, s32 game, const char *id, s32 costume);
const BakeSpecTable *bake_specs_find(const BakeSpecs *s, s32 game, const char *id, s32 costume);
void bake_specs_prune(BakeSpecs *s);
// The grid cell's own placement of a group's bodies (bakeport.h `cell_bodies`; the pose studio's "cell bodies (K)"). put: body i (0 the
// first after the primary) of table t's cell_bodies set to b; when t has no cell_bodies yet it is seeded first from `cell`, the spec the
// cell's bake is made from as it resolves now (bake_spec_cell: cell_bodies from another table of the chain, else the shared `bodies`), so
// every other body stays where the cell shows it. False: i is past the group (cell->nbody). reset: t's cell_bodies taken out (the cell back
// to the chain's, at the end the shared `bodies`), the other cell_* keys kept; false when t had none.
bool bake_table_cell_body_put(BakeSpecTable *t, const BakeSpec *cell, s32 i, const f32 b[BAKE_BODY_F]);
bool bake_table_cell_bodies_reset(BakeSpecTable *t);
// Whether t sets cell_bodies.
bool bake_table_has_cell_bodies(const BakeSpecTable *t);
