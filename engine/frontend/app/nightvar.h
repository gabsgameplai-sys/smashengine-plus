// nightvar.h — the night victory screen's VARIATIONS (FRONTEND §3.10 "The night victory screen: variations"; the plan:
// research/ui/night_variations.md). Each match's night screen is one variation, picked at random by weight: the two main ones (the still
// picture, the scenes) show most, the exotic ones (the void, the ant's view, the rewind, the solitaire trail, the light sphere) rarely.
// Each has its weight (0: never) and the jingles it may play (none listed: any switched-on one; an entry ending in '*' names every jingle it
// starts: "song:victory_*", the victory songs tools/music/import_victory_songs.py adds). Kept in <night pack>/victory/night/variations.toml.
// Since 2026-12-22 a DEFAULT (the wire close-up) shows whenever it can, the draw only when it can't (nightvar_default below).
// The pick is a function of the synced session seed, the match counter and the studio's reroll (nightpool.h), among the variations that
// can show now (built, weight > 0, and for the scenes their recording: the match log's, nightrec.h, or the studio's replays): peers with the same
// files pick the same. Presentation only.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "fsession.h"
#include "nightpool.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { NV_PICTURE, NV_SCENES, NV_VOID, NV_ANT, NV_REWIND, NV_SOLITAIRE, NV_SPHERE, NV_FLAT, NV_SHADOW, NV_CUTOUT, NV_NETSTATS, NV_NEARMISS, NV_STREAK, NV_HEXTV, NV_SCENESWIRE, NV_WIRECU, NV_COUNT };
#define NV_MAX_JINGLES 32

typedef struct NvVariation {
    f32 weight;                                  // relative to the others (0: never)
    s32 njingles;                                // the jingles it may play (0: any)
    char jingles[NV_MAX_JINGLES][NIGHT_NAME_MAX];
} NvVariation;

const char *nightvar_key(s32 v);    // "picture", "scenes", ... (the file's sections)
const char *nightvar_name(s32 v);   // the studio's words
bool nightvar_built(s32 v);         // false: planned, not drawn yet (never picked)
bool nightvar_scenes_like(s32 v);   // the scenes or their wireframe look (NV_SCENESWIRE: the same clips and camera, nightscene.c "the wire look")
bool nightvar_needs_log(s32 v);     // replays the match (the match log, nightrec.h, must be there): scenes, void, ant, rewind, solitaire, flat, nearmiss
bool nightvar_fullscreen(s32 v);    // draws the whole results screen (results_night_scenes): all but the picture and the light sphere

// The variations (loaded from the file on first use); nightvar_save writes them back.
NvVariation *nightvar_get(s32 v);
void nightvar_save(void);
bool nightvar_jingle_allowed(s32 v, const char *name);
bool nightvar_jingle_listed(s32 v, const char *name);   // named in its list (an empty list names nothing: library songs, nightpool.h, join only when listed)
void nightvar_set_jingle(s32 v, const char *name, bool allowed);

// The victory studio's override: every PLAY shows this variation (-1: the weighted pick). Cleared when the studio closes.
void nightvar_force(s32 v);
s32 nightvar_forced(void);

// Conditions: some variations depend on the CURRENT room's state only (nothing stored across rooms), read from what every peer shares (nightterm.h):
// netstats only in netplay; streak only when a player has won 3 matches in a row with the same character in this room. The streak is an event: when its
// condition holds (and its weight is above 0) it takes the screen outright, before the weights; the others draw by weight among the ones whose
// condition holds. The studio's PLAY and $SM_NIGHT_VARIATION force a variation outside its condition (for testing).
bool nightvar_condition_ok(s32 v, const FSession *s);   // s NULL: the studio's view (netplay's met, the streak's not)
const char *nightvar_condition(s32 v);                  // "" or the studio's words for it: "(netplay only)"

// The default (2026-12-22): one variation that every match shows when it can (built, its replay ready, its condition met), ahead of the
// weighted draw, which stays its fallback (a match with nothing to replay) and the studio's table. Only a forced one ($SM_NIGHT_VARIATION,
// the studio's PLAY shows), the hex TV experiment's switch and a streak (an event) come before it. The file's top-level `default = "<key>"`;
// none in the file: the wire close-up; "weights": no default, the draw alone. -1: none.
s32 nightvar_default(void);
void nightvar_set_default(s32 v);   // (the studio; nightvar_save writes it)

// This match's variation (s's night results): the weighted pick among the ones that can show (always one: the picture at worst).
s32 nightvar_pick(const FSession *s);
// What the pick would be if every replayed variation were ready (the forced one, else the weighted draw): the match log's scan for the
// near misses (nightmiss.h) runs only when this is NV_NEARMISS.
s32 nightvar_pick_ideal(const FSession *s);
// The chance each would have in the weighted draw, in percent (the studio's table; the default, when it can show, comes before the draw); replay_ready: as if a recording were there (the scenes' and the log's).
void nightvar_odds(bool replay_ready, f32 out[NV_COUNT]);

#ifdef __cplusplus
}
#endif
