# Rollback netplay at an even 60 fps (wave PERF1231)

One shared page for the wave's three tasks (PERF-RESIM, PERF-PACE, PERF-GFX); each has its own section.

## PERF-RESIM: what a rollback costs (2026-12-31)

A rollback of N ticks has to load a snapshot and simulate the N ticks again (step, save, and before this change a
checksum, for each) inside the frame that found the misprediction, on top of the frame's own new tick and its drawing.
This section measures that cost per game and per machine, works out the budget, and records what was changed.

### Measuring: rbbench

`rbbench` (tools/fuzz/rbbench.c, built in build-fe) runs the real session (engine/session/session.c) over the real
FSession through `fsession_iface`, the same save, load, step and checksum a netplay peer runs, headless:

    rbbench --players ultimate:mario,melee:fox,ssb64:link,sm4sh:pikachu --stage-game melee --stage battlefield \
            --ticks 3600 --latency 10

Every port but port 2 is a CPU player (level 9). Port 2 is a remote player: a second session in the process (on stream 1,
with a stub sim) whose pads change every 1 to 8 ticks, and whose packets arrive `--latency` frames later (+ up to
`--jitter`). Each frame advances one tick, so each remote change that was predicted wrong is a rollback of about
latency - delay ticks (delay 2 and max predict 8 by default, as netplay's). With `--latency 10` the rollbacks are as deep
as the session allows (8 or 9 ticks: the worst case). It prints the per-frame cost (session_frame) and its parts as
percentiles, the worst frames, the rollback depths, and a fold of every confirmed tick's checksum. The wire counts frames,
not wall time, so a run is deterministic: two builds that compute the same match print the same fold, and so do two
machines (the Studio's and the PC's folds are identical for all nine matches below).

`--before` runs the release as it was (every simulated tick hashed, the whole World copied by every save and load, weapon
agents loaded on first use); `--eager` and `--no-prewarm-weapons` turn the changes off one at a time.

The nine matches (3600 ticks, `--latency 10`): four cross-game ones and one 4-player match per game.

| match | stage |
|---|---|
| X1 Ultimate Mario, Melee Fox, SSB64 Link, Smash 4 Pikachu | Melee Battlefield |
| X2 Ultimate Olimar, Brawl Olimar, Smash 4 Villager, Melee Ice Climbers | Ultimate Final Destination |
| X3 Ultimate Pac-Man, Ultimate Villager, Smash 4 Pac-Man, Brawl Snake | Smash 4 Battlefield |
| U1 Ultimate Olimar, Villager, Pac-Man, Ice Climbers | Smashville |
| U2 Ultimate Mario, Fox, Link, Samus | Final Destination |
| S4 / BR / ME / 64: Mario, Fox, Link, Samus in Smash 4 / Brawl / Melee / SSB64 | the game's Battlefield (SSB64: Peach's Castle) |

### What a tick and a snapshot cost, before and after

Microseconds per simulated tick: its step, its save, its checksum (after the change: the one hash at confirmation, spread
over the ticks simulated), and per rollback its load; then milliseconds per frame (the whole session_frame: a frame with a
rollback runs 5 to 9 ticks). `--latency 10`, so 903 of the 4436 frames roll back, 475 of them 8 ticks deep. Before is the
release (9d1dd5260), after is changes 1 and 2 (the Studio's row was run before change 3: its worst frames are the weapon
agents' loads, below).

**Studio** (Apple M-series; the machine shared with other agents' suites, load 10 to 15, so the worst frames are noisy:
SSB64's 24 ms after is one descheduled frame):

| match | step | save | checksum | load | frame p50 | frame p99 | worst frame |
|---|---|---|---|---|---|---|---|
| X1 | 60 | 15 → 4 | 50 → 19 | 27 → 9 | 0.12 → 0.11 | 1.40 → 0.84 | 2.6 → 1.2 |
| X2 | 79 | 15 → 4 | 50 → 20 | 30 → 10 | 0.14 → 0.12 | 1.63 → 1.03 | 6.6 → 2.5 |
| X3 | 80 | 14 → 5 | 49 → 20 | 24 → 11 | 0.14 → 0.13 | 1.64 → 1.17 | 13.2 → 13.2 |
| U1 | 159 | 15 → 5 | 49 → 20 | 27 → 11 | 0.21 → 0.21 | 2.57 → 2.07 | 13.6 → 12.4 |
| U2 | 123 | 15 → 4 | 49 → 20 | 25 → 10 | 0.18 → 0.17 | 2.15 → 1.75 | 11.7 → 11.7 |
| S4 | 35 | 14 → 3 | 49 → 20 | 27 → 9 | 0.10 → 0.09 | 0.99 → 0.53 | 4.7 → 0.8 |
| BR | 48 | 14 → 4 | 48 → 20 | 22 → 9 | 0.11 → 0.10 | 1.14 → 0.77 | 5.9 → 1.1 |
| ME | 41 | 13 → 4 | 48 → 20 | 30 → 9 | 0.10 → 0.10 | 1.07 → 0.72 | 5.1 → 2.5 |
| 64 | 11 | 13 → 4 | 48 → 35 | 35 → 8 | 0.07 → 0.07 | 0.71 → 0.98 | 2.0 → 24.4 |

With change 3 too, U2's worst frame went from 12.8 ms (tick 608: a weapon agent's first load) to 3.7 ms, and Hero,
Villager, Isabelle and Olimar's from 12.9 to 2.1 ms (their 28 agents now load in LOADING: 313 ms there, 249 ms with
change 4 below, on the loaded Studio).

