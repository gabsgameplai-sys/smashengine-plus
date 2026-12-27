# Ultimate sim: per-tick cost

What an Ultimate tick costs, where it goes, what was done about it (2026-12, branch ULT-PERF)
and what is left. Planner scheduling (how many rollouts the rhythm mode runs) is a separate
question; this page is about the cost of one `sim_step`.

## Measuring

`simbench` (tools/fuzz/simbench.c) plays a headless CPU match (2 to 4 ports, `cpu_think` level 9)
and prints JSON: microseconds per tick, the worst tick and its index, the snapshot's size and the
time to save, load and checksum it, and a fold of every tick's checksum (`--no-fold` drops the
per-tick checksum from the timing). `--rollout K` times the planner's pattern (save, K ticks,
load). `SIMBENCH_TRAP_AT=N` raises SIGTRAP before tick N, for a debugger on a slow tick.
`ULT_LUA_STATS=1` prints the lua2cpp counters at the end.

    simbench --game ultimate --stage fd --fighters mario,fox,link,samus --ticks 3600 --no-fold

Wall time on a shared machine is noisy; `/usr/bin/time -l` instruction and cycle counts are
steadier and were used to judge each change. The fold of the per-tick checksums was compared with
the base build's on seven matches (1v1 and 4-player, FD, Smashville, Pokemon Stadium 2,
Battlefield, Kalos, Yoshi's Story, 26 fighters) after every change: all identical.

## Before and after

Microseconds per tick, minimum of three 3600-tick runs, Apple M-series, RelWithDebInfo build-fe
(base: release at 5677703af).

| match | base | now |
|---|---|---|
| ultimate FD mario, fox | 118.8 | 51.7 |
| ultimate Smashville mario, fox | 118.1 | 53.3 |
| ultimate FD mario, fox, link, samus | 263.7 | 116.2 |
| ultimate Smashville pikmin, murabito, pacman, popo | 357.6 | 155.5 |
| ultimate Battlefield brave, jack, edge, ike | 298.2 | 144.3 |

Worst single tick in the 4-player matches: 82 to 91 ms before, 11 to 13 ms now (a weapon's agent loaded
the first time it is used, see below).

The other games, unchanged, for scale (1v1 / 4-player): ssb64 3.6 / 7.5, Melee 20.0 / 43.8,
Brawl 28.5 / 52.6, Smash 4 13.1 / 24.2.

