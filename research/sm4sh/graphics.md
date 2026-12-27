# Smash 4's graphics: what the game does, what we draw (2026-10-03)

The question: our Smash 4 fighters "could be improved". Compared against Cemu frames of the real game on Battlefield
and Final Destination, then the renderer moved toward them using the stages' own light files. Ultimate's side, and how
the comparison works (the same tools): research/ultimate/graphics.md.

## What the community knows (sources)

- **sm4sh_lib** (https://github.com/ScanMountGoat/sm4sh_lib, pushed 2026-08): `sm4sh_wgpu` generates each shader's
  fragment code from a database mined from the game's `shader/texas_cross.nsh` with a Cemu RenderDoc capture
  (`sm4sh_shader`), so its building blocks are the game's (the database itself isn't in the repo). Its uniform defaults
  are "taken from Rosalina c00 on Miiverse stage" (`renderer.rs`): `light_dir_color1` 0.75 grey toward (0, -0.843,
  -0.538) (the way the light travels), `light_dir_color2` 0.2, `ceiling_color` 0.15, `ground_color` 1.0,
  `char_shadow_color` (0.315, 0.318, 0.35), `g_ibl_color_offset` 0.15, `light_map_color_gain` 0.4875. From its
  `model.wgsl` (texas_cross.64/.79/.105): normal maps store z; Blinn-Phong `pow(N.H, NU_specularParams.y)`; the fresnel
  `pow(1 - N.V, 1 + NU_fresnelParams.x)`; colour tints `(c - max(c)) x amount + 1` from the colours' alpha; the sphere
  map's UV. Textures are not linearised (the game shades in gamma space; an HDR range of 0.5 / 2.0 in its buffers).
- **Sm4sh-Material-Research** (https://github.com/ScanMountGoat/Sm4sh-Material-Research): `Properties.md` (every NU_
  parameter's fields), `Shaders.md`, `Textures.md` (global texture ids: the stage's reflection cube, a white light map,
  the VSM).
