// results_pool.h — the victory screens (FRONTEND §3.10 "The victory screen"): a pool of results screens, one drawn
// for each match from a shuffled bag. Synced surfaces (ui.h rules): every screen is a pure function of FsState, the
// content and its ticks, and the pick is a pure function of the session's seed and match counter, so every peer, a
// spectator, a replay and a resimulation draw the same screen with no state of its own.
//
// The bag: the matches are dealt in rounds of n (the pool's size); each round is a permutation of the n screens
// (Fisher-Yates on a hash of the seed and the round), so every screen shows once before any repeats. One entry: it
// always shows.
//
// Adding a screen: write its emit function (a draw list for `t` ticks into the results, START from its start_tick;
// results_generic.c is the model) and add ONE line to kResultsScreens in results_pool.c. Nothing else changes: the
// session draws whichever screen the bag deals (fsession.c results_step). The pool's order is synced (peers of one
// build agree): a new entry changes the deal, so bump NETPLAY_BUILD_ID with it.
#pragma once
#include "../fsession.h"

typedef void (*ResultsEmitFn)(const FsState *st, const SessionContent *c, u32 t, UiDrawList *dl);
typedef struct ResultsScreen {
    const char *name;   // for logs and tests
    ResultsEmitFn emit;
    u32 start_tick;     // START (any joined player) returns to the select screen from this tick on
} ResultsScreen;

extern const ResultsScreen kResultsScreens[];
extern const s32 kResultsScreenCount;

// The bag's deal: the screen (0..n-1) for match `match` (0-based) of a session seeded `seed`, from a pool of n.
s32 results_pool_deal(u32 seed, u32 match, s32 n);
// The screen of the results now showing (or about to): kResultsScreens' entry for the session's last match.
const ResultsScreen *results_pool_screen(const FsState *st);

// The generic screen (results_generic.c, entry 0): the winner's kill frames (killframe.h: the moment before each KO it
// scored, re-posed with just the fighters in studio lighting, one at a time; a failsafe frame without one), each
// player's place, KOs, falls and self-destructs below.
void results_generic_emit(const FsState *st, const SessionContent *c, u32 t, UiDrawList *dl);
// The night victory screen's scene clock: the results tick its shot is picked at (kf_shot_at), the screen's own tick or, with ONE SCENE
// (results_night_single: the victory studio's switch, this machine's presentation only, as $SM_VICTORY_ANIM), 0: the deciding KO alone,
// held. The night screen's draw list and its picture (app/nightpic.cpp) both read it.
void results_night_single(bool on);
u32 results_night_t(u32 t);
void results_night_warp(u32 (*fn)(u32 t));   // the beats' remap of the shot clock (app/nightbeat.h; NULL: none): presentation only, local files
// The kill list the night screen's sequence reads (kf_shot_at): the synced log's, or (fn non-NULL and returning one) a presentation-side copy
// with the winner's landed hits added (app/nightpic.cpp: a 1-stock match still gets a few frames). Local, from the match log every peer holds.
void results_night_log(const KillLog *(*fn)(const FsState *st));
const KillLog *results_night_kills(const FsState *st);
void results_night_cap(u32 n);   // the picture playlist's "pictures": cycle at most n KO scenes (0: all); set by app/nightpic.cpp each frame
// The night screen's experimental SCENES version (app/nightscene.h; the victory studio's switch, presentation only): the whole screen is
// one picture command (UI_MODEL_NIGHT_PICTURE) the scenes draw into.
void results_night_scenes(bool on);
// The variation draws the whole window (the hex TV, app/nighttv.h): no 4:3 frame.
void results_night_wide(bool on, u32 ground);   // ground: the colour under it (0: black)
// The kill-frame moment the generic screen shows (KF_SHOW_MOMENT; $SM_KF_MOMENT overrides it, development only).
s32 results_generic_moment(void);
// START is accepted from the results' first tick (and before them, through the GAME! window: fsession.c start_leaves); PRESS START shows from it.
#define RESULTS_GENERIC_START_TICK 0
// The MLG theme's winner scene (app/mlg_victor.h): a night results screen of a match that ended with the final-blow cinematic (FsState.cine_end) emits one
// UI_MODEL_NIGHT_PICTURE command, arg[0] the results tick and arg[1] this marker, over the whole screen; the app draws the scene for it.
#define RESULTS_MLG_VICTOR_MAGIC 0x4D4C4756u
// A theme's own night victory screen (app/weeb_victor.h, theme.toml `victory_screen`): the app says each frame whether the room's theme has one
// (local presentation: the theme's definition, which every peer in the room has byte for byte). On, a night results screen with a winner emits one
// UI_MODEL_NIGHT_PICTURE command over the screen-tall 4:3 frame, arg[0] the results tick and arg[1] this marker, and PRESS START over it.
void results_night_dance(bool on);
#define RESULTS_WEEB_DANCE_MAGIC 0x57454244u
