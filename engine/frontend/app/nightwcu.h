// nightwcu.h — the night victory screen's WIRE CLOSE-UP variation (NV_WIRECU, key "wire_closeup"; nightex.h; the default since 2026-12-22, nightvar.h, weight 0): a sequence of
// SM_WCU_SCENES (10) scenes of the match, each replayed from the log with only the fighters drawn, in thin wireframe (the wire look's model pass:
// MESH_CAPTURE_WIRE, nightscene.c "the wire look") with a crisp outline and depth contours, over black. Each scene animates in on the top-left to
// bottom-right sweep (mesh_set_wire_in) and, while the next animates in, out on the same sweep (the in reversed). Five types, dealt by a tunable mix
// (W1..W5 or ORDER), never two on the same moment: 1 the pair at a hit, orbiting (the first version's picker); 2 the victor after a strong hit; 3 the
// victim launched by one; 4 a dutch (rolled) angle on a hit, the fighters drawn apart when they overlap on the screen; 5 the ant's view (at most
// ANT_TILT degrees off straight up, following the pair). Types 1-3 shed 75 % of the victim's extremities' triangles (arms, legs, head, tails; the skeleton's
// rule in nightwcu.c limb_segments), each piece moving with its vertices' velocity from the animation plus the launch (mesh_set_shed, LIMB mode); the victim
// plays on. Presentation only. The tunables are $SM_WCU_<NAME> (nightwcu.c cfg(); FRONTEND.md "The wire close-up, scenes"); dev: SM_WCU_ONLY=<n> (one
// scene, looping), SM_WCU_CLOCK=<s> (the clock held), SM_WCU_TRACE=1.
#pragma once
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

// (the entry points are nightex.h's: nightwcu_pre_frame, nightwcu_showing, nightwcu_draw, nightwcu_shutdown)

#ifdef __cplusplus
}
#endif
