# Ultimate's stage effects: how the game does them, what we draw (PB-GFX-FD2, 2026-11-15)

A reference for any stage, worked out on Final Destination (FD). Claims: `ult.vfx.fd-stage-sets`, `ult.vfx.eft-combine`, `ult.vfx.eft-uv`,
`ult.vfx.fd-set-colour`, `ult.stage.set-vis`, `ult.shadow.fd-casters`; divergence `ult.vfx.ldr-effects`. The call-level history is in
`graphics_fd_diff.md`; the capture recipe in `probes/switch/NOTES.md` ("Draw log").

## 1. The pieces

| piece | where it lives | ours |
|---|---|---|
| effect package | `effect/stage/<folder>/ef_<folder>.eff`: EFFN handles (`STG_END_RINGAURA1` ...) around a VFXB (emitter sets ESET / emitters EMTR with a 0xAC0-byte record, the BNTX textures, the G3PR primitive models, the GRSN compiled shaders) | `ult_eff.c` parses all of it but GRSN; `ulteffecttool PKG list / set / dump / raw` shows it |
| which sets play, where | the stage's native code / scripts, not in the package. Each instance has a set matrix (vertex cbuf 10 words 16-27: 3 x 4 rotation x scale, translation, stage units), a colour (words 0-7), an alpha (word 12) and a clock (word 8) | `ult_vfx.c stage_ambient`: a table per stage (`kStageFx`, FD only) read off the draw log |
| emitter | the record: colour / alpha / scale key curves (0x3C0 ...), constants (0x9A0 colour0, 0x9AC alpha0, 0x9B0 colour1), three samplers (0x9F0 / 0xA10 / 0xA30), uv animation blocks (0x2C0 + 0x50 k), blend (byte 0x89E: 0 alpha, 1 add), mesh id (0x8C8), shader index (0x914), combine words (0x900, 0x910), rim fade (0x5C8 / 0x5CC), soft fade distance (0x5F4), alpha cut (0x5E8), colour scale (0x3B0) | mesh emitters of a stage: `draw_mesh_eft` (the game's shader); particles: the generic CPU particle path |
| shader | one compiled pair per emitter (GRSN), all of one family: see 3 | one program (`VFX_PROG_EFT`) parameterised by the record |
| passes | main HDR target (alpha / additive, depth-tested, no depth write); RINGAURA2's tori into a 960 x 540 target with a downsampled depth, composited One / SrcAlpha; bloom (5 downsamples, combine, 2 upsamples) and the tone map after | effects into our LDR scene after the meshes; no half-resolution pass, no bloom of effects |

## 2. Final Destination's sets (every battle frame)

- `STG_END_RINGAURA1` x1: the cyan swirl behind the left spire. Emitters: `ring1` (strip mesh, 192 tris, cloud00 x2 + grade00, alpha), `particleUV1`
  (spark03 x noise00, add), `particleUV2` (noise00 x fire_indirect00 x grade00, add), `particleArc1 / 2`, `particle2` (instanced quads, parts02).
- `STG_END_RINGAURA2` x4 under the main stage (scales 1.11 / 0.70 / 0.85 / 0.50): `torus1_back / _front` (cloud00 warping fire_indirect00, half
  resolution), `ring1`, `spark1`, `particle1 / 2`. Mostly hidden by the stage, in the game as in ours.
- `STG_END_SWARM` x1: four quad emitters of near-black smoke (colour1 0.013 / 0 / 0.032, alpha 3) warped by bomb_indirect00, far behind (z -163 and
  -763). Not drawn by us (no visible contribution found at the logged ticks; their world-space emitter places are not the record's 0x770).
- `STG_END_ELEC`, `STG_END_PARTICLE`: never drawn in ticks 75-3620.
- All sets: alpha 2, a colour track over the match (`ult.vfx.fd-set-colour`: white, then green-ish 0.8 / 1 / 0.8 from tick ~1000, grey 0.5 over
  1840-2708, white, then alternating tints every ~250 ticks), a clock equal to the match tick within 2 frames (one boot read +7).

## 3. The shader family (decoded; `ult.vfx.eft-combine`, `ult.vfx.eft-uv`)

Vertex shader (`6aa36f47` for meshes): colours = record constants (key 0; a stage set's mesh particle lives 2^28 frames, so its curves never leave
key 0) x the set colour x 0x3B0; uv k from the block at 0x2C0 + 0x50 k (scroll, offset, random offset, scale, random scale, turn) on the particle's
clock; the normal and the view vector for the rim fade; the clip position for the soft fade.

Fragment shaders: `T = combine(s0, s1, s2)`, `colour = mix(colour1, colour0, T.rgb) x vertex colour x 0.5`, `alpha = clamp(T.a x alpha0 x vertex
alpha) x rim x soft x set alpha`, discard at alpha <= 0x5E8. The combine from the record:

| record | combine | seen in |
|---|---|---|
| 0x910 == 2, 0x900 low byte 3 | s1 at uv1 + (s0.a x 2 - 1) x (0x100, 0x104) x curve(0x680); T = s1.aaaa x s2 | RINGAURA1 ring1 (`f05b29bf`) |
| same, 0x900 top byte 2 | u moved by s0.a, v by 0x104 alone; T = s1.aaaa | RINGAURA2 tori (`9a2bb77f`) |
| 0x910 == 2, 0x900 = 0 | u by s0.r, v by s0.a; T = s1 | SWARM (`ab17e800`) |
| 0x910 == 0 | T = s0 x s1 x s2 | particleUV1 / 2, RA2 ring1, spark1 (`a5054982`, `5d9fa4d7`, `c0052c3b`) |
| sampler 2 present | (rgb, r) of a clamped ramp (grade00 in all) | |

The ramp is the shape: ring1's grade00 is sampled at v = 0.77 - 1.56 v_model (turned 180 degrees, scale 0.78, offset 0.12, the v numerator 2 from the
sampler word 0xA74), clamped, so the band is the strip's outer half with a soft inner edge; with repeat it was a thin line.

## 4. Other stage machinery found on the way

- A set's own animation clip also carries a **visibility group** (`ult.stage.set-vis`): FD's dark loop hides its smoke card (k_flash001) and the far
  chains / tentacles for the last 700-940 frames of its 3101-frame clip; the game's draws vanish at the same ticks (within the phase's slack). Now
  read and applied for every stage set with a clip.
- **Shadow**: FD has the sun shadow like every stage (`ult.shadow.fd-casters`): the 21 depth-only draws are its casters, not a depth prepass.
- **Phase**: the loop offset 330 stays the minimum of a sweep 290-370 at ticks 300 / 800 / 1400; the visibility cross-check agrees within ~30 frames.
  The remaining sky error is the cards' shapes and colours (the fire / dark cloud layers), not their timing.
- **Entrance** (ticks 10-130): the game uses an intro camera and the fighters' entry animations; our match camera is fixed from tick 0. Not an effect
  difference; out of scope here.

## 5. What we implement (engine)

