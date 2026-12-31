// storage.h — SETTINGS > FOLDERS > STORAGE (SHELL_STORAGE; FRONTEND "Storage"): the portraits' size, how much space the import cache
// uses per game and per kind, and making its parts again. A shell page on the shell's widgets (shellw.h), mouse, keyboard and pad alike.
//
//   PORTRAIT SIZE  LARGE 1152 (the default) and MEDIUM 768 (bakeport.h kBakeSizes), each with what the games' bakes would take
//                  at it. A change is saved (LocalSettings.portrait_size) and re-bakes in the background through gameprep (gameprep_resize):
//                  the grid keeps the old size's pictures until each new one lands (bakeport_res_moving; never a blank cell or a closed
//                  gate for it), and sm_cache_put_sole removes the old size's copy of each item as its new one is written.
//   CACHE USE      per game: portraits, game data, Ultimate's extracted files, the game's total; the shared entries; the total; the
//                  cache folder and OPEN FOLDER. Measured on a thread of its own (cachestore_measure) when the page opens and after
//                  every action, never on the main thread.
//   REGENERATE     per game and for all: RE-RENDER (the game's portraits deleted; gameprep bakes them again) and CLEAR DATA (its
//                  imported data's entries deleted, built again on next use); PRUNE OLD COPIES with what it frees. Each asks first in the
//                  page itself, is refused during a match or while that game imports, stops a running bake first (gameprep_hold, as
//                  for a match), runs on the thread and says what it freed. Only cache entries are removed (cachestore.h), never the
//                  player's game files, settings, library, recordings, logs, themes or packs.
// After a deletion the in-memory copies that name a cache file are let go (bakedart_forget_game: its bake ids and stamps); everything
// else read from the cache is a whole copy (a deleted entry is a miss and built again), so nothing reads a deleted file's stale index.
//
// Local presentation only: nothing here reaches the session or netplay. Main thread only (the thread is the module's own).
#pragma once
#include "shell.h"

// The settings the page edits (the app's LocalSettings; saved through the shell's dirty flag) and the size applied at start
// (bakeport_set_res: before gameprep and bakedart look anything up).
void storage_init(LocalSettings *ls);
void storage_shutdown(void);
// Once a frame (main thread): a finished action's after-effects, the moving size settled (gameprep_take_settled). match: a match
// loads or runs (destructive actions are refused).
void storage_frame(bool match);
// The page opened (a fresh measure) and drawn. True when left (BACK, B, Esc: back to SETTINGS).
void storage_open(Shell *sh);
bool storage_page(Shell *sh, UiDrawList *dl, const f32 vis[4]);
// The SETTINGS row's value: "5.3 GB IN USE" once measured, else "OPEN".
const char *storage_summary(char *out, size_t n);
// A size change as the page makes it (also the tests' and --portrait-size's path): saved in ls, applied, re-baked in the background.
void storage_set_size(LocalSettings *ls, s32 res);
// The cache folder shown in the system's file browser; quiet (a headless or scripted run): only logged.
void storage_open_folder(void);
void storage_set_quiet(bool q);
// The GAMES page's RESET: deletes the data, extracted files and portraits made from a game's files (CS_CLEAR_GAME; made
// again when next needed). Runs on the page's own thread, refused as its actions are. NULL when it started, else why.
const char *storage_reset_game(s32 game);
