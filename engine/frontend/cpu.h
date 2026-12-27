// cpu.h — the CPU players' brain (FRONTEND §3.13 "CPU players"): a computer player's pad for one match tick.
//
// Sim code. The session calls it inside its tick (fsession_step, for every MSLOT_CPU slot) and the pad it returns
// replaces that port's stream's frame, so a CPU is part of the session's simulated input: a function of the World,
// the match's seed, the tick, the port, its level and its CpuBrain (FsState.cpu, snapshotted), nothing else. Every
// peer, spectator, replay and resimulation runs the same CPU. f32 under -ffp-contract=off, no libm, no statics.
//
// It is game-agnostic: it reads what every game module keeps in the shared Entity (posture, situation, the hit layer's
// hitboxes, hitstun, jumps) in canonical units (sm_game_scale, as a mixed match places fighters), and speaks the
// canonical pad, which each fighter's GameModule maps to its own controller (X jumps everywhere, L shields, Z grabs;
// SSB64's R grabs). It is not any game's CPU AI (DESIGN §1 tier 3: CPU AI may deviate a lot).
//
// The level (1..9) scales, deterministically:
//   - reaction: ticks between decisions (40 at level 1, 4 at level 9) plus a drawn part;
//   - aggression: how often a decision approaches and attacks rather than idles or wanders;
//   - accuracy: how often the attack fits the range and height (the rest are drawn at random), facing first;
//   - defence: shielding an opponent's live hitbox nearby (none at level 1);
//   - recovery: drifting back only (1-2), jumping back (3-4), the up special too (5-6), timed (7-9); ledge getups;
//     from level 4 it doesn't walk off the stage, from level 6 it holds back toward the stage in hitstun.
//   - a wall cling (held still against a wall in the air) is jumped off after 30 ticks (level 9) to 54 (level 1).
// Specials from level 3: a neutral special from a distance, a side special now and then, the up special to recover.
#pragma once
#include "fsession.h"

// The pad CPU `port` (level 1..9) plays this tick of the match in World `w`; advances its brain. `seed` is the match's
// (MatchDesc.seed). Neutral when the port has no fighter in play.
PadFrame cpu_think(const World *w, u32 seed, s32 port, s32 level, CpuBrain *b);
// A brain at the start of a match.
void cpu_reset(CpuBrain *b);