- `VFX_PROG_EFT` (`engine/fx/vfx_draw.h`, `engine/render/vfx_glsl.h`, both backends): the combine above, alpha and colour gains, the part of an alpha
  above 1 folded into the colour (the game's float blend), the ramp clamped. Any game's adapter can use it; only Ultimate's stage meshes do so far.
- `ult_vfx.c`: `tex_raw` (textures as stored: the gradient / radial / gain rewrites of `tex_of` were stand-ins), `eft_state`, `eft_uv`,
  `draw_mesh_eft` (set matrix placement, smooth normals for the rim fade, back / front culling by the emitter's name). `SM_ULTFX_NOEFT=1` restores
  the old fitted path, `SM_ULTFX_EFTA` / `EFTC` scale alpha / colour, `SM_ULTFX_EFTNOT2` drops the ramp, the sets take the colour correction (section 12; `SM_ULTFX_NOFDTINT`: white).
- Not done: soft depth fade, half-resolution pass and composite, bloom of effects (HDR effect pass), SWARM, the instanced particle emitters through the
  same shader (they still use the generic particle path), the 1277-1405 gap of the smoke card.

## 6. Measured (whole frame: `tools/gfxref/stage_mae.py`, blur 3, rows 60-820, fighters masked; swirl box x 0-1000 y 100-640; cyan IoU of the swirl box)

Game frames: the PB-GFX-FD `--gpu` boot (`$SM_CACHE_DIR/pbgfx/cap2/out_t*.png`); before = `SM_ULTFX_NOEFT=1` (the PB-GFX-FD
state of the stage effects), after = this branch (the effect shader and the set visibility). Other games' frames are byte-identical to the base
(Melee FD, Brawl Battlefield, SSB64 Castle at ticks 300 / 600).

| tick | whole before -> after | swirl box | cyan IoU |
|---|---|---|---|
| 300 | 20.35 -> 19.83 | 21.29 -> 19.30 | 0.054 -> 0.344 |
| 400 | 20.84 -> 20.62 | 19.49 -> 18.65 | 0.059 -> 0.327 |
| 500 | 20.87 -> 20.62 | 19.76 -> 18.84 | 0.075 -> 0.354 |
| 650 | 20.39 -> 19.55 | 22.58 -> 19.51 | 0.089 -> 0.348 |
| 800 | 20.82 -> 20.71 | 23.35 -> 23.08 | 0.130 -> 0.382 |
| 1000 | 21.52 -> 20.93 | 25.27 -> 23.00 | 0.169 -> 0.388 |
| 1200 | 22.35 -> 22.05 | 25.88 -> 24.58 | 0.149 -> 0.409 |
| 1400 | 22.07 -> 22.00 | 23.17 -> 22.91 | 0.121 -> 0.436 |

Captures of this round (game data, cache drive only): `$SM_CACHE_DIR/pbgfx2/cap` (ticks -45..960, every 4th frame, constant
buffers of `f05b29bf`, `fedb249a`, `ab17e800` every 20th, shots 10-800) and `cap_long` (ticks 590-3620, every 10th frame, shots 1000-3500).

## 7. The backdrop: worlds, their schedule, material animation and colour (PB-GFX-FD3, 2026-11-15)

The owner's playtest: "the biggest thing our engine currently isn't doing is drawing all the animated clouds and stuff in the background of Final
Destination". The cause was structural: FD's backdrop is not one loop but **three worlds that replace each other** over a match, and we drew the
first world's clip looping forever. Everything below is read from the game's files at run time; the timing rules come from one 9400-tick draw log.

### 7.1 The schedule (claims `ult.stage.fd-worlds`, `ult.stage.fd-world-phase`)

`stage/end/normal/param/end.stdat` (a prc; `ultx prc2xml`) holds, per world `w` in `dark -> median -> light -> dark`:

| key | dark | median | light |
|---|---|---|---|
| `landscape_<w>_models` | loop_dark_main | loop_space_main, loop_space_cube | loop_light_main, loop_light_shootingstar |
| `<w>_world_length` (frames from the world's arrival to its change) | 2080 | 2130 | 1950 |
| `landscape_<w>_to_<v>_models` | change_darkspace (931 frames) | change_spacelight (811) | change_lightdark (1001) |
| the change's stop frame (old world gone; unlabelled key) | 790 | 600 | 580 |
| the change's show frame (new world appears, its clips at frame 0; unlabelled key) | 800 | 750 | 930 |
| `color_correction_<w>`, `color_correction_<w>_to_<v>` | keyed gains | | |

One cycle is 8640 frames (2:24); a 2:30 match sees dark (from clip frame ~300 at tick 0), darkspace at ~1780, median at ~2580, spacelight at ~4710,
light at ~5460, lightdark at ~7410 and dark again at ~8340 (the PB-GFX-FD3 boot; another boot ran ~23 frames earlier). Each world's clip plays once per
visit (stay + stop frame < clip length); the clips' own visibility groups (`ult.stage.set-vis`) hide meshes inside a visit. The pattern (worlds as model
lists, a stay, a change set with stop / show frames, colour lists) is generic: a stage's `.stdat` with `landscape_*_models` keys can use the same table
(`kWorlds` in `ult_model.c`: the file, the world names in order and the two unlabelled keys per change).

### 7.2 What changes per world besides the sets

- **Material animation of CustomVector8** (`ult.stage.fd-cv8-anim`): the sets' clips animate CV8, the stage vertex shaders' colour multiplier and alpha:
  the median sky 0.5 -> 4, the light sky 2.05 -> 1 -> 0.37 (it fades as the world leaves), the cards' alpha fades them in and out. The runtime cbuf 9
  confirms it (the light dome's CV8 reads 1 where the file says 2.05). Applied for the dome, card and generic stage programs (`cv8_stage`).
- **Colour correction** (`ult.stage.fd-colour-correction`): the lists' gains go to the scene constants c11[20..22], which every stage vertex shader (dome,
  card, ring, stone) multiplies by; 0.5 grey through the dark -> median change, (1, 0.85, 1.1) / (1, 1.1, 0.9) tints in the median world, (1.1, 0.8, 0.8)
  then (1, 0.5, 0.5) and 0.3 through light -> dark. Applied as a per-tick gain on every stage set (`MeshView.tint`).
- **Light sets** (`ult.stage.fd-world-light`): `render/light/light_<w>.nuanmb` per world and `light_<w>_<v>.nuanmb` per change (light -> dark: 1001
  frames whose LightChr flashes with the lightning), plus `chara_<w>.shpcanim`, `stage_<w>.shpcanim`, `reflection_cubemap_<w>.nutexb`. LightStg0 and
  LightChr follow the worlds (a change's set holds until the change's clip ends); the stage preset (a fit to the dark world) follows LightStg0 as
  (ratio to the dark world's) ^ 0.5 per channel, a fit. The probes and cubes per world are not switched.

### 7.3 The shader families of the backdrop (all one fragment structure)

Every backdrop material is a variant of one fragment shader: `T = mix(mix(A, B, B.a x wB), C, C.a x wC)` (or A + wB B + wC C by a flag), `rgb = T x
material colour x m + add`, `m = colorSet1 x2 x CV8 x c13[0] x colour correction`, then a contrast about 0.09 and a saturation (neutral). The vertex
shader takes attribute 8 x3 as the weights and attribute 9 x2 as the multiplier: **colorSet5 is the weight set** (grey, 0..1/3) and **colorSet1 the
colour** (the earlier dome fit had them swapped).

| fragment | layers | where | ours |
|---|---|---|---|
| `06ab17f5` | 3, opaque | the three domes (dark_BG, BG_Space101, a_effect02), light_BG | dome3 |
| `34641475` | 3, premultiplied | darkcloud001, b_cloud01, lightball, explosion plane | dome3 (premultiplied) |
| `fedb249a` | 2, premultiplied | the cards: fire, flash, tentacles, chains' cards, spiral / sky clouds, shooting-star ring, dark streams, lightning | card2 |
| `de407907` | 2, opaque | the light -> dark tunnel, the lightning holes | card2 (now the whole SFX_PBS_00000018100x family) |
| `e112bfac` | 1, additive | ring lines, chains, waves, f_line | emission (round 21a) |
| `558aad83` / `2f2ecd2e` | 3 + a per-vertex light term | the median world's cubes (cube_fix, cube_disappear) | not decoded (drawn by the generic path, too dark) |

The dark dome's vertex shader (`51a4e7ad`, the `...80100` variant) adds the light set's point lights per vertex (c14 / c15); not decoded (the constant
add of `ult.shader.dome-fogadd` stays).

### 7.4 How the app's tick lines up with the game's

`--screenshot --ticks N` draws match tick N - 31 (the frames before the match start count): every earlier fit made against such frames (the dark loop's
phase 330, the ring pulse's 21) was 31 ticks off the game's clock. The ring pulse is now -10 and the loop phase 299 in match ticks; comparisons use
`--ticks T + 31` for the game's tick T.

## 8. The executable's rules applied (PB-FD-EXE, 2026-11-16)

How the game drives the stage, read from its executable: research/ultimate/stage_exe.md. What changed in the engine:

- **Effect placement from the stage's data** (claim ult.vfx.effect-locator): `stage/<folder>/normal/effect/effect_locator.xmb` (read by
  `ult_xmb.c`) replaces the fitted `kStageFx` table for every stage with a stage package. An emitter sits at the locator's matrix times its own
  record transform (0x770 / 0x788 / 0x7A0); the swirl and the four rings land where they did (the fitted matrices were that product), now read.
- **Who plays what, when** (claims ult.stage.exe-world-fx, ult.stage.exe-ringaura1): type-1 locators from the start (RINGAURA2 x4), the swirl
  for the whole match, **SWARM** in the dark world and **PARTICLE** in the light world (from the world's arrival to its stop frame, each emitter
  then living out its life), **ELEC** at the four `landscape_light_to_dark_effects` timings of the light -> dark change. The world schedule is
  `ult_stage_world_sched` (the same end.stdat read as the models). Game against ours (capture PB-FD-EXE, every 4th frame of the whole match):

| set | game (draw log) | ours |
|---|---|---|
| SWARM | 5-2637, 8341-9393 | -300-2640, 8340- |
| PARTICLE | 5461-8041 | 5460-8192 (per emitter: stop 7990 + its life) |
| ELEC | 7509-7525, 7609-7625, 7709-7725, 7809-7825 | 7510-7528, 7610-7628, 7710-7728, 7810-7828 |
| RINGAURA1 / RINGAURA2 | every frame | every frame |

- **The median world's cubes** (claim ult.shader.cube3): the domes' three-layer program on Texture0 / 1 / 10 with CustomVector13 (5) as the gain:
  they glow teal like the game's instead of drawing dark grey. The vertex shader's light term is left out.
- **Light sets cross-fade over 60 frames** at each change's start and end (claim ult.stage.exe-light-fade), as the executable's light setter does.

Not done (ranked by what the frames show): the stage's colour through light -> dark (our ring floor violet where the game's is red-orange: the
`stage_<W>_<V>` probe sets and the `chara_*` fighter probes per world are switched by the game, not by us); the cube clusters' arrangement (the
cube set's clip puts them elsewhere than the game's at the same tick: the glowing cubes now add error where they are misplaced); ELEC's bolts are
red where the game's are yellow-white (HDR colour above 1 clipped in our LDR effect pass: divergence ult.vfx.ldr-effects) and smaller; the
half-resolution effect pass (accepted, ult.vfx.ldr-effects); the dark dome's per-vertex point lights; the light world's horizon clouds; the
k_flash001 gap (1273-1405, the same in a second boot: the card's material has only an emission track, bound to no mesh, and no visibility key
there; cause still open).

**Frames** (capture PB-FD-EXE, `$SM_CACHE_DIR/pbfdexe/cap`, the game's tick T against our `--ticks T + 31`; `mae.py`: blur 3, fighters masked; whole = rows 60-820, backdrop = rows 60-460; before = release, after = this branch):

| tick | whole before | whole after | backdrop before | backdrop after |
|---|---|---|---|---|
| 300 | 18.45 | 18.53 | 19.27 | 19.34 |
| 1000 | 17.89 | 17.92 | 17.65 | 17.65 |
| 2000 | 22.21 | 22.10 | 20.21 | 20.26 |
| 2600 | 20.95 | 21.09 | 17.98 | 18.23 |
| 3000 | 20.98 | 20.61 | 17.36 | 16.58 |
| 3250 | 21.87 | 21.77 | 17.53 | 17.56 |
| 3500 | 20.91 | 21.60 | 15.83 | 17.11 |
| 3750 | 20.04 | 19.93 | 15.29 | 15.06 |
| 4000 | 20.68 | 20.91 | 15.90 | 16.38 |
| 4250 | 21.08 | 21.40 | 17.42 | 17.96 |
| 4500 | 22.05 | 21.94 | 16.66 | 16.38 |
| 4750 | 20.99 | 26.13 | 18.62 | 20.90 |
| 5000 | 21.95 | 21.92 | 19.96 | 19.98 |
| 5250 | 25.84 | 25.83 | 24.57 | 24.55 |
| 5500 | 27.80 | 27.82 | 28.52 | 28.61 |
| 5750 | 19.24 | 19.23 | 13.39 | 13.45 |
| 6000 | 27.16 | 27.18 | 23.02 | 23.06 |
| 6250 | 29.61 | 29.50 | 28.98 | 28.82 |
| 6500 | 29.38 | 29.47 | 29.17 | 29.22 |
| 6750 | 28.33 | 28.38 | 25.70 | 25.71 |
| 7000 | 24.87 | 24.88 | 17.76 | 17.80 |
| 7250 | 25.46 | 25.51 | 17.93 | 17.97 |
| 7500 | 30.66 | 30.65 | 32.70 | 32.68 |
| 7750 | 22.94 | 23.05 | 20.12 | 20.40 |
| 8000 | 22.90 | 23.11 | 15.10 | 15.47 |
| 8250 | 20.47 | 20.47 | 16.82 | 16.82 |
| 8500 | 17.15 | 17.15 | 16.28 | 16.29 |
| 8750 | 16.91 | 16.66 | 16.35 | 16.34 |
| 9000 | 20.46 | 20.41 | 22.41 | 22.45 |
| mean of 29 | 22.73 | 22.94 | 19.95 | 20.10 |

The means do not move: the effects are small on screen, the glowing cubes add error where the cube set's clip puts them away from the game's (3500 / 4000 / 4250), and our fighters' idle poses differ from render to render (4750: the fighter mask comes from another render; the stage there is unchanged). Other Ultimate stages (Battlefield and strip stages 2-8 at tick 331) are unchanged outside the HUD; other games' code is not touched.

## 9. The stage's light per world, effects before the bloom (PB-FD4, 2026-11-16)

### 9.1 What lights the stage meshes (claim ult.stage.fd-stage-probes)

The ring floor's shaders (vertex f911fe1f, fragment 89633459; the towers' 482962665 reads the same scene constants) light a mesh with:

- an **ambient** per channel `n.x c[4k] + n.y c[4k+1] + n.z c[4k+2] + c[4k+3]` (scene constants c11[76..87], the world normal, per vertex), times the
  material's bake map;
- **LightStg0** (c11 vec4 13 the colour, vec4 14 the direction) x N.L / pi, times the sun shadow;
- a GGX specular from the **reflection cube** of the world (fs_tex2_50);
- in linear light, then the scene's contrast / saturation and the grading.

The ambient is the stage probe set the controller names (stage_exe.md section 9): `render/stage_<w>.shpcanim` per world and `stage_<w>_<v>.shpcanim`
per change, keyed SHAN files whose first probe per key is the scene's term (the format and the coefficient map are in the claim). The files are
written so that the ambient is continuous: each world's fades over 90 frames to the coming change's colour, each change's over its last 90 frames
to the next world's. A world's set starts when its change's clip ends, the first world's at match tick 0, a change's at its start; the sets switch
at once. Checked over a whole match (cap2, c11[79] every 30 frames): 317 samples, mean error 0.0008.

| set | red (x, y, z, constant) | green constant | blue constant | what it does |
|---|---|---|---|---|
| dark | 0.163, -0.552, -0.112, 1.547 | 1.070 | 0.991 | a warm grey, lighter from below |
| dark_median | -1.650, 0.086, -0.321, 3.302 | 0.612 | 0.148 | red-orange |
| median | -0.007, 0.073, 0.001, 0.346 | 0.626 | 0.597 | a dim teal |
| median_light | 0.005, 0.028, 0.074, 0.406 | 0.399 | 0.389 | grey |
| light | 0.036, 0.129, 0.072, 0.462 | 0.419 | 0.486 | a dim blue-grey |
| light_dark | 2.564, -3.430, -0.119, 3.333 | 0.688 | 0.193 | red from below and from +x: the towers' sides red, the floor's top dark |

**Ours** (models.c models_draw_world_ult): the stage view takes that term (amb_mode 2, world-space L1 per pixel), LightStg0 of the world-light table
(claim ult.stage.fd-world-light, the same values as c11 vec4 13) as its one light, in linear light (MeshView.linear), and the world's reflection
cube (`reflection_cubemap_<w>.nutexb`, switched with the sets) for the specular. The earlier stage preset (a red key, fill and ambient fitted to the
dark world, scaled by a LightStg0 ratio ^ 0.5) is gone for Final Destination ($SM_ULT_NOSTAGESH brings it back). The gains, scanned over ticks
300 / 3500 / 7250 (whole-frame MAE, mean of the three; release 21.16):

| ambient x | LightStg0 x | linear | mean |
|---|---|---|---|
| preset-normalised (scaled to the preset's ambient on an upward face) | preset key x ratio | no | 22.12 |
| 1 | 0.3 | no | 19.59 |
| 0.5 / 0.3 | 0.1 / 0.06 | yes | 21.35 / 25.44 |
| 0.8 | 0.15 | yes | 17.99 |
| 1 | 0.2 / 0.35 / 0.45 | yes | 17.14 / 16.48 / 18.29 |
| 1.2 / 1.4 | 0.382 / 0.25 | yes | 18.19 / 18.54 |
| **1** | **1 / pi** | yes | **16.38** |

The best is the game's own ratio with no gain at all: the ambient as stored and the sun x N.L / pi. The cube's gain 0.5 beats 0 (17.47) and 1
(18.56). The colour now follows the worlds: the towers' sides turn red through light -> dark (game (116, 78, 73), ours (109, 84, 75) at 7250 in the
earlier scan, release (93, 107, 124)), the median world's towers are blue-grey as the game's.

The fighters take the world's probe set (`chara_<w>.shpcanim`, `chara_<w>_<v>.shpcanim`) and reflection cube at the same switches
(ult_stage_light_view). The fighters' probe reading (claim ult.stage.shpc) takes the linear terms with the sign pattern -y, -x; the stage's
constants show the game's own map has no signs (+x, +y). Whether the fighters' shader uses the stage's map is not checked (no fighter constant
buffers were logged); `$SM_ULT_CHARA_FLIP=1` applies it to the world sets for a test.

