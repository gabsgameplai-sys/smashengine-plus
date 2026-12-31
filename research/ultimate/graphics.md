# Ultimate's graphics: what the game does, what we draw (2026-10-03)

The question: our Ultimate fighters "could be improved". Compared against Eden frames of the real game on Battlefield
and Final Destination, then the renderer moved toward them using the stages' own lighting files. Smash 4's side:
research/sm4sh/graphics.md. Method and tools: "How the comparison works" below.

## What the community knows (sources)

Nearly all public knowledge comes from ScanMountGoat's tools and notes. A web search turned up little else (no
reverse-engineering write-ups of the lighting outside these).

- **ssbh_wgpu** (https://github.com/ScanMountGoat/ssbh_wgpu), `ssbh_wgpu/src/shader/model.wgsl`: one uber shader, parts
  marked "ported from in game" (decompiled shaders) and parts marked TODO.
  - Normal map: x = 2r - 1, y = 2g - 1, z reconstructed; the bitangent flipped. PRM: r metalness, g roughness (squared,
    at least 0.01), b ambient occlusion (ambient diffuse and all specular), a specular (F0 = 0.2 a; metals take the
    albedo).
  - Diffuse: direct = albedo x max(N.L, 0) / pi, mixed toward the scattering term `CV11 x CV30.x x PRM.r x
    clamp(N.L x CV30.y x 0.5 + 0.5)`; ambient = AO x spherical harmonics (an L1 set per vertex) x mix(albedo, CV11,
    blend); the sum x (1 - metalness) / pi. The pi terms are the tool's calibration ("How many PI terms are there?").
  - Specular: GGX with an in-game roughness-to-LOD curve `log2(1 / r^2 x 2 - 2) x -0.4545 + 4.0` for the stage's
    specular cube; tool factors (direct x4, indirect x0.5).
  - Rim (`GetRimBlend`): mix(colour, CV14.rgb x stage CV8.rgb x SH, pow(1 - N.V, 5) x CV8.w x CV14.w x 0.6 x
    shadow x NOR.a x N.L). The 0.6 and the N.L are the tool's guesses.
  - Emission x CV3, x0.5 (a tool factor); final x CV8; colour sets x2.
  - Shadows: a variance shadow map, pow(shadow, 4) "in game".
- **Post** (`post_process.wgsl`, `bloom*.wgsl`; https://scanmountgoat.github.io/Smush-Material-Research/post_processing/):
  `srgb = pow(c, 1/2.2); r = LUT(srgb x 15/16 + 1/32); r = (r - srgb) x 0.99961 + srgb; r x= 1.3703; out = pow(r, 2.2)`,
  "translated" from the game's post shader; the LUT is the stage's `lut/color_grading_lut.nutexb` (16^3). smush_lut
  (https://github.com/ScanMountGoat/smush_lut, `color_correction.rs`) uses the same constants. Bloom: a bright pass
  `c / max(c) x max(max(c) - 0.4625, 0) x 6`, four blurs, combined (0.32, 0.10, 0.20, 0.25) and added before the
  grading. Render passes: opaque, far/sort, bloom, near, grading
  (https://github.com/ScanMountGoat/Smush-Material-Research, `Render Passes.md`).
- **Stage lighting** (`animation/lighting.rs`; `Stage Light Parameters.md` in Smush-Material-Research): the stage's
  `render/light/*.nuanmb` has nodes LightChr (the fighters' light), LightStg0..7 (the stage's) and
  sceneAttributesForShaderFX. A light's colour is CustomVector0.rgb x CustomFloat0, its direction the Transform's
  rotation applied to +z (toward the light; ssbh_wgpu's training default (-0.383, 0.866, 0.321) is unit-tested against
  an in-game uniform buffer). sceneAttributes' CV8 is g_fresnelColor (the rim), CV1/CV10-13 the fog, CV5/CV15 the IBL
  gain, CV4 the light-map gain. ssbh_editor (https://github.com/ScanMountGoat/ssbh_editor, `stage_lighting.rs`) loads
  `light/light00.nuanmb`, `reflection_cubemap.nutexb` and `../lut/color_grading_lut.nutexb`.
- Material parameter tables: https://github.com/ScanMountGoat/Smush-Material-Research `Material Parameters.md` and
  https://scanmountgoat.github.io/Smush-Material-Research/textures/prm/ (CV0 minimum alpha, CV3 emission, CV8 final
  colour, CV11/CV30 scattering, CV13 diffuse, CV14 rim, CV18 sprite sheets, CV47 PRM values, CB1 PRM specular on/off,
  CF8 the rim's albedo tint, CF10 anisotropy).
- Not found anywhere: what the per-stage spherical harmonics are (ssbh_wgpu hard-codes one set: "stages and fighters use
  different SH coefficients"), the `.shpcanim` format, the stages' real light values (a JSON dump of every stage's light
  files is in Smush-Material-Research's `Value Dumps`, not downloaded: it's extracted game data).

Conflicts / tool factors not to take as the game's: emission x0.5, IBL x0.5, direct specular x4, the extra pi terms, the
rim's 0.6 and N.L, the fog's x0.1, ssbh_wgpu's default LUT, LightChr's colour 4.0 for "training". The NOR page's z
reconstruction has a precedence typo (`1 - x*x + y*y`).

## What the game's own files say (read with our importers)

| | Battlefield | Final Destination |
|---|---|---|
| light set | `render/light/light00.nuanmb` (one set; 9001 frames, the fog colours animated) | six: `light_light`, `light_dark`, `light_median` and three blends (the stage's phases) |
| LightChr colour x strength | (0.91, 0.79, 0.74) x 5.5, warm | dark: (1.0, 0.75, 0.5) x 8 (red); median: (0.66, 0.94, 0.66) x 5 (green); light: (0.78, 0.81, 1.0) x 8 |
| LightChr toward the light | (-0.557, 0.766, -0.321): above, left, **behind** the fighters (the sun in the sky's upper left) | (0.064, 0.80, -0.59): above and behind, the same in every phase |
| rim (CV8) | (1.5, 2.5, 2.33, 1.0): a cyan rim | (1.5, 1.5, 1.5, 1.0) |
| ambient probes | `render/chara.shpcanim`: 12 x 10 probes over x -121..121, y -103..88 | `chara_<phase>.shpcanim`: 17 x 15 over x -140..140, y -70..95 |
| a probe at the fighters (per channel constant; then y, z, x) | about (5.2 / 6.2 / 7.3; -3.4, -0.1, 2.1): bright blue sky from above and the left | median about (2.6; 1.5, -0.8, 0.7): brighter from below (the glowing floor) |
| grading LUT | `lut/color_grading_lut.nutexb` 16^3: a mild S-curve (the diagonal 0, 82, 176, 255 at 0, 5, 10, 15), the same as ssbh_wgpu's default | its own |

- The `.shpcanim` layout (claim ult.stage.shpc, tier 4, read here): "SHAN", a grid header (u32 nx, ny, nz at 0xA4,
  f32 spacing, minimum, maximum), u32 12 coefficients, f32 offset and scale, u32 count, a u16 probe per cell, then 12
  bytes per probe (offset + byte x scale): per channel the constant and three linear coefficients. Taken as (constant,
  y, z, x) with the usual signs (irradiance = c0 - c1 n.y + c2 n.z - c3 n.x): Battlefield's sky is then brighter from
  above and from the sun's side, Final Destination's floor lights from below, and the probes inside the stage's body are
  black. Their absolute scale isn't known (ssbh_wgpu's one set has a constant of 1.11; ours are 2-7): calibrated, below.
- The LUT is block-linear on the Switch (one GOB wide, a block 1 GOB high and 16 deep) and the nutexb footer; our 2D
  decoder didn't handle it (claim ult.post.lut).
- Final Destination's phase at a match's start: the reference at tick 400 shows the red lava phase, so the light set used
  is `light_dark` (claim ult.stage.fd-light-phase). Our stage still draws the space loop's models (claim
  ult.stage.fd-models): the background and the light don't match until the phases are modelled.

## What changed in our renderer

All presentation; nothing reaches the sim (NETPLAY_BUILD_ID unchanged). SSB64, Melee and Brawl frames are byte-identical
before and after (six testbed frames, `tools`: research below), and the baked portraits' layers too (their capture
takes no light).

- `ult_model.c`: a stage's lighting read with its models (UltStageLight): LightChr (direction, colour x strength), the
  scene's rim colour, the fighters' ambient probes sampled where they stand (the stage's middle at spawn height,
  `probe_x/probe_y` per stage), the LUT decoded. `ult_mdl.c`: `ult_lightset_parse`, `ult_shpc_sample`, `ult_lut_decode`.
- `mesh_gl.c`, MeshView: `amb_mode 2` (the ambient as L1 spherical harmonics in world space), `linear` (the diffuse light
  summed in linear light and encoded before it multiplies the sRGB albedo, so the product is the linear one; the
  highlight added in linear), the rim as ssbh_wgpu's blend (toward CV14 x CV8 x the ambient, by (1 - N.V)^5 x the
  amounts x N.L), `lut` (a 3D texture: the post's grading applied to every RM_PIXEL draw's colour: the stage's and the
  fighters'; effects and the HUD aren't graded).
- `models.c`: the fighters' view on an Ultimate stage takes LightChr as its one light and the probes as its ambient; the
  stage keeps its stand-in lights but is graded. Gains (`StageGains`, `$SM_GFX_GAIN` to tune): key 0.14 (about ssbh_wgpu's
  1/pi^2 times the post's 1.37 exposure, folded in), ambient 0.27 x the probes, rim 1. The ambient gain was calibrated on
  Battlefield's six fighters against the references (the key barely matters there: the light is behind them), then
  checked on Final Destination unchanged.

## Results (OKLab over each fighter's pixels; ours minus the game's; loss = mean dL^2 + (2 dC)^2 + dSD^2 / 2)

| | before | after |
|---|---|---|
| Battlefield, mean abs dL / dC, loss | 0.088 / 0.009, 0.0087 (every fighter 0.05-0.12 too dark) | **0.023** / 0.008, **0.0014** |
| Final Destination | 0.039 / 0.004, 0.0023 (the old hand-tuned "fd" preset) | 0.033 / 0.013, 0.0034 (a little too saturated and warm) |
| how much darker the fighters are on FD than on Battlefield (dL, game: -0.08 to -0.17) | about 0 (one stand-in light everywhere) | **-0.06 to -0.13** (reproduced) |

Per fighter after, Battlefield (dL / dC / dSD): Link +0.002/+0.004/-0.004, Bowser +0.026/+0.016/-0.023, Kirby
-0.040/-0.002/-0.018, Mario -0.026/+0.010/+0.024, Cloud -0.021/-0.001/+0.042, Pikachu +0.022/+0.016/-0.015.

Still off, and why:
- **Kirby faces the side** in his wait where the game turns him to the camera (a pose, not lighting; every frame of ours
  shows it).
- Final Destination is a touch too saturated and warm: the red phase's light at full strength while the game is maybe in
  a blend at tick 400; the phases' timing isn't read.
- No image-based lighting (the stage's specular cube), no light maps or bake textures, no bloom, no shadows, no stage
  light sets (LightStg*: the stage keeps the stand-in), effects not graded. The probes are sampled once per stage, not
  per fighter or per vertex.
- The probes' decoding is ours (tier 4), its scale calibrated: a stage whose probes differ in scale would be off.

## How the comparison works (inside or outside the repo)

- References: the probes' trace mode (both fighters scripted with no input: they stand in their wait) on the demo route,
  a frame at tick 400 through Eden's `shot.req`, Battlefield and Final Destination, Mario/Kirby, Bowser/Link,
  Pikachu/Cloud. Our side: `--quick` with `$SM_SHOT_IDLE` at tick 400, the camera fitted to each reference
  (`$SM_MATCH_CAMERA`; a fighter's box in the reference, then a template search), the fighters' mask from
  `$SM_FIGHTERS_ONLY`, stats over the mask (eroded) against the reference warped onto our frame.
- Scripts and sheets: `/tmp/smashengine/gfxref/` (`scripts/compare.py`, `calib.py`, `summary.py`, `stage_effect.py`;
  sheets `out/{before,after}/sheet_ult_{battlefield,fd}.png`).

## Skin (2026-10-03, measured; not changed yet)

Eden frames at tick 400 on Battlefield of Peach/Zelda, Marth/Captain Falcon, Mario/Kirby against ours (empty look file),
the "skin" pixels being each fighter's in OKLab's skin range (hue 30-80 degrees, chroma 0.03-0.13, L 0.45-0.95; at
this distance a face is 40-60 px, so these are faces, arms and some hair):

| fighter | the game's skin L / C / hue | ours, dL / dC / hue |
|---|---|---|
| Zelda | 0.639 / 0.080 / 57 | +0.063 / -0.009 / 66 |
| Peach | 0.815 / 0.059 / 40 | -0.016 / -0.015 / 46 |
| Captain Falcon | 0.731 / 0.072 / 64 | -0.122 / +0.016 / 68 |
| Marth | 0.683 / 0.059 / 57 | -0.052 / -0.003 / 56 |
| Mario | 0.749 / 0.076 / 52 | -0.077 / -0.015 / 57 |

What the head crops show (`/tmp/smashengine/sm4shcol/heads_ult.png`): the game's skin is bright and pinkish with a soft
falloff; ours is darker and more orange (Falcon's arms, Mario's face) where the scattering mixes the albedo toward
CustomVector11 (a deep red, (0.25, 0.02-0.08, 0-0.03) on every human here, CustomVector30 (0.5, 1.5) - Marth's (0.1-0.5,
1-1.5)) by PRM.r x CV30.x in linear light (our reading of ssbh_wgpu). Without that mix Mario's face matches the game's
level (dL -0.017) but turns pale yellow (hue 65 against 52) and Zelda and Peach come out too bright: the game applies
CV11 to the shading, not to the albedo itself, in a way ssbh_wgpu's port (`DiffuseTerm`, "TODO: why the extra
sssBlend") doesn't settle. The fighters also face the other way (the game turns Peach and Falcon toward the camera), so
part of the difference is which side of the face is seen.

Next: read the game's own skin shader as Smash 4's was (research/sm4sh/graphics.md "The game's own shaders"): Eden dumps
its SPIR-V with `gpu_log_shader_dumps` (src/common/settings.h; set in the private eden-config); the skin draws are
the ones whose constant buffer holds CustomVector11/30, and the material's constant-buffer layout is ssbh_wgpu's.

## Effects (2026-10-26; docs/porting/ultimate.md section J)

The game's own effect packages (`effect/system/common/ef_common.eff`, `effect/fighter/<n>/ef_<n>.eff`: EFFN around a VFXB) are read and drawn by
`ult_vfx.c`; claims `ult.eff.*`, `ult.vfx.*`. How it was compared: `tools/ult_fxshot.py` runs a probe script (tests/ultimate) in Eden with a real
renderer, in the background and unfocused, the plugin waiting 3.5 s after each traced tick from the first tick of interest, and saves one 1920x1080
frame per tick (`run_probe.py --bg --shots`); our side is the app's `--screenshot` at the same event (SM_ULTFX_HITNAME / SM_ULTFX_ONLY_HIT=1 isolate a
hit set; SM_ULTFX_UNIT / SM_ULTFX_GRAD / SM_ULTFX_NOTEX / SM_ULTFX_OFF=1 (the house effects) / SM_ULTFX_LOG=1 for the debugging). Frames of the
game are kept at `$SM_CACHE_DIR/ultfx/{jab4,dash,smash,shield,fireball,arrow,blaster}/shot_<tick>.png`.

What the game's frames showed (hits_jab, trace tick 382 = the damage): the wedge (flashline: white core, red edge) and a cream impact burst on the
first tick, blue-white streaks flying out in the knockback direction ticks 4-8, a big yellow crown above the victim at tick +6 to +8 (impact, start frame
4), white wind streaks; dash: one large white puff trailing behind for ~15 ticks, about twice a fighter's height; shield: a sphere model (not
particles) with a noise dissolve; fireball / arrow / blaster: the weapons' own effects (agent scripts), not the fighter's.
Measured: the crown is 1.7 heads wide (effect unit 5 world units, `ult.vfx.unit`); the wedge appears at age 0 and the crown at the data's start frame (4),
so the burst timings of the data are consistent with the frames. Not measured: colours (the red edge is reproduced, the rest is by eye), sizes
other than the crown, positions of the bursts relative to the contact point, anything per tick beyond what the pictures show; no numbers were taken
from the frames other than the crown (no pixel statistics as in the lighting section: the effects have no per-pixel reference of ours to warp onto).

## 2026-10-26 pass: windowed Eden references, shader dumps, what measured and what did not

Tools (all outside the data rules: the frames and dumps are game data and live only under
`$SM_CACHE_DIR/ultgfx/`):
- `probes/switch/run_probe.py --bg --shot-at 400 --shot-dir DIR [--dump-shaders] SCRIPT OUT.jsonl`: Eden from its
  background agent copy (`tools/emu_bg.py`: no Dock icon, never activated, private muted settings, dummy audio) with a
  real renderer; a frame when the trace reaches each tick (shot.req, copied once the PNG has its IEND chunk: Eden writes
  it slowly and an early copy is cut off), and `--dump-shaders` turns on Eden's `gpu_log_shader_dumps` in its own private
  settings copy (`emu_bg.eden_shaderdump_config`). **The screen must be unlocked**: with `CGSSessionScreenIsLocked` true the
  windowed Eden stalls right after "match seed" and the run times out (0 ticks); that ended this session's reference runs.
- `tools/gfxref/` (`mkscripts.py` the idle scripts, `ours.sh` our frames with `--interpolate 0` (without it the fighters'
  pixels differ run to run) under a fixed `$SM_MATCH_CAMERA`, `compare.py` the OKLab comparison: ours = the fighters-only
  render's mask, the game's = GrabCut inside the same boxes; needs opencv). Cameras fitted by hand from the fighters'
  trace positions: Battlefield `0,33.4,126.3,0,33.4,0,30`, Final Destination `0,9.8,112.9,0,9.8,0,30` (P1 stands on the
  right at x=+40 / +36, so ours puts the second name as P1).
- 3098 shaders dumped on one Battlefield boot (SPIR-V, then `spirv-cross` to GLSL, `.../ultgfx/{spv,glsl}`), 819 of them
  fragment. The fighters' uber shaders are the ones sampling a `samplerCube` with 5-7 `sampler2D`s (235 files). Read so
  far (one variant, normal map / PRM / cube): the specular LOD is `log2(2 / r^2 - 2) * -0.4545 + 4` (the ssbh_wgpu curve,
  confirmed), the normal's z comes from `1 - x^2 - y^2`, PRM g is clamped at 0.01, the cube is sampled by the reflection
  with PRM b as its occlusion, and the shader's inputs 0/1 are a per-vertex diffuse multiplier and addend (the vertex
  shader lights, as ssbh_wgpu says). Not decoded: which constant-buffer slot is CustomVector11/30 (the material buffer is
  packed per variant, not ssbh_wgpu's 64-vector layout), so the skin/rim terms are still the ssbh_wgpu reading.

Measured (Pikachu/Cloud only: the other pairs' frames were lost to the locked screen), OKLab, ours minus the game's,
Battlefield / FD: Pikachu dL -0.004 / +0.013, dC +0.001 / +0.012, dh +9 / -5 degrees; Cloud dL -0.055 / -0.028, dC -0.014 /
-0.026 (black clothes and the sword: our contrast is too high, dSD +0.05 / +0.04). Loss 0.0029 over the four.
- **Per-fighter ambient probes** (`ult_probe_view`, `ult_stage_light_sh_at`; `$SM_ULT_PROBES=1`): sampling the grid at each
  fighter's own x and feet + 0 (Battlefield) / +12 (FD) instead of once at the stage's middle made the fighters darker by
  0.05-0.07 L and the loss worse (0.0029 -> 0.0070; with the ambient gain raised to 0.35 it is 0.0032, to 0.45 0.0036), so it
  is OFF by default. The game's fighters at x = +-40 are not darker than at the middle: either the probe axes or the
  lookup (a per-vertex blend, ssbh_wgpu's one SH set?) are not what we assume (claim ult.stage.shpc-per-fighter).
- `$SM_ULT_SSS=k` scales the skin scattering strength (presentation only, default 1): the knob for the skin fit once
  Peach/Zelda/Marth/Falcon/Mario references exist; unused so far.
- Not done: bloom (the frame draws into the screen pass on both backends with the effects after the meshes; a scene target
  plus four blurs is a renderer change), grading of effects/HUD, the stage's specular cube and light maps, LightStg*, FD's
  phase models and lights (the reference at tick 400 is the red lava phase, ours draws the green space loop and a blue ring
  with the dark set's fighter light), the sky-island cut-out, shadows, Kirby's pose. Biggest visible gap on Battlefield:
  the sky and distant sets are 60-80 per channel darker than the game's (sky (226, 255, 255) against our (145, 181, 228)): the
  game's backdrop is emissive and bloomed.
- Screenshots in the cache are the measuring frames; there are no before/after sheets because nothing changed the picture.

## 2026-10-27 pass (round 2): references, the fighter shader, bloom

References: all four pairs on Battlefield and Final Destination at tick 400 are now in `$SM_CACHE_DIR/ug2/ref/` (`mkscripts.py` + `run_probe.py --bg --shot-at 400`; the screen was unlocked). `tools/gfxref/compare.py` seeds GrabCut (`cv2.setRNGSeed`): without it the masks, and so every row, move by up to 0.03 L between runs. Even so a fighter's row is only good to about +-0.002 loss (animation phase, e.g. Captain's wait pose differs from the game's). Baseline over 16 fighters: loss 0.00598 (first run; 0.00563 with seeded masks).

**The fighters' fragment shader (claim ult.shader.fighter-skin).** Read from the dumped GLSL (variant 1e108e6e: albedo, NOR, PRM, emission, a shadow map, the specular cube). The material buffer is packed per variant, not ssbh_wgpu's 64 vectors: floats 0-3 the colour (CV13, alpha), 4-5 CV30.x/.y, 8-10 CV11, 12-14 CV3, 16-19 CV14, 24 the minimum alpha, 28 CF8, uints 29-31 the specular / cube / PRM-w switches; the second buffer holds the scene (c11: 52-54 the light colour, 56-58 its direction, 40-43 the rim colour CV8 and its w, 88/99 the dissolve switches that are 0 in play, 95/104/105 grading scalars). The flow, flags off: M = PRM.r x CV30.x; ambient (AO x the vertex's spherical harmonics) x mix(albedo, CV11, M); direct N.L/pi x light x (1 - M) x albedo; plus light x clamp(N.L x CV30.y x 0.5 + 0.5)/pi x M x CV11 (no N.L, no albedo); plus emission x gain; then, with the cube switch, diffuse x (1 - F) + cube x AO x IBL gain x F, F = F0 + (max(F0, 1 - r) - F0)(1 - N.V)^5 x NOR.a x (clamp(1 + 1.3 N.geom.R))^2; F0 = 0.2 x PRM.a; direct specular GGX x a second 1/pi; the rim blend as the claim says (the albedo tint CF8 renormalised by luma); then the vertex's fog multiply/add and the fade. Our pixel_light now does the skin part of this (`RmDraw.sss2`, `$SM_ULT_SSSMODE=0` the old albedo mix). Skin pixels over 10 fighters (mean |dL|): 0.0448 old -> 0.0419 new (hue off by 3.9 -> 3.7 degrees, chroma unchanged); the whole-fighter loss moved 0.00563 -> 0.00651 with the structure alone, all of it in Captain's Battlefield row (pose noise). The shader's absolute units (the light colour in c11, the SH scale) are still unread, so the key/ambient gains stay calibrated; the specular, the cube's occlusion and the rim luma normalisation are NOT yet ported.

**Bloom (claim ult.post.bloom).** `engine/frontend/app/postfx.c`, on for Ultimate stages (setting `bloom`, default on; `$SM_BLOOM=0|1`; `$SM_BLOOM_THRESH/_GAIN/_K/_W1.._W4`). GL: the frame is blit-copied, the chain (half-resolution bright pass, four halvings, tent upsampling with the weights) runs on RGBA16F targets, the composite draws into the framebuffer. SDL_GPU: the swapchain can't be sampled, so the scene is drawn into cssgpu's RGBA8 canvas (`cg_frame_begin`), the chain runs, and the composite draws canvas + bloom into the screen pass, reopened with depth for the effects (which therefore see an empty depth buffer: effects are not occluded by the stage on the gpu backend while the bloom is on). GL and GPU frames of the same match agree (mean abs difference 0.003 of 255). With the game's own threshold (0.4625) over our display-referred scene everything blows out (loss 0.028); the scene is about 2x the game's linear scene (LUT and the x1.37 exposure applied), and 0.925 gives 0.00465 against 0.00651 without bloom (0.8: 0.0108, 1.1: 0.0061). Sky: with the game's threshold the bloomed sky reproduced the reference (193,229,247 against 186,221,250), so the bloom is the mechanism, but at the working threshold our sky (129,164,209) stays 40-60 per channel dark: its emission is HDR in the game and our scene is RGBA8 (the stage program clamps). Cost: not measured on the GPU (CPU recording is under 0.2 ms); at 1080p it is a half-resolution bright pass, 8 tiny passes and a full-resolution 9-tap composite.

**Stages.** Battlefield draws `bg_far_skycity_set` (the sky islands; their cards come out cut out now, so the earlier note about opaque rectangles no longer holds). Final Destination: `landscape_loop_dark_main_set` (`$SM_ULT_FD_LOOP=dark`) gives the dark sky and the fire clouds of the reference but its sun card draws opaque white and the ring stays blue (the ring's red lines are a material animation we don't read), and with the bloom it measures worse (0.00549 against 0.00465), so the space loop stays the default. Not done: the stage specular cube, grading of effects/HUD, LightStg*.
**Kirby's side-facing pose** is not reproduced in this round's frames: he faces the camera like the game's.

## 2026-10-27 pass (round 3): HDR scene, sky, depth for the effects

All measurements on the app's default backend (SDL_GPU/metal; `SM_GFX=gl` agrees, mean abs diff 0.004/255). `compare.py` is NOT repeatable to better than about +-0.0007 in loss between runs of the same build (GrabCut masks, and Captain's wait pose differs run to run: his Battlefield row alone swings the 16-row mean by 0.002); read rows, not the mean.

- **HDR scene** (claim ult.post.hdr-scene). gl: `postfx.c` makes an RGBA16F framebuffer with its own depth, `gfx_gl_screen_fbo` points at it during the scene, the composite goes to the real framebuffer and the depth is blitted back for the effects. gpu: `cg_canvas_hdr` makes cssgpu's canvas RGBA16F for the match scene only. `MeshView.hdr` (u_glut == 2) removes the TEV clamps and lets colour above 1 pass the LUT grading; the stage programs' linear gains (CV3/CV8 above 1) are converted to the encoded factor k^(1/2.2) (without it x15 in encoded space is x388 in linear light: Final Destination's ring and Battlefield's islands turned into white blooms, loss 0.0063 -> 0.0054). Default on; fighters stay clamped ($SM_HDR_FIGHTERS=1 measured the same loss). Result on the loss: unchanged within noise (base 0.00493, HDR 0.00537/0.00504/0.00565 in three runs).
- **Sky** (claim ult.stage.sky-unlit): the dome has no emission input; the game draws it unlit. Unlit (default now): top-of-frame patches (104,134,176) -> (141,178,226) against (209,244,255); background MAE over the non-fighter pixels 61 -> 56. A gain of 1.15 reaches (189,236,255) (MAE 47) but the bloom then spills onto the fighters (loss 0.0076-0.010): `$SM_ULT_SKYG=1.15` for a look, not the default. The remaining distance is not a gain: the game's sky is a gradient to a white horizon and ours is flat (the dome's shader is undecoded).
- **gpu backend, effects after the bloom**: the composite now writes the scene's depth (`CG_DEPTH_ALWAYS`, `gl_FragDepth` from the canvas's depth texture, which is now sampleable), so the effects are occluded by the stage as on gl. Frames compile and draw (a matches' screenshot at tick 400, effects included, is unchanged); an occlusion case was NOT looked at in a live window.
- Not done: FD's red phase (ring and lines from the material animation, phase lights), the dark loop's sun card (`fire_groupShape` Shader_c_fire03: CV8 = 15 and two emission maps; ours is a white block at any gain; the game's colour must come from the maps' ramp, the shader isn't decoded), the specular cube and the remaining shader terms, grading of effects/HUD, more skin references. `$SM_ULT_MATLOG=<mesh name part>` prints a material's inputs (CV0/3/8/13, maps) for the next reader.

## 2026-10-27 pass (round 4): Final Destination's red phase, effect cards, fighter gains

Before/after sheets (game | before | after, Pikachu/Cloud tick 400): `$SM_CACHE_DIR/ug4/sheet_battlefield.png`, `sheet_end.png`; row tables `base.cmp` (round 3) and `r3.cmp` (this round) beside them. Scratch scripts (patch means, sky MAE, per-row losses) were in /tmp/smashengine/ug4 and are not kept.

- **Material animation read** (claims ult.fmt.nuanmb-material, ult.stage.set-anim). The ring's red lines were never a lighting effect: `ring_set_00.nuanmb` / `ring_decorations_set_00.nuanmb` animate CustomVector3 of the two `*_emi` materials teal -> red over 301 frames; read and applied (frame = tick + 21, a fit). The set's own bone animation (the dark loop: 3101 frames) is posed into a per-frame palette table at load.
- **Effect cards take their vertex colour** (claim ult.stage.effect-card-vcol): colorSet1 was never imported. The fire card's "white block" was an uncoloured additive card; with the vertex colour (orange, alpha 0.4) it is a fire cloud over the dark mountain like the game's. Needed: RM_CHAN_VTX and the staged (non-RM_PIXEL) path, because the pixel path's RAS0 is the lit diffuse.
- **Dark loop is now the FD default** (`$SM_ULT_FD_LOOP=space` the old one): the game's frame is the red phase. Background MAE over rows 60-820 of the FD frame 63.2 -> 45; sky region MAE 82 -> 34 (space loop with the red ring 44.6). Fighter-only loss on the FD rows is inside the noise (Marth's reference mask is wrong in one row: ref L 0.278).
- **FD stage lights** (claim ult.stage.fd-red-light): ring floor (96,122,159) -> (190,157,134) against (215,165,142). Towers are still too bright/blue.
- **Fighter gains** (claim ult.stage.fighter-gain-r4): mean dL +0.036 -> 0.000; 16-row loss 0.00604 (base run) -> 0.00565 (final run; the best intermediate run 0.00518; noise +-0.0007). Battlefield rows 0.0063 -> 0.0032, FD rows 0.0057 -> 0.0081 (Marth's bad mask row 0.032 accounts for it; without it FD is 0.0047).
- **Not done / measured negative**: the dome's gradient (CV19 = 1, CV20 = 10 on `__Z_bg_Sky_2uv_alp_haderfxShader150`, texture `battlefield_far_sky1_col` is a dark-blue-to-white equirect; the shader that turns it into the game's near-white sky was not decoded) stays flat; a sky gain of 1.25 still doubles the loss (0.0052 -> 0.0080, even with the lower fighter gains) because the saturated blue channel feeds the bloom (bright pass is max(c) - 0.925). To brighten the sky the bloom must stop reading far sets (needs the sky in its own pass or a stencil); not built. Specular IBL cube, cube occlusion, rim luma normalisation, effect/HUD grading, grading-before-bloom order, more skin references: not attempted this round.
- **GPU cost at 1080p** (`--bench-frames 200`, vsync off, default backend, headless window 1920x1080, this machine): Battlefield 5.96 ms/frame with bloom, 6.74 without (noise); Final Destination 4.13 with, 3.13 without, so the bloom chain costs about 1 ms. On `SM_GFX=gl` with `SM_GPU_PROF=1` Battlefield is 4.06 ms of GPU (stage bg 1.67, stage 0.66, fighters 1.72).
- Debug knobs added: `$SM_ULT_MATLOG` prints vectors, textures and blend of a mesh's material; `$SM_ULT_TEXDUMP=<dir>` with `$SM_ULT_TEXFILTER=<substring>` writes decoded textures as PNG (to a cache folder or the repo); `$SM_ULT_HIDE=<mesh name part>` hides a stage mesh; `$SM_ULT_SETLOG`.

## 2026-10-29 pass (round 5): the sky without the spill

Sheets and row tables (game | before | after): `$SM_CACHE_DIR/ug5/sheet_battlefield.png`, `sheet_end.png`, `f_base.cmp` (round 4 state, run with `SM_ULT_SKYFLAG=0 SM_ULT_SKYG=1.0`) and `f_new2.cmp`. Seeded compare.py over the 16 rows: loss 0.00649 -> 0.00515 (noise about +-0.0007; mean |dL| 0.0479 -> 0.0430).

- **Sky** (claim ult.post.sky-no-bloom). The round-4 blocker was that the bloom's bright pass reads the whole scene, so a sky at the game's brightness lit up the fighters. The dome now writes alpha 0.0125 into the HDR scene (an alpha-0 flag, scaled by `$SM_ULT_SKYBLOOM`, default 0.1 of "full") and the bright pass weights each tap by `clamp(a x 8, 0, 1)`: no second pass, no stencil. Battlefield top-of-frame patches (game (189,220,255), (201,237,255), (219,255,255), (153,191,244)): round 4 (138,175,222), (142,179,227), (155,190,238), (131,169,217); now (178,222,255), (184,228,255), (203,245,255), (167,212,255). Sweep on the Pikachu/Cloud Battlefield pair (gain:share -> loss): 1.0 flagged 0 0.0060; 1.15:0.25 0.0062; 1.1:0.4 0.0052; 1.25:0.1 0.0049 (chosen); 1.3:0 0.0068 (fighters then 0.06-0.08 L too dark: the game's veil over the fighters does include the sky's glow, so a tenth stays); full share 0.0101 (sky blown to white).
- **Not done: the dome's gradient to a white horizon.** The sky shader (SFX_PBS_0800001800008000, CV19 = 1, CV20 = 10) is not among the 235 dumped uber shaders and the 3098 dumps carry only hashes, not material names; the 2-sampler candidates read (one is a fog/shadow shader, 32186d62) were not the sky. The game's sky also varies with x (the sun's glow at the upper left, centre brighter than the right), which a texture remap can't give; a model of it needs the shader identified (dump with the material name logged, i.e. a probe hooking the shader binding) - next reader's first step.
- **Not done: specular IBL cube, cube occlusion, rim luma normalisation.** The cube needs a samplerCube binding in both mesh programs (GL and the SDL_GPU cssgpu path) plus the stage's reflection_cubemap.nutexb decode; not started (the stand-in reflects the ambient hemisphere, mesh_gl.c ~line 585).
- **Not done: more stages.** The app only has Battlefield and Final Destination model sets (`kStages`, ult_model.c); Smashville and the others have collision only, so there is nothing to measure until a stage's sets are imported (porting task, not graphics).
- **Live GPU window path of bloom/HDR (SM_GFX=gpu)**: not checked in a visible window (I did not open one: a windowed run steals focus). The screenshots above go through the same SDL_GPU canvas/bloom/composite path as the window (the default backend, headless); what a window adds (the swapchain present) was not looked at.
- Effects/HUD grading, grading-before-bloom order, GPU cost: not attempted. The sky change adds one alpha read to the bright pass (no measurable cost expected).

## 2026-10-29 pass (round 6): the draw log, the game's camera, the sky's glow, the baked stage light, the cube

Sheets (game | before (round 5, its hand-fitted camera) | after): `$SM_CACHE_DIR/ug6/sheet_battlefield.png`, `sheet_end.png`, `sheet_smashville.png` (game | ours), reference frames of this round in `.../ug6/ref/`, the frames, masks and the draw logs under `/tmp/smashengine/ug6` (not kept). Tools added: `tools/gfxref/cams.txt` + `camtable.py`, `compare.py` with `GFX_MASKS=<dir>` (fixed masks: the first run saves them, later runs reuse them, so rows move only with the shading), `probes/switch/run_probe.py` passing `EDEN_DRAWLOG*` through.

**The method that unblocked everything: log the draws in Eden** (claim ult.probe.eden-drawlog). Round 5's blocker (no material names in the shader dumps) is solved on the host side: a patch in Eden's PrepareDraw writes, per draw, the fragment / vertex shader hashes (the dump files' names), the index count and the render target, and with `EDEN_DRAWLOG_FS=<hashes>` the draws' constant buffers. Our importer prints each mesh's index count (`SM_ULT_MATLOG=<name part>`; the empty string matches all), so a material is found by its index count and read from the GLSL with real constants (1 boot of 35 s). Everything below came out of it.

- **The game's camera** (ult.stage.camera). Vertex constant buffer 3 holds the camera: Battlefield at rest eye (0, 44.5 .. 46.6, 124.47) pitched down 5 degrees, Final Destination (0, 19.3 .. 21.4, 114.87), fov 30, per pair; Smashville (0, 13.9, 167.2) with fov 17. All earlier comparisons used a hand-fitted camera that placed the fighters right and nothing else (edge-on platforms, shifted backdrops). With it, the layouts match the game's frames closely (compare the sheets) and the numbers fall: the 16-row fighter loss of round 5's look 0.0050-0.0065 -> 0.0039, the background MAE (blurred 3 px, outside the fighters and HUD, 8 scenes) 41.2 -> 33.7 with the same look.
- **The sky dome's shader decoded** (ult.shader.sky-dome): emission only, texture x CV19 x T (0.52) plus the vertex shader's sun glow pow(dot(V, S), 7) x (0.3, 0.28, 0.28) x T, no fog on Battlefield (f = 0.0028); the white horizon is the texture's, the x variation is the glow around the sun (upper left). The constants come from the light set's `sceneAttributesForShaderFX` node (CustomVector2 glow colour, 3 the sun's rotation, 10.z the exponent): read by `ult_lightset_parse`, drawn by RM_SKYGLOW (a block after the stages in `main()` of the mesh program, GL and SDL_GPU: both read the same source). With it the dome's gain falls 1.25 -> 1.04 (round 5's gain compensated the missing glow): sky region (x 300-1500, y 0-300) MAE 12.7 -> 4.6.
- **The baked platforms** (ult.stage.baked-light). The floating platforms' materials (`sfx_*_baked_F`) have a lightmap (Texture9, on the mesh's second UV set `bake1`, which we read as `map1` again) that we never drew: the game's front faces are dark navy, ours were light stone. Now: albedo x lightmap in the stage program and the sun's N.L term added in linear light (RM_BAKED). The shader's own constants (lightmap x 8, sun x 1) with our scale blow the tops out; the calibrated ones are in the claim (lightmap 2, sun x2, scale 0.4 x 2.1): top bands -13 / -2, fronts +14 / +21 in the 8-bit signed mean against the game's (the fronts' lines and the tops' tiles don't match pixelwise).
- **Emission-only stage tiles** (ult.stage.emission-scale): the ring's tiles come out 2.1x brighter in the game's frame than texture x CV3: quantile maps of the ground regions between the frames are a constant linear factor over the whole range (no tone curve). Applied (`ult_stage_scale()`): ground regions' signed mean -57 -> +2.6. FD does not change with it.
- **Bloom**: with the stage brighter the fighters' veil needed more bloom: threshold 0.925 -> 0.7 (the game's `glare_param` in render_param.prc: base 0.925, rate 3, colour 1: our 0.925 was that value on a darker scene); 16-row loss 0.0036 (0.925) -> 0.0029-0.0031 (0.7); 0.62: 0.0034 and mean dL 0.000 but chroma / contrast worse, 0.55 0.0049, 0.4 0.013; the gain stays 6 (4 / 9 at 0.7: 0.0033 / 0.0036).
- **The reflection cube** (ult.stage.ibl-cube): `reflection_cubemap.nutexb` (64 x 64 BC6H x 6, mips) decoded to a 384 x 128 atlas and sampled in both mesh programs (a 2D texture and a hand-written face lookup: no cube texture type in the SDL_GPU wrapper), with the game's LOD curve of the roughness, replacing the ambient-hemisphere stand-in in the fighters' reflection: `$SM_ULT_IBLG` (default 0.5). It cannot be seen in the 16-row loss (0.0029-0.0036 over the gain, noise +-0.0003; contrast dSD +0.023 -> +0.017 at 0.6) but shows on the sword and helmets.
- **The fighters' scene constants** (ult.shader.scene-constants) read for the first time: LightChr 5.5 x (0.91, 0.79, 0.74) and T = 0.52 for the fighters as for the stage; why our fighters' calibrated key (0.11 x the light, no 1 / pi) is about 3x below what the same constants give, and the emission tiles 3x above, is not explained (not the sRGB reading, not the shadow, not T).
- **Smashville as a third stage** (ult.stage.sv-models): its static sets drawn, the night phase the emulator's boot shows (stars, lit windows), its own sky material, `MATCH_ULT_STAGES` 3 (reachable with `--no-picks --stage smashville`; picks.toml unchanged). Against the game's frame: sky MAE 34.6 -> 15.3 with the dome's treatment, town 31, stage 36-39; the guests and the car (dynamic) are not matched. Its measurement scripts need the camera line `pikachu_cloud_smashville` in cams.txt and `OURS_EXTRA=--no-picks`.
- **Cost** (1080p window = 3840 x 2160 backbuffer on this Mac, `--bench-frames 200`, vsync off, shared machine so +-1.5 ms): Battlefield 8.7 / 8.8 / 10.0 ms with the new look and bloom, 5.6 / 8.3 / 7.5 with round 5's look, 5.1 with the bloom off (stable); FD 4.2-5.2 with bloom. The bloom chain is about 3-4 ms of it at this size; the new shader terms (sky glow, baked, cube: one texture read per fighter pixel, branches skipped by the flags) are below the noise.
- **Not done / open**: Final Destination's sky and fire (our dark loop is 18 darker over the sky bands and 20 over the middle, MAE 54 / 33; the sun card, the fire's ramp; its materials do not respond to the stage scale), the Battlefield water layers (the sea and the island castle are grey streaks in ours: the far water materials), the baked lightmaps' gains (explained only by calibration), shadows on the baked materials (the VSM on Texture30), the gold material's cube (the stage's own specular), rim luma normalisation, grading-before-bloom (our LUT runs per fragment before the bloom: the game's after it; no measure suggests it matters here and the effects are drawn after the composite either way), effects / HUD grading (needs effect reference frames with the game's camera; the effect work of the effects rounds), the fresh-reference determinism (FD's frame differs by 7.7 mean between two boots: the phase animation).
- **A trap found on the way**: with the shared on-disk caches on, two builds of the renderer give different Fox / Brawl-head pixels in the same Melee / Brawl frame (the baseline build against another build of the same source, nothing to do with this round's code); with `--no-cache` the baseline and this round's build render Melee, Brawl and SSB64 frames byte-identically. Compare builds with `--no-cache`.

## 2026-10-30 pass (round 7): FD's dome, Battlefield's water, effect cards, Yoshi's Story, live window

Method as round 6 (Eden draw log with `EDEN_DRAWLOG_FS`, constant buffers read by `tools/gfxref/cbf.py` / `cbv.py`, a mesh found from its index count with `mapfs.py`, references in `$SM_CACHE_DIR/ug7/ref`). Scene numbers: background MAE (blurred, outside fighters, rows 60-820) over the 8 pikachu/cloud-style scenes 29.6 -> 26.4 (BF 23.4 -> 21.5, FD 35.8 -> 31.4); FD sky region 54.9 -> 27.5, middle 36.5 -> 35.4; BF mid band 26.6 -> 23.4.

- **FD, why the sky was dark and unresponsive** (claim ult.shader.dome3): the dome (`Shader_dark_BG`) is a three-texture mix that we drew as an emission card times colorSet1 (about 0.1, 0, 0): black and independent of the stage scale (EMIG 0.2 / 1 / 4 gave the same frame). Now read from the shader; the clip phase is fitted (2650). The fire and flash cards (claim ult.shader.card2) are orange now (their tint is colorSet1 x2 x CV8 15). The mountain is the premultiplied dark cloud (alpha 0.667 x1.5 fit). Not done: the dome's zenith, whose multiplier is 0 in the vertex data while the game shows blue (the vertex fog add is undecoded), the cyan portal swirl (an effect), the bottom lava glow.
- **BF water** (claims ult.shader.water, ult.stage.bf-landscape-depth): the grey streaks were `M3_ShaderfxShader_water04` / `fall_05` / `fall_03top` drawn as albedo; the islands were hidden because the ground set drew without depth in mesh order. Both fixed; the sea, falls and castles now match the game's layout.
- **Shadows / baked** (claim ult.stage.baked-literal): item 4 answered above; no shadow map is rendered (a VSM needs a sun pass); only the self-shadow stand-in. Gold material's cube not attempted. Grading-before-bloom and effects/HUD grading: not changed. Moving the LUT after the bloom needs the LUT in the composite pass and a recalibration of the bloom threshold (fitted with graded input); no measurement suggests a gain.
- **Yoshi's Story** (claim ult.stage.ys-models): fourth stage; `--no-picks --stage yoshis_story`; camera `pikachu_cloud_ys`.
- **Live GPU window** (`--show`, SM_GFX=gpu, 1920x1080 window, screenshot of the canvas): identical to the headless frame on Battlefield and Yoshi's Story (0 difference), 0.13 mean on FD (its phase animation). The swapchain present itself was not looked at: an OS screen capture only showed other windows.
- Other games (Melee, SSB64, Brawl): frames byte-identical with `--no-cache` against the main checkout's build.
- Knobs: SM_ULT_DOMEK/_DOMEAA/_DOMEWR/_DOMEH2, SM_ULT_NODOME3/NOWATER/NOCARD2, SM_ULT_WATERK/_WATERLM/_WATERSWAP, SM_ULT_CARDK, SM_ULT_TEXFMT.

## 2026-10-30 pass (round 8): the sun shadow map, baked vertex colour, a fifth stage (Kalos)

Sheets (game | before | after) in `$SM_CACHE_DIR/ug8/`: `sheet_battlefield.png`, `sheet_end.png`, `sheet_kalos.png`
(before = the first Kalos import), `shadow_off.png` / `shadow_on.png` (Battlefield, 3840 x 2160), `shadow_crop_off_on.png`; Kalos's reference
frame `pikachu_cloud_kalos_t400.png`. Measurement: background MAE as round 7 (blurred 3 px, outside fighters, rows 60-820), same masks;
8 pair scenes 26.66 -> 26.13 (BF 21.74 -> 20.79, FD 31.59 -> 31.46); fighters' loss (compare.py, 16 rows) 0.00332 without the shadow map -> 0.00292 with.

- **Shadows: the premise was wrong** (claim ult.shadow.vsm). Eden's draw log (frame 600) shows the game's shadow pass is 22 depth-only draws that
  are the two fighters' meshes (index counts 20466 = Pikachu's body, 6651 / 5541 / 5445 = Cloud's), a 512 x 512 pass that boxes the depth to its
  mean and mean square (fragment 43ff37fe), then every receiver reads it as a variance shadow. The stage is not in it (its own shadows are in the
  lightmaps), so the literal baked values do not over-brighten for lack of cast shadows. Implemented anyway, for the fighters' cast and self
  shadows: `MESH_CAPTURE_DEPTH` draws the fighters from the sun into a 1024 float target (`ult_shadow_pass`, models.c), `shadow_p4()` in the mesh
  program (GL and SDL_GPU share the source; a 3x3 texelFetch mean, Chebyshev bound^4) multiplies every RM_PIXEL draw's key light and the baked
  sun; the blob decals stay off while it runs. Cost at 3840 x 2160 (1080p window on this Mac, `--bench-frames 200`, three runs each): Battlefield
  5.1 -> 5.5, Final Destination 4.6 -> 5.1 ms. `SM_ULT_SHADOW=0` off. GL and GPU backends differ by the same 0.5/255 as before.
- **Baked materials' vertex colour** (claim ult.shader.baked-vcol): the vertex shader multiplies the baked sum by colorSet1 x2 (and the fog), which
  we dropped; with it Battlefield 21.74 -> 20.96 alone. The literal baked values (`SM_ULT_BAKEG=0.495 BAKELM=8 BAKED=1`) now read 21.0 against 20.6
  calibrated, a flat sweep (20.8 .. 21.5 over eight settings), so the calibrated defaults stay; the platforms' remaining excess is not a shadow
  (the fit of the tops against the lightmap and sun terms is 0.45 x lightmap + 0.8 x sun, unstable: texture alignment).
- **FD**: the dome's zenith gets a constant bluish add (0, 0.04, 0.10 x 0.6 encoded; `SM_ULT_DOMEADD`): the signed mean error of the frame goes
  (-1.8, -7.7, -10.2) -> (-1.8, -5.0, -3.5) but the MAE is flat (the sky's error is structure: the cloud phase and the lava glow, 35 -> 35.7); a
  height-dependent weight would need colorSet5, which the opaque dome stores as 255. Ring floor: its region means are within 5-13 of the game's, the
  "pale" look is the glitter (detail), not the level. Not done: the cyan portal swirl at the left (an effect; the 4 blocks of the error map that are
  -85 .. -106), the lava glow below the HUD, Battlefield's pool (the draws are not `new_water_near*`, which is the falls; the pool's material was not found).
- **Yoshi's Story**: `cloudrift_set` loads but draws nothing at rest (it needs its animation's visibility / scale; not read), the Shy Guys (`heiho_set`)
  and `tosanzo_set` not tried. Unchanged.
- **Kalos Pokemon League** (claim ult.stage.kalos-models): fifth stage (`MATCH_ULT_STAGES` 5, `--no-picks --stage kalos`, camera
  `pikachu_cloud_kalos`; reference by `stage poke_kalos`). Sets: the big hall's room, ring and blend cards, light00, probes `chara_bighall`
  (the cube follows). The ring's stained glass is `sfx_34_Glass4_bl`: two 8 x 8 grey sparkle textures, CustomVector8 5, the colours are the
  vertex colours; drawn unlit from them (gain 0.45 of linear 5, `SM_ULT_GLASSK`), the room's emission windows at 0.25 (`SM_ULT_EMIG` per stage). MAE
  57.3 -> 45.6. Gaps: the walls are white / black where the game is teal (the room's lighting is not the probe set: `SM_ULT_PROBEFILE` and
  `SM_ULT_LIGHTFILE` change nothing), the rose window is over-exposed, the glass has no cube reflection or glow, the fire / water / steel / dragon rooms.
- **Not done**: gold material's cube (no draw with its index count appears in the log's sampled frames, nothing to measure), the cube's occlusion
  and the rim luma normalisation (no new measurement), grading before the bloom and effects / HUD grading (no measurement says it matters).
- Knobs added: `SM_ULT_SHADOW`, `SM_ULT_BAKEVC`, `SM_ULT_DOMEADD`, `SM_ULT_GLASSK`, `SM_ULT_NOGLASS`, `SM_ULT_LIGHTFILE`, `SM_ULT_PROBEFILE`,
  `SM_ULT_HIDEMAT` (hide stage meshes by material label). Other games' frames (Melee, SSB64, Brawl): byte-identical with `--no-cache` against the main checkout's build.

## 2026-10-30 pass (round 9): Kalos's lightmaps, Pokemon Stadium 2 and Town and City as stages

Sheets (game | before | after) in `$SM_CACHE_DIR/ug9/`: `sheet_kalos.png`, `sheet_ps2.png`, `sheet_town.png` (before = the first import of
each); references `ref_ps2_t400.png`, `ref_town_t400.png`, the draw logs, constant buffers and 3248 SPIR-V dumps per boot under `.../ug9/{kalos,kalos2,ps2,town}`.
Measure: background MAE as round 8 (blur 3 px, rows 60-820, outside the fighters; the mask is the fighters-only render's difference from its background), at 1920 x 1080.

- **Kalos 46.1 -> 27.1** (claim ult.stage.kalos-lightmap). Cause of the white / black walls: the stage meshes' lit materials take the lightmap only when
  they have no normal / PRM maps; the walls and columns have both, so they were lit by the stand-in light instead of albedo x lightmap x 8 (decoded from the dumped
  shader and the constant buffers: vertex multiplier colorSet1 x 2 x 0.8 x 0.5, no fog and no ambient add at these depths). `StageSets.bake_nm` takes them as baked
  (the bump is dropped). Why `SM_ULT_PROBEFILE` / `SM_ULT_LIGHTFILE` changed nothing: the stage's meshes are drawn before `ult_stage_light_view` and use
  `stage_preset()`; the light set and the probes reach the fighters only (the same for every stage). Then per-stage gains (`StageSets.bake_g / bake_lm / bake_d`,
  `sky_k`), the windows' emission 0.25 -> 0.08 (the game's bloom is lower than ours around them) and the glass 0.45 -> 0.6.
  Per-step: lightmap path 46.1 -> 37.5, scene gain 0.9 -> 30.8, glass 0.6 -> 30.0, windows 0.08 -> 27.1. Left: the blue end of the colour (-16 B, +10 R signed:
  the windows are too yellow, the floor too dark by 26-38 in the bottom rows), the rose window's glow, the glass's cube reflection, the other rooms.
- **Pokemon Stadium 2 49.3 -> 25.8** (claim ult.stage.ps2-models). Imported with `kStages`, `MATCH_ULT_STAGES` 7 (`--no-picks --stage poke_stadium2`: the label "STADIUM 2"
  is the stage's name for `--stage`, so is the folder). Eight static sets; the track surfaces were white because the baked sun term and gain (0.4 x 2.1, calibrated on
  Battlefield) over-light the steel: its own gains (0.14, lightmap 4, sun 1.2) and the emission scale 1.2. CustomVector8 20 on the phong / ADD materials is not a
  colour gain (ignored). Left: the screen's video (the dark panel), the form changes, the spotlights, the blue light blobs' size.
- **Town and City 40.3 -> 39.1** (claim ult.stage.town-models). Imported (the village phase: sky_04, bg_village, ring_village, ring_fighter + light; `--stage animal_city`).
  Shader decoded (albedo x (vertex ambient + N.L sun / pi) x multiplier + add) and the night preset `ult:town`; the sky dome (`SFX_sky_all`) goes through the sky path
  at 0.4. Not reaching the target: the river is a hole through to the purple sky (its water is in no imported set), the terrain's night colouring is in
  none of the albedo textures we draw (the day-lit look is the stand-in's), the platform top is blue (pink in the game), and the guests / bus are dynamic.
  The village's `bg_all_bake_gao` / `ring_all_bake_gao` lightmaps are not bound by any material (no Texture9), so how the game applies them is unknown.
- **Not done** (time): Battlefield's pool: it is the water disc inside the stone ring; `ShaderfxShader147` (`battlefield_render_stone1_col`) is the stone rim and floor
  under it, and the water surface on top is not among the imported meshes (found by hiding materials); refraction not attempted. Yoshi's Story's cloudrift,
  the Shy Guys and tosanzo: untouched. Final Destination's portal swirl and the lava glow: untouched (needs its effect package from ult_vfx).
- **Default stage list** (no picks.toml): `MATCH_ULT_STAGES` order fd, battlefield, smashville, yoshis_story, kalos, ps2, town; the default stage is Final Destination
  (`default_stage` = stage 0), `data/` untouched. By background MAE the stages that look best now: Battlefield 20.7, Kalos 27.1, Pokemon Stadium 2 25.8, Final
  Destination 31.5, Smashville ~31-36 (round 6 numbers), Yoshi's Story (not re-measured), Town and City 39.1 (worst: leave it out of a picks.toml until its river and
  night colouring are done).
- Method notes: the reference runs (`probes/switch/run_probe.py --bg ... --dump-shaders`, `EDEN_DRAWLOG*`) take 5-6 minutes a boot under the lock; shaders
  decode with `spirv-cross --flatten-ubo` (fragment) or plain (vertex), `--vulkan-semantics` when it complains about demote. Knobs added: `SM_ULT_BAKEDNM`,
  `SM_ULT_NOPHONG`, the `NOMAT` line of `SM_ULT_MATLOG`.

## 2026-10-30 pass (round 10): Battlefield's pool, two more stages (Small Battlefield, Pokemon Stadium), Yoshi's Story's props

Sheets and references: `$SM_CACHE_DIR/ug10/` (`ref_bf_t400.png` and the shader dumps under `bf/`); the frames, draw logs and sheets of this run are under `/tmp/smashengine/ug10` (not kept).
Reference runs now take 35 s a boot (`run_probe.py --bg --shot-at 400`, the stage by the game's own name: `battlefield_s`, `poke_stadium`, `fox_lylatcruise`, `fe_siege`).
Measure as before (blur 3 px, rows 60-820, outside the fighters, 1920 x 1080), plus a pool region (x 60-470, y 830-950).

- **Battlefield's pool: found** (claim ult.shader.water-near). It is `ring_effects_set` (never in our list: round 9 looked in the loaded sets), ShaderfxShader162 (342 indices) = the disc,
  ShaderfxShader158 (240 / 288) = the spill over the rim; the water_near PBS shader (a metal mirror, roughness 0.04, normal = Texture4 sampled twice and summed, alpha from Texture0).
  How it was found, in 8 steps that would have been 2: (1) the draw log's index counts against `SM_ULT_MATLOG` leave only 12 main-pass draws unmatched; (2) their counts (342 / 240 / 288 / 144) are in no loaded set, so load
  every set of the folder (`SM_ULT_EXTRASETS=a,b`, new); (3) `SM_ULT_PAINT=<label>` (flat magenta) shows where a material lands; (4) `SM_ULT_SKIPSETS` / `SM_ULT_HIDEMAT` against a region's difference
  (`hidetest.sh`) says which set draws a region. `new_water_near_meshgroup` (the previous 'falls') is the same shader on the near falls, below the screen's bottom edge (y -30 .. -5, z 38 .. 45).
  The cap texture `battlefield_cap_plants_col` (the plants' cards) is a top-down capture of the ground including a grey stone pool: that grey pool was what we drew.
  Implemented as a stage program (not the PBR: its cube and sun constants read 0 in the dump but the colour is the sky's blue): rippled blue from Texture4's green, palette fitted to the game's pool.
  Pool region MAE 50.9 -> 30.5; the whole-frame number does not move (the pool is below row 820).
  Cheap path (no cube) because the stage program has no cube lookup; the real thing is `reflect(V, N)` into `reflection_cubemap` x Fresnel (the fighters' IBL path would do it with a stage normal map).
- **The foam cards** (`ShaderfxShader101_hamon`, claim ult.shader.hamon): the baked path's sun term over-lit them; now unlit Texture0 x lightmap x gain. Whole-frame 21.17 -> 21.01. The white glare at the left of the pool is the
  floating plate's glow (floating_plate_set; skipping the set removes it), the gold material's bloom, not water.
- **Small Battlefield** (claim ult.stage.bfs-models): the same set list and materials under `stage/battlefield_s`; first import, MAE 19.67 (Battlefield's own is 20.8). `MATCH_ULT_STAGES` 8, label SMALL BF, id `battlefield_s`.
- **Pokemon Stadium** (claim ult.stage.ps1-models): bg_set, stadium_set, stage_set, normaltype_set, camera eye (0, 34.19, 208.44); 60.6 (the screen's video set draws white) -> 30.3 (left out) -> 23.0 (the baked gain of the field 0.14 -> 0.42;
  the emission scale the PS2 value 1.2 is better than 2.1 - 4.5 here, which blow the spotlights). `MATCH_ULT_STAGES` 9, label STADIUM, id `poke_stadium`.
- **Yoshi's Story** (claim ult.stage.ys-props): `tosanzo_set` (the paper stop-sign) and `heiho_set` (a shy guy) render at their rest poses as extra sets; `cloudrift_set` is one 6-index card with no look at rest (not drawn).
  MAE 23.33 -> 23.43 (cards a few pixels off the game's).
- **Not done**: Final Destination's cyan portal swirl is P_EndRingAura2 in `effect/stage/end/ef_end.eff` (handles STG_END_PARTICLE / SWARM / ELEC / RINGAURA1 / RINGAURA2):
  its body is two torus *mesh* emitters (torus1_back / torus1_front, G3PR models) that the effects path does not draw (`draw_emitter` returns for an emitter without a texture: 'a primitive or a mesh'),
  so drawing it through ult_vfx.c needs mesh emitters first, not a small additive change; the lava glow, the dome's zenith fog add, the cloud phase and the gold material's cube were not attempted (no new measurement).
  Lylat Cruise and Castle Siege were captured (`fox_lylatcruise`: the Arwing platform in an asteroid field; `fe_siege`: the castle) but both have a moving camera and moving sets (the match opens on an
  animated approach), so a still import against one frame at tick 400 is not meaningful; not imported. Town and City's river and Kalos's rose window / glass were not looked at again.
- **Default stage list** (no picks.toml, `data/` untouched): by background MAE the stages look best in this order: Small Battlefield 19.7, Battlefield 20.8, Pokemon Stadium 23.0, Yoshi's Story 23.4, Pokemon Stadium 2 25.8, Kalos 27.1,
  Final Destination 31.5, Smashville ~31-36, Town and City 39.1 (leave it out). A default of Battlefield / Small Battlefield / Pokemon Stadium / Yoshi's Story is the least embarrassing.
- Other games' frames (Melee, Brawl, SSB64, `--no-cache`): byte-identical against the main checkout's build.
- Knobs added: `SM_ULT_EXTRASETS`, `SM_ULT_SKIPSETS`, `SM_ULT_PAINT`, `SM_ULT_WNEARK`, `SM_ULT_NOWNEAR`, `SM_ULT_HAMONK`, `SM_ULT_NOHAMON`.

## 2026-10-30 pass (round 11): depth order of the landscape sets, Town and City's night, why Lylat Cruise and Castle Siege are not imported

Sheets / references: `$SM_CACHE_DIR/ug11/` (`town_before_cmp.png`, `town_after_cmp.png`, `ys_after_cmp.png` (reference | ours), `ref_lylat_t700.png`, `ref_lylat_t900.png`, `ref_siege_t400.png`; the frames and draw logs under `/tmp/smashengine/ug11`, not kept).
Measure as before (background MAE, blur 3 px, rows 60-820, outside the fighters, 1920 x 1080), same references as rounds 7-10.

| stage | before | after |
|---|---|---|
| Town and City | 39.4 | 31.9 |
| Yoshi's Story | 23.4 | 18.1 |
| Pokemon Stadium 2 | 26.1 | 25.9 |
| Kalos | 27.2 | 27.2 (unchanged) |
| Battlefield | 20.8 | 20.8 (unchanged) |

- **The finding (claim ult.stage.depth-order)**: Town and City's "structure is wrong" of round 9 was a draw-order bug, not missing data. The village set's meshes overlap in the game's own order and
  we drew background sets in mesh order without depth, so the terrain covered every tree and house standing on it; the buildings at the far rim were the only ones left. `depth_mask` (round 7's switch for the
  Battlefield landscape) on the village set gives the game's layout (39.4 -> 37.6 alone); on Yoshi's Story's two backdrop sets 23.4 -> 18.1; on PS2's sky 26.1 -> 25.9. With every set depth-tested
  (`SM_ULT_DEPTHMASK=0xFF`, research) Town and City got worse: the sky must stay without depth. Look for this first on any stage whose props are missing.
- **Town and City's light phase** (claim ult.stage.town-light05): the draw log's main pass compared with the index counts of every set of the folder (`SM_ULT_EXTRASETS` + `SM_ULT_MATLOG=` and a small script) shows the game draws
  `dyr_light_05_set` (lit windows, the river's night material, the falls); all other counts are the villagers. Added to the set list. The lit materials have no sun (cbuffer 10 word 13 = 0): the vertex shader gives
  an ambient from a 3 x 4 matrix of the normal (blue, about (0.09, 0.10, 0.55) up) and, for the platform and fence, the stage's point lights through the add term (`SPIR-V` of vertex shader 7d72...). The point lights are
  not drawn; a per-set ambient add stands in (`StageSets.lamp_mask` / `lamp`, the ring and fence sets, (0.4, 0.2, 0.2)): 38.2 -> 31.9, the best single step (the preset alone, scanned over 11 settings, reached 32.0 but brightened the village too).
  Left: the river is a dark opaque material (water shader decoded only as far as its inputs), the platform top is lavender where the game's is pink, the whole village is brighter than the game's night.
- **Lylat Cruise and Castle Siege: not imported** (claim ult.stage.lylat-siege-not-imported). Lylat's match is a continuous scripted scene (asteroid, explosion, flyby, camera roll, the platform tilting: the frames at ticks 400 / 700 / 900
  share nothing), so there is no still frame to fit; Castle Siege has three phases with their own collision (`xemblem00-02.lvd`) and no stage definition in `kUltLegalStages`, which is sim work, not a graphics import. Their cameras are readable
  from the draw log (`camline.py`) but move.
- **Pokemon Stadium 2's screen**: the video panel is a render-to-texture of the match (a second camera); the stand-in panel's mean colour is 19 / 11 / 9 above the game's in the region (70 / 77 / 82 against 51 / 67 / 73), region MAE 24. Not done (needs a render target of the scene).
- **Kalos**: the glass gain scan (0.3 / 0.45 / 0.6 / 0.8: 29.4 / 27.9 / 27.15 / 27.3) and the global emission knob show round 9's values are the minimum; the floor's white edges and the rose window's pink (R +41 in the window region) are the game's
  cube reflection and Fresnel darkening, not a gain: not done. **Battlefield's pool**: hiding the spill material (`ShaderfxShader158`) makes the pool region worse (28.7 -> 34.3); the grey stone patch at its right edge is a different mesh; reflection / refraction
  not attempted (the cheap path stays).
- **Sky leftovers** (FD dome zenith, cloud phase, gold material's cube, grading before bloom): not touched; no new measurement says they matter and FD's phase differs between boots.
- **Live GPU window** (`SM_GFX=gpu`, visible 1280 x 720 window for 14 s, SDL_GPU on Metal): 1450 frames presented, 0 hitches, 0 tick skips, no error or warning in the log. The app refuses a readback of a live swapchain
  ("a live swapchain can't be read back"), and an OS capture is not allowed, so the look of the presented frame was not compared.
- Method: `unmatched.py`-style comparison of the draw log's index counts with `SM_ULT_MATLOG=` (counts that the game draws and we do not = missing sets); constants with `EDEN_DRAWLOG_FS=<fragment hashes>` + `cbv.py`
  (fragment buffers are 9 = material, 10 = scene; vertex 9 / 11 / 13); vertex shaders decode with `spirv-cross --msl --msl-version 20000` when the GLSL path throws. A reference run is 37 s.
- Knobs added: `SM_ULT_DEPTHMASK`, `SM_ULT_LAMP` (research overrides). Other games' frames: see the report (`--no-cache`, byte-identical).

## 2026-10-30 pass (round 12): Town and City's night

Images (reference | ours) in `$SM_CACHE_DIR/ug12/` (`town_before_cmp.png`, `town_after_cmp.png`); the reference is round 9's `ug9/ref_town_t400.png`. Measure as before (background MAE, blur 3 px, rows 60-820, outside the fighters, 1920 x 1080).

| stage | before | after |
|---|---|---|
| Town and City | 31.4 | 18.0 |
| Battlefield | 20.7 | 20.7 (unchanged) |

- **The village's light** (claim ult.stage.town-far-light): the village is a far set drawn with the far view, and `stage_preset` was only applied to the near view, so the village used the scene default (about +20 too bright, green where the game's is blue).
  The far view now takes its own preset `ult:town_far`; the near preset was re-fitted: 31.4 -> 20.7 (a grid of cell errors showed the top rows +20 and the platform rows -15 before: one preset could not serve both). A per-stage tint on the baked lightmap term was tried first and did nothing (the village's materials are not on the baked path).
- **Platform top** (claim ult.stage.town-top): the top is `pasted__sfx_INK_shader_UV`, whose model data has only a cube and a white texture; the carpet pattern is painted at run time and is not in our data. A flat colour at the game's mean: 20.7 -> 18.6. Found with `SM_ULT_PAINT` (`ring_matome`, the first guess, was the ropes).
- **River** (claim ult.stage.town-river): flat grey blue at the game's mean for `sfx_river_midnight` / `river_morning`: 18.6 -> 18.0. Hiding `sfx_river_x_cliff_daytime` leaves holes (it is the bank), not an extra water mesh.
- **Not done**: Battlefield's pool reflection / glint / refraction (the pool already matches in colour; the remaining difference is the floating plate's bloom at its left, and skipping that set is worse, 20.7 -> 26.9), Kalos's cube reflection and Fresnel, PS2's video panel (needs a second pass), FD's dome / gold cube / grading, Lylat (no still moment looked for). Villagers are missing (animated guests).
- Knobs: `SM_ULT_PRESET_FAR`, `SM_ULT_NOFARPRESET`, `SM_ULT_RIVER`, `SM_ULT_NORIVER`, `SM_ULT_NOTOP`. Method note: a 6 x 4 grid of signed error per cell (which rows are too bright or dark) found the near / far split at once; do that before scanning a global preset.

## 2026-10-30 pass (round 13): Battlefield's landscape glare, Unova Pokemon League

Images (reference | ours) in `$SM_CACHE_DIR/ug13/`: `bf_before_cmp.png`, `bf_after_cmp.png`, `unova_after_cmp.png`; references `ref_*_t400.png` (Mushroom Kingdom U, Skyloft, Norfair, Unova, Green Greens, Warioware captured at tick 400). Measure as before: `tools/gfxref/stage_mae.py REF OURS OURS_FIGHTERS_ONLY [region] [--grid]` (new; numpy + opencv needed: a venv under /tmp).

| stage | before | after |
|---|---|---|
| Battlefield | 20.9 | 19.6 |
| Small Battlefield | 19.7 | 18.5 |
| Unova Pokemon League (new, `MATCH_ULT_STAGES` 10, label UNOVA, id `poke_unova`) | first import 54.8 | 17.2 |

- **Battlefield's white blob left of the pool is not the floating plate and not the pool** (claim ult.stage.bf-landscape-emission): hiding each material found it in `bg_ground_set`'s landscape material `A_Punch_All` (an emissive-only material): the foam at the falls' base is blown to white by the scene's emission scale. A factor 0.7 on that material alone: 20.9 -> 19.6 (0.5 / 0.6 / 0.7 / 0.85 / 1: 22.7 / 21.2 / 19.6 / 19.65 / 20.9). The pool's reflection, glint and refraction were not attempted (pool region MAE 28.7 -> 28.6): the remaining pool difference is Fresnel / ripple shading that needs a stage normal path with a cube lookup.
- **Unova** (claim ult.stage.unova-models): sets found with the new `tools/gfxref/setmatch.py` (draw-log index counts against our import's `SM_ULT_MATLOG=` output with `SM_ULT_EXTRASETS` naming candidate sets); the whole difference of the first import was the default light (the night castle): a preset `ult:unova` (same shape as Town and City's) took 54.8 -> 17.2. Left: Pikachu and the fighters are too dark in the night light (fighters' own light), the wall below the stage has holes (cards of the lower wall, not found), no stars / clouds motion.
- **Not imported (tried)**: Mushroom Kingdom U (`mario_uworld`): the game's camera rolls (the horizon is tilted ~10 degrees) and its eye is not at rest at tick 400; `SM_MATCH_CAMERA` has no roll. Green Greens (`kirby_greens`: enkei_set, ground_set, ring_set, whispy_set, plant_set all match the draw log): layout right, MAE 62 (sky white, bloom blown; SM_BLOOM=0 gives 52, EMIG 0.8 gives 60): the sky material (`SFX_PBS_0000001a0019c084_far`) and the bloom's input need decoding first; not reaching 35, so left out. Norfair, Skyloft and Warioware were captured but not tried (Skyloft's camera is also tilted).
- Not done: Pokemon Stadium 2's video panel, FD's dome zenith / cloud phase / gold cube / grading before bloom, Kalos's cube reflection (no time: each needs a shader decode of its own).
- Knob: `SM_ULT_PUNCHK`.

## 2026-10-30 pass (round 14): Unova's fighters and rocks, Green Greens, Norfair

Images (reference / before / after, stacked) in `$SM_CACHE_DIR/ug14/`: `unova_cmp.png`, `greens_cmp.png`, `norfair_cmp.png`; references `ref_{unova,greens2,norfair,skyloft,wario}_t400.png`. Measure as before (`tools/gfxref/stage_mae.py`, background MAE, blur 3 px, rows 60-820, outside the fighters).

| stage | before | after |
|---|---|---|
| Unova Pokemon League | 17.19 | 17.14 (the wall below row 820 and the fighters are what changed) |
| Green Greens (new, id `greens`, label GREENS) | 62.3 | 30.3 |
| Norfair (new, id `norfair`, label NORFAIR) | first import 49.4 | 30.9 (ours at tick 190: see below) |
| Battlefield, pool region 60,830,470,950 | 28.55 | 28.55 (not attempted: the HUD of the two frames sits in the region) |

- **Unova's dark fighters** (claim ult.stage.unova-fighter-light): the stage's probe set `chara.shpcanim` is a different SHAN layout (header 0xFA0 / 146 entries, an index table, not the TPCB grid `ult_shpc_sample` reads), so `sh_ok` was false, `ult_stage_light_view` was skipped and the fighters kept the stage's night preset (Pikachu mean (63, 65, 50) against the game's (142, 113, 61)). Now a per-stage tint (`kFighterTints`: key colour x (2.8, 2.4, 1.5), flat ambient (0.4, 0.36, 0.32)): Pikachu (141, 122, 60), Cloud (83, 77, 67) against (93, 80, 76). Decoding the real probes is the proper fix. `SM_ULT_LIGHTLOG=1` prints a stage's light set (found by it: LightChr (1.9, 2.15, 3.0) there).
- **Unova's bright rocks** (claim ult.stage.unova-rock): the foreground rocks (`ShaderfxShader100`, baked with Texture9 `nearbakerock_lit`) were white in the sun term (bottom region 43.0); drawn lit (not baked) they are the game's dark blue-grey (28.5). A factor on the albedo did nothing: the baked sun term uses the texture, not the stage's stage colour. Found with `SM_ULT_PAINT` over every material label. **The black patches in the lower wall** were not found: no material of s13_a / s13_g / s13_siro_hole paints them, and adding s13_siro_koware / s13_enkei_break (the game draws both) changed nothing.
- **Green Greens**: the round-13 'sky material' `SFX_PBS_0000001a0019c084_far` is the SEA (`sfx_GrdGreenSkyM`, Texture0 `GrdGreensWaterA_col`); the sky is the sphere `ShaderfxShader13` (Texture10 `GrdGreensSkyA_col`, Texture11 clouds, CV19 (0.02, 0.056, 1), shader `SFX_PBS_0800000800008000`). Both were decoded with `spirv-cross --msl` from a `--dump-shaders` run with `EDEN_DRAWLOG_FS=<fragment hash>` (claims ult.shader.skyball-greens, ult.shader.sea-greens). The vertex shader's fog (attr0 / attr1 from scene constants) is replaced by a zenith / horizon gradient fitted to the frame. The remaining 48.7 -> 30.3 was the bloom: a per-stage threshold (`postfx_set_stage_bloom`, claim ult.post.stage-bloom). Left: the platform's checker top (the mesh was not found), the tree is darker than the game's, the Fresnel on the sea.
- **Norfair**: sets from setmatch.py; the rock backdrop is a baked-lightmap material and needs the baked gain 3 / lightmap gain 6 (49 -> 31 with bloom off); bloom adds a blue-white wash over the over-bright emissive lava (the game's lava is orange). Missing sets: the wall / wave / safety-zone sets (the stone pillars and the central tower). **Sim**: P1 (Cloud, spawn 0 on the upper left platform) falls out and the match is over by tick 250 (the platforms are `dynamic` lvd collisions bound to bones; looked at no further), so ours is the frame at tick 190 against the game's 400.
- **Not imported**: Skyloft (`zelda_skyward`: 30+ sets, the camera is tilted) and WarioWare (`wario_gamer`: ~120 sets, the room's contents change with the microgame); both were captured again (`ref_skyloft_t400.png`, `ref_wario_t400.png`) with the draw log and the camera block.
- **Not attempted** (no time): Battlefield's pool reflection / refraction (needs a cube lookup in the stage program), Kalos's cube reflection / Fresnel, PS2's video panel, Town and City's villagers, FD's dome zenith / gold cube / grading before bloom.
- **Lessons**: (1) `EDEN_DRAWLOG_CAM=1` must be set on the first run or the camera block is missing (a whole run lost); (2) a material named like a sky may be water: read the textures (`SM_ULT_MATLOG=<mesh name>`: it matches the MESH name, not the material's) before decoding; (3) spirv-cross GLSL fails on these shaders, `--msl --msl-version 20000` works; (4) the draw log's `CBFS` blocks come from `EDEN_DRAWLOG_FS=<hash,hash>` and include the vertex buffers; (5) the Eden lock may be queued behind other agents for 10+ minutes.
- Knobs: `SM_ULT_LIGHTLOG`, `SM_ULT_FLIGHT` (Unova's fighter tint), `SM_ULT_ROCKBAKED`, `SM_ULT_NOSEA`, `SM_ULT_NOSKYBALL`, `SM_ULT_SKYTOP` / `SM_ULT_SKYHOR` / `SM_ULT_SKYE`. Stage lists: `MATCH_ULT_STAGES` 12 (labels GREENS, NORFAIR), `kUltLegalStages` gained `greens`, `norfair`. Other games' frames (ssb64, melee, brawl, `--no-cache`, 300 ticks): byte-identical against the main checkout's build.

## 2026-10-30 pass (round 15): Green Greens' top and island, Norfair's depth order and lava columns

Images (reference / before / after, stacked) in `$SM_CACHE_DIR/ug15/`: `greens_cmp.png`, `norfair_cmp.png`; Norfair's reference frame at tick 190 and its draw log in `ug15/norfair/` (`out_t190.png`, `drawlog.txt`). Measure as before (`tools/gfxref/stage_mae.py`, venv under /tmp: numpy + opencv). Scripts of this pass (not in the repo): `ours.sh STAGE OUT 0|1` renders one stage from the pikachu/cloud pair at `cams.txt`'s camera. Note `--no-picks`: `data/picks.toml` lists only two Ultimate stages, so `--stage greens` is "no such playable stage" without it; the screenshot is 3840 x 2160 on this Mac.

| stage | before | after |
|---|---|---|
| Green Greens (tick 400) | 30.56 | 26.20 |
| Norfair (both at tick 190: the game's frame captured this pass, no longer 190 against 400) | 30.06 | 24.81 |
| Unova | 16.98 | 16.98 (nothing changed) |

- **Green Greens' platform top** (claim ult.stage.greens-top): the mauve top was not a missing texture: ring_set's mesh at y 26.4 is `pasted__sfx_INK_shader_UV` (Town and City's ink-overlay stand-in colour), drawn over `ShaderfxShader3` (GrdGreensPatternA_col), the real checker. The INK meshes are hidden on Green Greens: 30.56 -> 28.98. Found with `SM_ULT_MATLOG`, whose MATBOUNDS now names the mesh's material in brackets (a mesh with a MATBOUNDS line but no `MAT` line took an early return in `material_draw`), and `SM_ULT_HIDEMAT`.
- **Green Greens' island** (claim ult.stage.greens-island): the island and its three blue mountains (enkei_set `IslandShape`) were overdrawn by the sea cylinder and the cloud cards (the far set was painted in file order with no depth test): `depth_mask` 0x1 (`SM_ULT_DEPTHMASK` found it) restores them: 28.98 -> 26.20. They are whiter than the game's (fog over the island is not modelled).
- **Not fixed: the tree** (whispy_set's leaf cards `sfx_GrdGreensWGrassAM/BM`, shader `SFX_PBS_00000000200c4080`, baked with `land_bake_lit`): dark vertical slabs with sharp edges the game's frame does not have. Not the vertex colour (colorSet1 is a flat 0.5), not the sun shadow map (`SM_ULT_SHADOW=0`), not the lightmap gain (`SM_ULT_BAKELM` 0.5 .. 8: tree-region MAE 26.8 at the default, 28.3 / 29.9 / 28.4 at 1 / 0.5 / 4), not the set's depth order (`SM_ULT_DEPTHMASK=0x1f` 26.19). Not done: the sky's fog add (the sky itself is within 5-10 per channel of the game's except the top-left corner, (111, 176, 254) against (148, 198, 255)); the sea's Fresnel (the right-hand sea is 40 darker).
- **Norfair's missing sets were not missing** (claim ult.stage.norfair-depth): the game's draw log of the same frame (captured at tick 190; `tools/gfxref/setmatch.py`) matches every index count of our six sets (stc_background, dys_magma, dyr_magma_b, stc_waterfall, dyr_foothold, dyr_ring) and none of the candidate wall / wave / safety-zone sets draws a mesh of its own at rest (their counts are shared with the smoke cards and shutters already drawn); the 17 unmatched counts are the fighters'. The stone pillars, the central tower, the hanging pods and the rock outcrops of the game's frame were drawn by our sets but painted over by the lava and wall cards (file order, no depth test): all six sets depth-tested (`depth_mask` 0x3F) 30.06 -> 26.84, then the bake gain refit to 1.5 (lightmap 6) 24.81. Lesson: when the draw log says every count is drawn and the picture lacks objects, test the depth order (`SM_ULT_DEPTHMASK=0x3f`) before looking for sets.
- **Norfair's lava columns** (claim ult.stage.norfair-lavafall): `ShaderfxShader82` (stc_waterfall_set) is emission-only (lavafall03_col, CV8 7): a flat yellow (189, 177, 51) where the game's columns are orange (223, 116, 32). A per-material emission scale 0.12 with an encoded gain (1.24, 0.91, 1.07) gives (189, 127, 32): 30.93 -> 26.89 on the old pairing; red stops at 189 whatever the gain (a clamp in the emission stages, not found). Knobs `SM_ULT_WFALL=scale,r,g,b`, `SM_ULT_NOWFALL`. The lava floor is 30 % too dark (the bottom row of the error grid is -30 .. -40): its material (`sfx_02_m_norfair_lava03_C`, shader 1e0000389008c100, three emission textures) does not take the emission path where the gain was tried, so it was not changed.
- **Not done**: Unova's black patches (the lower wall of ours is a flat dim brick with black triangles and bright white shards; the game's has a recessed gallery: not a material issue, probably more meshes of s13_siro_koware / the break-up set drawn at rest), Skyloft (the camera rolls: `SM_MATCH_CAMERA` has no roll) and WarioWare (about 120 sets that change with the microgame), and the whole of the brief's third list (Battlefield's pool reflection, Kalos's cube Fresnel, PS2's video panel, Town and City's villagers, FD's dome / gold cube / grading before bloom): each needs a decode of its own and no time was left after the draw-log captures queued behind other agents for 25 minutes.
- Knobs added: `SM_ULT_UVLOG=<mesh name>` (first vertices' positions and UVs), `SM_ULT_WFALL`, `SM_ULT_NOWFALL`. Other games' frames (ssb64, melee, brawl, `--no-cache`, 300 ticks) are byte-identical against the main checkout's build; ctest 114 / 114 (build) and 124 / 124 (build-fe).

## 2026-10-31 pass (round 16): Skyloft's placement, no new stage; Norfair's lava floor, Green Greens' leaf cards (findings only)

Nothing in the engine changed this round (no MAE moved: Green Greens 26.24, Norfair 24.81 at the same pairings as round 15); the findings below save the next pass the dead ends. References and draw logs: `$SM_CACHE_DIR/ug16/{skyloft,skyloft2,wario,greens}/`.

- **Skyloft is not importable as a still** (claim ult.stage.skyloft-placement). The camera is not tilted or rolled (eye (0, 27.03, 129.27), pitch 6.7 degrees, fov 30: the usual match camera); the "tilt" is the island. The sets' bind poses are identity and the island sits at the origin around the camera in the rest pose, but the game draws it with a model matrix in vertex constant buffer 4 (the vertex shader's `c4`), a rotation plus a translation about 1700 units away that changes completely every 300 frames (the island flies past the plank on a script). So the stage needs an animated placement, not a set list. The plank (`dyr_s00_yuka_set`) is at its rest pose and matched the game's (gold labels at the right height); `stc_r04_ringm_set` / `stc_r11_ringm_set` give the two angled outer planks; the r03..r12 ring sets are the island's different areas (one is in view at a time). `tools/gfxref/cbmat.py LOG FS_HASH N` prints a draw's buffers (here buffer 4). Needs: the placement keyed to the sim tick (an animation we cannot read from the model data, perhaps from the stage's lvd / camera motion `motion/camera`), then the fit.
- **WarioWare** (about 120 sets, the room changes with the microgame): not attempted after Skyloft showed that placement, not the set list, is the missing data; the same check (`cbmat.py` on a prop's draw at two ticks) is the first thing to do.
- **Norfair's lava floor** (claim ult.stage.norfair-lavafloor-vertex): its colour comes out of the vertex stage (colour x vertex colour); a gain before it is replaced by the second emission layer, and a gain after it changed the frame by 0.01. The darkness of the grid's bottom row (-42 .. -52) is geometry (our rock mass where the game shows lava) and haze. `dys_magma_set`'s clip is 6001 frames (the loader's limit is 6000; raising it and setting a frame changed nothing visible).
- **Green Greens' leaf slabs** (claim ult.stage.greens-leaf-texture): the dark halves are in the albedo texture; the fragment shader is decoded (see the claim); the game's way around them is not.
- **Method notes**: (1) `--no-cache` goes before the run, not into the app's cache: renders of changed import code need it only when the asset cache holds the stage; (2) a stage-wide gain needs checking against which stage is last in the material's stage list (the second emission layer replaces the first, the vertex stage multiplies after); (3) `spirv-cross --msl --msl-version 20300` is needed for fragment shaders with `discard`; (4) BSD `sed -i` needs `''`, and the worktree's shell guard refuses command substitution in a command line: write helper scripts to files.
- Not done: the brief's second list (Battlefield pool reflection, Kalos cube Fresnel, PS2 video panel, Town and City villagers, FD dome / gold cube / grading before bloom, Unova patches, stage models following moving collision): none was started.

## 2026-10-31 pass (round 17): Green Greens' leaf cards solved; Norfair's lava floor still open

Images in `$SM_CACHE_DIR/ug17/`: `greens_cmp.png` (game over ours, after), `greens_base.png` / `greens_after.png`, `norfair_cmp.png` (game over ours, unchanged), `ta.png` (the leaf texture, colour and alpha). Same measure as before (`stage_mae.py`, references from `ug16/greens`, `ug15/norfair`); `/tmp/smashengine/graphics17/{render,mae}.sh` wrap `ours.sh`-style renders for one stage (`--no-picks`, `--no-cache` when import code or env knobs of the import change: the asset cache is keyed without them).

| stage | before | after |
|---|---|---|
| Green Greens (tick 400) | 26.41 | 20.4 (19.5-20.4 between runs) |
| Norfair (tick 190) | 24.81 | 24.81 (nothing kept) |

- **Green Greens' dark halves were not in the texture** (claim ult.stage.greens-leaf-lightmap; round 16's claim is superseded). `GrdGreensWGrassA_col` is a symmetric leaf ball (`SM_ULT_TEXDUMP`). The cards are two-wing folds; our baked path added albedo x N.L x sun, so the wing turned from the sun was near black, while `SM_ULT_BAKELM=0` blackened exactly those wings and left the sun-lit ones (the tell). The dumped fragment shader reads no normal: colour = albedo x lightmap x 8 x c10 x vertex multiplier. Shader `SFX_PBS_00000000200c4080` now takes albedo x lightmap x 4 x 0.9 (`SM_ULT_LEAFK`), vertex channel, no `RM_BAKED`: 26.41 -> 20.4, the tree matches the game's frame by eye. Lesson: when a knob zeroes only the bad part, look at what the bright part has that the dark part lacks (here the sun term), not at the texture.
- **Norfair, not kept**: the lava plane ends in hard edges (finite square, far edge z -1927; seen with the rock mesh hidden), so the bottom-corner error is the rock mesh standing over lava, not the lava material. A distance darkening of the rock (vertex colour x f(z), 300..1200 / 0.25 and 900..1200 / 0.5) made it worse (33.8, 26.3 against 24.81): the middle cells are already darker than the game's on average (-10 .. -17) with MAE 29-36, so their error is structure (the game's central chamber is a dark void behind the pillars; ours has lit rock walls there), not brightness. The smoke cards are additive (src 1 dst 1) and contribute 0.7 of mean difference; hiding them changes nothing material. Next step: decode which rock pieces the game draws (the rock mesh is one 6921-triangle mesh, `SM_ULT_HIDEMAT` hides all or nothing; a per-triangle region test against the game's draw log is needed).
- **Not started** (no time after the two investigations; none needs less than a new Eden capture): Battlefield pool reflection, Kalos cube Fresnel, PS2 video panel, Town and City villagers/river, FD dome zenith / gold cube / grading before bloom, Unova wall patches, stage models following moving collision, WarioWare. No Eden run was made this round (existing references and the installed shader dumps sufficed), so the lock was not taken. Town / PS2 / Kalos could not be rendered through `--stage` by name in this checkout ("no such playable stage"), so the leaf change's effect on them is unmeasured (the shader name occurs only in Green Greens' set as far as the logs show).

## 2026-11-01 pass (round 18a): Battlefield's water is uv scrolling

Evidence: consecutive game frames at ticks 400-432 and a draw log with constant buffers at frames 300-1800 (under /tmp/smashengine/ug18, not kept); sheets in `$SM_CACHE_DIR/ug18/18a/`.
- **How the game animates it** (claim ult.shader.uv-scroll): no video, flipbook, array or material animation file. The textures are single tiles; the vertex shader (`8779f290...` water, `10f4b4bb...` falls) scrolls each map's uv by the scene clock (vertex cbuf 11 word 28, seconds) times CustomVector6 / 31 / 32 `.zw` when CustomBoolean 5 / 6 / 7 is set. The fragment shader also adds a flow distortion (Texture1's xy - 0.5, times a constant) to Texture0's lookup; not done here.
- **Implemented** (Battlefield and Small Battlefield only): `UltUvScroll` per mesh, `ult_stage_uv_apply` (models.c) rewrites the part's texture matrices from the match tick; water04, fall_05 / 03top / 04ab, moya, the hamon foam and the pool's normal map scroll.
- **Measured** (background MAE, blurred, outside fighters, against the game shots of the same run; static -> scrolling): tick 400 19.95 -> 19.62, 408 19.65 -> 19.34, 416 19.60 -> 19.34, 432 19.48 -> 19.51; pool region 28.6 -> 27.0 at all four. The 20.8 bound holds.
- **Not measured / open**: the clock's phase at tick 400 (fitted on the pool only; the falls' MAE is insensitive because ours are dark teal with blown narrow streams where the game has soft white sheets); the distortion term; the pool's second normal sample, reflection and refraction (step 4 not done).
- Knobs: `SM_ULT_NOSCROLL`, `SM_ULT_UVT_OFF` / `_RATE` / `_PIN`; `SM_ULT_MATLOG` also prints `MATUV` lines.

## 2026-11-01 pass (round 18): Final Destination at nine ticks, the dark loop's phase, the swirl's brightness

References: one windowed Eden batch (Pikachu / Cloud idle on FD, ticks 100 .. 1200, 45 s, lock held 45 s) in `$SM_CACHE_DIR/ug18/ref/pc_end_t{100,200,300,400,500,650,800,1000,1200}.png` (100 / 200 are the countdown and GO banner). Helper scripts were in /tmp/smashengine/ug18 (ours_fd.sh one frame, phase2.sh offset sweep, swc.sh swirl box, ba.sh before / after) and are not kept.

- **The sun card is not the problem any more.** `fire_groupShape` (Shader_c_fire03) draws as an orange cloud since round 4 (claim ult.stage.effect-card-vcol); the differences left in its area were position and size, i.e. the loop's phase. `SM_ULT_HOTK` changes nothing measurable (region MAE 32.3 at 1, 2, 4, 8).
- **The phase animation already existed** (the set's pose table is indexed by tick + offset, claim ult.stage.fd-loop-phase), but its offset 2650 was a fit to one frame at tick 400 and was wrong at every other tick. Swept against four ticks of the new references (right half of the sky, blurred MAE): 2650 about 34, 330 about 21 (flat minimum 300 .. 375). The fire, the mountain and the sky colour now land where the game's do at 300, 650 and 1000 (see `fin_sheet.png` in the scratch folder). The game's own frame counter differs between boots (the two tick-400 references show clocks 12 ticks apart), so the offset is a fit to one boot: a few frames of slack. The ring's teal -> red cycle needs no change: the game's ring is teal at 300 and 1200, deep red at 400 and 1000, pink at 500 / 800 = the 301-frame clip looping with frame = tick + 21, which is what we do.
- **Zenith add**: `SM_ULT_DOMEADD` 0 / 0.3 / 0.6 give 21.2 / 21.0 / 21.0 mean over four ticks; the game's zenith blue changes over time (signed blue +23 at 300, -12 at 1000 with no add), so the constant stays 0.6.
- **Swirl** (P_EndRingAura2): the torus emitters drew a dim translucent disc (cloud00 is rgb 0.11 / alpha 0.35). The texture is boosted for this package (rgb x 8, alpha x 6), the emitter gain is 3, the shells fade toward the inner radius (claim ult.vfx.swirl-look). Swirl box (x 0-1000, y 100-640) MAE at 300 / 650 / 1000: 39.0 / 40.5 / 38.1 -> 38.5 / 39.6 / 37.5 (without the swirl 43.4 / 43.5 / 42.7). Small: the real band is a thin white-cyan core with streaks, and ours has no bloom on effects. Variants that cut the fill down to the outer rim (the game's look) measured worse (40.1, 41.3 at tick 300). The second sampler (fire_indirect00 warp) is still unread; the game's frames show the particles (cyan dots along the band) as well.
- **Frame numbers** (blurred, x 0-1920, y 60-820, fighters not masked, ours minus game at the same tick): 300 32.4 -> 27.7, 400 30.3 -> 27.5, 500 35.1 -> 27.4, 650 32.9 -> 27.5, 800 32.5 -> 27.2, 1000 32.8 -> 26.8, 1200 33.4 -> 28.6. The offset was fitted on 300 / 650 / 1000 / 1200 only; 400 / 500 / 800 are held out and improve equally.
- **Lava orb at the bottom**: our frame does draw a white orb between the HUD boxes (hiding `lensShape` or `innerShape` leaves it, so it is another mesh); the game's has an orange halo that ours lacks (bloom of effects, not done). Not an effect.
- **Not done**: the swirl's warp sampler and its particles / swarm / elec / RINGAURA1 handles (their positions are not in the EffectModule log; the new references show the cyan dots along the band, so a fit is possible from them), the gold material's cube, grading before bloom, the towers' brightness, the dome's zenith fog add as a function of time.

## 2026-11-01 pass (round 19a): Battlefield's water and falls as the game layers them, the scene clock, the pool as a reflection

Images (reference | before | after) in `$SM_CACHE_DIR/ug19/`: `falls_ref_before_after_t400.png`, `pool_ref_before_after_t400.png`, `smallbf_ref_before_after_t400.png`, `frame_after_t400.png`; the capture (shots at ticks 400 / 700 / 1000 / 1300, the draw log with camera blocks and the six water shaders' constant buffers, the script) in `ug19/cap/`. Measure as before (`tools/gfxref/stage_mae.py`, regions: falls x 0-1920 y 380-700, pool x 60-470 y 830-950, blur 3, outside the fighters).

- **The water, falls and moya cards are one layered blend, now implemented as the game's** (claim ult.shader.water-layers): `mesh_gl.c water_frag` (draw flag `RM_WATER`), the fragments a1b3a90a / 4f7f5845 / 3f570e33 decoded. Round 7 / 18a had it as a TEV stage program with the weights as a mesh mean ("the stage program has no more vertex channels"); the weights (colorSet5 x3: layer x, layer y, the level z, the mask's gain w) vary from 0 to 1 inside one mesh, which is what the soft sheets are. They now ride per vertex in `RmVertex.nrm` (x 2/127; water draws are not lit), the base is colorSet1 x2, the mask's lookup is shifted by Texture4's xy - 0.5 x CustomFloat4 (0.15, water04 only: the flow distortion that 18a left open), all in linear light. The scene gain (the vertex shader's `c13[0] x c11[20..22] x CustomVector8` = 0.46, the post's 2) is the only fit left: 0.95 x CV8 (a sweep 0.5 .. 1.2: falls 35.2 / 30.6 / 21.9 / 19.3 / 19.9 / 27.7; the earlier mean-weight program wanted 0.7). The fog of the vertex shader (c10[168..203]: a blue haze at (0.2, 0.45, 1), height and distance) is not done, it is folded into that gain.
- **The scene clock** (claim ult.shader.scene-clock): the draw log of a run with a camera pan as a tick marker (pikachu runs at tick 1400, the camera's yaw starts moving at Eden frame ~1830; the camera block's first frame is 420, tick 0 at ~428) gives frame = tick + ~430 and the clock (vertex cbuf 11 word 28) 2.783 s at frame 600, +5.03 / 5.0 / 5.017 / 5.033 / 5.0 s per 300 frames: it is 0 at match tick 0 and `tick / 60` within 0.15 s, 6.64 s at tick 400 (the 18a run's 3.05 s at frame 600 gives 6.9: the clock varies by a few tenths between boots). `ult_stage_uv_apply` now uses `tick / 60` (was (tick - 400) / 60). The image cannot confirm it: the falls scroll along their own streaks, and the pool's MAE does not depend on the clock (26.6-27.2 for every pin 0..19, at all four shot ticks: best pin 0 at each, which is not a phase).
- **The pool** (claim ult.shader.pool-reflection): the same flag with a second function (`pool_frag`): the stage cube looked up at the reflected vector (`ibl_at`, the fighters' lod curve) x Fresnel x the albedo tint, over a dark base; one scrolling normal sample (the game sums two; the second uv set is not known), the sun's glint and the refraction are not done. The cube is now bound for stage draws of stages with scrolling parts (Battlefield family only). It looks like the game's (ripples reflecting the sky, darker toward the front edge) but its blurred MAE is not better than the palette's: the palette was a fit of one frame's mean, a mirror's ripples cannot match pixel for pixel (`SM_ULT_POOLOLD=1` restores the palette program). The spill (ShaderfxShader158) alpha 0.7 -> 0.5.
- **Measured** (whole frame rows 60-820 / falls / pool; before = the 18a build, after = this one; shots of the 18a run for 400-432, of this round's run for the rest):

| tick | whole before -> after | falls | pool |
|---|---|---|---|
| 400 (18a) | 19.60 -> 16.56 | 26.61 -> 18.91 | 26.98 -> 27.70 |
| 408 | 19.36 -> 16.67 | 26.11 -> 18.68 | 27.03 -> 27.63 |
| 416 | 19.35 -> 16.24 | 26.11 -> 18.28 | 26.98 -> 27.42 |
| 432 | 19.57 -> 16.43 | 26.42 -> 18.49 | 27.13 -> 27.25 |
| 400 (new run) | 19.56 -> 16.52 | 26.73 -> 19.02 | 26.95 -> 27.68 |
| 700 | 21.13 -> 17.21 | 27.61 -> 18.55 | 32.91 -> 26.63 |
| 1000 | 19.78 -> 16.69 | 26.58 -> 18.87 | 30.06 -> 27.85 |
| 1300 | 20.18 -> 17.11 | 26.15 -> 18.53 | 28.75 -> 27.63 |

  Small Battlefield (stage `battlefield_s`, the same sets; the reference of round 10): whole frame 18.31 -> 15.27, falls 25.2 -> 17.5, pool 27.0 -> 27.7. The whole-frame number flips by about 0.45 between runs of the same build (16.5 / 17.0: the bloom of the pool's brightness; sequential repeats gave 16.52-16.56 five times).
- **Not done / open**: the vertex shader's fog; the pool's second normal sample, sun glint and refraction (fragment 80c1940e is a full GGX path: `c11[52..58]` the sun, `c9[12..15]` the vertex lighting blend); the spill (ShaderfxShader158) is a grey slab at the pool's front right where the game shows wet stone; the moya cards' alpha x5 (bool 31); the hamon foam and the pool's `865e8ca4` (558 indices) shader were not looked at.
- **How to run Small Battlefield and the other stages here**: `data/picks.toml` lists Ultimate's `battle_field` and `end` only, so `--stage battlefield_s` is refused; an empty picks file (`--picks /tmp/x.toml` with `version = 1`) offers every stage.
- Knobs: `SM_ULT_POOLG` / `POOLS` (slope) / `POOLB` / `POOLF` / `POOLR` / `POOLA` / `POOLOLD`, `SM_ULT_SPILLA`, `SM_ULT_WATERK` (now 0.95), `SM_ULT_WSTAT` (with `SM_ULT_MATLOG`: per-channel min / mean / max of colorSet1 and colorSet5 per mesh).

## 2026-11-03 pass (round 20a): Final Destination at seven ticks, measured; no code change

Round 18's nine references (`$SM_CACHE_DIR/ug18/ref/pc_end_t*.png`) were reused (no Eden run). Helper scripts and sheets in `$SM_CACHE_DIR/ug20a/` (`fd.sh` renders Cloud / Pikachu on FD at a tick, `reg.sh` region MAEs, `strip.py` reference-over-ours strips, `sat.py` ring-line colour); sheets `base_sheet400.png`, `s_ring.png`, `s_sun.png`, `s_1000.png`.

- **Numbers** (tools/gfxref/stage_mae.py: blur 3, rows 60-820, fighters masked; this is not round 18's unmasked number, which was 26.8-28.6 at the same ticks): whole 300 / 400 / 500 / 650 / 800 / 1000 / 1200 = 21.6 / 21.8 / 22.4 / 20.6 / 20.1 / 21.3 / 23.6. Regions at the same ticks: floor (y 580-820) 18.8 / 18.6 / 18.5 / 17.5 / 18.7 / 21.0 / 20.1; swirl box 22.7 / 21.1 / 22.1 / 21.6 / 20.7 / 25.8 / 31.3; sky (x 1000-1920, y 60-420) 26.5 / 28.5 / 27.0 / 19.7 / 21.2 / 19.7 / 21.0; towers 21.3 / 19.7 / 20.3 / 20.2 / 20.8 / 20.1 / 31.0. The gap is spread; the largest cells are the sun at ticks 300-500 (26-28) and the swirl and towers at 1200 (31).
- **Ring lines.** The game's lines are flat saturated colour (teal at 300 / 1200, coral at 500 / 800, crimson (200, 34, 75) at 1000); ours are washed: crimson at 1000 reads (158, 101, 66). Cause found for part of it: the animated emission (`ult_stage_anim_apply`, models.c) rewrites the emission constant from the track alone, so the importer's emission scale (2.1 ^ (1/2.2) = 1.40, claim ult.stage.emission-scale) is lost for every animated material. Applying it (tried as `md->gain`, with the stage doubled above 1) saturates the lines like the game's, but the floor MAE got worse (500: 18.5 -> 22.3; a gain of 1.2: 19.8; 300 / 1000 unchanged, 1000 B channel still +20): the bloom of the brighter lines spreads over the stone, so it was reverted. Needs the glow fixed first (below).
- **Edge glints.** Ours has thin bright pink / white lines on every bevel of the ring stones; the game has none. Not Phong (`SM_ULT_NOPHONG`), not the cube (`SM_ULT_IBLG=0`), not the sun (`SM_ULT_FLIGHT` key 0), not roughness of the PRM-less materials (tried 1.0), not the baked lightmap (`SM_ULT_NOBAKED` only lessens them). Hiding the line mesh (`SM_ULT_HIDEMAT=sfx_17_ring`) removes most of them: they are the emission mesh's (`floorShape`, 8526 indices, `SFX_PBS_0000000800094100_far`) bevel sides, which our unmasked emission lights where the game's does not. Next: read the fragment shader of that mesh in an Eden draw log (does it mask by the normal or by the vertex colour?).
- **Sun.** `SM_ULT_HOTK=6` changes the sky region 26.47 -> 26.49 at 300: the shape differs (the game's fire fills the area above the ridge in amber; ours is a thin yellow rim), a decode of Shader_c_fire03's two emission maps, not a gain.
- **Not done**: gold cube, grading before bloom, swirl core / particles, towers (the tower mean is 8-20 dark in G at 300 / 500 / 800, while R and B are close: ours has too little green).

## 2026-11-03 pass (round 20b): Battlefield's scene fog, crystals and dome tint

Images (before | after) in `$SM_CACHE_DIR/ug20/20b/`: `before_t400.png`, `after_t400.png`, `before_t700.png`, `after_t700.png`, `smallbf_after_t400.png` (no game frame for Small Battlefield's camera). References are round 19a's four game shots (`ug19/cap/trace_t{400,700,1000,1300}.png`); no new Eden capture was needed. Measure: `tools/gfxref/stage_mae.py` (blur 3, outside the fighters).
- **The vertex fog, done properly** (claim ult.shader.scene-fog): decoded from the dumped vertex shaders and the scene light node (CustomVector1 / 2 / 10 / 12 / 13). At the water meshes' depths it is below 0.003, so round 19a's "folded into the gain 0.95" was not hiding a haze (the 0.95 vs 0.92 is just a fit). The fog matters on the landscape material `A_Punch_All` (the far mountains, sea ground, foam): game frame pale blue, ours dark green. Implemented per pixel as MeshView `fog_type` 8 (`ufog` = near, far, bias, max; mesh_gl.c, mesh_gpu.c), applied with RM_FOG to that material only; the haze colour x 1.0386 plus the sun term (the dome's glow uniforms). Depth scale 1 is best (x1.7: 16.34, x3: 18.4 against 15.30); the dome and cards are not fogged (our depth for them is off the game's scale, f > 0.1 vs 0.003).
- **Crystals** (claim ult.stage.bf-crystal): 0.55 / 0.70 / 0.80 per channel; **dome** tint 0.93 / 0.95 / 1.0 (a fit: ours was 10-15 % too bright in R / G).
- **Measured** (whole frame rows 60-820 / falls / pool, before -> after): tick 400 16.55 -> 13.89, falls 19.15 -> 16.51, pool 27.68 -> 27.82; 700 17.20 -> 14.46, 18.58 -> 16.11, 26.63 -> 26.78; 1000 16.69 -> 13.78, 18.89 -> 16.43, 27.85 -> 27.99; 1300 17.24 -> 14.17, 18.76 -> 16.27, 27.63 -> 27.77.
- **Tried, not kept**: generic emission scale 1.04 (the shaders' own) darkens the floors (whole 18.9); BAKEG 0.3 for the platforms (14.75 vs 13.89).
- **Open (largest left, by error share at tick 400)**: the floating platform and the main stage's baked materials are too warm / light (ratio R 0.65 G 0.78 B 1.25 on the top platform) and the line-gain glow blows out; the pool (27.8, blue +15, second normal sample / glint / refraction); falls' soft sheets; the sun disc is 2x too big; the grey slab, moya alpha x5, `865e8ca4` and the hamon foam not touched; the dome's own fog (needs the depth scale of the far set).
- Knobs: `SM_ULT_NOFOG`, `SM_ULT_FOGK`, `SM_ULT_FOGW`, `SM_ULT_FOGDBG` (f x 10 as grey), `SM_ULT_SCENELOG` (the light node's scene vectors), `SM_ULT_CRYSTALK`, `SM_ULT_NOCRYSTAL`, `SM_ULT_BFDOMET`.

## 2026-11-03 pass (round 21a): Final Destination's ring-line shader decoded, the sun's gain

One windowed Eden batch (FD, Pikachu / Cloud, 1300 ticks, 43 s, draw log + `--dump-shaders`, lock held 46 s): `$SM_CACHE_DIR/ug21/cap/` (drawlog.txt, shots at 400 / 1000), shaders in `ug21/spv`, decoded GLSL in `ug21/glsl` (`fs.glsl` the ring line, `stone.glsl` the ring floors, `fire.glsl` the fire card). References stay round 18's nine frames. Helper scripts were under /tmp/smashengine/ug21a (not kept).

- **The ring-line mesh is unlit** (claim ult.shader.emission-mesh). Fragment `e112bfacef6001e4` (floorShape, 8526 indices): texture x CV3 (the track) x vertex multiplier + vertex add, contrast / saturation scalars (neutral), premultiplied, additive. No normal is read, so the bevel glints are not this shader's lighting. Our mesh alone (`SM_ULT_ONLYMAT=sfx_17_ring_line`, new debugging knob next to `SM_ULT_HIDEMAT`) is a dim crimson net; the pink-white rims on the stones are the stone shader's (`89633459febe2412`: a full GGX path with the cube, a variance shadow map and an AO term, not decoded) plus bloom. Hiding the net leaves pale rims and a blue-violet gap floor (ours (70, 55, 78) at tick 1000 where the game's gap is crimson on a near-black base).
- **Two real gaps found, both measured negative as fixes by themselves.** (1) The game doubles colorSet1's alpha as well as its colour (`SM_ULT_VCA=1`); ours halves the line. (2) The animated emission drops the importer's 1.4 scale (`SM_ULT_ANIMK`, linear gain 2.1 = the importer's). With (1) at tick 1000 the gap pixel (500, 747) goes (132, 59, 87) -> (195, 63, 96) against the game's (224, 42, 83); with ANIMK 1.6 (232, 68, 104). Every variant raises the floor MAE (tick 500: 18.5 -> 28.7 with VCA, 21.9 with ANIMK alone at 2.1; tick 1000: 20.8 -> 24.7 / 21.3): the brighter net lights the stones' rims and the bloom spreads it. The cause to fix first is the stone shader (rims too bright, gap floor blue), so both stay off.
- **Sun** (claim ult.stage.fire-card-gain): the fire card's structure was already the game's (card2). Its gain 15 gives yellow-white where the game is amber: 0.3 on the hot cards of FD only. Sky region (x 1000-1920, y 60-420): 300 / 400 / 500 = 26.49 / 28.52 / 26.98 -> 24.42 / 27.74 / 25.47; 650 19.67 -> 19.54. The dark cloud layer in front of the fire (`Shader_e_darkcloud001`) is the other half: hidden, the fire is too big; its coverage is not matched. uv scrolling of the card's two maps is wired for FD behind `SM_ULT_FDSCROLL` and measured worse (sky 300: 27.72), so off.
- **Numbers** (stage_mae.py, blur 3, rows 60-820, fighters masked; before -> after; whole / floor / swirl box / sky / towers):

| tick | whole | floor | swirl | sky | towers |
|---|---|---|---|---|---|
| 300 | 21.59 -> 20.88 | 18.76 -> 18.73 | 22.69 -> 22.73 | 26.49 -> 24.42 | 21.29 -> 21.79 |
| 400 | 21.80 -> 21.53 | 18.59 -> 18.65 | 21.07 -> 21.18 | 28.52 -> 27.74 | 19.67 -> 19.74 |
| 500 | 22.36 -> 21.70 | 18.53 -> 18.55 | 22.06 -> 22.17 | 26.98 -> 25.47 | 20.21 -> 20.27 |
| 650 | 20.58 -> 20.25 | 17.55 -> 17.49 | 21.59 -> 21.61 | 19.67 -> 19.54 | 20.29 -> 20.29 |
| 800 | 20.06 -> 20.05 | 18.71 -> 18.68 | 20.65 -> 20.68 | 21.24 -> 21.24 | 20.79 -> 20.78 |
| 1000 | 21.24 -> 21.36 | 20.84 -> 20.95 | 25.80 -> 26.22 | 19.66 -> 19.66 | 20.11 -> 20.42 |
| 1200 | 23.59 -> 22.75 | 20.09 -> 20.05 | 31.27 -> 29.18 | 21.02 -> 21.01 | 30.98 -> 27.51 |

  Mean of the whole frame 21.60 -> 21.22. Tick 1000 is slightly worse (the flash cards are dimmer there).
- **Not done**: the scene scalars of the line shader (no constant buffers in this log), the stone shader decode (rims, gap floor, AO / VSM), towers' green, gold cube, grading before bloom, swirl core / particles. Knobs: `SM_ULT_VCA`, `SM_ULT_ANIMK`, `SM_ULT_ONLYMAT`, `SM_ULT_ANIMLOG` (tracks and the meshes they bind), `SM_ULT_FIREK`, `SM_ULT_FDSCROLL`.
- **Lesson**: pass `EDEN_DRAWLOG_FS` on the first boot with the hashes you can guess is impossible; instead take the hashes from this round's draw log (listed in the claim's notes) so the next FD boot logs the constant buffers directly.

## 2026-11-15 pass (PB-GFX-FD): Final Destination's draw calls against ours, over time

See research/ultimate/graphics_fd_diff.md: Eden headless with the real renderer (`run_probe.py --headless --gpu`), a per-draw log on both sides
(Eden's EDEN_DRAWLOG with stride / detail / scene clock / texture hashes; our SM_DRAWLOG), `tools/gfxref/fddiff.py` for the call-level diff over
24 s. Result: every stage mesh draw matches; the gaps are effects. The visible swirl is RINGAURA1 (not RINGAURA2): placed with the game's own
set matrix it lands on the game's arc with no fit; RINGAURA2 is four instances under the stage (claim ult.vfx.fd-stage-sets). Open: ring1's
shading, SWARM, the half-resolution effects pass, k_flash001's visibility, the shadow pass the game does not have on FD.

## 2026-11-15 pass (PB-GFX-FD2): the effect shader decoded, set visibility

See research/ultimate/stage_effects.md (the stage effect system end to end, for any stage). The effect shaders are one family, now one program
(`VFX_PROG_EFT`): FD's swirl is the game's saturated cyan band (cyan IoU 0.05-0.17 -> 0.32-0.43, whole frame -0.1 .. -0.7 at seven of eight ticks).
A set clip's visibility group is read (FD's smoke card and far chains hide when the game's do). FD has the sun shadow after all (the "prepass" draws
are its casters).

## 2026-11-15 pass (PB-GFX-FD3): Final Destination's backdrop worlds

See research/ultimate/stage_effects.md section 7 and graphics_fd_diff.md "PB-GFX-FD3". The backdrop is three worlds (dark, median, light) and
three change sets on a schedule from `param/end.stdat`; we drew the dark world's clip looping. Now: the worlds come and go on the game's ticks (every
world mesh of a 9400-tick draw log present at the paired ticks), the sets' CustomVector8 animation (sky brightness, card fades), the dome family's
colour sets the right way round, the worlds' colour correction on every stage mesh and the worlds' light sets. Whole-frame MAE over 29 ticks
(300-9000) 50.8 -> 22.6, the top half 61.9 -> 19.8. Note for every comparison: `--screenshot --ticks N` draws match tick N - 31.

## 2026-11-17 pass (PB-FIGHTER-LIGHT): the fighters' light in the game's units, self-shadow, the stage taking the fighters' shadow

Owner report: the fighters are darker and flatter than the game's, and Pikachu's ears cast no shadow on his head. Cause (claim
ult.shader.fighter-light): the fighters' light was the round-4 calibration (key 0.11 x LightChr, ambient 0.22 x the stage-middle probe), fitted
on Battlefield where the light is behind the fighters, so the key was never constrained; it was a third of the game's. The probes' vertical
term had its sign flipped (ours lit from the sky, the game's from the sunlit floor), so the tops were filled by the ambient and a shadow on
them (only the key light is shadowed) could not show. Found by printing the game's scene buffer of a fighter draw (EDEN_DRAWLOG_FS = the
fighter fragment, c11[52..58] the light, c11[76..87] that fighter's own L1 set) next to ours (`SM_ULT_LIGHTLOG=1`: FLIGHT / FPROBE lines).

Now (presentation only, other games byte-identical; NETPLAY_BUILD_ID unchanged), `MeshView.game_light`, on for every Ultimate stage's
fighters ($SM_ULT_FLIT=0 the old):
- key = LightChr colour x strength / pi; ambient = the probes as stored x 0.325735 (linear) / 0.282095 (constant), sampled per fighter at its
  first hurtbox's bone (a fit: Pikachu's set matches about 3 above the feet, Cloud's about 12); AO (PRM b) on the ambient only;
- the reflection cube x AO mixed in by F = F0 + (max(F0, 1 - r) - F0)(1 - N.V)^5, F0 = 0.2 PRM a, cube gain 1;
- the tone map as the game's on the fighters' colour: 1.3703 x grade(0.7297 x encoded), the scene holding half the colour;
- the shadow map drawn along LightChr (claim ult.shadow.chara-dir), and the unlit stage programs with id bit 27 multiply their colour by
  clamp(P^4 + 0.442) (Dream Land; claim ult.shadow.stage-recv), so the fighters cast on the platforms.

Measured (per fighter over our fighters-only mask eroded 5, the game's frame at tick 400; three renders each because our idle pose differs run to
run; MAE, then the mean |dRGB| of the masks' mean colours):

| stage | fighter | MAE before -> after | mean colour error before -> after |
|---|---|---|---|
| Dream Land | Cloud | 27.5 -> 18.0 | 23.7 -> 3.0 |
| Dream Land | Pikachu | 52.7 -> 29.9 | 43.8 -> 3.7 |
| Battlefield | Cloud | 30.0 -> 20.6 | 3.6 -> 5.3 |
| Battlefield | Pikachu | 32.8 -> 29.8 | 5.4 -> 9.6 |
| Final Destination | Cloud | 36.6 -> 36.9 | 5.9 -> 6.1 |
| Final Destination | Pikachu | 25.7 -> 31.7 | 3.3 -> 10.8 (ours darker: 108 against 122) |

Dream Land, Mario / Samus (one render; the game's Mario stands elsewhere and in another pose, so the MAE is mostly placement): Samus 55.5 ->
29.0, Mario 68.0 -> 54.1; Mario's mean colour (106, 74, 76) -> (133, 104, 98) against the game's (156, 137, 143). Sheets (game | before |
after): `/tmp/smashengine/pbfl/sheets/` (scratch; the frames are under $SM_CACHE_DIR/pbfl).

Still off: the game's per-fighter set has a larger z (toward the camera) term than the probes give, 0.06 (Battlefield) to 0.19 (FD), and the
sample point is a fit (divergence ult.gfx.fighter-sh-z): on FD Pikachu, near the floor, comes out darker than before (the old calibration was
right there by accident). Skin is still more orange than the game's (Mario's face, Cloud's arms). Dream Land's platform tops are brighter
than the game's, so the cast shadow on them is paler.

## 2026-11-28 pass (PB-GFX-MARIO): Mario's materials, the game's three fighter programs, where the remaining error sits

Research pass, no renderer change (one new app option, `--seed N`). Claims ult.shader.fighter-pbs, ult.gfx.battlefield-bloom-lift.

**Per material: the game's program** (Eden draw log of Mario / Kirby, Battlefield and Final Destination, frame 830; `tools/gfxref/fightermats.py` joins the
log's draws with our `SM_ULT_MATLOG` / `SM_ULT_TEXHASH` lines by index count and texture hash and prints each draw's fragment hash, textures and constant buffers):

| material (our mesh / material) | game program | textures | constants (c9) |
|---|---|---|---|
| body, overalls, gloves, shoes, buttons (`c00bodyShape`, def_mario_001, 12372 idx) and the cap (`Mario_Hathead`, same material, 1488) | `0139f32c` metal / roughness | col, NOR, PRM (def_mario_001: 1024x512, 2048x1024, 1024x512), cube, shadow map | CV14 1, CF8 0.4, rim 1; flags specular / cube / PRM.a all on |
| hair (`Mario_Hair`, alp_mario_001, 3219) | `0139f32c` | alp_mario_001 | CV14 0.5, CF8 0.7 |
| moustache and brows (`Mario_FaceN` alp_mario_002, 906) | `0139f32c` | alp_mario_002 | CV14 1, CF8 0.7 |
| face and neck skin (skin_mario_001: 2106 / 168 / mouth variants) | `5f7f39fe` skin | skin_mario_001 (1024) | CV30 (0.5, 1.5), CV11 (0.25, 0.033, 0), CF8 0.7 |
| eyes (`EyeL` / `EyeR`, 123) | `91990b36` | eye_mario_w_col, eye_mario_b_col (iris), PRM, NOR | CV30 (0.4, 1.5), CV11 (1, 0.6, 0.3) |

The buttons are not a separate material: gold and white live in def_mario_001's atlas with PRM.r (metal) high; the cap emblem is the cap's texels. The
FLUDD (pump) and cape (mantle) are separate models. A second draw of the cap (`b40bc0f0`, blended, no depth write) is not part of the lit model.
The formula of all three (the two lit ones transcribed in numpy) is `tools/gfxref/gamefrag.py` and the claim; the standard program is the skin
program without the scattering (M = metal instead), with the same cube mix, direct specular and rim. Things our shader (`pixel_light`) does differently:
the ambient and the rim colour are taken from the normal-mapped normal (the game's vertex shader uses the vertex normal); the direct specular carries
no AO and no occlusion factor (NOR.a x clamp(1 + 1.3 Ngeom.R)^2); the skin's wrap uses the pixel normal where the game uses the interpolated vertex
N.L; the albedo is multiplied in 2.2-encoded space (the game decodes sRGB exactly: about 0.04 in the dark channels of saturated cloth). The direct
specular is negligible on Mario (switching it off moves no class by 0.001); cube and rim each carry 0.03-0.05 on the cloth.

**Measured** (`fighter_mats_cmp.py`, `fighter_mats_avg.py`: our Mario at world tick 186, seeds 1-4, the game's frame at trace tick 400; the game's wait
variant is random like ours, so the comparison is by colour class over the silhouette, eroded 3: red cloth, blue cloth, white gloves, skin, dark
(shoes, hair); ours minus the game's, OKLab dL and mean sRGB):

| class | Battlefield dL (dRGB) | Final Destination dL (dRGB) |
|---|---|---|
| red (cap, shirt) | -0.010 (-7 +1 +1) | -0.006 (+4 -7 -10) |
| blue (overalls) | -0.021 (-4 -7 -5) | -0.015 (-6 -4 -2) |
| white (gloves) | +0.037 (+5 +14 +22) | -0.014 (-4 -5 -5) |
| skin | +0.022 (+5 +8 +9) | +0.022 (+11 +5 +2) |
| dark | +0.028 | +0.047 |
| whole fighter | +0.008 | +0.016 |

Findings: (1) on Final Destination the base shading is within 0.02 L everywhere except the dark class (+0.047) and skin (+0.022); the bloom does not
touch the fighters there. (2) On Battlefield the same fighters are 0.047 L too dark in red / blue with the bloom off and come out right (whole +0.008)
only because our bloom lifts every fighter class by +0.04 (claim ult.gfx.battlefield-bloom-lift). Battlefield's missing SH constant (the divergence
ult.gfx.fighter-sh-z) is the same 0.05: with it applied and the bloom off Mario matches (|dL| < 0.01 in red, white, dark), with the bloom on the whole
fighter is +0.044. So the "our Battlefield fighters are already too bright" that kept the constant out is the bloom, not the light. Not fixed: the bloom
is the backdrop's calibration. (3) The gloves clip in ours with the bloom (73% of white pixels have a channel at 250+, the game's 25%); with it off they do not. (4) The game's
contrast on red / blue is wider (p5 0.473 / 0.401, p95 0.755 / 0.710 against ours 0.503 / 0.424, 0.693 / 0.617): shadows darker and lights brighter than
ours; the self-shadow and the vertex-normal ambient are the candidates, not isolated. (5) Run through the game's formula with our own pixels' inputs
(normal, albedo, PRM, shadow, cube from an AOV capture, `aov_capture.patch`) the cloth agrees with our render to 0.01 encoded: our shader is the game's
program there; the constants differ (the game's SH set for Mario on Battlefield: constant 1.226 / 1.113 / 1.168, z 0.118 / 0.059 / 0.039, y -0.57, ours
1.093 / 1.055 / 1.104, z 0.00-0.02, y -0.72). The skin renders 0.1 darker in G / B than the formula with the same inputs and constants (ours 0.567 /
0.477, formula 0.676 / 0.587, pre-grade), so our skin structure is under the game's; it matches the game's frame only because the bloom lifts it: a
correct skin plus a correct bloom is the pair to fix together. Open: skin structure, the eyes' program, the bloom on fighters, the dark class on FD.

**Method for the next fighter** (all scratch on the cache drive; tools in `tools/gfxref/`): (a) game frames: a script `fighters X kirby / stage S / A taps`,
`run_probe.py --headless --gpu --shot-at 400,... --shot-dir D` (shots land 6-60 ticks after the asked tick: the trace line is printed), draw log with
`EDEN_DRAWLOG_EVERY=2 EDEN_DRAWLOG_DETAIL=2 EDEN_DRAWLOG_CAM=1`, then a second boot with `EDEN_DRAWLOG_FS=<the fighter's fragment hashes>` for the
constant buffers (the hashes: the draws that bind the fighter's textures, named by `SM_ULT_TEXHASH=1`); the camera is `camline.py` of the log's CAM
(Battlefield / FD at rest = cams.txt). (b) `fightermats.py LOG OURS.err --frame F --prefix <fighter>` for the program table. (c) Ours: `--seed N`
(new: the wait variant repeats) with `SM_SHOT_WORLD=1 --shot-at T`, `SM_MATCH_CAMERA` from cams.txt, one render set per seed: `full` (bloom on), `full0` (`SM_BLOOM=0`),
`only` (`SM_FIGHTERS_ONLY=1 SM_BLOOM=0`), and `no_<material>` (`SM_ULT_VISOFF=<material or mesh name>`, `SM_BLOOM=0`) whose difference with `full0` is each
material's mask; materials of the fighter go in `MATS` of `fighter_mats_cmp.py`. (d) `fighter_mats_avg.py GAME.png 'DIR_s*' T` averages the
class table over seeds (`CMP_NOBLOOM=1` reads `full0`). (e) For attribution: apply `aov_capture.patch` (GL path only, `SM_GFX=gl SM_AOV=10..15`
renders normal / vertex normal / albedo / PRM / shadow / cube as colours) and run `fighter_oracle.py` (Mario on Battlefield's constants are in it). Lessons:
two runs of one tick give different wait poses unless `--seed` is set; a mask from a fighters-only frame must be rendered with the bloom off (the halo
doubles the silhouette); the game's frame has no ids, so the comparison is by class means, not pixels.

## 2026-11-28 pass (PB-GFX-FIGHTER2): Fox's and Pikachu's materials, the fighter programs' flags, the look's ambient gain

Claims ult.shader.fighter-flags, ult.shader.fighter-emission, ult.shader.fighter-programs, ult.gfx.look-ambient-gain. The method of PB-GFX-MARIO applied to the
two fighters (Final Destination and Battlefield, the game's frame at trace tick 400, ours at world tick 186, `--seed 1`; with this seed Pikachu's wait
pose equals the game's pixel for pixel, Fox's does not).

**Per material: the game's program** (draw log of frame 830 with `EDEN_DRAWLOG_FS`; `fightermats.py` joined by index count and texture hashes; the program
follows from the material's shader label, `matl_roster.py`). All eight programs are one lighting program (`gamefrag.py`) with a variant; the diff of the
decoded GLSL against 0139f32c shows the variant.

| material (mesh / material) | label | program | variant | c9 flags (Boolean 1 / 3 / 4) |
|---|---|---|---|---|
| Fox cloth, gloves, boots (`ShaderfxShader2`, def_fox_001, 17415 idx) and fur body (`body`, body_fox_001, 2862) | `0100000008008269_opaque` | `0139f32c` | the metal / roughness program (Mario's) | 0 / 1 / 1 |
| Fox head fur, brows, mouths, `body_alp` (head_fox_001, 1290 / 960 / 2238 ...) | `0100000008048269_opaque` | `50d1f87e` | the same with `demote` below alpha 0.5 | 0 / 1 / 1 |
| Fox alpha cards (`sfx_fox_alp_001`) | `0100000008018269_sort` | `1c995c87` | the blended variant (instruction order only) | 0 / 1 / 1 |
| Fox metal parts (`ShaderfxShader3`, metal_fox_001, 8082 idx; the blaster) | `010000000a008269_opaque` | `f718e96a` | an emission texture x c9[4..6] x c11[90], added to the diffuse | 0 / 1 / 1 |
| Fox scouter | `010000080a018269_sort` | `69822323` | emission, blended | 0 / 1 / 1 |
| Fox eyes (`EyeL` / `EyeR`) | `010002000800824f_opaque` | `91990b36` | scattering (CustomVector30 / 11) and an iris layer | 1 / 0 / 1 |
| Pikachu body, mouth (skin_pikachu_001, 20466 / 3570) | `011000000800826b` / `010000000800826b` | `5f7f39fe` | the skin program (Mario's face) | 1 / 1 / 1 |
| Pikachu eyes (`EyeL` ..., pikachu_facial_01) | `010000000804826b_opaque` | `cf53a00b` | the skin program with the alpha test | 1 / 1 / 1 |

Pikachu has no fur and no emission: his cheeks are texels of skin_pikachu_001_col lit by the skin program (their colour agrees with the game's to a few
percent in the zoomed pair); the fur cards of Fox are the alpha-cut and blended variants of the same program. Fox's emissive parts are the metal_ materials
(the collar ring and the holster lamp, metal_fox_001_emi; the blaster's own emi texture is not drawn while holstered).

**Cause 1: the material booleans are flags of the program, ours ignored them.** The program's material buffer carries three words that are the material's
CustomBoolean1 / 3 / 4 (Fox 1:0 3:1 4:1, the draw log's words 19 / 18 / 17 = 0 / 1 / 1; his eyes 1:1 3:0 4:1, words 27 / 26 / 25 = 1 / 0 / 1; the
f718e96a variant 23 / 22 / 21): Boolean1 off makes F0 the constant 0.2 x 0.1699 instead of 0.2 x PRM.a, Boolean3 off removes the reflection cube, Boolean4
off the direct specular. Ours took PRM.a everywhere, and Fox's cloth and body fur have PRM.a = 1.000 on every pixel (the texture's unused alpha: AOV capture), so they carried F0
0.2 against 0.034: a grey haze of the cube over the saturated green trousers and the white jacket. Fixed in `material_draw` (flags in `RmDraw.sss2[2]`, fighter models only) and the fighter colour
of `mesh_gl.c`. Roster: Boolean1 = 0 on 544 of 1431 body-model materials in 82 of 91 fighters, Boolean3 = 0 on 359 in 68, Boolean4 = 0 on 303 in 67; by label
`SFX_PBS_0100000008008269_opaque` 166 materials in 61 fighters (44 with Boolean1 off), skin `...0800826b` 124 in 61 (31), eyes `...02000800824f` 62 in 25
(20), `...8018269_sort` 59 in 38, `...8048269` 54 in 28, `...0a008269` 41 in 17. The Mii fighters have no such model here and are not counted.

Measured (`fighter_pixels.py`, Final Destination, seed 1, the look's ambient gain removed, OKLab L ours - game over the material's pixels, eroded 3; Fox's
pose differs from the game's, so a material's pixels are partly other materials' there and the whole fighter is the safer number):

| | before | after |
|---|---|---|
| Fox whole fighter, FD seed 1 (dRGB) | +0.037 (+9 +12 +11) | +0.013 (+2 +6 +1); +0.011 with the metal diffuse of cause 3 |
| Fox whole fighter, FD seed 2 | +0.046 | +0.026 |
| cloth (`ShaderfxShader2`), seed 1 / 2 | +0.035 / +0.038 | +0.001 / +0.008 |
| fur body | +0.061 | +0.021 |
| metal (`ShaderfxShader3`) | +0.032 | +0.023 |
| Fox whole fighter, Battlefield seed 1 (dRGB) | +0.033 (+11 +9 +14) | -0.018 (-5 -6 -7) |
| Pikachu (no flag is off) | unchanged | unchanged |

Frame pairs (game | ours before | ours after are in the scratch `out/`): the left is the game's Fox, then ours without and with the flags
(`$SM_CACHE_DIR/pb_gfx_fighter2/o/fox_before.png`, `fox_after.png`, 2x, tick 400 / world 186).

**Cause 2: the app's look.** `data/css/look.toml` [game.ultimate] ambient = 1.121 multiplies the fighters' probe set in the match, so the app's fighters
are about +0.03 L above the game's formula: our SH constant 0.718 / 1.121 = 0.640 against the game's 0.639 (Pikachu, FD). Every comparison against a
game frame has to use `--look EMPTY.toml` (`ours.sh` does); the PB-GFX-MARIO figures were taken with the gain (its Final Destination "skin +0.022, dark
+0.047" are partly this). The gain is the user's setting and was not changed. With it removed Pikachu's skin is within the game's: dRGB (+4 +4 -1), L +0.012
(with the gain (+12 +11 +2), +0.035), MAE 12.4 over 19.7k body pixels against the game's frame (pose-aligned), contrast: ours p5 / p95 of L 0.57 / 0.85,
the game's 0.46 / 0.88. That narrower contrast (the game's darks are darker, its highs brighter) is the same finding as Mario's (item 4 there) and is not
explained: the game's formula on our inputs with the game's constants (`fighter_oracle2.py`) does not show it either (the formula's own range is wider
than both frames' and its corr with the game's frame is 0.81, with ours 0.91; the residual is the pose offset of the cheek and the ear tips).

**Cause 3 (smaller): the metal's diffuse.** The program's diffuse is albedo x (1 - M) x (...); ours kept 10% of it for a pure metal (`1 - 0.9 M`). Now `1 - M`
on the fighters: Fox's fur and metal -0.003, whole -0.002 L. **The fighters' emission scale** (claim ult.shader.fighter-emission): ours used the stages'
2.1 (linear) for every emission layer, the game's fighter buffers hold c11[90] = 1 on both stages; changed to 1 on fighter models (100 materials in 27
fighters have an emission label). Fox's collar ring is still too bright and too green: mean sRGB of its blue pixels ours (118, 214, 247), the game's (88,
147, 236) (before (133, 220, 246)).

**Where the error still sits** (Final Destination, seed 1): Fox's collar emission (above); the albedo is still multiplied in 2.2-encoded space (the program
decodes sRGB exactly: up to +0.04 in the dark channel of saturated texels such as Pikachu's cheek and Fox's fur; not changed, the emission shares the
stage); Fox's own pose (the game's wait variant is random and our `--seed` run does not reproduce it: his per-material numbers carry the pose), so
Fox's remaining +0.02 on fur may be pose. Battlefield's fighters are 0.02 dark for Pikachu and Fox alike: the same missing stage constant as before
(divergence ult.gfx.fighter-sh-z). The eyes are 70-180 pixel masks (Pikachu's: ours 0.1 darker than the game's at one pixel offset); not judged.

**Method, what changed for the next fighter.** (1) `tools/gfxref/fighter_pixels.py` compares per material pixel for pixel when the pose matches
(`--seed N` finds a seed whose wait pose equals the game's: try a few and look at the `only` silhouette against the game's), `--masks DIR` reuses one set's
masks for a render with a changed shader (masks must be from the same binary as the `full0` they are subtracted from: a changed build with old `no_*` renders
gave nonsense masks twice here). (2) `matl_roster.py` lists the roster's materials by shader label and booleans: the label names the program and its
flags, so a fix is counted before it is made. (3) `fighter_oracle2.py` is the oracle for any fighter (constants read from the draw log, the skin variant,
`--off`, `--dump`); `aov_capture.patch` now keeps PRM.r for the skin (its g_metal is zeroed there; Mario's oracle fed 0 and its "skin 0.1 darker than the
formula" was partly that) and applies with `patch -p1` to a copy of the tree (a second build directory: `rsync` the worktree, patch, build) so the real tree stays clean.
(4) Read a program's c9 words against the material's booleans and vectors before anything else (cheapest finding here); (5) always render ours with an
empty `--look`; (6) two instances of the app at once fail silently (render sets must run one after the other); (7) the guard against heredocs with
python in this setup: write scripts with the file tool. Scratch (draw logs, frames, roster extracts): `$SM_CACHE_DIR/pb_gfx_fighter2/`.

## 2026-12-02 pass (PB-RENDER-U): the whole Battlefield frame by region, the frame's passes, the emission constant's range

Claims ult.stage.emission-const-range, ult.post.frame-passes, ult.stage.bf-flag-light. One renderer fix (the emission constant's range); the rest is
the measured list below and its to-do. New tool: `tools/gfxref/frame_regions.py`.

**Method.** `tools/sidebyside.py`'s machinery (the game's frame of a trace tick from Eden headless, ours from the suite's world feed under the game's
camera) on `sp_trail_thun_bf` (Sora and Fox on Battlefield: idle at 300, Fire at 352 / 364, Thunder at 505 / 520 / 535), ours rendered several ways
from one feed: the app's frame, without effects, without effects and bloom, fighters only, and with set groups left out (`SM_ULT_SKIPSETS`). The
differences of those renders are the masks, so every pixel belongs to one region: effects, fighters, ring (the near sets; split again by set), land
(bg_ground / falls / far_skycity), sky. `frame_regions.py DIR TICKS` prints, per region, CIELAB dE76 of the 3 px blurred frames, signed dL / da / db
(ours - game), L percentiles, the share of clipped pixels and the edge energy ratio (mean Sobel of L, ours / game). Always with an empty `--look`.
The game's HUD boxes are left out. Two runs of one build agree exactly on an idle tick; ticks with effects move the six-tick mean by up to 0.6
(particles), so before / after pairs are quoted per tick or from one session.

**Measured, release (six ticks; weight = share x dE / 100).**

| region | share | dE76 | dL | da | db | L 5 / 50 / 95 game | ours | clipped % game / ours | edges ours / game | weight |
|---|---|---|---|---|---|---|---|---|---|---|
| whole frame | 90.3 | 9.60 | +1.9 | -0.5 | +1.5 | 32 / 78 / 99 | 36 / 81 / 100 | 42 / 47 | 0.94 | 8.67 |
| ring (all near sets) | 28.5 | 14.06 | +3.6 | -0.3 | +1.5 | 21 / 63 / 96 | 26 / 64 / 100 | 17 / 23 | 0.85 | 4.01 |
| - floor (ring_nocastshadow_set) | 18.0 | 11.04 | +4.3 | -0.6 | -1.5 | 29 / 68 / 97 | 34 / 70 / 100 | 18 / 28 | 0.82 | 1.99 |
| - platforms (floating_plate_set) | 9.7 | 21.50 | +4.5 | -1.6 | +11.3 | 13 / 47 / 94 | 21 / 51 / 97 | 14 / 13 | 0.81 | 2.08 |
| - plants | 6.4 | 11.28 | +2.1 | +3.2 | -1.8 | 21 / 47 / 91 | 21 / 47 / 96 | 5 / 9 | 1.08 | 0.72 |
| - pool and gate (ring_effects) | 4.6 | 12.60 | +1.7 | +3.3 | -2.9 | 35 / 73 / 90 | 53 / 71 / 87 | 23 / 20 | 0.58 | 0.58 |
| land | 22.1 | 8.30 | +1.1 | -0.4 | +4.4 | 38 / 64 / 84 | 40 / 62 / 94 | 7 / 9 | 1.18 | 1.83 |
| sky | 30.5 | 4.26 | +0.2 | -0.7 | -0.5 | 79 / 93 / 100 | 81 / 93 / 99 | 94 / 100 | 0.74 | 1.30 |
| effects (ours' effect pixels) | 6.8 | 16.76 | +5.0 | +0.6 | +0.1 | 35 / 73 / 98 | 40 / 77 / 100 | 29 / 38 | 0.94 | 1.14 |
| fighters | 2.5 | 9.46 | -1.5 | -0.8 | -1.2 | 25 / 54 / 87 | 26 / 53 / 85 | 5 / 4 | 0.91 | 0.23 |

(The set masks overlap where leaving a set out changes another's pixels, so the ring's parts add to more than the ring. The flag alone, the pixels
only its set changes, 12 k pixels at tick 300: mean linear colour ours (0.24, 0.08, 0.04), the game's (0.82, 0.36, 0.26).)

**Ranked differences, with cause and payoff.**

1. *The bloom is a veil, the game's is not* (floor, platforms, land: about half of the frame's weight). Ours reaches the game's mean level with a
   bright pass at 0.7 over everything and the sky's glow at a tenth (claims ult.post.bloom, sky-no-bloom); the game's pass is 0.925 x 3 with the weights
   (0.32, 0.10, 0.20, 0.25), read again from this frame (claim ult.post.frame-passes, with the frame's pass order). The result in ours: the floor's
   sunlit stone loses its texture (28 % clipped against 18, edges 0.82), halos round the orange platform lines, the far sea's highlights lifted (land L95
   94 against 84), darks lifted (ring L5 26 against 21). The game's threshold alone does not fix it: whole-frame dE 9.60 -> 10.38 (sky share 0.1),
   12.15 (sky in full: the sky region 4.3 -> 12.4, blown out), 10.95 (dome gain 1.04 as a linear factor, 1.018 encoded, sky in full). So the level
   before the bloom is wrong first: the dome is above what the game's can be (at gain 6 a dome at 1.04 x a texel near 1 would bloom white in the
   game too; ours multiplies 1.04 in encoded space = 1.09 linear, plus a fitted tint), and the lit materials below are under it (item 3).
   Payoff: the largest (crisp floor and platforms, no halos); needs the dome's level and the three draws into the bloom target (944a46c8) decoded.
2. *The platforms' light lines* (platforms db +11.3): the blue lines were cyan and a third as bright. Cause: the emission constant's range. **Fixed**
   (below). The orange lines still glow wider than the game's; same formula on both sides, so the suspects are the bloom (item 1) and the line
   texture's scroll (CustomVector6 x the scene clock in the vertex shader).
3. *The flag* (dL -19 over its pixels, 3.4-5.9x dark in linear light): the game lights that set with a second light four times LightStg0, from
   straight above (claim ult.stage.bf-flag-light); ours has only the stand-in. Payoff: small area, very visible. Needs the light set's other nodes
   and the rule that picks one per set. The same gap may be behind the plants once the veil is gone (-3 dL at the game's threshold).
4. *The floor's level is right, its picture is not*: the floor program (fragment 32186d62 / 95488c4f) is texture x CV3 x the fighters' shadow
   clamp(P^4 + 0.5) x colorSet1 x2 x T + fog, and ours draws 2.1 x the vertex colour x the texture = 1.05 x the texture for the grey 0.502: the same
   number. What differs is item 1 on top of it. (With `SM_BLOOM=0` the scene is drawn LDR and every stage clamps at 1 before the vertex colour: the
   floor then stops at 0.73 encoded and turns grey. A bloom-off frame is not our scene before the bloom; it misled this pass for a while.)
5. *The far landscape is sharper than the game's* (edges 1.18-1.28, db +4.4: yellower) and *the sky softer* (0.74): the game copies the scene to
   960 x 540 between its two groups of scene draws (f8a613bf): a depth-of-field or haze source that ours has no pass for; the sky's softness is our
   veil and the dome texture's filtering. Payoff: medium, subtle; needs that pass decoded.
6. *Effects are brighter and wider* (dL +5.0, 38 % clipped against 29): Thunder's burst is a white bloom in ours and a sharp yellow star in the game.
   The game draws its effects after the tone map (123 draws on the sRGB target, the HUD among them), so they take no bloom there; ours adds them after
   the composite too, so this is the effects' own sizes and gains (the effects rounds' domain), not the post.
7. *The sun* is a small disc with a glare toward the frame's left edge in the game and a large soft disc in ours (bg_solar_eclipse_set through our
   bloom); probably the three draws into the bloom target (item 1). *The fighters' cast shadow* on the platforms is darker and harder in ours (the
   floor term is P^4 + 0.5 in the game; the platforms are baked materials whose shadow term was not read here). *The pool* has half the game's edge
   energy (0.58). *Fighters*: -1.5 dL, the same residual as PB-GFX-FIGHTER2 (Battlefield's SH constant).

**Fixed: the emission constant's range** (claim ult.stage.emission-const-range). The stage program multiplies encoded colour by an 8-bit constant and
a stage scale; the importer used one doubling, so a CustomVector3 channel above 2 (encoded, with the scene scale) stopped at 2. Battlefield's blue
platform lines are CV3 (0, 6.846, 15): green and blue both clipped, cyan instead of blue and about a third of the brightness. Now x4 above 2 and a
second constant stage (x2 / x4) above 4; an animated CV3 keeps the first stage's range. `SM_ULT_EMIRANGE=0` is the old behaviour.

| | before | after |
|---|---|---|
| platforms, six ticks: db / dE76 | +11.1 / 22.7 | +5.8 / 20.8 |
| ring, six ticks: dE76 | 15.26 | 14.84 |
| whole frame outside the HUD, tick 300 / 520: dE76 | 8.73 / 9.87 | 8.49 / 9.68 |
| Final Destination (sp_pikachu_ground 358 / 778): dE76, pixels changed | 10.80 / 14.46 | 10.80 / 14.46, 0.1 / 0.2 % |
| Dream Land, Fountain of Dreams (ours' own camera): pixels changed | | none |

Strips (game | ours | difference; scratch): `/tmp/smashengine/render_ultimate/strip_bf_before.png`, `strip_bf_after.png`,
`strip_bf_platform_before.png`, `strip_bf_platform_after.png`, `strip_fd_after.png`.

**To do, in order of payoff.** (1) The dome's level before the bloom and the three draws into the bloom target, then Battlefield's threshold from its
file (0.925) with the sky glowing in full: the veil goes. (2) The light set's other stage lights and their per-set choice (the flag, then the lit
plants). (3) The 960 x 540 scene copy and what reads it (the far haze / depth of field). (4) The orange lines' scroll and width. (5) The shadow term
of the baked platform program. (6) Effects' gains against the game's frames, per effect (Thunder first). (7) Small Battlefield and the other stages
whose emission constants exceed 2: check each strip once, since their fits were made with the clipped constant.

**Method notes.** The draw log with `EDEN_DRAWLOG_DETAIL=1` and the post programs' hashes in `EDEN_DRAWLOG_FS` gives a frame's whole pass list and
constants in one 70 s boot; a per-draw table of c11[52..58] over all the stage programs finds a set lit by another light at once. A render with
`SM_BLOOM=0` is LDR (stage clamps on): use it for masks only, and render both sides of a `SM_ULT_SKIPSETS` mask that way.

## 2026-12-02 pass (PB-U-BLOOM): the game's glare, the stage's own glare_param

Claims ult.post.bloom-chain, ult.post.glare-param, ult.post.glare-target-draws (new); ult.post.bloom, ult.post.stage-bloom,
ult.post.stage-threshold-day, ult.post.fd-glare superseded; ult.post.sky-no-bloom updated.

**What the game's glare does** (the seven post fragments of a Battlefield frame, read from the cache's spirv-cross dumps; draw log of
`sp_trail_thun_bf` at tick 300). The scene target holds s, half the linear colour (UNORM, so D = 2 s is at most 2).

1. Bright pass 1b4de458, 480 x 270, B10G11R11F: one bilinear tap of the 1920 x 1080 scene per texel; s / max(s, 0.001) x max(max(s) - 0.5 base, 0)
   x rate x 2 (+ offset where above 0.001). With D: D / max(D) x max(max(D) - 0.925, 0) x 3, in s units.
2. Four reductions (7e490da1, 4518fb93, 275dbbbe, 6f4649f6) to 240 x 135, 120 x 67, 60 x 33, 30 x 16: each a 3 x 3 tent (1 2 1)^2 / 16 of bilinear
   taps one destination texel apart, from the level before.
3. Combine d3733d3a at 480 x 270, RGBA8: the four levels sampled bilinear, weighted (0.32, 0.10, 0.20, 0.25), **clamped to [0, 1] and raised
   to 2.2**.
4. 0b57b170 copies it to 960 x 540; three alpha-blended draws of fragment 944a46c8 go into that target (instanced particles of a 96 x 64 texture,
   depth-tested at half size: a low-resolution particle pass, not a sky or sun glare; claim ult.post.glare-target-draws).
5. 4ef42df3 adds it to the scene (one / source alpha); then the tone map grades. So the glare adds 2 x min(sum, 1)^2.2 in linear light.

base and rate are the stage's `render/render_param.prc` glare_param (0.925 / 3 on 19 of the 21 stages read; Pokemon Stadium 2 0.97 / 2,
Unova 0.4 / 2.5), the weights its effect_glare_ratio0..3 (the same everywhere). The power is the whole story of "the veil": a broad surface at
D = 1 gets 2 x (0.87 x 0.225)^2.2 = 0.06 from the game's glare, about 1.6 from our former linear add at threshold 0.7 and gain 6. Every
per-stage fit since (the 0.7 default, 1.3 for the daytime stages, none for Dream Land and Norfair, the sky's glow at a tenth) was
compensating for the missing power.

**What changed in ours** (engine/frontend/app/postfx.c, both backends): the chain above in the game's units over our display-referred scene
(D = c^2.2, the grading already applied): quarter-size one-tap bright pass, the tent reductions at 1/8 .. 1/64 of the frame, the weighted sum
clamped and raised to 2.2, added x 2. Each stage's base_ / rate_ are read at import (UltStageLight.glare); the fitted per-stage thresholds and
strengths are gone. The sky dome glows in full ($SM_ULT_SKYBLOOM default 0.1 -> 1). The dome's gain stays 1.04 encoded and its fitted tint stays:
both measured best with the new glare (below).

**Battlefield, six ticks of sp_trail_thun_bf** (`frame_regions.py`, release masks, empty look; dE76 / dL ours - game / clipped % game / ours /
edges ours / game).

| region | share | release | this pass |
|---|---|---|---|
| whole frame | 90.3 | 10.03 / +2.2 / 42 / 47 / 0.93 | **8.48** / -2.8 / 42 / 39 / 1.21 |
| sky | 30.5 | 4.38 / -0.0 / 95 / 99 / 0.82 | **2.94** / -0.1 / 95 / 94 / 0.78 |
| land | 22.1 | 9.00 / +1.3 / 7 / 10 / 1.20 | **8.48** / -2.8 / 7 / 3 / 1.31 |
| ring (near sets) | 28.5 | 14.84 / +4.3 / 17 / 24 / 0.85 | **12.15** / -6.0 / 17 / 11 / 1.21 |
| - floor | 18.0 | 12.37 / +4.7 / 18 / 29 / 0.81 | **9.72** / -4.9 / 18 / 12 / 1.21 |
| - platforms | 9.7 | 20.82 / +6.3 / 14 / 16 / 0.81 | **17.14** / -8.2 / 14 / 9 / 1.14 |
| - plants | 6.4 | 12.72 / +2.2 | **11.09** / -5.1 |
| - pool and gate | 4.6 | 13.98 / +1.8 | 14.99 / -5.2 |
| - flag | 4.2 | 29.46 / -18.4 | 31.26 / -24.1 |
| fighters | 2.5 | 8.81 / -1.2 | 9.14 / -3.6 |
| effects (ours' pixels) | 6.8 | 17.09 / +5.2 | **16.02** / -4.2 |

Trials on the same feed (whole frame / sky): the game's glare with the sky at a tenth 11.38 / 10.89; dome gain 1.018 encoded (1.04 linear) 9.77 /
6.54; without the dome tint 9.21 / 5.05; stage scale $SM_ULT_EMIG 2.4 8.39 (floor clipped 21 %), 2.8 8.90 (floor clipped 32 %).

**Other stages** (whole frame outside the HUD, one tick; the stage-look scenarios use the game's camera but their fighters and clocks drift, so
read the change, not the level; Dream Land's and Fountain's frames do not line up with ours at all).

| stage (scenario) | glare_param | before: dE / dL | after: dE / dL | note |
|---|---|---|---|---|
| Final Destination (sp_pikachu_ground 358) | 0.925 / 3 | 10.80 / +3.4 | 10.04 / +1.8 | was 0.925 at gain 6 linear |
| Final Destination (sp_pikachu_ground 778) | 0.925 / 3 | 14.46 / +2.6 | 14.55 / +0.8 | |
| Green Greens (stage_look_greens) | 0.925 / 3 | 18.67 / -1.4 | 18.71 / -1.6 | was 1.3 |
| Saffron City (stage_look_saffron) | 0.925 / 3 | 4.90 / -1.6 | 4.66 / -1.2 | was 1.3 |
| Peach's Castle 64 (stage_look_castle64) | 0.925 / 3 | 19.70 / -1.1 | 19.64 / -1.3 | was 1.3 |
| Smashville (stage_look_sv) | 0.925 / 3 | 20.98 / +4.6 | 20.63 / +3.6 | |
| Town and City (stage_look_town) | 0.925 / 3 | 11.31 / -3.7 | 11.16 / -4.0 | |
| Pokemon Stadium (stage_look_ps1) | 0.925 / 3 | 13.57 / +2.6 | 13.72 / -1.7 | |
| Pokemon Stadium 2 (stage_look_ps2) | 0.97 / 2 | 15.61 / -5.9 | 16.13 / -9.3 | its lamps glow in the game, not in ours |
| Fountain of Dreams (stage_look_fountain) | 0.925 / 3 | 47.69 / +14.5 | 45.50 / +11.0 | frames misaligned |
| Dream Land (stage_look_dl) | 0.925 / 3 | 48.84 / +5.2 | 48.85 / +5.2 | was no bloom; frames misaligned |

Norfair and Unova have no scenario: rendered on Green Greens' feed with the stage swapped (no game frame of that camera); Norfair's lava now
glows onto the platforms' undersides as in the round-14 reference frame without washing out, Unova (threshold 0.4) shows no blow-out.
Final Destination's omega forms and the Battlefield forms read the render_param.prc of their own stage folder; not rendered in this pass.

Strips (game | ours | |difference| x 3; scratch): `/tmp/smashengine/u_bloom/strip_bf_300_{before,after}.jpg`, `strip_bf_520_*`,
`strip_fd_358_*`, `strip_fd_778_*`, `strip_<stage>_{before,after}.jpg` for greens, saffron, castle64, sv, town, ps1, ps2, dl, fountain.

**What is left, in order.** (1) The near stage is darker and harder than the game's before the glare (ring dL -6, edges 1.21; L5 12 against 21):
the veil had stood in for it. A plain gain does not fix it (the floor clips first), so the darks and the softness are the question: the 960 x 540
scene copy between the two groups of scene draws (to-do 3 of the previous pass) and the stage lights' ambient. (2) Pokemon Stadium 2's lamps
(and other light cards) are below the game's level before the glare, so they do not glow. (3) The fighters read 3.6 L dark: their gains were fitted
under the veil (PB-GFX-FIGHTER2); refit with the glare. (4) The flag's own light (claim ult.stage.bf-flag-light). (5) The low-resolution particle
pass (944a46c8). (6) Ours grades before the glare; the game grades after (a small hue difference on graded stages).