**PC** (i5-9600K, Windows, Release build, all three changes; the confirmed folds equal the Studio's):

| match | step | save | checksum | load | frame p50 | frame p99 | worst frame |
|---|---|---|---|---|---|---|---|
| X1 | 128 | 53 → 8 | 51 → 27 | 57 → 14 | 0.24 → 0.19 | 2.47 → 1.60 | 3.3 → 2.2 |
| X2 | 166 | 54 → 10 | 51 → 27 | 62 → 16 | 0.28 → 0.23 | 2.92 → 2.02 | 3.7 → 2.9 |
| X3 | 174 | 52 → 11 | 51 → 27 | 59 → 16 | 0.29 → 0.24 | 3.06 → 2.21 | 21.6 → 3.3 |
| U1 | 320 | 53 → 11 | 51 → 27 | 62 → 18 | 0.43 → 0.38 | 4.55 → 3.65 | 21.8 → 6.0 |
| U2 | 251 | 52 → 9 | 50 → 27 | 55 → 14 | 0.36 → 0.31 | 3.90 → 3.05 | 18.1 → 4.9 |
| S4 | 80 | 50 → 7 | 50 → 27 | 53 → 13 | 0.19 → 0.15 | 1.83 → 1.01 | 2.2 → 1.2 |
| BR | 101 | 52 → 8 | 51 → 27 | 58 → 14 | 0.22 → 0.17 | 2.11 → 1.23 | 3.0 → 1.8 |
| ME | 97 | 51 → 8 | 51 → 27 | 54 → 14 | 0.20 → 0.16 | 2.06 → 1.22 | 3.0 → 2.0 |
| 64 | 27 | 51 → 6 | 51 → 26 | 53 → 11 | 0.14 → 0.10 | 1.24 → 0.37 | 1.7 → 0.6 |

On the PC a save (a 1 MB copy) cost as much as the checksum: before, the snapshot work was 104 us of SSB64's 131 us
tick, and 40% of a cross-game one.

Where an Ultimate tick goes now (a `sample` of U1 on the Studio, rollbacks every few frames): the interpreter
(a64_call, run_line_once, ldst, the natives) 50% of the samples, animation (poses, tracks, matrices) 18%, the one
hash per confirmed tick 13%, memory copies (mostly the interpreter's template restores) 7%, collision 3%. The FSession
around the sim is 2.5%.

### What was changed

All three keep every result the same: the folds of the confirmed sums are identical before and after, on every match and
machine, and no NETPLAY_BUILD_ID change.

1. **A snapshot is hashed once, when its tick is confirmed** (session.c, snap.c). The session hashed the whole state
   (980,592 bytes) after every simulated tick, the resimulated ones too, though only a confirmed tick's checksum is ever
   read (the desync exchange, the recorder, a spectator). `SessionSimIface.checksum_state` hashes a saved state from its
   bytes; given it, the ring marks a slot unhashed (`snap_commit_lazy`) and `snap_sum` hashes it at the first ask. A
   rollback of N ticks now hashes none of them; each tick is hashed once in all. `fsession_checksum_state` hashes the two
   parts of a snapshot as `fsession_checksum` hashes the live ones, so the sums are the same numbers.
2. **The ring copies only the entity slots ever used** (fsession.c `fsession_save_ring` / `fsession_load_ring`, used by
   `fsession_iface` and netplay.c). The World is 43,888 bytes of header and 32 entity slots of 29,148; a 4-player match
   uses 4 to 10. `Sim.entity_hw` (raised by `world_spawn`, never lowered) and `FSession.snap_hw` (its maximum over the
   FSession's life, kept across `fsession_init`) bound the slots ever written. The slots above are zeros in the live World
   and in a ring slot (zeroed when the ring is made, written only by these saves), so copying them changed nothing.
   A whole `fsession_load` from elsewhere (a peer's snapshot, a replay) rescans the extent. `SM_SNAP_CHECK=1` checks the
   zeros at every ring save and aborts on a non-zero byte; the session, room, spectate and cross-game ctests pass with it.
3. **Ultimate's weapon agents load during LOADING** (ult_lua.c `ult_lua_prewarm_weapons`, main.c). A weapon's lua agent
   (its module and lua2cpp_common, about 8 ms of the 11 to read and relocate lua2cpp_common) loaded at the weapon's first
   use: an 11 to 13 ms tick on the Studio and 18 to 22 ms on the PC, inside a rollback's resimulation too. The fighters'
   own agents already loaded at LOADING; now their weapons' do too (`ult_article_fighter_agents` lists them from the weapon
   tables), never evicting one for it (the cache keeps 32). Each agent is about 10 MB (Hero has 10, Isabelle 9): a
   match of Hero, Villager, Isabelle and Olimar went from 409 to 690 MB peak in rbbench (the same agents load in the
   match anyway once their weapons are used).
4. **lua2cpp_common is relocated once per kind of agent** (ult_a64.c `a64_mod0_take` / `a64_mod0_apply`). Every agent's
   VM read and relocated the 8.5 MB module itself. The load is the same for every agent of a kind (a fighter's, or a
   weapon's, which binds some natives of its own), so the first one's result (the image, its symbols, the stubs and their
   index, the data objects) is copied into the next. `ULT_LUA_CLONE_CHECK=1` loads it every time and aborts on any
   difference; the heavy match's 28 agents pass it, and its fold is unchanged.
5. **The app's per-tick Sim copy and the F2 rewind ring** (main.c `App.prev`, `ring_push`). The app copied the whole
   Sim (1 MB) every tick for the drawing's interpolation (in netplay too), and local play saved a whole snapshot every
   tick into a 600-tick ring (588 MB). Both copy only the slots in use now (`fsession_copy_sim`, `fsession_save_ring`
   into a ring zeroed when made). A local Melee match's peak RSS on the Studio: 974 MB on the release build, 626 MB now.

### The budget

A rollback frame costs about load + (D + 1) x (step + save) + one hash, for a rollback D ticks deep (the frame's own new
tick is the + 1). The depth is the one-way trip in frames less the input delay: on the PC with `--jitter 1`,
`--latency 2` (a 67 ms round trip) gave depth 1, 3 gave 1-2, 4 gave 2-3 and 6 (200 ms) 4-5; the session caps it at
max predict (8) and stalls past that. The automatic delay (half the round trip in frames, at most 4: hs_auto_delay)
keeps it at the jitter's 1 or 2 up to about a 133 ms round trip, and past that it grows by a tick per 33 ms; a fixed
delay of 2 lets it grow from 67 ms.

Worst case (depth 8, 9 ticks in the frame), after the changes:

| machine | X1 cross-game | U1 four Ultimate fighters | SSB64 4P |
|---|---|---|---|
| Studio | 0.84 ms p99 | 2.1 ms p99 | 0.4 ms (est.) |
| PC | 1.6 ms p99 | 3.7 ms p99 | 0.4 ms p99 |

So on the Studio and the PC no game and no mix comes near the 16.7 ms frame: even U1 at the deepest rollback leaves
13 ms for everything else. At the depths typical pings give (1 to 3) a rollback frame is under 1.8 ms on the PC. Before
the changes the PC's worst frames were the weapon agents' first loads (18 to 22 ms: a missed frame by themselves), and
the snapshots were a third of a cross-game rollback.

### The laptop: not measured

The laptop (2-core Haswell Celeron) was the machine that matters most here, and it wasn't measured: another perf agent
held its lock through the afternoon and then it stopped answering ssh. rbbench builds for Linux like the other tools
(`SM_LINUX_TARGETS=rbbench tools/linux/build.sh`) and the matrix above runs as is (`--before` for the release's costs on
the same binary). Expected from lowend_linux.md (the app's sim at 0.6 to 1.6 ms a tick there, Ultimate untested) and the
PC's ratio: a depth-8 rollback of a cross-game match would be 9 x 1.5 ms, about 14 ms, before any drawing, so on the
laptop rollback deep enough to matter does not fit in a frame, and Ultimate fighters make it worse. To check first.

### Tests

rbbench's confirmed-tick folds are identical before and after every change, on the Studio and the PC, for all nine
matches (and equal between the two machines). `SM_SNAP_CHECK=1` (aborts if a slot past the copied extent isn't zero)
over rbbench and the session, room, spectate, cross-game and notes tests; `ULT_LUA_CLONE_CHECK=1` over the heavy match
and ultimate_lua_agents. Full ctest (frontend build, the usual exclusions): 625 of 625. Suites: SSB64 368, Melee 1094,
Brawl 2023, Smash 4 1644 pass, 0 fail. The Ultimate suite was stopped at its start: the shared disk fell to 560 MB free.

### What's left

- **The Ultimate interpreter** is now the cost: U1's tick is 160 us on the Studio, 320 on the PC (four times a
  non-Ultimate 4-player match's), half of it a64_call and the line interpreter. A depth-8 rollback is 9 of those.
- **Presenters during a resim** (the audio and effects step hooks, fsession_step's step_begin/step_end) run in the app
  for every resimulated tick; rbbench has none. PERF-PACE's app-level bench measures them.
- **The one hash per confirmed tick** is fixed: about 20 us on the Studio, 27 on the PC, for the 46 KB header and the
  used slots. Hashing only the used part is already done; smaller would need an incremental or partial hash, which
  changes the checksums (and NETPLAY_BUILD_ID).
- **Memory**: the weapon agents at LOADING cost about 10 MB each (the heavy match 690 MB), worth checking on the 3.8 GB
  laptop. If it's too much there, skip the prewarm under a memory setting: results don't change either way.
- **The automatic delay's ceiling of 4** (HS_DELAY_AUTO_MAX) is what lets the depth grow on long links; the Studio
  and the PC absorb a depth of 8 many times over, but if the laptop can't, a higher ceiling (more delay, shallower
  rollbacks) on slow machines is the lever. A session setting, not a sim change.

## PERF-PACE: why a rollback match didn't look even on a fast machine (2026-12-31)

This section covers presentation: whether each drawn frame shows exactly the ticks it should when the machine is fast
enough. The cost of a rollback's resim is in PERF-RESIM's section, and the cost of drawing is in PERF-GFX's.

### The bench

- **`$SM_NETPACE_CSV=path`** (engine/frontend/app/netpace.c) writes one row per drawn frame of a room. Each row has the
  frame's interval, the tick() calls and how each went (advanced, held by the time sync, or stalled on a peer's input),
  the rollbacks, the ticks they resimulated and their time (`netplay_pace_take`, which times the sim's steps in np_step
  with resims kept apart from new ticks), the draw and the swap, the frames-ahead estimate, the accumulator's phase, the
  input delay, and the time sync's corrections.
- **A `netpace:` log line every 10 s of a match**, written in every room, so a player's log has it too. It gives the
  frame-time percentiles, the on-time frames that repeated or skipped a tick, slow frames, holds, ticks given back,
  stalls, rollbacks (ticks, deepest) and the worst resim.
- **`tools/dev/netpace.py room`** runs a host and a joiner on this machine, both headless. Bots play a cross-game match
  (Ultimate Mario against Melee Fox by default, Smash 4 Mario against SSB64 Fox in some rows below). Each peer has its own
  settings, library, log folder and `--sums` file. Both peers' datagrams can get artificial latency, jitter and loss.
  After the run it summarises both CSVs and compares the peers' confirmed checksums tick by tick.
  `netpace.py summary CSV...` summarises any CSV, including the remote machines'.
- **`--vsync-sim HZ[:J]`** (a developer option) makes each headless frame wait for the next boundary of a HZ grid, the way
  a swap under vsync waits for the next refresh: a late frame waits for the one after. J adds a random 0 to J ms of late
  wake-up. Two peers at 60 and 59.97 Hz stand in for two real displays. It misses the compositor, the GPU's queue, and
  drivers that return from the swap early. Headless frames draw offscreen, so the draw's own cost is real.
- **`$SM_NET_PACE_OLD=1`** switches the same build back to the old pacing (a plain accumulator and the session's hold).
  Each before / after pair below used the same binary and the same room settings, run back to back.

"Judder" counts **on-time frames that showed the wrong number of ticks**, leaving out paused frames: frames whose tick()
calls neither advanced, held nor stalled, which is the room's gap pause and its countdown after a peer goes quiet. An on-time frame is within a quarter of a tick
of k ticks long (k = 1, 2 or 3, for 60, 30 or 20 fps). It judders if it advanced fewer ticks than k (the picture repeats)
or more (a tick is skipped). Frames that were late for their own reasons (a load, the machine) are counted separately
as slow frames.

### What made it uneven

1. **Tick-to-frame aliasing in the accumulator (the main cause).** A room always used timer pacing: each frame ran one
   tick per whole tick of wall time that had passed. When the accumulator's phase sits near a tick boundary, a display
   jitter of 1 or 2 ms can push one frame across the boundary twice and leave the next frame short of it. That gives a
   two-tick frame followed by a zero-tick frame, over and over, even on a perfectly even display. On a display running at
   exactly the wall clock's rate the phase can stay near the boundary for a whole match. At 59.97 Hz the phase drifts
   through the boundary every 33 s and judders for a few seconds each time. The joiner (59.97 Hz, 2 ms jitter) showed
   **113 to 147 judder frames a minute** in these runs.
2. **The time sync reacted to noise, one whole tick at a time.** The session held back a whole tick whenever its
   frames-ahead estimate (an EMA over 8 frames) went above 1.0, at most once a second. In a LAN room where both peers
   tick at the same rate, it held once a second for several seconds in a row, and each hold is a repeated frame. A hold
   on one peer then put the other peer ahead, so it held too. One 28 s LAN match (delay 2, before any change here) had 4
   holds on the host and 2 on the joiner, and three of the host's holds were 1017 ms apart (the sync interval).
3. **One peer's hitch spread to the other.** When the joiner stalled for 150 ms, its own catch-up was correct. But the
   host's raw estimate jumped to about 4 ticks for a few frames, and the host held 11 times in 38 s. That left the host
   behind, which put the joiner ahead.
4. **Not shown to matter on the Studio:**
   - The input delay against the ping. Auto delay chose 1 or 2 on the LAN, 3 or 4 at 30 ms one way with 8 ms jitter,
     and 4 at 60 ms with 20 ms jitter. Rollbacks were mostly 1 or 2 ticks deep, at 0 to 13 a second.
   - Resim time: p99 under 1 ms per rollback frame in most runs for these fighters. The worst frames (5 to 19 ms) came in
     the runs at the highest load.
   - The slow frames in the runs. The Studio had a load average of 36 to 57 from other agents' work while these runs
     went, so slow-frame counts and frame-time p99s are noisy here. The judder counts are not, because they count only
     on-time frames.

### What changed (engine/frontend/app/main.c `net_pace`; pacing only)

- **Phase lock.** A frame about k ticks long (within a quarter of a tick; k from 1 to 3) runs exactly k ticks, unless
  that would push the accumulator more than half a tick outside its band. In that case it runs k - 1 or k + 1. Jitter
  can no longer flip a frame. A real drift, such as a 59.97 Hz display against the 60 Hz clock, shows as one repeated or
  doubled frame once it has added up to a tick. Slower frames run what the clock says, up to the room's catch-up cap
  of 30, as before.
- **A smoothed time sync that gives a tick back over several frames.** The frames-ahead estimate is smoothed over about
  a second, and each frame's sample is clamped to 1.5 ticks, because a peer's hitch is a spike, not a drift. Once the
  estimate passes 0.6 ticks ahead, one tick is given back over the next 12 frames (the phase lock shows this as one
  repeated frame). The estimate is credited with that tick at once, and the next correction waits at least half a
  second. Only the peer that is ahead slows down; no peer speeds up. The session's own hold is turned off under this
  sync (`NetplayConfig.caller_sync`, set by the app only; smpeer and the session's tests keep the hold). The prediction
  cap still stops a peer that gets far ahead.
- **A stalled tick keeps its time.** A tick that stalls waiting for a peer's input no longer loses its wall time (up to
  4 ticks can be owed). The next frames catch it up, so the room's clock holds and the late peer doesn't have to give
  ticks back for it.

### Before / after on the Studio (two local peers, headless, 38 s matches, `--delay auto`)

Judder a minute is on-time frames that repeated or skipped a tick, given as host / joiner. "Holds" are the session's
holds; "given" are ticks given back by the new sync.

| room | before: judder/min | before: holds | after: judder/min | after: holds, given |
|---|---|---|---|---|
| LAN, 60 / 59.94 Hz, no display jitter | 9.5 / 3.2 | 2 / 0 | 3.2 / 1.6 | 0, not logged / 0, not logged |
| LAN, 60 / 59.97 Hz, 2 ms display jitter | 0.0 / **113.5** | 0 / 0 | 1.6 / 3.1 | 0, 1 / 0, 2 |
| 30 ms one way, 8 ms jitter, 1% loss, 2 ms display jitter | 7.9 / **113.2** | 1 / 0 | 7.8 / 18.7 (\*) | 0, 3 / 0, 1 |
| 60 ms one way, 20 ms jitter, 3% loss, Smash 4 vs SSB64 | 3.1 / **147.4** | 1 / 0 | 0.0 / 1.6 | 0, 0 / 0, 0 |
| joiner at 30 fps (SM_PERF_DIV=2), 15 ms one way | 12.5 / 32.9 | 7 / 4 | 6.3 / 4.7 | 0, 3 / 0, 2 |
| joiner hitches 150 ms every 4 s, 15 ms one way (\*\*) | 18.8 / **144.0** | 11 / 11 | 6.3 / 0.0 | 0, 0 / 0, 0 |

(\*) That after-run happened at a load average of 50 and had 264 slow frames (p95 35 ms) against 58 in the before-run,
so it is an unfair pair. Its judder still dropped on the joiner.
(\*\*) The hitch row's "after" is the final version (the sample clamp, the session hold off, and stalled ticks kept).
Its host stalled on 2 frames in all, then caught up; the before-run had 1 stall plus the 11 holds. The intermediate
version, with the session hold still on as a safety net at 3 ticks, gave 8 holds on the host and 10 ticks given back on
the joiner. That is how cause 3 was found.

The 30 fps row's before-run also stalled on 3 frames on each peer (none after). Which version each after-value is from:
the first row's is the first version (the phase lock for one-tick frames and the smoothed sync, before the given-back
count was logged). The second and third rows' are that version plus the log. The fourth and fifth rows' add the phase lock
for 2- and 3-tick frames. The hitch row is the final version. The clamp, the session hold being off, and the stall change
came last. They were measured on the hitch row, the checksum room below, and a LAN room (60 / 59.97 Hz, 2 ms jitter) run
with the clamp and the hold off but before the stall change: 0 holds, 0 and 1 given back, 0 and 1.6 judder a minute. The remaining judder after the change is what the
displays' drift requires (59.97 against 60 Hz is one tick every 33 s), the frames around real slow frames, and the
corrections themselves.

Rollbacks in the same rooms, with the new pacing: LAN 0 to 0.3 a second, depth 1. At 30 ms one way, 1 to 7 a second,
mostly depth 1 (up to 5 in the run at load 50). At 60 ms with 20 ms jitter, 4 to 13 a second, depth 1 to 2 with a few at
3 or 4. Resim time per rollback frame was 0.3 to 0.7 ms at p99, except in the run at load 50 (5 and 19 ms). The two peers'
rollback rates were often uneven, up to 5 to 1, and the frames-ahead estimate sat at about +0.3 to 0.44 on one peer and
the same below zero on the other. The two displays' frames are out of phase by up to half a tick, which a whole-tick
correction can't remove. Which peer rolled back more didn't follow the sign of the estimate in every room, so the cause
of the unevenness isn't established.

**Checksums.** Pacing decides only when tick() is called. Which tick is simulated, and with which inputs, is still the
session's job, and no sim file changed. Checked: a room with the final build (60 ms one way, 20 ms jitter, 3% loss,
Smash 4 Mario against SSB64 Fox, 12 rollbacks a second on the joiner) had identical confirmed checksums on both peers
for all 5398 ticks they share, and neither peer logged a DESYNC. The earlier runs' sums weren't kept, because the bench
compared them only from this version on. NETPLAY_BUILD_ID is unchanged: the wire and the sim are the same, and a peer
on either pacing plays the same room.

### Studio and the Windows PC (a real LAN)

The Studio hosted headless (Ultimate Mario, `--vsync-sim 60:1`). The PC (i5-9600K, Vega 48) joined headless
over the LAN (Melee Fox) from its own import cache under D:\smashengine_perf, which was warmed by a local match first.
Each run was 40 s, with `--delay auto` and the same binary per machine with and without `SM_NET_PACE_OLD=1`. The judder
columns leave out paused frames. Every run had a gap pause at the start of the match (38 to 89 paused frames), because the
PC's first match frame took 1.2 to 1.3 s (its draw) and a later one took 500 ms.

| PC's display | pacing | Studio: judder/min, holds, given, stalls | PC: judder/min | sums (common ticks, differing) |
|---|---|---|---|---|
| 60 Hz, 1 ms jitter | before | 19.1, 10, -, 3 | 0.0 | 5400, 0 |
| 60 Hz, 1 ms jitter | after | 20.2, 0, 13, 20 (on 10 frames) | 2.9 | not compared (the PC's sums file wasn't copied) |
| 59.97 Hz, 2 ms jitter | before | 23.5, 16, -, 0 | **90.8** | 5400, 0 |
| 59.97 Hz, 2 ms jitter | after | 5.9, 0, 10, 1 | 1.5 | 5399, 0 |

Neither peer logged a DESYNC in any of the four runs. In the 60 Hz pair, the old accumulator's phase happened to sit away
from a tick boundary on both machines, so the phase lock had nothing to remove there. Both versions then spent the
Studio's corrections on the PC falling behind at the start: 10 holds before against 13 ticks given back after. In the
59.97 Hz pair the PC's display drifted through the boundary, and the old pacing juddered at 91 frames a minute. Auto delay
came out at 4 in three runs and 2 in the last, because the round trip measured at the handshake varied with the Studio's
load.

### The low-end laptop: not run

The laptop's lock was free once, but the laptop didn't answer (ssh: no route to host, ping 100% loss), so no laptop
numbers are here. What to run there: build this branch with tools/linux/build.sh into a folder of its own (the shared
~/smashengine-perf is the other agents'), then a room with the Studio hosting
(`tools/dev/netpace.py room --only host`) and the laptop joining headless with `--vsync-sim 60:2` and `SM_NETPACE_CSV`,
before and after. On the laptop the 30 / 20 fps divider rows matter most: the phase lock covers 2- and 3-tick frames.

## PERF-GFX: match rendering (2026-12-31)

All runs: a 4-player cross-game match (Ultimate Mario, Melee Fox, Smash 4 Greninja, Brawl Pikachu, all CPUs at
level 9) on Brawl's Battlefield, seed 7, headless, uncapped (vsync off), measured with `SM_STUTTER_CSV` and
`tools/linux/benchsum.py`. "Long" means a frame over 16.7 ms.

### Windows PC (Radeon Pro Vega 48, Vulkan, 1280x720, tier HIGH)

| Build | fps | p50 | p95 | p99 | render ms | frames >16.7 / >25 ms |
|---|---|---|---|---|---|---|
| release (before) | 37 | 25.1 | 34.6 | 45.3 | 23.5 | most / 5922 of 11650 |
| + texture writes in one copy | 210 | 4.3 | 7.0 | 20.4 | 2.8 | 189 / 12-20 of ~16000 |
| + effects switches read once | 226 | 4.1 | 6.1 | 11.9 | 2.56 | 94 / 34 of 17398 |
| + models switches read once | 266 | 3.5 | 5.1 | 8.6 | 2.17 | 71 / 37 of 20541 |

What made it slow:

- **Texture writes.** The SDL_GPU mesh pass wrote every fighter's bone palette and region table as its own transfer
  buffer plus command buffer, about 23 a frame. On this PC's Vulkan driver each cost about 0.95 ms, 22 ms a frame
  (D3D12 the same, 28 ms). They now go into one transfer buffer per frame slot and one copy pass before the frame's
  commands (`gfx_gpu_defer_upload_texture`; `SM_GFX_DEFER_UPLOADS=0` restores the old path). Pictures are identical:
  Metal byte-identical, Vulkan and D3D12 0 pixels different with it on and off.
- **getenv.** Ultimate's effects and models check hundreds of `$SM_*` debugging switches per particle and per joint.
  Windows' C runtime takes about 0.94 us a call (macOS 0.05 us), which made Ultimate's effect draw list take up to
  17 ms in bursts of 10-20 frames. `SM_ENV_ONCE` (`engine/core/sm_envonce.h`) reads each one once per call site.
- **What's left on Windows:** about 70 long frames in 20000. Most are model and effect imports the first time a move is
  used (tick 1031 76 ms, 2087 106 ms, 2656 53 ms); a few are 20 ms frames with no single cause found yet.

### Mac (M5, Metal, 2560x1440)

228 fps, p50 4.2 / p95 6.6 / p99 9.1 ms, render 2.35 ms. On GL the GPU takes 1.67 ms a frame (stage background 0.34,
stage 0.25, effects 0.25, shadows 0.19) and the CPU 3.9 ms. In a profile the in-match HUDs are about 20% of the main
thread: Brawl's HUD rebuilds its 3D parts' materials every frame (`brawl_menu_model_eval`, `mesh_set_part_material`).
That is the next CPU item to cache.

### Laptop (Haswell, Mesa GL, tier LOW)

Not measured in a match. The probe gives tier LOW (fill 20.4 ms, submission 8.0 ms). A cold 4-player cross-game match
took 173 s to start, because Mesa builds about 66 shader programs at about 4 s each. The laptop then dropped off the
network mid-run and stayed unreachable, so the LOW-tier numbers are still to take.

### Tried and taken back: a stage background knob

A ladder level with the stage's background class left undrawn (models.c's `bg` parts and wallpapers) was built and
reverted. That class is whatever a stage draws with the far camera, not its decoration: on Brawl's Battlefield it is the
whole island, so the fighters were drawn over black. A real knob would need each game's decorative parts named. On Mac
GL that class is about 20% of the GPU's frame (0.34 of 1.67 ms).

### Tests

`app_perfgov`; Mac builds; pictures before/after the texture change compared on Metal, Vulkan and D3D12 (identical).

## NET-SOAK: long rooms across three machines, loads and stalls (2026-12-31)

Rooms with the Studio hosting (`--host-room`, a headless bot) and the Windows PC and the laptop joining over the LAN as
bots. Each run plays many matches with loads between them, fighters from every game (cross-game rosters), stages in turn,
and theme changes at the select screen. The Studio had other agents' work on it the whole time: its load average is given
with each run. The frame-pacing numbers come from the PC and the laptop.

### The tools

- The `match start:` log line now says when this machine's side was ready: assets, models, programs, then the effects and
  sound adapters (`effects and sound at`). It gives when the whole side was ready (`all at`) and, for each peer, when its
  ready frame arrived (`ready frames seen: P1 (here) 18784 ms, P2 75719 ms (the last)`). The last peer is the one
  the room waited for. `(programs still building)` marks a GL start that went on without every program (below).
- The `netpace:` line every 10 s has a second line, `peers:`. For each peer it gives how many frames this machine waited
  on that peer, how many of those the peer itself called "busy" (its main thread was stuck, and its away thread said so:
  a hitch of ours), and the peer's ping and jitter. A stall on a busy peer is that peer's hitch. A stall on a peer
  that isn't busy, with a high ping, is the network. `SM_NETPACE_CSV` has the same two columns (`stall_who`, `stall_busy`).
- `tools/dev/netsoak.py summary studio=LOG pc=LOG laptop=LOG` puts the machines' logs side by side, one match at a time:
  - each side's load and what it waited on;
  - the hitches while loading (with their cause), and the match's frame times, stalls, rollbacks and resimulation cost;
  - the peers' waits, the gaps, and the worst hitches in play.
- The bots take `SM_BOT_SEQ` (fighters in turn), `SM_BOT_STAGES` (stage indices in turn) and `SM_BOT_FIGHT=1` (they
  fight and use specials).

### The Pyra to Mythra stall

- Before: only the fighter picked at the select screen was loaded. Mythra's model was imported the first time Pyra
  swapped, in the match (Studio log: `elight c00 ready 119 ms` after GO). Her sword's status agent (`elight_esword`) was
  loaded at its first use.
- Now:
  - `models.c` asks for every form of a form fighter (`ult_bodies`, `SM_BODY_FORM`) while the match loads. LOADING waits
    for them, with the same 15 s escape as the entrance.
  - `ult_lua_prewarm_weapons` warms the other forms' weapon agents too.
- Checked:
  - The `ultimate_lua_agents` test failed before (Pyra's sword 1, Mythra's 0) and passes now.
  - Mythra's model is ready during LOADING on the Studio.
  - rbbench on eflame, fox, elight and pikachu at latency 8 loads 11 agents (9 before). It folds to the same
    `a8b25b0b108a674e` on the Mac, the PC and the laptop, so nothing in the sim changed.

| rbbench eflame/fox/elight/pikachu, latency 8 | per tick | frame p99 | worst (depth 6, 7 ticks) |
|---|---|---|---|
| Studio (load 34) | 0.20 ms | 5.5 ms | 14.7 ms (load noise) |
| PC | 0.28 ms | 2.8 ms | 3.3 ms |
| Laptop | 0.90 ms | 9.0 ms | 10.6 ms |

### Why a match took 20+ s to start

Two Studio + PC soaks, 8 matches each (the Studio's load average was 16-36):

| | the room's load (the last peer) | what the last peer waited on |
|---|---|---|
| sw1 match 1 | 63.9 s | the PC: an Ultimate stage built cold on a worker in 42.7 s |
| sw2 matches 1-3, 6 (the PC's first time with Cloud, Palutena, Inkling...) | 75.7, 36.4, 43.6, 47.0 s | the PC: assets 17-30 s, models 34-62 s (cold imports) |
| sw2 matches 4, 5, 7, 8 (imported before) | 1.2, 5.0, 2.1, 3.8 s | the PC: programs (pipelines) up to 4.9 s |
| the Studio, every match | ready at 0.03-1.0 s | - |

So a slow start is the slowest peer importing something for the first time, not the network: the ping is 17-60 ms on
this LAN. The bots pick at once, so a person's time at the select screen, which the prefetch uses, is missing here. A
room of people will start sooner than these numbers.

While a peer imports, its ping reads high (2.0 s, with 1.2 s jitter, in sw2's first matches). That isn't the network:
the ping is answered by the main thread, and the PC's main thread was hitching. The hitches were up to 10 s of pipeline
builds and audio adapters on a cold game.

### A peer dropped for a lock wait (fixed)

- sw1: the PC was dropped from the room ("no input") before its first match. Its main thread was blocked for 13.4 s,
  then 15.4 s. The stacks (symbolised from the `hang:` lines) show the effects and sound adapters' `build_step` waiting
  on Ultimate's importer lock, while a worker held it for 42.7 s building a cold stage.
- Those adapters try the lock, and after 30 s (`DEFER_BLOCK_NS`) they used to block on it, so that a busy importer
  couldn't keep them out forever. The room drops a player after 15 s.
- Now, past that point, they hold the game's next importer jobs back (`importer_hold_domain`: `iq_next` skips a held
  domain) and keep trying the lock each frame. The running job finishes, and the lock is theirs with the main thread
  never blocked.
- sw2, on the same PC with new cold fighters: no drop in 8 matches. The longest gap was 5.3 s (a render hitch, below),
  and the log line `audio: Ultimate's adapter holds its game's importer jobs back` appeared at 30-76 s into a load.
- The `frontend_importq` test checks the held domain.

### The Ultimate HUD on the first match frame (fixed)

- On the PC, the first match frame took 5.3 s: Ultimate's HUD built lazily (`ult_create` reading data.arc and decoding
  textures).
- `hudgame_prepare` now builds each match game's HUD during LOADING.
- PC, the same 4-player cross-game match, second start: 9.9 s before (with the 5.3 s frame), 6.4 s now, with no frame
  over 200 ms.

### The laptop (Haswell GT1, Mesa 21.3 i965, tier LOW)

First start versus second start, 4-player cross-game (Ultimate Mario, Melee Fox, Smash 4 Greninja, Brawl Pikachu,
Brawl Battlefield):

| run | the match start | where the time went |
|---|---|---|
| nothing cached (no GL binaries, no Mesa cache) | not within 240 s | programs linked at about 3.5 s each |
| GL binaries kept (the import cache's gpu/glbin), Mesa's cache empty | 72-98 s | one frame of 68-74 s at the first match frame |
| both kept (the second start) | **4.0 s** (84 programs, 0.9 s compiling) | - |

- The cost is one-time. The engine's program binaries link the programs, and Mesa's own shader cache
  (`$XDG_CACHE_HOME/mesa_shader_cache`, 58 MB after one cross-game match) keeps what i965 compiles at a program's first
  draw. That compile is the 68 s frame: `INTEL_DEBUG=perf` shows a recompile per program at that draw. It happens on the
  drawing context, so the compile thread can't take it.
- A new fighter or stage later pays the same once: hitches of 1.6-11 s in a match on a cold Mesa cache.
- In a room that frame is fatal: the room drops a peer stuck 15 s. In the three-machine soak (below), the laptop's
  first match frame took 16.3 s (15.1 s of it render) and the room dropped it.
- Fixed with a budget for a frame's first draws (`mesh_gl.c` `first_draw_gate`; on Mesa only, `MESH_FIRST_DRAW_MS`
  150, `$SM_MESH_FIRST_DRAW_MS`, 0 off). Each built program's first draw is timed. Once a frame has spent 150 ms on
  them, the frame's other new programs draw with the shared program, which looks the same, and get their turn in
  later frames. On the same cold start:

  | | before (one frame) | with the budget |
  |---|---|---|
  | the match start | 72-98 s | 21.9 s |
  | the longest frame | 68-74 s | 6.0 s |
  | after it | - | about 50 frames of 1.5-1.6 s (one program each, about 80 s), then the match's own pace |
  | second start | 4.0 s | 3.8 s (6 frames of 1.6-2.2 s for programs Mesa's cache didn't have) |

  The total compile cost is the same, about 1.5 s a program on this GPU. It no longer comes in one frame, so a room
  sees 1.6 s gaps instead of dropping the laptop. Only a warm Mesa cache removes the cost itself.
- Tried and taken back: drawing each program once at the loading screen (a triangle of no area into a 4x4 target).
  It cost 1.5 s a program (82 programs, 122.6 s), more than the 68 s frame it replaced. It ran from the barrier check,
  which runs a tick at a time, so the loading screen's ticks fell behind.
- `LOAD_PROGRAMS_WAIT_MS` (3 s, `$SM_LOAD_PROGRAMS_WAIT_MS`): on GL with the compile thread, LOADING waits at most 3 s
  for programs once everything else is ready. The rest build in the match, and the shared program draws their
  materials meanwhile.

In the match, at tier LOW (`--vsync 0`, the same match, a second start):

- 12.3 fps. Frames: p50 53.9 ms, p95 76.2 ms, p99 175.4 ms. Render 75 ms a frame, sim 1.44 ms a tick (3-4 ticks a
  frame), RSS peak 1052 MB.
- rbbench on the same roster at latency 9: a depth-7 rollback (8 ticks) costs 6.4 ms at worst, 0.53 ms a tick. With three
  Ultimate fighters (the Pyra roster above) a depth-6 rollback is 10.6 ms.
- PERF-RESIM estimated about 14 ms for depth 8. The measured cost fits: the laptop's frame is its rendering, not its
  resimulation. So `HS_DELAY_AUTO_MAX` stays 4. The automatic delay is set by the round trip (1 frame on this LAN),
  and more delay would not make 75 ms frames shorter.

### The three machines together (swl1: 4 matches, the Studio's load 10-11)

- Match 1's room start was 72.8 s. The last ready frame was the laptop's at 72.8 s: its models at 62.0 s (cold imports
  from the SD card, with Mythra's body for the room's Pyra), its programs going on at 3 s past the rest.
  The PC was ready at 28.3 s, the Studio at 1.6 s.
- Then the laptop's first match frame took 16.3 s (Mesa's first draws) and the room dropped it ("no input"). That
  build was the one before the first-draw budget above; the budget's run is the single-machine one in the table.
- Matches 2-4 (the Studio and the PC): the room started in 0.6, 0.6 and 1.4 s (the PC was the last, at up to 4.7 s
  for new assets).
- In play, Studio frames: p99 17.5-17.6 ms, no stalls. PC frames: p99 32-34 ms (28-34 slow frames a match). No
  rollbacks, at a 33 ms ping on the LAN.
- The Studio + PC soaks (sw1, sw2) in play, after the loads:
  - Studio p99 17.5-18 ms, and 33-35 ms in the matches where the PC was still hitching.
  - Stalls only where the PC was busy (`busy` of `waited on`: 640 of 723, 260 of 260, 56 of 64, 72 of 108).
  - The deepest rollback was 8, with resimulation at most 1.1 ms.

### What's left

- A peer's first time with a fighter or a stage is slow: 17-62 s of cold imports on the PC and the laptop. The bots
  pick at once; people at a select screen give the prefetch time, which these numbers don't include.
- On the laptop, Mesa's first-draw compiles stay a one-time cost of about 1.5 s a program. They are spread out now,
  so the room no longer drops it.
- The host's own `waited N ms for the room's ready frames` in the start line reads 0 when it is the first side ready:
  it counts only the barrier's last tick. The new `ready frames seen` list is the one to read.
- `tools_app_pause_fx` failed under the full ctest at `-j 3` (the Studio's load 10-16): a different group each time,
  "6 pauses seen, 7 asked for". The failing groups pass when run alone (twice).

### Tests

`ultimate_lua_agents` (failed before the fix, passes), `frontend_importq` (the held domain), ctest `-LE emulator -j 3`
(below), the Ultimate suite. rbbench folds equal before and after, and across the Mac, the PC and the laptop.

## ULT-STEVE3: Ultimate Steve's minecart rails over a long match (2026-12-31)

A player's report: laying minecart rails dropped the game to what felt like 25-30 fps, and it stayed that low until the
app was closed (Ryzen 7 8700F, RTX 5060 Ti). No replay came with it. Rebuilt as a live demo:
`SM_DEMO_STEVE=cart --quick --demo-steve` has Steve start a side special toward an idle Fox every 200 ticks on Final
Destination and jump out 110 ticks in (`SM_DEMO_STEVE_RIDE=1`: no jump, he rides each cart off the stage).
Until this change the Steve demo ran only under `--screenshot`, so a live `--demo-steve` match stood still. Its first
runs measured nothing. All runs: headless, `--no-pads`, `--vsync 0`, dummy audio, `SM_STUTTER_CSV`; memory sampled
every 10 s (Mac `ps rss`, PC `WorkingSet64`).

### Numbers

Render is the drawn frame's render phase, p50/p99 in ms, per 900-tick stretch after GO. A 12000-tick run lays about
60 rails (the effects log counts the `PICKEL_RAIL_A` starts).

| machine | run | render at GO | render at the end | memory |
|---|---|---|---|---|
| Studio (M-series, load ~25) | cart, 4200 ticks (138 rails) | 3.53 p50 | 3.22 p50 | 981 -> 951 MB |
| Studio | ride, 3600 ticks | 3.36-3.43 p50 | 3.11-3.27 p50 | 985 -> 1006 MB |
| PC (i5-9600K, Radeon Pro Vega 48, Vulkan) | idle (nobody moves), 12000 ticks | 7.40 / 8.55 | 7.26 / 8.27 | 470 -> 647 MB ws |
| PC | cart, 12000 ticks (369 effects started) | 7.47 / 8.55 | 7.34 / 8.32 | 464 -> 682 MB ws |
| PC | ride, 12000 ticks | 7.57 / 9.47 | 7.37 / 9.14 | 498 -> 652 MB ws |
| PC | cart, `SM_ULTFX_NORAILS=1` (rails not drawn) | 8.54 / 8.80 | 7.28 / 8.62 | - |

The PC's stretches move together between 7.3 and 8.6 ms in every run, idle included. That is the machine, not the
rails. Its memory grows about 180 MB over the first 2-3 minutes in every run, idle too, then stays flat for the last
70 s. The cart adds about 35 MB to the idle run's total, and the ride adds about 5 MB. Frame time (dt) p50 is 10.1-11.5 ms in
all three PC runs.

### What was looked at

- The rails are presentation only (`ult_vfx_pkrail.inc`): at most 10 rails per cart and 4 carts, each rail a looping
  effect instance that its rail's break ends. A counter over the instance pool during the ride demo showed 0-3 live
  instances between carts. Nothing built up. `u->pkr` is freed with the effects layer at the match's end.
- No sim state grows: the cart and its rails are articles the sim frees when the ride ends.
- Sound: 412 voices started, none refused or stolen. The audio phase stays under 0.2 ms at p99.
- `getenv` in the effects layer (`envf` in `ult_vfx.c`, uncached, ~0.9 us a call on Windows) costs under 0.1 ms a frame
  at this effect count. It is left as it is.

### Result

Not reproduced on the Studio or the PC, with the branch's cart fix in place (the jump lock is 9 ticks, not 90). Before
that fix, a player could not jump out of the cart, so every cart rode off the stage. The ride run covers that case and
shows no growth either. The reporter's GPU (an NVIDIA card) is a vendor this study had no machine for. Several matches
in one process were not measured: a local quick match has no rematch loop, and the room bot's was not used. Going by
the code, nothing of the rails outlives the effects layer, which is rebuilt for each match. If the player can still
reproduce it, the next step is a `SM_STUTTER_CSV` and a log from their machine, with the build's version.

### Check

`tools_app_steve_rails` (ctest, `tools/test_app_steve_rails.py`, about 70 s, SKIPs without Ultimate's data) plays the
cart demo for 4200 ticks. It fails if fewer than 20 rails were laid, if the last fifth's median render time is over
1.5x + 1 ms of the first fifth's, or if resident memory grew by 64 MB or more.

## NET-WINLOAD: the PC's load that never finished, the select screen's stutter, portraits (2026-12-31)

The player's live room that evening: the Mac hosted, the PC joined (build 7d961d193, netplay 0x3C7). The PC's select
screen stuttered, and the PC never finished loading Ultimate Battlefield. It showed `importer 13 queued 2 running 309
done` for 200+ s with nothing moving.

### The load that never finished: two asset builds waiting on each other

- Each match-asset build ran as an importer job in its stage game's lock domain, then took the key's other games' locks
  in SmGame order (asset_key_lock). So the Ultimate-stage build for Ultimate Ness and Melee Falco held Ultimate and
  waited for Melee. The select screen's everyone-locked-in prefetch of the same fighters on Melee's default stage held
  Melee and waited for Ultimate. Those were the two "running" jobs. Neither could ever finish.
- Every Ultimate job queued behind them, the stage model included. Ness's motion files never came back from the ahead
  thread either (its sm_lock waited). The sound adapter's `take()` never got the lock. NET-SOAK's hold of the domain
  (the log line at 30 s) was a symptom, not the cause.
- Why the PC: an Ultimate model import finishing lets go of Ultimate. On Windows the releasing worker takes the next
  Ultimate job, the stage build, before the waiting Melee-stage build gets the lock.
- The fix: a build runs in the domain of the first game its key locks (`asset_key_first_game`). Its own lock is then
  first in the same order as the rest. `app_importer` runs both builds as the app now submits them (they finish one
  after the other). It also runs them in their stages' domains, as before, and they deadlock there.
- To see the next one: `importer_lock_report` lists each held domain's thread and running job, and each thread's wait
  and its length. A cycle is called a DEADLOCK. The loading watchdog's STILL WAITING line carries it. The first time two
  domains are taken in opposite orders the log says `LOCK ORDER INVERTED` (with a stack on macOS and Linux).
  `$SM_LOCK_ORDER=1` lists every order. A Mac headless quick match (ult ness vs melee falco on Ultimate Battlefield)
  showed the 5 then 2 order before the fix, and only 2 then 5 after.
- A load that can't finish no longer waits forever. After 120 s with no importer progress, or 5 s of a reported
  deadlock, LOADING logs `CAN'T FINISH` with what is missing and the locks. The match then starts without those models,
  programs and effect or sound adapters: they draw and play when they arrive. None of them is sim data, and the match's
  assets are never skipped. Checked with `$SM_LOAD_STUCK_MS=1` on the Mac: the line is logged, the match starts, and the
  models arrive during it.

### The select screen's stutter on the PC

I symbolized the player's hang samples against their own exe (`llvm-nm`, offsets from ImageBase).

- In the select screen, 2404 of about 2500 samples were `portrait_job_prepare` on the main thread. It read an Ultimate
  render cold through ultx, then deflated it into the cache. That gave 85 frames over 250 ms, the worst 1430 ms, every
  ~24 frames while hovering.
- It was that hot because the PC had no baked Smash 4 or Ultimate portraits (below), so every cell was built live.
- Changes:
  - `portrait_job_begin` (the adjustment and the cache's crops) stays on the main thread. `portrait_job_read_art` runs on
    the portrait worker, with the game's lock held, after yielding up to 1.5 s to that game's importer jobs.
  - The store (a cache write) moved to the worker as well.
  - Ultimate's `msg_name.msbt` and `ui_chara_db.prc` are extracted at start on a thread. The first costume label used
    to read them cold inside the select screen's tick (2 s).

Measured on the PC: two headless bots in one room (host `ultimate:ness`, joiner `melee:falco`, hovering for 1500 ticks,
then 1-3 matches). Both instances ran on the PC at once, each with its own import cache. Host and joiner are shown.

| run | CSS frames > 250 ms | worst CSS frame | models_frame > 250 ms | first Ultimate fighter model (ness c00) |
|---|---|---|---|---|
| release 7d961d193, cold caches (r0) | 5 / 7 | 2677 / 1905 ms | 25 / 14 | - |
| this branch, cold caches (r3) | 8 / 5 | 963 / 992 ms | 4 / 4 | - |
| release, warm caches (r5) | 2 / 3 | 1287 / 1495 ms | 2 / 8 | 24.5 s (queued 24.2 s, import 0.1 s) |
| this branch before the image priority, warm (r6) | 3 / 3 | 551 / 860 ms | 2 / 3 | 9.4 s (queued 8.0 s) |
| this branch, warm (r7) | 1 / 0 | 291 / 189 ms | 1 / 0 | 7.7 s (queued 7.1 s behind Greninja's cold import) |

- What is left in the cold runs' CSS frames is first-start work: pipeline builds in the first 60 ticks, and SSB64/Melee
  cell art written to the cache on the main thread (`models_cell_art`, `sm_cache_put`). Both are cold-cache only.
- The cold LOADING hitches are ultx reads on the main thread for Ultimate's effects (`ult_vfx_create`), its HUD
  (`hudgame_prepare`) and lua prewarm (`load_nro`). I didn't change these.

### The 3D model's wait

- In warm runs, the first Ultimate fighter hovered waited 24 s in the importer's queue for 0.1 s of import. It sat
  behind the grid's Ultimate art, all at IQ_PRIO_HOVER and first come first served, on one lock.
- Images now go one priority below a model of the same request (`image_prio`), still above the prefetched costumes.
- After that (r7), the first Ultimate model waits only for the one import already running. Here that was Greninja,
  hovered first and never imported into that cache, taking 7.4 s through ultx. Warm Ultimate fighters come in at a
  p50 of 1.1 s and 1.9 s from request to drawn (uploads included). Before (r5) they were 3.4 s and 2.0 s, with the
  24 s worst case.
- Still left:
  - A cold Ultimate fighter's import (3-7 s on the PC, all ultx extraction) can't be interrupted by a newer hover. A
    running job always finishes.
  - Batching a fighter's model files into one ultx run, as the motions' ahead fetch does, is the next step.

### Smash 4 and Ultimate portraits on the PC

- The player's PC had the games from flags (`--brawl-iso`, `--sm4sh-wua`, `--ult-arc`), with no library entries for
  them. gameprep's portraitbake child got `--library` only and logged `gamedata: Ultimate: not found`, exit 1, in 0 s,
  for Brawl, Smash 4 and Ultimate.
- Now gameprep passes each opened game's path by its flag. On the PC, portraitbake `--games ultimate` without the flag
  says "not found"; with it, it gets past the game's opening.
- The bakes themselves I couldn't run on the PC. Started over ssh (no desktop session), portraitbake exits with
  0xC0000374 as soon as it renders. The release build's does the same with SSB64, so it isn't this change. The player's
  interactive run baked SSB64 and Melee fine.
- The same SSB64 bake from a cold cache works on the Mac. Running Ultimate's grid bake in the PC's desktop session is
  still to do.

## WIN-CSSBACK: the PC's stutter from a match back to the select screen (2027-01-01)

The player's words after the 2027-01-01 morning room (Mac hosting, PC joining, release 5c6e76c95): "the main stutters i'm
still seeing on the pc happen in the transition from gameplay to the css screen, either the hex grid transition or the css
animation is laggy". The PC is a Radeon Pro Vega 48 (Vulkan) on a 5120x2880 display at 200% scaling. Its log's hang samples
were symbolized against the same exe (llvm-nm, offsets from ImageBase 0x140000000), as NET-WINLOAD did.

### What the player's log shows

The match ended through the pause menu's quit (no results screen). From its last frame to the select screen's intro:

- One 115 ms frame: the select screen's first. `select screen appearing: frame 1: view 89 ms`. The same log's first entry
  into the select screen had a 212 ms frame whose samples were all `flow_build` (the in transition's timeline: an RK2 flow
  over every lattice point, `sinf`-heavy).
- Then 25 frames of 29-57 ms, every one "the swap waited 20-28 ms" with 9-16 ms of CPU render: the GPU doing a second
  frame's work. Through the appearing, the paused match (stage, fighters, effects, bloom) was drawn again under the hexes
  every frame (main.c's ghost match), and the select screen over it.
- The rest of that select screen: hover model uploads ("asset work" 11-23 ms) and swap waits while gameprep's portraitbake
  child ran. 134 of the log's 149 select-screen hitches came while the child was baking (below, "Left").

Headless runs on the PC (single instance, `--bot-room`, the player's import cache copied to D:, `SM_GAMEPREP=0`,
`--window 2560x1440` or `5120x2880`, the player's settings.ini) found two more:

- The first results screen's first frame read data/victory/themes.toml on the main thread (`resmusic_load`): 58 ms and
  152 ms in two runs (5 samples in ReadFile), none when the file was in the OS's cache.
- The cursor's neighbours' full portraits (`bakedart_prefetch_full`) inflated from the cell cache, up to six in one frame:
  a 129 ms frame (samples in `bakecells_decode` / `inflate`). A prefetch had no budget: only a replaced picture did.

### Changes

- **The flow kept.** `flow_build` is a pure function of the grid's points, the characters' slots, the torus and the
  transition's parameters. It hashes them (`flow_key`) and keeps the timeline it built when they match. After a match the
  grid comes back the same (same window, same players), so the first frame has no build: 47 ms headless on the PC (89 ms
  in the player's window), 19 ms on the M5, now under 1 ms on both.
- **The paused match drawn once.** The ghost match's first frame draws the world into the screen's capture
  (`gfx_gpu_screen_capture_*`), keeps a window-sized copy and draws it. The later frames of the appearing draw the copy
  (`matchshot_freeze_*` in matchshot.c). The match is paused, so it's the same picture. Only a stage's clock-driven motion
  (clouds, water) holds still for the second it shows.
- **The results table read at start,** on a thread (`resm_start`; `resm_ready` joins it at the first results screen).
- **One prefetch a frame.** A prefetch's cell-cache take or composite happens only in a frame with no other bake work or
  upload (`s_quiet` in `cache_take` and `entry_progress`). The shown pictures keep their budgets.
- **The log.** Each appearing's first four frames carry the view's CPU split (`view 47 ms (flow 46)`). Its end logs
  `select screen appeared (over the match|results|menu): N frames in T ms, K over 25 ms, the worst W ms`.

### Numbers

The window is from the match's end (the results opening or the pause) to 240 ticks after the appearing's first frame.
Headless frames are unpaced, so a frame's time is its CPU or GPU cost. Over 25 ms, 50, 100 and 250 ms, and the worst frame:

| PC, 2560x1440 | frames > 25 / 50 / 100 / 250 ms | worst |
|---|---|---|
| results path, release (b0, B_r) | 5 / 2 / 0 / 0; 12 / 1 / 0 / 0 | 57, 51 ms (the first select-screen frame's flow: 47 ms) |
| results path, this branch before the table thread (v2r) | 3 / 1 / 1 / 0 | 168 ms (`resmusic_load`) |
| results path, this branch (A_r) | 10 / 0 / 0 / 0 | 40 ms (hover model uploads) |
| pause quit, Ultimate Samus's match, release (B_pu) | 12 / 0 / 0 / 0 | 37 ms |
| pause quit, Ultimate, this branch (A_pu) | 2 / 0 / 0 / 0 | 43 ms (a LOADING frame's audio; the appearing's own worst 29 ms, its first) |

The appearing alone (from its own log line, or the per-frame log of a dev build):

| appearing over | release's drawing | this branch |
|---|---|---|
| an Ultimate match, PC 2560x1440 | 37 frames, mean 22.8 ms, 11 over 25 ms | 156 frames, mean 5.6 ms, none over 25 ms |
| an Ultimate match, PC 5120x2880 | 18 frames, mean 43.8 ms, all over 25 ms | 77 frames, mean 10.8 ms, 1 over 25 ms (45 ms, the capture) |
| an SSB64 match, PC 5120x2880 | mean 13.0 ms | mean 12.3 ms |
| the results, PC 5120x2880 | 69 frames, mean 15.7 ms, 5 over 25 ms | (unchanged: its backdrop and list are still drawn each frame) |

For scale, the PC's select screen at rest is 5.7-6.4 ms a frame at 2560x1440 and 9-11.5 ms at 5120x2880; an Ultimate match
is 14.8 ms at 2560x1440 and 19.4 ms at 5120x2880. Without the select screen's background (a dev toggle, not kept), its rest
frame at 5120x2880 went from 11.5 to 9.1 ms.

Mac (M5 Max, headless 2560x1440), release vs this branch: pause quit with Ultimate, 1 frame over 25 ms (28 ms) vs none
(appearing 308 frames, worst 11 ms); results path, 1 (27 ms) vs none (worst 9.4 ms).

### Left

- **portraitbake beside the select screen.** The player's PC never finished Brawl's grid (181 cells without a bake). The
  child starts again each time the select screen comes back, and bakes on the same GPU the whole time. 134 of the 149
  select-screen hitches in the player's log came while it ran (47 s and 24 s). Over ssh the child can't render on the PC
  (0xC0000374, as NET-WINLOAD found), so I couldn't measure it. GATE-OFF is changing gameprep now. Pacing the child
  (a sleep between renders) or holding it for a few seconds after the select screen comes back is the next thing to try.
- **Hover model uploads.** `models_pump`'s budget is 3 ms but "at least one strip a frame". An Ultimate or Smash 4 model's
  strip takes 20-33 ms of "asset work" on the PC: the remaining 25-40 ms frames in the windows above.
- **The first entry's flow.** The key only helps a return. The first select screen of a run still builds the flow in one
  frame (212 ms in the player's log). Building it on a thread, with the transition's clock held until it's ready, would fix
  it.
- The results path still draws the victory screen's backdrop and list under the appearing every frame: 15.7 ms a frame at
  5120x2880 on the PC, within budget at 2560x1440.
- The player's window size isn't in the log. Its frames match 2560x1440 (the default 1280x720 points at 200%) plus the
  compositor.

## STAGE-PREWARM: a stage's first load and the 9.5-16 s queue waits (2027-01-01)

Details and every number in research/perf/stage_prewarm.md. In short:
- **Cause.** Ultimate's extraction cache ran ultx once for each file it lacked: 57 ms a run on the Mac, 657 ms on the PC (the
  archive's tables read from its hard disk each time). A cold stage is about 130 files, a fighter's motions about 350. Every run
  held Ultimate's lock, so the select screen's Ultimate imports queued the stage (9.5 s in the 0x3C7 log), and a cross-game
  MatchAssets build holding Melee's lock starved for Ultimate's (16.2 s). The 1.4 s LOADING "sim tick" was `match_ready` on the
  main thread (the status modules and the HUD reading through the same runs); the 705 ms was the effects adapter.
- **Changes.** ultx is kept running (up to three, scheme paths too); a job blocked on another game's lock holds that game's queue
  (`ImportQueue.waited`); the GAMES screen prepares Brawl's and Ultimate's stages in the background (`GP_STAGES`). No sim change.
- **PC, cold stage:** stage import 20.5 s -> 3.1 s, match start 24.7 s -> 6.7 s, LOADING frames over 100 ms 23 -> 4. Cross-game
  cold: MatchAssets 14.1 s -> 4.7 s, match start 32.9 s -> 7.6 s. Warm: 5.1 s and 4.2 s.
- **Left.** A wholly cold Ultimate match on a hard disk is still bound by its motion files (about 20 ms each); the first Melee or
  Smash 4 HUD uploads its model on the main thread (827 ms, 968 ms cold on the PC).
