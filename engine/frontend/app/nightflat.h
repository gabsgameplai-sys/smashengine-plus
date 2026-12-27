// nightflat.h — the night victory screen's FLAT variation (NV_FLAT; nightex.h): the match's windows replayed (the match log, nightrec.h)
// straight on to the stage with NO perspective (an orthographic camera, models_set_ortho), the stage drawn without its background (the void's
// stage split, nightvoid_stage_split, so its per-stage table applies here too), over black. A stationary frame: the stage's collision bounds
// and where the fighters went, with a margin. Presentation only.
#pragma once
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NfConfig {
    f32 zoom;        // x the frame (1: the stage and the fighters' range with the margin)
    f32 margin;      // round the frame, a fraction of its size each side
    bool fighters;   // the frame takes in where the fighters went (else the stage's bounds alone)
} NfConfig;

NfConfig *nightflat_config(void);
void nightflat_defaults(NfConfig *c);
void nightflat_restart(void);   // a setting changed: measure the frame again

#ifdef __cplusplus
}
#endif
