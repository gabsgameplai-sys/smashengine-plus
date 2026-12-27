// ctlname.h — the controller NAMES on this machine (FRONTEND §3.10 "Controller names"; the user's design, 2026-12-17): what the
// controls profiles became. SDL-free, unit-tested (frontend_ctlpos).
//
// A name is 1..4 characters, A-Z and 0-9 (typed lower case is made upper case), like a Smash name tag. It keeps ONE LAYOUT PER
// CONTROLLER TYPE (ctlpos.h CtlDevType: GameCube, keyboard, generic gamepad), each a whole controls profile (ctlprofile.h: the
// six tabs, the buttons' actions, the local options, the GAMEPLAY options sent to the room; a keyboard layout's keys and walk
// lean too). Names sit on device POSITIONS (ctlpos.h), never on ports: the player who picks up the second gamepad plays with
// whatever name that position holds, with that name's gamepad layout.
//
// Files: <settings dir>/controls/names/<NAME>/<type>.toml (type: gamecube, keyboard, gamepad), each in ctlprofile.h's format with
// `name = "<NAME>"`. A name exists when its folder does; a type with no file is that type's defaults.
//
// The old store (controls/profiles/*.toml and controls/ports.toml, 2026-12-07..12-17) is read once by ctln_migrate_profiles and
// left in place.
#pragma once
#include "ctlpos.h"
#include "ctlprofile.h"

#define CTLN_MAX 64   // names listed at most

// A name: 1..4 of A-Z, 0-9.
bool ctln_ok(const char *name);
// `in` made a name where it can be: upper case, only A-Z and 0-9 kept, cut to 4 ("" when nothing is left).
void ctln_clean(const char *in, char out[CTLN_LEN]);

// The names (sorted); returns their count (at most max).
s32 ctln_list(const char *dir, char names[][CTLN_LEN], s32 max);
bool ctln_exists(const char *dir, const char *name);
// A new name. `from`: its first layouts (one per type, CTLD_TYPES of them; NULL: every type's defaults). Refuses an existing one.
int ctln_create(const char *dir, const char *name, const CtlProfile *from, char *err, size_t errlen);
// The name and its layouts go (its positions are the caller's to unset: ctlpos_rename_all).
int ctln_delete(const char *dir, const char *name, char *err, size_t errlen);
// One type's layout: 0 (a type with no file: its defaults), -1 with err (no such name, or a file that doesn't parse: *p is the
// defaults then). The layout's `name` is the name.
int ctln_load(const char *dir, const char *name, CtlDevType t, CtlProfile *p, char *err, size_t errlen);
// Save one type's layout (atomic; the name must exist). p->name is set to the name.
int ctln_save(const char *dir, const char *name, CtlDevType t, const CtlProfile *p, char *err, size_t errlen);

// The one-time move from the controls profiles (settings version 8). Each profile becomes a name (its own cleaned, made unique:
// "Melee main" -> "MELE", a clash or nothing left -> a digit at the end or "P<n>") holding the profile as all three layouts; each
// port's default (controls/ports.toml p<n>) is put on the positions that port used to read: gamepad <n>, GameCube adapter 1 port
// <n>, and for P1 / P2 the keyboard's left / right half. `keys[h]` (the settings' keyboard keys per half, 0 = that half's
// default) and `walk` (percent; 0 or CTL_WALK_DEFAULT: none) go into the keyboard layout of the name on that half (a half with
// custom keys and no port default gets a name "P<h+1>" of its own). Nothing to move: returns 0. Else the number of names made, or
// -1 with err. Does nothing (0) when controls/names already exists.
s32 ctln_migrate_profiles(const char *dir, const s16 keys[2][CTLP_KEYS], s32 walk, CtlAssignments *as, char *err, size_t errlen);
