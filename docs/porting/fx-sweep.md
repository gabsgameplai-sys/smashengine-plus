# The FX sweep: every move's effects against the game

Fixing a few moves' effects at a time does not generalise. The sweep runs **every move of every fighter** once in the emulator
with an effect log and once in our sim, diffs the effect requests, checks what our presentation does with each, and groups the
failures by cause, so fixes go by cause instead of by move. Smash 4 and Ultimate have one.

Three levels:

1. **Per-move request diff** (all moves): the game's requests (effect id, tick, owner, joint, offset, rotation, size, follow or
   placed, who asked) and their lifetimes against ours (whether the id resolves to an emitter set, whether an instance started,
   drew, drew inside the view, stands on a real joint, how long it lived, whether it is still alive at the end), plus the
   scripts' sounds and a loop check (a looping sound never stopped).
2. **Per-effect feature census** (no emulator): every emitter of the sets the moves use, with the renderer features it needs
   (vertex mode, mesh primitive, blend, child emitters, fields, texture arrays, pattern animation, shader modes, ...), marked
   supported / partial / missing by our renderer, so a failure can be filed under "needs feature X". A flag the census reads must
   be matched to the game's program before anyone works on it (claims sm4sh.fx.soft-edge, sm4sh.fx.shader-mode).
3. **Frames** (a sample only): the frame tools (`tools/sidebyside.py`, docs/porting/sidebyside.md) on 2-3 moves per top cause.

What it does not see: what an effect looks like (colour, alpha over time, texture animation) beyond "it drew inside the view"
and its life; that is level 3 and, in the end, a playtest. All logs, traces and frames are game data and stay in
`$SM_CACHE_DIR/fxsweep/<game>/`, out of the repo; the reports in `research/<game>/fx_sweep.md` hold counts, ids and names.

## Smash 4 (`tools/sm4/s4fxsweep.py`)

