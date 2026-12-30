# Smash 4's effects: the banks, the evaluator, what plays (PB-S4-FX1, 2026-11-29)

Part 1 of Smash 4's effect layer. Code: `engine/games/sm4sh/sm4sh_ptcl.[ch]` (the banks and the evaluator),
`sm4sh_efc.[ch]` (the effect tables), `sm4sh_vfx.[ch]` (the adapter over `engine/fx/vfx.h` and the replay),
`sm4shfxtool.c`, `engine/frontend/app/asset_sm4sh.c` (the asset browser's replay), test `sm4sh_fx_ptcl`.
Claims `sm4sh.fx.*`; divergence `sm4sh.fx.partial`. Presentation only: no sim state, the traces do not change.

## 1. The files

Each effect folder (effect/common, a fighter's `effect/<name>`, a stage's `effect`) holds:

- `<name>.<version>.ptcl`: NintendoWare's Wii U effect resource, magic `EFTF`, version 0x42. The layout is the one of
  the library's public reimplementation (open-ead/NW4F-Eft, branch `mk8_smm`, version 0x41): a 0x48-byte header, 0x1C-byte
  emitter sets, 0x10-byte emitter references, emitters of 0x8BC bytes (simple) or 0x8D4 plus a tail (complex: child,
  field, fluctuation and stripe data), then the name, texture, shader, key-animation and primitive tables. Checked on the
  common bank and Mario's and Fox's: 1306 emitters, every one of those sizes (claim `sm4sh.fx.eftf`, traced to the
  reference's records; the 0x42 / 0x41 difference was not found in these three banks).
- `<name>.<version>.efc`: the effect table (claim `sm4sh.fx.efc`, read from the files): which emitter set and / or model
  folder an effect id's low 16 bits name. The id's high 16 bits name the bank: 0x0100 the common one, anything else in a
  fighter's scripts its own (Mario's ids are 0x0303xxxx).
- `model/<Eff...>/`: the effects that are models (NUD + animation): the dust rings, shock waves, Mario's cape arcs.

`sm4shfxtool IMG sets|set|tex|play|efc ...` lists and plays them.

## 2. What the evaluator does

Stepping follows the reference's CPU path (the order of the random draws included): the set's seed and each emitter's
own, the emitter's key animations, placement and fade, emission by rate / interval / same distance, the shapes (point,
circle, even circle, disc, sphere, ball, cylinder, box, line, even line, rectangle), velocity from the shape, the
direction with its cone, diffusion, inherited emitter movement, the momentum random, gravity (world or emitter),
drag, rotation and its inertia, scale / alpha as 3 values over 4 keys or 8-key curves, colour tables (first, random, 3
values, 8 keys), the stretch term, the fields (random, magnet, spin, floor, convergence, drift) and fluctuation.

