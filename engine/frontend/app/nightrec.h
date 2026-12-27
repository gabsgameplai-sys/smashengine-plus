// nightrec.h — the live match's log for the night victory screen's replayed variations (FRONTEND §3.10 "The night victory screen: the match
// log"; research/ui/night_variations.md "live-play recording"). Every match (local or netplay) keeps, through fsession's pad tap: each
// World tick's pads and victory-lap flag, the fighters' percents and last landed hits (the scene picker's input), and a Sim snapshot every
// few seconds (a bounded ring: when it fills, every other one goes and the spacing doubles). A rolled-back tick truncates the log to it, so
// what's left at the decision is the confirmed match. After the victory lap (the screen covered by the transition) the scenes are chosen
// from the log's hits (nightscene_choose) and built one per frame from the nearest snapshot (nightscene_take), ready before the results
// open. The victory studio's match plans its own (its replays record them). Presentation only: nothing here reaches a session.
#pragma once
#include "fsession.h"

#ifdef __cplusplus
extern "C" {
#endif

// Registers the pad tap (the scenes' own recording, nightscene_tap, rides on it).
void nightrec_init(void);
// Each frame, s the app's session; studio: it's the victory studio's match (it plans its scenes itself).
void nightrec_frame(const FSession *s, bool studio);
void nightrec_shutdown(void);

// --- reading the log (the replayed variations: scenes, void, ant's view, rewind, solitaire) -----------------------------------------------
// Valid from the match's first tick until the next match starts (so all through its results). World ticks t0 .. t0 + len - 1 are logged:
// the pads stepped from that tick, the lap flag, the percents at it.
// s's match has a log (its assets, at least one snapshot): the replayed variations can show.
bool nightrec_ready(const FSession *s);
u32 nightrec_t0(void);
u32 nightrec_len(void);
const MatchAssets *nightrec_assets(void);
// The snapshots' World ticks, ascending (up to cap into out; returns how many). They thin as the match goes (nightrec.c).
s32 nightrec_snapshots(u32 *out, s32 cap);
// sim (the caller's, calloc'd sizeof(Sim); sim_init'd here) set to World tick `tick`: the nearest snapshot at or before it, stepped
// with the logged pads. False: the log doesn't cover it. Costs ~0.03 ms a stepped tick.
bool nightrec_sim_at(Sim *sim, u32 tick);
// The logged match's landed hits (nightscene.h NsHit: pose tick, attacker, victim, KO or not, damage), chronological; *out is malloc'd (the
// caller frees it). 0 when there is no log.
struct NsHit;
u32 nightrec_hits(const FSession *s, struct NsHit **out);
// The same with the Subspace enemies' landed hits too (the Subspace Army, the Tabuu fight: an enemy's hit on a player, a player's on an enemy, and their KOs;
// nightrec.c "The Subspace enemies' landed hits"), chronological. An enemy is NR_ENEMY + its entity index in NsHit.a / .v (a player is its port). The wire
// close-up (nightwcu) and the scenes' picker (nightscene_choose) read this; the others read nightrec_hits.
#define NR_ENEMY 0x40
static inline bool nightrec_is_enemy(s32 ref) { return ref >= NR_ENEMY; }
u32 nightrec_hits_all(const FSession *s, struct NsHit **out);
// Enemy `ref` (NR_ENEMY + its entity index) in World w, in the stage's units: its box (its posed hurt parts', else its piece's size around its place) and its
// middle; false: it is not a living enemy there, or its middle is past the blast lines. nightrec_enemy_air: it is off the floor.
bool nightrec_enemy_box(const World *w, s32 ref, f32 lo[3], f32 hi[3]);
bool nightrec_enemy_body(const World *w, s32 ref, f32 out[3]);
bool nightrec_enemy_air(const World *w, s32 ref);
// One step of sim (at a logged tick) with that tick's pads and lap flag. False: past the log (sim untouched).
bool nightrec_step(Sim *sim);
// The fighters' percents logged at a tick (NULL: not logged).
const f32 *nightrec_pct(u32 tick);

#ifdef __cplusplus
}
#endif
