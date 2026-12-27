// nightmiss.h — the near-miss variation (nightvar.h NV_NEARMISS; FRONTEND §3.10 "near miss"): scenes (nightscene.h) of the moves that came
// CLOSEST to landing without connecting, the opponent neither shielding nor invulnerable. The match log (nightrec.h) is replayed once after
// the victory lap, a few ms of it a frame (nightmiss_scan); every tick each fighter's active hitboxes that may touch an opponent are measured
// against its hurtboxes with the opponent's own game's shape test (XgRules.test_hurt on the XHit, the radius grown until it reaches: the gap).
// A hitbox of an attack that never connected on that opponent, and not while it was shielding or intangible / invincible, is a candidate;
// each attack instance keeps its closest tick. The best few, spaced apart, become the scenes' windows (nightscene_plan_src), shown by the
// scenes' own machinery: tracking camera, slow motion over the closest tick. Presentation only: nothing here reaches a session.
#pragma once
#include "nightscene.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NmConfig {
    s32 count;      // moments shown (1..NS_MAX_SCENES)
    f32 slowmo;     // the speed over the closest tick (1: none)
    f32 gap;        // the widest gap that counts, in fractions of the opponent's height
    s32 lead, tail; // World ticks of a scene before and after its closest tick
} NmConfig;

NmConfig *nightmiss_config(void);
void nightmiss_defaults(NmConfig *c);

// The scan of s's match log (World ticks t0.. up to `decided`, the decision's tick), a few ms per call: -1 while it works, else how many
// windows it chose (0..count, written to out): 0 means the match had no near miss (the scenes show instead). Call every frame until it
// returns >= 0 (a new match starts it over).
s32 nightmiss_scan(const FSession *s, u32 decided, NsWindow *out);

#ifdef __cplusplus
}
#endif