### 9.2 Effects in the scene before the bloom

The game draws its effects into the HDR scene target, depth-tested against the stage, before its bloom and tone map (section 1). Ours drew them
after the bloom, over the finished picture, with an empty depth buffer on the SDL_GPU backend: the swirl drew over the left spire. Now, whenever the
bloom runs (an Ultimate scene), main.c draws the effects into the scene's target before postfx_scene_end: they are occluded by the stage (the swirl
goes behind the spire as in the game), keep colour above 1 and bloom ($SM_FX_HDR=0: the old order). Other games' scenes have no bloom: their frames
are byte-identical (Melee FD, Brawl Battlefield, SSB64 Castle at tick 300). The ELEC bolts stay pink and too large: the particle path's vertex
colours are 8-bit (VfxVert.prim / env) and the effect program clamps its output, so the record's HDR colour still cannot reach the target; that and
the emitters' shapes are the remaining part of divergence ult.vfx.ldr-effects.

### 9.3 The median world's cubes (open; its transform reading is retracted in section 13)

The game's draw log against the cube set's visibility group (clip frame = tick - 2580): every cube_disappear mesh starts drawing when its
visibility key turns on (f 413, pillar_cube0Shape2 573, mergeA 150 / 193, snake_cubeA 3 / 43: within 5 frames), but inside the visible spans the
game skips the draw for hundreds of frames (mergeA0Shape1 drawn 153-513, 973-1566, 1806-2006 of its 150-2095) and ends early (bigCubeB at 1686,
pillar_cube0Shape2 at 2286): the cubes leave the view and are culled. Ours draws them over the whole span; at clip frames ~1500-2100 our merged
cluster (snake_cube_mergeA) stands where the game shows the snake chain (snake_cubeA) and its own merged cluster is off-screen. The clip time is
right (the starts agree), so the cubes' transforms are not: the cube set has 20 bones and 9 skin slots, and the cubes' vertex shader (3e2b03b3)
fetches a 64-byte matrix block per vertex from c3 (an index per vertex), so each cube may follow its own bone where our skinning collapses them.
Next: compare the cube meshes' per-vertex bone indices and weights (numshb) with the 9 slots our importer makes.

