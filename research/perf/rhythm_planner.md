# The rhythm fight planner: what is left (RH-PREDICT, 2026-12-23)

What was done is research/ui/rhythm_fight.md §18. Found, not fixed:

1. **Ultimate's rollout cost.** ~0.11 ms a rollout tick before ULT-PERF (the interpreter dominates the profile), ~4.5 ms of planning a
   match tick on average with checkpoints, 1-2 s bursts on a plan whose candidates all miss. ULT-PERF's 2.1-2.3x speedup should cover
   most of it; re-measure (app_chartfight --game ultimate --vsync 4, seeds 1-3 and 7).
2. **True parallel planning is blocked by the games' statics.** The planner shares the process's mutable statics with the live sim
   (~970 of them: Ultimate's interpreter state and ult_lua.c's per-agent VMs, ult_game.c's partial-step flags, the skeleton and article
   scratch). So it only runs when the main thread is in no engine code: its own turns, and the display's waits. Running rollouts beside
   the live tick needs those moved into a per-Sim (or per-thread) context, per game.
3. **Every save / load copies the whole World** (~976 KB; memmove ~10-13% of the planner's profile). A copy of only the used entity
   slots is not safe as is: world_spawn reads stale slots. A dirty-range copy, or slots cleared on despawn, would cut it.
4. **The BPM mode's first plan is due at once** (no chart list ahead): a one-time stall at the match's start (~0.5 s for Ultimate, ~20 ms
   Melee), as is the start's measuring (Ultimate ~90 ms). A lead-in of a beat or two before the first exchange would hide both.
5. **The search itself.** The long plans walk every offset and response before giving up. A cheaper reachability test before the
   rollouts (the attack's range against the defender's distance), or ordering candidates by the last plan's winner, would shorten them;
   it changes the plans, so it needs the hit-rate check per game (§16).
