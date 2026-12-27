// melee_hybrid.h — Melee's hybrid fighters (melee_hybrid.c, sm_hybrid.h, research/crossgame.md §19).
#pragma once
#include "melee_game.h"
#include "sm_hybrid.h"

extern const HybridRules kMeleeHybridRules;

// The callbacks a hybrid's active body runs its transitions in (HybridPlayer.phase): the Act passes 1 (animation and
// state update) and 3 (input and interrupt), the move (physics) and the collision (map).
enum { MELEE_HY_UPDATE = 1, MELEE_HY_INTERRUPT = 3, MELEE_HY_MOVE = 5, MELEE_HY_COLLIDE = 6 };

// Fighter_ChangeMotionState's first step for a hybrid's active body: true when the change must be dropped (the
// state starts a group another body owns: the player hands over at the end of the callback, which that body then
// enters itself).
bool melee_hybrid_motion(World *w, Entity *e, s32 msid);
// Around each callback of a hybrid's active body (no-ops for any other): begin marks the phase (and keeps the body as
// it was before its interrupt), end performs a handover the callback asked for.
void melee_hybrid_begin(World *w, Entity *e, u8 phase);
void melee_hybrid_end(World *w, Entity *e, u8 phase);
// A body that woke in `phase` this tick skips the rest of that phase (the body it replaced ran it).
bool melee_hybrid_skip(World *w, const Entity *e, u8 phase);
// A gate starting a fighter's own move (its special, its own jump, Peach's float) names its group for the change it
// makes next; 0 clears it.
void melee_hybrid_hint(World *w, Entity *e, u8 group);
// The free common states a body can enter through its own entry (melee_states.c): false for any other.
bool melee_hybrid_enter(World *w, Entity *e, s32 msid);
