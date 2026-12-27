// trailer.h — the trailer shots' hooks in the app (FRONTEND.md "Trailer shots"; the driver is tools/trailer/trailer.py).
//
// Presentation and capture only, for headless `--screenshot --frames-out` runs of a `--players` match:
//   --trailer FILE      a shot's file, lines (World ticks, as --frames-from/to count them; positions in "canonical" units, Melee's,
//                       which every game's stage converts by its own scale, so a path survives a stage cycle's change of game):
//                         cam T EX EY EZ AX AY AZ FOVY    the camera's key at tick T (eye, look-at, vertical field of view in degrees); the
//                                                         frame's camera is the keys' linear blend at its tick (held before the first and
//                                                         after the last); over the game's camera, the stage cycle's ease still applies
//                         place T PORT X Y FACING         sim_place_fighter (the playtest's place) between ticks T-1 and T: the fighter of
//                                                         PORT (0-based, as the scenarios' lines) woken standing at (X, Y), facing 1 right
//                                                         / -1 left (the scenarios' `place` line)
//                         percent PORT V T                that fighter's damage set to V before tick T (the scenarios' `percent` line)
//                         shade PORT FROM TO [FADE]       that fighter drawn as a black silhouette from FROM until TO, then back to its own
//                                                         colours over FADE ticks (default 6)
//                         hide PORT FROM TO               that fighter not drawn at all from FROM until TO (trailer_shade answers 2): a
//                                                         body kept off the picture until it enters (it is still in the match)
//                         hide table                      Ultimate Steve's crafting table not drawn (it is still in the match)
//                         param T NAME VALUE              a tuned parameter committed into the World's table before tick T (World.params, the
//                                                         lab's commits: deterministic, in the snapshot and the checksum), NAME as a param pack
//                                                         names it ("sm4sh.vl.15.9@bayonetta": Witch Time's slow, ticks); a trailer-only change
//                                                         of the game's rules, labelled by the shot (tools/trailer/trailer.py `params`)
//   --trailer-log FILE  a line per World tick (trailer_tick): the tick, GO, the session's tick, the stage's game and canonical scale, and
//                       for each player's active body its port, game, position and hurtbox extent (canonical units), damage, stocks,
//                       hitlag, hitstun, facing, state id and whether it is airborne
// `place`, `percent` and `param` are debug edits of the sim between two ticks (as --place-at's): a shot's script is a capture, never a
// recording; they run only in a --screenshot capture's loop (main.c), never in a replay or netplay.
#pragma once
#include "fsession.h"
#include "camera.h"

bool trailer_load(const char *path, char *err, size_t errlen);
void trailer_log_open(const char *path);

// Before each local tick: the script's places and damage due at the World tick about to be stepped.
void trailer_between(FSession *s);
// After each local tick: the log's line.
void trailer_tick(const FSession *s);
// The frame's camera from the script's keys (the stage's units). False: no keys, or no match.
bool trailer_camera(const World *w, f32 alpha, CameraPersp *cp);
// The shade on the fighter of `port` (0-based) at the World's tick: 0 its own colours .. 1 a black silhouette; 2 not drawn (`hide`).
f32 trailer_shade(const World *w, s32 port, f32 alpha);
// The file's `hide table`.
bool trailer_hide_table(void);