The rhythm planner's test chart (`app_chartfight --game ultimate --fighters mario fox --chart
data/rhythm/fight_test.toml --seed 7`, 10157 rollouts, 324160 rollout ticks): 16.6 ms per match
tick and a 2.2 s longest step before (34 s in all); 8.0 ms and 0.97 s after (17 s), the same plans and the same landed beats.
Its cost is rollout ticks (about 160 per match tick), not snapshots.

## Snapshots

Every game's World is the same struct: 976,624 bytes (43,888 of header and 32 entity slots of
29,148). Save about 11 us, load about 11.5 us, `sim_checksum` about 46 us, for every game (the
copy is the whole struct whatever the game). At 60 rollouts of 30 ticks a planner step spends
under 2 ms in save and load against several hundred ms of ticks, so snapshots are not the cost.
Not changed: the size is the session's `state_size` contract, and a live-prefix copy (header plus
`nentities` slots, about 160 KB in a 4-player match) would need the session, replays and netplay to
agree on a variable length. That is the one snapshot change worth making if netplay bandwidth or
rollback depth ever needs it; the checksum could hash the same prefix (it would change the hash,
so NETPLAY_BUILD_ID with it).

## Where a tick went (base)

From `sample` profiles of a 1v1 and a 4-player match:

- about 75% in the lua2cpp status scripts: the AArch64 interpreter (ult_a64.c) and the call
  around it (ult_lua.c run_line_once). Of that, much was not the guest's instructions but the
  host's bookkeeping: each call copied the agent's whole 116 KB template over the arena, diffed
  it back by name (quadratic in the entries), walked every stub by name to collect counters,
  called getenv, formatted and binary-searched the fighter kind, and resolved natives and
  constants with linear `strcmp` scans.
- about 25% in animation: the KO check and hitbox placement each built the whole skeleton's pose
  to read one joint, and the jostle box built it again.
- the worst ticks (80 to 90 ms) were weapons' agents loaded on first use: two NRO loads and
  linear scans of 19,469 parameter keys and of the native tables per import.

## What was done

All of it with the same results (checksum folds, the 3335-scenario Ultimate suite).

1. Guest memory access inline (`a64_host`: region lookup without a call; the fault path apart),
   natives, constants and parameter keys by hash or sorted index (the same entry the linear scan
   found: first or lowest index), lua2cpp counters only when asked (`ULT_LUA_STATS=1`,
   `--lua2cpp-stats`), getenv results cached.
2. The template restored by dirty 1 KB pages (the arena marks what the call wrote) instead of
   copied whole; the template diff by index; parameter tables scanned in place.
3. The PLT stub sequence run in one step, fixed-size copies in loads and stores, the stack zeroed
   only as far as the last call wrote, a memo for table-slot lookups.
4. The commonest instructions (LDR/STR at an unsigned offset, LDP/STP, ADD/SUB immediate, MOV, B/BL)
   decoded ahead of the general decoder.
5. One joint's world place built from its chain only when nothing reaches across joints (not held,
   no leg IK this tick, not the Clown Kart's pin, the wide rule off); the jostle box builds only the
   joints it reads.

A nested `run_line` restored the outer call's stub table from a stale copy; it now keeps the
current one (a latent fault, not a change in any result seen).

## What is left, and what it would take

Now (1v1, FD) about half the tick is the interpreter proper (fetch, decode, dispatch, loads and
stores), a fifth is animation, the rest the call around the scripts and the natives.

- **Predecoded instructions.** The interpreter decodes each 32-bit word every time it runs. A
  per-image cache of decoded instructions (an op handler and its operands per text word, filled
  lazily, invalidated never since text is read-only) or a threaded dispatch would cut most of
  the decode, perhaps 30 to 40% of the interpreter's share. About a week with the trace tooling to
  check it: every opcode's handler must keep step()'s exact effect, faults included.
- **A pose memo.** Several readers per tick still build full poses (hitbox placement, motion end,
  ledge and IK). A per-entity memo keyed on (motion, frame, blend state, partial motion, holder) and
  dropped when any input changes would save most of the animation share. The keys are the hard
  part: leg IK reads the stage floor, the thrown constraint reads the holder, Clown Kart pins a
  joint; a missed key is a silent divergence, so it needs a checking mode like
  `ULT_LUA_TMPL_CHECK` (recompute and compare).
- **Agent load.** A weapon's first use still costs 10 to 13 ms: the 8.5 MB common module is read
  and relocated per agent. Loading it once and cloning the relocated image (it is identical for
  every agent; only the writable data differs) would bring that under a millisecond. It matters for
  frame pacing (a 10 ms hitch in a 16.7 ms frame), less for throughput.
- **getenv in pose code.** `SM_ULT_PKMOVE_OFF` and `SM_ULT_ENTRYTURN` are read per call in the
  pose path; caching them is trivial but they are debugging switches others may flip at run time.
- **Threads.** The Ultimate sim is not thread-safe: the per-agent VMs and several statics in
  ult_lua.c are global. Rollouts on worker threads (the planner's idea) would need those moved into
  the World's host-side context, one set per thread: a large but mechanical change.

## Checking modes

- `ULT_LUA_TMPL_CHECK=1`: after a dirty-page restore, compares the arena with the template and
  aborts on a difference.
- `ULT_LUA_STATS=1`: the lua2cpp call counters and the stub walk, as before the change.
