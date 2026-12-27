# Final Destination: the game's draw calls against ours, over time (PB-GFX-FD, 2026-11-15)

The owner's playtest: "our Ultimate Final Destination is still missing a lot of effects, or the effects aren't drawing properly". This is a
call-level comparison (a RenderDoc-style frame list per side, over 24 s of match time), not a screenshot comparison. Graphics only; fighters out of scope.

## How it was captured (reusable for any stage)

- **Game**: `run_probe.py --headless --gpu` (new): the offscreen Qt Eden with the Vulkan renderer on a `VK_EXT_headless_surface` (probes build,
  `EDEN_HEADLESS_VK=1`; no window can exist, the window watcher saw none). The draw log (probes/switch/NOTES.md "Draw log", patch
  `probes/switch/eden-drawlog.patch`) now takes a stride, a frame span and a detail stride: every 2nd frame from frame 500 to 2100 (match ticks 75-1539,
  733 frames), every 30th with the full state (targets and formats, depth func, cull, colour mask, blend, each bound texture's size / format /
  content hash, constant-buffer sizes) and the game's scene clock once a frame (frame - 60 x clock = 425: the tick of every frame, no fit). Pikachu /
  Cloud idle, items off (`fighters pikachu cloud / stage end`), 1500 ticks, 42 s, 32 MB of log.
- **Ours**: the app's new draw log (`SM_DRAWLOG=<file>`, `engine/render/drawlog.h`: a `P` line per render pass, a `D` line per draw with kind,
  vertex count, GfxState, textures, label) armed every N ticks of a `--screenshot` run (`SM_DRAWLOG_EVERY` / `_FROM` / `_TO`, PNGs at chosen ticks with
  `SM_DRAWLOG_SHOTS` / `_SHOT_TICKS`): every 2nd tick 150-1500, the same camera (tools/gfxref/cams.txt `pikachu_cloud_end`), 22 s.
- **Names**: `SM_ULT_TEXHASH=1` makes the importer print the same FNV-1a hash of every texture's first 256 bytes, for the stage's .nutexb and every
  texture of the effect packages (BNTX in the .eff), so the game's bound textures are named by their files (87 of the 151 distinct textures the game
  binds on FD; the rest are render targets, the HUD's and the light probes'). `SM_ULT_MATLOG=` gives our material per index count.
- **Diff**: `tools/gfxref/fddiff.py --game G --ours O --matlog M [--frame T] [--summary DIR]`: draws classed per side (depth prepass, shadow, main,
  half-resolution, post, HUD), game draws keyed by (class, fragment shader, index count) and counted per frame, paired with ours by tick through the
  scene clock; tables of the passes, every game key over time with our presence at the paired ticks, keys that come and go (tick runs), our extra draws,
  state differences (blend class, depth test / write), effects per frame, full frame listings, and per-frame JSON summaries.
  Captures, logs and reports stay on the cache drive (`$SM_CACHE_DIR/pbgfx/`): they describe game data.

## The frame, pass by pass (game frame 1200 = tick 775; the structure is the same in all 733 frames)

