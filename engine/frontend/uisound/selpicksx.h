// selpicksx.h — the picked clips of data/css/select_sounds.toml (selpicks.h) extracted from the games' data into the
// import cache, through the games' audio adapters (as uisndx.h does the menu sounds):
//
//   <cache>/<game>/sysaudio/picks/<name>.wav     one clip, the way tools/sounds/clippicker.py's page plays it: the
//                                                game's sound (SSB64's FGM scripts and Melee's sound ids rendered through
//                                                the adapter, the others' entries as their banks have them), leading silence
//                                                cut, at most 6 s, its peak brought to 0.7
//   <cache>/<game>/sysaudio/picks/failed.txt     the names that could not be extracted (not tried again)
//
// A clip is named "<game>:<name>" as ui_sounds.toml names a game's sound (uisnd.h); <name> is the clip's name in that
// game (SSB64 fgm_<id>, Melee sfx_<id>, Brawl the RSAR sound's name, Smash 4 the tone's, Ultimate the nus3audio entry's).
// Where a Smash 4 or Ultimate name lives is read from <cache>/clippicker/sources.tsv (the picker writes it:
// "<game>\t<name>\t<bank>"), else guessed from the name (fighter prefixes, the common banks).
// Presentation and tools only: the game must be open (gamedata), and its lock held by the caller when other threads
// use the game (sm_lock.h).
#pragma once
#include <stdio.h>

#include "sm_types.h"

// The cache file of a pick clip; false without a cache root.
bool selpicksx_path(s32 game, const char *name, char *out, size_t n);
// True if the name was tried and could not be extracted.
bool selpicksx_failed(s32 game, const char *name);
// Extract the named clips of `game` (the cache lacks them); returns the number written. The rest are recorded in failed.txt
// and logged to `log` (may be NULL).
u32 selpicksx_extract(s32 game, const char *const *names, u32 n, FILE *log);
// The same rendering into given files (victoryx.h's clips; no failed.txt): names[i] to paths[i], banks[i] its Smash 4 /
// Ultimate bank (banks NULL or "": found by name). peak[i] (may be NULL) gets the clip's own peak before levelling (0..1;
// 0: not written). Returns the number written. Makes its own mixer (callable from a worker thread under the game's lock).
u32 selpicksx_render(s32 game, const char *const *names, const char *const *banks, const char *const *paths, u32 n, f32 *peak, FILE *log);