- **Smash Forge** (https://github.com/jam1garner/Smash-Forge): `Shader/Nud/SmashShader.frag` is a hand-written
  approximation (half-Lambert, soft lighting, a fresnel hemisphere with exponent 2.75 + param, linearising with 2.2, an
  `-0.5 lum` "energy conservation"); `Filetypes/Animation/LIGH.cs` reads a stage's `animation/light.bin`;
  `Filetypes/Params/LightSetParam.cs` and `param_labels/light_set_param.ini` the stage's `render/light_set_param.bin`
  (colours as HSV, value may pass 1; a light's direction from three rotations); wiki
  https://github.com/jam1garner/Smash-Forge/wiki/Stage-Lighting.
- Post: no colour-grading LUT in any source or in the game's buffers; bloom in sm4sh_wgpu is a TODO ("figure out the
  actual shader"); the game's post has depth of field, sun shafts, glare, lens flare, an outline and a GI buffer
  (sm4sh_wgpu's FB0 names).

Conflicts: the fresnel exponent (Forge 2.75 + p, the game's shader 1 + p: we use the game's); the light direction's sign
(Forge adds the light to the eye; sm4sh_lib's `light_dir` travels with the light: we use the latter, and the dawn sky's
glow agrees); gamma (Forge linearises, the game doesn't: we stay in gamma space).

## What the game's own files say

- `render/light_set_param.bin` (Battlefield and Final Destination): its first field is 0 on both, which Forge's labels
  read as "use the lighting animation in animation/light.bin". Its fighter light (entry 4) on Battlefield is HSV (54,
  0.11, 1.0); Final Destination's (200, 0, 1.0); its "char diffuse / ambient" fields 0.85 / 0.65 (Battlefield) and 0.6
  / 0.4 (Final Destination).
- `animation/light.bin` ("LIGH", claim sm4sh.stage.light-bin): v5, Battlefield 2401 frames x 3 ticks (a 2-minute
  cycle: dawn at the start, day around tick 2400, sunset around 3600; the emulator's frames over a match show the same
  cycle), Final Destination 721 x 10 ticks. Five colour tracks (the fighters' fresnel sky and ground, their ambient sky and
  ground, the reflection colour) and per frame 17 light sets x 4 lights {on, direction, hue, saturation, value}; set 0 is
  the fighters'. At tick 400 on Battlefield (frame 133): the key travels toward +x (from the left, where the dawn glows)
  in a lilac blue (hue about 250, saturation 0.45, value 0.7), the ambient sky lilac (about 205, 175, 215), the fresnel
  sky a saturated blue (about 90, 85, 255). On Final Destination (frame 40): a pale blue key from above right (0.62, 0.64,
  0.70), a grey 0.2 fill from below, the ambient sky blue-grey (135, 146, 169) and ground white.
- So the cool, moody look of the game's fighters at a match's start on Battlefield is the dawn of the stage's day cycle,
  not a constant grade.

## What changed in our renderer

- `sm4sh_model.c`: a stage's `animation/light.bin` read with its models (`sm4sh_stage_light_parse`, `_at`: the frame at a
  tick, linear between frames, looping); the materials' fresnel exponent (NU_fresnelParams.x, `RmDraw.fres_pow`, in the
  struct's padding: its size, and so the import caches' layout, unchanged).
- `mesh_gl.c`, MeshView `amb_mode 1`: the ambient as a sky/ground hemisphere and a fresnel hemisphere x NU_fresnelColor x
  (1 - N.V)^(1 + NU_fresnelParams.x) added after the program (the soft-lit materials take the new ambient too).
- `models.c`: the fighters on a Smash 4 stage with a light.bin take its set 0 lights (directions and colours at the match's
  tick), its ambient and fresnel hemispheres; the stage keeps its stand-in preset. Gains: key 1 (the file's own
  value), ambient 0.6, fresnel 1 (calibrated on Battlefield, checked on Final Destination).

## Results (as research/ultimate/graphics.md: OKLab, ours minus the game's)

| | before | after |
|---|---|---|
| Battlefield, mean abs dL / dC, loss | 0.102 / 0.022, 0.0167 (all too bright and warm) | **0.064** / 0.019, **0.0087** |
| Final Destination | 0.084 / 0.017, 0.0141 | 0.084 / **0.013**, **0.0107** |

Per fighter after, Battlefield (dL / dC / dSD): Bowser +0.008/+0.011/+0.014, Link +0.020/+0.014/+0.045, Mario
+0.045/+0.031/-0.003, Kirby -0.053/+0.025/+0.022, Pikachu -0.153/-0.018/+0.010, Cloud +0.107/+0.013/+0.051.

How the stage changes the fighters (Final Destination minus Battlefield, dL): the game's are small and mixed (-0.07 to
+0.05); ours before ~0 for all; after +0.07 to +0.11 for Mario, Bowser and Pikachu (Final Destination comes out
brighter than it should against Battlefield's dawn), close for Link and Cloud.

Still off, and why:
- Too saturated (dC +0.01 to +0.03 on most): the game's fighters are softer. Unknown: the game's exact combination of the
  hemisphere ambient, the lights and the material colours (its generated shaders aren't public); no bloom/glare.
- Pikachu too dark (-0.15 on Battlefield) and Cloud too bright: per-material terms (soft lighting, ramps, the reflection
  maps, NU_colorGain/Offset) still follow Forge's approximations or are missing. (Fixed below: the game's own shaders.)
- The stage itself keeps the stand-in lights (its 16 light sets aren't applied); light_set_param.bin is read for nothing
  yet; area lights (`area_light.xmb`) and light maps aren't imported; our Battlefield's sky doesn't follow the day cycle.
- Our P2 in Smash 4 and Ultimate quick matches walked left in screenshot runs (the scripted demo input); `$SM_SHOT_IDLE`
  stops it for comparisons.

Sheets: `/tmp/smashengine/gfxref/out/{before,after}/sheet_sm4sh_{battlefield,fd}.png`.

## The game's own shaders: Kirby's red, Jigglypuff's dark (2026-10-03, later)

The user: "Kirby is more reddish in that game and Jigglypuff is very dark". Both were our reading of the soft lighting
(Smash Forge's), and most of the rest of the light model was a guess. This time the game's shaders themselves were read.

How (tools in `/tmp/smashengine/sm4shcol/`, research only): a small library injected into the background Cemu
(DYLD_INSERT_LIBRARIES) turns on Cemu's shader dump and takes the game's own frame through Cemu's screenshot path (no
window capture: it works with the screen asleep) and scans guest memory for the FB1 uniform block. The game's
`shader/texas_cross.nsh` (NSP3, a GFD per program) gives each shader id's GX2 headers: the uniform and sampler names. A
dumped pixel shader matches its GFD program byte for byte; its `uf_remappedPS[k]` are mapped back to names by walking the
R600 code's constant-buffer reads in LatteDecompiler's order. So for each material (its flags = the shader id) we have
the game's own formula, and FB1's values at a tick.

What the game does (claims sm4sh.model.shading, .soft-light, .ramp, .ao-min-gain, .fresnel, .shader-db,
sm4sh.stage.light-set), all in gamma space:
- diffuse = clamp(colour x ao x (ground + ceiling x (N.y 0.5 + 0.5) + fill x N.L2 + key)); the key is lightDirColor1
  x N.L (texas_cross.63), x a ramp texture at 0.5 - 0.5 N.L (.75: Mario, the faces of Peach and Zelda; the ramp holds
  the skin's red terminator), or soft (.82: Kirby, Jigglypuff, Pikachu): x mix(1 - y (1 - charShadowColor), 1,
  smoothstep(0, z, N.L)) - the shadow side keeps 79% (Kirby) or 58% (Jigglypuff) of the key - then the colour's
  non-max channels pulled down by x (1 - L) on the shadow side only. Forge's version pushed the saturation (x = 3, in
  linear light) everywhere, so Kirby's mauve went red; Jigglypuff's x is 0, so we didn't soft-light it at all and its
  shadow side got the ambient alone.
- the ambient: light.bin's sky x light_set_param.bin field 31 (0.85 on Battlefield) at the top and its ground x field
  35 (0.65) at the bottom - our hand gain was 0.6 on both; Final Destination's fighters stand in its red and blue light
  areas (area_light.xmb), whose colours replace those gains.
- the highlight: Blinn-Phong with NU_specularParams.y as the exponent (Mario's skin: 1, a broad sheen; we read x, 70),
  the fresnel: the sky's colour only (no ground hemisphere), fading on normals facing down; both screen-blended,
  tinted by the colour by their colours' alpha, at half the vertex colour.
- the 0x92 shaders are unlit; the reflection shaders add a cube map (not imported: the ambient stands in).

Ours (mesh_gl.c s4_light / s4_finish, RmDraw.s4, the shader table read from texas_cross.nsh by the fighter importer)
now follows that; stages keep the generic path, other games' renders are byte-identical.

Results, the real game against ours (OKLab L / C / hue; before and after as ours minus the game's, hue ours), at tick
400 with an empty look file:

| fighter | game | before | after |
|---|---|---|---|
| kirby (BF) | 0.519 / 0.122 / 2 | -0.080 / +0.008 / 9 | +0.007 / -0.002 / 360 |
| purin (BF) | 0.591 / 0.110 / 343 | -0.137 / -0.037 / 345 | +0.004 / -0.002 / 345 |
| mario (BF) | 0.384 / 0.102 / 334 | +0.066 / +0.012 / 329 | +0.004 / -0.011 / 340 |
| pikachu (BF) | 0.556 / 0.112 / 83 | -0.118 / -0.027 / 82 | +0.000 / +0.002 / 83 |
| peach (BF) | 0.530 / 0.102 / 357 | -0.033 / -0.015 / 346 | -0.045 / -0.015 / 356 |
| zelda (BF) | 0.542 / 0.048 / 323 | +0.060 / +0.031 / 312 | +0.015 / +0.012 / 324 |
| marth (BF) | 0.217 / 0.033 / 263 | +0.161 / +0.026 / 270 | +0.069 / +0.008 / 290 |
| captain (BF) | 0.391 / 0.066 / 302 | +0.121 / +0.026 / 314 | +0.011 / +0.000 / 319 |
| kirby (FD) | 0.602 / 0.092 / 355 | -0.087 / +0.016 / 10 | +0.006 / -0.006 / 359 |
| purin (FD) | 0.657 / 0.082 / 5 | -0.203 / -0.034 / 355 | +0.001 / +0.002 / 4 |
| mario (FD) | 0.477 / 0.093 / 334 | +0.042 / +0.018 / 349 | -0.010 / +0.001 / 335 |
| pikachu (FD) | 0.638 / 0.123 / 89 | -0.183 / -0.029 / 99 | -0.001 / +0.009 / 93 |
| peach (FD) | 0.611 / 0.083 / 352 | +0.017 / -0.002 / 1 | -0.002 / -0.007 / 354 |
| zelda (FD) | 0.637 / 0.027 / 23 | +0.052 / +0.000 / 316 | -0.015 / -0.003 / 7 |
| marth (FD) | 0.302 / 0.063 / 270 | +0.222 / +0.004 / 250 | +0.033 / -0.023 / 250 |
| captain (FD) | 0.387 / 0.046 / 29 | +0.095 / +0.020 / 294 | -0.006 / +0.001 / 15 |

Mean |dL| 0.105 -> 0.014, mean |dC| 0.019 -> 0.006, mean hue error 18.7 -> 7.3 degrees. (The fighters' masks: GrabCut in
hand-set boxes on the game's frame, our fighters-only render; their poses differ a little, P1 faces away in the game.)

Still off: Marth's cape (+0.07 on Battlefield) and Peach's dress (-0.045); the reflections (Mario's buttons, Peach's
crown) are flatter without the stage's cube map; no shadow maps (the game's self-shadowing darkens under arms and hats);
the light areas' edges are hard switches. The portraits keep their cached albedo layers: a re-bake picks up the new
albedo capture (the soft lighting no longer bakes its tint in); the game-lit composite takes the new ambient, the screen
blend and the sky-only fresnel at once.

Sheets: `/tmp/smashengine/sm4shcol/sheet_{kirby_purin,mario_pikachu,peach_zelda,marth_captain}.png` (real | before | after).

## Faces on the results screen (2026-10-04)

The user: "smash 4 seems to lack facial animations for victory poses". Three things drive a Smash 4 face, and the
results screen used one:
- the material animations' visibility tracks (material_anime_<set>.pac: which face, eye, blink and mouth meshes show),
  read before; but the 27 fighters who speak on the results screen keep their Win MTAs only in
  material_anime_<set>_lang.pac, which was left out (claim sm4sh.model.mta-lang). Mario's open-mouthed "Result" face
  is shown only there.
- the face bones: motion/bodyresult/face.pac (FaceJawN, the lips; the same 27 fighters), and the part packs beside it
  (pt1..3, sw1..2: ears, tails, capes, swords), which the results' loader didn't read (only main, lhand, rhand) (claim
  sm4sh.model.result-face).
- the material entries' NU_colorSamplerUV tracks: the irises' gaze, in matches too (claims sm4sh.fmt.mta-material,
  sm4sh.model.mta-uv).

All three now play (sm4sh_model.c demo_packs_load, vis_load, sm4sh_model_uv_at; models.c sm4sh_draw_posed). Not compared
against a capture of the game's results screen (the probe's direct setup starts the demo battle, which never reaches
results); checked by eye in the pose studio. Other games' match frames are byte-identical; a Smash 4 match differs only
in the eyes. Sheets: /tmp/smashengine/sm4shface/sheet_*.png. Smash 4's portrait bakes are keyed anew (bakeport_key), so
they re-bake.

## Smash 4's baked portraits under the studio light (2026-10-04)

The user: Smash 4 is "the least fidelity game with our current studio lighting"; the studio light, the materials, or how
the game's look is specified? Measured over 14 fighters' costume 0 in Melee, Brawl, Smash 4 and Ultimate (portraitbake
--dump, the user's look.toml through the new `--look FILE`, the app's composite on the CPU; OKLab of the opaque pixels;
the layers strip at half size):

| per game (means) | albedo L / C | albedo L90 | highlight layer mean / covered | composite (user's look) L / C | official L / C |
|---|---|---|---|---|---|
| Melee | 0.618 / 0.099 | 0.83 | 0.047 / 35% | 0.662 / 0.092 | 0.620 / 0.105 |
| Brawl | 0.667 / 0.079 | 0.90 | 0.000 / 0% | 0.726 / 0.081 | 0.609 / 0.072 |
| Smash 4 before | 0.478 / 0.068 | 0.64 | **0.093 / 58%** | 0.632 / **0.058** | 0.626 / 0.093 |
| Smash 4 after the fix | (same) | | 0.035 / 36% | 0.567 / 0.067 | |
| Ultimate | 0.575 / 0.070 | 0.71 | 0.014 / 20% | 0.667 / 0.088 | 0.651 / 0.082 |

Normal-map detail (0.18 against 0.15 to 0.19) and the baked occlusion (0.84 against 0.83 to 0.85) are in line with the
others: neither is the problem.

Two causes:
- **A capture bug (fixed)**: Smash 4's highlight layer took the shader's whole screen-blended term E (fresnel, highlight
  and reflection, gamma-space values) where the composite adds a linear highlight. Its broad sheens (Mario's skin has
  exponent 1, claim sm4sh.model.shading) and the sky fresnel covered the fighter in white, which the user's look (spec x
  2.593) multiplied: Zelda's hair and gold went grey-white, Mario's red pink, Link's green grey; Smash 4's composite lost
  15% of its albedo's chroma where Ultimate's gained 25%. Now (mesh_gl.c s4_finish, SPECULAR only) the layer holds the
  highlight and reflection without the fresnel (the composite's rim stands in for it, as for the other games), as the
  linear light the game's screen blend adds over the lit colour. Smash 4's bakes are keyed anew (bakeport_key's Smash 4
  version 2) and re-bake; other games' bakes and every match are byte-identical.
- **How the game is specified (not a bug)**: Smash 4's diffuse textures are dark (albedo L90 0.64, against 0.71 to 0.90):
  the game lights in gamma space with lights that sum past 1 and clamp, so a fully lit surface shows the texture itself,
  and its fighters in a match are as dark as our game-lit render (which matches Cemu frames within 0.014 L). Kirby's and
  Jigglypuff's pink and the skin's red terminator come from the soft lighting and the ramps on the shadow side, which an
  albedo can't hold. The official renders are offline renders, brighter and more saturated. So the composite needs
  Smash 4's own grade: [grade] sm4sh saturation 1.35, exposure 1.45 brings the 14 fighters to L 0.629 / C 0.088 (the
  official renders 0.626 / 0.093, Ultimate's composite 0.667 / 0.088).

Sheets: /tmp/smashengine/sm4shport/sheets/compare_{1,2}.png (the games side by side, before and after the fix),
options_{1,2}.png (the grade options).

## "Smash 4 fighters look dark in a match" (2026-11-06, s4light)

Measured (fighters-only renders, 1280x720, Mario / Kirby costume 0, OKLab L of the fighter pixels, tick 400; tools: SM_FIGHTERS_ONLY,
scratch scripts, not in the repo):

| Mario / Kirby L | SSB64 Dream Land | Melee Dream Land | Melee BF / FD | Brawl BF / FD | Smash 4 BF / FD | Smash 4 Omega (before -> after) |
|---|---|---|---|---|---|---|
| Mario | 0.518 | not run (stage name did not resolve) | 0.459 / 0.404 | 0.497 / 0.433 | 0.403 / 0.447 | Gw3 0.435 -> 0.566, Miiverse 0.436 -> 0.572, PunchOut 0.437 -> 0.399 |
| Kirby | 0.631 | not run | 0.764 / 0.698 | 0.716 / 0.607 | 0.526 / 0.594 | |

Smash 4 Battlefield over the stage's day cycle (Mario / Kirby L): tick 400 0.403 / 0.520, 1200 0.458 / 0.612, 2400 0.504 / 0.668, 3600 0.448 / 0.666.

- Dream Land is not playable in our Smash 4 (stages: Battlefield, Final Destination, Omega forms) and not in our Ultimate; the cross-game
  common ground is SSB64 and Melee only. Ultimate's fighters-only mask failed here (background not flat): not tabulated.
- Cause found, two parts. (1) Match start on Battlefield is the stage's dawn (light.bin tick 0: a lilac key at 0.34 / 0.36 / 0.74, ambient
  x 0.85): that is the real game (Cemu frames, tables above) and it is the darkest part of the 2-minute cycle; Kirby gains +0.14 L by
  tick 2400. Not a missing term: the fit at tick 400 is 0.014 L. (2) The game's diffuse textures are dark (L90 0.62-0.78 against
  0.84-0.90 of SSB64 and Brawl). Neither is changed.
- Real defect fixed: the Omega stages (Gw3 Flat Zone X, Boxing Ring, Miiverse) have no light.bin; their light_set_param.bin's first
  field is 1 and holds the lights. We gave their fighters the generic stand-in preset. Now set 0 (key, fill), the diffuse / ambient HSV
  fields and the fresnel sky come from the file (claim sm4sh.stage.light-set-file). The Miiverse values equal sm4sh_lib's
  "Rosalina c00 on Miiverse" defaults, which confirms the field meanings. Mario on Flat Zone / Miiverse +0.13 L; Boxing Ring -0.04
  (its file has top ambient 0, key 1.2; not checked against the game).
- Portraits: the baked game-lit composite (meshlook.h GameLight) takes the stage light of the portrait's stage; Battlefield / FD light
  is unchanged, so Smash 4 portraits do not change. No re-bake needed.
- Ground truth: the Cemu capture library of 2026-10-03 (/tmp/smashengine/sm4shcol) is gone and Smash 4 is a Wii U game (Eden is the
  Switch emulator), so no new frames; Dream Land / day-time frames of the real game remain to be captured if the user still sees
  Battlefield as too dark after 1-2 minutes.

## How close is a Smash 4 match frame to the game's, and what would improve it (2026-12-02, PB-RENDER-S4)

The whole frame this time, not the fighters alone: the game's frame against ours at the same trace tick with the game's camera
(`tools/sidebyside.py`, Cemu's draw log), on Battlefield with Mario / Fox, Pikachu / Kirby and Marth / Peach (new rendering reference
scenarios `tests/sm4sh/gfx_bf_*.txt`: standing, then moves with effects; `gfx_bf_day_mario_fox` is the same stage 40 s later, at the
day of its light cycle; `gfx_jungle64_mario_fox` a second stage). They are not simulation tests: the suite runs `gfx_*` only when
`SUITE_ONLY` names them. A standing pair gives the tool nothing to place a frame by, so every range holds a projectile.

**Measure.** OKLab after a 1.5 px blur, per region of the 1920x1080 frame: the fighters (ours' fighters-only mask), the scene (rows
40-800 outside the fighters and the timer) and boxes of it (the dawn glow of the sky, the planet, the cloud sea, the ruins, the grass,
a side platform). dE = the mean Euclidean OKLab distance per pixel, dL = ours - game. (Scratch scripts, not in the repo.)

### What the game draws (one frame's draw log, Battlefield, tick 380)

226 draws: 48 into a shadow target, the fighters first (their programs sample the shadow map, texture 15), then the stage's opaque
draws, a half-resolution target for part of the translucent ones (composited back by transmittance), the bloom chain, the HUD.
- **Stage light** (claim sm4sh.stage.light-sets): per vertex, `ambientColor + sum of lightDirColor_i x clamp(N . -lightDir_i, 0, 1)` over
  three lights, the pixel program `texture x NU_diffuseColor x light x vertex colour (+ fog)`, in gamma space, unclamped until the
  frame buffer. Each model folder reads its own light set of light.bin (model.xmb lightset + 1): Battlefield uses 14 of the 16.
  Materials whose programs never read the light colours are unlit (sky dome, moon, neon lines, far glows).
- **Reflection programs** (a6101045 / a6101005: the platforms' tops, 6 materials on Battlefield; a7809945: Final Destination's floor):
  the lit colour screen-blended with `colour map alpha x the stage's cube map (at the reflected eye vector) x a factor from the vertex
  program` (NU_reflectionColor / NU_reflectionParams); the same program takes the fighters' shadow from the VSM (bgShadowColor).
- **Sun glare** (dawn and sunset only): a pass that writes `1.034 x (1 - d / 0.466)` around the sun's screen position where the depth
  is the far plane (d in NDC x units, y scaled by 9/16), blurs it along the ray to the sun (8 taps, mix 0.8) and adds it x a colour.
  The colour and the sun's position are light.bin's per-frame "effect" record (0.965, 0.349, 0.478 at tick 380; black by day, when
  the pass is not drawn at all). The radius and strength are one frame's values: their source is not found.
- **Bloom**: the bright pass on the half-size scene `c / max(c) x max(max(c) - 0.5, 0) x 2 x 4` (uniform (0.9, 4, 0, 0): the 0.9 is not
  read by this program), a chain of 9-tap downsamples to 1/64 of the frame, its last four levels combined `(b1 + 2 b2 + 4 b3 + 8 b4) / 15`, added to the frame.
  The frame buffer is 10-bit; the final pass is a 3x4 colour matrix (identity on Battlefield). No tone mapping, no grading LUT, no
  depth of field in these frames; no MSAA resolve (the game's edges are 1080p, unfiltered).

### Ranked differences (Battlefield; before = release 0x254)

| # | difference | measured (before) | cause | payoff / state |
|---|---|---|---|---|
| 1 | the whole stage in daylight at the stage's dawn: grass, cloud sea, ruins | scene dE 0.163 (t 426), 0.163 (t 416), 0.157 (t 536); grass dL +0.22, clouds +0.36, ruins +0.06 | the stage took a stand-in key / ambient instead of its light sets; unlit materials were lit | **fixed** (below): 0.073 / 0.080 / 0.078 |
| 2 | by day the lit stage too dark once it has its sets | grass dL -0.03 .. -0.07, clouds -0.09 (t 2420) | our lit channel clamps the light at 1; the game's sets sum past 1 by day (key 1.3) | **fixed**: grass -0.016, clouds -0.016 |
| 3 | additive glows, veins, cloud layers at the wrong level | clouds dE 0.087 -> 0.046 at dawn with it | NU_diffuseColor unread (0.53 .. 4.0) | **fixed** (claim sm4sh.stage.diffuse-color) |
| 4 | the platforms' tops too dark and flat | platform dL -0.16 (dawn), -0.13 (day), dE 0.14 .. 0.22: now the largest region error, and where the fighters stand | the reflection programs' cube term is not drawn (nor the stage's reflection cube imported); it was hidden by the over-bright stand-in light | high; to do 1 |
| 5 | no bloom | highlights: by day the game's frame gains on everything over 0.5 | Smash 4 matches run no bloom pass (postfx is Ultimate's only) | medium-high by day, low at dawn; to do 2 |
| 6 | the dawn's pink glare over the left third of the sky missing | sky box a* +0.052 game, +0.020 ours; dE 0.081 | the glare pass is not drawn | medium, dawn and sunset only; to do 3 |
| 7 | fighters: level right, pose and detail differ | dE 0.09 .. 0.16, dL -0.03 .. +0.04 | wait-pose phase (ticks are placed, the idle loop's frame is not), no self-shadow (VSM), reflection cube | low; the October fit stands |
| 8 | Battlefield's banners missing, a dark slab behind the right platform | by eye | `dyr_change_*` (the cloth set) is hidden by sm4sh_stage_model_shown; the slab is not identified | low-medium; to do 5 |
| 9 | ours a little sharper | Sobel mean of L 0.109 game, 0.124 ours (dawn, after) | texture filtering / mip bias, not AA (the game has none here) | low |
| 10 | move effects | by eye in the strips: Thunder Jolt's arc and spark, Final Cutter's blade and the hit flash are missing or smaller in ours; Mario's Fireball and the Blaster are there | the fighters' effect ports (not this pass) | per move; the strips are the reference |

Final Destination (the cached `sp_mario_n_hit` capture) is a different problem: the game shows another phase of its background cycle
(a nebula and a lilac, cracked platform) where ours draws the "space" sets on a flat navy clear (sky box dE 0.092, floor 0.13 .. 0.15).

### What changed

1. **The stage's light sets** (`sm4sh_stage_light_set_at`, `Sm4shStageModel.part_set`; models.c `sm4sh_stage_draw_sets`): the parts are
   drawn in runs of one light set, each with its three lights and flat ambient at the match's tick (opaque runs first, then the
   translucent ones). Stages without light.bin sets keep the stand-in light.
2. **Lit or unlit from the game's programs** (`program_reads_lights`, `Sm4shShaderInfo.lights`): a scan of the vertex and pixel
   bytecode in shader/texas_cross.nsh for reads of lightDirColor1-3. An unlit program's draws are texture x vertex colour; a program
   that reads no NU_specularColor loses the generic path's made-up highlight. This applies to every stage.
3. **The light is not clamped under the sets**: the lit draws' channel carries light / 4 and their program stage scales by 4
   (`set_light_k`), so a set that sums past 1 lights as in the game.
4. **NU_diffuseColor** as a stage after the material's program (colour x k x scale), for programs whose material block lists it.

`SM4SH_STAGE_NOSETS=1` draws a stage as before all four, `SM4SH_STAGE_NODIFFUSE=1` without the last; `SM4SH_STAGE_MATS=1` lists a
stage's materials (shader id, light set, lit / unlit, properties). Fighters, other games, the simulation: untouched.

### Before / after (scene = everything outside the fighters; dE, then dL in brackets)

| frame | scene | grass | cloud sea | ruins | sky (glow box) | platform |
|---|---|---|---|---|---|---|
| Battlefield dawn, Mario / Fox t 426 | 0.163 -> **0.073** | 0.236 -> 0.018 (-0.009) | 0.366 -> 0.044 | 0.075 -> 0.044 | 0.192 -> 0.081 | 0.227 (+0.19) -> 0.170 (-0.16) |
| Battlefield dawn, Pikachu / Kirby t 416 | 0.163 -> **0.080** | 0.211 -> 0.033 | 0.350 -> 0.078 | 0.076 -> 0.047 | 0.195 -> 0.081 | 0.165 -> 0.119 |
| Battlefield dawn, Marth / Peach t 536 | 0.157 -> **0.078** | 0.217 -> 0.016 | 0.343 -> 0.046 | 0.079 -> 0.053 | 0.182 -> 0.084 | 0.211 -> 0.171 |
| Battlefield, Fire Fox t 570 | 0.173 -> **0.115** | 0.212 -> 0.021 | 0.335 -> 0.047 | 0.089 -> 0.086 | 0.183 -> 0.093 | 0.196 -> 0.216 |
| Battlefield day, t 2420 | 0.125 -> **0.065** | 0.055 -> 0.030 | 0.062 -> 0.043 | 0.051 -> 0.014 | 0.167 -> 0.027 | 0.100 (-0.07) -> 0.143 (-0.13) |
| Kongo Jungle 64, t 424 (no light.bin: items 2 and 4 only) | 0.037 -> **0.020** | | | | | |
| Final Destination, t 412 | 0.101 -> 0.107 | floor 0.133 (-0.058) -> 0.154 (-0.087) | | | sky 0.092 -> 0.092 | |

The platforms (and Final Destination's floor, the same family of programs) are the one region that got worse: their diffuse light is
now the game's, and the reflection that makes up the rest of their brightness in the game is not drawn. That is to do 1, not a reason
to keep the stand-in light. The fighters' numbers do not change (their light was the game's already).

Checked by the game's own uniforms, not by fit: at ticks 380 and 2420 every stage draw's light block equals light.bin's set for its
folder (ambient and key within the frame interpolation).

### To do, in order

1. **The reflection programs** (a6101045, a6101005, a7809945 and their kin: every stage's glossy floor): import the stage's reflection
   cube (the material's second texture, a 64x64 cube), read the vertex program's factor (NU_reflectionColor, NU_reflectionParams),
   screen-blend `colour map alpha x cube x factor` over the lit colour. Needs a cube sample in the stage path (mesh_gl.c / mesh_gpu.c: a
   shared file) or the cube folded into the existing reflection atlas. Expected: the platform box from dE 0.14 .. 0.22 to the grass's
   level (0.02 .. 0.03); Final Destination's floor with it.
2. **Bloom for Smash 4** with the game's own numbers (above) on the existing postfx chain (per-game threshold 0.5, gain 8, weights
   1 2 4 8 / 15, in gamma space: the game blooms its display-referred buffer). Check first against the day frame whether the chain's
   result is added at full strength (the composite's blend state says so; a frame's bright cloud tops would show it).
3. **The sun glare** from light.bin's effect record (colour, sun position) as an additive radial pass between the far background and
   the stage; radius 0.466 and strength 1.034 until their source is found (a second dawn / sunset frame would say whether they move).
4. **Stages lit by light_set_param.bin** (38 Omega forms and the normal forms without light.bin): the same 17 sets x 4 lights are in
   the file's group 1 (claim sm4sh.stage.light-set-file reads set 0 only); feed them to `sm4sh_stage_draw_sets` as a constant.
5. **Battlefield's cloth set** (`dyr_change_160_2_O_OBJ_O_HIR_set`: the banners) and the dark slab behind the right platform.
6. **Final Destination's phases**: which background sets and which platform half show when (the game's frame at t 412 is not the
   "space" phase ours draws), then its floor (to do 1).
7. Smaller: the static NU_finalColorGain of materials without a gain track; vertex colours over 1 (the importer clamps 2 x colour at
   255); the stage draws' VSM shadow term (bgShadowColor) against our shadow pass; the fighters' self-shadow.

Status 2026-12-21 (S4-STAGE2; stages.md "Wave 2"): 1 done (the cube as a sphere map; by day within 0.03, at dawn still dark), 2 tried
and left off (the numbers wash the day frame out: other units), 3 done without the ray blur, 5 done (banners), 6 the floor done, its
brightness and the core orb's glow open.

A probe finding on the way: the Cemu probe's stage name `wufu` starts **Wily Castle**, not Wuhu Island (the game's frame of a
`stage wufu` recording shows the castle). The `stage_wufu` trace and claim sm4sh.stage.wufu-spawns ("the spawns are not the file's")
describe Wily Castle; sm4sh.stage.kinds needs a look at one frame per stage.

Strips (game | ours | difference, not in the repo): `/tmp/smashengine/render_sm4sh/{before,after}/<scenario>.png`; `fix1/` is items
1-3 without NU_diffuseColor.