The game side is the Cemu probe's effect log (`run_probe.py --fxlog FILE`, probe argument `fxlog=`; addresses in
probes/cemu/ADDRESSES.md "Effects"): every call of the effect module's request entries (placed, follow, the victim's hit sets,
continual), kills, and every slot of the game's effect manager compared tick to tick (the slot frees when the effect ends or is
killed: the game's lifetime of the request). Each request logs its caller's return addresses, which tell an ACMD effect command
from the status code (MSC) and the game's own code. The same log has the ACMD sound commands (`snd` rows); the game's code
sounds (a hit's, the common ones) are not hooked.

```
tools/sm4/s4fxsweep.py gen     [--fighters a,b|all]   # scenarios: dash to a stand-off fitted with our sim, the move once
tools/sm4/s4fxsweep.py game    [--fighters ...]       # Cemu, one scenario per boot, under the lock; resumable
tools/sm4/s4fxsweep.py ours    [--fighters ...]       # our side for every recorded scenario (seconds); re-run after a fix
tools/sm4/s4fxsweep.py census                         # the feature census of the sets the recorded moves use
tools/sm4/s4fxsweep.py report  [-o research/sm4sh/fx_sweep.md]
tools/sm4/s4fxsweep.py all     [--fighters ...]       # all of the above
```

- **Scenarios**: 27 per fighter (jab, three tilts, dash attack, three smashes, five aerials, four specials on the ground and four
  in the air, grab with each throw, up and down taunts) against a dummy Fox on Final Destination. The probe's C-stick does not
  attack, so a smash is A with the stick pushed all the way on the same tick. The stand-offs are fitted per fighter with our sim
  (`calibration.json` beside the runs).
- **Files**: `$SM_CACHE_DIR/fxsweep/sm4sh/runs/<fighter>/<move>.{txt,meta.json,jsonl.gz,jsonl.fx,ours.fx,ours.sfx}`,
  `census.json` and `fx_sweep.json`. Our side is `sm4shsim_fx --fx-sweep`.
- **Resume**: `game` skips every scenario whose trace and effect log are complete; run it again. `ours` and `report` are cheap
  and can run while `game` records.
- **Time**: about 23 s of Cemu per move, ~10 minutes a fighter. The default `--fighters` is a 20-fighter subset.
- **Windows**: Cemu is started hidden (`CEMU_PROBE_PARK_WINDOW=1`); before a long run on a logged-in desktop, check that it
  never becomes the front app.
- **Reading the diff**: "matched" = the same effect id within 3 ticks on the same side (the fighter and its weapons, or the
  victim's hit sets). A match is "wrong" when any check fails; a game request with no match is "missing"; ours with none is
  "ours-only". Requests after the tick our sim's motion parts from the game's are grouped under `sim-diverged` (fix the move's
  scenario first). The game's request positions are the script's arguments, not world places: a placement fault shows as a
  wrong joint / offset / follow kind, or in the frames.

## Ultimate (`tools/ult/fxsweep.py`)

```
tools/ult/fxsweep.py run                 # every fighter: the game (Eden, one at a time) and ours; resumable
tools/ult/fxsweep.py diff                # level 1: per-move request diff and our presentation checks
tools/ult/fxsweep.py census              # level 2: the requested sets' renderer features against ours
tools/ult/fxsweep.py report              # cause groups + per-fighter table -> $OUT/report.md, $OUT/summary.json
tools/ult/fxsweep.py moves samus --move sb    # one move's rows, readable
tools/ult/fxsweep.py frames donkey --move nb --effects DONKEY_GIANTPUNCH_HOLD --ticks 2290-2330   # level 3, one sample
```

`$OUT` is `$SM_CACHE_DIR/fxsweep/ultimate` (`--out` moves it). Name fighters to run a subset (`run mario fox`); every step skips
a fighter whose output exists, so a stopped run resumes by running the same command (`--force` redoes; `run --ours-only --force`
re-runs only our side after a fix, a few seconds a fighter). `run` stops by itself when less than 20 GB is free. It needs
`build/ultimatesim` and `build/ulteffecttool` of this checkout, `ULT_ARC` / `ULTX` as for the app, and the Switch probe
(`probes/switch/run_probe.py --headless`: no window, nothing audible); `frames` uses `--headless --gpu`. Run one sweep at a
time. One boot per fighter: about 45 s of Eden plus 40 s of our side.

- **One scenario per fighter, one window per move** (`$OUT/scen/<fighter>.txt` / `.json`). Final Destination, items off, Mario
  as a dummy on port 1. At each window's first tick both fighters are put back on their marks with the probe's `place`
  (standing, facing each other, 14 units apart; 8 for the grab and throws) and both percents set to 0; the move's inputs follow
  12 ticks later. Windows: 150 ticks for normals and aerials, 300 for specials, 180 for grab / throws, 210 for taunts; 29 moves.
  Both sides get the same resets, so a move that drifts apart starts equal in the next window.
- **Ours** is `ultimatesim --fx-out --fx-live --sfx-out` on the game's trace. `--fx-live` writes, after every tick's effect
  step, the adapter's live instances (`ult_vfx_each_live`) and what it draws per draw-list tag with a fixed camera: no GPU.
- **Desync check**: per window, the fighter's status on both sides tick by tick; below 85% equal the window is "desync" and its
  effect rows are left out of the effect causes.
- **Level 1** (`diff`): starts matched by hash within +-3 ticks (ours t - 1 = the game's t). A match is "wrong" when the tick is
  2 or more off, the joint differs, the offset is more than 1 unit off (a hit set: the game's place against our contact, outside
  the random offset's box widened by 1; claims ult.vfx.hit-rand-ofs, ult.vfx.hit-contact), the rotation more than 10 degrees (a
  hit set's z roll only by its range: claim ult.vfx.hit-rotz-roll), the size more than 10 %, or the follow flag disagrees with
  the game's request kind. SYS_HIT_SWEAT is a draw of the game's effect RNG per eligible hit (claim ult.vfx.hit-sweat): the
  game's sweats are matched against our `chance` rows. A hit set whose victim stands more than 1 unit from the game's is marked
  `apart` (a sim or setup difference). Presentation checks (ours only): "unresolved" (the request names no set), no live
  instance, alive but never drawn, "stuck" (alive after the window and at least 120 ticks old), "endless" (alive to the end),
  and an "endless sound" (a label the game stops with `stop_se` that ours never stopped). Our instances are followed from tick
  to tick by set, owner and age, since an effect's clock stands in its owner's hitlag.
- **Level 2** (`census`): each requested set's emitters read with `ulteffecttool PKG raw / attrs / kids` and reduced to
  features (model / sprite, blend, samplers, dissolve, refraction, soft fade, velocity stretch, particle follow, size wave,
  fade-out, ribbons, child emitters, field sections, emitter animations), each marked yes / partial / no / unknown by the table
  `FEATURES` in the tool: update it when the renderer changes (docs/porting/ult-effects/FORMAT.md lists what is open).
- **Level 3** (`frames`): the game's frames of one move with and without the named effects (`--fx-suppress`; `--shots` holds
  each tick while the screen is saved), measured by `tools/ult_fxdiff.py` (pixels, box, centroid, axis angle), beside our draw
  list's triangles for the same sets on the same ticks. This confirms presence and timing, not looks; for looks use
  `tools/sidebyside.py`.

Limits: the dummy stands 14 units away, so tethers, ranged command grabs, counters and reflectors do not connect. One input
pattern per move: charge moves are tapped, multi-part specials run their first part only; entrances, victory poses and Final
Smashes are not swept. The game's log has no handles, so a kill by handle cannot be paired, only ends by kind. "Never drawn" is
our draw list with a fixed camera (not culled per camera); a set whose only emitters are children or ribbons may read as never
drawn while its parent draws.
