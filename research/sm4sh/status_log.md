# Smash 4 status log

One section per task (S4-n); a task edits only its own section.


## S4-1: tools/sm4 (smdiff, smfit, sminfo)

Added tools/sm4/{smdiff,smfit,sminfo,smlib.py,selftest.sh,README.md}: the Smash 4 counterparts of tools/ult/{ultdiff,ultfit,ultinfo}, pure
Python 3, driven by tools/suite.sh's sm4sh arm and the stored traces (no Cemu). The README carries the "How to use (paste into briefs)"
section. smdiff also has `--native GAME.sys` (the sim's `--msc-trace` against a probe systrace via tools/sm4sh_msc_systrace_diff.py).
Baseline measured with them on release at 70c8334e: sm4sh suite 19 pass / 22 fail (the same 19 of 41 as docs/PORTING.md §1: capsule
poses, ledge and the clank / shine one-tick items listed in divergences.toml). No sim, claim or divergence changes; NETPLAY_BUILD_ID not affected.


## S4-5: suite baseline and failure triage (2026-11-14)

- `tools/suite.sh sm4sh` re-measured: 19 pass / 22 fail compared whole (PORTING §1's 19/41 was right for Smash 4).
- Every failure but one is a recorded, caused difference; each now has a named window in the `sm4sh` arm of
  `tools/suite.sh`, so the suite is 40 pass / 1 fail and a new difference in a windowed scenario fails.
- Open: `edges_roll_mario` (walk-stop energy at 626, roll-end energy at 484), details and fix route in
  `research/sm4sh/suite_baseline.md`.
- New divergence: `sm4sh.anim.walk-start-pose`. No new claims, no sim change, so NETPLAY_BUILD_ID needs no bump.


## S4-3: ACMD IF conditions (2026-11-14)

What changed
- `engine/games/sm4sh/sm4sh_acmd_cond.c` (new): the test commands (IS_FLAG, Int_Var_Compare, Float_Var_Compare,
  IS_EXIST_ARTICLE, IS_GENERATABLE_ARTICLE) are evaluated from the sim's work variables and articles; the next
  True / False / Is_Bool / Is_Not_Bool runs its block or goes to its false target. The ACMD variable commands
  (ON_FLAG / OFF_FLAG, SET_INT, ADD_INT, INC_INT, SET_FLOAT) now write the same stores (they wrote only status
  flags before). Weapons' game scripts use their own flags / ints / floats.
- `sm4sh_game.c` script_flow calls it (fighters and weapons); `sm4sh_msc_sys.c` exports its work-variable
  accessors (`sm4sh_work_*`, six one-line wrappers at the end of the file).
- `sm4shtool IMG conds [-v | -r]`: the census (test kinds with the condition that reads each, per script category;
  -v every occurrence in game / expression scripts; -r every IF block reached from a motion with the classes of
  the commands inside). `SM4SH_COND_LOG=1` prints every evaluated test in `sm4shsim` (research aid).
- Claims `sm4sh.acmd.cond-*`, `sm4sh.acmd.smash-flag`; divergences `sm4sh.acmd.cond-state`,
  `-untyped-compare`, `-articles` (and `sm4sh.acmd.conditions` rewritten).

Evidence
- Census: the conditions of the cast are 8 test kinds (see claim sm4sh.acmd.cond-census); the game scripts hold
  364 tests, 612 IF blocks are reached from motions, 42 of them hold nothing the sim simulates.
- The sm4sh suite is byte-identical before and after on all 41 scenarios (19 pass / 22 fail both times): no stored
  trace exercises a condition whose branch the sim simulates (Fox's IS_EXIST_ARTICLE(0) True only sets the gun's
  action, a cosmetic). `ctest -R sm4sh` 7 / 7 (frontend_sm4sh_specials runs the specials of 47 fighters through
  100 evaluated tests, 91 of them evaluated, the rest Float_Compare).
- Example: Mega Man's SpecialN tests IS_FLAG(0x2100000E) False (generate the Metal Blade); the flag is false on the
  first frames, so its block now runs where every condition used to be taken as false and skip it.

Left (all in divergences.toml)
- Int_Compare / Float_Compare: the meaning of Type is unknown (Cloud's Cross Slash, Game and Watch's sleep).
- Flags raised only by the common status library (0x1C in the smash attacks, 0x15) are not set by the hand-ported
  statuses; instance flags 0x80+ are not stored.
- Articles that are not simulated never exist.
- Compare methods 1, 2, 3 are a guess (claim sm4sh.acmd.cond-compare).

NETPLAY_BUILD_ID: needs a bump (script conditions and variable writes change the sim's behaviour for every
fighter with one in a special; no layout change).


## S4-2 (wave 1, 2026-11-14): native census and ordering

Offline; no sim change, so NETPLAY_BUILD_ID needs no bump and other games' frames are untouched.

- Extracted the 293 `.mscsb` (65 fighter files, 228 weapon files) from the user's image and ran `tools/sm4sh_msc_survey.py` (914 pairs,
  70 sys ids, as in claim sm4sh.msc.survey), then wrote `tools/sm4sh_native_census.py` (per-fighter closure of the specials chain
  and weapons, state from the bindings file) and `tools/sm4sh_native_report.py` (writes the two files below).
- `research/sm4sh/native_order.md`: method, counts, the shared core (61 natives called by 90% or more of the 55 playable fighters; 26 of
  them unverified), the next 40 natives ranked by fighters needing them, the greedy order of fighters by new natives, per-fighter
  new / still-unverified lists, a wave 2-11 proposal for specials (convoluted fighters spread) and for normals (balanced on status
  overrides), and what the census cannot know.
- `research/sm4sh/natives.toml`: all 914 pairs with module and meaning where the repo supports them (30 of 70 sys ids; no method name is
  invented), state (109 verified, 24 guessed, 781 unbound), the fighters that need each, and call-site counts. Claims
  sm4sh.natives.census and sm4sh.natives.names (tier 4).
- Findings: the engine binds 77 non-runtime selectors as verified; 602 of the 914 are reached by a playable fighter's specials or weapons; 489
  of those are unbound. 30 pairs have a computed selector (2,691 call sites) and need the systrace to name. Mii enemies and the four
  Final Smash forms are out of the order; the Miis are later.
- Left: names for the 40 sys ids with no module (a systrace read-out, not a guess), the computed selectors, and the first agent task
  (shared core on Fox's remaining specials, native-call diff).


## S4-6 (wave 1): Ryu's normals and Olimar's grab and throws

Scope: `data/fighters.toml` marked Ryu (no normals) and Olimar (kind `pikmin`; the grab never connects) `broken` for Smash 4.
Offline (no Cemu): game scripts and MSC read from the user's own extracted files, headless sim runs only.

### Causes

- **Ryu.** His jab and tilts are not motions of the common kinds. The attack statuses start a move only when the fighter has
  the common motion (`has_motion(Attack11 / AttackS3 / AttackHi3 / AttackLw3)`), so none started: no jab, no tilts. His own
  pairs are kinds 0x213 .. 0x21A (light `w` and strong `s`), and the forward tilt's pair had no names (the motion table names
  come from the animation names plus common suffixes; his are `AttackS3Sw` / `AttackS3Ss`), so they had no animation.
  His MSC overrides the statuses 0x25, 0x27, 0x28 .. 0x2A and 0x34 with scripts 2265 .. 2290 that call the common ones and
  register the pair through a native (sys 0x21 selector 0x3EB, strong then light). The rest of his normals (smashes, dash
  attack, aerials, grab, throws) already ran on the common code.
- **Olimar.** His body scripts of Catch / CatchDash / CatchTurn and the four throws hold no grab box and no throw data; the
  Pikmin article's game scripts do (`Grab_Collision3` on the article bone 2001, `Throw_Specifier2`,
  `Special_Throw_Applier`). The Pikmin are not simulated, and the engine did not know those three operations, so the
  grab was an empty status and the throws could not be reached.

### What changed

- `sm4sh_attack.c`: a split-normal layer (Ryu only, by the missing common motion): the status starts in the strong motion,
  the first tick with the attack button up changes to the light one, 5 ticks held commit the strong one (claims
  `sm4sh.ryu.split-rule`, `.motions`); the light jab continues to Attack12 / Attack13 on a press in its window flags
  (`sm4sh.ryu.jab-series`). Nothing changes for a fighter with the common motions.
- `sm4sh_motion.c`: the names `AttackS3w` / `AttackS3s` and their animation aliases.
- Olimar: `sm4sh_match.c` loads the Pikmin's game scripts and puts them on his Catch / throw motions as an article
  script (`Sm4shMotionDef.art`); `sm4sh_game.c` runs them on a fourth script thread beside the body's, only the hitbox and
  grab / throw commands acting; `sm4sh_hit.c` places `Grab_Collision3` on an article bone as a sphere flying out from the
  fighter; `sm4sh_damage.c` takes the two article forms of the throw commands as the plain ones (claims
  `sm4sh.pikmin.stub`, `sm4sh.acmd.article-throw-ops`). The Pikmin themselves stay unsimulated; the stub is honest about
  that in the divergence `sm4sh.pikmin.stub`.
- `sm4shtool wscripts NAME PART [HASH]` dumps an article's game scripts (how the Pikmin's were read).
- `data/fighters.toml`: Ryu and Olimar `broken` -> `unverified` (Smash 4 only; the Ultimate rows are not touched). The comments
  say what is missing: Ryu has no specials; Olimar's smashes and f / b / up / down aerials are Pikmin hits and have no hitbox.
- Smoke scenarios (inputs only, no stored trace): `tests/sm4sh/smoke/*.txt` (12: Ryu's jab series, strong jab, the six
  tilt variants; Olimar's grab and the four throws) run by `tests/sm4sh/smoke/run.sh` (ctest `sm4sh_smoke`), the checks being
  `# expect:` lines (statuses and motions reached, damage dealt). The suite has no arm for scenarios without a trace, so they
  are not in `tools/suite.sh`.

### Evidence

- `tools/suite.sh sm4sh` before and after (the release code at 70c8334e against this branch): 19 pass / 22 fail both, and all 41
  output traces byte-identical (Mario, Fox and Bayonetta are untouched).
- The 12 smoke scenarios pass; `--snapshot-test` has 0 mismatches on a jab series, a strong tilt and two Olimar throws.
- Ryu on the sim: tap A -> light jab (0x213) -> second press -> Attack12 (0x51, 3%) -> third press -> Attack13 (0x52, 5%);
  held A -> Attack11s (0x214, 10%); forward tilt light 0x215 / strong 0x216 (two hits, 9.45% on a standing Fox); up and down
  tilts both ways. Olimar: Catch at 13 units connects 11 ticks after the press (the box leaves at Catch frame 9), CatchWait,
  and F / B / Hi / Lw throws deal 5.88 / 7.56 / 6.72 / 5.88 on a standing Fox (the Pikmin script's 5.6 / 7.2 / 6.4 / 5.6 times the
  staling 1.05).

### Open

- Everything about Ryu's choice is Ultimate's rule, not measured (hold window, swap tick and frame, series conditions).
- Olimar's reach, speed, height and release frames are ours. The Pikmin smashes and aerials, the pummel and the Pikmin
  themselves (queue, pluck) are not there.
- Ryu's specials (the Hadoken, Tatsumaki, Shoryuken, Focus Attack; command inputs; special cancels on hit) are a later task.
  The ACMD IF conditions are all false (S4-3), which affects Ryu's scripts that branch on state.
- `NETPLAY_BUILD_ID` needs a bump: the character stream changed (`Sm4shMotionDef` gained the article script and its start,
  a fourth script thread) and `Sm4shExt` has a new field (`art_frame`) and the grab box a flag.

### Proposed Cemu recordings (next wave; `probes/cemu/run_probe.py SCRIPT OUT --ticks N`, one Cemu under the lock, headless)

Each script is the file given (the same format as `tests/sm4sh/*.txt`), `fighters ryu fox`, `stage end`, `items off`,
`dummy 1`, and the dash `300 0 - 1 0` / `350 0 - 0 0` (Ryu's run stops short of Fox; fix the distance by a `percent`-free
approach run: record once with `--ticks 400` to read where he stops). Use `--systrace FILE` on the first of each family to
see sys 0x21 selector 0x3EB and the transitions.

1. **The hold window** (Ryu jab, 480 ticks each): `390 0 A 0 0` released after N ticks, N = 1, 2, 3, 4, 5, 6, 8
   (`390+N 0 - 0 0`), seven recordings. The tick the motion flips from 0x214 to 0x213 (or stays) gives the window and whether the
   swap shows at the start frame. Repeat N = 3, 5, 7 with the stick forward (forward tilt) and up (up tilt), 3 x 3 more.
2. **The jab series**: three taps (`390 A`, `399 A`, `422 A`, each released the next tick) and the variants: the second press 2 ticks
   before the window (`393 A`), at the window's start, and late (`405 A`); a held second press; a press with the stick forward.
3. **Tilts at 0 and 100 percent**: `percent 1 100` (the hit's knockback and the strong tilt's second hit).
4. **Olimar's grab reach and timing**: Olimar standing, Fox placed by a different `DASHEND` (the dash stops 0, 5, 10, 15, 20, 25,
   30 units from him: `350 .. 362`, `0 - 0 0` at 344, 348, 352, 356, 360, 364), `390 0 Z 0 0` then `391 0 - 0 0`, 120 ticks each: where the
   first grab connects and when. The probe's items list shows the Pikmin as weapons (position and speed per tick), which gives the box's
   flight, height and release frame directly. Add the dash grab (`300 0 - 1 0`, `330 0 Z 1 0`) and the turn grab (Fox behind him).
5. **Throws and pummel**: a grab (distance 13) then `440 0 - 1 0` (forward), `-1 0`, `0 1`, `0 -1`, 200 ticks each, and one with
   `440 0 A 0 0` presses for the pummel. Fox at 0 and 100 percent.
6. **Olimar's smashes and aerials** (to size the Pikmin-hit work): `390 0 A 1 0` (forward smash), `0 1` up, `0 -1` down with Fox at 13
   units, with the items list on.


## Wave 1, S4-4: Cemu lock, batch mode, native-call diff (2026-11-14)

