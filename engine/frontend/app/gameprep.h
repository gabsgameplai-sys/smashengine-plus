// gameprep.h — each game made ready on this machine in the background after its import: the select screen's portrait bakes and the
// shader job (shaderjob.h) and their progress for the GAMES screen and the select screen (FRONTEND.md "Preparing a game";
// research/perf/shader_bg.md). Nothing waits for them: a cell whose bake isn't made yet shows the official art and can be picked
// (a match never uses the grid's portraits; until 2027-01-01 a game's grid had to be complete before it could be picked here).
//
// The bakes are portraitbake's (engine/frontend/tools/portraitbake.c), run as a child process beside the app at low priority, one at a
// time: every open game's grid first (costume 0, the cell's own render with it), then each game's other costumes, then the game's
// program set scan (portraitbake --progset) when it has none. A child is stopped while a match loads or runs and started again after
// (a bake already in the cache is skipped: the work resumes). Without portraitbake beside the app (a build without the tool) there is
// no runner: the grid shows what the cache has and the official art for the rest.
//
// Between the grids and the costumes, each game's stages are made fast to load the first time (GP_STAGES: `smcache prewarm-stages`
// beside the app, stageprep.h): Brawl's and Ultimate's, whose first load otherwise extracts and caches files during the match's
// LOADING. Same rules: low priority, one child at a time, stopped for a match, resumed (a stage done is skipped), gating nothing;
// its log is <cache>/prep/stages_<game>.log and the GAMES screen shows "STAGES n/N". $SM_GAMEPREP_STAGES=0 leaves it out.
//
// Local presentation only: nothing here reaches the session, the sim or netplay. Main thread only.
#pragma once
#include <stdbool.h>

#include "fsession.h"
#include "sm_types.h"

// After shaderjob_init; exe_dir: where portraitbake would be (NULL: SDL_GetBasePath). passive: a scripted screenshot's (counts only:
// no runner, nothing gated).
void gameprep_init(const char *exe_dir, bool passive);
void gameprep_shutdown(void);
// The content (its roster) and whether the select screen shows baked portraits at all (settings' portrait style: the official
// art needs nothing made, so nothing is shown as preparing).
void gameprep_set_content(const SessionContent *c, bool baked);
void gameprep_frame(bool busy);   // busy: a match loads or runs (the child is stopped)

enum { GP_IDLE, GP_GRID, GP_COSTUMES, GP_SCAN, GP_STAGES };   // what the runner does for a game now
typedef struct GamePrep {
    bool open;                 // the game is in the content
    s32 grid_have, grid_total; // fighters whose cell picture's bake is in the cache
    s32 all_have, all_total;   // every costume's still
    s32 stage_have, stage_total;   // the stages prepared (stageprep.h), of those there are to prepare (0: none for this game)
    bool ready;                // the grid is done (complete, its phase ran out, or nothing to make): no PREPARING shown
    bool runner;               // portraitbake is there to make what's missing
    s32 phase;                 // GP_*: the runner on this game now
    f64 grid_eta_s;            // < 0 unknown
} GamePrep;
void gameprep_get(s32 game, GamePrep *out);
bool gameprep_ready(s32 game);   // (GamePrep.ready)
// 0..100: the grid's share made (the select screen's "PREPARING <GAME> N%").
s32 gameprep_grid_pct(s32 game);

// The portrait size (bakeport.h bakeport_set_res, LocalSettings.portrait_size) changed: the entries keyed again at it, every phase run
// again (a child baking at the old size is stopped), and while the size moves (bakeport_res_moving) a grid cell whose bake is only at
// another offered size counts as there, so the select screen keeps its old portraits and shows no PREPARING for a re-bake.
// again false: only the entries keyed again (the size settled: no stand-ins looked for).
void gameprep_resize(bool again);
// True once when a moving size's bakes are made (every open game's grid and costumes at the new size, or its phases run out): the
// app then clears LocalSettings.portrait_size_moving and calls bakeport_set_res(size, false) and gameprep_resize(false).
bool gameprep_take_settled(void);
// The storage page (storage.h): a game's portraits were deleted (game -1: every game's): its phases run again. hold: no child runs
// (one running is stopped, as for a match) while entries are deleted. baking: a child is baking that game now (-1: any).
void gameprep_rebake(s32 game);
void gameprep_hold(bool on);
bool gameprep_baking(s32 game);
