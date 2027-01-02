// stageprep.h — a stage made fast to load the first time, ahead of its first match (FRONTEND.md "Preparing a game",
// research/perf/stage_prewarm.md). The app's background preparation (app/gameprep.c, phase GP_STAGES) runs
// `smcache prewarm-stages` for one game at a time; that tool imports each of the game's stages as a match would (the stage's
// match assets, its model, Ultimate's stage sounds), which fills what a first load would otherwise fill in the match's LOADING:
// Ultimate's extracted files (<cache>/ultimate/arc/stage/...), Brawl's cached disc files and stage collision.
// Decoded models aren't kept (they decode faster than they read back: FRONTEND.md "Cache"). Each stage done leaves a small marker
// entry in the import cache (stageprep_key), so the work resumes where it stopped and the GAMES screen counts "STAGES n/N".
// Local presentation: nothing here reaches the session, the sim or netplay.
#pragma once
#include "sm_cache.h"
#include "sm_types.h"

// Bump when what a stage's preparation makes changes: every stage is prepared again.
#define STAGEPREP_VERSION 1u

// Whether a game's stages are prepared at all: Brawl's and Ultimate's. SSB64's, Melee's and Smash 4's stages read straight from
// their images (Smash 4's .wua through its block reader), and nothing of theirs is kept in the cache, so preparing them would
// only spend time (research/perf/stage_prewarm.md: Smash 4's 60 stages took 3 s on the Mac and stored nothing).
bool stageprep_game(s32 game);
// The marker's key for (ManifestGame game, the stage's gkind: SessionStage.gkind) into k (its item in item[n]); false when the
// game isn't open (no source identity) or isn't prepared (stageprep_game).
bool stageprep_key(s32 game, s32 gkind, char *item, size_t n, SmCacheKey *k);
