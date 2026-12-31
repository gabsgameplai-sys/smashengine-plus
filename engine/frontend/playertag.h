// playertag.h — when the player's tag ("P1", "CP2") shows over a fighter, in every game (FRONTEND §3.10).
//
// The rule (the player's calls, 2026-12-28, for all five games): no tag while the fighter makes its entrance (its game's
// entrance states, and before a staggered entrance has begun) and none while it is KO'd (its game's Dead states: the blast
// zone, the star KO and the screen KO, and Smash 4's and Ultimate's Standby), until it is back on the revival platform. Each
// game says which of its states those are through its split classes (sm_split.h SplitRules.klass: SM_SC_ENTRY, SM_SC_DEAD), so
// the rule lives here once. Brawl's own Tag Display command (claim brawl.entry.tag-display) can also turn a tag off.
// From the evening playtest: none while the body is hidden (Meta Knight's Dimensional Cape, Sheik's Vanish, Zelda's Farore's
// Wind, a fighter in an egg or a mouth: player_body_hidden), and only the player's active body has one: a companion or a
// second body in play (Nana, Rosalina's Luma, a partner) has none.
//
// Presentation only: it reads the World, nothing in the sim reads it.
#pragma once
#include "sm_world.h"

bool player_tag_shown(const World *w, const Entity *e);
// The fighter's body is not drawn now, by its game's own hide (playertag.c lists them).
bool player_body_hidden(const World *w, const Entity *e);
