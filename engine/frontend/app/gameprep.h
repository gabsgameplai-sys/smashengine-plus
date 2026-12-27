// gameprep.h — each game made ready on this machine in the background after its import: the select screen's portrait bakes and the
// shader job (shaderjob.h), their progress for the GAMES screen, and the one gate the player asked for: a game's hex grid (every
// select-screen cell's picture) is fully rendered before a match can be started with it (FRONTEND.md "Preparing a game";
// research/perf/shader_bg.md). The other costumes' bakes, the full-body pictures and the shaders never hold anything up.
//
// The bakes are portraitbake's (engine/frontend/tools/portraitbake.c), run as a child process beside the app at low priority, one at a
// time: every open game's grid first (costume 0, the cell's own render with it), then each game's other costumes, then the game's
// program set scan (portraitbake --progset) when it has none. A child is stopped while a match loads or runs and started again after
// (a bake already in the cache is skipped: the work resumes). Without portraitbake beside the app (a build without the tool) there is
// no runner: the grid shows what the cache has, the official art for the rest, and nothing is gated.
//
// Local presentation only: the gate filters this machine's own players' input before it reaches the session (gameprep_filter), so no
// sim, menu or netplay rule changes. Main thread only.
#pragma once
#include <stdbool.h>

#include "fsession.h"
#include "sm_types.h"

// After shaderjob_init; exe_dir: where portraitbake would be (NULL: SDL_GetBasePath). passive: a scripted screenshot's (counts only:
// no runner, nothing gated).
void gameprep_init(const char *exe_dir, bool passive);
void gameprep_shutdown(void);
// The content (its roster) and whether the select screen shows baked portraits at all (settings' portrait style: the official
// art needs nothing made, so nothing is gated).
void gameprep_set_content(const SessionContent *c, bool baked);
void gameprep_frame(bool busy);   // busy: a match loads or runs (the child is stopped)

enum { GP_IDLE, GP_GRID, GP_COSTUMES, GP_SCAN };   // what the runner does for a game now
typedef struct GamePrep {
    bool open;                 // the game is in the content
    s32 grid_have, grid_total; // fighters whose cell picture's bake is in the cache
    s32 all_have, all_total;   // every costume's still
    bool ready;                // the gate is open (grid complete, or nothing to wait for)
    bool runner;               // portraitbake is there to make what's missing
    s32 phase;                 // GP_*: the runner on this game now
    f64 grid_eta_s;            // < 0 unknown
} GamePrep;
void gameprep_get(s32 game, GamePrep *out);
bool gameprep_ready(s32 game);
// 0..100: the grid's share made (the select screen's "PREPARING <GAME> N%").
s32 gameprep_grid_pct(s32 game);

// The portrait size (bakeport.h bakeport_set_res, LocalSettings.portrait_size) changed: the entries keyed again at it, every phase run
// again (a child baking at the old size is stopped), and while the size moves (bakeport_res_moving) a grid cell whose bake is only at
// another offered size counts as there for the gate, so the select screen keeps its old portraits and never closes for a re-bake.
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

// The gate on this machine's own pads (n of them, ports[i] the session port pad i plays, -1 none): on the select screen, A over a
// cell of a game whose grid isn't ready and START while a local player's pick is such a game are taken out.
void gameprep_filter(const FSession *s, PadFrame *pads, const s32 *ports, s32 n);
