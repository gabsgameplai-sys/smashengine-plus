# Ultimate effects: the game's draws against ours, tick by tick, in world space

Screenshots compare pixels through a camera, and the game's camera moves in every special. This comparison is made in world
space from the draw calls instead: where each emitter's geometry is, how large, on which ticks, with which state. No camera, no
pixels.

## 1. The tool

`tools/gfxref/fxdrawrec.sh` records both sides of a window of an input script; `tools/gfxref/fxdrawdiff.py` extracts, places and
compares.

```sh
export FXDD_DIR=<a scratch folder, inside or outside the repo>  # logs, decompiled vertex programs, the effect shader list: all game data
tools/gfxref/fxdrawrec.sh tests/ultimate/sp_fox_ground.txt fox_ground 336 900                  # both sides, about 3 minutes
tools/gfxref/fxdrawdiff.py diff --game $FXDD_DIR/g/fox_ground.rows.jsonl.gz --ours $FXDD_DIR/o/fox_ground.dl.txt --texhash $FXDD_DIR/o/fox_ground.log \
    --trace $FXDD_DIR/g/fox_ground.jsonl --moves blaster:336-420,illusion:476-560,reflector:616-700,firefox:756-900 --out fox_ground.md --json fox_ground.json
GAME=0 tools/gfxref/fxdrawrec.sh tests/ultimate/sp_fox_ground.txt fox_ground_b 336 900 ENV=VALUE  # ours again under another environment
tools/gfxref/fxdrawdiff.py roster fox_ground.json pikachu_ground.json ... --out roster.md      # the discrepancy classes across moves
tools/gfxref/fxdrawdiff.py diff ... --detail SYS_RUN_SMOKE/smoke1 --from 350 --to 360         # one emitter, both sides, tick by tick
tools/gfxref/fxdrawdiff.py selftest                                                            # ctest tools_fxdrawdiff
```

`--detail` prints, per tick, the game's draw (world centre and extent, instances, clock, request size, set matrix translation and
axes, colours, state, the first particle) and ours (centre, extent, quads, age, origin, axes, path, colour): the place to read a
cause from. The raw buffers of a capture stay in `g/NAME.rows.jsonl.gz` unless `STRIP=1`, and the decompiled vertex program of
every effect draw in `$FXDD_DIR/vs/<hash>.glsl`.

**The game's side** (`probes/switch/NOTES.md` "Draw log", patch `probes/switch/eden-drawlog-fx.patch`): one headless Eden boot
with the real renderer, every draw of the window's frames with its state and textures, and for the effect fragment programs the
constant buffers and vertex attributes.

- An **effect draw** binds the emitter block (vertex constant buffer 9, 2048 bytes: words 4 .. 11 are the emitter's name) and the
  set block (buffer 10, 256 bytes: words 0 .. 7 the set colours, 8 the emitter's clock, 10 the rate, 13 .. 15 the request size,
  16 .. 27 the set matrix). `extract` keeps those draws only and lists effect fragment programs it met without buffers; the
  recorder adds them and boots again.
- **World space**: `world` runs each draw's own vertex program (dumped, decompiled and built by `tools/gfxref/vsoracle`) on the
  logged buffers and attributes, for the four corners of up to 32 particles of a sprite emitter or up to 96 vertices of a model
  spread over its vertex range, and inverts the camera matrix of the same draw (buffer 8 words 32 .. 47). Nothing is fitted.
- **Ticks**: the emulator drops rendered frames when it is late, and the frame of a tick differs per boot. The tick of a frame is
  `60 x scene clock` (the `K` line: vertex buffer 11 word 28). The recorder limits the log by that clock
  (`EDEN_DRAWLOG_TFROM / _TTO`) and runs Eden at a third of full speed, where every tick is drawn; the report says how many of a
  window's ticks the game was sampled on.
- **Which request a draw belongs to**: the requests of `--fxlog` (tick, hash, size), the app's handle table (`EFFSET` lines) and
  the draw's clock: a draw of emitter `e` whose clock began the tick after a request of a set that has an `e`, preferring the
  request whose size is in the set block and whose textures the draw binds.

**Our side**: `SM_DRAWLOG` in a live `--quick` run (`engine/render/drawlog.h`): a `W` line per tick (the fighters) and an `E` line
per emitter and state: the adapter's tag (set, emitter, age, origin, axes, textures, whether the record's particle evaluator drew
it) and the world-space bounds, centroid, mean colours and first quads of the triangles it put into the draw list. Presentation
only; nothing is logged unless the variable is set.

