# tools/ult: Ultimate scenario tools

Testing tools for Ultimate scenarios (python3 stdlib; headless; each prints a compact answer, `--full` for more). Use them
instead of grepping suite.sh / claims.toml / status_interpreter.md by hand and instead of throwaway comparison scripts.

- `ultinfo QUERY` first: scenario, fighter, claim / divergence id, status or word -> scenario head, suite.sh window lines
  (file:line), claims, divergences and status_interpreter.md sections (line ranges) in one call. `ultinfo --toc` / `ultidx`:
  section table.
- `ultfit SCENARIO [--also A,B] [--family REGEX]`: rebuild ultimatesim, run the scenario with the suite's own options, print
  pass/fail, differing fields (first tick, count), and the delta against your previous ultfit run. The iteration loop.
- `ultdiff SCENARIO [--open] [--around T] [--window W] [--fields a,b] [--player N]`: the same run plus a game|sim table around
  the first differing tick. `--open` drops the suite's windows (`--to-tick`, `--ignore-ticks`, ...) to show the first open
  divergence; `--around T --fields p0.vel.*,items.0.pos` inspects any tick without a search.
- Results equal `tools/suite.sh` (the tools call it with `SUITE_ONLY` and `SUITE_DIFFS=1`); scenario flags live in suite.sh.
- Keys are tracediff's: `p0.vel.sum`, `items.0.pos`, `p1.hitboxes.2.pos`, `events.0.damage`. Expected traces come from the
  trace folder (`SM_TRACES`).

## Tools

### ultdiff
`ultdiff SCENARIO [--player N] [--fields a,b,c] [--around TICK] [--window W] [--open] [--full] [--no-run] [-b BUILD]`
Runs tools/suite.sh for the one scenario (the report `.diff`, the window options `.diffx` and the sim trace `.jsonl` land
under a scratch folder). Prints the result line; the scenario's windows; the differing fields folded over players/records
(`p0.hitboxes.*.pos`), each with first tick, number of differing ticks and the game | sim values at the first; then a table
of ticks first-3 .. first+W with two lines per field (G game, S sim; `*` marks a difference beyond tracediff's tolerance): the
first differing keys, their siblings that differ, and the core state (state, frame, anim_frame, pos, vel.*, hitlag, hitstun,
percent, ground, kinetic type, hitbox count, items, hitbox positions) when they differ in the window. `--no-run` reuses the
last run. Exit 0 pass, 1 fail, 2 could not run.

### ultinfo
`ultinfo QUERY [--full]` / `ultinfo --toc`. QUERY: scenario name, fighter (`donkey`, `plizardon`: the kind in
data/fighters.toml), claim id or prefix (`ult.dk.cargo`), divergence id, or a word. Prints the scenario head, the suite.sh
lines that name it or whose case glob matches it, claims and divergences (id, status, file:line), the fighter's scenarios
(trace present / skipped by the suite), and the status_interpreter.md sections that mention it. The index is cached and
rebuilt when a source file changes.

### ultfit
`ultfit SCENARIO [--build-dir D] [--also A,B,C] [--family REGEX] [--table]`. Builds `ultimatesim` (silent unless it fails),
then the ultdiff summary, then `delta vs previous run: 393 differing, first tick 371 -> 0 [better]`. `--also` runs other
scenarios and prints PASS/FAIL each; `--family` runs a regex family and prints only failures and the summary line.

### edenwait
`edenwait DONEFILE [--timeout S]` blocks (default 580 s) until the file exists and is non-empty, prints its last 5 lines, exit
2 on timeout (repeat the call). `edenwait --lock` prints the age and owner of the shared Eden profile lock, or waits for it to
disappear. `edenwait --slots` lists the taken slot locks (probes/switch/NOTES.md "Slots").

### ultidx
`ultidx [--rebuild]`: one line per `## ` section of status_interpreter.md (line range, number, heading, scenarios it names)
and a last line noting duplicate or out-of-order section numbers.

### ultlc
`ultlc.py FILE.lc` prints the calls (with argument values) of a compiled Lua script such as an item's
`item/<name>/script/animcmd/body/game.lc`: every `sv_animcmd.ATTACK(...)` with damage, angle, kbg, fkb, bkb, size, offsets,
rehit, attribute, and the `frame(n)` between them. An item's hitboxes are in these files; lua2cpp_item.nro holds only its
status registrations.

### ultnrm
`ultnrm.py FIGHTER [--scripts dash,tilts,smash,air,air2,grab,grab2] [--solo MOVE,...] [--moves M,...] [--nojostle] [--strict] [--tag WORD] [--jabtaps N] [--smashhold N]`
writes `tests/ultimate/sp_<fighter>_nrm_<moves>.txt` (inputs only) for a normals / throws coverage run. It runs the sim for
every stand-off (a dash of k ticks, or the dash short of Fox and a slow walk) and keeps a hit only when the pair that hit
overlaps by 0.3 or more (hitbox sphere / capsule against the hurtbox capsule). A move that leaves Fox lying down or off the
stage ends its script, so most scripts hold one move. Moves: dashatk fsmash utilt dtilt jab usmash dsmash ftilt nair fair uair
dair bair grab_f grab_d grab_u grab_b. Prints each name with the `--ticks` to record with. `--nojostle` drops stand-offs where
the bodies push each other before the attack; `--strict` keeps a stand-off only when the hit's own record overlaps by 0.3 or
more and the record before is a clear miss.

### ultwin
`ultwin.py SCENARIO [--to-tick] [--fields PATTERN,...]` prints the `--ignore-ticks 'field:from-to'` options (or `--to-tick N`,
the record before the first difference) that cover the differences in the last run's tracediff report. A transcription, not an
explanation: every window it makes needs a divergence entry naming the cause.

### ultartfollow
`ultartfollow.py [FIGHTER ...] [--traces DIR] [--every N] [--min N]` reads the recorded traces' article rows and lists, per
article, how often it plays its owner's motion while visible and how often "visible" equals "its motion is the owner's". An
article near 100% that the sim does not make is a candidate motion-follow article (`ult_vfx_models.c` kFollow). Read the kind number, not the probe's kind name.

### fxsweep
`fxsweep.py run|diff|census|report|moves|frames [FIGHTER ...]`: the every-move effects sweep. One game boot per fighter runs
its whole move list (a window per move, both fighters re-placed and set to 0% before each), ours runs the same inputs; per
move the effect requests are diffed and our instances checked (resolved, drawn, ended), then grouped by cause. Data under
`$SM_CACHE_DIR/fxsweep/ultimate/`, resumable. How to run and what it checks: docs/porting/fx-sweep.md "Ultimate"; the latest
report: research/ultimate/fx_sweep.md.

### Place (where it lives)
A probe script line `place <tick> <port> <x> <y> <facing>` puts that fighter at the mark in that tick's frame, standing (the
probe: probes/switch/plugin/src/place.rs; `ultimatesim` applies the same line through `sim_place_fighter`), so a scenario can
start both sides from the same state. The router's place in a play session goes through `tools/emu_match.py --padrouter`.
Tests: `tools/test_emu_place.py --game ultimate` / `ultimate-specials`; notes: probes/switch/NOTES.md "Place".

### Self test
`tools/ult/selftest.sh` runs each tool once on a known scenario and checks the output sections.
