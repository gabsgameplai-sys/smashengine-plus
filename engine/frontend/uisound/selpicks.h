// selpicks.h — the character select's own sounds (data/css/select_sounds.toml, written by tools/sounds/clippicker.py;
// FRONTEND §3.19): per game and fighter, up to SELP_MAX picks, each a clip that starts `at` seconds after the fighter is
// locked in, at a `gain`, `pitch` semitones up or down. Presentation only (it names sounds; the sim never reads it).
//
// Version 2 (and 1) of the file:
//   version = 2
//   [melee.fox]                                   # [<game>.<fighter id>] (games: ssb64 melee brawl sm4sh ultimate)
//   sounds = [ { id = "name", at = 0.0 }, { id = "melee:sfx_110058", at = 0.35, gain = 0.8, pitch = -2.0 } ]
// Top-level keys (before any table; a later file's go over an earlier's):
//   source = "victory"   (the default when absent) a locked fighter plays its select motion's own sounds (victory.h: the
//                        victory pose's voice lines and effects, read from its motion script), else its picks, else the
//                        map's css_select layers
//   source = "picks"     its picks only (as version 2 had it), else the layers
//   victory_start = "lock" (the default when absent) the victory sounds start at the lock-in with the announcer's call,
//                        as the live model's select motion does (SSB64's own select screen); the picks still start after
//                        the call. "after_call" opts the victory timeline into the picks' shift (the call's end +
//                        UIPLAYER_PICK_GAP), the live model's select motion waiting with it
// Version 1: [<game>] tables with `<fighter id> = ["id", ...]` (each at 0, gain 1, pitch 0).
// An id is "name" (the fighter's narrator call) or "<game>:<name>" (a game's sound, named as ui_sounds.toml does). at
// is clamped to 0..20, gain to 0..1, pitch to -24..24; more than SELP_MAX picks of a fighter, a pick without an id or
// with a malformed value, and an unknown game are skipped (the first problem is reported).
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define SELP_MAX 16
#define SELP_ID_MAX 128
#define SELP_AT_MAX 20.0F

typedef struct SelPick {
    char id[SELP_ID_MAX];
    f32 at, gain, pitch;
} SelPick;

typedef struct SelPickSet {
    char game[12];       // "ssb64", "melee", "brawl", "sm4sh", "ultimate"
    char fighter[48];    // the fighter's canonical id (data/fighters.toml)
    s32 n;
    SelPick pick[SELP_MAX];
} SelPickSet;

enum { SELP_SOURCE_UNSET, SELP_SOURCE_VICTORY, SELP_SOURCE_PICKS };
enum { SELP_START_UNSET, SELP_START_AFTER_CALL, SELP_START_LOCK };

typedef struct SelPicks {
    SelPickSet *set;
    s32 n, cap;
    s8 source;   // SELP_SOURCE_* (unset: victory)
    s8 start;    // SELP_START_* (unset: at the lock-in, as "lock")
} SelPicks;

void selpicks_init(SelPicks *t);
void selpicks_free(SelPicks *t);
void selpicks_copy(SelPicks *dst, const SelPicks *src);
// Parse a file's text over `t` (a fighter's set replaces the same fighter's earlier one). Returns the sets read, or
// -1 for a file that can't be used (an unknown version); *err gets the first problem ("line N: ...", "" none), also
// for entries that were skipped.
int selpicks_parse(SelPicks *t, const char *text, size_t len, char *err, size_t errlen);
// Read a file over `t`: 1 read, 0 there is none, -1 unusable (err says why).
int selpicks_load(SelPicks *t, const char *path, char *err, size_t errlen);
const SelPickSet *selpicks_find(const SelPicks *t, const char *game, const char *fighter);
// The game a table name names (ManifestGame order: ssb64 0, melee 1, brawl 2, sm4sh 3, ultimate 4), -1 unknown.
s32 selpicks_game(const char *name);