### 9.4 Smaller items

- **k_flash001 gap (ticks 1273-1405).** Not the material track: Shader_k_flash001's emission (CV3) at clip frames 1573-1705 flashes (3.57 at 1600,
  3.78 at 1740) and is not zero across the gap; no visibility key there. The draw is skipped by the game, not drawn black: the likely cause is the
  same view culling as the cubes (the card's bone moves it out of view over those frames; ours draws its sparks at the frame's bottom right). Open.
- **Boot phase.** Not a rule of the stage: stage_exe.md section 9 (the controller starts the first world at clip frame 300, nothing random).
- **Thunder / cube sounds.** `sound_entries` (end.stdat 0x170: model_name, tone_name, bone_name, keyon / keyoff) key 29 thunder and 10 cube sounds
  to the clips. The engine has no stage sound-effect path (ult_audio plays the stage's music only); not wired.
- Not done: the dark dome's per-vertex point lights (51a4e7ad), the light world's horizon clouds, the half-resolution pass of the tori, the
  lightning flashes frame by frame.

### 9.5 Measured (the whole match)

Game frames: PB-FD-EXE cap (tick T against our `--ticks T + 31`); blur 3, fighters masked (the union of release's, this branch's and PB-GFX-FD3's fighters-only renders, dilated 25); whole = rows 60-820, backdrop = rows 60-460; before = release, after = this branch.

| tick | whole before | whole after | backdrop before | backdrop after |
|---|---|---|---|---|
| 300 | 17.95 | 16.38 | 18.79 | 18.57 |
| 1000 | 17.40 | 16.06 | 16.37 | 16.20 |
| 2000 | 21.81 | 15.08 | 20.32 | 17.71 |
| 2600 | 20.02 | 13.23 | 17.54 | 14.79 |
| 3000 | 19.70 | 14.00 | 16.00 | 13.94 |
| 3250 | 20.91 | 15.20 | 17.42 | 15.51 |
| 3500 | 20.74 | 15.28 | 16.48 | 14.80 |
| 3750 | 19.04 | 14.12 | 14.54 | 12.93 |
| 4000 | 19.74 | 15.02 | 15.94 | 13.92 |
| 4250 | 20.68 | 16.50 | 17.69 | 16.01 |
| 4500 | 20.70 | 14.36 | 15.73 | 13.51 |
| 4750 | 25.66 | 17.12 | 20.88 | 17.80 |
| 5000 | 21.06 | 16.08 | 19.21 | 16.87 |
| 5250 | 25.12 | 19.51 | 24.14 | 21.44 |
| 5500 | 27.88 | 22.48 | 29.19 | 26.76 |
| 5750 | 17.91 | 12.67 | 12.46 | 10.71 |
| 6000 | 26.82 | 21.94 | 23.30 | 21.46 |
| 6250 | 29.79 | 24.97 | 29.57 | 27.91 |
| 6500 | 29.81 | 24.88 | 30.11 | 28.31 |
| 6750 | 27.88 | 23.30 | 26.05 | 24.49 |
| 7000 | 24.00 | 19.38 | 17.36 | 15.38 |
| 7250 | 23.51 | 16.67 | 16.08 | 12.93 |
| 7500 | 29.68 | 26.26 | 31.58 | 28.79 |
| 7750 | 22.10 | 18.44 | 19.58 | 16.39 |
| 8000 | 21.78 | 18.15 | 14.38 | 11.22 |
| 8250 | 19.61 | 15.96 | 16.28 | 13.27 |
| 8500 | 16.67 | 15.09 | 15.69 | 15.46 |
| 8750 | 16.37 | 14.78 | 16.17 | 15.90 |
| 9000 | 19.90 | 18.29 | 21.98 | 21.79 |
| mean of 29 | 22.22 | 17.63 | 19.68 | 17.75 |

Every tick improves, whole and backdrop rows (the stage reaches into the backdrop rows); the light world (5250-6750) keeps the largest error (its sky). Fighters (mean RGB inside their masks against the game's, mean absolute difference over 29 ticks): Cloud 15.3 -> 8.9, Pikachu 12.0 -> 15.6. With the world probe sets off for the fighters ($SM_ULT_NOWPROBES=1) Pikachu reads 16.7 at 3500 / 6000 / 7250 against 19.8 with them: the fighters' probe reading (its sign map and gain, claim ult.stage.shpc) is the open part.

## 10. Point lights, horizon clouds, the post's range, ELEC frame by frame (PB-FD5, 2026-11-16)

Capture `$SM_CACHE_DIR/pbfd5/cap` (game data, cache drive): headless `--gpu`, every tick 7500-7590 held for a shot
(`--shots held --shot-ticks 7500-7590`), sparse shots after (their real ticks are the "trace line" of run.out: an async shot after a held span
lags about 40 ticks), draw log every 5th frame over ticks 7375-8475 with the constant buffers of the domes (06ab17f5), tori (9a2bb77f), the
half-resolution composite (7e6f97aa) and ELEC (d00c6955). Claims: ult.shader.dome-plights, ult.shader.dome3-vweights, ult.post.scene-ceiling,
ult.post.fd-glare, ult.vfx.eft-life-keys, ult.stage.fd-flash-timing, ult.vfx.fd-halfres-tori, ult.stage.chara-flip-test.

### 10.1 The dark dome's point lights: decoded, and zero on FD

Vertex shader 51a4e7ad adds `0.5 x (c11[24..26] + L)`: L is a clustered point-light term, the cell from the vertex's world x / y (a 30 x 12 grid,
two depth slices at z 499.5, c10[140..149]), up to two light indices per cell in c15, 48-byte light records in c14 (position, cone, colour,
radius, direction, capsule length), N.L x a radius falloff (the formula is in the claim). Over every logged frame of a match the grid is empty
and c11[24..26] is 0; the only lights are ELEC's own (red 0.05, radius 468, at the bolts, one or two frames each), thousands of units from the
dome. The lights come from effects, not from the light sets (which hold none). The fitted constant bluish add (ult.shader.dome-fogadd) stood
in for the layer weights below; it is removed.

### 10.2 The horizon clouds (light world)

Three causes, found by hiding one material at a time (`SM_ULT_HIDEMAT`) and region means against the game:
- **Layer weights per vertex.** The dome / cloud vertex shaders pass colorSet5 x3 per vertex (wC = r, wB = a); ours used the mesh's means
  (a stage program has four vertex channels). The weights now ride in RmVertex.nrm x / w (the domes are unlit) and two new stage inputs read
  them (RM_IN_WTX / WTW). FD only: Battlefield's sky measures worse with them (13.34 -> 13.91), its shaders are not read.
- **The ground layer under the clouds** (ShaderfxShader123, `SFX_PBS_0000003a90084100`, fragment ee27e608) is the same three-layer mix with a
  normal-map push of Texture5's uv (left out): drawn by the generic path before, it showed a flat tan band with a hard top edge.
- **The bloom.** The white was ours: with the bloom off the cloud region (1300-1700 x 60-250 at 6500) reads (230, 197, 172) against the game's
  (240, 210, 181) and ours (246, 237, 226). The game's bright pass (1b4de458) takes its threshold and gain from render_param.prc `glare_param`
  (0.925, 3; c10[32..33] of every frame) on a scene that cannot exceed 2 in linear light (its A2B10G10R10 UNORM target holds half the
  colour). FD now uses 0.925 (the generic 0.7 stays: Battlefield is worse with 0.925) and the bright pass reads at most 2.

### 10.3 The half-resolution tori

The game: depth downsampled (f8a613bf) into a 960 x 540 A8B8G8R8 target, the tori drawn there (SrcAlpha / InvSrcAlpha, alpha accumulating
transmittance), composited with One / SrcAlpha (7e6f97aa: texture x vertex colour). Not built: with the tori hidden our frames change in
0.1-0.6 % of the pixels by 0.02-0.2 on average (ticks 1000 / 3000 / 5500 / 8000; they are under the stage), so their softness cannot show.
(The bright orb under the stage's front, white with a violet rim in ours, orange-rimmed in the game, is not the tori; it sits under our HUD,
rows 820+, outside these measurements: open.)

### 10.4 Light -> dark, frame by frame

| what | game | ours |
|---|---|---|
| ELEC draws (d00c6955) | 7509-7525, 7609, 7709, 7809 (+- 3 between boots); set colour (1.1, 0.8, 0.8) = the colour correction, alpha 2, scale 1 at the locator | 7510, 7610, 7710, 7810 |
| first LightChr flash (frames 150-165 of light_light_dark) | Pikachu (151, 116, 82) -> (165, 128, 88) over 7557-7572, back by 7590; Cloud flat; sky rows +6 at 7557 | Pikachu 136 -> 153 at 7560-7565, back by 7580; sky +6 at 7560: same amplitude, peak 3-5 ticks early, falls 10 early (the game's is smoother; no rule found) |
| ELEC's flare1 (x5 flare, radius 122) | not seen at 7721 (its life is 12 frames) | was a white disc over the sky for the whole instance; now its keys run over its life and it ends |
| ELEC's rings at eff_elec04 (7817) | a thin red bolt by Cloud's tower | still about 5x larger and pink (open) |

The effect program's output now passes 1 up to the game's ceiling (2 in linear light) in the HDR scene (Ultimate's effect program only).

### 10.5 Fighters' probe signs

`SM_ULT_CHARA_FLIP=1` over the 29 ticks: Cloud 8.0 -> 8.1, Pikachu 11.4 -> 12.5 (mean colour difference; better at 13 / 8 of 29 ticks): not
better, the default stays.

### 10.6 Measured (whole match)

Game frames: PB-FD-EXE cap (tick T against our `--ticks T + 31`); `mae.py` (blur 3, fighters masked by PB-FD4's fighters-only renders); whole =
rows 60-820, backdrop = rows 60-460; before = release (PB-FD4), after = this branch. Other games' frames byte-identical (Melee FD, Brawl
Battlefield, SSB64 Castle at tick 300); Ultimate Battlefield at tick 400 13.40 -> 13.31.

| tick | whole before | whole after | backdrop before | backdrop after |
|---|---|---|---|---|
| 300 | 16.49 | 13.22 | 18.58 | 12.95 |
| 1000 | 16.29 | 13.07 | 16.89 | 12.87 |
| 2000 | 14.64 | 12.60 | 17.37 | 14.06 |
| 2600 | 13.18 | 13.08 | 14.74 | 14.58 |
| 3000 | 14.29 | 13.07 | 13.97 | 12.14 |
| 3250 | 15.46 | 13.44 | 15.36 | 11.93 |
| 3500 | 15.52 | 14.05 | 14.90 | 12.73 |
| 3750 | 14.41 | 12.88 | 13.26 | 10.51 |
| 4000 | 15.54 | 13.88 | 14.14 | 11.05 |
| 4250 | 16.61 | 14.97 | 15.89 | 12.95 |
| 4500 | 14.89 | 12.88 | 13.82 | 10.29 |
| 4750 | 17.07 | 15.77 | 17.54 | 15.40 |
| 5000 | 15.92 | 14.79 | 16.63 | 14.93 |
| 5250 | 19.35 | 17.74 | 21.38 | 18.70 |
| 5500 | 21.80 | 15.10 | 25.91 | 14.36 |
| 5750 | 13.31 | 11.88 | 10.86 | 8.54 |
| 6000 | 21.94 | 15.72 | 21.16 | 14.44 |
| 6250 | 24.12 | 15.88 | 27.07 | 15.13 |
| 6500 | 24.17 | 16.12 | 27.57 | 15.64 |
| 6750 | 22.93 | 15.51 | 23.67 | 14.25 |
| 7000 | 19.51 | 15.99 | 15.38 | 12.20 |
| 7250 | 17.27 | 15.35 | 13.80 | 12.32 |
| 7500 | 26.56 | 23.32 | 29.31 | 24.45 |
| 7750 | 18.72 | 18.06 | 16.37 | 15.72 |
| 8000 | 18.68 | 18.38 | 11.50 | 11.40 |
| 8250 | 16.42 | 16.24 | 13.46 | 13.41 |
| 8500 | 15.78 | 13.66 | 16.29 | 13.08 |
| 8750 | 15.00 | 12.83 | 16.15 | 12.46 |
| 9000 | 18.25 | 14.98 | 21.63 | 15.99 |
| mean of 29 | 17.73 | 14.98 | 17.74 | 13.74 |

Every tick improves; the light world (5500-6750) most (backdrop 21-28 -> 14-16). Steps: dome add off + weights per vertex + the 3a900 variant
16.42 / 15.69, + FD's glare threshold 15.02 / 13.75, + the effects' range and keys 14.98 / 13.74. Fighters (mean colour difference): Cloud
7.7 -> 7.0, Pikachu 10.3 -> 11.8 (Pikachu's base is darker than the game's in the flash series too: 136 against 152).

## 11. The moving clouds and the transitions against the game's constants (PB-U-FD6, 2026-11-28)

Method: three headless `--gpu` boots with the draw log and constant buffers of the backdrop programs (every 10 ticks over 9400 ticks twice, every
frame over 7455-8900 once; game data, scratch `pb_u_fd6/cap`), and ours logging the same quantities per tick (`SM_ULT_UVLOG`, `SM_ULT_CV8LOG`,
`SM_DRAWLOG=/dev/null SM_DRAWLOG_EVERY=1`). `tools/gfxref/fd_constcmp.py` compares per draw key (fragment program, index count) by the draw's own
clock (vertex c11[28]); `fd_gainfit.py` checks the colour rule; `fd_fifo_filter.py` / `fd_dl.py` store and read the log (repeated constant buffers
become references: 9400 ticks in 11 MB). Everything below is traced (programs and constants) unless marked.

- **The clouds did not move** (claim ult.stage.fd-uv-scroll). Every backdrop material with CustomBoolean 5 / 6 / 7 scrolls by CustomVector6 / 31 /
  32 on its set's own clock; ours had the scroll opt-in and the domes excluded. Now on: 60 key x map rows agree with the game within a tick's
  phase. A side effect found on the way: any scrolling draw switched Battlefield's pool cube on for every stage draw (the floor washed pink); the
  cube now follows the water program only.
- **Layer flags** (claim ult.shader.layer-add). CustomBoolean11 adds the layers instead of mixing them, CustomBoolean2 zeroes the output alpha.
  The sum is in linear light: a new stage op (RM_OP_ADD_LIN) because the plain sum of encoded colours measured worse than the mix. On for the
  domes (the median sky, the dark -> median cloud and light ball); the cards' is recorded open (divergence ult.stage.fd-card-add).
- **The colour correction was a fit, and wrong by up to 0.7** (claim ult.stage.fd-colour-correction, corrected). The rule: lists start at the
  match's first tick / the change's start / the change clip's final frame, repeat after their last key, and the list before fades in over 60
  ticks while it keeps running. Max error against c11[20..22] over two whole matches 0.0005 (before: 20 ticks late everywhere, the median
  world's second round of tints missing, the light -> dark red cut 70 ticks early).
- **What a change draws runs one frame ahead** (claim ult.stage.fd-world-ticks): on the tick a change starts its sets already show clip frame 1,
  and the colour list follows; ours drew frame 0 there (clips, CustomVector8 tracks, light set one frame behind) and stopped the old world one
  tick early. The controller's own ticks (sounds, effect timings) stay where they were: the traced sound events sit on them. CustomVector8 now agrees within 0.03 on every unambiguous key (before: up to 0.19 on
  the tunnel's flicker).
- **Re-checked and standing**: the schedule (ult.stage.fd-worlds, fd-world-phase 300), the CustomVector8 tracks (ult.stage.fd-cv8-anim), the
  per-vertex weights; the scalar c13[0] is 0.5 and c11[23] is 1 on every backdrop draw of the match.
- **Not done**: the LightChr flash curve (no fighter constants were logged), ELEC's rings at eff_elec04, the swirl's warp sampler, RINGAURA, the
  cubes; the cards' add (above); the game skips whole draws our sets keep (change_spacelight's lines drawn only 5340-5460 of 4709-5519: culling
  or a visibility track, not looked up).

Measured (game shots of the cap/full boot at tick T against `--ticks T + 31`; blur 3; the fighters' standing boxes cut out because their idle
poses differ between runs; all = rows 60-820, sky = rows 60-460; before = release 0x232):

| tick | all before | all after | sky before | sky after |
|---|---|---|---|---|
| 300 | 15.59 | 15.54 | 17.01 | 16.89 |
| 1000 | 16.34 | 15.20 | 17.65 | 15.85 |
| 2000 | 14.54 | 14.19 | 16.64 | 16.04 |
| 2600 | 14.93 | 14.74 | 16.88 | 16.63 |
| 3000 | 15.08 | 14.43 | 14.95 | 14.00 |
| 3250 | 15.74 | 15.38 | 15.22 | 14.52 |
| 3500 | 15.87 | 15.05 | 15.56 | 14.22 |
| 3750 | 16.12 | 15.36 | 15.36 | 14.44 |
| 4000 | 15.71 | 14.16 | 14.60 | 12.30 |
| 4250 | 16.28 | 14.39 | 15.70 | 13.41 |
| 4500 | 15.65 | 15.54 | 13.67 | 14.12 |
| 4750 | 18.49 | 17.89 | 17.16 | 16.98 |
| 5000 | 16.78 | 14.99 | 16.84 | 13.95 |
| 5250 | 20.69 | 16.63 | 22.16 | 17.44 |
| 5500 | 13.28 | 13.33 | 12.06 | 12.10 |
| 5750 | 13.01 | 13.16 | 10.26 | 10.68 |
| 6000 | 15.69 | 15.19 | 14.90 | 14.06 |
| 6250 | 16.90 | 15.78 | 16.41 | 14.66 |
| 6500 | 17.34 | 16.29 | 17.22 | 15.54 |
| 6750 | 16.33 | 15.40 | 15.63 | 14.33 |
| 7000 | 15.89 | 15.45 | 13.42 | 13.02 |
| 7250 | 16.27 | 15.26 | 14.23 | 13.22 |
| 7500 | 31.51 | 30.90 | 35.62 | 34.49 |
| 7750 | 18.94 | 18.98 | 18.00 | 18.03 |
| 8000 | 20.96 | 16.79 | 16.02 | 14.89 |
| 8250 | 18.59 | 19.04 | 17.06 | 18.00 |
| 8500 | 17.61 | 17.39 | 18.68 | 18.32 |
| 8750 | 16.91 | 16.40 | 18.10 | 17.16 |
| 9000 | 19.28 | 19.18 | 22.19 | 22.02 |
| mean of 29 | 17.11 | 16.28 | 16.87 | 15.91 |

## 12. The fighters' light, the additive cards, ELEC and the skipped draws (PB-U-FD7, 2026-11-28)

Captures (game data, scratch `pb_u_fd7`): `cap/fl` (full speed, every logged frame of ticks 7380-8460 with the fighters' constant buffers), `cap/slow`
(a third of full speed, where every tick is drawn: 7396-7700, fighters, domes, ring floor, cards), `fxdd/g/elec4` (the effect draws of 7803-7834 through
`fxdrawdiff.py extract / world`, frames in `fxdd/shots`). Ours: `WLIGHTLOG` lines under `SM_ULT_CV8LOG`, `SM_ULT_PARTLOG` / `SM_ULT_PALLOG`, `SM_DRAWLOG`.
Claims: ult.stage.fd-light-fade, ult.shader.additive-premul, ult.vfx.stage-oneshot-start, ult.stage.fd-skipped-draws; corrected: ult.stage.fd-flash-timing,
ult.vfx.fd-set-colour.

| piece | the game (traced unless marked) | what ours had | now |
|---|---|---|---|
| LightChr flashes | the file's own frames (ramps, not steps), frame f on tick change + 2 + f | the same frames two ticks early; the earlier "the game smooths the steps" was a pixel reading of that lag | error 0.000 on 304 consecutive ticks (was up to 13) |
| light set fades | 60 frames, weight f / 60, strength and colour interpolated separately, the old set still running | the product faded in a straight line (up to 0.45 off mid-fade) | as the game |
| the change's end | the change's set holds to its clip's end (8411), then fades from its frame 0 | the table wrapped at the first world's clip start: the dark world's light from 8340, no fade | as the game (within a tick: full-speed capture) |
| additive cards (CustomBoolean2) | rgb x alpha in linear light, alpha only a factor on the light | the multiply on the encoded colour: the lightning (gain 20, alpha 0.05-0.12) invisible | visible; its shape and strength still differ (open) |
| effect sets' colour | the colour correction, exactly (689 frames of a match) | white (a fitted table, off) | the correction |
| ELEC's start | all five emitters from the request's tick | held back by 0x808: rings 4 of 8 frames, bolt 1 of 4, from 7816 | 7809, full lives |
| skipped draws | torn log frames, a visibility track ours had, and view culling | nothing wrong | no change; the earlier note is corrected |

Open, with what was found:
- **The lightning's look** (Shader_g_lightning001): constants, textures and world matrices equal; the game's is a wide burst, ours thin lines. Next: run the
  game's vertex program (vsoracle) on the three meshes for the coordinates it hands the fragment program.
- **ELEC's rings**: world extent right; ours a thick white-pink bolt for 8 frames, the game's thin and red. Missing in ours: three instances per emitter,
  the four-column flipbook, the second emission; the wrap mode of the ramp sampler is not read. lightning1 is drawn by the particle evaluator at a
  quarter of its size (117 x 119.5 against 32 x 28). flare1's keys equal the game's numbers, yet ours washes the sky pink for three ticks: its
  fragment program (944a46c8) is not decoded.
- **The cards' layer add** stays off (divergence ult.stage.fd-card-add, updated).
- **The swirl, RINGAURA's handles, the cubes**: not reached. The game's rows of the swirl and the tori for 7803-7834 are in `fxdd/g/elec4.rows.jsonl.gz`
  (their vertex program outputs per tick), ready for a comparison with ours' `E` lines.
- **Shots**: a frame of `--shot-at` is some ticks later than its label (about 3 at a third of full speed, more at full speed). The 29-tick table is
  sound for slow pieces only; 7500 and 7750 (streams, lightning) are not comparable frames.

Measured (game shots of pb_u_fd6 cap/full at tick T against `--ticks T + 31`; blur 3; fixed boxes over the fighters, x 50-410 y 330-790 and x 1430-1730
y 420-790; all = rows 60-820, sky = rows 60-460), on one build (this branch with release merged), this section's rules off (`SM_ULT_NOPREMULLIN=1
SM_ULTFX_NOFDTINT=1 SM_ULTFX_AMBSTART=1 SM_ULT_WLIGHTLAG=0 SM_ULT_WLIGHTPRODUCT=1`; the table's wrap cannot be turned off and does not touch these
ticks) against on: mean of 29 ticks 16.13 / 16.15 -> 16.05 / 16.10. Better: the dark world (300: 15.52 -> 15.14, 1000: 14.26 -> 13.51, 8500: 15.19 ->
14.65, 9000: 16.64 -> 16.04; the additive cards). Worse: 2600 (14.75 -> 15.22), 3250 (16.08 -> 16.46), 7750 (19.43 -> 20.02: the lightning now drawn,
against a frame of another tick). (PB-U-FD6B's own frames of release 0x233 read 16.57 / 16.74 with these boxes.) The changes here are in timing and
in pieces that show for a few ticks; their measure is the constants above, not this table.

## 13. The stage sets against the game's draws: frames, particles, colour kinds (PB-U-FD8, 2026-11-29)

Reused: PB-U-FD7's `fxdd/g/elec4.rows.jsonl.gz` (every effect draw of scene ticks 7803-7836 with buffers and vertex records), pb_u_fd6 `cap/full`
(a whole match every 10 ticks). New: `tools/gfxref/fd_eftcmp.py` (each mesh draw's own vertex program run on its logged vertices and instances,
against ours' `uvmeshv` lines: `SM_ULTFX_EFTVERT=N[,first age,last age]`), stage emitters named in ours' draw log (so `fxdrawdiff.py diff
--keep-stage --shift -31` pairs them by name), game frames at a fifth of full speed in `pb_u_fd8/cap/elecshots*` (game data, scratch).
Everything below is traced (programs, buffers, instance records) unless marked. Claims: ult.vfx.stage-ptcl-frame, ult.vfx.stage-mesh-particles,
ult.vfx.eft-colour-kind, ult.vfx.eft-ramp-second, ult.vfx.eft-uv-turn-flag, ult.vfx.stage-sprite-combine, ult.stage.fd-cube-matrices; corrected:
ult.vfx.stage-oneshot-start (its "not done" list), section 9.3 (retracted below).

| piece | the game | what ours had | now |
|---|---|---|---|
| the swirl's warp (ring1, f05b29bf) | sampler 0 (cloud00) at uv0; its alpha moves uv1 by (2a - 1) x (0.2, 0.1) x 1 (c9[64 / 65] x out 5.y), constant over time; T = cloud00(uv1).aaaa x grade00(uv2) | the same: 480 vertices x 34 ticks, uv2, both colours, alpha, vertex colour, set alpha and warp equal to 0.0000; uv0 / uv1 differ by one constant each (the particle's random offset) | no change. Not built: the soft fade (scene depth - fragment depth) / 3 units (c9[381], record 0x5F4) |
| every particle of a stage set | the emitter stands in its locator's frame at the locator's scale, world units | the evaluator read the instance's scale as a fighter's (/ 5 effect units) around a place that already held the emitter's translation: particles 0.19-0.29 x their size, extents 0.21-0.27 x, centres 24-31 units off (RINGAURA1 arcs), ELEC lightning1 0.18 x | extent 0.99-1.21 x, particle 0.88-1.39 x, centres 2-7 off (random places) |
| mesh emitters are particle emitters | one instance per live particle (attributes: place + life, birth, size, four randoms). ring1 / particleUV2 / tori: one particle, life 2^28 (record 0x8A8). particleUV1: life 100, one every 50 frames, alpha keys 0 -> 1 over 21 frames and 1 -> 0 over the last 20. ELEC's rings: three particles each at random places, life 8 x (0.8 .. 1), ring1_L twice | one standing mesh at the emitter; ELEC's keys run once at the emitter | one mesh per evaluated particle (up_eval): lives equal the game's (flare1 7809-7820, rings 7809-7815, ring1_L to 7824 with a two-frame gap the game does not have) |
| colour kind 0x8F8 = 1 (ELEC flare1, 944a46c8) | colour = texture x colour 0 x vertex colour; no colour 1. Alpha = key x a flicker (0.1, 0.775, 0.775 of the set's 2) | mix(colour 1, colour 0, texture): colour 1 (white x the set colour) on the dark texels | red, as the game; the flicker comes with the evaluator |
| **the pink sky wash** | it is ELEC's flare1: a red disc 260 units wide at eff_elec04 for 12 frames from the request, strongest on its 2nd frame (alpha 0.548 x 1.55); the game's frame shows the whole sky reddened for that tick | the same disc pink-white (the row above), and without the flicker | red; the game's frame is wider and softer than ours (open) |
| a ramp as the second sampler (ELEC rings, d00c6955) | alpha = ramp.r x texture.a, colour mix(colour 1, colour 0, ramp.rgb x texture.rgb); the ramp is a four-column sheet stepping a column every 2 frames, scrolling 0.03 / frame | the ramp's own alpha (1): bolts as thick as the texture, white; no columns; colours above 1 cut at 1 | thin, red at the rim; uv0 / uv1 of a vertex equal the game's but for the random offset; still brighter than the game's frame (open) |
| which samplers turn | the turn (0x34) is in the vertex program only where byte 0xA52 + 0x10 k is set: ring1 1 / 1, particleUV2 and RINGAURA2 ring1 0 / 1, particleUV1 0 / 0 | every sampler turned: particleUV2's noise ran across the band (uv0 off by up to 0.5, not a constant) | uv0 off by a constant (0.2547 on 480 vertices x 5 ticks) |
| a stage sprite with three samplers (ELEC lightning1, f825e882) | texture x texture x a round mask, the mask's red its alpha; mix(colour 1, colour 0, product) | the first sampler alone: a sheet of lightning | the product (stage sets only) |
| the cubes (section 9.3) | each cube mesh has one world matrix (vertex buffer 4); buffer 3 is the camera | the same matrices: every cube draw of the median world, every 150 ticks 2581-4681, is within 1 unit of one of ours' nine palette slots, and no cube mesh the game draws is missing in ours | no change. **Retracted**: 9.3's "the cubes' transforms are not right" and its per-vertex matrix reading; the spans the game leaves out are view culling (as ult.stage.fd-skipped-draws found for the streams) |

Open, with what was found:
- **STG_END_PARTICLE** (the light world's far field, z -800): the game holds 544 fragment1 (8 every 3 frames, life 50-200), 1111 swarm2 and 72 parts1
  as thin streaks; ours 34 / 57 / 3 round dots, a particle 0.34-0.59 x. The emission count per burst is not the record's 0x800 read as ours reads
  it (RINGAURA2 spark1: the game 4 every 10 frames, ours 1.6 x that), and the evaluator's buffer holds 96. The evaluator's, not looked up.
- **ELEC's brightness**: constants, coordinates and lives agree, the game's bolts are fainter and its lightning1 a faint web. Candidates not
  checked: the textures' channels as the program reads them (lightning05's rgb against its alpha), the ramp sampler's level clamp.
- **The swirl's look**: ours is blotchier than the game's band. The soft fade and the half-resolution tori remain unbuilt; flare1's sampler wraps
  (mirror / clamp, 0x9F8 / 0x9F9) are not applied in the mesh path.
- **SWARM** (dark world, 1064 particles from tick 1): still not drawn.

Measured as sections 11 / 12 (pb_u_fd6 cap/full shots, `--ticks T + 31`, blur 3, the fighter boxes cut), one build, this section's rules off
(`SM_ULTFX_AMBOLDK=1 SM_ULTFX_EFTNOPTCL=1 SM_ULTFX_EFTOLDCOL=1 SM_ULTFX_AMBSPRITE1=1 SM_ULTFX_EFTNOT1RED=1`) against on, before the turn flag: mean
of 29 ticks 16.09 / 16.11 -> 16.06 / 16.06 (all / sky), the swirl's box (x 0-1000, y 100-640) 20.58 -> 20.53. Worse where the far particles
show (5750: sky 12.07 -> 12.28, 6000: 14.57 -> 14.85, 8000: 16.15 -> 16.45: dots at their size where the game has streaks). These pieces are
small or last a few ticks: their measure is the per-draw table above.
