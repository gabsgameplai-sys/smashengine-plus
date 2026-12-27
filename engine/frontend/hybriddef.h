// hybriddef.h — hybrid fighter definitions (research/crossgame.md §19): data/hybrids/<id>.toml into the HybridDef the
// sim keeps (sm_hybrid.h) and a match descriptor carries.
//
// The file (a TOML subset: `key = "value"` lines, `#` comments, two tables):
//   name = "Frankenstein"        display name (the HUD's), default the file's id
//   game = "melee"               the game of every body (same-game only for now)
//   base = "luigi"               canonical fighter id (data/fighters.toml) or the game's own kind name
//   [groups]                     group = fighter (sm_hybrid.h SmHyGroup names and aliases)
//   dsmash = "peach"
//   [states]                     optional: a game state by its name (or number) = fighter, owned outright
//   AttackS4Hi = "peach"
#pragma once
#include "fsession.h"
#include "sm_hybrid.h"

// Parse a definition's text (id: its file's id, the default name) against the content's fighters. 0, or -1 with err
// naming the line.
int hybrid_def_parse(HybridDef *d, const char *id, const char *text, size_t len, const SessionContent *c, char *err, size_t errlen);
// Load one: `ref` is a file id under <data>/hybrids ("melee_frankenstein") or a path to a .toml file.
int hybrid_def_load(HybridDef *d, const char *ref, const SessionContent *c, char *err, size_t errlen);
// FNV-1a of a definition file's bytes (HybridDef.hash).
u32 hybrid_def_hash(const void *p, size_t n);
