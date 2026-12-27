// sm_gamefile.h — a game's own files that stopped being readable after the game was opened (FRONTEND "Game files and cache
// files going missing").
//
// The games' file layers (ssb64_rom, melee_iso, brawl_disc, sm4sh_wua, ult_fs) open the player's files once and read them for the
// whole run: models, sounds, effects and stages as they are needed. A drive unplugged, or a folder moved or deleted, makes those
// reads fail. The layer that sees such a failure (not a file the game simply doesn't have: a read of one it has, or its game file
// or folder gone) reports it here, once per loss, and the app says so: the games page shows the game's files as unreadable, and a
// one-time notice names the file and what to do. A layer that can open its file again (the drive is back) clears the loss.
//
// Thread-safe (any importer thread reports; the main thread reads). Sim code never calls it: game data is read outside the tick.
#pragma once
#include "sm_types.h"

// Games are SmGame values (sm_assets.h: SM_GAME_MELEE, ...).
// Report that `game`'s files can't be read: `path` names what failed (the game's file or folder; copied). The first report of a
// loss is logged ("gamefile: <Game>: its files can't be read (...)") and bumps the serial; later ones until it clears are quiet.
void sm_gamefile_lost(s32 game, const char *path, const char *why);
// The game's files readable again (its layer reopened them): logged once, bumps the serial.
void sm_gamefile_found(s32 game);
// Whether the game's files are lost now; the path and reason of the first report into path / why (either may be NULL).
bool sm_gamefile_is_lost(s32 game, char *path, size_t pathlen, char *why, size_t whylen);
// Bumps on every loss and recovery (a reader re-reads the state only when it changed).
u32 sm_gamefile_serial(void);
// Whether `path` (a file or folder) can be looked at right now: stat succeeds. The layers' test of "gone" against "not on the disc".
bool sm_gamefile_present(const char *path);
// The layers' reopen pacing: true at most once every `ms` milliseconds per game (a lost game's layer tries its file again then).
bool sm_gamefile_retry_due(s32 game, u32 ms);
// Tests: every game readable again, the serial kept.
// Main thread, once a frame (cheap: a stat per lost game every 2 s): a lost game's path that is there again moves the serial on,
// so the builds that failed meanwhile run again; their reads reopen the files and say found.
void sm_gamefile_watch(void);
// Whether game is lost now, without the lock (a file layer's check after each read that worked: then it calls sm_gamefile_found).
bool sm_gamefile_lost_now(s32 game);
void sm_gamefile_reset(void);
