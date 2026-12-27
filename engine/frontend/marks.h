// marks.h — the playtest marks (data/playtest/marks.toml; docs/PLAYTEST.md "place").
//
// Where each player's fighter stands when the pad router's "place" command arrives, per game and stage, in that game's
// own world units (the emulator probes get the same numbers from tools/emu_match.py as `--marks "x,y,facing;..."`;
// ptmarks_format writes that string). A TOML subset: [table] / [game.stage] headers, `key = number | [numbers] |
// "string"`, # comments. SDL-free; no allocation.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

#define PT_MARK_PORTS 4

typedef struct PtMark {
    f32 x, y;
    s32 facing;   // +1 faces right, -1 left
} PtMark;

// The stage name as the marks key it: lower case, letters and digits only ("Final Destination" -> "finaldestination";
// the file's keys are normalised the same way, so "final_destination" matches too).
void ptmarks_norm(const char *in, char *out, size_t n);

// The marks of `game` ("ssb64", "melee", "brawl", ...) on `stage` (the game's own name or an alias of the file's
// [alias.<game>] table, case and punctuation ignored; NULL or "" the game's default) from the file's text. The stage's
// table overrides what it sets over the game's. False when the game has no table, no x or no y.
bool ptmarks_resolve(const char *text, const char *game, const char *stage, PtMark out[PT_MARK_PORTS]);
// The same from a file (read whole; false if unreadable).
bool ptmarks_resolve_file(const char *path, const char *game, const char *stage, PtMark out[PT_MARK_PORTS]);
// "x,y,facing;x,y,facing;..." (n marks), the probes' --marks argument. Returns the length written.
size_t ptmarks_format(const PtMark *m, s32 n, char *out, size_t cap);
// The probes' side in C, should one want it: parse that string back; the count (0 if malformed).
s32 ptmarks_parse(const char *s, PtMark out[PT_MARK_PORTS]);