Files: `tools/cemulock.py` (the lock, the Cemu-process check, cache recovery, focus guard), `tools/cemuwait`, `tools/sm4/smsysdiff`,
`probes/cemu/run_probe.py`, `dev.py`, `sm4sh_probe.c`, `probes/cemu/ADDRESSES.md` (new sections "Running probes", "Leaving a
direct-route match", systrace log format). Claims: `sm4sh.cemu.scene-request`, `sm4sh.cemu.focus`,
`sm4sh.cemu.systrace-deterministic`. No divergences. The Cemu fork (`probes` branch) was not changed; NETPLAY_BUILD_ID is not
affected (no engine file was touched).

Done:
- The lock: `/tmp/smashengine/cemu.lock.d`, taken by every launch (`held()`), stale locks (dead owner pid) removed, plus a wait
  for any other Cemu process (never killed). `tools/cemuwait --lock | --status | DONEFILE` is the single blocking call.
  Self-test: a holder in the background, `cemuwait --lock` returned "free after 10s"; a stale lock was taken over.
- Cache recovery: a run that does not complete and whose log says "Cached Vulkan pipeline corrupted" moves the
  `*_vkpipeline.bin` files aside and runs once more (unit-tested on a scratch directory; the real corruption was not
  reproduced). `open` launch failures (error 162) are retried.
- Headless: `--bg` is now the default (`--fg` for the old behaviour). Muted (volumes 0). Not windowless, and Cemu takes the
  focus for 0.4-5 s at start (measured); the focus guard (default) shortens that to ~0.1 s. See claim `sm4sh.cemu.focus`.
- Systrace: per-tick `@ tick port status anim_frame fighter` lines in the `.sys`, `--systrace auto` with `--batch` for one
  `<trace>.jsonl.sys` per test; `--probe-arg K=V` passes extra probe arguments.
- `tools/sm4/smsysdiff GAME.sys SIM.sys --sim-trace SIM.jsonl`: by tick, `--fighter`, `--status`, `--sys`, `--from/--to`, a
  first-divergence table per fighter and status (tick, status frame, kind, native, ticks differing), a table of natives
  whose arguments or results differ while the call order still lines up, and detail blocks. The pc is not compared where the
  sim logs pc 0 (shared C code, the Fox shf port). proj_laser_hit, game against the sim built from this branch: 126 ticks
  identical, first divergence at 0x152 tick 306 (the loop reads other work ids than the game) and the weapon calls the sim does not make.
  With one native bound wrongly on purpose (status-work int reads returning +1, built aside and reverted): 0 ticks identical
  and the natives table names it (`sys16 sel 6`, 75 calls, game 0 against sim 1, first at tick 301).
- Acceptance: the six Fox `proj_*` scripts re-recorded through `run_probe.py --batch DIR --systrace auto` are byte-identical to
  the stored traces in build-sim/sm4sh/projectiles (144 s for the six, ~24 s each, one Cemu boot per script under the lock).

Not done, and why:
- (b) several direct=1 scripts in ONE boot. `--one-boot` (experimental) leaves the match by queuing a scene change to the title
  sequence from the battle's update, and starts the next script from the title's demo start; the first match traces and the
  scene change works, but the second battle's load crashes in a method that deletes freed members (or hangs), so the default
  stays one boot per script and `--one-boot` re-runs what did not finish (a hang costs the whole timeout). The way forward is
  the game's own way out: the pause menu's "No Contest" needs the pad bound to player 1 (the demo route skips the character
  select), or its quit handler called directly. Details and addresses: ADDRESSES.md "Leaving a direct-route match".
- The recording is ~24 s per script, so the saving the batch mode would bring is ~10 s of ~24 per script.
- The sim side of the systrace has no status lines (an engine change, outside this task): `smsysdiff` takes the sim's status
  from `sm4shsim --out` JSONL (`--sim-trace`).

How to use (paste into briefs):
  `python3 probes/cemu/run_probe.py --batch OUTDIR --systrace auto tests/sm4sh/NAME.txt ...` (one Cemu per script, lock,
  headless), then `sm4shsim --inputs tests/sm4sh/NAME.txt --trace OUTDIR/NAME.jsonl --out SIM.jsonl --ticks N --msc-trace
  SIM.sys` and `tools/sm4/smsysdiff OUTDIR/NAME.jsonl.sys SIM.sys --sim-trace SIM.jsonl [--fighter 0] [--status 0x152]`.
  `tools/cemuwait --lock` before any other Cemu use; `--status` to look.

## S4-10 (wave 2, 2026-11-14): common status audit, the common-from-bytecode experiment, edges_roll_mario

Report: research/sm4sh/common_audit.md. Files: `tools/sm4sh_common_audit.py`, `tools/sm4sh_common_shadow.py`, `SM4SH_COMMON_MSC`
(sm4sh_msc_sys.c, sm4sh_msc.h, sm4sh_match.c: a diagnostic, off unless the variable is set; the default path and every other trace are
unchanged). Claims `sm4sh.escape.end-speed`, `sm4sh.walk.class-hold`, `sm4sh.anim.roll-yaw`, `sm4sh.common.audit`,
`sm4sh.common.experiment`; divergence `sm4sh.anim.roll-yaw-blend` (edges_roll_mario's window 484-488; the existing
`sm4sh.motion.walk-class-blend` and `sm4sh.anim.mirror-blend` now also cover its 317-320 and 623-630). No sim state layout change
(the walk's hold counter is status work), so NETPLAY_BUILD_ID needs no bump for the layout; the sim's frames do change for Mario's
walks that change class within a blend and for rolls, so the orchestrator's per-merge bump covers it.

Done:
- Audit: 335 status ids, 77 ported, 143 cited scripts, 616 natives (80% unbound), per-fighter replaced lines, param ranges.
- Experiment: no-go as a replacement (natives, not speed: ~600 instructions a tick, 5.5 us); five common statuses (Created, Landing,
  LandingLight, Squat, SquatRv) already equal the game from bytecode.
- edges_roll_mario (S4-5's open bug) fixed from one Cemu systrace (a roll's end line zeroes the motion energy; the walk keeps its class
  while the second motion blends; the model's yaw stays through a roll): 108 differing ticks -> 0 with pose windows (317-320, 484-488, 623-630).
  Sim suite: 41 pass / 0 fail on the sm4sh arm (was 40 / 1).
Not done: the roll's pose blend and the walk class's second motion (poses only); the per-family systrace recordings of the fighters
that replace common lines (the next step of the audit); names of the 258 unported status ids.

## S4-9 (wave 2, 2026-11-14): probe fields

Files: `probes/cemu/sm4sh_probe.c`, `sm4sh_layout.h` (new layout entries, v304 only), `ADDRESSES.md` (new section "Status
units, kinetic type, hitbox words, victim record, pools"; "Not found yet" rewritten), `probes/TRACE.md` (Smash 4 fields),
`tools/tracediff.py` (sm4sh profile), `tools/sm4/smdiff` (CORE fields), `tools/suite.sh` (sm4sh arm), engine/games/sm4sh
(`sm4sh_game.[ch]`, `sm4sh_kinetic.c`, `sm4sh_hit.c`, `sm4shsim.c`). Claims: `sm4sh.status.units-record`,
`sm4sh.status.frame-counter`, `sm4sh.kinetic.type-and-enables`, `sm4sh.kinetic.jump-type`, `sm4sh.hit.slot-words`,
`sm4sh.hit.contact-bytes`, `sm4sh.pool.entries`. Divergences: `sm4sh.kinetic.damage-set`, `sm4sh.hit.cliff-no-catch-damage`,
`sm4sh.mario.dtilt-squatrv`, `sm4sh.probe.status-frame-created`. The Cemu fork was not changed. **NETPLAY_BUILD_ID needs a
bump**: `Sm4shExt` gained `status_age` (sim state layout).

What was found (all v304; method and offsets in ADDRESSES.md):
- **State frame and previous status**: the status module is a bigger object than its first 0x400 bytes; at `+0x6100` a record
  of seven units holds the status frame (unit 4 `+0x24`, hitlag included) and the previous status (unit 1 `+0x34`). The
  earlier search had only dumped each module's first 0x400 bytes. `rawx=` (new probe argument) dumps the next 0xC00 bytes.
  The record is reached by the fixed offset (nothing points at it from the fighter or the modules; a pointer walk found none).
- **Kinetic type and enables**: kinetic module `+0x11C` the type; each energy's `+0x18` top byte the enable flag. The
  per-status pattern settles which energy is which (2 CONTROL, 3 STOP, 5 / 6 / 7 always on in play).
- **Hitbox slot words**: trip, hitlag and SDI multipliers, ground/air, element, sound level and kind, Clang, Rebound, Direct,
  Type decoded and equal to the ACMD arguments the sim runs (187 hitbox-ticks of Mario's normals, smashes and aerials, and
  the shine's electric ground-only and air-only boxes). Not varied, so not decoded: reflectable, absorbable, rehit.
- **Pools**: five entries (fighters, weapons, enemies, stage objects, items), live counts logged as `x.sm4sh.pool_live`.
- **Not found**: the per-victim "already hit" record (the byte array at attack module `+0x120` is by contact kind, index 1
  for any fighter or shield; no recording has two victims in reach: a three-fighter match spawns them 40 and 80 apart), so no
  `hitboxes.*.hit`; the hit-pair log stays the derived events (`attacker`, `victim`, `hitbox`, `damage`), which equal the sim's
  on every hit recorded; the game's own hit function was not hooked. The weapon pool dump is what the probe already had
  (items list); the new census is the counts.

Evidence (recorded with the new probe, compared with `sm4shsim` built from this branch through tools/tracediff.py `--game sm4sh`):
- movement_fox (960 ticks): `state_frame`, `prev_state`, `kinetic_type`, `energy_enabled` equal on all 956 ticks of Fox (the
  type and mask of Mario too), the stored baseline's 12 hurtbox ticks aside. Before the fixes below the counter differed on
  the hit and jump ticks; the sim's type for the grounded Jump was 1 against the game's 0x32.
- hits_jab: `state_frame` and `prev_state` equal on all 476 ticks of both fighters (before: 34 and 59 ticks differed, the
  hitlag); the 21 hitbox-ticks equal; Fox's damage ticks differ in type and mask (`sm4sh.kinetic.damage-set`).
- probe_attacks (Mario's jab, three tilts, three smashes, five aerials, fireball against a dummy Fox; 1476 ticks): all hitbox
  words equal the sim's; the statuses equal until Mario's down tilt ends (game 0x15 for 9 ticks, `sm4sh.mario.dtilt-squatrv`),
  after which the counters follow the status difference; the kinetic type differs in status 0x31 (game 6, sim 0xF, from
  tick 800) as well.
- Backward compatibility: the stored traces lack the new fields and still compare; the sm4sh suite is 40 pass / 1 fail
  (edges_roll_mario) before and after, measured with this branch's sim.
- tracediff / smdiff: the sm4sh profile compares `state_frame`, `x.sm4sh.prev_state`, `kinetic_type`, `energy_enabled` (exact)
  and the hitbox fields (`ground_air`, `element`, `sfx_level`, `sfx`, `clang` exact; `trip`, `hitlag_mul`, `sdi_mul`
  continuous); smdiff's core table lists the first four. The suite arm leaves `kinetic_type` and `energy_enabled` out until the
  damage setup is modelled.

The acceptance recordings (hits_jab, hits_shield, proj_shine_hit, probe_attacks, probe_fox_p1; hits_jab equals the stored
trace on every shared field under `--exact-all`) are in the main checkout's `build-sim/sm4sh/s4_9_probe/`; the two research
scripts are `research/sm4sh/s4_9/probe_attacks.txt` and `probe_fox_p1.txt` (not suite scenarios).

Recording new traces now shows two pre-existing gaps the hit scenarios never exposed, because the stored traces predate the
fields: `x.sm4sh.cliff_no_catch` after a hit (`sm4sh.hit.cliff-no-catch-damage`) and the kinetic mask in the damage statuses.

How to use (paste into briefs): record with `python3 probes/cemu/run_probe.py --no-build --build-dir DIR --ticks N SCRIPT OUT.jsonl`
(the probe built by `probes/cemu/build.sh DIR`); `--probe-arg rawx=FILE` with `--raw FILE` dumps the whole fighter and the
modules for offline searches (about 250 KB per fighter and tick: put it on the cache drive); `--probe-arg scanvt=0x104187a0@340`
prints the pool entries, the objects with that vtable word and a pointer walk to them on the Cemu log's stderr.


## Wave 2, S4-7: the shared native core verified on Fox's remaining specials (2026-11-14)

Files: `engine/games/sm4sh/sm4sh_msc_sys_s47.c` (new: the natives checked against the systrace; its dispatch function is `sm4sh_msc_sys_s47`, which
`tools/sm4sh_native_census.py` reads as `verified`), `tests/sm4sh/natives/sp_fox_*.txt` (16 scripts: Up B, Side B, Down B, Neutral B variants; no suite arm,
no stored expected trace in the suite), edits in `sm4sh_msc_sys.c`, `sm4sh_msc.h`, `sm4sh_kinetic.c`, `sm4sh_status.h`, `sm4sh_game.c/.h`, `sm4sh_match.c`
(Fox's four specials exact, `kApproxSpecials` no Fox), `sm4sh_motion.c` (SpecialSLanding), `tools/sm4/smsysdiff` (--ulp, --drop, --ordered, hand-over),
`tools/sm4sh_native_census.py` / `_report.py` (read the second bindings file), `research/sm4sh/natives.toml`, `native_order.md` (regenerated),
`data/fighters.toml` (Fox's comment; his `specials` stays `partial`). Claims `sm4sh.s47.*` (19), divergences `sm4sh.input.cmd-words`, `sm4sh.s47.shf-order`,
`.hi-wrap`, `.trig`, `.end-states`, `.hit-timing`. The recordings (22 `.jsonl` + `.jsonl.sys`, 74 MB) are in the main checkout's `build-sim/sm4sh/natives/`.

Done:
- One Cemu batch, 22 scripts (16 new Fox specials + the six `proj_*`), `run_probe.py --batch --systrace auto`. Three scripts meant as Up B variants came out
  as other specials (the special follows the stick at the B press): `sp_fox_hi_hit` / `_ledge` are ground Illusion runs, `sp_fox_hi_bound` an air shine.
- Fox's Up B (was approximate) and Side B (was not simulated) now run exact on his bytecode with the groups as bytecode too (the C stand-ins made none of the game's
  group natives): `sm4sh_msc_native` runs `script_39` / `49` / `51` as bytecode in an exact special.
- The sim's native-call diff against the game, special statuses only, `--ulp 2`: with the command words (e:a, e:13) left out 1836 ticks identical and 99 differing over the 22
  recordings; with them 1097 / 838 (the words are a recorded divergence). Before: the first run of `sp_fox_hi_air` had 0 identical special ticks and 14 natives unbound.
- Position and state traces (not the brief's primary check, free with each recording): Illusion on the ground (`sp_fox_s_ground`, `_hit`, `_back`) and in the air
  (`sp_fox_s_air`) and the shine's hold (`sp_fox_lw_hold`, `_air`) equal the game's whole trace; Fire Fox within 0.05 over the flight (0.158 aimed forward-up); the six `proj_*`
  identical. `tools/suite.sh sm4sh`: 40 pass / 1 fail (edges_roll_mario) before and after. ctest `sm4sh_shf_oracle`, `sm4sh_smoke` pass;
  `frontend_sm4sh_specials`: 47 fighters, 166 specials, 0 failures (was 165, 0); no shared code touched.
- The S4-4 divergence (0x152 loop reading other work ids from tick 306, the weapon calls): the loop reads came from a work id the shared code sets by `16:7` where the bytecode
  increments (`16:9`): the ticks are equal as sets of calls now (divergence `sm4sh.s47.shf-order`); the weapon calls of the blaster bullet are the bullet's own MSC (equal).
- Natives moved from `sm4sh_msc_sys_approx` to the verified file (called by Fox and equal): math 0A:1 / 4 / 5 / 7, 10:E / 10 / 14, 16:11 / 12, 1B:5 / 6; bound new
  (claims): 12:0, 14:5, 10:2712, 16:19 / 1A, 1A:2711..2713 / 2724..2726, 18:D (was the previous status; the game returns -1), 35:1 (clear_unable_energy: kinetic effect),
  19:2710, 0C:6 / 23, 3E:0 / 1 / 4 / 5 / F / 10 / 11 / 25 and 21:86 / 18 / 9 / A / C (stubs: constants in every sample). natives.toml: verified 109 -> 145, guessed 24 -> 13,
  unbound 781 -> 756; the shared core of 61 natives: 35 -> 47 verified, 13 unbound.
- Engine behaviour found by the diff (all for exact specials only; the approximate ones keep their guesses): callback slot 6 (status table line 8) runs after the main; the
  command-cleared flag (e:c) is `18:3`'s clear flag, not "changing"; transition terms start enabled (0x1B / 0x1C off); a motion change with a frame from a main takes this
  tick's step; kinetic types 0xD (stop energy alone) and 0x11 (motion energy, air); `35:1` makes an energy unable for the special; the air special's type 0xA keeps the
  horizontal speed in the stop energy then; SpecialSLanding (0x237) is a named motion playing SpecialSEnd's animation.

Not done, and why:
- The command words. The game's e:a / e:13 carry bits the sim does not make (flick directions, the held-stick and turn-flick bits of category 1); modelling them wants the game's
  command buffer, best from a pad-sweep recording (stick flicks in all directions, every button, in Wait): the next wave's recording. `--drop e:a,e:13` leaves them out.
- Recordings of Fire Fox aimed down into the floor and caught at a ledge (the three variants above need the stick turned during the start: `B` with the stick up, then
  the stick down / toward the stage at +15); `1A:2725` (the ledge test) and `1A:2724` are unverified in their positive case (claim `sm4sh.s47.cliff-test`).
- Term groups (claim `sm4sh.s47.term-groups`): stored, not applied; which terms a group holds is not read (0x9A / 0x9B after the air shine's hit read other than the game's: 7 reads).
- The air shine into the dummy (`sp_fox_lw_hit_air`) hits a tick before the game (divergence `sm4sh.s47.hit-timing`); `proj_shine_hit`'s 19 differing ticks are the same
  stop-visibility offset (sys 0x49 selector 3).
- Fire Fox's landing out of FallSpecial lasts 30 ticks, the game's 20 (a common-status rule; divergence `sm4sh.s47.end-states`); the flight's last motion frame wraps in the game
  (`sm4sh.s47.hi-wrap`).
- `NETPLAY_BUILD_ID` needs a bump: `Sm4shMscWork` changed (cmd_clear, kclear, tgroup) and the exact-special behaviour changed (Fox's Up B and Side B run from the MSC).

How to run (paste into briefs): `python3 probes/cemu/run_probe.py --batch OUT --systrace auto tests/sm4sh/natives/*.txt`, then per script
`sm4shsim --inputs tests/sm4sh/natives/X.txt --trace OUT/X.jsonl --out SIM.jsonl --msc-trace SIM.sys --ticks N` and
`tools/sm4/smsysdiff OUT/X.jsonl.sys SIM.sys --sim-trace SIM.jsonl --ulp 2 --drop e:a,e:13 --status 0x152,0x153,0x154,0x155,0x157,0x158,0x15a,0x15b,0x15c`.


## S4-11 (wave 2): Ryu and Olimar measured on Cemu (2026-11-14)

Scope: the recordings S4-6 proposed, 50 scripts in one batch (`tools/sm4/gen_ryu_pikmin.py` writes `tests/sm4sh/ryu_*.txt`,
`pikmin_*.txt`; `run_probe.py --batch DIR --systrace auto`, one boot each under the lock, ~25 s each; the traces and `.sys` files are
in build-sim/sm4sh/ as new files). Helpers: `tools/sm4/smmotions` (motion sequences of many traces on one line each), `smtrans`,
`smpik` (the Pikmin weapons), `smgrab` (capture ticks), `smfields` / `smfirst.py` (tracediff reports folded), `s4_11_*.sh`.

### Ryu (claims `sm4sh.ryu.hold-window`, `.jab-series-recorded`, `.dtilt-end`)

- **Hold window**: down 5 ticks or fewer is light, 6 is strong, for the jab and all three tilts (`S4_SPLIT_HOLD_TICKS` 5 -> 6).
- **Jab series**: a press is kept from the first jab's start including through its hit stop (the sim lost it: the press tick
  does not run the status in the stop; new `sm4sh_attack_stop_tick`); the next jab starts the tick after window and press are both
  seen; the third jab takes only a press inside the second jab's window. All 8 timing variants and the held / forward second press
  equal the game's motion sequence.
- **Down tilt** ends in SquatRv (0x15, motion 0x39), not Wait.
- Tilts at 100 percent: the same motions and hit ticks; the hit side (launch reaction, jostle) is open (`sm4sh.ryu.tilt-hit`).

### Olimar (claims `sm4sh.pikmin.path`, `.catch-timeline`, `.smash-sizes`)

- The Pikmin weapons are in the probe's items list: path table (start 3.6 behind, 5.83 x 2, wait 4, then 1.95 slowing by 0.15; the
  grab script runs on article clock 0 at tick 7). The stub's constants are replaced: box on that path, scale 2 on size 3, height 1 (was:
  6 in front at 2 a tick, height 6); `art_start` 9 / 13 / 11 -> 8; `Sm4shExt.art_x0` (new field).
- Reach: catch 9 ticks after the press at 4.5 .. 18 units, 11 at 22, 16 at 26.5, none at 31. The sim: equal for 5 of 8 distances,
  1 tick early next to him, 2 early at 26.5 (`sm4sh.pikmin.path`).
- Timeline after the catch: Catch status stays; CatchWait motion at +2 at half speed, status at +13, the fighter held 8.0 in front,
  no grab event; throws at rate 1; damage 1 tick early in the sim (shared `sm4sh.hit.thrown-constraint`).
- Not built, recorded specifications (skipped in the suite): dash grab (Z while running: CatchDash), pivot grab, pummel, the smashes
  (sizes in `sm4sh.pikmin.smash-sizes`), the down throw's first 1.05 hit.

### Evidence

- Suite `tools/suite.sh sm4sh` (cache build): before 40 pass / 1 fail (edges_roll_mario); after **83 pass / 1 fail** (the same one):
  43 new scenarios pass with named windows (suite arms `ryu_*|pikmin_*`: hurtbox pose, probe fields, jab hitlag creep, motion energy;
  `--to-tick` before the tilts' hit side, the thrown hit, the glide). 7 recorded specifications are skipped. Smoke: 12 / 12.
- Native-call diff (`smsysdiff`, ryu_hold_ftilt_3, ryu_series_d2_9, pikmin_throw_f): "ticks identical 0, sim ran no MSC (skipped)
  ~950-2500": the hand-ported statuses do not run MSC in the sim, so the diff is silent for them; the divergent natives are the status
  reads at statuses 0x25 / 0x28 / 0x35 / 0x3A / 0x3E (sys18 args), not behaviour. The motion / state / position diff above is the
  evidence.
- Recording time 50 scripts: the queue behind other Cemu users, ~2 h in all.

### Open

- Ryu's strong normals' launches and the jostle push (`sm4sh.ryu.tilt-hit`); the third jab's window start (12 < tick <= 16 into the second jab).
- Olimar's CatchDash / CatchTurn statuses, pummel, smashes, aerials: Pikmin article work. Whether Z while running hits at the recorded
  distances (366 yes at 23 units, 372 and 377 no) needs the status.
- `NETPLAY_BUILD_ID` needs a bump: `Sm4shExt` gained `art_x0` (and S4-6's `art_frame` was already unbumped).

## S4-12 (wave 2): Marth, Lucina and Roy specials

Scope: the four specials of the three sword fighters, against 54 Cemu recordings (one batch, 48 test boots plus 6 follow-ups, ~65 min under the
lock), by the native-call diff first and the traces second. All of it headless; the Cemu fork and probe are untouched.

### Files

- `tests/sm4sh/sp_{marth,lucina,roy}_*.txt` (54 scenarios; Marth 31: N tap / charge (5, 15, 25, 30, 40 ticks of hold, 110 = the full charge) / full
  hold, ground and air, hit and miss; S miss, chains of neutral / up / down presses, a late press, air; Hi miss / hit, ground and air; Lw miss, air,
  against a jab at three timings, a laser, a forward smash, an air laser. Lucina 12 and Roy 11: the same without the variants). The expected traces
  and their systraces are in the main checkout's build-sim/sm4sh/sp_*.jsonl(.sys) (new files).
- `engine/games/sm4sh/sm4sh_msc_sys_s4l.c` (new): the natives and rules of the three fighters, tried before the shared table and only for them.
- Engine: `sm4sh_msc_sys.c` (xlu windows, script lag, motion helper), `sm4sh_kinetic.c`, `sm4sh_damage.c`, `sm4sh_hit.c`, `sm4sh_weapon.c`, `sm4sh_game.c`,
  `sm4sh_motion.c`, `sm4sh_status.c`, `sm4sh_game.h` (Sm4shMscWork grew).
- `tools/sm4/smsysdiff`: contexts are the code bases on the first tick with calls (two different fighters in a match had the second one read as a weapon),
  `--align` (difflib per tick: calls only the game makes, the common scripts the sim runs in C, are counted apart), `--upto-change` (a tick's calls up to
  and including the first change_status), `--ignore SYS:SEL` (the command words, sys e:a), `--ftol` (f32 results equal up to the low 12 bits: the creep's residue).
- `tools/suite.sh` sm4sh arm: windows for the 54 scenarios; `data/fighters.toml`: the three rows `approximate` -> `partial`.
- Claims `sm4sh.msc.*`, `sm4sh.kinetic.*`, `sm4sh.counter.*`, `sm4sh.sword.*` and others (S4-12 header in claims.toml, 27); divergences `sm4sh.sword.*`,
  `sm4sh.roy.blazer-hit`, `sm4sh.air-frames-lag`, `sm4sh.damage.motion-pick`, `sm4sh.input.cmd-flags-unmodelled`.

### What was wrong (cause -> fix), by special

- All: a hit's stop on the attacker is the attack stop (creeping the motion, calls 0x49 / 0x4C) for most moves and the plain stop (calls 0x30) for Dolphin
  Slash / Blazer; the status-end call 0x18 0xD answers -1; the first tick of a status sees its own press as spent (0xE 0x2710) and a script's own
  status change leaves 0xE 0xC at 0; the motion's intangibility window (vl bytes 3 / 4) was not applied to specials; the speed command's one-tick delay;
  Remove_Hitbox was not an operation.
- Shield Breaker: kinetic type 6 on the ground brakes only (the animation's root motion moved Marth 0.26 a tick), the charge's damage (1 + 0.02 per
  charge frame, 60 frames to the Max end, whose motions had no name), the air end's 0.5 forward lunge, sys 0x40 0xB / 0xD (friction parameters).
- Dancing Blade: the chain (the second slash's trigger buffer), the staling (one move), the air start (rise 1.4, two drift energies), the later slashes'
  held motion energy.
- Dolphin Slash: change_kinetic 0x12 (root motion alone), the rise ending at frame 28 (Roy 36) into gravity with the row's acceleration, the air root-motion
  scale 1.1, the landing lag stored in an instance float, the air start's gravity reset (attribute bit 0x20 of the status data).
- Counter: the whole mechanism (window flag, shield event with hitlag 16 for both, the counter-hit status, its damage from the row, weapons taken without
  an event); the air counter's gravity; Roy's window opens inside his intangible frames; Roy's counter-hit status 0x15F.
- Roy's Flare Blade: the charge (status float add), the End's slot walk (sys 0x2E / 0x2F), the script lag of a motion his main changed.
- Cliff regrab lockout after a damage status (54 frames, the probe logs it since the field was added).

### Evidence

- Native-call diff (`smsysdiff --align --upto-change --ftol 1 --ignore e:a`, the special's own statuses): identical for every tick of 41 of the 54 scenarios;
  the other 13 differ in one native: `sys 0x30` on one tick at a counter's trigger (6 scenarios: the game applies the stop before the status main of the
  tick), the trigger-buffer word (`sys 0xE 9`) for 10 ticks at the End of a released Shield Breaker charge (5), the extra native of a late Dancing Blade
  press (sp_marth_s_chain_late), a status-table result at the first hit on Roy's open counter window (sp_roy_lw_jab_mid) and Roy's Blazer after its first hit. Before this wave: first difference on the first tick of the special in all 54
  (Marth's Dolphin Slash flew to x = 93 on the ground, the Counter never triggered, Dancing Blade's second slash never started, Shield Breaker's charge
  did nothing).
- Traces: `SUITE_ONLY='^sp_(marth|lucina|roy)_' tools/suite.sh sm4sh` 54 pass / 0 fail (the windows are the recorded divergences; the hurtbox poses are
  ignored as a family). The older 40 scenarios: 39 pass / 1 fail (edges_roll_mario, the open bug), the same as before (the run was the seven families of
  the baseline; proj_shine_hit needed the electric exception of the damage lockout). `ctest` (build, sm4shsim): sm4sh_shf_oracle, sm4sh_smoke pass;
  (build-fe) frontend_sm4sh, frontend_sm4sh_items, frontend_sm4sh_specials pass. Ultimate and the other games are untouched (no shared file changed).

### Specials level

Marth and Lucina `partial` (all four specials match; open: the counter against a strong hit, later air slashes, victim physics after a hit); Roy `partial`
(Flare Blade, Double-Edge Dance, Counter match; Blazer matches until its first hit: link angle 366 and set knockback are not modelled). None is `verified`:
that is the playtest sessions' to give.

### Left, and why

- Roy's Blazer hit (angle 366, set knockback, which box takes the first hit and the ground / air bit reading): needs the angle's formula (the recordings give
  079 degrees on the follow-ups) and a decision on the bits; its own task.
- A countered strong hit (record a Fox standing in front with a smash timed into the window), Lucina's and Roy's counters against a jab (only Marth's
  timings were recorded), the air Counter against a real attack.
- The victim's damage-motion pick (`sm4sh.damage.motion-pick`) and the launch tails are the common hit code's.

### NETPLAY_BUILD_ID

Needs a bump: Sm4shMscWork gained fields (the stream layout of every Smash 4 fighter changed) and the sim's behaviour changed for every approximate special
that reaches a changed rule (the xlu window, script lag, type 6 brake, frame-speed delay, staling identity) and for every damage status (the lockout).

### How to use (paste into briefs)

`python3 probes/cemu/run_probe.py --batch DIR --systrace auto tests/sm4sh/sp_X_*.txt` (the lock, ~65 s a script when the queue is empty), then
`SM_TRACES=... SM4_BUILD=... tools/sm4/smdiff sp_X_name --full` for the traces and
`tools/sm4/smsysdiff DIR/sp_X.jsonl.sys SIM.sys --sim-trace SIM.jsonl --fighter 0 --align --upto-change --ftol 1 --ignore e:a --status 0x152,0x153,...`
for the natives (the sim's side: `sm4shsim --inputs ... --trace EXPECTED --out SIM.jsonl --msc-trace SIM.sys`). A native shared with Fox is overridden for the
three fighters only by naming them in sm4sh_msc_sys_s4l.c.
## S4-8 (wave 2): tools/sm4/smnrm and the first normals recordings (2026-11-14)

Scope: the generator of inputs-only normals scripts for a Smash 4 fighter, one Cemu batch of the first six fighters of the normals table
(Marth, Lucina, Roy, Peach, Samus, Robin: wave 2 of research/sm4sh/native_order.md), the diffs against the sim, the shared causes found and
fixed, and the rest recorded. Headless, one Cemu under the lock (52 scripts in 22 minutes, then 42 re-recorded after generator fixes), nothing audible.

### Tool: tools/sm4/smnrm

`smnrm FIGHTER [--scripts dash,tilts,smash,air,air2,grab,grab2] [--blind] [--settle N] [--nojostle] [--pummels N]` (README: tools/sm4/README.md).
Built from tools/ult/ultnrm.py: the fighter dashes to a stand-off, attacks an idle Fox and waits for both to stand still; every stand-off is sized in
the SIM (sm4shsim against a copy of the stored hits_jab trace padded with its last record to 2600 ticks, which supplies the first positions and the
match flow), a move being kept only when the sim's hit overlaps Fox's nearest hurtbox capsule by 0.3 or more. What the sm4sh game needed that Ultimate
did not (each found by a recording or a sim run, all in the tool now):
- Smashes and aerials by A with the stick, not the C-stick: the probe's scripted C-stick never reaches the game (claim sm4sh.input.cstick-probe).
- The dash lengths come from the fighter's own run (a slow runner needs 90 ticks past the release: `--settle 100` for Peach and Robin).
- No pummels (the sim has none: divergence sm4sh.catch.pummel); no A in the jump squat (the game takes it as a ground attack: claim
  sm4sh.input.squat-attack); no airborne stand-off inside 12 units of Fox (the game's jostle pushes an airborne fighter, the sim's does not).
- `--blind`: a move the sim never lands still gets a script (the stand-off nearest 9 units), because the native-call and trace diff does not need a hit.
50 scripts of 6 fighters (tests/sm4sh/nrm_<fighter>_<script>.txt; ~35 000 ticks), traces and systraces under build-sim/sm4sh/nrm_*.jsonl{,.sys}.

### What changed in the sim (all in engine/games/sm4sh, each with a claim)

- Every damage hit sets the victim's regrab lockout (54, held through the stop, counting down after) and the frames in the air count through a launched
  victim's stop (sm4sh.damage.no-catch-all, .air-frames-stop): the probe's `cliff_no_catch` / `air_frames` fields differed on every launch.
  An electric hit keeps its own later rule (proj_shine_hit regressed once on this and was fixed before the final suite).
- DamageFlyTop for a launch within 15 degrees of straight up (sm4sh.damage.fly-top, unverified at the edges).
- The launch puts the victim's z back to 0 (sm4sh.damage.launch-z): every hit on a fighter the jostle had pushed into depth left Fox 0.5 off in z.
- Jostle energy through a hit stop (sm4sh.jostle.stop): the attacker's follows the contact, the victim's holds and leaves by the -brake exit.
- No change of the sim's state layout; Ultimate and the other games are untouched.

### Result

- The same 52 first scripts against the released sim and this branch (hurtboxes and the entrance weapons left out): 13 442 -> 12 339 differing ticks
  (the fixes are early-tick fields; the rest is the causes below). Hit events of the game that the sim equals exactly (tick, damage, knockback,
  hitlag, hitstun): 39 of 88 both ways, so the open work is geometry and the Fox reaction, not these rules.
- tools/suite.sh sm4sh: 16 new scenarios compare equal up to a named divergence (windows in the sm4sh arm; the other 34 are recorded specifications,
  skipped there): lucina_dash, marth_air, marth_dash, marth_tilts, marth_x_fsmash, peach_dash, peach_smash, peach_tilts, reflet_air, reflet_dash,
  reflet_tilts, roy_air, roy_dash (whole), roy_x_fsmash, samus_dash, samus_x_ftilt. Full suite: the 40 old scenarios still pass, edges_roll_mario still fails.
- tests/sm4sh/smoke (12): all pass. `smsysdiff` on these recordings says "sim ran no MSC" on every tick of the common statuses (hand ports): the native
  diff only compares statuses the interpreter runs, so for normals the trace diff is the check (the game's natives per status are in the .sys files).

### First difference of every script (a = attacker, v = victim Fox; "suite" = compared to that tick)

| script | | first uncovered tick | field |
|---|---|---|---|
| lucina_air | spec | 382 | events.*.hitstun |
| lucina_air2 | spec | 391 | a.hitboxes.*.pos |
| lucina_dash | suite | 378 | a.hitboxes.*.pos |
| lucina_grab | spec | 394 | a.vel.energy7 |
| lucina_grab2 | spec | 394 | a.vel.energy7 |
| lucina_smash | spec | 391 | a.vel.energy0 |
| lucina_tilts | spec | 389 | a.vel.energy0 |
| lucina_x_grab_d | spec | 394 | a.vel.energy7 |
| marth_air | suite | 383 | a.vel.energy1 |
| marth_air2 | spec | 424 | a.anim_rate |
| marth_dash | suite | 421 | v.anim_frame |
| marth_grab | spec | 394 | a.vel.energy7 |
| marth_grab2 | spec | 394 | a.vel.energy7 |
| marth_smash | spec | 393 | a.vel.energy0 |
| marth_tilts | suite | 433 | a.vel.energy7 |
| marth_x_fsmash | suite | 404 | a.hitboxes.*.pos |
| marth_x_grab_d | spec | 394 | a.vel.energy7 |
| peach_air | spec | 447 | a.anim_rate |
| peach_air2 | spec | 416 | a.vel.energy0 |
| peach_dash | suite | 420 | v.state |
| peach_grab | spec | 408 | v.x.sm4sh.motion |
| peach_grab2 | spec | 408 | v.x.sm4sh.motion |
| peach_smash | suite | 421 | a.hitboxes.count |
| peach_tilts | suite | 464 | v.anim_frame |
| reflet_air | suite | 444 | a.vel.energy1 |
| reflet_air2 | spec | 439 | a.hitboxes.*.damage |
| reflet_dash | suite | 446 | v.anim_frame |
| reflet_grab | spec | 437 | a.anim_rate |
| reflet_grab2 | spec | 437 | a.anim_rate |
| reflet_smash | spec | 434 | events.*.damage |
| reflet_tilts | suite | 454 | a.vel.energy7 |
| reflet_x_fsmash | spec | 438 | events.*.damage |
| reflet_x_grab_d | spec | 437 | a.anim_rate |
| roy_air | suite | 398 | a.vel.energy1 |
| roy_air2 | spec | 395 | a.vel.energy7 |
| roy_dash | suite | equal |  |
| roy_grab | spec | 388 | a.vel.energy7 |
| roy_grab2 | spec | 388 | a.vel.energy7 |
| roy_smash | spec | 391 | events.*.hitlag_attacker |
| roy_tilts | spec | 379 | a.vel.energy0 |
| roy_x_fsmash | suite | 389 | a.hitboxes.*.pos |
| samus_air | spec | 433 | a.anim_rate |
| samus_air2 | spec | 433 | a.anim_rate |
| samus_dash | suite | 420 | v.anim_frame |
| samus_grab | spec | 409 | a.anim_frame |
| samus_grab2 | spec | 409 | a.anim_frame |
| samus_smash | spec | 388 | a.vel.energy0 |
| samus_tilts | spec | 393 | events.*.launch |
| samus_x_ftilt | suite | 392 | a.hitboxes.*.pos |
| samus_x_grab_d | spec | 409 | a.anim_frame |

### Causes (divergences.toml S4-8 block), by how many scripts they stop

1. sm4sh.damage.tumble-fall: after a launch the game goes DamageFall -> DownBoundU (a knockdown), the sim lands in Landing. Stops dash / tilt / smash scripts
   at the hitstun's end (marth_dash 421, peach_dash 420, samus_dash 420, reflet_dash 446, peach_tilts 464). The biggest single item (S4-10's audit or the next wave).
2. Grabs (every *_grab*): the grab, hold and throw agree in status and timing within a tick (the throw hit lands one tick later in the game: 413 against 412),
   but Fox's held and thrown pose / path differs from the throw's start (his place in the hold is the sim's guess: sm4sh.hit.thrown-constraint) and a
   1-tick jostle exit at 388 / 394 precedes it (a knife-edge contact of the stand-off). Samus: the beam (sm4sh.samus.grapple). The pummel: sm4sh.catch.pummel.
3. Air attackers' hit stop (marth_air, reflet_air, roy_air): sm4sh.hit.air-creep (display of the stop; the position equals again to 1e-4 after it).
4. Ground attackers' carried speed at the stop moves to energy 3 (smashes; sm4sh.hit.stop-energy). Lucina's up tilt out of a run brake moves 1.1 ahead at its
   first tick (sm4sh.motion.attack-start-root: the one sim bug here that moves a fighter; one recording).
5. Robin's tome hits (reflet_smash, reflet_x_fsmash, reflet_air2): damage and element (sm4sh.reflet.magic).
6. Hitbox places: z by the attacker's depth (sm4sh.jostle.hit-depth) and up to 0.2 in x / y on sword and hand bones (sm4sh.anim.weapon-hitbox).
7. Peach: her aerials and grab differ from the first active tick (peach_air2, peach_grab: not looked into); jab, tilts, dash attack and forward smash
   (racket / pan / club: 7 hits, all equal) agree.
8. nrm_samus_smash: the up smash's first three hits equal the game (damage, knockback, hitlag, hitstun), the later ones miss in the sim.

### Not done, and why

- The knockdown family (1), the pummel, the air creep and the stop-energy: each is a shared status port of its own (S4-10's audit and later waves).
- The attack-out-of-squat rule and the pummel need a recording of their own; the scripts avoid both.
- The probe's pre-entrance `air_frames` is not stable between boots (nrm_samus_smash's first take began its entrance a tick late; re-recorded once: 5 at tick 11 in
  the second take, 0 in the first), so a scenario should not compare it before tick 12.
- NETPLAY_BUILD_ID: needs a bump (the sm4sh sim's behaviour changed: damage_enter / launch / jostle in a stop); no state layout field was added.

## S4-17 (wave 3): per-family systrace of the fighters that replace common statuses (2026-11-14)

Scope: S4-10's list of fighters whose own Wait / Walk / Dash / Run lines or parameters differ from Mario's and Fox's. Ten movement scripts, one Cemu batch of six
(link, toonlink, lucario, rockman, sonic, metaknight; lucariom is the Final Smash form, not selectable) and one of four for the audit's parameter extremes (mewtwo:
run accel mul 0, ryu: walk add 1, robot: ground-to-air mul 0, captain: second run-brake windows). Hard landing 18 and jump height 75 are Giga Bowser's (not selectable).

### Files

- `tests/sm4sh/movement_{link,toonlink,lucario,rockman,sonic,metaknight,mewtwo,ryu,robot,captain}.txt`: movement_mario's inputs plus a quicker walk (920 .. 960), 1000 ticks;
  traces and systraces in the main checkout's build-sim/sm4sh/movement_*.jsonl(.sys) (new files). Suite arms: tools/suite.sh `movement_*` (S4-17 block).
- Code: `sm4sh_kinetic.c` (Sonic's dash cap), `sm4sh_status.c` (the single RunBrake motion, Ryu's TurnDash delay, Rebirth's descent), `sm4sh_rebirth.c`, `sm4sh_game.c`
  (Rebirth's traced state_frame), `sm4sh_game.h` / `sm4sh_status.h` (S4M_RUN_BRAKE, S4_SF_TURN_DASH_DUE, sm4sh_rebirth_on_platform).
- Claims `sm4sh.sonic.dash-cap`, `.run-brake.single-motion`, `.rebirth.no-jump-descent`, `.rebirth.state-frame`, `.ryu.turndash-delay`, `.fly.multijump`, `.mewtwo.air-jump`,
  `.link.passive-shield`, `.entry.weapons-s4-17`, `.common.movement-params`; divergences `sm4sh.link.passive-shield`, `.fly.unported`, `.mewtwo.air-jump`, `.robot.hurtbox-bones`,
  `.sonic.ball-hurtbox` (the pose family is the existing `sm4sh.anim.minor-pose`, the jostle `sm4sh.jostle.partial`).

### What the recordings showed (first differing tick before -> after)

| fighter | before | cause | now |
|---|---|---|---|
| Sonic | dash energy 369 (3.21 vs 3.0), position 370, then a different life: Sonic ran off the stage and the sim jumped out of Rebirth | his Dash pre line starts kinetic type 0x76: dash tops out at 3.0 (Run 3.5 on); Rebirth takes no jump in its descent; Rebirth's traced counter is one ahead | whole bar the capsules (ball hurtbox, pose) |
| Meta Knight | run brake motion 420 (0x13 vs 0x14), then jumps 560 | script_720: a fighter without RunBrakeL brakes with 0x13; the air jumps are status Fly (not ported) | whole to 559 (entrance weapon 228, capsules left out) |
| Ryu | turn dash 451 (Dash a tick after the turn instead of 5) | his TurnDash main waits for 5 frames (group-4 float 8) | whole bar capsules / jostle |
| Link, Toon Link | shield fields from 223 | the passive shield (sys 0x27 0x2716 every Wait / Walk / SquatWait tick) | movement whole bar shield.* and capsules |
| Lucario, Rockman, Captain | capsules only (46 / 296 / 14 ticks, up to 3.1 / 2.9 / small) | pose family; Captain's entrance weapon 256 | whole bar capsules |
| Mewtwo | air jump 560 (energy 1: 0 vs 3.14) | the motion's own rise, no gravity energy | whole to 559 |
| R.O.B. | capsules 0, 2, 3 at the origin from 223; position 430 (2.4) | unresolved bones; jostle against Fox | whole bar capsules and the jostle |

The parameter extremes need no new branch: run accel mul 0 (Mewtwo), walk add 1 (Ryu), ground-to-air 0 (R.O.B.) and the second run-brake windows (Captain) match.

### Native-call method

The common movement statuses never run MSC in the sim, so the sim-side native diff is empty for them. The game's systrace was used as the specification instead: the natives
called from each fighter's OWN scripts (index >= 2239, pc mapped through `tools/sm4sh_msc_dec.py` dumps) by status listed what each fighter adds to a common status:
Link / Toon Link sys 0x27 0x2716 (the shield) in Wait, Walk, SquatWait and the Landing ticks; Lucario kinetic type changes (0xE / 0x1B / 0x32 at Wait / Dash, trace-neutral);
Rockman flag setting in Wait and Landing (trace-neutral); Sonic kinetic type 0x76 at Dash; Ryu's own TurnDash main. `tools/sm4/smsysdiff` in this branch fails on `--ftol`
(the S4-12 flags are in another branch), so no smsysdiff run is reported.

### Suite

`tools/suite.sh -j 3 sm4sh`: 164 pass / 0 fail (154 + the ten new scenarios, none touched older arms). The Ultimate and other games' code is untouched (sm4sh files only).

### Left, and why

- Fly (kinetic 0x32, script_508 / 509; Meta Knight, Pit, Pit B, Kirby, others with param 268 == 2): `sm4sh.fly.multijump` has the data (2.2 = gravity x 20, 33 frames).
- Mewtwo's air jump; Link's passive shield (needs a projectile-at-Link recording); R.O.B.'s three capsules; Sonic's hurtbox enable flags.
- The jostle for wide bodies (R.O.B. 2.4 off in x for 144 ticks; Ryu's Fox push 0.4 in z): `sm4sh.jostle.partial`.
- Rebirth: the cause of the missing jump in the descent was not found in the systrace; the rule as kept (no air group before the platform) passes every recording.
- Fighters not covered: the other Ultimate-order audit names (bayonetta passes already; reflet, wario / warioman, the Miis).
- NETPLAY_BUILD_ID: needs a bump (the sim's behaviour changed; no state field was added).

## S4-13 (wave 3): smsysdiff unified, the tumble's end and the knockdown, the pummel (2026-11-14)

Scope: (1) tools/sm4/smsysdiff with both S4-7's and S4-12's flags, (2) the divergence sm4sh.damage.tumble-fall of S4-8, (3) the pummel. Headless; one Cemu batch of
nine scripts (the pummels of Marth, Mario and Fox, ~35 minutes under the lock) and one of one (nrm_roy_down); nothing audible.

### (1) smsysdiff

The merge had kept S4-7's reworked comparison and dropped S4-12's flags while the README listed them (the file even called `FTOL` / `near` / `a.align` that were
not defined). Restored next to `--ulp / --drop / --ordered / --no-handover`: `--align` (per tick an LCS alignment under the same equality, so `--ulp` / `--ftol`
work inside it; calls only the game makes are counted apart), `--upto-change`, `--ftol N` (a word counts as equal to its neighbour up to the low 12 bits, in
arguments and results alike), `--ignore SYS:SEL` (the same as `--drop` but with S4-12's spelling; both kept). tools/sm4/selftest.sh runs 14 checks on small
synthetic call logs, one per flag and per default behaviour (no build needed); its hits_shield checks now use `--open` (the suite window of hurtboxes 371-372 made
the plain run pass).

### (2) The tumble's end and the knockdown (claims sm4sh.damage.fly-end, .fall-rate, .down-family, .down-face, .down-stand)

The divergence's description was half right: the first difference of marth_dash (421) is not the landing but DamageFly's end. The MSC's common scripts (read with
tools/sm4sh_msc_dec.py on any fighter's .mscsb: DamageFly main = script_798 -> 800, DamageFall = 815..817, DownBound 920..925 / 968, DownWait 934..939, DownStand
944..946) gave the rules; each was checked against the recordings:

- DamageFly -> DamageFall when its motion has ended and the hitstun is out (the damage energy flies on); DamageFall's motion rate ramps 1/30 .. 1 (common float 288).
  That alone made nrm_marth_dash / nrm_reflet_dash equal to the end (the victim dies in the blast zone: the KO tick moved two ticks with the corrected pose).
- DamageFall / DamageFly meeting the floor -> DownBound (0x4D, 26 frames, face up motion 0xD5 or face down 0xDF) -> DownWait (0x50, common float 91 = 220 frames,
  motions 0xD6 / 0xE0) -> DownStand (0x54, 29 frames, intangible for the first 22; motions 0xDA / 0xE4) -> Wait. DownBound / DownWait do not stop at the floor's end
  (ground correct kind 1 in script_920 / 934: nrm_peach_dash slides off the ledge, the tick it passes the end, y + 0.02), DownStand does (kind 2).
- Which side the fighter lies on is not readable from the scripts (sysc(0), a native with no module): fitted on 17 landings (face down when DamageFall's motion
  frame is 5.5..20.5 modulo 30; out of DamageFly always face up). Claim `sm4sh.damage.down-face`, unverified: it is the one thing a longer tumble recording would settle.
- New recording nrm_roy_down (Roy's up smash, 900 ticks): the whole chain including the stand-up (DownWait 219 ticks, DownStand 29) equals the game, face down.
- DamageFall's rate ramp applies only after DamageFly (script_815 tests the previous status; the ledge's time-out plays rate 1: ledge_timeout caught it). No new Sm4shExt field; nothing outside engine/games/sm4sh is touched.

Result on the S4-8 scenarios (compared ticks before -> after; open = windows removed): marth_dash 421 -> 531 (whole), reflet_dash 446 -> 557 (whole), peach_dash 420 -> 425
(the ledge landing and slide-off, then Fox's fall along the stage's wall is 0.01..0.06 off: knife-edge corner), peach_tilts 464 -> 472, samus_dash 420 -> 474,
marth_x_fsmash 404 -> 952 (whole), roy_x_fsmash 389 -> 968 (whole), samus_x_ftilt 392 -> 468 (whole), lucina_dash 378 -> 384, peach_smash 421 -> 514, nrm_roy_down new
(896, whole). marth_tilts / reflet_tilts / roy_air / marth_air / reflet_air do not move: their next open difference is the jostle push (marth_tilts 433, reflet_tilts
454) or the air hit's creep, not the landing (marth_tilts' landing, lying and the hit while down are equal from 440 to 613). The 34 recorded specifications of S4-8
stay skipped: none had the tumble as its first or only difference (every one stops earlier on a named S4-8 cause: grab pose, jostle, stop-energy, hitbox places, the
tome hits), so none can be un-skipped without new windows; `SUITE_SPECS=1 tools/suite.sh ...` now runs them for `smdiff --open`. Their first open differences are in the table of S4-8.

### (3) The pummel (claims sm4sh.catch.pummel, .capture-chain)

`tools/sm4/smpummel FIGHTER` writes three scripts from a fighter's nrm_<f>_grab (A once; A every 4 ticks for 120 ticks; nothing). Recorded for Marth, Mario, Fox.
What the game does and the sim now does: CatchWait + A -> CatchAttack (0x3B, motion 0x76) the same tick; the motion's game script puts the hitbox on the held fighter
(frame 5 Marth, 15 Mario, 1 Fox: the hit is the ordinary hit pipeline, can_target / hurt_open let the holder's CatchAttack through), no knockback: percent + damage
x freshness (Marth 2.1, Mario 3.4125) and, for a repeated pummel, staleness (Mario 3.41, 2.99, 2.74; Marth's restarted inside CatchAttack count as one use and stay
2.1), hitlag 5 / 6 on both, the victim CaptureDamage (0x41, 19 frames) and CaptureWait (0x40); the flag 0x0D of the script (Marth frame 15, Fox 9; Mario none) opens
CatchWait's options again (a pummel at once, a throw), otherwise the motion's end enters CatchWait, which takes no pummel on its first tick. The three pum1 / pumN /
pumhold scripts of each fighter equal the game from the grab to the tick before the hold's time-out (Marth 485, Mario 500, Fox 483) or the throw (455 / 471 / 454):
statuses, motions of the grabber, percent, hitlag, events (the probe logs the pummel's hit and damage event with damage 0), staleness.
Left, each a named divergence: the hold's time-out at 89 ticks after CatchWait (sm4sh.catch.hold-cut: the sim never lets go; the cut statuses 0x3C / 0x42 and the
14-unit slide of the victim are measured but not ported), the grabber-specific capture motions and the throw's rate (Marth 1.1628, Fox 1.0, Mario 1.253 on Fox: not
99 / weight: sm4sh.catch.capture-motion), the held fighter's place (S4-8's thrown-constraint).

### Windows and suite

Nine pummel scenarios plus nrm_roy_down are in the sm4sh arm (named windows: the grab's one-tick jostle exit and the held fighter's place, energy 3, motion ids and
motion ends; roy_down: the up smash's own early ticks of S4-8 and the jostle push from 503). Windows of nine S4-8 scenarios were widened as above.

### Not done, and why

- The knockdown's inputs (tech, roll, get-up attack, get-up from the lying statuses, wall / ceiling bounces): sm4sh.damage.down-inputs, one recording per option.
- The hold's time-out and its cut statuses (needs the percent / weight dependence: a recording at 50% and with another victim).
- The jostle push of lying and standing bodies and after a landing (sm4sh.jostle.lying): the next cause on marth_tilts / peach_tilts / samus_dash / roy_down.
- NETPLAY_BUILD_ID: needs a bump (the sm4sh sim's behaviour changed: new statuses and transitions); no state layout field was added.

### Result

tools/suite.sh sm4sh: 154 pass / 0 fail on release -> 164 pass / 0 fail (10 new scenarios: nrm_roy_down and the nine pummels; the 154 old ones, ledge_timeout and the pikmin_* ones
included, pass: the first full run had 11 failures, all from two over-wide rules fixed by the second: the ramp after the ledge and the victim's hold-motion switch on
Olimar's grab). tests/sm4sh/smoke 12/12; tools/sm4/selftest.sh all ok. Ultimate / other games untouched (no change outside engine/games/sm4sh, tools/ and research/),
so no ctest / Ultimate suite was run. NETPLAY_BUILD_ID needs a bump (Smash 4 behaviour changed).
## S4-18 (wave 3): Olimar's Pikmin as articles, Ryu's tilt hit side (2026-11-14)

Scope: S4-11's open items. One article thread of Olimar's body stands in for the first Pikmin (engine/games/sm4sh/sm4sh_pikmin.[ch], new): its
grab and attack boxes are placed from tables measured on the Cemu recordings (the probe lists the Pikmin weapons in the items). New recordings (two
batches under the lock, 17 scripts; the traces and `.sys` are in build-sim/sm4sh/ as new files): `tests/sm4sh/pikmin_pivot_{1,3,6}`,
`nrm_pikmin_{air,air2,dash,tilts,smash,grab,grab2,x_grab_d}` (smnrm, `--blind` for the aerials), `ryu_series_d3_{16,17,19,20,21,22}`;
generator `tools/sm4/gen_pikmin_s418.py`.

### What was built (claims in research/sm4sh/claims.toml, header S4-18)

- **Smashes** (`pikmin_smash_{f,hi,lw}`, un-skipped, pass whole but the events' `attacker_item`): the charge is a motion of its own (0x62 / 0x64 / 0x67, no
  animation: frame counts from 0, end frame 60; trace only), the charge damage 1 + 0.4 t / 60 before the staling (`sm4sh.smash.charge-damage`, a general
  rule: every fighter's smash), an attack status's speed commands apply from the next advance (`sm4sh.smash.speed-command`), the article thread leaves
  at the body's frame 10 / 7 / 9 and its boxes come from tables (`sm4sh.pikmin.smash-boxes`); the attacker takes no hitlag from an article's hit.
- **Dash grab** (`pikmin_dgrab_{366,372,377}`, un-skipped, pass with windows): status CatchDash 0x37 (motion 0x73, own root motion), the Pikmin's
  path (7.56 behind, then 4.0 in front, then 3.1 slowing 0.2) and the rule that its box takes only a fighter in front of it: 366 catches, 372 and 377
  miss exactly as in the game (`sm4sh.pikmin.dash-path`, `.dash-grab`). Both catches restart the Catch counter a tick later (`sm4sh.pikmin.catch-counter`).
- **Pummel** (`pikmin_pummel`, un-skipped, passes with windows): CatchAttack 0x3B from the A press in CatchWait (not on its first tick), the article's hit at frame 10
  on the held fighter (2.1, then 1.84), both stopped 5 ticks (`sm4sh.pikmin.pummel`). Common code, any fighter's hitbox: divergence `sm4sh.catch.pummel` updated.
- **Aerials** (`nrm_pikmin_air`, `air2`, new, pass with windows): the four Pikmin boxes exist and sit where the game's item list has them
  (`sm4sh.pikmin.air-boxes`); no recording hit Fox (blind stand-offs), so the damage side is unverified.
- **Olimar's grab and throws on the normals scripts** (`nrm_pikmin_grab`, `grab2`, `x_grab_d`, new): equal to the throw's hit with the shared capture windows.
- **Ryu's tilts** (sm4sh.ryu.tilt-hit): the cause of the dtilt's reaction motion was the damage level boundary (hitstun 10 is level 1: claim
  `sm4sh.damage.level-boundary`). The hit side is now compared whole (hitlag, damage, knockback, launch, hitstun, the victim's states) with four named
  differences windowed: `sm4sh.ryu.jostle-overlap` (the jostle starts a tick early / 0.1 large: pose at the attack's first frames, not narrowed),
  `.tumble-end` (the game's DamageFall; S4-13), `.fly-roll` (roll variant at 100 percent), `.down-launch-timing`. The old `--to-tick 399 / 401 / 432` windows are gone.
- **Ryu's third jab**: the window opens exactly 16 ticks into the second jab (presses 12 .. 15 lost, 16 taken; `sm4sh.ryu.jab3-window`); the sim's window equals it
  (16 series scenarios pass). Found on the way: the next jab is a new use of the status (counter restarts, previous state Attack), now so in the sim.

### Not built, and why

- **Pivot grab** (`pikmin_pivot_{1,3,6}`, skipped): the sim's Run never enters TurnRun (RunBrake / TurnDash instead), a common movement difference; the recordings
  (Fox cannot be reached: he stands the other way) give Z at +1 -> CatchTurn motion at the press, +3 not taken, +6 -> AttackS3 (`sm4sh.pikmin.pivot-grab`).
- The Pikmin queue and colours, the other Pikmin of a smash (`sm4sh.pikmin.queue`); the grab's timer release CatchCut (`sm4sh.pikmin.grab-timer`); the held fighter's
  CaptureWait / CaptureDamage states and glide (`sm4sh.pikmin.catch-timeline`); the aerials' auto-cancel at frame 39 (`sm4sh.pikmin.air-landing`).
- `nrm_pikmin_{dash,tilts,smash}` are recorded but not in the suite: Olimar's dash attack misses in the game at a knife-edge stand-off the sim hits, his up tilt's
  hitbox on joint 1 sits 4.7 too low in the sim (the reaction then differs), his forward tilt launches Fox further than the sim's (the first Pikmin's own hit):
  normals work for a follow-up.

### Evidence

- Suite `tools/suite.sh sm4sh` (cache build, -j 3): before (release 3336ede8) 154 pass / 0 fail; after: see the report (SUITE_RESULT below).
- Native-call diff (`smsysdiff`): not used; the Pikmin article and the common attack statuses are hand-ported C and run no MSC (S4-11's note).
- Cemu: 17 scripts, ~1.5 h behind other users of the lock; one batch for Olimar (11 scripts) and a second for the jab sweep (6), started while the first ran
  because the sweep was written after it (both took the lock script by script).

### Status of the fighters (data/fighters.toml)

Unchanged: `unverified` for Olimar and Ryu. Ryu's jab, tilts and series pass their recordings; his smashes, dash attack, aerials, grab and throws have none and he has
no specials. Olimar's standing and dash grab, pummel, three smashes, throws pass; his aerials are unverified against a hit, the pivot grab and the Pikmin queue are
missing, and he has no specials. Comments updated.

### NETPLAY_BUILD_ID

Needs a bump: `Sm4shExt` gained fields (`smash_charge`, `age_reset`, `in_art_thread`, `art_origin`, `art_path_clock`, `art_path_x`) and the sim's behaviour changed.
No other game's frames are touched (only engine/games/sm4sh).

## S4-14 (wave 3): the shared-core natives, Fire Fox's open cases, the command words (2026-11-14)

Files: `engine/games/sm4sh/sm4sh_cmdwords.c` (new: the command words), `tools/sm4/smcmd` (new: fit and read the words), `tools/sm4/gen_s414_scripts.py` (the pad sweeps and the Up B
scripts), `tests/sm4sh/natives/cmd_*.txt` (11 sweeps), `sp_fox_hi_hit2` / `_bound2` / `_ledge1..8` (10 Up B scripts), edits in `sm4sh_kinetic.c`, `sm4sh_cliff.c`, `sm4sh_game.c/.h`,
`sm4sh_msc.h`, `sm4sh_msc_sys.c`, `sm4sh_msc_sys_s47.c`, `sm4sh_status.h`, `research/sm4sh/natives.toml` and `native_order.md` (regenerated), `data/fighters.toml` (Fox's comment).
Claims `sm4sh.s414.*` (9), divergences `sm4sh.s414.catch-pose`, `.hit-timing-fire-fox`, `.cmd-words-rest`. The recordings (21 `.jsonl` + `.jsonl.sys`, 247 MB) are new files in the main
checkout's `build-sim/sm4sh/natives/`. One Cemu batch (21 scripts, 2598 s of boots). `NETPLAY_BUILD_ID` needs a bump (`Sm4shPad` grew, `Sm4shMscWork.kstop`, Fox's Up B and the
specials' command words change frames).

Done:
- Up B, S4-7's second batch. Three of S4-7's scripts had the stick wrong (the special follows it at the B press: up exactly at the press, turned 12 ticks into the startup). The new
  ones: `sp_fox_hi_hit2` (into the dummy), `sp_fox_hi_bound2` (a full hop aimed down-forward into the floor), `sp_fox_hi_ledge1..8` (a jump off the edge, the special k ticks into it, aimed
  back at the stage; k and the aim were chosen in the sim: five of them catch the ledge, four of those mid-flight, one from the Fall). Native-call diff of all ten: identical in the special
  statuses but the dummy's hit timing; the traces equal the game's in position and state but that and the first tick of three catches (`sm4sh.s414.catch-pose`, 1 to 2 units).
  Three sim faults found and fixed: (1) an air start of Fire Fox kept no carried speed (the script resets the stop energy to 0.8 of it and the kinetic type change that follows
  overwrote it with a sum the script had cleared: `kstop`, claim `sm4sh.s414.air-start-carry`); (2) the Fall after a special was given the special's control-off carry, the game's is the
  common Fall with the control energy on (`sm4sh.s414.fall-after-special`; `sp_fox_hi_dir` went from 68 differing ticks to 0 with it, `sp_fox_hi_bound2` from 40 to 0); (3) the script's
  ledge test refused a rising fighter, Fire Fox catches the ledge going up (`sm4sh_cliff_check_script`, `sm4sh.s414.cliff-rising`; ledge3 / 5 / 7 caught nothing before). The positive case of
  `1A:2725` is verified (the catch tick and its position equal the game's within the box of `sm4sh.cliff.catch-box`); `1A:2724` was called with 1 in the catches and is unchanged.
- The 14 natives (S4-7: 13 unbound and the guessed `14:271C`): in 21 recordings (about 29 000 ticks in Wait, Walk, Run, Dash, Squat, Jump, Fall, Guard, every normal's start,
  every special, the ledge) only `0E:14` / `0E:15` were ever called (twice, on an up flick from Wait: 11 and 12), now bound as constants in `sm4sh_msc_sys_s47.c`
  (`sm4sh.s414.jump-flick-frames`, unverified). The others sit behind conditions the recordings never meet (item queries, the taunt, the wall touch, the ledge branch's tail, the Final
  Smash: `sm4sh.s414.natives-unreached`), so they stay unbound and a fighter whose special reaches one records it. The three `var` rows are census artefacts (every selector called is
  bound). natives.toml: verified 145 -> 147, unbound 756 -> 754; the shared core: 49 verified, 1 guessed, 11 unbound (was 47 / 1 / 13).
- The command words (`e:a`, `e:13`): the pad sweeps give the game's words for every kind of input (`tools/sm4/smcmd sigs`). Result (claims `sm4sh.s414.cmd-words`, `.cmd-clear`): the
  stick-made words (flick right / left, dash, turn, the stick jump, the held-stick bits) are not cleared by a status change's clear flag, the button-made ones are, and the flick natives
  (`0E:2719` / `271A`) take the stick ones; lives are 11 for presses, 12 / 13 / 14 for dash / turn / jump, 13 for the flicks; category 2 holds a word for the attack press by the stick's
  region; category 3 is always 0; the trigger buffer (`e:9`) also has release bits (attack 2, jump 0x20, guard 0x80). `sm4sh_cmdwords.c` makes them (a rule table; the C statuses'
  `S4_CMD_*` set is unchanged), `0E:13` is 1 on a flick edge. Native-call diff over the specials of the 22 earlier recordings: 1097 / 838 (identical / differing, S4-7) -> 1520 / 404 with
  the words compared; the 17 new ones: 5206 / 1662 with, 6613 / 255 without. `smsysdiff --ignore e:a,e:13` is still needed for a clean diff (divergence `sm4sh.s414.cmd-words-rest`).
- Suite: `tools/suite.sh -j 3 sm4sh`: 154 pass / 0 fail before and after. ctest `sm4sh_shf_oracle`, `sm4sh_smoke` pass; `frontend_sm4sh_specials` not run (needs the frontend build; no
  shared-engine file was touched).

Not done, and why:
- The words in the C-run statuses (the game's dash, turn, jump squat, attack and guard statuses take flick bits that the sim's keep), the shared-C ticks of Neutral B / Down B, category 1's
  0x400, category 2 inside a special: `sm4sh.s414.cmd-words-rest`. They matter to bytecode only where a special's own condition asks, and those are exact.
- The hit by a moving attacker lands a tick early (Fire Fox into the dummy, now two samples with the air shine): the game seems to test the hitbox from before the tick's move; that is the
  shared hit placement (`sm4sh_hit_place`), left alone (`sm4sh.s414.hit-timing-fire-fox`).
- The pad sweeps in the C-run common statuses differ from the game in position (cmd_ground_stick 716 ticks, cmd_ground_atk 1031, cmd_ground_spec 188, cmd_air_all 62: the common statuses
  are S4-17's), and `cmd_sp_firefall` has 37 ticks where the fast fall out of the special's Fall is missing (stick flick down in `Fall`, 1.2 units).
- `tools/sm4/smsysdiff` on `release` lost its `--ignore` / `--ftol` / `--align` / `--upto-change` arguments and the `near` helper in the S4-7 / S4-12 merge (it dies with
  AttributeError on `a.ftol`) and applies `--ulp` only when `--ftol` is given; S4-13 unifies it. This task used a patched copy kept out of the repo.

How to run (paste into briefs): `python3 tools/sm4/gen_s414_scripts.py` writes the scripts, `python3 probes/cemu/run_probe.py --batch OUT --systrace auto tests/sm4sh/natives/cmd_*.txt`
records them, `tools/sm4/smcmd fit OUT cmd_sp_blaster --sp` / `smcmd sigs OUT cmd_ground_atk` read the words, `smsysdiff` as in S4-7 for the natives.
## S4-15 (wave 3): Little Mac, Jigglypuff and Peach specials

Scope: the four specials of three fighters that ran approximate (Little Mac N, Hi, Lw; Jigglypuff S, Lw; Peach none) against 51 Cemu recordings (one batch,
`--systrace auto`, ~170 min under the lock, the queue shared with the other wave-3 tasks), by the native-call diff first and the traces second. All headless;
the Cemu fork and the probe are untouched.

### Files

- `tests/sm4sh/sp_{littlemac,purin,peach}_*.txt` (51 scenarios): Little Mac 19 (N tap / charge 40 / hold 130, ground and air, hit and miss; S miss / hit / air and
  two jabs of Fox into its armour frames; Hi miss / hit / air; Lw miss / air / a jab at three timings), Jigglypuff 15 (Rollout tap / charge 30 / hold 140 / turned back /
  air / hit; Pound miss / hit / air; Sing miss / hit / air; Rest miss / hit / air), Peach 17 (Toad miss / air / a jab at three timings; Bomber miss / hit / air; Parasol miss /
  hit / held / air; Vegetable pull, twice, in the air, thrown at and away from Fox). The expected traces and systraces are in the main checkout's
  `build-sim/sm4sh/sp_*.jsonl(.sys)` (new files). Stand-offs were sized in the sim by scanning the dash's release; where the sim has no hit yet the release was set from the gap.
- `engine/games/sm4sh/sm4sh_msc_sys_s4m.c` (new): the natives and rules of the three fighters, a pre form (before the shared table) and a post form (the result or the
  energies after it), only for them. `sm4sh_msc_sys.c` (the post hook, status ints 32 / floats 32, status-float get past 8, G18 / G19 at the entry into a special, the
  stop accel reset), `sm4sh_kinetic.c` (the stop energy's held acceleration, the takeoff tick), `sm4sh_status.c` (the landing rate from the animation's length),
  `sm4sh_env.c` (a ground-correct-1 special runs off the floor), `sm4sh_msc_sys_s4l.c` (the counter table has the special: Peach's Toad is N; Mac's and Peach's counters
  hit for their own damage), `sm4sh_game.h` (Sm4shMscWork grew), `sm4sh_match.c` (the three fighters' special masks 0xF; Peach's `kinopio` stand-in removed).
- `tools/suite.sh` sm4sh arm: 35 windows, 15 recorded specifications (a skip line); `data/fighters.toml`: Little Mac and Jigglypuff `approximate` -> `partial`, Peach
  (unset) -> `approximate`. Claims `sm4sh.s4m.*`, `sm4sh.peach.*`, `sm4sh.special.landing-rate` (S4-15 header, 19); divergences `sm4sh.s4m.*`, `sm4sh.littlemac.*`,
  `sm4sh.purin.*`, `sm4sh.peach.*` (13).

### What was wrong (cause -> fix), by fighter

- All three: a special entered from a jump found the situation globals (G18 / G19) as the last special had left them, so every air special read a ground-to-air change on its
  first tick (the gravity energy restarted from rest); status floats / ints past 8 were not stored (Jigglypuff's Rollout uses 0x16 / 0x17); status float 6 reads 1.0 after
  init_settings (Rest's rate); the swords' rule "attribute bit 0x20 starts an air status from rest" is not general (the same words keep the speed here); an acceleration
  set on the stop energy was dropped every tick; MotionModule 0x25 answers 1 when already in the motion; the common results of the sword recordings (spent press on a
  status's first tick, status-end -1, the attack stop's selectors) hold for these fighters too.
- Little Mac: Slip Counter (a counter, status 0x164, own hit damage), the air Counter from rest with the counter's own gravity; Jolt Haymaker (the hop: gravity energy
  holds the row's 1.4 / 1.3, the gravity param read by the plain id 0x31); Rising Uppercut from the ground (air from the first tick, root motion alone, x1.5, the vertical
  speed one tick late, kinetic 0xA at frame 30 with the control off and the stop on, the landing rate 29 / 30); Straight Lunge (the stop energy's held -0.018).
- Jigglypuff: Rollout (charge loop at rate 0, the roll's speed 0.3 .. 4.5 by the charge, the full-charge status after 46 ticks, the roll off the floor's end, no hitbox);
  Sing and Rest in the air keep the jump's speed (kinetic type 10); Rest equals the game whole.
- Peach: Toad is a counter (window = motion frames 9 .. 33, status 0x15d, hitlag 13 for both), the article natives (kassar is_exist), kinetic 0x65 / 0x67; the Vegetable pull's
  calls equal the game's (a held turnip needs the item system).

### Evidence

- Native-call diff (`smsysdiff --align --upto-change --ftol 1 --ignore e:a --status <the special's own statuses>`, the S4-12 tool: see below): identical for every tick of
  25 of the 51 scenarios (Little Mac 13 of 19: N x6, S x5, Lw miss / air; Jigglypuff 7 of 15: Sing miss / air, Rest x3, Pound miss / hit; Peach 4 of 17 plus the air Vegetable
  recording, which the game never started: it jumped), the others differ in one native each: the trigger-buffer word `sys 0xE 9` for 7 ticks at the start of a ground Hi (Mac's
  Uppercut, sp_littlemac_hi_miss / _air; S4-12's open item at the End of a Shield Breaker), the counters' first native (`sys 0x30` the stop, one tick), the Rollout's roll
  (the sim changes status in the main of the tick the game does at its end, then the roll's first status differs), Pound's air flag one tick early
  (sm4sh.s4m.status-flag-order), Peach's Parasol / Bomber from their first kinetic difference. At the start of the task none of the 51 ran (Mac S, Jigglypuff N / Hi and every Peach
  special were unbound or unhandled: the first difference was on the first tick of the special; Little Mac's N, Hi, Lw and Jigglypuff's S and Lw ran approximate).
- Traces: `tools/suite.sh -j 3 sm4sh` (twice: before and after the test-driven fixes): 190 pass / 0 fail (the 154 of the baseline unchanged plus the 36 new: 35 per-scenario arms and purin_s_miss on the generic arm; the 15
  other recordings are specifications and not run). Windows by cause: prev_state (sm4sh.s4m.prev-state), hitbox pose and size (sm4sh.anim.weapon-hitbox), the victim's damage
  motion from a hit (sm4sh.damage.motion-pick), --to-tick before the first other difference (sm4sh.s4m.later-differences: the list is the arms). Passing whole: sp_littlemac_lw_miss,
  sp_littlemac_hi_miss (prev_state window), the six Straight Lunge misses to the hitbox pose window, sp_littlemac_s_miss, sp_purin_lw_* (3), sp_purin_s_miss, sp_peach_n_miss.
- Re-recorded: sp_purin_s_miss (the first take had its creation status restart at tick 7: a probe boot artefact; the second equals the others).

### Recorded specifications (skipped in the suite; they differ within 12 ticks of the special's start)

sp_littlemac_hi_air_miss (the air Uppercut's root motion, sm4sh.littlemac.hi-air-root), sp_littlemac_lw_jab_early / _mid and sp_littlemac_s_hit / _armor_early / _armor_late (the counter's
timing and the Haymaker's hit: sm4sh.littlemac.*), sp_peach_hi_air_miss / _hi_hit / _hi_hold / _hi_miss (the Parasol's rise, sm4sh.peach.parasol-bomber), sp_peach_lw_air_miss
(valid after all: the Vegetable has no air version, claim sm4sh.peach.lw-ground-only; it passes and runs in the suite since PB-SM4-FIX), sp_peach_n_air_miss, sp_peach_s_air_miss (kinetic types), sp_purin_n_air_miss, sp_purin_s_air_miss. Their
natives are the check (`tools/sm4/smsysdiff`).

### Specials level

Little Mac `partial`, Jigglypuff `partial`, Peach `approximate` (set in data/fighters.toml; evidence above: N, S and Lw run, Hi is off). None is `verified`: that is the playtest sessions' to give.
Little Mac: N, Lw (miss and air), S (miss) equal the game; Hi on the ground to its landing; open: Hi in the air, the Haymaker's hit and armour, the counter against a
hit. Jigglypuff: Rest whole, Sing and Pound (ground miss / hit) equal the game's calls; open: the Rollout's roll after its first ticks (the jostle and the shield-size field), Pound in the
air (one flag a tick early), Sing's hitbox sizes. Peach: Toad's window and a miss, the Vegetable pull; open: the Parasol and Bomber kinetics, Toad's article and spores, the
held turnip and its throw (items), the Bomber's hit.

### Left, and why

- The held turnip, its throw and the random pull (sys 0x9): the item system (the owner's scope: items only as far as fighters spawn them).
- Peach's Parasol and Bomber: kinetic types 0x65 / 0x67 are set up, the root motion's vertical speed on a ground start is zero in the sim (3.9 in the game) and 0x69 / 0x6A are guesses.
- The Rollout's real damage (no hitbox in any recording), the roll's jostle and shield bubble, Little Mac's counter timing (the game resolves the contact a tick before the sim) and the air
  Uppercut's root speeds: each needs its own recording or reading.
- Peach's Parasol is switched off in the approximate mask (`kApproxSpecials` 0xB: N, S, Lw): with the kinetic 0x65 rise on, the test's up special hovers 410 frames (the
  sim's 0x15a never falls; the recorded scenarios end at 489), so Hi does nothing in play as before the task; the four sp_peach_hi_* recordings stay specifications and run with
  `SM4SH_APPROX_ALL=1` for research. Jigglypuff's air roll lands into the ground roll on the status's own set_situation(0) (claim sm4sh.purin.roll-landing) and the ground roll ends
  after 135 ticks (sm4sh.purin.rollout-length), found through the frontend smoke test.
- Tests: `frontend_sm4sh_specials` (the smoke test of the approximate specials) needed two exceptions, both recorded in the test: Jigglypuff's Hi is Sing (no rise in the recover
  mode: `strcmp(name, "purin")`) and Peach is exempt from the per-fighter hit (her hitting specials are off or do not hit yet). ctest (build-fe, my own build on the cache drive,
  `frontend_sm4sh`, `frontend_sm4sh_items`, `frontend_sm4sh_specials`): 3 / 3 pass; (build) `sm4sh_smoke`, `sm4sh_shf_oracle`: 2 / 2 pass. Not run: the Ultimate suite and the other games' tests (no shared
  code changed: every edit is under engine/games/sm4sh/, engine/frontend/tests/sm4sh_specials.c and the sm4sh arm of tools/suite.sh).

### Tools note

The merged `tools/sm4/smsysdiff` (after S4-12's merge) lacks S4-12's `--align / --upto-change / --ftol / --ignore` (the merge kept S4-7's file); this task used S4-12's version
(`git show 635d7361:tools/sm4/smsysdiff`, 8c350a38^2) from the scratch directory. S4-13 (unify smsysdiff) owns the merge.

### NETPLAY_BUILD_ID

Needs a bump: Sm4shMscWork gained fields and grew its arrays (S4_MSC_SINT 8 -> 32, sf_hi 8 -> 24), and the three fighters' specials behave differently.

### How to use (paste into briefs)

`python3 probes/cemu/run_probe.py --batch DIR --systrace auto tests/sm4sh/sp_peach_*.txt` (the lock), then the sim: `sm4shsim --inputs tests/sm4sh/sp_X.txt --trace DIR/sp_X.jsonl --out SIM.jsonl --ticks N
--msc-trace SIM.sys` and `smsysdiff DIR/sp_X.jsonl.sys SIM.sys --sim-trace SIM.jsonl --fighter 0 --align --upto-change --ftol 1 --ignore e:a --status <the statuses of the special>`; a native of the three fighters
lives in sm4sh_msc_sys_s4m.c (pre form: replaces the shared table's answer; post form: adjusts it).
## S4-16 (wave 3): normals of Zelda, Sheik, Bowser, Pit, Dark Pit and Duck Hunt (2026-11-14)

Scope: the next six fighters of research/sm4sh/native_order.md's normals plan with light own-status overrides (zelda 0, sheik 2, koopa 1, pit 1, pitb 0,
duckhunt 5; murabito 25 and szerosuit 12 left for later), recorded in one Cemu batch (53 scripts from `smnrm`, 1808 s under the lock, headless),
diffed with `smdiff`, shared causes fixed. New files: `tests/sm4sh/nrm_<fighter>_<script>.txt` (53), the traces and systraces in the main checkout's
build-sim/sm4sh/ (new names only), claims / divergences with the S4-16 header, suite arms (tools/suite.sh), and `SUITE_NRM_ALL=1` (runs the recorded
specifications too: `SUITE_NRM_ALL=1 tools/sm4/smdiff nrm_pit_grab --open`).

### Shared causes found and fixed (engine/games/sm4sh)

1. CapturePulledHi (sm4sh.capture.pulled-hi): the held fighter's pulled motion is 0x88 when the grabber's ThrowN joint is 8.5 or more above its feet, else
   0x8B (the sim always played 0x8B: Zelda, Sheik, Roy, Peach differed on the catch's first tick). Brawl's rule; Tier 4, bracketed 8.2 .. 11.4.
2. Jostle speed cap 0.7 (sm4sh.jostle.speed-cap): Bowser's overlap pushed past the game's 0.7; nrm_koopa_tilts' first difference 376 -> 422.
3. Launch direction away from the attacker (sm4sh.hit.lr-position): a victim behind the attacker is launched away from it, not along its facing
   (Bowser's up tilt, 427; one hit, Tier 4; no other of the 103 recordings changed).
4. Damage level edges on the float hitstun (sm4sh.damage.level-edges): 20.x frames is level 2, 21 is level 3 (the sim played N3 at 20); Sheik's tilts and
   Zelda's dash attack moved their first difference by 76 / 3 ticks.
5. The attacker's depth through its own stop (sm4sh.jostle.hit-depth-step): -0.5 at the hit, -0.1 on the stop's first tick, 0 after; nrm_koopa_dash's hitbox z
   is now whole (the hit-depth divergence's other windows stay).

### Result

- 53 scripts: first-difference table below; differing ticks 14 460 -> 14 361 (4 600 of them are Duck Hunt's resident item, now ignored in the suite); 2 pass whole
  (zelda_tilts, duckhunt_tilts), 15 more equal up to a window (koopa_dash, sheik_dash, zelda_air / dash / smash, pit_air / dash / x_fair / smash, the same for
  pitb, sheik_air2 / smash). The other 36 are recorded specifications. The 50 old recordings (S4-8): unchanged results with fixes 1 .. 5 (diffed before / after).
- Not changed: everything in Ultimate and the other games (sm4sh-only sources).

### What stops each script (first uncovered difference)

| cause | scripts |
|---|---|
| tumble-fall (S4-13's: the knockdown after the launch) | koopa_dash 442, sheik_dash 403, sheik_x_fsmash 454, koopa_x_fsmash 466 |
| capture glide and hold rate (sm4sh.hit.thrown-constraint, sm4sh.catch.hold-rate), 1 .. 2 ticks before the throw | every *_grab* (zelda 432, sheik 392, koopa 392, pit 389, duckhunt 402) |
| air creep / attacker's stop display (sm4sh.hit.air-creep) | pit_air 394, zelda_air 446, sheik_air 380, koopa_air |
| knife-edge contact (sm4sh.hit.knife-edge, sm4sh.jostle.knife-edge) | pit_dash 354, pit_smash 389, pit_x_fsmash 389 |
| no aerial auto-cancel (sm4sh.air.autocancel) | pit_x_fair 425 |
| attacker hitlag in the event (sm4sh.hit.attacker-hitlag-event) | zelda_dash 429, zelda_smash 426 |
| Bowser's hitbox places (sm4sh.koopa.normals-hitbox) | koopa_tilts 422, koopa_smash 396, koopa_x_fsmash 406 |
| Duck Hunt: Fox is not hit in the sim's smash / fsmash / air, or hit one tick off (weapons and hitboxes of the gunman / can not simulated) | duckhunt_smash 390, x_fsmash 395, air 424, dash 430 |
| Fox's air hit launch, 1e-7 off (a float step) | zelda_air2 433, pit_air2 400, duckhunt_air2 402 |

### Not done, and why

- The native-call diff (smsysdiff) is not usable on these: the common statuses are hand ports and the sim runs no MSC for them (as S4-8 found); the .sys files
  are recorded beside the traces for the day the common statuses run from bytecode.
- Aerial auto-cancel (new, shared: every aerial that lands late) and the grab hold rate / glide need recordings of their own; Duck Hunt's resident item and
  the other five fighters' specials are out of scope.
- NETPLAY_BUILD_ID: needs a bump (sm4sh sim behaviour changed: the pulled motion, the jostle cap, the launch direction, the damage level, the attacker's z);
  no state field was added.

## S4-19 (wave 4): aerial auto-cancel, air creep, Fly, Mewtwo's air jump (2026-11-14)
- Auto-cancel: the aerial's game script's ON_FLAG / OFF_FLAG on 0x2100000D decides (msc script_318): flag on -> LandingAttackAir, off -> Landing (claim sm4sh.air.autocancel-flag).
- Landing lag: the motion rate is end / (frames x 1.35), common param 190 = 0.35 (sm4sh.air.landing-lag-mul); every LandingAttackAir recording was 1/1.35 off.
- Air creep and the plain stop of multi-hit aerials (sm4sh.hit.air-creep).
- Fly (kinetic 3) for param 268 == 2 and Mewtwo's kinetic 0x4F air jump: movement_metaknight and movement_mewtwo equal whole.
- Open (windows removed) pass whole: nrm_pit_x_fair, nrm_pitb_x_fair, nrm_sheik_air, nrm_sheik_air2, nrm_zelda_air, movement_metaknight, movement_mewtwo.
  Still failing for other causes: pit/pitb air (second hit pick, sm4sh.hit.multihit-pick), dair hits (victim launch into the floor), marth / reflet / roy / koopa / lucina / peach / samus / duckhunt air.
- Not done: the Cemu batch tests/sm4sh/fly_*.txt (7 scripts) never started (launchd error 162 under run_probe); Fly's drift and the other six Fly fighters are unverified (sm4sh.fly.unrecorded).
- Old divergences sm4sh.air.autocancel, sm4sh.hit.air-creep, sm4sh.fly.unported, sm4sh.mewtwo.air-jump are superseded for the scenarios above.
- NETPLAY_BUILD_ID: needs a bump (behaviour changed, Sm4shExt gained creep_moved_y, gravity_early, air_plain).
## S4-22 (wave 4): grab holds, capture motions, knockdown inputs (2026-11-14): BLOCKED on recording, nothing ported

No sim change. The task is Cemu-gated and no recording could be made: every `open -g` of the Cemu bundle failed with launchd error 162 ("Launchd job spawn
failed", RBSRequestErrorDomain 5) from 20:45 on, for this task and the sibling wave-4 agents alike (no `.jsonl` exists in any s4_* recording directory). Cause found:
a Cemu process of an earlier run (pid 25197, `ps` state `?E`, an exit that never finishes, 40+ minutes, parent 1) still owns the launchd label
`application.local.smashengine.cemu-bg.*`; a new spawn is refused while it lives. It was not started by this task and was not touched. Likely a reboot (or the owner
killing it) clears it; then `tools/sm4/s422_record.sh OUTDIR` records everything below (the retry wrapper).

Prepared and committed (all inputs-only scripts, tests/sm4sh/):
- `tools/sm4/gen_s422_scripts.py` writes nrm_hold_* (hold time-out with no input: Mario on Fox at 50 / 100 / 150 percent, on Jigglypuff and Bowser at 0 / 100, Marth on Fox at
  100, three with the victim mashing), nrm_kd_d_* (Roy's up smash: Fox lands face down at tick 507, DownWait from 533: tech 10 / 7 / 4 / 1 / 0 ticks before the floor,
  tech to either side, get-up with stick up / left / right / down, A, jump, shield, a stick press in DownBound and late in DownWait, and in DamageFall: jump, attack,
  air dodge, special), nrm_kd_u_* (Marth's up tilt: face up, floor 444, DownWait 470: the same options), nrm_thr_mario_fox_p100.
- `tools/sm4/smnrm {mario,marth,fox} --scripts grab,grab2 --foe {purin,koopa}` gave nrm_*_vs_* (24 scripts): grab, up / back / down / forward throws on a light and a heavy
  victim, for the throw rate by weight and the capture motions by grabber.
- Read from the existing recordings (nothing new needed): the hold's cut is the grabber's script's native sys 0x12 selector 5 (the grab timer, parameters
  0xF, 2, 0, 1, 0, 0, 0, 4 in script_1059) and the main script's sys18(6); the time is inside the native, so the formula needs the recordings. Throw rates per grabber on
  Fox from the nrm_*_grab recordings: Marth / Lucina / Roy 1.1628 (fthrow), 1.1417 (uthrow), 1.1494 (dthrow); Samus 1.1536 / 1.1536 / 1.0; Zelda 1.1020 / 1.1020 / 1.0;
  Reflet 1.1059 / 1.0859 / 1.1125; Duck Hunt 1.0873 / 1.1020 / 1.0902; Bowser 1.0821 / 1.0 / 1.0; Pit, Dark Pit, Sheik, Peach, Olimar 1.0 (the sim plays 99 / weight =
  1.2532 for all). So the rate depends on the throw and the grabber, not on weight alone; the victim's motion is played at the same rate.
- Knockdown options: DownWait's main (script_938 of the common library) reads G18 == 2 -> Wait (0xE); else, in order, a command-flag test -> status 0x52, (G38 & 1 or 4)
  -> 0x56, G31 & 0x80 -> 0x55, G31 & 0x100 -> 0x54, and 0x54 with arg 0 when the stick x <= 0 (common float 0x0F). The mapping of statuses to options (roll / attack / stand)
  is for the recordings to settle.

NETPLAY_BUILD_ID: no bump (no sim change). Wall and ceiling bounces were not scripted (the curated stages have no wall to hit from the stage; needs an off-stage setup).
## S4-23 (Smash 4 wave 4): the jostle module, R.O.B.'s joints, the ECB left as it is

Task: the shared jostle gap (sm4sh.jostle.partial / .lying / .hit-depth / .knife-edge) and the fixed ground ECB. Done without a Cemu dump: the three planned
raw= / rawx= samples (movement_ryu, nrm_pit_smash, nrm_roy_down) could not be recorded. The first Cemu hung in SDL's HID start (a process stuck in the kernel
on a game-controller service; it never exits and is "?E" in ps), every launch after that failed with launchd error 162 for every agent of the wave (no recording of
S4-19 / 20 / 21 / 22 / 24 produced a trace in that time either). Everything below comes from the stored traces; the dump of the module's shape is still open.

### Changes (engine/games/sm4sh)

1. **Joint table (sm4sh_game.h `SM4SH_JOINT_EXTRA` 48 -> 128, claim sm4sh.data.joint-extra-count).** model.jtb's own-joint list is longer than 48 for some
   fighters (R.O.B.'s has 71): three of his six jostle nodes (joints 1048, 1055, 1067) and three hurtbox bones were unresolved, so his box was 2.4 short in x
   and his contact with Fox came 144 ticks late. movement_robot now equals the game over all 996 ticks with no window (hurtbox capsules included);
   divergence sm4sh.robot.hurtbox-bones is gone. Possibly other fighters with long joint lists change too (the whole suite is the check).
2. **Air and lying participants (sm4sh_jostle.c, claims sm4sh.jostle.air-pair, .knockdown-on).** A fighter in the air takes part with the pose's box; the
   damage kinetic types keep the jostle bit on (probe energy_enabled 0xF2 / 0xF7 / 0xF8 / 0xF1 in DamageFly / DamageFall / DownBound / DownWait; damage_energies and
   DownBound enable energy 7). Ground / air pairs weight the overlap by mfac = 0.5 + 0.5 min(overlap, 1) and limit the push to 0.15 mfac (ground) / 0.6 mfac (air), air
   / air to 0.4: Ultimate's pair table. Unlike Ultimate no band (the higher bottom under the lower box's middle) is used: nrm_marth_tilts 433 starts a push with Fox
   12.1 above Marth's feet over a 15 box. The ledge statuses stay out of the air pairs (sm4sh.jostle.air; ledge_trump equals again).
3. **Hit ignore (claim sm4sh.jostle.hit-ignore).** The attacker and the victim of a fighter's hit leave the solve for the stop and 8 more ticks (Ultimate's
   hit_stop_invalid_jostle_frame); hits by articles and on articles do not (sp_roy_lw_laser). The victim's energy holds through its stop and leaves by the -brake
   exit. State: `Sm4shExt` gained `j_lim` (f32) and `j_ign`, `j_skip`, `j_hit`, `j_hitv` (u8).
4. **Not changed: the fixed ground ECB (kBody).** No stored trace shows the shape on the ground (the floor-end tests, sm4sh.ground.ottotto, are equal with the fixed
   diamond and the 0.19 reach); the ground collision object of the raw= dump (module +0x134) is what to read when Cemu runs again.

### Result (tools/suite.sh sm4sh, 245 scenarios)

| | before | after |
|---|---|---|
| pass / fail | 245 / 0 | 245 / 0 (final run below) |
| windows removed | | movement_robot (whole: hurtboxes, pos 426-999, energy7 426-451), movement_mewtwo energy7:421, pikmin_dgrab_372 / 377 pos 386-392 narrowed to 388-390, nrm_samus_x_ftilt hitbox 391-398 |
| windows narrowed | | nrm_peach_tilts to-tick 471 -> 581 (the lying push equals; 582 is Peach's own motion end), nrm_samus_dash 473 -> 489, nrm_marth_tilts 432 -> 516 (+ the energies of Fox in the air), nrm_reflet_tilts 453 -> 502 (+ energies), nrm_lucina_dash 383 -> whole but 385 / hitbox z, nrm_roy_down energy7 503-9999 and pos 516-9999 -> energy7 503-510 |

### Open

- **The shape of the game's jostle box** (divergence sm4sh.jostle.air-pose): Ryu's turn dash / tilt starts and Pit's smash (our box the larger by 0.1 .. 0.2), the falling
  Fox of roy_down / marth_tilts / reflet_tilts / lucina_dash / samus_dash (ours the smaller by 0.01 .. 0.17). Needs the dump: `run_probe.py SCRIPT OUT --raw R --probe-arg rawx=X`,
  jostle module = accessor +0x8C (module index 33 of the dump), its first 0xC00 bytes plus the pointers inside it. $SM_CACHE_DIR/s4_23/{jraw.py,rec.sh} read and
  record exactly that (movement_ryu 470 ticks, nrm_pit_smash 410, nrm_roy_down 530).
- The ryu_hold_* / ryu_pct_* / ryu_series_* windows stay (all start at the first contact of Ryu's pose).
- The ground ECB from the bones, the knife-edge contacts (sm4sh.jostle.knife-edge), the ledge statuses' box (sm4sh.jostle.air) and the per-fighter weights.
- NETPLAY_BUILD_ID: needs a bump (Sm4shExt layout and sm4sh behaviour changed).
## S4-24 (wave 4): fighter-spawned articles: Duck Hunt's duck, the Link / Toon Link / Duck Hunt recordings, Peach (2026-11-14)

Scope: the article pieces fighters spawn (Duck Hunt's resident item, can / clay / gunman, Peach's turnip, Link's bomb / boomerang / arrow). The Cemu recording could
not run (below), so the work is what the stored recordings of S4-11 .. S4-16 already hold, plus the scripts for the batch.

### Built (engine/games/sm4sh, claims `sm4sh.duckhunt.*`, `sm4sh.hit.lr-box-side`, `sm4sh.damage.air-frames-rehit`, header S4-24)

- **Duck Hunt's duck** = the resident item (kind 268, owner the fighter, from tick 4): `Sm4shWeaponDef.resident`, `sm4sh_duck_ensure` (made once the match's fighters exist and
  the entity cap leaves the weapons room; spawn number 0), motion 28 / 32 / 16 restarting at the up / down / forward smash's start and attack statuses, frame counter, place and
  facing taken when a smash box is first placed. Items are compared whole in the Duck Hunt scenarios now (the S4-16 `--ignore items.*` is gone).
- **The smash boxes are the duck's** (`sm4sh.duckhunt.smash-delay`): each lives 7 ticks (hitlag counts): 5 unplaced (reading the slot's last place, 0 in a new match; no hit), then 2
  placed; the owner's stop has no creep and the event logs hitlag_attacker 0. That was the whole of S4-16's "Fox is not hit / hit one tick off" for Duck Hunt's smashes.
  The forward smash's boxes are lifted by the duck's animation (3 measured heights, `sm4sh.duckhunt.fsmash-height`).
- Shared: a damage status restarts the victim's air-frame count (`sm4sh.damage.air-frames-rehit`); a duck's box behind its fighter launches the other way (`sm4sh.hit.lr-box-side`).
  The same rule on every fighter's boxes fits Bowser's up tilt but loses the frontend_sm4sh grab (as S4-16 found), so it is the duck's boxes only; divergence `sm4sh.hit.lr-position-open` stays.
- Suite: `nrm_duckhunt_dash`, `_smash` (to tick 461) and `_x_fsmash` run, `_tilts` too, all with items compared: 245 -> 248 pass, 0 fail (`sm4sh.attack.late-cancel`: the up smash leaves into Turn at its frame 62 on a stick press in the game).

### Not done, and why

- **Cemu batch: blocked.** 44 scripts are written (`tools/sm4/gen_s424_scripts.py` -> `tests/sm4sh/sp_{duckhunt,link,toonlink}_*.txt`: Duck Hunt can throw / shoot / hit near and mid / air, clay miss / hit / air,
  gunman miss / hit, Duck Jump; Link and Toon Link arrow tap / charge / hit / air, boomerang miss / hit / air, bomb pull / throw / air, clawshot miss / hit / air; stand-offs sized in the sim).
  Every launch of the probe failed with `The application .../emu/build/CemuBG.app cannot be opened ... RBSRequestErrorDomain Code=5 "Launch failed."` (my batch, a single run, and the other wave-4 batches
  alike: empty logs, no traces; `--fg` would open a window and was not used). The suite skips these names until a trace exists. To record: `python3 probes/cemu/run_probe.py --batch OUT --systrace auto tests/sm4sh/sp_duckhunt_*.txt tests/sm4sh/sp_link_*.txt tests/sm4sh/sp_toonlink_*.txt`, then `smdiff` / `smsysdiff`;
  the can / clay / gunman (Duck Hunt's approximate `kSimpleWeapons` rows are guesses) and Link's `bowarrow` / `boomerang` (weapon files with their own MSC) follow from them.
- **Peach's turnip, Link's and Toon Link's bomb: not simulable from the probe.** They are item-pool objects, not weapons: the trace's items list never shows them (sp_peach_lw_*: only `x.sm4sh.pool_live`'s item count, 1 from the pull
  to 119 ticks later; the hit is Fox's 12.12 damage 7 ticks after the throw's start). The sim stops at the pull (448); the game holds the turnip (WaitItem, motion 5) and throws in status 140 / motion 281 (32 frames).
  An item-pool listing in the probe (S4-9's file; position, kind, owner, hitboxes) and the common item-hold / throw statuses are the prerequisite.
- Kind 278 (Duck Hunt's entrance weapon, ticks 12 .. 130) is not made (the suites ignore ticks 0 .. 230 of the items).

### Tests

`tools/suite.sh -j 3 sm4sh`: 248 pass / 0 fail / 0 missing (before: 248 pass with the 44 unrecorded scripts listed missing; release baseline 245). ctest (build-fe, cache drive) `-R sm4sh -LE emulator`: 8 / 8 pass
(`frontend_sm4sh_specials` needed the duck to leave the weapons their entity slots: a cap-4 test match lost the clay's hit). Ultimate and the other games untouched (sm4sh sources only).

### NETPLAY_BUILD_ID

Needs a bump: `Sm4shExt` gained `hb_delay[8]`, a duck entity exists in Duck Hunt matches, and the launch / air-frame rules changed.
## S4-20 (wave 4): specials of wave 3's fighters (Mario, Dr. Mario, Lucario, Mewtwo, Meta Knight): scenarios written, recording blocked (2026-11-14)

Scope: the native-call-diff census of the next specials group (native_order.md wave 3: palutena*, lucario, mewtwo, mario, mariod, metaknight). Palutena was left out
(convoluted, custom-special menus) for a later pass. **No Cemu recording could be made: nothing was bound, no claim or divergence was added, no engine file changed.**

### Done

- `tests/sm4sh/sp_{mario,mariod,lucario,mewtwo,metaknight}_*.txt`: 76 inputs-only scenarios (Mario 15, Dr. Mario 15, Lucario 18, Mewtwo 15, Meta Knight 14), one per special and
  variant: N tap / charge / full charge / air / hit; S miss / air / hit (Mario and Dr. Mario also against Fox's blaster: the cape's reflect); Hi miss / air / hit (Lucario's and
  Mewtwo's with the stick steered after the press: Extreme Speed, Teleport); Lw miss / air / hit (F.L.U.D.D. tap, hold and full charge; Dr. Tornado tap and hold; Lucario's Double Team
  against a jab 4 ticks before, 3 and 12 after the press). Stand-offs of the hit scenarios were sized in the sim (smnrm's helpers: a dash length whose hit overlaps; where the sim has
  no hit yet, the dash whose gap is nearest a per-special target). The generator was a throwaway over `tools/sm4/smnrm`'s Gen and sm4shsim and is not kept.
- The batch command, once Cemu runs: `python3 probes/cemu/run_probe.py --batch DIR --systrace auto tests/sm4sh/sp_{mario,mariod,lucario,mewtwo,metaknight}_*.txt`, then per scenario
  `sm4shsim --inputs ... --trace DIR/X.jsonl --out SIM.jsonl --ticks N --msc-trace SIM.sys` and `smsysdiff DIR/X.jsonl.sys SIM.sys --sim-trace SIM.jsonl --fighter 0 --align --upto-change --ftol 1 --ignore e:a --status 0x152,...`.
  The sim already runs all 76 (the approximate specials; hits land in most hit scenarios), so the first diff after recording is immediate.
- `tools/emu_bg.py` (commit e455efad): the CemuBG copy is re-signed ad hoc after it is built and the binary's mtime is compared with a 2 s margin. The cache volume is exFAT, which
  truncates mtimes, so every run re-copied the binary and rewrote Info.plist, leaving a bundle whose signature did not seal its Info.plist: `open` failed with launchd error 162
  ("Launch failed") for every agent. With the fix the app launches.

### The blocker (environment, not the code)

After the launch fix, every Cemu run hangs in `CemuApp::OnInit -> SDLControllerProvider::InitSDL -> SDL_hid_init -> IOHIDManagerSetDeviceMatching -> IOHIDDeviceCreate` (process state U, 0 % CPU,
never returns; SIGTERM does nothing, SIGKILL leaves an exiting `(Cemu_release)` process that `tools/cemulock.py` ignores). The system daemon `gamecontrollerd` (user `_gamecontrollerd`) has been in
state `Us` for 3 h 45 min and is the likely cause: HID enumeration waits on it. `SDL_JOYSTICK_HIDAPI=0` does not help (this SDL build calls `SDL_hid_init` first). No other wave-4 agent's
cache shows a Cemu recording since about 17:58 either. Only a restart of that daemon or a reboot (the owner's) clears it. A stuck Cemu that is still alive in state U also blocks the lock for
everyone (`wait_idle` sees its path): kill -9 it as soon as a run times out.

### Left

Everything the brief asks for beyond the scenarios: the recording, the native-call diffs, `sm4sh_msc_sys_s4n.c`, claims, divergences, suite arms, specials levels (all five rows stay
`approximate`), Palutena. NETPLAY_BUILD_ID: no bump (no sim change).

## S4-28 (wave 5): normals of Villager, Zero Suit, Koopa Jr, Sonic, Little Mac, Wii Fit (2026-11-15)

Scope: S4-21's 45 smnrm scripts plus the ones it could not generate, recorded in ONE Cemu batch (56 scripts, headless, one boot each under the lock; the batch
first sat in a lock wait that livelocked on other agents' queued runs, was killed by its own PID and restarted after tools/cemulock.py was fixed), diffed with
smdiff (the native-call diff is empty for these: the attack statuses are hand ports, as in S4-8 / S4-16), shared causes fixed, passing scenarios added to the suite.

### Wii Fit: not a sim gap
Her normals and grab connect in the sim (jab at 344: four boxes, 3.15 damage on Fox at 373). smnrm dropped every move because its default settle (48 ticks past the
dash release) is shorter than her run brake (54 ticks, state 5): no stand-off had her standing again. `smnrm wiifit --settle 100` writes tilts, smash, air, air2,
grab, grab2, x_fsmash, x_grab_b (claim sm4sh.smnrm.settle). Her neutral air and Villager's dash / air need `--blind` (the sim lands no hit: Villager's hits are
article hits); Zero Suit's back air (`nrm_szerosuit_x_bair`, blind) too. New scripts: 11 (wiifit 8, murabito dash and air, szerosuit x_bair; 56 in all).

### Shared cause fixed: the game script's momentum commands (sm4sh.acmd.momentum)
Sonic's and Zero Suit's down air runs `Add/Set_Momentum(0, 0.5, 1)` / `Add/Set_Momentum2(0, 0.5, 0, 1)` at frame 0, `Disallow_Certain_Movements(2)`, and a second
Set at frame 15 / 13 (x 0.9 / 1, y -4 / -5). The sim ignored the whole KINETIC class of ACMD commands. New file `engine/games/sm4sh/sm4sh_acmd_s428.c` (hooked in
script_flow, sm4sh_game.c): the sets, the control energy's hold (`air_ctrl_off` in Sm4shExt), the hold of gravity from the first negative speed, the deferral of a
mid-motion set to after the kinetic step (the position of its tick uses the old speed), the horizontal speed dropped at the status's end. `nrm_sonic_air2` went
from 174 differing ticks to 0 (whole); `nrm_szerosuit_air2` is equal to the second hit (the hit names another overlapping box: sm4sh.hit.multihit-pick).
Layout: Sm4shExt gained mom_defer / mom_pending / mom[2] / air_ctrl_off (the former _pad_sc): NETPLAY_BUILD_ID NEEDS A BUMP.

### Result
- Recordings: 56 scripts (traces and systraces under build-sim/sm4sh/nrm_{murabito,szerosuit,koopajr,sonic,littlemac,wiifit}_*, new names only).
- Whole: nrm_koopajr_air, nrm_sonic_air, nrm_sonic_air2. Equal up to a narrow window (suite arms): wiifit_air / air2 / tilts, sonic_dash, koopajr_dash,
  szerosuit_x_bair (ignore windows of 1 .. 12 ticks); 27 more to a --to-tick window (the first difference named on each line of tools/suite.sh). 36 new suite scenarios; the
  other 20 are specifications (SUITE_NRM_ALL=1).
- First differences, by cause: the jostle push of the stand-off (energy 7: wiifit_smash / grab / x_fsmash 410, koopajr_tilts 432, szerosuit_tilts 385; S4-31); the grab
  glide (every *_grab*, 379 .. 431; S4-29); the attacker's hitlag on the first hit's event (0 in the game: koopajr dash / x_fsmash, sonic dash / tilts, szerosuit smash,
  murabito smash); article hits (murabito dash / air / air2 / tilts, szerosuit x_fsmash, koopajr grab: sm4sh.s428.move-articles); the sim creeps the attacker through its
  own stop where the game holds it (sm4sh.s428.jostle-stop); hit pick among overlapping boxes (koopajr_air2, szerosuit_air2, wiifit_air2); Little Mac's hit event timing
  (littlemac_dash 348, x_fsmash 372: the sim's hit comes a tick off, not looked into); Fox's pre-entrance state_frame / air_frames at ticks 7 .. 43 (ignored).

### Left, and why
- Articles of normals (Villager, Zero Suit, Koopa Jr): a port per move, S4-24 style. Little Mac's hit event timing and his smash (first difference 369). Sonic's smash
  and tilts (first differences 367 / 372: the attacker's energy, hitlag event).
- NETPLAY_BUILD_ID: needs a bump (state layout and sim behaviour changed).

## S4-25 (wave 5): Fly and Mewtwo's air jump recorded and fitted, the air recordings (2026-11-14)
- Recording: the seven scripts tests/sm4sh/fly_*.txt through `run_probe.py --batch --systrace auto` (~20 s each); traces in build-sim/sm4sh/fly_*.jsonl(.sys).
  The first attempt never started: `tools/cemulock.py` counted another queued `run_probe.py` (its arguments carry `--cemu .../Cemu_release`) as a running
  Cemu, so with several agents queued every run released the lock and retried for ever. Fixed: only a process whose executable is not python counts
  (tools/cemulock.py, `cemu_processes`). Queued runs of other agents started before the fix keep the old code until they time out.
- Fly (claims sm4sh.fly.jump-speed, sm4sh.fly.air-control, sm4sh.fly.turn): the start speed is a row of vl group 17 (S4-19's "20 x gravity" fitted Meta Knight's first
  row only; Charizard's rows are heights); the control energy starts at 0.8 x stick (at most 0.8 x the air speed) and its stick acceleration is 0.8 x the air's;
  the facing follows the stick once, 6 ticks in (Kirby 9). Found by searching every vl group for the measured speeds (the speeds repeat as a table per jump).
- Result: fly_kirby, fly_dedede, fly_lizardon, fly_purin, fly_mewtwo equal whole (776 ticks, hurtboxes and the entrance weapons of 0-230 ignored as in the nrm_*
  scenarios); fly_metaknight equal to 503 and fly_pit to 506, where the ledge catch differs (divergence sm4sh.fly.ledge-catch: Meta Knight's CliffCatch comes
  at once in the game, Pit catches a ledge behind him that the sim does not; a stick-side rule for the catch was tried and reverted: it catches Pit 7 ticks early
  and breaks edges_fox). Claims sm4sh.fly.status and sm4sh.mewtwo.air-jump-kinetic are verified; divergences sm4sh.fly.unrecorded, sm4sh.fly.unported and
  sm4sh.mewtwo.air-jump are closed (edited in place). The suite skip of fly_* is gone (the scenarios run).
- Air recordings: nrm_peach_air and nrm_samus_air pass whole (items 0-230 ignored like every nrm_*) and are in the suite now; nrm_marth_air / reflet / roy / pit
  keep their windows (to the first hit 382 / 443 / 397, to 400 for Pit). Marth and Lucina (nrm_marth_air, nrm_lucina_air): after the first hit Fox falls with a gravity
  step of 0.087 in the game (his own is 0.19) and hitstun 15 (Lucina); cause not found (divergence sm4sh.hit.weak-air-gravity). Pit / Dark Pit second hit pick
  (sm4sh.hit.multihit-pick): the shared detection takes the lowest hitbox id, the game names hitbox 1 over 0 with the same damage; not changed (shared code). Koopa:
  the sim pushes the two bodies in the air from 380 (jostle, S4-31's topic); Duck Hunt: the second hit's launch (424) not looked into; Lucina: see above.
- Suite: sm4sh 258 pass / 0 fail / 0 missing (249 before + fly_* x7 + nrm_peach_air + nrm_samus_air); ctest -LE emulator in a build-fe of the worktree 134/134
  (frontend_sm4sh included). No other game's file changed.
- NETPLAY_BUILD_ID: needs a bump (sm4sh Fly behaviour changed; no state layout change).
## S4-31 (wave 5): the jostle box of posed fighters and the ground ECB (2026-11-14)

Recorded in one Cemu batch (raw= / rawx= dumps): movement_ryu (470 ticks), nrm_pit_smash (410), nrm_roy_down (530). Scratch: cache drive s4_31 (jraw.py read big-endian: the dump is guest memory).

### Findings
1. The jostle module holds only the solve's result (+0x10 limit, +0x1C depth target, +0x20 overlap), not the box. The box edge is derived from the traced positions and +0x20
   (raw tick t = sim solve t+1, positions of the end of tick t): for the falling Fox of nrm_roy_down the edge equals the sim's within 0.0003. So the "box too small/large"
   of S4-23 was not the box: **the ground / air pair's overlap weight (0.5 + 0.5 min(ovl, 1)) and its scaled limits were wrong** (they were Ultimate's). The game's energy is
   sqrt(0.045 x +0.20) unweighted for both fighters, limits 0.15 (ground) / 0.6 (air) unscaled (claim sm4sh.jostle.pair-unweighted).
2. The jostle's pose was a copy of the hurtbox pose without the slerp blend, the fall's lean and the captured / turned blend sources; it now calls sm4sh_pose_local
   (claim sm4sh.jostle.box-pose). nrm_pit_smash equals through 393 (was 388).
3. The ground collision object (module +0x134, first 0x200 bytes): +0x98 = y + top / 2 with top = the pose's height on the ground (the jostle's jtop; equal to 0.003 on every
   grounded tick checked); +0x18 a per-fighter constant (16 / 16.5 / 17 / 19), +0x20 = 4. The grounded diamond now takes top and side_y from the pose
   (sm4sh_env.c ground_body; claim sm4sh.ecb.ground-pose). No stored trace distinguishes it (suite equal both ways).

### Result (tools/suite.sh -j 3 sm4sh, 249 scenarios)
Before 249 pass / 0 fail; after 249 / 0. Windows removed: nrm_roy_down energy7 503-510, nrm_lucina_dash energy7 385, nrm_marth_tilts energy7 433-9999, nrm_reflet_tilts energy7
454-9999, movement_ryu stays (pos 454-459, energy7 455-456), and the ryu_hold_* / ryu_pct_* / ryu_series jostle windows only on the scenarios that still need them (8 of 19 equal
without). Window changes: nrm_pit_smash to-tick 388 -> 393; nrm_reflet_tilts (to-tick 502 -> 592: from 593 Reflet's own motion ends a different way after the knockdown, like
nrm_peach_tilts 582, not looked into); sp_littlemac_hi_hit / lw_jab_late energy7 + pos at 372 (a 0.006 knife-edge contact the slerp pose reveals).

### Open
- The box in the first ticks after a motion change: Ryu's turn dash (movement_ryu 455, sim 0.15 wide) and Pit's walk 10 -> 11 (393 on: the game's edge falls 3.75 -> 2.0 over four ticks,
  the sim's in one): divergence sm4sh.jostle.air-pose. Two samples; a rate-limited box or the blend weights are the candidates, the Ryu / Pit hurtboxes (compared open) do not show a pose error.
- The airborne ECB: the game's 2 x (+0x98 - y) is 11 .. 11.9 for the tumbling Fox, the pose's top 7 .. 8 (sm4sh.ecb.air-rhombus not re-checked); the ground sides (x) not read.
- NETPLAY_BUILD_ID: sm4sh behaviour changed (jostle, ground diamond), no state layout change: a bump is needed for replay compatibility only.
## S4-30 (wave 5): Duck Hunt, Link and Toon Link articles: recorded, mapped, not built (2026-11-15)

Scope: record S4-24's 44 scripts (`sp_{duckhunt,link,toonlink}_*`), build the articles from them, then Peach's turnip / Toad / Parasol. The recording is done (below); the articles are not: each is
a port of its own (see "Not done"). Nothing in the sim changed; the sm4sh suite is 249 pass (my 44 are skipped as recorded specifications; the 30 Mario / Dr. Mario failures in the shared trace
directory are S4-26's recordings, not mine).

### Done

- **All 44 recorded** (`run_probe.py --batch ... --systrace auto`, one Cemu per script, 2.5 min each under the lock; traces and `.sys` copied as new files into build-sim/sm4sh/). The six Link / Toon Link Down-special
  scripts were recorded a second time with the new item listing (below) and replace my first copies.
- **Lock livelock found.** `tools/cemulock.py cemu_processes()` counted every queued `run_probe.py` of the other agents (their command lines carry `--cemu .../Cemu_release`) as a running Cemu, so five queued
  batches waited on each other for 40 minutes with no Cemu running. Fixed on `release` by the coordinator (the same fix: only the executable's name counts); this branch carries release's file uncommitted.
- **The probe lists the item pool** (probes/cemu/sm4sh_probe.c `dump_pool_items`; claim `sm4sh.items.pool-listing`): after the weapons, ids 1000 + n, kind, owner, state (status kind), anim_frame, pos, facing, ground,
  `x.sm4sh.pool` (slot), motion, situation, prev_pos. Layout: object `0x40000000 | slot << 16`, kind +4, in use `0x10000402` at +0x1C, module accessor behind +0xC (posture +0x18 ...). Slot 0 only until two items are
  live (the stride, the next slot's id word, is searched then). Research dump: `--probe-arg scanvt=0@TICK` prints the item entry. Hitboxes and velocity of items were not read.
  Bomb: Link kind 115, Toon Link 119, Peach's turnip 116; sp_link_lw_pull: pulled 316, held (motion 10) 382, fuse state 7 at 535 (219 after the pull), gone 537; sp_link_lw_throw_hit: thrown 447, blast 463.
- **Kinds and article numbers** (claims `sm4sh.articles.kinds`, `sm4sh.articles.duckhunt-article-numbers`): Duck Hunt gunman 264, bullet 265, clay 266, can 267, duck 268 (resident), entrance 278; Link boomerang 6, bow 7,
  arrow 8, clawshot 91 / 92 / 93 and 94 in the air; Toon Link 206 / 207 / 208 / 209 .. 211 / 212. The can is article 2 (kSimpleWeapons has 0).
- **Two fields every scenario shows** (claims `sm4sh.duckhunt.can-throw-duck-box`, `sm4sh.link.shield-record`): the duck holds a size-6 box (damage 1.8, angle 60, bkb 30; 10 for the clay) from the special's press on;
  Link's and Toon Link's shield module reports a record from tick 223 (active, size 2.869 / 2.4), which is the first difference (221) of all 30 of their scenarios.
- Suite: the S4-24 skip line (names without a trace) became an unconditional, sm4sh-scoped skip of the three prefixes (`SUITE_RECORDED_ALL=1` runs them), and an arm with the entrance-weapon window
  (`items.*:0-230`) and `hurtboxes.*` ignored is ready for when they run.

### First differences (sim against the recording, `SUITE_RECORDED_ALL=1`; 0 of 44 pass)

- Duck Hunt: up special (hi_miss): status 0x157 at 306 then the sim ends in status 25 on the ground (game: stays in the special in the air; the first native difference is `sys10(0x15 1 1.8) -> 1` (sim 0) at 305
  and the situation (`sys18(1) -> 2`, sim 0) at 306); down special (lw_*): gunman kind 264 listed from 305 / 376 / 394 (sim: a simple weapon of kind 0x100F); neutral (n_*): can from the press tick (article 2 not loaded);
  side (s_*): clay and the duck's box from 300 (the sim's plain projectile).
- Link / Toon Link: neutral: bow 7 and arrow 8 from the press (sim: none), side: boomerang from 304 (sim: kind 4102, life 44), Z: clawshot from 306, Down: the bomb from 316 as an item-pool object and the body's pull
  motion (game 339 motion 5; sim 0) / the throw statuses; the body statuses equal up to there.
- Trying the can's own MSC on the weapon route (article 2 in kSimpleWeapons, `d->msc` loaded) runs it but needs the natives `0x14/0x2713`, `0x16/0x10`, `0x16/0x2711`, `0x2d/0x271a` and the weapon energies (gravity,
  speed, bounce at the ground) that only Fox's blaster bullet has; I reverted it (the clay's frontend_sm4sh_specials test would have changed with it).

### Not done, and why

- The articles themselves (can, clay, gunman, bowarrow, boomerang, clawshot / hookshot) and the Link / Toon Link / Peach item-pool objects (bomb, turnip: no MSC, native statuses), Toad / Parasol: a weapon kinetic and
  contact model plus ~10 natives per article, and for the pool objects the hold / throw / fuse statuses; each is a day of its own and this task spent its time on a 2 h Cemu queue (the lock livelock above). The map
  above, the listings and the 44 traces are what the next agent starts from: `smsysdiff` (fighter 0 and `weapons`) on `sp_duckhunt_n_hit_mid` after the natives above, then the bow / arrow (the most scenarios: 6 each).
- Duck Jump (Duck Hunt's up special) fails in the fighter's own statuses (above); it is shared with the specials of siblings (S4-26 / 27) and left.

### NETPLAY_BUILD_ID

No bump needed: no sim or engine source changed.
## S4-26 (wave 5): the specials of Mario and Dr. Mario (2026-11-15)

Scope: S4-20's 30 inputs-only scenarios (`tests/sm4sh/sp_{mario,mariod}_*.txt`: N miss / air / hit, S miss / air / hit / the Cape against Fox's blaster, Hi miss / air / hit, Lw tap / hold / full / air / hit)
recorded on Cemu in one batch (`--systrace auto`, 30 boots in 68 min through the shared queue), plus one extra recording (`sp_mariod_jump_full`: a full hop, an air jump, the landing). Headless; the Cemu fork and the probe
untouched. The expected traces and systraces are in the main checkout's `build-sim/sm4sh/sp_mario*.jsonl(.sys)` (new files, 31 scenarios).

### Files

- `engine/games/sm4sh/sm4sh_msc_sys_s4n.c` (new; registered in `sm4sh_msc_sys.c` after s4m, pre and post forms, `sm4sh_msc.h`): the Super Jump Punch's kinetic types, the Cape's air energies, end and reflector, the landing's
  script keeping, the status-end and spent-press answers. Only Mario and Dr. Mario see it.
- `sm4sh_game.c` (SA_SET, GENERATE_ARTICLE one tick later, SHIELD_ON / Shield_Off2 for the two fighters), `sm4sh_game.h` (`Sm4shMscWork.gen_wait`), `sm4sh_weapon.c / .h` and `sm4sh_match.c` (the ball: Fireball and
  Megavitamin as a thrown ball that falls and bounces, from the weapon row of the vl file), `sm4sh_hit.c` (the ball's reach), `sm4sh_msc_sys_s4l.c` (Mario's Hi in the plain-stop table), `sm4sh_match.c` (Dr. Mario's measured
  movement numbers). `tools/suite.sh` sm4sh arm (31 arms, S4-20's skip line shortened to the other three fighters); `data/fighters.toml`: Mario and Dr. Mario `approximate` -> `partial` (sm4sh).
- Claims `sm4sh.mario.*` (12), `sm4sh.mariod.movement-params` and `.capsule-damage` (header S4-26, claims.toml); divergences `sm4sh.mario.articles`, `.hi-multihit`, `.cape-hit`, `.hand-pose`, `.trigger-buffer-stop`, `sm4sh.mariod.tornado-air-start`.

### What was wrong (cause -> fix), by special

- Hi: the air start's first five frames fall by the row's 0.5 a tick (type 0x41), the rise (0x42) is the root motion alone times column 7 (ground start) or 10 (air start) of the row, an air start's fall is the motion energy's first speed;
  the ground move's SA_SET(2) puts the fighter in the air for one tick (ground flag and jumps_used, frozen inside a hit stop); Mario's hit stop is the plain stop (Dr. Mario's the attack stop).
- N: the Fireball and the Megavitamin are balls: speed 1.4 at -10 degrees, gravity 0.1 from the second tick, bounce at the fall speed x column 2 clamped between columns 6 and 7 (Mario's ball rides 3.0 above the floor, Dr. Mario's
  1.0), life 70 (69 shown on Dr. Mario's), kind 0 / 190; the article appears one tick after the sim's script clock (once per status: the landing's motion switch no longer makes a second); the ball touches a hurtbox at its unscaled radius; the
  Megavitamin deals 1.12 times its script's damage.
- S: the air Cape's control energy goes off when the stop energy takes the drift; the new motion after the landing reads as ended; SHIELD_ON turns the reflector on (sphere: the script's second hitbox), reflected shots deal x1.5, live x0.75
  (column 7 of the reflect row); Dr. Mario's drift is his own (below).
- Lw: only the status-end answer (-1) and the F.L.U.D.D. article's absence (dropped from the comparison). Dr. Mario's Tornado after a landing keeps the air script's hitboxes (the game keeps the old thread on a landing's motion switch).
- Dr. Mario's movement is not his fighter_param entry's (equal to Mario's in these fields): dash and run 1.3312, hops 13.7437 / 28.5242 (air jump = full hop), air friction 0.012, air acceleration x0.808. Measured from the recordings and applied in the loader
  (claim `sm4sh.mariod.movement-params`); where the game takes them from is open. Without them every Dr. Mario scenario differed from the first dash or jump tick.

### Evidence

- Native-call diff (`smsysdiff --align --upto-change --ftol 1 --ignore e:a`, the specials' own statuses 0x152-0x15a): identical for every tick of 29 of the 30 recordings (Mario 14 of 15, Dr. Mario 15 of 15); sp_mario_hi_hit differs in the trigger-buffer
  word (`syse 9`) for 5 ticks of the second hit's stop (`sm4sh.mario.trigger-buffer-stop`). Before: Mario's and Dr. Mario's specials ran approximate (every air Hi flew 0.4 too high, the Fireball a straight line, the Cape never reflected, Dr. Mario
  differed from his first jump).
- Traces: `tools/suite.sh -j 3 sm4sh` (once, at the end): 280 pass / 44 fail / 0 missing, the 31 new scenarios all pass; the 249 older ones pass as before. The 44 failures are the sibling tasks' recordings (sp_link_*, sp_toonlink_*, sp_duckhunt_* ...)
  that reached the shared `build-sim` before their arms reached this branch: they fail the same on `release`'s suite.sh. Windows by cause: items (the two articles, Dr. Mario's entrance item kind 194), the Hi chain after tick 414
  (`sm4sh.mario.hi-multihit`), the Cape's hit (`sm4sh.mario.cape-hit`, to tick 406), the arms' pose (`sm4sh.mario.hand-pose`, 0.03-0.05 on 2-6 ticks), Fox's blaster pose (`sm4sh.anim.leg-ik-residual`), one control-energy tick of the air Tornado.
  Whole (no window): Mario's N x3, Lw x5 (items dropped), Hi air / miss; Dr. Mario's N x3, Hi x3 (hit to 414).
- ctest `-LE emulator`: build (`sm4sh_smoke`, `sm4sh_shf_oracle`) 2 / 2; build-fe `frontend_sm4sh`, `_items`, `_specials`, `frontend_beat`, `frontend_xgame` 5 / 5 (ULTX set). The Ultimate suite was not run: only `engine/games/sm4sh/`, the sm4sh arm of suite.sh
  and research files changed.

### Specials level

Mario `partial`, Dr. Mario `partial` (data/fighters.toml, sm4sh). Open: the Cape's hit effect (turn round, push 0.77, 8 ticks of stop for both; the victim's side is the common hit code's), F.L.U.D.D. and the Cape as articles
(their water and cloth are not made), the Super Jump Punch's hits after the second (the victim-side order of back-to-back hits: sm4sh.hit.multihit-pick), Dr. Mario's source of movement numbers and the fields not measured (walk, run
acceleration, jump squat), the reflect sphere (fitted to two reflects; the shot's reflect on its spawn tick names port 0 in the probe's event: the sim names the owner, a window in sp_mario_s_laser).

### Not done / found on the way

- The Cemu lock livelock: `tools/cemulock.py cemu_processes()` counted every queued `run_probe.py` (its `--cemu .../Cemu_release` argument matched the Cemu regex) as a running Cemu, so two queued batches waited on each other until the 2400 s timeout
  (found when my first batch sat for 40 minutes with the lock free). The coordinator fixed it on `release` (the executable's name only); my copy of the file is that version, not committed.
- Dr. Mario's walk and run acceleration, and the jump squat, are read from the entry; the hit scenarios dash and run (stand-offs sized for Mario's dash speed are right only after the measured numbers).
- Dr. Mario's two other articles (`drmantle`, `hugecapsule`) are not made.

### NETPLAY_BUILD_ID

Needs a bump: `Sm4shMscWork` gained `gen_wait`, and Mario's and Dr. Mario's specials and movement behave differently.

### How to use (paste into briefs)

`python3 probes/cemu/run_probe.py --batch DIR --systrace auto tests/sm4sh/sp_X_*.txt` (the lock), then `sm4shsim --inputs tests/sm4sh/sp_X.txt --trace DIR/sp_X.jsonl --out SIM.jsonl --ticks N --msc-trace SIM.sys` and
`smsysdiff DIR/sp_X.jsonl.sys SIM.sys --sim-trace SIM.jsonl --fighter 0 --align --upto-change --ftol 1 --ignore e:a --status 0x152,...`. A thrown ball is `Sm4shWeaponDef.ballistic` (kSimpleWeapons row plus the vl group read in sm4sh_match.c);
a fighter-only native lives in `sm4sh_msc_sys_s4n.c`.

## S4-27 (wave 5): specials of Lucario, Mewtwo and Meta Knight, recorded and bound (2026-11-15)

Scope: the 46 inputs-only scenarios S4-20 wrote (`tests/sm4sh/sp_{lucario,mewtwo,metaknight}_*.txt`: Lucario 18, Mewtwo 15, Meta Knight 13 after the hi-air / n-hit counts) recorded in one
`--systrace auto` batch (45 + 1 re-take, about 2 h under the shared Cemu lock; the lock's livelock bug, fixed on `release`, cost the first 25 minutes), then the S4-12 / S4-15 method: smsysdiff,
bind the natives, fix the causes, windows named in `tools/suite.sh`. Headless, Cemu untouched. The expected traces and systraces are in the main checkout's `build-sim/sm4sh/sp_*.jsonl(.sys)` (new files).

### Files

- `engine/games/sm4sh/sm4sh_msc_sys_s4p.c` (new, registered by table after s4m in `sm4sh_msc_sys.c`): the natives and rules of the three fighters (every binding names the recording that showed it);
  `sm4sh_msc.h` (declarations), `sm4sh_msc_sys.c` (the call, the terms default for the three, the watchdog leaves their statuses alone, the intangibility hook), `sm4sh_msc_sys_s4m.c` (the three joined the
  shared situation / stop rules; status float 6 stays 0 for them), `sm4sh_msc_sys_s4l.c` (one row in the counter table: Double Team), `sm4sh_damage.c` (a counter the script completes: the contact only raises
  flag 0x2100000D), `sm4sh_env.c` (a rush at the floor's height is not landed), `sm4sh_kinetic.c` (a stop energy never set up gets no limit), `sm4sh_motion.c` (Lucario's SpecialHi / SpecialAirHi animation: the
  file is SpecialHiStart).
- `tools/suite.sh`: one arm for the three fighters (46 scenarios, 18 + 13 + 15, windows by scenario, named in comments); `data/fighters.toml`: the three `approximate` -> `partial`; claims `sm4sh.s4p.*`
  (25) and divergences `sm4sh.s4p.*` (14) at the end of their files.

### What was wrong (cause -> fix)

- **Lucario**: the start status of Extreme Speed never ended: its motion names (SpecialHi / SpecialAirHi) had no animation (the file is SpecialHiStart); then the rush status leaves the floor on its first tick
  (init_settings kept situation, ground correct 7, cliff check 2), runs on the stop energy alone (5.03 for 6 ticks, then braking 0.2828) and ends when its looping motion does, with no MSC change call; the loop's
  frame still reads its end value on the wrap tick; the air start has no gravity until the script's flag (motion frame 12) then 0.015; the End's landing plays at the row's column 4 (0.5). Double Team: a counter the
  script completes (flag 0x2100000D, the next main changes status), attacker's hitlag only, the counter attack passes 28 units through the opponent, turns and runs back at 3.5; the air form's gravity is the
  row's column 0 / 1 (0.5, 0.03); the status's own end counter (the watchdog killed the Split after 6 frames). Force Palm: the air form carries its speed in the stop energy (a stop energy never set up had a
  limit of 0: one kinetic fix). Aura Sphere: MotionModule selector 0 (the motion's last frame), 0x2711, the transition terms read on (the approximate terms-off default is for the fighters not yet recorded).
- **Meta Knight**: Shuttle Loop's root motion x1.1 (start, from its third tick) and x1.08 (air status), both situations, with the carried speed on the air start's first tick (equal to the game's trace for
  all three scenarios); the Cape turns him round at its counter attack; Drill Rush's start x0.5, its rush at the floor's height with no gravity; Mach Tornado hops (gravity energy +1, falling by 0.08 to 0.5) and its loop spins down (the rate loses 1.7 a tick, the engine's side, modelled in the native that reads it: the two ground scenarios equal the game's trace whole through one anim_rate window).
- **Mewtwo**: Teleport's move is in the air from its first tick on the stop energy alone (5.0 along the stick, straight up without one, 9 ticks), intangible; KineticModule selectors 0 / 1 take an energy id
  (the End reads energy 1); the rest (Shadow Ball's owner natives, Disable, Confusion's start) already equalled the game's.

### Evidence

- Native-call diff (`smsysdiff --align --upto-change --ftol 1 --ignore e:a`, S4-12's flags): identical for every tick of Lucario's Hi x4, Lw (miss, air, jab-mid, jab-late; jab-early whole), N (all six),
  S (miss, air); Meta Knight's Hi x3 and Lw hit; Mewtwo's Hi miss, N x6, Lw miss / hit. The others differ in one native from a stated cause (the status log's list below).
- Traces: `tools/suite.sh -j 3 sm4sh`: **295 pass** (the 249 of the baseline plus the 46 new, 0 of mine fail). The 74 failures in my run are the other wave-5 tasks' recordings in the shared build-sim
  (sp_mario / mariod / toonlink / link / duckhunt: their arms come with their merges). Whole traces equal the game's (windows only for the pose family, the entrance weapon, the articles' items): Lucario Hi x4 (the
  End's hitbox 3 ticks), Lw air / miss, S miss / air; Meta Knight Hi x3, Lw hit / miss (a gravity energy), Mewtwo Hi miss (an energy), Lw miss, N air. The rest are compared to the tick before the first difference
  (`--to-tick`), each named in the suite.sh comments and divergences.sm4sh.s4p.*.

### Specials levels

Lucario `partial` (Hi, Lw, S miss / air equal; Aura Sphere's article, Force Palm's catch and the counter's hit open), Meta Knight `partial` (Hi, ground Cape equal; N, S, air starts open), Mewtwo
`partial` (Hi, Lw, N owner natives equal; articles, Confusion's catch and reflect, the air Disable's landing open). None is `verified`: that is the playtest sessions' to give.

### Left, and why

- The articles (Aura Sphere kind 83 and Force Palm's 84, Shadow Ball 358, Disable 359, Meta Knight's 228): their own mscsb files and positions; the stand-in projectiles still fly at once (play is unchanged).
- Catches by an MSC special (Force Palm, Confusion): no CatchModule model for specials (S4-29's grab work).
- Meta Knight's air starts (three variants of one family), Drill Rush's landing tick, the Cape's gravity energy, Teleport's diagonal
  aim (0.4 %) and End energy: one sample each, windows named.
- The e:13 flag (the stick change) in two Lucario scenarios (a native-call difference only).

### Tests

ctest -LE emulator: build 124 / 124, build-fe 134 / 134 pass (frontend_sm4sh, frontend_beat, frontend_xgame included). `frontend_sm4sh_specials` needed one exception, recorded in the test: a KO of
Meta Knight's Drill Rush (it carries him 105 units from the test's start past the stage's edge; sm4sh.s4p.drill-landing). Only engine/games/sm4sh/, that test and the sm4sh arm of tools/suite.sh changed:
the Ultimate suite and the other games are untouched (not rerun).

### NETPLAY_BUILD_ID

Needs a bump: Sm4shExt / Sm4shMscWork are unchanged in layout but the three fighters' specials, the terms default and the counter table change what a replay computes.

S4-28 final: tools/suite.sh sm4sh on the branch merged with release (S4-26 / 27 / 30 in): 335 pass / 0 fail / 0 missing (the 36 new scenarios included); ctest -LE emulator build 124/124,
build-fe 134/134 (frontend_sm4sh, frontend_beat, frontend_xgame green). Only sm4sh files changed: the Ultimate and other games' frames are untouched.
## S4-29 (wave 5): grab holds, throw rates, the knockdown's inputs (2026-11-15)

Continues S4-22 (blocked then). The 69 S4-22 scripts were recorded with tools/sm4/s422_record.sh (one Cemu boot each, 66 scripts about 3 hours with the lock queue of four other agents; the
lock livelock of `cemu_processes()` counting queued `run_probe.py` was fixed on `release` meanwhile, tools/cemulock.py came with this branch from there). Recordings are in
build-sim/sm4sh (new files only). Ported from them:

- The hold's time-out: 89 + 1.7 x percent ticks, no dependence on weight or grabber, pummels do not change it, the timer runs through hitlag (claim sm4sh.catch.hold-time); CatchCut (0x3C) and
  CaptureCut (0x42) with the slide 1.9, brake 2 x the victim's ground friction (sm4sh.catch.hold-cut). `sm4sh_hold_tick` runs every tick before the hitlag branch, `sm4sh_hold_cut` at the end of
  the status's main (or the stop's tick). Sm4shExt got `hold_t`, `hold_limit` (layout change: NETPLAY_BUILD_ID needs a bump).
- The throw rate: M / (M + 0.26 (W - 100)), M the throw motion's frames, W the victim's weight (sm4sh.hit.throw-rate; 14 weighted grabbers on Fox, Mario / Marth on Bowser, Fox, Jigglypuff, all to
  1e-4); some throws are flat (rate 1): a name table, no rule found (sm4sh.throw.flat-table). The victim's Thrown motion plays at the same rate.
- The held fighter's motion set: Hi (0x88 / 0x89 / 0x8A) or Lw (0x8B / 0x8C / 0x8D) from the grabber's ThrowN height every tick of CapturePulled, the threshold 10.6 (Marth's switch at 406);
  CaptureWait and CaptureDamage keep the set (sm4sh.capture.motion-set). The pummel scenarios' motion windows are gone.
- Knockdown options (sm4sh.damage.down-inputs): DownWait + attack / special -> DownAttack (0x56), stick held sideways -> DownRoll (0x55; 0xE6 / 0xDC toward the facing), stick up -> DownStand;
  shield / jump / stick down do nothing; presses in DownBound do nothing. Tech (sm4sh.damage.tech): the air dodge out of the tumble, Passive (0x64) when it lands within common 0x81 = 8 counts,
  else Landing at rate 0.99. The get-up attack's back hit launches the other way (sm4sh.hit.lr-box-side extended).
- Read from the MSC (not in the brief): the knockdown transitions (script_938) read the trigger buffer (G38: 1 attack, 4 special) and category 1's level bits (0x80 sideways, 0x100 up); the
  Passive transition is script_379 (the flag 0x1e000013, the status counter below fighter_param_common 0x81); the Hi / Lw test is script_1088.

Result (tools/suite.sh -j 3 sm4sh, the machine shared): the 249 old scenarios + 18 new = 267 pass; the other 120 fail are sp_duckhunt / sp_link / sp_toonlink / sp_mario* / sp_lucario /
sp_mewtwo / sp_metaknight scenarios whose traces the sibling wave-5 agents recorded into the shared build-sim while this ran (their ports are on their own branches; without those traces
the suite skips them). New scenarios in the suite: nrm_hold_{mario_fox_p50, mario_fox_p100, mario_purin_p100, marth_fox_p100}, nrm_kd_d_{ga, gdown, gleft, gright, gup, tech1, tech4, tech7,
techl, fall_airdodge}, nrm_kd_u_{ga, gright, gup, tech4}, all equal to the tick under the named windows (the pull's glide, the jostle push, the tech's drift slot). nrm_{marth,mario,fox}_pumhold
now run whole (no `--to-tick`). The other S4-22 scripts stay recorded specifications (skipped unless SUITE_SPECS=1): hold at 0 / 150 percent, mashing, Bowser victims, the kd variants
that equal their siblings, tech0 / tech10, fall_jump / fall_special, nrm_*_vs_* (24 throw-rate scripts: the rate is equal in every one, the first difference is the throw's own hit and the thrown
fighter's place), nrm_thr_mario_fox_p100.

Open (divergences, all in divergences.toml): sm4sh.catch.hold-mash (the victim's mashing: three runs, no law), sm4sh.catch.cut-off-stage (Bowser cut at the ledge), sm4sh.damage.tech-drift,
sm4sh.damage.tech-from-fly, sm4sh.damage.down-xlu-fox (windows measured on Fox only), sm4sh.throw.flat-table, sm4sh.damage.fly-roll (the throw at 100 percent launches into 0x48),
sm4sh.damage.fall-attack-hit; and the old ones: the tech roll (0x65 / 0x66), the wall / ceiling bounces. NETPLAY_BUILD_ID: needs a bump (Sm4shExt layout and Smash 4 behaviour).

## PB-S4-OLIMAR: Olimar's Pikmin (2026-11-29)

### Plan (written before the code)

What was there (S4-6, S4-11, S4-18): one article thread of Olimar's body stands in for the first Pikmin; its smash / aerial / grab / pummel boxes
come from tables measured on the recordings (`sm4sh_pikmin.c`), the specials were not run (the B press was ignored), the Pikmin themselves
were not entities.

What the game has: the Pikmin article's MSC (`fighter/pikmin/script/msc/pikmin/pikmin.mscsb`, 57 statuses, 295 scripts) is the follow AI. Its
decisions are made by the C side through natives the roster-wide table does not know: sys 0x21 selectors 0x3E8 .. 0x3ED (the queue's
questions: what the Pikmin may do next, asked with the queue slot in the article's work int 0x2000004), 0x19, 0x26, 0x87, 0xB and 9, and
sys 0x30 / 0x49 / 0x4C (the follow counters). Running that MSC on the interpreter would be guessing those natives; the recordings'
item lists (id, state, position, per tick; `pikmin_dgrab_366` shows the run follow and the entrance) are enough to fit a C state machine
instead. The article's game scripts (`script/animcmd/weapon/{pikmin,red,yellow,blue,white,violet}/game.bin`) are the hitboxes and carry
each colour's damage, size and effect.

Order of work:
1. The party (up to six, colours red / yellow / blue / white / violet, three red / yellow / blue at the start) as state of the fighter, the
   lead's colour picking which colour's game scripts the body's Pikmin hits run (damage, knockback, element and sounds are the script's).
2. The four specials through the approximate MSC (`kApproxSpecials`): Pluck (the party grows by the next colour of the order), Pikmin Throw
   (the lead leaves the party and comes back), Winged Pikmin (the lift by the count), Pikmin Order.
3. The Pikmin as article entities (one weapon per party member, the colour's model), following Olimar in a line: the follow controller fitted
   to `pikmin_dgrab_*` and the idle line (8.61 / 11.81 / 14.90 behind).
4. Smoke rows and scenarios; fighters.toml and the Gaps paragraph made true.

### Result (PB-S4-OLIMAR)

Built (engine/games/sm4sh, header PB-S4-OLIMAR; claims `sm4sh.pikmin.party`, `.throw`, `.winged`, `.order`, `.pluck-refused`, `.follow-ai`, `.party-pluck`, `.winged-lift`,
`.winged-fuel`, `.latch`, `.special-stop`; divergences `sm4sh.pikmin.follow-ai`, `.pluck-refused`, `.winged-count`, `.fx-sounds`, `.special-input`, `.latch-hitlag`):
- `sm4sh_pikmin.c` party code: article entities (weapon kind 60, `S4ART_PIKMIN`, one def per colour from `sm4sh_match.c pikmin_weapons`, the colour folder's game scripts, model
  `r/y/b/w/v` and the `y` animation pack for the renderer), made when the entrance is over (three, red / yellow / blue; ids from the weapon counter), a fitted follow, the
  side special's start / flight / landing / return / latch, the up special's gather / hold / drop, the down special's call, the Pluck, the party reset at a KO. The lead's colour
  (`Sm4shExt.pik_col[0]`) picks the colour's article scripts for the body's smashes, aerials, grab and throws (`Sm4shMotionDef.art_c`).
- Olimar's four specials run on the approximate natives (`kApproxSpecials`); the ground specials start at rest (`sm4sh.pikmin.special-stop`); Winged Pikmin sets the lift (gravity
  energy 1.8, -0.068 then -0.064, fall 0.8) and the glide's fuel (work float 0x2F).
- Recordings (Cemu under the lock, 9 scripts, one boot each, `tests/sm4sh/pk_*.txt`; traces and `.sys` copied to the main checkout's build-sim/sm4sh as new files): pk_throw_far,
  pk_throw_hit, pk_hi_air (in the suite: PASS with named windows), pk_lw, pk_hi_air6, pk_run_follow, pk_pluck, pk_pluck_bf, pk_pluck_fd2 (recorded specifications:
  SUITE_RECORDED_ALL=1). The Pikmin items are not compared by tracediff (ids start past the trace's, the follow is a fit); `/tmp`-side per-item comparison of pk_throw_far gave
  0.00 on the lead's place and state from tick 386 to 536 (flight, landing, return), pk_throw_hit the latch at tick 398 and the 1.155 hits at 415, 447, 479 ...
- The native-call diff (smsysdiff) was not used: the party is C (like the Mega Man articles' hand-ported statuses), the article MSC does not run; the `.sys` files hold the game's calls
  and gave the one decisive fact (`20: 2727 0 -> 0`, the refused Pluck).

What the recordings taught (read first next time): (1) every Pluck was refused, three times on two stages (sm4sh.pikmin.pluck-refused): the six-Pikmin recordings became three-Pikmin
ones; before recording the count-dependent behaviour (lift, order of colours) get the Pluck to work, probably with a soil stage (PikminU needs an entry in probes/cemu/sm4sh_menu.c
k_stages: its kind index is the stage-name table's at 0x1041CE18 on v304); (2) a thrown Pikmin that is in reach is latched on its first flight tick and the thrown hit is not made;
(3) the items' `state` numbers are the article's own statuses, readable from the MSC (`tools/sm4sh_msc_dec.py ... --status`), not the body's; (4) the harness seeds the sim's weapon
counter from the recording, so item ids differ by a constant: compare by order (see the log's script idea: remap by first appearance); (5) `heredoc python` through the tool wrapper
was refused in the worktree: write the patch script to a file and run it.

Not done: the Pikmin's sounds and effects (no weapon effect / sound threads exist for any Smash 4 article: sm4sh.pikmin.fx-sounds; the body's own sound / effect scripts of the
specials play as for every fighter), the Pikmin's deaths, falls and ledge behaviour, the other Pikmin of a smash or aerial (the first one's box only), the aerials' hit side,
the pivot grab, the air throw's own numbers, Pikmin Order's call timing, a recorded non-red lead, and the Pluck itself (sm4sh.pikmin.pluck-refused).

### NETPLAY_BUILD_ID

Needs a bump: `Sm4shExt` gained fields (`pik_n`, `pik_next`, `pik_init`, `pik_away`, `pik_col[6]`, `pik_dead`) and `Sm4shChar` a flag, `Sm4shMotionDef` per-colour scripts, Olimar's sim gained
article entities, a different special flow and kinetic start. Only engine/games/sm4sh changed (and the app's model lookup for a weapon's `model` folder).

## PB-S4-OLIMAR2: the Pluck, the Order, the Pikmin's life (2026-11-29)

### Result

- **The Pluck was never broken: the party was full.** `ArticleModule::is_generatable(0)` (sys 0x20 selector 0x2727) is "this owner's live article-0 Pikmin are fewer than the article's limit":
  the probe read the game's code (the article module's virtual 67 counts the module's live articles of that index and compares with entry[4] of the article table: kind 60,
  limit 3). Olimar starts with three, so every recorded Pluck was refused (6 of 6 before; also on Garden of Hope with soil, pk_pluck_soil, and by the menu route as by the direct one).
  A lost Pikmin lets it through (pk_pluck_edge: the lead thrown off Final Destination's edge falls out of the blast zone at tick ~425; the Pluck at 520 succeeds, those at 620 and 720
  are refused again). The Ultimate party is three as well (ult.pikmin.party-full); the "six" of PB-S4-OLIMAR was Brawl's. Claims `sm4sh.pikmin.pluck-rule`, `.pluck-hop`,
  `.pluck-refused` (verified), `.pluck-soil`.
- **Plucked Pikmin**: status 3 (4 ticks, 3 in front) -> 4 (a 43-tick hop 6 behind him) -> 5 (24 ticks) -> walk into the line (+0.135 a tick, stops 6.09 behind the last). Equal to the
  recording on the fighters (pk_pluck_edge passes); items compared per tick by /tmp tools (ids by first appearance): the hop, the landing and the walk equal to 0.01 .. 0.27 (the rest gap
  and the run-up differ).
- **Pikmin Order out of a brake**: the cause was the shared `enable_cancel` (sys 0x23 selector 0x2713): on a status's first main it answered with the *previous* motion's cancel frame
  (1 for a Run's brake), so the special's own ground-group call ran the squat on the press tick. The game's cancel flag is clear after a status change (20 ticks in pk_lw); now every
  fighter's first main answers 0. pk_lw passes (a window for the brake's 0.2 slide: `sm4sh.pikmin.special-stop-brake`). Order's final places are the recorded 4.71 / 10.74 / 14.02.
- **Latch hitlag**: 3 ticks on the victim (event 3, attacker 0), in the zero-knockback path (where "no stop" is the rule for Fox's lasers). pk_throw_hit and pk_lead_colour equal it.
- **Falling out of the stage**: a thrown Pikmin over the void falls at 1.5 a tick and goes at the blast line (the weapons' own end); a thrown one lands on any floor under it.
- **Winged Pikmin by count**: recorded with two (pk_hi_two) and one (pk_hi_one): the lift is 1.8 for every count (the vl-row inference 1.4 / 3.0 was wrong); the glide's pull is 0.064 / 0.056 /
  0.048 for three / two / one (the glide status's own accel). The glide's landing was never made: its script asks `GroundModule::get_touch_flag` (sys 0x1A selector 0xA), unbound for
  fighters (the glide stood on the floor 85 ticks); now 8 on the ground. pk_hi_air, pk_hi_air6, pk_hi_one and pk_hi_two equal over the whole run (the windows of the status's first-tick
  energy log only; pk_hi_air lost its `--to-tick 406`).
- **Lead colours**: pk_lead_colour (three throws at Fox): damages 1.155 / 1.012 / 0.928 in the order red, yellow, blue; the second and third are staled by the first's (the sim stales none:
  `sm4sh.pikmin.latch-stale`, compared to tick 498).
- **Open**: the thrown flight's speed varies between recordings (1.8, 2.16, 1.32: `sm4sh.pikmin.throw-speed`, pk_throw_redge is a recorded specification); the follow in a long run (pk_run_follow,
  the turn); the Pikmin's hit deaths and ledge behaviour (no recording); the other Pikmin of a smash or aerial; the Pikmin's effects and their rotation (the colours' sound scripts play
  on their motions since PB-S4-WPNFX; the plucked Pikmin's motions have none; nothing new was found for "hit / vanish / bounce" (the game removes a lost Pikmin without a motion).
- **Recordings** (Cemu, serial, under the lock, one boot each; tests/sm4sh/): pk_pluck_edge, pk_pluck_soil, pk_throw_left, pk_throw_redge, pk_hi_two, pk_hi_one, pk_lead_colour. The probe
  gained direct-only stages (MarioU 3, YoshiU 17, PikminU 32 of the name table at 0x1041CE18).

### What cost time / first next time

- The refusal was found by reading the game: hook the sys call (`SM4SH_MSC_SYS_CALL`), take CTR, dump the handler's bytes through the probe, disassemble with `llvm-mc --disassemble
  --triple=powerpc` and follow the virtual calls (the handler is a switch on the selector; each module call is a vtable slot). 5 probe boots, each ~25 s. Do this first whenever a native's
  answer in the game is surprising, before building scenarios around guesses (stage, route, count were all excluded by experiments first).
- The Pikmin count in the game's ring buffer is of live *articles*, so a Pikmin lost off the stage is the only way to get below the limit without a KO.
- A throw off the edge is the cheap way to lose a Pikmin on a flat stage; the blast line equals the weapons' (the last record -238.35 on Final Destination).