**The report**, per move: the fighters' positions against the game's trace (a sim difference would move every effect), then per
set / emitter the ticks each side draws it and the discrepancies: `missing` / `extra` (one side only), `late` / `early` /
`life-long` / `life-short` / `gaps`, `pos` (centres apart by more than 1 unit and a fifth of the extent), `size-big` /
`size-small` (bounds' diagonal outside 0.75 .. 1.33), `psize-*` (a sprite's own half-diagonal), `count-*` (particles), `blend`,
`depth`. `roster` counts them by (kind, our draw path, sprite / model).

Limits: an emitter drawn by several requests at once is paired by the nearest centres; two sets with the same emitter names,
textures, size and request tick (SYS_HIT_NORMAL_S and its SHOCK) are told apart only by their textures; a model's bounds come
from at most 96 of its vertices; the fragment programs (colour, alpha, the combine) are not evaluated: colour differences are
read from the buffers by hand (section 3).

## 2. The reference runs

Fox and Pikachu's four specials on the ground and in the air (`sp_fox_ground`, `sp_fox_air`, `sp_pikachu_ground`,
`sp_pikachu_air`, with an idle Mario 72 units away), Skull Bash at full charge into him (`sp_pikachu_skull_long`), and Mario's
jab, tilts and smashes (`sp_mario_moves_fx`) as the regression set. Final Destination, one Eden boot each at a third of full
speed, 2 to 5 minutes. The fighters' places equal the game's trace on every window, so the rows are presentation differences.
Re-run them after any change to the effect evaluator and check that no window gets worse.

## 3. The classes

Rules read from the game's draws ("traced": a constant buffer, the vertex program, an instance record or the render state, checked
on more than one emitter; "inferred": fits the samples, not read from the program). All are in ult_vfx_rules.h and the
evaluator.

| class | rule | how known |
|---|---|---|
| **depth** | every effect draw of the game but one depth-tests (LEQUAL, no depth write): the record's depth test 0x899 | traced (claim `ult.vfx.record-state`) |
| **pos**: a ground / foot / status-code effect leaving along the wrong axis | the set matrix is the joint's frame for every request, including "top" requests; the offset is applied in that frame | traced: set matrices of every request (claim `ult.vfx.joint-axes`) |
| pos, on a mirrored fighter | a mirrored model's joint matrices are left-handed; the game's effect frames are rotations: "top" the facing's turn alone, another joint x, y and z = x cross y | traced (claim `ult.vfx.proper-joint-frame`) |
| pos: a placed-once status-code effect on a turned joint | it keeps the joint's axes of the tick it was placed | traced: SYS_DAMAGE_ELEC on the hip (claim `ult.vfx.joint-axes`) |
| pos: a fan of smoke one-sided | a circle volume's arc is centred on 0x848 and its equal parts stand on both ends | traced (claim `ult.vfx.arc-centre`); the jitter's reach inferred |
| pos: a trail riding with the fighter | record 0x753 = 1: the particle keeps the emitter's frame of the tick it was made on | traced (claim `ult.vfx.particle-follow`); value 2 not decoded |
| pos: geometry not pulled toward the camera | 0xD8 is a world-unit offset toward the camera for sprites and models, not scaled by the request size | traced (claim `ult.vfx.camera-offset`) |
| **life-long** | a particle of life L is drawn floor(L) frames; the tracks run on age / floor(L); a particle has moved one step when first drawn | traced: the vertex program and single-particle draws (claims `ult.vfx.particle-frames`, `ult.vfx.particle-clock`) |
| **size-small**: smoke sprites too small and square | velocity stretch: record 0x5F0 x the particle's last step moves each corner along the step by the cosine of its direction | traced (claim `ult.vfx.velocity-stretch`) |
| **count-many** | the equal parts multiply an emission only when the emitter emits on one frame; volume kind 6's 64 are directions | inferred (claim `ult.vfx.equal-parts-burst`) |
| **blend / cull** | 0x89F: 1 culls back faces, 2 front; 0x89E 2 subtractive | traced (claim `ult.vfx.record-state`) |
| **size-big**: camera-facing flash models (SYS_FLAME impactflash1) | the per-instance size attribute differs from the record's base; its source is not found | open |
| **count-few** on fast movers | emission by distance moved (fractional birth clocks); the record field is not identified | open |

