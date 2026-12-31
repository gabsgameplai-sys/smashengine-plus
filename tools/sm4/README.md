# tools/sm4: Smash 4 scenario tools

Testing tools for Smash 4 (sm4sh) scenarios (python3 stdlib; headless; no Cemu needed; each prints a compact answer, `--full`
for more). Use them instead of grepping suite.sh / claims.toml / docs by hand and instead of throwaway comparison scripts.

- `sminfo QUERY` first: scenario, fighter (`mario`, `koopag`), claim / divergence id or prefix (`sm4sh.msc.`) or a word ->
  scenario head, suite.sh lines (file:line), claims, divergences and the sections of docs/porting/sm4sh.md,
  research/sm4sh/status_log.md, docs/PORTING.md and DESIGN.md that mention it, in one call. `sminfo --toc`: the section table
  of sm4sh.md and status_log.md.
- `smfit SCENARIO [--also A,B] [--family REGEX]`: rebuild sm4shsim, run the scenario with the suite's own options, print
  pass/fail, differing fields (first tick, count), and the delta against your previous smfit run. The iteration loop.
- `smdiff SCENARIO [--open] [--around T] [--window W] [--fields a,b] [--player N]`: the same run plus a game|sim table around
  the first differing tick. `--open` drops the suite's windows to show the first open divergence; `--around T --fields
  p0.vel.energy0,items.0.pos` inspects any tick without a search.
- `smdiff SCENARIO --native GAME.sys`: native-call mode, the sim's `--msc-trace` against a probe systrace through
  `tools/sm4sh_msc_systrace_diff.py`.
- Results equal `tools/suite.sh` (the tools call it with `SUITE_ONLY` and `SUITE_DIFFS=1`); a scenario's whole trace is
  compared (hurtbox capsules included, listed per scenario in research/sm4sh/divergences.toml).
- Keys are tracediff's: `p0.vel.energy0`, `p0.x.sm4sh.motion`, `items.0.pos`, `p1.hurtboxes.3.a`, `events.0.damage`. Expected
  traces come from the trace folder (`SM_TRACES`). Environment: `SM4_BUILD` (default `<repo>/build`), `SM4_OUT` (run
  directory), `SM4_CACHE` / `SM4_STATE` (index and smfit state).
- Cemu is not involved: these tools only read stored traces. Recording new ones is probes/cemu's business (one Cemu at a time).

## Tools

### smdiff
`smdiff SCENARIO [--player N] [--fields a,b,c] [--around TICK] [--window W] [--open] [--raw] [--full] [--no-run] [-b BUILD]`
Runs tools/suite.sh for the one scenario (the tracediff report `.diff`, the options `.diffx` and the sim trace `.jsonl` land
under `SM4_OUT/sm4sh/`). Prints the result line; the scenario's windows; the differing fields folded over players/records
(`p0.hurtboxes.*.a`), each with first tick, number of differing ticks and the game | sim values at the first; then a table of
ticks first-3 .. first+W with two lines per field (G game, S sim; `*` marks a difference beyond tracediff's tolerance): the
first differing keys, their siblings that differ, and the core state (state, status, situation, motion, anim frame, pos, the
eight kinetic energies, hitlag, hitstun, percent, ground, hitbox count, items). Fields only one side records are not shown.
`--no-run` reuses the last run. Exit 0 pass, 1 fail, 2 could not run.

### smfit
`smfit SCENARIO [--build-dir D] [--also A,B,C] [--family REGEX] [--table]`. Builds `sm4shsim` (silent unless it fails), then
the smdiff summary, then `delta vs previous run: 24 differing, first tick 371 -> PASS [better]`. `--also` runs other
scenarios and prints PASS/FAIL each; `--family` runs a regex family and prints only failures and the summary line.

### sminfo
`sminfo QUERY [--full]` / `sminfo --toc`. A scenario query prints the head of tests/sm4sh/NAME.txt, the suite.sh lines that
name it or whose case glob matches it, and whether the expected trace exists. A fighter query (data/fighters.toml id or kind)
prints its status and specials level and the scenarios that run it. Every query prints claims and divergences (id, status,
file:line; ids `sm4sh.<fighter>.*` first for a fighter) and doc sections with a hit count. The index is cached and rebuilt
when a source file changes.

### smnrm
`smnrm FIGHTER [--scripts dash,tilts,smash,air,air2,grab,grab2] [--build D] [--jobs N] [--settle N] [--blind] [--nojostle] [--pummels N] [--foe F] [--moves a,b]`
(or `SM4_BUILD=D`). Writes inputs-only scenarios `tests/sm4sh/nrm_<fighter>_<script>.txt` (dash attack and forward smash; up /
down tilt and jab; up / down smash and forward tilt; neutral and forward air; up, down, back air; grab with forward / down
throw; up / back throw) for the Cemu probe: the fighter dashes to a stand-off, attacks an idle Fox and waits for both to stand
still. Each stand-off is sized in the sim (sm4shsim against a padded copy of the stored hits_jab trace), a move being kept
only when the sim's hit overlaps the hurtbox by 0.3 or more; a Fox that lies down ends a script and the rest of its moves get
a script of their own (`nrm_<fighter>_x_<move>`). Smashes and aerials use A with the stick (the probe cannot move the
C-stick); `--blind` gives a move the sim never lands a script anyway; `--settle` is the ticks a dash is simulated past its
release (100 for a slow brake); aerials are kept only when the jump never brings the fighter within 12 units of Fox. Prints
`name ticks moves` per script. Record with `python3 probes/cemu/run_probe.py --batch OUT --systrace auto tests/sm4sh/nrm_*.txt`
(one Cemu at a time) and compare with `smdiff` and `smsysdiff`. `tools/suite.sh` takes `SUITE_SPECS=1` to run the
recorded-specification nrm_* scenarios (normally skipped) too, for `smdiff --open`.

### smpummel
`smpummel FIGHTER`: from `tests/sm4sh/nrm_<fighter>_grab.txt` (smnrm's grab script) writes `nrm_<fighter>_pum1` (one pummel 14
ticks into the hold, then a forward throw), `_pumN` (A every 4 ticks for 120 ticks) and `_pumhold` (no input: the hold's
time-out). Record them like the other nrm scripts.

### smthrow
`smthrow gen|record|check [--fighters a,b] [--only RE] [--full] [-j N] [-b BUILD] [--json OUT]`: every fighter's four throws on
an idle Fox, one scenario each (`tests/sm4sh/throw_<fighter>_<f|b|u|d>.txt`: the dash to a stand-off of about 9, Z, the stick 14
ticks later; 40 for the grabs that reach CatchWait late, Samus's tether and the like; the stand-offs from the FX sweep's
calibration). `gen` writes the missing ones (`--force` rewrites); `record` runs the ones with no trace in `$SM_TRACES/sm4sh/`
through `run_probe.py --hidden --batch` (one Cemu); `check` runs sm4shsim on each recorded one and prints the census: per throw
the last launching hit (the throw's own or a shot it fires) against the game's: its direction, angle (2 degrees), speed (2 %),
damage, tick (1), the throw motion's rate (the weight's or 1), the thrower's motion and peak height by the release, and the
released fighter's place from the thrower (5: divergence sm4sh.grab.throw-release-place). The summary line counts the verdicts
and the place's error. `SM4_OUT_TMP` sets where the sim's traces go. The suite runs the same scenarios (`throw_*`, compared up
to 90 ticks past the throw's stick).

### smsysdiff
`smsysdiff GAME.sys SIM.sys --sim-trace SIM.jsonl [--fighter 0] [--status 0x152,...] [--max N]`: the native-call diff. Flags:
- `--ulp N`: float words within N ulp, or a zero against a float below 2^-20, are equal (the game's atan2 / cos).
- `--drop e:a,e:13` / `--ignore SYS:SEL[,..]`: leave natives out on both sides (hex as logged; `e:a` the command words).
- `--ordered`: a tick of the shared C code (pc 0) is compared as a set of calls unless this is given.
- `--no-handover`: by default both sides stop at the pre line of a common status (`sys 2` line 0 of a status below 0x152:
  the sim runs those in C).
- `--align`: per tick, an LCS alignment: calls only the game makes are counted apart, not differences.
- `--upto-change`: compare a tick's calls up to and including the first change_status, so the next status's init does not count.
- `--ftol 1`: result words that are the same f32 up to the low 12 bits.

Contexts are the code bases that run on the first tick with calls, so a match of two different fighters pairs them with the
sim's entities in order. Recordings: `tests/sm4sh/natives/*.txt`.

### smcmd
`smcmd sigs GAMEDIR NAME` / `smcmd tl GAMEDIR NAME [T0 T1]` / `smcmd fit GAMEDIR NAME... [--sp]`: the command words the game's
MSC reads each tick (sys 0xE selector 0xA, categories 0..3, and the changed flag 0x13) from a Cemu recording with `--systrace`,
against the sim's (the trace field `sm4sh.cmd`). `sigs` is the table of a pad sweep (each input line of the script with the
bits it set and how many ticks each stays on), `tl` a timeline, `fit` the per-bit differences over the ticks (`--sp`: Fox's
special statuses, the ones the sim runs from the bytecode). The sweeps are `tests/sm4sh/natives/cmd_*.txt`, written by
`tools/sm4/gen_s414_scripts.py`; record them with `python3 probes/cemu/run_probe.py --batch OUT --systrace auto
tests/sm4sh/natives/cmd_*.txt`.

### Self test
`tools/sm4/selftest.sh [BUILD]` runs each tool once on proj_laser_hit and movement_mario and checks the output sections; the
smsysdiff flags run on small synthetic call logs (no build needed).
