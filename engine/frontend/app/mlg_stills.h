// mlg_stills.h — the MLG final blow's STILLS (ui/mlgcine.h MLG_STILLS, 22.50 to 33.75 s of the song): six moments of the match in super slow motion, a
// hard cut between them, each from a camera of its own. See mlg_stills.c; the director (mlgdirector.h) is the only caller.
//
// Dev: $SM_MLG_GRADE=orange|pink|fried|green (or 0..3) picks the colour grade (the default orange and teal); $SM_MLG_STILLS_TRACE=1 logs the plan and
// each shot's camera. Pictures: mlgdirector.h's --demo-final-blow with --mlg-at <song seconds> (a still starts at mlgcine_still_start).
#pragma once
#include "mlgdirector.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const MlgShotModule mlg_stills_module;

struct PackPlayer;
// The sound pack's player (for its hit marker's picture), NULL none: set by the app each frame.
void mlg_stills_set_pack(struct PackPlayer *pp);
// Draw the module's invisible warm-up (pipelines, images) inside the open pass: called during the cinematic's FREEZE.
void mlg_stills_warm(void);
// The grade the stills draw in (the chosen look) with the given cut flash and chromatic split: the trickshot's shots carry it on (mlg_trick.c).
void mlg_stills_grade(f32 aspect, f32 flash, f32 split, PostGrade *g, PostGradeX *x);

#ifdef __cplusplus
}
#endif