## 4. What the game's draw holds

- Vertex constant buffer 9 **is the emitter record** (its first 2048 bytes): word `o / 4` is the record's offset `o` (the name at
  0x10, the size keys at 0x600, the centre offsets at 0xD0, the velocity stretch at 0x5F0). A vertex program is specialised per
  emitter feature; reading the one a draw uses says which fields that emitter's geometry depends on.
- A sprite's per-instance attributes: (position, life), (velocity, birth clock), [the last step, 0], (size, 1), four randoms,
  [rotation], [three matrix rows: the emitter matrix of the particle's birth, when 0x753 = 1]. A particle is hidden from
  `clock - birth >= trunc(life)` on.
- The vertex program's first two outputs are colour 0 with alpha 0 and colour 1 with alpha 1 at the particle's age (not compared
  by the tool).
- One draw per particle when an emitter's particles need their own blocks; the tool unites the draws of one emitter, request and
  clock.
- The centre of a spray of a few particles carries the random spread of their velocities: a `pos` row of a few units on a 10 to 25
  unit sprite emitter with the right count, extent and ticks is that, not a rule.

## 5. Rotation and sound check

The tool compares no sounds. Rotations are checked by rule on the set matrices: the frame of every "top" request (the joint's, a
proper rotation on mirrored fighters), the frame of placed-once status-code requests (the joint's when placed), particles of
0x753 = 1 (the frame of their birth). Each new rule that turns geometry needs the same check on the reference runs.

## 6. Open classes

What the reference runs still show, largest first, and the trace that would settle each:

| class | what it is | the trace that would settle it |
|---|---|---|
| pos | weapons' frames, the particle follow type 2, emission by distance on fast movers (the trail sits where ours emits), and the random spread of few-particle sprays | a weapon's set matrix against its posture; one type-2 emitter on a moving fighter; one emitter at two speeds |
| missing | emitters the evaluator does not draw (hit-set emitters, FOX_BLASTER_SHOT's), and request differences (the KO's SYS_DEAD, Skull Bash's SYS_H_SMOKE_A) | `--detail` on each: whether the emitter has particles (0x750), a start the instance never reaches, or a parent that emits it |
| life-short, life-long | emission windows: when an emitter stops (the instance's end against the game's kill), endless emitters | the fx log's kill lines against our instance ends, per set |
| size-big, psize | model emitters larger than the game's (SYS_FLAME impactflash1), sprite sizes with animated emitter scale | the per-instance size attribute against the record's base and the emitter's size track at the emission frame |
| extra | ours alone (SYS_DEAD2, SYS_FLYROLL_AURA, SYS_ACTION_SMOKE_H, SYS_DASH_SMOKE): requests | the fx log |
| count | emission by distance, equal parts on endless emitters | as pos |

## 7. Cautions

- A ribbon is read as a sprite (a quad per particle), so ribbon emitters show `size-*` rows that are the tool's.
- Colours are not compared, and an emitter the game draws with alpha 0 counts as drawn.
- A model's game-side bounds come from sampled vertices (a spiked star reads smaller than its extent); `size-big` rows on
  multi-vertex models are mostly that (section 9).
- Two captures of ours run at once drop ticks from the log: count the `W` lines.
- A capture stripped of its buffers (`STRIP=1`) cannot be placed again after a fix to `world`: record it again.

## 8. Other emitters

Any input script works: record a window around one special (Sephiroth's Flare burst, Falco's and Wolf's Blaster, the Ice
Climbers' Ice Shot hit) with `fxdrawrec.sh`, read the roster, open `--detail` on the largest class before fitting anything.

## 9. Model emitters by fitted matrix

`tools/gfxref/pmvfit.py` compares a model particle's scale and turn on both sides without the sampled-vertex extent of section 1:
`tools/gfxref/fd_eftcmp.py game --max-vert 24` on the game's rows, `SM_ULTFX_PMVERT=N SM_ULTFX_PMEM=names` on ours. The model
scale rule agrees within about 5 % for most emitters, so `size-big` rows on multi-vertex models are a sampling effect of the
tool, not a rule.