| # | game pass | draws | ours |
|---|---|---|---|
| 1 | depth prepass, 1920x1080 D24S8, no fragment shader: the fighters and the near stage meshes | 21 | none (no prepass; same picture) |
| 2 | 512x512, one full-screen triangle reading a 1024x1024 texture (the shadow term's filter; no shadow-caster draws on FD in any logged frame) | 1 | a 1024x1024 sun shadow map with 20 caster draws |
| 3 | main HDR target 1920x1080 (D32F): the stage (opaque), its cards (premultiplied / additive), Cloud's hair, the effects | 89 + 29 + 17 | 113 |
| 4 | half resolution 960x540: depth downsample, then the RINGAURA2 tori, both faces in two draws each (alpha) | 1 + 8 | none: the torus is drawn at full resolution in the main pass |
| 5 | composite of the half-resolution target (One / SrcAlpha), then the RINGAURA2 rings and particles | 1 + 16 | (in 3) |
| 6 | bloom: 5 downsamples 480x270 .. 32x16, a combine, two upsamples, the tone map into an LDR target | 9 | 10 passes (our own chain) |
| 7 | HUD | 120 | our own HUD (out of scope) |

## Ranked differences (game draw, ours, cause, fix size)

Every stage mesh draw of the game has ours with the same index count at every paired tick (87 keys "drawn"), so the stage geometry is complete;
what is missing is effects. Table rows are game keys (class / fragment shader / n) from `fddiff.py`; "time" is where in ticks 75-1539 the game draws them.

| rank | game draw (time) | ours | cause | fix size | state |
|---|---|---|---|---|---|
| 1 | RINGAURA1: `f05b29bf` n=576 alpha (ring1: cloud00 x2, grade00, the scene), `a5054982` 576 add (particleUV1: spark03, noise00), `5d9fa4d7` 576 add (particleUV2), `04447033` / `58d9d45d` instanced quads (particle2, particleArc1 / 2); every frame | missing; the swirl was RINGAURA2's torus at a fitted spot 4.5x farther and 4.5x larger | the handle was never played; its place was unknown (round 13/15 fitted another handle as a stand-in) | small: the set matrix from the draw log's vertex buffer 10 | **fixed**: kStageFx holds the game's matrix; the swirl lands on the game's arc with no fit; the three 576 draws are present at all 676 paired ticks (main draws per frame 113 -> 130, game 134) |
| 2 | RINGAURA2 x4: lowres `9a2bb77f` n=3840 x8 (tori, both faces, half resolution, cull front / back), `5d9fa4d7` n=480 (ring1), `c0052c3b` / `04447033` instanced quads (spark1, particle1 / 2); 2-4 instances drawn per frame (the hidden ones culled) | one instance at the wrong place (as the swirl) | the four set matrices were unknown | small | **fixed**: four instances under the main stage at the game's matrices (scales 1.11 / 0.70 / 0.85 / 0.50); like the game's they are mostly hidden by the stage |
| 3 | SWARM: `ab17e800` instanced quads x4, alpha, bomb_indirect00 + fire00; every frame, far behind (z -163, -763) | missing | not played; its emitters' particles are world-space (identity matrix, positions in the emitter rows) and our stage particle placement is a ring / box heuristic | medium (a world-space particle path for stage emitters) | open |
| 4 | ring1 shading: the game's band is a saturated cyan spiral, soft against the scene's depth (its shader binds the scene target), drawn into the HDR target and bloomed | a streaked cyan band (cloud00 boost x8, the torus's uv stretch 0.12 / 0.3 and facing fade were fitted for the old stand-in) | the shader (cloud00 twice with different uv, grade00 as the colour ramp, depth fade) is not decoded | medium (decode `f05b29bf`) | open; swirl-box MAE 20.8 -> 20.4 (400), 20.7 -> 20.3 (800), 29.5 -> 30.6 (1200: the band's brightness changes over time in the game, ours does not) |
| 5 | half-resolution effects pass: depth downsample (`f8a613bf`), the tori into 960 x 540, composite One / SrcAlpha (`7e6f97aa`) | tori at full resolution in the main pass | a cost / softness choice of the game | medium (a new pass) | open: picture-equivalent apart from softness; not worth it before 4 |
| 6 | `fedb249a` n=288 (Shader_k_flash001 card) absent at ticks 1277-1403 | drawn at every tick | a visibility or alpha track of the card not applied (the other 288 card, `e112bfac`, stays) | small-medium | open (found by the time table) |
| 7 | no sun shadow casters on FD in any logged frame (a 512 x 512 full-screen draw reads a 1024 x 1024 texture) | a 1024 x 1024 shadow map with 20 caster draws every frame | ours renders the fighters' sun shadow on every stage | small (skip the pass on FD) but needs a check of where the game's fighter shadows on FD come from | open |
| 8 | depth prepass, 21 draws | none | the game's optimisation | none needed | accepted |
| 9 | the dome, dark cloud, wave / chain / tentacle / fire cards: depth test + write on (dt dw 11, some 10) | drawn with depth off (00: the no-depth background sets) | our background sets are drawn first without depth, in mesh order | small, only if an ordering bug shows | open, no visible effect found |
| 10 | the ring-line emission meshes (8526, 1656): depth write on | write off | our additive draws never write depth | none visible | accepted |
| 11 | ELEC, PARTICLE handles | not drawn | the game does not draw them in ticks 75-1539 either | - | matches |
| 12 | the entrance effects (ticks 75-121: `d00c6955`, `2c1f70f2`, `8247c8c9` ...) | not compared | our log starts at tick 150 | - | next run: start ours at tick 0 |

Stage meshes: 87 game keys "drawn"; the 8 state rows of fddiff's state table are index counts shared by two materials (288, 96, 5520) or
fighters (EyeL, Cloud's hair), not stage bugs. Fighter keys (marked "(fighter)" by their textures) differ by eye / expression meshes over time; out of scope.

## Before / after (headless; game frames of the same boot as the draw log)

`/tmp/smashengine/pbgfx/sheet_game_before_after_t400.jpg`, `..._t800.jpg` (game | before | after). Whole-frame blurred MAE (stage_mae.py, rows 60-820,
fighters masked) 400: 21.45 -> 21.38, 800: 20.08 -> 20.00, 1200: 22.94 -> 23.31. The numbers barely move: the swirl is a small share of the frame and
its shading (item 4) is still ours; the sky's phase (the dark-blue starfield at 400 / 800 is red in ours) dominates the error and is a stage material
item, not an effect (rounds 18-21).

## Next steps, in order

1. Decode `f05b29bf` (ring1's shader: the two cloud00 lookups, grade00 as the colour ramp, the depth fade against the scene) and drop the cloud00 boost.
2. SWARM's world-space particles (item 3), then the k_flash001 visibility (item 6).
3. Re-run with ours from tick 0 to compare the entrance effects; capture Battlefield the same way (a `stage battle_field` probe script, `--stage battlefield` for ours) and run fddiff: nothing in it is FD-specific.

## PB-GFX-FD2 (2026-11-15): states of the open items (research/ultimate/stage_effects.md)

| rank | item | state |
|---|---|---|
| 4 | ring1's shader `f05b29bf` | **fixed**: decoded with its vertex shader and runtime constant buffers; the whole effect shader family is one program (`VFX_PROG_EFT`). Swirl cyan IoU 0.05-0.17 -> 0.32-0.43 at eight ticks; the fitted boosts (cloud00 x8, uv stretch, spiral fade) are no longer used for stage meshes |
| 3 | SWARM | open: near-black warped smoke far behind, no visible contribution found; not drawn |
| 5 | half-resolution pass of the tori | accepted (divergence ult.vfx.ldr-effects): the tori are under the stage |
| 6 | k_flash001 card | partly: the set clip's visibility group is now read (claim ult.stage.set-vis) and hides the card at ticks 1833-2770 as the game does; the earlier 1277-1405 gap is not in the clip and stays open |
| 7 / 8 | "no shadow casters", "depth prepass" | **wrong reading**: the 21 depth-only draws are the sun shadow's casters (they write the 1024 x 1024 depth the 512 pass filters; claim ult.shadow.fd-casters). No change |
| 12 | entrance | compared at ticks 10-130: the difference is the game's intro camera and the entry animations, not effects |
| - | sky phase | the loop offset 330 is the sweep minimum (290-370 at ticks 300 / 800 / 1400); the sky error left is the cards' shapes / colours |
| - | set colour track | logged (claim ult.vfx.fd-set-colour), not applied: our effect pass is LDR |

## PB-GFX-FD3 (2026-11-15): the backdrop's worlds over a whole match

New capture: `run_probe.py --headless --gpu`, 9400 ticks (the whole 2:30 match), draw log every 20th frame over ticks 3486-9386 and shots at 30 ticks
300-9250 (`$SM_CACHE_DIR/pbgfx3/cap_full`, frame of tick 0 = 414), plus `cap_cb` (constant buffers of the dome / card / tunnel
shaders every 300th frame). Cause and fixes: research/ultimate/stage_effects.md section 7.

**Call list** (`fddiff.py --offset 420` against our SM_DRAWLOG every 100 ticks; the 6-tick shift only aligns the two samplings): every world mesh is now
drawn at the game's ticks (59 paired frames): the median dome 8448 at 3480-5300 (19/19), its plates and cubes, spacelight's capsule 21504 at 4720-5500
(7/7), the light dome 2856 / clouds 9618 / spiral 4644 / shooting-star ring 4032 at 5460-7980 (25/25), the light -> dark streams 408, lightning 336,
tunnel 1200 and cap 300 at 7420-8400, the dark world back from 8340 (10/10). Before, only the dark world's draws existed, at every tick.

**Frames** (`mae.py`: stage_mae's method, blur 3, fighters masked; whole = rows 60-820, top = rows 60-460; before = the release build, after = this
branch, both at match tick T, i.e. `--ticks T + 31`):

| tick | 300 | 1000 | 2000 | 2600 | 3000 | 4000 | 5000 | 5500 | 6000 | 6500 | 7000 | 7500 | 8000 | 8500 | 9000 | mean of 29 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| whole before | 20.6 | 21.6 | 31.2 | 35.6 | 47.0 | 45.8 | 34.5 | 74.2 | 87.7 | 97.1 | 81.3 | 79.1 | 41.5 | 26.1 | 28.0 | 50.8 |
| whole after | 18.5 | 17.8 | 22.1 | 21.5 | 20.9 | 20.6 | 22.0 | 27.2 | 27.2 | 29.3 | 24.9 | 30.7 | 23.0 | 17.1 | 20.2 | 22.6 |
| top before | 22.4 | 22.3 | 27.9 | 35.5 | 58.0 | 54.9 | 32.0 | 104.4 | 118.4 | 137.9 | 111.5 | 102.6 | 32.3 | 31.1 | 36.2 | 61.9 |
| top after | 19.3 | 17.5 | 20.4 | 18.8 | 17.2 | 15.7 | 20.1 | 27.4 | 23.1 | 29.2 | 17.7 | 32.7 | 15.2 | 16.3 | 22.4 | 19.8 |

**Open, ranked by what the frames still show**: (1) the median world's cube clusters (fragment `558aad83` / `2f2ecd2e`: the same three-layer mix plus a
per-vertex light term, not decoded) draw dark grey where the game's glow teal; (2) the stage meshes' response to the worlds' light is a fitted preset
ratio (`ult.stage.fd-world-light`): through light -> dark our ring floor is blue-violet where the game's is teal-grey and its towers turn red; the stage's
own probes (stage_<w>.shpcanim), the fighters' probes and cubes per world are not switched; (3) the light world's horizon clouds (b_cloud01) are too
white on the right; (4) the dark dome's per-vertex point lights (`51a4e7ad`) stay a constant add; (5) the change sets' explosion flashes are not
checked frame by frame (they last ~100 frames); (6) the boot-to-boot phase (~25 frames) of the whole schedule.

## PB-FD-EXE (2026-11-16)

The executable read (research/ultimate/stage_exe.md) and its rules applied (research/ultimate/stage_effects.md section 8): effect placement from `effect_locator.xmb` (ranks 1-3 above now read, not fitted), SWARM / PARTICLE / ELEC timed by the world controller and matching the draw log within a few frames, the median cubes as a three-layer mix, the 60-frame light fade. Open items are listed there.

## PB-FD4 (2026-11-16)

The stage's light per world from the game's own data (stage probe sets, LightStg0 / pi, the world's reflection cube, linear light), the fighters'
probe sets and cubes per world, the effects drawn into the scene before the bloom: research/ultimate/stage_effects.md section 9, research/ultimate/stage_exe.md section 9.

## PB-FD5 (2026-11-16)

The dark dome's point lights decoded (zero on FD), the domes' layer weights per vertex, the light world's ground layer, FD's glare threshold from render_param.prc and the game's scene ceiling, ELEC's key curves, the half-resolution tori measured as invisible, the light -> dark flashes frame by frame: research/ultimate/stage_effects.md section 10 (29-tick mean 17.73 -> 14.98 whole, 17.74 -> 13.74 backdrop).

## PB-U-FD6 (2026-11-28)

The backdrop's uv scroll, the layer-add / alpha flags, the colour correction's timing rule and the changes' start tick, each checked against the
game's per-draw constants over whole matches: research/ultimate/stage_effects.md section 11; tools/gfxref/fd_constcmp.py, fd_gainfit.py.

## PB-U-FD7 (2026-11-28)

The fighters' and the stage's light through a change against the game's constants on every tick (the table's wrap, the fade's rule, a two-tick lag), the
additive cards' premultiply in linear light, the effect sets' colour = the colour correction, ELEC's start, and what the "skipped draws" are:
research/ultimate/stage_effects.md section 12; tools/gfxref/fd_partcmp.py.