Drawing (the bank's own programs are compiled GX2 shaders; what is below is read from the game's programs as the
emulator decompiled them for one capture, and from the reference's uniform names):

| rule | evidence |
|---|---|
| colour = mix(colour 1, colour 0, texture rgb) x the mesh colour, then a global scale and bias | traced: three fragment programs of the dash smoke |
| alpha = alpha 0 x texture red, or x texture alpha: the emitter's fragment key says which (alpha source 2 = red) | traced: the two programs against the keys of their emitters (claim `sm4sh.fx.alpha-src`) |
| the fragment key's byte 1 is the texture count less one; a soft edge is record byte 0x832: alpha x clamp((L(scene depth) - L(fragment depth)) / the distance at 0x854) | traced: Fox's rapid-jab programs (claim `sm4sh.fx.soft-edge`) |
| record byte 0x830 = key byte 0: mode 1 refracts a copy of the frame (offset from texture 0's red and alpha, mask texture 1), mode 2 warps texture 1 by texture 0's red; both by the shader parameter at 0x83C and its animation | traced: the Fireball's and the damage fire's programs (claim `sm4sh.fx.shader-mode`) |
| a texture array's slices are blended by a per-particle index (the smoke puffs' three frames) | traced (the program); our index over the life is inferred, and we show the nearer slice |
| textures keep the macro tiling whatever their width (pitch 32 blocks), an array's slices follow each other with the bank swizzle turned by one | traced: the draws' pitch, and the images decode clean (claims `sm4sh.fx.tex-tiling`, `sm4sh.fx.tex-array`) |
| a particle quad is 1 x 1 scaled by the particle's scale x the set matrix's axis lengths | the reference's quad; the game's instance scale is the random part x the request size (0.51 = 0.57 x 0.9) |
| billboard, emitter-plane, direction-aligned and y-billboard frames; the rotation modes; the pivot; the camera offset | inferred from the mode names |
| pattern cells (mode 1 fit to life, 2 loop, 3 random cell, 4 stepped and held) and scroll / scale / rotation of the coordinates | the modes traced (the Fireball's vertex program, claim `sm4sh.fx.ptn-mode`); the quad's mapping traced (Ness's air-jump flash: the scroll in texture units and subtracted, scale as uv scale + scale - 1, claim `sm4sh.fx.uv-shift`) |
| a one-channel image (BC4, R8) read through y, z or w gives its red | traced: PK Flash's burst rays (claim `sm4sh.fx.bc4-w`) |
| the faces drawn (record word 0x320: 1 front, 2 back; quads, meshes, stripes) and the fresnel alpha (byte 0x833: 2 per vertex, 1 per pixel) | traced: Mega Man's buster shot, Sonic's side special, Mario's double jump (claims `sm4sh.fx.display-side`, `sm4sh.fx.fresnel`) |
| the user-shader light (byte 0x831 bit 4; the bank's table at header 0x34, an entry per emitter with a non-zero byte): colour x light x max(N . -L, 0) + ambient | traced: Mario's Fireball smoke, the common smokes (claim `sm4sh.fx.light`) |

The game runs most emitters on the GPU: the instance buffer holds each particle's birth clock, velocity and randoms and the
vertex program integrates them, so a draw's instance count is the emitter's total emission, not what is alive. The
evaluator steps them on the CPU with the same parameters (a frame-by-frame sum where the game has the closed form).

### Gaps (divergence `sm4sh.fx.partial`)

Stripes are played since PB-S4-FX2 (section 7). Not played: child particles (6), the curl noise field (9), the evenly divided
sphere shapes (2, played as random spheres), the blend between array slices, near / far alpha, the user-shader flags' bits 1, 2 and 8 (fresnel byte 2 and the display side since PB-W-S4FX-RENDER2,
fresnel byte 1, the display side of stripes and the user-shader light since PB-W-S4FX-RENDER3; soft edges and the
refraction / distortion modes since PB-W-S4FX-RENDER: claims `sm4sh.fx.soft-edge`, `sm4sh.fx.shader-mode`), the
alpha "subtract" mode (14), the model effects (see 3), colour overlays and flashes (Color_Overlay, Flash_Light_Effect),
Sword_Trace, the per-request colour and rate commands (LAST_EFFECT_SET_*).

## 3. What plays in a match

`sm4sh_vfx_derive` runs after each step on the World on display: each Smash 4 fighter's and weapon's motion and frame
pick the commands of its ACMD effect script (`script/animcmd/body/effect.bin`, a weapon's
`script/animcmd/weapon/<name>/effect.bin`) that the frame passed. They become `S4VFX_EV_EFFECT` events under the shared
layer's rollback bookkeeping. Commands read: Graphic_Effect and 2..7, External_Graphic(_Effect2), EFFECT_FLIP,
LANDING_EFFECT_FLIP, FOOT_EFFECT_FLIP, EFFECT_FOLLOW_FLIP and its ALPHA / COLOR / RND / NO_STOP variants,
EFFECT_FOLLOW_COLOR, EFFECT_OFF_KIND, EFFECT_DETACH_KIND.

- **Dust** (dash, run, brake, turn, landing, attack smoke): the scripts' own requests of the common bank.
- **Hit sparks, shield hits, the KO blast**: the house layer's derived events, redirected here and played from the common
  table's entries (the spark by the hitbox's element: claim `sm4sh.fx.hit-sets`, inferred from the table's names).
- **Jump smoke and the midair jump's ring**: asked by the game's code, not a script; derived from the jump motions
  (claim `sm4sh.fx.jump`, inferred).
- **Fighters' own sets**: anything their scripts ask from their own bank whose entry has an emitter set. Mario's Fireball
  (his weapon's script: the set follows the fireball), its shot flash, his forward smash flame; Fox's Illusion start.
  Entries that are models only are counted and skipped.

Placement (claim `sm4sh.fx.place-frame`): a set takes its joint's axes; on the top joint that is the model's frame, z
along the facing (traced: the dash smoke's emitter matrix in the game's draw maps its z onto the world's x, 0.9 long, the
request's size, at Mario's place on the request's tick plus the emitter's own offset). A placed request's offset is
taken along the facing when its last argument is 0 and in the joint's axes when it is 1 (inferred from the scripts: the
jab's impact at x 13.8 and the brake's dust at x 7.5 with 0, the forward smash's flame at z 12 with 1). A follow
request's last argument ends it with the motion.

## 4. Measured against the game

Capture: `tests/sm4sh/movement_mario.txt` on Cemu (hidden, muted), the probe's `shottrigger=...@355`, the draw log on
every 4th frame for 340 frames (frame k = tick 359 + k, from the emitter clocks). Files on the cache drive
(`pb_s4_fx1/cemu1`), tools `pb_s4_fx1/py/draws.py`, `fxdraws.py` (not in the repo: they read game-derived logs).

| what | the game | ours |
|---|---|---|
| dash smoke (PtcCommonDashSmoke, requested at dash frame 4), particles emitted per emitter | 12, 9, 8, 2 | 12, 9, 8, 2 (the test checks the 31) |
| its first emitter's emissions by clock 3 | 8 | 8 (4 at clock 1, 4 at 3) |
| the puffs' lives | 13, 11, 14 (16 less a random) | 16 less the same kind of random |
| the puffs' scale attribute | 0.51, 0.82, 0.53 = (1 - 0.5 r) x 0.9 | the same product (random x the set's scale), then x 10 and the scale keys |
| the set's frame | z along the facing, scaled 0.9 | the same after this task |

Not measured: colours and alpha per frame, the direction-aligned frames, hit sparks, the KO blast, anything of Fox's or
Mario's own bank (no capture of a hit or a special was made). By eye only: `/tmp/smashengine/pb_s4_fx1/shots/dg_close.png`
(ours) against `game_strip.png` (the game's dash and landing).

## 5. The asset browser

`effect_replay` plays each stage effect asset (an emitter set of the stage's bank): one bank open at a time, the clip
"replay" as long as the set lives (240 frames for a looping one), the thumbnail at the frame with the most particles, a
frame the same however it was reached. The fighters' banks and the common bank are not in the catalogue yet.

## 6. Part 2

1. A capture of hits and specials (`hits_jab`, `sp_mario_*`, `sp_fox_*`) with the draw log: the hit sparks' sets and
   frames by element and strength, the placed requests' frame flag, the vertex programs of the direction-aligned and
   plate modes (evaluate them as research/ultimate/fighter_effects.md does).
2. The model effects (`effect/*/model/Eff*`): 43 of the common table's 249 entries have one (28 of them nothing else); the
   dust and the shock waves are half model.
3. Stripes and Sword_Trace, child particles, colour overlays and flashes, LAST_EFFECT_SET_*.
4. The common and fighter banks in the asset catalogue; the effect requests of the MSC (sys 0x1C) for the status code's
   effects (shield, tumble smoke, Fox's Reflector and Fire Fox loops, the Blaster's shot).

5. Sounds per effect were not looked at (the sound layer is separate and already plays the scripts' sounds).

## 7. Part 2 (PB-S4-FX2, 2026-11-29)

**Stripes (done).** `StripeData` is at the emitter + the u16 at 0x8CE (claim `sm4sh.fx.stripe`). A simple stripe emitter (vertex mode 5)
gives each particle a ring of slices (position, direction, outer vector, scale: `stripe_calc`, the reference's CalcStripe) that
is drawn newest to oldest as a triangle strip with alpha from the record's start to end; an expired particle drains its ribbon a
slice a frame. A complex stripe (mode 6: the KO blast's lightning, Pikachu's electricity) joins the emitter's live particles in
list order (the reference's connection stripe, connection types 0 chain, 1 loop, 2 from the emitter). Users in the banks looked at:
Link's spin attack trail (kiseki), Mario's FLUDD spray (shibuki2), the KO lightning (PtcCommonHitDead), Pikachu's PtcPikachuElec
and C03AttackS41, the flyroll auras, the dragoon, the Genesis beam. Not done: the divisions, texture scroll, `stripeFlags & 1`
(local-space slices; only the Genesis beam). `sm4shfxtool IMG set` prints a stripe's record.

**Child emitters (rules read, not played).** Only 5 emitters of the banks looked at have the child flag (childFlags bit 0: bomb
`BombATsubu*`, `CDGet`, `Recovery` spline1 / cross1). The reference (eft_EmitterChild.cpp, eft_ParticleBehavior.cpp) spawns
`numChildParticles` per parent, from `startFramePercent` of the parent's life, every `emissionInterval`, with the child's own
texture / blend / life; inherit bits 2 colour 0, 8 scale, 0x10 rotation, 0x20 velocity (x velInheritRatio), 0x40 own matrix,
0x8000 colour 1, 0x400000 / 0x800000 alpha. The ChildData record is 0x308 bytes right after the complex emitter's 0x8D4 bytes
(offset u16 at 0x8C8). Low value (5 emitters), left.

**Where the other row-1 items live.** Fighter colour flashes (`Color_Overlay`, `Flash_Light_Effect`) and sword trails
(`Sword_Glow` / `Sword_Trace` / `Terminate_Sword_Glow`) are not particle sets: the scripts pass a trace id, bone offsets and an
effect id (Marth's `Sword_Glow(9, 144, 8, bone 1002, 0 0 0.5, bone 1002, 0 0 12.2, ..., 0x03120000)` = the blade from its
base to 12.2 along the sword joint) and the game draws a ribbon with the `trail/Tex*Trace*` textures (Marth: TexMarthSwoadTrace /
Add / Combi*, 128 x 128); no record for the ribbon's width, colour or fade was found in the effect folders, so it is in the
game's code. A Marth up smash capture (Cemu draw log, `pb_s4_fx2/cemu_marth`) shows the arcs but its trail draw was not
isolated among 250 draws a frame. Model effects (43 common entries, e.g. EffMarthSwordFlare, the dust rings) are NUD + NUT +
VBN + OMO folders (`effect/*/model/Eff*/`): not drawn, left.

**Captures made.** Cemu draw log + TV frames of Marth's up smash (`nrm_marth_smash`, from tick 393) and Mario's Fireball hit
(`sp_mario_n_hit`, from tick 374). Ours at the same scenario (`SM_DEMO_SCRIPT` with ticks - 228, `SM_SHOT_WORLD=1`) was not
paired: the fixed camera `SM_MATCH_CAMERA=0,12,85,0,12,0,30` put the fighters off screen and our Fireball looked about twice the
game's size at the wrong camera, so no side-by-side was closed. Rows 2 and 3 are therefore open.

5. Sounds per effect were not looked at (the sound layer is separate and already plays the scripts' sounds). Weapons' own sound scripts: docs/porting/sm4sh.md "Weapons' sounds and effects" and
   research/sm4sh/weapon_fx_census.md; the status code's effect requests (sys 0x1C) are still unbound, for weapons too.

## 8. Part 3 (PB-S4-FX3, 2026-11-29): with the side-by-side tool

Every row below was checked with `tools/sidebyside.py --game sm4sh` (the suite's World fed to the app, the game's camera from Cemu's draw log).
The draw log's raw frames (`--keep-raw`) answer what the pictures do not: a CPU-path particle draw carries a stride-192 instance buffer whose words
20 .. 31 are its emitter's 3 x 4 rows, words 4, 5 the particle's scale; `sidebyside`'s frame placement is in `dl.py`-style scripts on the cache drive
(`pb_s4_fx3/py`: `emat.py` emitter matrices, `tex.py` draws by texture size, `vb.py` a draw's vertex buffers, `proj.py` a draw's points over its frame).

| row | what | evidence | code |
|---|---|---|---|
| hit sets' frame | (0, pi/2 lr, a lr): z along the hitbox angle on the attacker's side, Ultimate's rule without a reference joint | HitNormalA's emitter rows, hits_smash_100 tick 404 (z = (1, 0, 0) for Mario facing right, angle 361) | `sm4sh_vfx_hit_rot` (VfxHouseSetup.hit_rot, now per game) |
| cut hits | the attack reference joint's frame (Marth: z = (-0.10, 0.70, -0.71)) | HitCut's rows, nrm_marth_x_fsmash 402 | not read: drawn unrotated (divergence sm4sh.fx.hit-dir-joint) |
| hit size | 0.3 + 0.04 x damage, on the particles only (the set's matrix stays unit length) | flash2's instance scale at three hits (1.3, 2.6, 14.7 %) | `s4ptcl_set_particle_scale`; unverified: the line streaks still look shorter than the game's |
| sword trails | a sample per motion frame over the last frames - 1, bent by Brawl's arc-midpoint rule (1 .. 16 segments by the blade's turn), u = F - age / (frames - 1), v 1 -> 0 first point to second, alpha F x (1 - age / oldest), tex1 alpha + tex2 add; Sword_Glow and unk_2953BFDE | the trail's draw (vertex program e68f723e, 4 vertices across) and its fragment program (Marth's smash, Robin's up air) | `trail_*`, `engine/fx/vfx_trail.c` (claims sm4sh.fx.trail, .trail-arc, .trail-cmd, .trail-tex) |
| colour flashes | Color_Overlay etc. are effect-script commands (Mario's Fireball: red at frame 14 .. 16, then a flash light) | the scripts; the game's red frames | `overlay_*`, `s4_overlay`; models.c sets it for each group's draw |

What the strips also show (left open): the game's Marth forward-smash crescent is the trail (the 1176-index draws near it are HitCut's primitive
meshes: the white wind lines and the yellow slash), not the EffMarthSwordFlare model; our effects run 1 .. 3 ticks ahead of the game's frames (the hit
spark's ring, the Fireball's red flash); the trail's colours are the textures' (tex1 pink-white, tex2 blue) and read lavender in ours where the game's
look blue-white (the game's post effects not read); Link's recorded specials (sp_link_*) do not pass, so his strip compares different states.

Left: child emitters (5 emitters in the banks looked at, rules in section 7), the model effects (`effect/*/model/Eff*`: NUD + NUT + VBN + OMO + MTA,
which `sm4sh_stage_set_import` / `sm4sh_stage_eval` / `sm4sh_stage_mta_eval` could pose and animate: a VFX_OP_MODEL or CPU-triangle path is the work),
the status code's requests (sys 0x1C: Fox's / Falco's tracer, Samus's charge, capsules, Pac-Man's fruit, Sonic's spring), Sword_Trace, the trails' glint.


## 9. The status code's requests (PB-W-S4FX-CODE, 2026-12-10)

The MSC's sys 0x1C natives emit their requests as presentation events (`sm4sh_msc_fx.c`: S4_EV_CODE_FX, played by `sm4sh_vfx.c` code_request
as S4VFX_EV_CODE; the selectors in claim sm4sh.fx.msc-requests); a request answers a handle made from the tick and the entity. Most of what the
FX sweep filed as "code" is not the MSC but the fighter's or the weapon's native code (the effect log's caller): those are tables in
`sm4sh_vfx.c` (kWeaponCode by the weapon's age or motion, kFighterCode by the fighter's motion frame, shulk_derive for the Monado Arts;
claims sm4sh.fx.weapon-code, .fighter-code, .monado). The hit's sweat (PtcCommonHitSweat) is a draw (claim sm4sh.fx.hit-sweat). What is left
and why: research/sm4sh/fx_sweep.md, the missing-code-request and hit-set-ids groups.
