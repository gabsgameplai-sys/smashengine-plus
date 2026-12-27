# Ultimate's fighter effects: what the game's draws say (PB-EFFECTS-RESEARCH, 2026-11-18)

Companion to `stage_effects.md` (the stage sets and the shader family) for the effects fighters request. Claims: `ult.vfx.fighter-mesh-xform`,
`ult.vfx.fighter-mesh-eft`, `ult.vfx.one-key-constant`, `ult.vfx.top-own-package`, `ult.vfx.dust-ztest`; divergence `ult.vfx.partial`.

## 1. Method: evaluate the game's own vertex program

Frames alone could not settle a mesh effect's size: the visible part of a model is cut by its textures, so "half as large" by eye was a partial arc of
a model drawn at the full size. The draw log gives the exact inputs of every effect draw, and the decompiled vertex program turns them into world
positions without any fitting:

1. `run_probe.py --headless --gpu --fxlog` with `EDEN_DRAWLOG_EVERY=2 EDEN_DRAWLOG_DETAIL=2` (bound textures per draw). Effect draws are the ones with
   an `ef_*` texture: `tools/gfxref/vsoracle/fxdraws.py LOG TEXHASH_LOGS` (texture names from the app's `SM_ULT_TEXHASH=1` lines) lists them per
   fragment shader and index count with their frames. Frames of the match: frame = tick + 417 on these boots (the request ticks of `--fxlog` against
   the first frame a set's textures appear; the K clock lines did not give it here).
2. A second boot with `EDEN_DRAWLOG_FS=<those fragment hashes>` and a short `EDEN_DRAWLOG_FROM/_TO` span: the constant buffers and the vertex attributes
   of each draw (`cbdump.py`). A third with `--dump-shaders` for the SPIR-V.
3. `vsoracle/mkvs.sh` decompiles the draw's vertex program (spirv-cross), turns it into C++ (`glsl2c.py`, `glslrt.h`) and builds it with
   `harness.cpp`; `runvs.py` feeds it the logged buffers, the instance's attributes and the model's vertices (`ulteffecttool PKG verts MODELID`, new)
   and inverts the camera (clip = vertex c8[32..47] x world). `fit.py` fits world = A v + b over the model: A's column norms are the model's scale per
   axis, A's rotation against the set matrix is the particle's own turn.
4. The decompiled programs and binaries are game-derived: they stay on the cache drive (`$SM_CACHE_DIR/pb_fxr/glsl`), only the
   tools and the rules below are in the repo.

Limits: the draw-log patch dumps vertex attributes 0..7 only; programs that read locations 8 / 9 (DK's Spinning Kong wind, Mario's cape wind) evaluate
with zeros there and their results are not used below. The `uv1` of DK's slap differs from ours by a constant 0.4 in u (a per-particle random the
attributes carry).

## 2. The rules found (constant buffer 10 of the vertex stage, per draw)

| words | meaning | evidence |
|---|---|---|
| 0..7 | the set's two colours (1 unless the script sets them) | every draw |
| 8 | the particle's clock (frames x the set's rate: LAST_EFFECT_SET_RATE gives 1.4 / frame on DK's slap) | DK slap, line |
| 10..11 | the set's rate | DK slap 1.4 / 1.8, line 1.2 |
| 13..15 | the request size | slap 1.9, line 0.9, wind 2, impact 2.3 |
| 16..27 | the emitter matrix, 3 x 4 rows: joint x offset x request rotation x size, then the emitter's 0x770 translation (x size) and 0x788 rotation | DK's down smash line: (26.2, 27.02, 2) = DK (46) + Ry(-90) [(2, 27, 18) + Rx(90) (0, 2, 30) x 0.9], rotation Ry(-90) Rx(90) Rx(-90) |
| 32..43 | the same rotation unscaled, another origin | |

Per particle (instance attributes, the slap's program): a3 = (position, life), a4.w = the birth clock, a5 = the base scale 0x9C0, a6 = randoms,
a7 = the start angles. A mesh vertex is then (claim `ult.vfx.fighter-mesh-xform`):

    world = T16 + R16 x [ Rot(start + spin) x (v * 0x9C0 * scale keys) ]      R16 carries the request size

- **The request size scales the model.** DK's smash slap (size 1.9): model scale 2.50 / 2.92 / 2.56 = 1.9 x (1.3, 1.5, 1.3) x the keys; the down smash
  line (0.9) 0.505 / 0.189 / 0.529 = 0.9 x (0.7, 0.5, 0.7) x (0.8, 0.4, 0.8). PB-NOTES-D had left it out.
- **The particle's turn** about the emitter's axes: the slap (emitter kind 0x8C4 = 19) turns by Ry(0x704 + spin), 1.43 rad at clock 4.2 =
  0.8727 + 0.1745 x (1 - 0.83^4.2) / 0.17; the down smash line (kind 27) by nothing although its 0x700 is (1.571, 0, 0), and its program's
  rotation attribute holds 0. So the start angles are applied for kind 19, not kind 27 (bit 3 of 0x8C4); two samples, Tier 4.
- **Placement of a "top" request** (claim `ult.vfx.top-own-package`): Mario's cape flash (his own package, placed-once EFFECT at (0, 5.5, 9)) sits at
  x 37 with Mario at 46 facing left: z along the facing; DK's forward smash SYS_ATTACK_IMPACT (ef_common, placed once at (22, 8, 0)) at x 19.5 with DK at
  41.5: x along the facing. Every FOLLOW of a fighter package (DK's slap and line, Mario's cape wind at x 36.5 = 46 - 9.5) is z-forward too. The split
  is the package, not FOLLOW against placed-once: claims `ult.vfx.cape-offset` and `ult.vfx.top-frame` agree under it.

## 3. The fragment programs of fighter meshes

DK's smash slap (`ef94753a` ArcAlpha, `aa487539` ArcLight) is the stage family's multiply combine: T = s0 x s1 x s2 (line12 x line07 x impact14, the
third's red as alpha), colour = mix(colour1, colour0, T.rgb) x the vertex colour x 0.5 (constant buffer 16 word 0), alpha = T.a x alpha x the depth
softness, both blended src-alpha / one-minus-src-alpha (ArcLight too: its 0x89E is 0). The vertex program already multiplies the colours by 0x3B0.
The uv sets come out of the program as `eft_uv` computes them (uv0 and uv2 exact, uv1 off by a per-particle random). So the second and third samplers
are what make the slap a partial arc (claim `ult.vfx.fighter-mesh-eft`).

A second family: Mario's cape wind (`4960326f`) cuts by an alpha threshold, alpha = clamp((tex.a x a - threshold) x 4), the threshold from the
alpha keys (0.65 -> 0.02 -> 0.89). Not implemented (its record word 0x8AC is 2 where the slap's is 0; one sample).

**Colour and alpha tracks** (claim `ult.vfx.one-key-constant`): a track with one key leaves the record's constant (0x9A0 / 0x9AC / 0x9B0); two or more
keys replace it. ArcLight: one alpha key 1.0, constant 0.4206, the program outputs 0.4206; Mario's cape wind: four alpha keys, the outputs follow the
keys (0.651, 0.174, 0.021, 0.494 at clocks 0 / 2 / 5 / 9) with 0x9AC = 0.021 not multiplied. Over ef_common and three fighters' packages 56 of 570
one-key alpha tracks differ from their constant (and 5 / 2 one-key colour tracks); every draw path read the key.

## 4. Native-code effects seen in the request logs

| request | where it comes from | ours |
|---|---|---|
| SYS_RUN_SMOKE on top at (0, 0, -2), every 5 ticks while Link holds the bow charge | status code (not in the bow's scripts) | already requested (status-code rule); drawn by the dash-cloud fit (claim ult.vfx.dash-cloud): opaque white x 1.8 alpha, the puffs stack into a ball because he stands still. Now depth-tested (claim `ult.vfx.dust-ztest`: the game's smoke quads draw with the depth test LEQUAL), which hides the part behind his legs; size / alpha / place still the fit's |
| hash 0x0425cbfc4f with every ground request (SYS_RUN_SMOKE, SYS_V_SMOKE_A, SYS_DASH_SMOKE) at the same offset | not in ef_common, the fighters' or any listed package: probably a ground-material set (stage / floor kind) | not drawn |
| SYS_WHIRLWIND_L under Mario's cape | status code | not checked |

Not covered: shield / guard, ledge grab, knockback smoke and hit-stop shake (no recording with them this round).

## 5. Open

- DK's hand slap impact2 (the "3 x too big" spikes): its program evaluates the model at 0.13 / 0.21 / 0.62 at clock 1 where 0x9C0 x the keys gives
  about 1.3; either the program needs an input the log lacks or the draw (index count 960) is not that model. Not resolved.
- Item / weapon emission (bomb `7d8ac574`, boomerang `76667ba6` / `5f7f39fe`): constant buffers captured (`pb_fxr/game/dlC.cb.txt`), the bomb's material
  vector c10[196..198] is (1, 1, 1) and c10[205] 1 (the cube reflection's tint); the emission term was not traced. Our 2.1 stage gain on them stays unmeasured.
- Per-effect MAE survey (task item e): not built.
- Alpha-threshold family (Mario's cape wind) and the rotation of programs that read attributes 8 / 9: need the draw-log patch to dump locations 8..15.

## 6. The emitter record and the request frame from the game's draws (PB-U-FXFIX, 2026-11-28)

Claims: `ult.vfx.ptcl`, `ult.vfx.effect-frame-flag`, `ult.vfx.flip-proper`, `ult.vfx.common-effect-colour`, `ult.vfx.alpha-dissolve`, `ult.vfx.alpha-input`.
Traces: `sp_mario_moves_fx`, Mario facing left at x 36 on Final Destination; the logs' rows are on the cache drive (`pb_u_fxfix/t/*.x.txt`).

**What a logged effect draw holds.** Vertex constant buffer 9 words 4 .. 11: the emitter's name. Buffer 10: words 0 .. 3 / 4 .. 7 the set colour x the emitter's
colour 0 / 1 (record 0x7AC / 0x7BC), 8 the emitter's clock (0 on the frame after the request's log tick), 13 .. 15 the request size, 16 .. 27 the set matrix
(3 x 4 rows; its translation includes the emitter's own 0x770). Fragment buffer 16 word 0: 0.5, the colour gain. A sprite emitter's per-instance attributes
are one 16-byte record per particle: (position, life), (velocity, birth frame), (velocity, flags), (size).

**Particles** (SYS_FLAME, request size 0.8). `fireImpact_f` (circle in two equal parts of radius 1, speed 0.1, size (12, 18, 11) +- 20 %, life 13 - 20 %):
two records at (-0.343, 0, -1.15) and (0.555, 0, 1.064), three frames later (-0.429, 0, -1.438): on the unit circle of the emitter's x-z plane, 0.1 a frame
outward, not opposite by the angle jitter 0x84C; sizes (11.14, 16.71, 10.21) and (11.30, 16.96, 10.36): one random for the three axes; lives 11.96 / 11.83.
`impact` (sphere, 2 particles a frame for 2 frames): four records, birth frames 0, 0, 1, 1, |position| 1.2 at age 2, sizes (6, 15, 1.5) x 0.93 / 0.86 /
0.67 / 0.73. `impactflash1` (interval 3, duration 6, life 4) is drawn on eight consecutive frames: emissions at 0 and 4. So 0x808 is the interval and 0x7F4
the first frame; `flareBase` (interval 9, start 0) is drawn from the first frame.

**The request frame.** Set matrices against the script's arguments (position of the tick after the log tick):

| request | script | translation - fighter | axes (x, y, z of the set) |
|---|---|---|---|
| SYS_FLAME | `EFFECT top (0, 8, 12) rot 0, random rz 360, flag 1` | (-12, 8, 0) | (0, -.39, .92) (0, .92, .39) (-1, 0, 0): the joint's, rolled 23 degrees |
| SYS_ATTACK_IMPACT (jab 1 / 2) | `EFFECT top (12.8, 6.2, 0) / (12.8, 5.8, -2.5), random y z 1, flag 0` | (-12.8, 5.77, -0.29) / (-12.8, 6.17, -2.26) | - |
| SYS_ATTACK_LINE (jab 1 / 2) | `EFFECT_FLIP top (-4, 6.2, 0) / (-3, 5.9, 0), flag 0, EF_FLIP_YZ` | (+4, 6.3, 0) / (+3, 5.9, 0) | (0, 0, 1) (0, 1, 0) (-1, 0, 0): the joint's, unflipped |
| SYS_ATTACK_LINE (forward smash) | `EFFECT_FLIP top (1, 7, -1) rot (0, -2, 0), flag 1, EF_FLIP_YZ` | (+1, 7, -1) | (-.03, 0, -1) (0, -1, 0) (-1, 0, .03): x and y turned over |
| MARIO_SMASH_ARC (up smash) | `EFFECT_FLIP top (1, 7, 0) rot (-30, -100, -80), flag 1, EF_FLIP_YZ` | (0, 7, -1) | Rz(80) Ry(100) Rx(-30) x diag(-1, -1, 1) in the joint's frame (residual 0.06 with the emitter's own 10 degree turn) |
| SYS_ATK_SMOKE | `LANDING_EFFECT top (0, 0, 0)` | emitter translations along -x | the joint's |

With the flag set the offset is in the joint's frame (z forward; facing left the joint's x is the world's +z); clear, it is (x along the facing, y, z toward
the camera). The axes are the joint's in both cases. EF_FLIP_YZ facing left with the flag set: x negated, the y and z angles negated and the frame's x and y
turned over, which is the x-mirrored frame of the earlier code with its y negated: a rotation. With the flag clear nothing is flipped.

**Colours.** SYS_ATTACK_LINE's six emitters and SYS_ATTACK_ARC's `arc1` carry the set colour (3, 0.7, 0.2) in both colour words, `arc1_add` (1.357, 0.317,
0.090) in the first (x its emitter colour 0.452): fighter_param `common_effect_0_r/g/b` of Mario. SYS_ATTACK_IMPACT, SYS_ATK_SMOKE and SYS_FLAME carry 1.

**Not settled by these traces**: the world size of camera-facing model emitters (the instance size attribute equals the record's base; frames show the star
and glow discs smaller than model x base x keys x size by about 1.4: evaluate vertex program `23b73342` with `tools/gfxref/vsoracle`); the fragment combine
of the smash arcs' core mask with their ramp (`2a20e125`, record 0x8FA = 1); whether the request's random ranges are +- the range or 0 .. range (two samples,
both within +- 1).

## 7. Emitter animations, endless emitters and the draw's clock (PB-U-PTCLALL, 2026-11-28)

Claims: `ult.vfx.wrap-no-restart`, `ult.vfx.emitter-anim`, `ult.vfx.endless-emitter`, `ult.vfx.fighter-scale`, `ult.vfx.colour-random`, `ult.vfx.draw-log-clock`;
divergence `ult.vfx.ptcl-all-open`. Traces: `sp_pikachu_skull_long` (the charge, frames 746 .. 785 of one boot), `sp_fox_ground` (Illusion's start).

PIKACHU_ROCKET_HOLD2, asked once at tick 340 (EFFECT_FOLLOW top (0, 4.5, 0) size 1), three emitters. Per frame one draw each: `flare1_add2` (model cmn_flare1,
program `5c461ebe`, blend src-alpha / one into the 960 x 540 target), `impactring1` (model, `2c1f70f2`, alpha blend, half resolution too), `flash1` (sprite,
`04447033`, alpha blend, full resolution). Set matrix size words 0.96 (Pikachu's scale), translation the joint's.

| emitter | record | attribute section | instance size attribute by birth clock |
|---|---|---|---|
| flare1_add2 | base (1, 1, 1), no spread | EASL (0.7 at 0, 1.4 at 60) | 0.863 at 14, 0.957 at 22, 1.038 at 29, 1.108 at 35, 1.202 at 43, 1.283 at 50, 1.365 at 57, 1.4 at 63 and 71 |
| flash1 | base 20, spread 30 % | EASL (11 at 0, 19.9 at 60) | 11.39 at 14 (13.08 x 0.87), 14.83 at 42 |
| impactring1 | base 1.7, spread 30 % | EASL (1 at 0, 1.9 at 60), EAC0 ((0.23, 0.654, 1) at 0, (0.46, 0.784, 1) at 25, (0.706, 0.879, 1) at 70) | 0.922 at 12, 1.297 at 36, 1.631 at 42; colour words (0.386, 0.742, 1) at clock 17, (0.564, 0.824, 1) at 44 |

So the track replaces the record's base (flash1's 20 never appears) and the particle keeps its birth value; the emitter colour track is read every frame. Births
come every 7th clock frame (interval 6) from one request for the whole charge although 0x7FC is 1: 0x7F0 (one-shot) is clear. At the status change (tick 399)
flash1 and impactring1 stop being made and are last drawn four frames later; flare1_add2 is still made ten frames later (not explained: its 0x764 is 0x15).

**The clock.** Word 8 steps by 1 or 2 between logged frames (flash1 of FOX_ILLUSION_START: 0, 1, 3, 4, 5, 7 on frames 866 .. 871; SYS_DOWN_SMOKE, rate 1.5: 0, 1.5,
4.5, 6, 9, 10.5), words 10 / 11 hold the step: the game skips rendered frames on these boots, so the frame number of a draw is not its tick.

## 8. Ribbons, children, loops and rays from the draws (PB-U-PTCL3, 2026-11-29)

Claims: `ult.vfx.stripe-kinds`, `ult.vfx.stripe-join`, `ult.vfx.stripe-history`, `ult.vfx.stripe-spline`, `ult.vfx.track-loop`, `ult.vfx.child-emitter`,
`ult.vfx.velocity-model`, `ult.vfx.hit-set-models`, `ult.vfx.wolf-bolt`; divergence `ult.vfx.ptcl3-open`. Captures on the cache drive (`pb_u_ptcl3/g/`, and
PB-U-PTCL2's `palwand`, `edgefire`, `skrel2`).

**A ribbon draw** (fragment programs 944a46c8, feaa86cb, dad7bb96): a triangle strip, two vertices per cross-section. Attribute 0: the centre in the world and the
signed width; attribute 1: the centre line's step and the place along the ribbon; attribute 2: the index. Constant block 12 of the vertex stage: words 4 / 5 the
head / tail alpha, 6 / 7 the head / tail width scale (EP03), 8 .. 15 the two colours, 16 the clock, 17 the cross-sections, 19 the life, 20 .. 22 the head's place (EP03).
PALUTENA_WAND_LIGHT4 trace1_2: 26 vertices for 3 points with 5 divisions, 12 more a tick (38, 50 ... 134); every span but the last is the Hermite curve of the claim to
the logged digits. EDGE_FIRE1_BULLET fireline1: per particle (ages 3 / 10 / 17 / 24 on one frame) 7 / 21 / 27 / 13 cross-sections, a frame later 9 / 23 / 25 / 11.

**Loops.** PIKACHU_CHEEK cheek1 is one particle with life 0x0FFFFFFF; the program's colour 0 output over clocks 0 .. 9 is (1.68, 1.07, 1.7), the same, (1.66, 0.593,
1.7), (1.6, 0.178, 1.6), (1.44, 0.19, 1.19) with alpha 0.111, and again: the three keys at 0.23 / 0.55 / 1 read at clock mod 5 over 5, x 0x3B0 = 1.7.

**Children.** `ulteffecttool PKG kids`: 227 child sections in 41 packages (SYS_HIT_ICE / _S and SYS_FREEZER fragment_front -> flash2, SYS_SLEEP bubble1 ->
bubble_end1 / 2, SYS_RECOVERY line1_1 -> line1_2 / flare1, SYS_BOMB main3 flare2 -> smoke3 in ef_common). Only children have words at 0x7D8 .. 0x7E4 (flags) and other
values than 1 at 0x7E8 / 0x7EC. flash2's instance records carry an identity matrix, world places beside the fragments and birth clocks 3 / 4 (POPO_ICESHOT_SMASH,
0x7F8 = 5) or 4 / 5 (SYS_HIT_ICE_S, 0x7F8 = 20): floor(life x percent / 100) frames, then the child's own rate of 0.3 a frame reaching 1.

**Camera offset.** The effect programs apply record 0xD8 in one of two ways by bits of block word 20 (set at run time; the file's word is 0): bit 30 moves the vertex
toward the eye in the world, bit 29 changes the clip-space depth alone. Every draw with an offset in the Falco, Wolf and Ice Climbers captures has bit 29. Both leave
the pixels where they were; `fxdrawdiff`'s world place of such a draw is the unmoved one, ours the moved one: a `pos` row up to the offset's size that is not on screen.
