# Ultimate effect format features: shared reference

The format and convention features behind the Ultimate port's effects: fields of the `.eff` emitter record, the request kinds and script
commands, the weapon and article rules, the sound-side rules. A feature listed here applies to every fighter that uses it, so check the list
before treating a missing effect as a one-off. Claims named in the tables live in `research/ultimate/claims.toml` (divergences in
`divergences.toml`). Draw-versus-game comparison tooling is in `docs/porting/ult-effects/drawdiff.md`; the roster-wide status of effects is in
`docs/porting/fx-sweep.md`.

Tables read: feature, what the game does, where ours lives, reach (who uses it), state. "Traced" means read from a program, a buffer or the
render state of the game's own draws; "inferred" means it fits the named samples.

## The emitter record's particle model and the request frame

The record is NintendoWare's VFXB `EmitterData`; offsets are from its start and agree with the public field table of the format and with the
game's own draws (`research/ultimate/fighter_effects.md` 6). `ult_vfx_ptcl.inc` evaluates it (`SM_ULTFX_NOPTCL=1` selects the earlier fitted
sprite path, for comparisons only).

| feature | rule |
|---|---|
| emission | 0x7F4 first frame (Start); 0x808 frames skipped between emissions (Interval, **not** a start delay; a value of 9 means no delay); 0x7FC frames it emits for when 0x7F0 (one-shot) is set; 0x800 particles per emission (fractions carry over). A fighter's own emitter restarts its cycle while it emits (claim ult.vfx.ptcl, ult.vfx.emit-duration, ult.vfx.start9) |
| endless emitters | 0x7F0 clear: emits until its effect ends whatever 0x7FC says; a fighter's status change stops the emission and the particles run out; a particle that never dies (0x8A8) goes at once (ult.vfx.endless-emitter) |
| volume | 0x838: 0 point, 1 circle, 2 circle in 0x880 equal parts, 3 disc, 4 sphere, 5 / 6 sphere in equal parts, 7 ball, 8 / 9 cylinder, 10 / 11 box, 12 / 13 line; 0x85C radius x 0x868; 0x839 random arc start; 0x84C angle jitter. A circle's arc is centred on 0x848; equal parts apply on both ends and multiply only a one-frame emission (ult.vfx.arc-centre, ult.vfx.equal-parts-burst) |
| velocity | 0x964 away from the volume's centre, 0x968 along 0x96C within a cone of 0x978 degrees, 0x980 spread, x (1 - r x 0x98C / 100); drag 0xC0 per frame; gravity 0x814 x 0x818 (0x7F1: world axes); closed form per age |
| life, size, angle | life 0x8B8 x (1 - r x 0x8BC / 100); a particle is drawn floor(life) frames and tracks run on age / floor(life) (ult.vfx.particle-frames, ult.vfx.particle-clock); size 0x9C0 x (1 - r x 0x9CC / 100) x the size track, one draw for the three axes; angles 0x700 + r x 0x710 + (0x720 + r x 0x730) x frames, only on the axes flagged 0x8B0 .. 0x8B2 |
| tracks | 0x99C .. 0x99F (colour 0, colour 1, alpha 0, alpha 1): 0 the constant, else the keys. Kind 3 (0x99C / 0x99D) takes one key per particle at random (ult.vfx.colour-random). Looping: 0x8D8 + k flag, 0x8DD + k random phase, 0x8E4 + 4k period (k: colour 0, alpha 0, colour 1, alpha 1, size): the track runs on (age mod period) / period; a particle that never dies only animates through a loop (ult.vfx.track-loop) |
| size wave | 0xE0 amplitude, 0xE8 period, 0xF0 random phase, 0xF8 phase; kind 0x9E7 (8 sine, 16 saw, 32 square) on the size with 0x9E5, the alpha with 0x9E4 (ult.vfx.scale-wave) |
| fade-out | 0x755: told to end, the alpha falls over 0x768 frames, still emitting unless 0x754 (ult.vfx.fade-out) |
| texture pattern | 0xA50: 0 none, 1 over the life, 2 one step per 0x114 frames then held, 3 looping, 4 random; table at 0x120, length 0x110 (floats); 0xA55 / 0xA56 mirror the sheet at random |
| sprite quad | size = full width / height about (0xD0, 0xD4) half-sizes; facing kind 0x8AA: 0 camera, 2 upright, 3 x-y, 4 x-z, 5 along the velocity toward the camera. A gradient sprite of kind 4 / 6 with a non-additive blend is a decal laid in the effect's plane (ult.vfx.flat-flare) |
| models, facing kind 5 | y along the particle's velocity, x = normalize(-z x that), z = x cross y (ult.vfx.velocity-model) |
| sampler wrap, repetition | 0x9F8 / 0x9F9: 0 mirror, 1 repeat, 2 clamp; 0xA54 repeat count (2 x with a mirrored wrap is the quarter-sheet glow); 0xA54 + 0x10 k: 0 1x1, 1 2x1, 2 1x2, 3 2x2 (ult.vfx.eft-uv-repeat) |
| texture colour blend | 0x8FA / 0x8FB: the second / third map 0 multiplied, 1 added, 2 subtracted; alpha sources 0x904 / 0x905 = 2 leave that map out of the alpha (ult.vfx.eft-texture-blend; the alpha blends 0x8FD / 0x8FE are open) |
| alpha | 0x903: 1 the texture's red; an opaque map (alpha >= 200 everywhere after the swizzle) is shaped by its red either way (ult.vfx.raw-opaque-red-alpha). 0x8F9 combine: 0 texture alpha x alpha 0; 4 a dissolve, clamp((texture alpha x alpha 1 - alpha 0) x 4), drawn as an alpha test. An `ef_*_grade*` texture in sampler 0 keeps its own alpha |
| colour | 0x7AC / 0x7BC multiply the set colour. Displayed colour: the fragment programs write mix(colour 1, colour 0, texture) x 0x3B0 x 0.5 in linear light, so the display is (colour x 0x3B0)^(1/2.2) (ult.vfx.colour-display). Blending is in linear light, the scene decoded around a run of effect ops on a float target (`VfxState.lin`, ult.vfx.blend-linear). 0x89E = 2 is reverse subtract, SrcAlpha / One, for sprites and models (ult.vfx.blend-kinds). Script colours are linear (`UF_LIN`); the record colours of the sprite path are still drawn encoded |
| render state | 0x899 depth test (LEQUAL; no effect draw writes depth); 0x89F face culling (1 back, 2 front, not the emitter's `_back` / `_front` name) (ult.vfx.record-state); 0xD8 offset toward the camera in world units, not scaled by the request (ult.vfx.camera-offset); 0x5F0 velocity stretch: corners move along the particle's last step by the cosine of their direction (ult.vfx.velocity-stretch) |
| particle follow | 0x753: 0 with the emitter, 1 the frame of the tick it was made on, 2 the emitter's place of now with the birth axes (ult.vfx.particle-follow, ult.vfx.particle-follow-pos) |
| soft particles | 0x994 = 2, 0x5F4: alpha x clamp((scene view depth - fragment view depth) / 0x5F4) against the scene's depth. 0x5F4 alone is not the switch. `VfxState.soft`, a depth copy per effect draw (ult.vfx.soft-particle). 0x994 = 1 / 3 are not decoded |
| stage box fade | 0x924 = 4, 0x928 bit 0x20, CSDP word 12: alpha x clamp(max over the axes of (abs(p - centre) - half) / word 12), the box being the stage's `render/render_param.prc` `effect_plane_param` (ult.vfx.stage-box-fade). Other 0x928 bits (1, 2, 3, 0x40, 0x80) are other custom shader switches, not decoded |
| refraction | 0x910 = 1: the scene behind, looked up at clip + warp (x 25, then / w, when 0x901 = 1; a screen offset when 0), half that in texture units; warp = (a, a) of sampler 0 when 0x900 = 1, else (2r - 1, 2g - 1) x a; x (0x100, 0x104) x the 0x680 curve (count 0x74); alpha x the other samplers' red. Colour 0x8F8 = 1: 2 x scene x masks x colour 0; 2: colour 1 + 2 (colour 0 - colour 1) x scene x masks. Drawn by `up_refract` (VFX_FB), one state and one mask per emitter, so draw the masks or the warp shows over the whole quad (ult.vfx.refraction-draw, ult.vfx.refraction-colour) |
| hit-stop clock | a fighter's own requests step by 1 / 44 while it is in hit stop (ult.vfx.hitstop-rate) |
| fighter scale | a fighter's request x fighter_param `scale` (ult.vfx.fighter-scale) |
| common effect colour | fighter_param `common_effect_0_r/g/b` is the set colour of SYS_ATTACK_LINE* / SYS_ATTACK_ARC* (ult.vfx.common-effect-colour) |
| quarter sheets | a sparkle texture that is one quarter of a symmetric sprite (`ef_cmn_flash03 / 04 / 06`, `flare00 / 01 / 03`, found from the decoded alpha) is drawn as four mirrored copies, sized key x 0x9C0 x request size, in every set (ult.vfx.quarter-sheet) |
| flat mesh rim | the shader's `smoothstep(0x5C8, 0x5CC, |n . v|)` fade is for solid models; a plane (thinnest bbox extent under 3 % of the widest) has none (`ult_vfx_mesh_flat`) |
| upright frame | 0x754 bit 24: world y up, turned about it; the request's rotation turns it after the joint's (ult.vfx.upright-frame) |
| skeleton billboard byte | bone entry +13: 8 the camera's rotation, 2 about the bone's y toward the eye; leaves only (ult.model.billboard) |
| half-float positions | G3PR `_p0` format 0x1505 (ult.eff.g3pr-half-pos); BNTX 0x0701 is R5_G6_B5_UNORM |

### Request frame and script commands

| feature | rule |
|---|---|
| request frame flag | EFFECT / EFFECT_FLIP's last argument: set, the offset is in the joint's frame (z forward); clear, (x along the facing, y, z toward the camera). The axes are the joint's either way, a rotation on mirrored models (ult.vfx.effect-frame-flag, ult.vfx.joint-axes, ult.vfx.proper-joint-frame) |
| request random ranges | the six arguments before the flag: offset and rotation within +- each |
| EF_FLIP_YZ | facing left: x offset negated, the frame mirrored in x with y turned over (ult.vfx.flip-proper); ZX / XY unchanged |
| raw `effect!(self, MA_MSC_CMD_..., ...)` | the dump's form for a command with no wrapper: the constant names the command, the macro's arguments follow it (AFTER_IMAGE3_ON = AFTER_IMAGE4_ON's first 26 arguments) |
| `sv_module_access::effect` | effect!(MA_MSC_EFFECT_*, ...): EffectModule through the lua stack (REQUEST_FOLLOW 2 returns the handle; REMOVE 1, SET_POS 3, SET_ROT 4, SET_SCALE 5, SET_VISIBLE 6, REMOVE_COMMON 7) |
| `EffectModule::req_common` / `remove_common` | runs the kind's script from `fighter/common/param/effect.prc` (the fighter's own script of that name, else common's) until removed |
| handle ops | `set_pos / set_rot / set_visible_kind / set_visible` move, turn or hide an effect a status code keeps by handle; a world-placed request's axes are the world's turned by the rotation |
| `is_exist_effect` | a live handle exists; 0 / -1 do not (one-shot life not modelled, ult.lua.fx-is-exist) |
| `*_WORK` commands | EFFECT_FOLLOW_WORK / OFF_KIND_WORK / WORK / DETACH_KIND_WORK / FOLLOW_RND_WORK take the effect from `WorkModule::get_int64(INSTANCE_WORK_ID_INT_EFFECT_KIND_*)`, written by the fighter's set-up from the costume (Cloud, Hero; Banjo, Bayonetta and Mii values not read) |
| `LAST_PARTICLE_SET_COLOR`, `LAST_EFFECT_SET_*` | tint, fade or slow the last request; arguments may be let-bound `get_float`. Inkling's ink colour comes from effect.prc `ink_effect_color[costume]` through FLOAT_INK_R .. B (ult.vfx.work-colour). Weapon scripts' LAST_* apply too |
| `LAST_EFFECT_SET_OFFSET_TO_CAMERA_FLAT(f)` | the last request moves f toward the camera: a followed effect's world z, a placed-once one's pos.z (ult.lua.fx-last-ops) |
| `EFFECT_FOLLOW_LIGHT` | EFFECT_FOLLOW's nine numbers then the dynamic light (flag, rgb, frames); the request is the follow request, the light is not drawn (ult.vfx.follow-light) |
| `enable_sync_init_pos_last`, `set_disable_render_offset_last`, `preset_lifetime_rate_partial` | read and marked, no effect |
| `remove_time(name)` | a soft kill (four frames) of the requester's effects of that name |
| `request_post_effect_line_circle` / `remove_post_effect_line` | a screen-space line per requester (damage_fly, critical_hit): logged, not drawn (ult.fx.post-effect-line) |
| `VisibilityModule::set_whole` | hides / shows the whole model from a status code, kept across statuses; from game scripts it is read, not applied (`SM_ULT_SCRIPTVIS=1`) |
| `EFFECT_BRANCH_SITUATION` | (air effect, ground effect, joint, ...) |
| `PLAY_STEP_FLIPPABLE` | (self, a, b): a facing left, b facing right |
| frame(N) clocks | in a motion-synced loop frame(N) fires one frame later than outside it and the loop restarts at the wrap (ult.vfx.sync-loop-frame). A frame(N) more than one frame behind relative / callscript waits does not wait; one frame behind sets the clock back (ult.vfx.wait-abs-back). A script restarts on a motion wrap only when it waits for the wrap (`wait_loop_sync_mot`); the same motion under a new status starts over (ult.vfx.wrap-no-restart) |
| `callscript` after a request | a sub-script is a modifier (colour, rate) the scanner inlines; its work arguments may come from effect.prc |
| unresolved / unbound | gradient (flare) textures outside hit effects are skipped by the particle path; `EFFECT_GLOBAL` (camera-space cut-ins, final-smash backgrounds) is unbound |

## The evaluator's scope, the emitter animations and the roster sweep

Every request's sprite and model emitters are drawn by `ult_vfx_ptcl.inc` (`up_scope`). `SM_ULTFX_PTCLOLD=1` and `SM_ULTFX_PTCLSTEP=1 .. 3`
select earlier scopes for comparisons. The hand-made draws ahead of the evaluator (smash flash, jump ring, cliff catch, reflector, shield damage,
crown, KO star and streaks, muzzles, the Hadoken ball, weapon bodies, Link's boomerang meshes) are untouched.

| feature | rule |
|---|---|
| emitter animations | attribute sections after the record, keyed on the emitter's clock, each replacing one field: EASL particle size (at birth), EAC0 / EAC1 / EAA0 / EAA1 emitter colours and alphas, EAET / EAER / EAES emitter translation / rotation (degrees) / scale, EATR rate, EAPL life, EAOV / EADV speeds, EASS volume scale; 4877 sections in 94 packages (ult.vfx.emitter-anim) |
| the clock of a logged draw | buffer 10 word 8 counts ticks x rate; a logged frame is not a tick (ult.vfx.draw-log-clock): read an effect's age from the clock word, not from the logged frame number |
| field sections | order after the velocity step: FCOL, FRND, FRN1, FMAG, FSPN, then FCLN, then a custom callback. FSPN spin, FMAG magnet, FCOV convergence, FPAD position add (ult.vfx.fields) |
| FCLN (curl noise) | vel += power x the curl table's vector at speed x the emitter's clock + pos x scale + offset; byte 0 bit 0 trilinear, byte 1 bit 0 offset x the particle's first random, byte 2 world space; +0x4 speed, +0x10 power, +0x1C scale, +0x20 offset. The table (32^3 cells of three signed bytes / 127) is read at run time from the user's own already-extracted 13.0.2 `exefs/main` (`$SM_ULT_EXEFS` or beside data.arc; `ult_exefs.h`), CRC-checked; without it the field is skipped. 281 sections: aura sparks, Final Destination's backdrop, Bayonetta's butterflies, Sephiroth's fire (ult.vfx.curl-noise) |
| FRND (wave) | pos += amp x (W(b) - W(a)), W a four-octave sine sum (4, 3, 2, 1.5 over 0.6, 0.42, 0.23, 0.15), a = (t + r x T) x 2 pi / T, b = a + 2 pi / T; +0x4 amp, +0x10 T (int), byte 2 t under the drag. The 3-D kind and the animated amp are open (ult.vfx.wave-field) |
| FCOL (collision) | plane on the emitter's y (word 1), bounce (2), count (3), friction (4) (ult.vfx.collision-field) |
| plug-in sections | EP01 one ribbon through the emitter's particles; EP02 / EP03 one ribbon per particle through its own last places; EP04 is not a ribbon (particles wrapped in a box) (ult.vfx.stripe-kinds) |
| EP01 (10 words) | 0 wing kind, 3 = 0 the emitter is the head, 4 divisions, 6 / 7 head / tail alpha. Points newest first; width the particle's size x the request's (ult.vfx.stripe-join) |
| EP03 (33 words) | 0 wing kind, 6 places kept (float), 8 / 9 head / tail alpha, 10 divisions, 23 / 24 head / tail width; age + 1 points while the particle lives, dead, the head stands and the tail runs out a point a frame (ult.vfx.stripe-history) |
| ribbon vertices | per cross-section two vertices: (centre in the world, +- width), (the line's step, v = index / (n - 1)), index; each half the width along normalize(to the eye x the step); alpha = lerp(head, tail) x the set's. The centre line is a Hermite spline, tangent half the step between neighbours (ult.vfx.stripe-spline) |
| ribbon wings | EP word 0: 0 camera, 1 step x y, 2 y, 3 normalize(B (2 - s) + A s); the axis is per point in the game (ult.vfx.stripe-wing) |
| child emitters | an EMTR in another's child chain (header +8): one run per particle of the parent, on its place, from floor(life x 0x7F8 / 100) frames into its life until it dies. Inherit block 0x7D8 .. 0x7EF: 13 flag bytes (velocity, scale, rotation, colour scale, colour 0 / 1, alpha 0 / 1, draw path, before the parent, alphas every frame, parent's particles) then the velocity and scale rates; velocity, rotation, colours and alphas are applied, not the scale (ult.vfx.child-emitter, ult.vfx.child-inherit) |
| custom sections | CSDP = fragment buffer 13 (32 floats): word 12 the stage-box fade, word 0 a switch in 17 programs; CADP 0x38 a point light on flare emitters: not drawn (divergence ult.vfx.custom-params) |
| weapon request frame | a weapon's request has the facing's turn as its frame (z along the flight), followed or placed once (ult.vfx.weapon-frame) |
| weapon stretch | Fox's bolt: set scale z 0.6225 a tick to 3, the set 2x that behind the bolt; Falco's 0.4089 and 3.5x; Wolf's none; Thunder's bolt sits on its "end" joint (ult.vfx.weapon-stretch, ult.vfx.thunder-end-joint, ult.vfx.wolf-bolt) |
| hit sets' models | drawn from the record like any set's (ult.vfx.hit-set-models) |

Method notes: a section tag in the executable is a `mov` / `movk` pair of its four characters (`FCLN` is 0x4E4C4346); the set's matrix, size and
colours are in the draw's constant buffers (vertex buffer 9 words 4 .. 11 name the emitter, buffer 10 words 0 .. 7 the set colours, 13 .. 15 the
request size, 16 .. 27 the set matrix; fragment buffer 13 is CSDP).

**Roster sweep.** `SM_ULTFX_BOUND=FILE tools/dev/smdev.py fuzz ultimate --audit --seeds 1` logs each evaluated emitter that passes a bound: more
than 48 live particles, one particle wider than 90 units, or a summed alpha-weighted area over 12000 (additive) / 40000 square units. Most flagged
emitters are large by design (KO blasts, teleport beams, 64-ray spheres of volume kind 6, ground glows wider than the screen). After a change to the
evaluator, run the sweep and diff the worst lines (`sort -u` on set / emitter): a new line is a blow-up. A `size-big` row on a model in
`fxdrawdiff` is a candidate, not a finding, until the instance's size attribute is compared with the record's base: the game's side of a model
emitter is 96 vertices spread over its vertex range, so a spiked star reads small.

## Hit effects

| feature | rule |
|---|---|
| hit sets' frame | SYS_HIT_CUT, its shock, SYS_HIT_NORMAL_SHOCK, the sting / pierce, hammer and scythe sets: (0, -pi/2 f2, -a f2) from the hitbox angle, or, after `AttackModule::set_attack_reference_joint_id`, the joint's axis lerped 0.4 toward the contact, laid at 105 degrees from up (ult.vfx.hit-dir; `ult_hitdir.c`) |
| hit-set size and class | clamp(b + a d, min, max), d before the 1v1 multiplier; S / M / L by the size from battle_object.prc tables (0.037, 0.52, 0.5, 1.1, 0.7, 1.0) and (0.04, 0.45, 0.5, 1.3, 0.8, 1.2) for fire, elec, ice, aura, purple, magic, taiyo_hit (ult.vfx.hit-size-table; `hit_req_size`) |
| hit sets' place | contact + `hit_effect_rand_ofs` (2, 2, 0) x U[-1, 1) per axis, rush 7, 7, none for cut / sting; the draw is ours (the game's effect RNG is not kept) (`ult_vfx_hit_rand`). The contact is the hit loop's pair contact, a swept sphere's or a capsule's rule against the hurt capsule, not the hitbox sphere's surface (ult.vfx.hit-contact) |
| optional hit effect | `AttackModule::set_optional_hit_effect`: the effect besides the set, at the set's place, unturned, size 1 (ult.vfx.optional-hit-effect). `set_optional_hit_sound` is unbound |
| a weapon with no hit set | Cloud's Blade Beam hits cutup yet asks only its own hit effect, and only on a hit (ult.vfx.weapon-no-hit-set) |
| ATTACK's 27th argument (disable_hitlag) | a hit of such a box asks no hit set; the attribute's damage effect still repeats (`ULT_HBF_NO_HITSET`) |
| pummel spark | one set per pummel, the attribute's |
| script shields | a hit on a status script's shield (MA_MSC_CMD_SHIELD_ON) asks SYS_GUARD_MARK only, no SYS_SHIELD_DAMAGE glows (those are the guard bubble's) |
| attr variants | `collision_attr_sting_flash` takes the sting set; curse_poison and the Hero's poison have their own sets (`attr_effect`) |
| purple repeats | SYS_DAMAGE_PURPLE repeats 2 / 3 after a flinch, 12 after a launch, none for multi-hits (open; fixed 12, ult.vfx.purple-repeat) |
| dash grab | CATCH_DASH_PULL asks SYS_CATCH as CATCH_PULL does (ult.vfx.dash-catch) |
| request sizes as logged | shield break SYS_HIT_ELEC and SYS_DAMAGE_PARALYSIS at 1.0 (ult.vfx.request-size-as-logged) |
| KO effects | `sub_dead_uniq_process_init` reads IW_FLAG_DEAD_AREA_OUT: SYS_DEAD at the dead place, else SYS_DEAD2 at virtualcenter (ult.dead.area-out; `ko_check`) |
| trail blend | AFTER_IMAGE ribbons are light added over the scene (ult.vfx.trail-additive); one trail per first edge joint, AFTER_IMAGE_OFF fades them all |
| sword-light strips | EDGE_SWORD_LIGHT3's swordlight* are mesh emitters (a strip along the blade scrolled with grade06), drawn by `pbnd_mesh`; the blue haze is HDR bloom, open (ult.vfx.edge-swordlight-mesh) |

## Weapons, articles and models

| feature | rule |
|---|---|
| weapon effect scripts | `effect_<motion>` of the agent `<fighter>_<article>`, picked by the weapon's motion list, else `effect_<motion without underscores>` (`ult_article_effect_script`); a hand-made `kWeapons` row keeps its row unless it sets `keep_scripts` (a row without it silently replaces the weapon's scripts). A weapon with no motion is in REGULAR: `effect_regular` runs (ult.vfx.weapon-regular-fallback). A weapon started by its game script's name keeps the plain motion name (ult.vfx.weapon-game-motion) |
| weapon body from C++ | an effect on the weapon's top from its birth with no script (`kWeaponBirth`); an unlisted script run at birth (`kWeaponBirthScript`); owner C++ bursts (Thunder's bolt births) |
| weapon effects on joints | EFFECT_FOLLOW on a joint of the weapon's model stands on that joint (`art_joint`, joints sampled in `load_wpaths`); a `joint` other than the top on a port -1 request needs them |
| weapon work values | a weapon's status code and scripts test its own work (LIFE, BOUND_NUM, FLAG_HIT, FLAG_COMMAND, Ground.is_touch). `ult_wpn_work` serves an interpreted weapon's work, else `kHandWork` names the hand port's field holding the value; `SM_ULTFX_WFXWORK=1` prints them per record. A removal the port makes within its tick leaves no record of the touch or life end: write the condition on the last record ("LIFE<=1") and place with `WFXF_STEP` |
| weapon status-code rows | `kWfxRows` (`ult_vfx_wfx.inc`): `WFXO_DETACH_ALL` (followers stop following and play out where they are), `WFXO_DETACH` / `WFXO_KILL` by name (a `!` suffix is "unless the next status is X", `"FLY!STICK"`), `WFXO_REQ` (bursts and vanish smoke at the weapon's place, `WFXF_NOHIT`), `WFXO_FOLLOW`, `WFX_ENTER` (a request on entering a status), conditions on work ("<WORK><op><n>", `&` joins two terms, `+` rose since the record before), `WFX_EACH` (every frame), `WFXF_FLOOR` (the floor under it), `WFXF_INK` (the owner's ink). Names of shared weapons (`WN_LINK_*`, Dark Pit's arrow Pit's) and unnamed statuses by value (`"#65"`) are in `.pre`; `SM_ULTFX_WFXDBG=1` prints each row's value |
| late / bounce rows | `UvWeapon.late` / `late_by`: a request n ticks after the weapon is made; a `bounce_touch` weapon asks its burst only when the fall before the touch is 0.6 or more |
| a weapon's request must come from a live weapon | `fxreq_spawn` drops a request whose entity is gone: ask a tick earlier. Hand-ported natives emit through `ult_fxreq_emit` |
| weapon scripts' own frame | a weapon's sound scripts run on the weapon (port -1): frame(N) plays N ticks after the motion starts, so the thread gets the weapon's frame - 1; `weapon_op` reads work through `ult_wpn_work`; IS_RANDOM reads 0 (ult.audio.weapon-se-random). Hand-made weapon sound rows (`ult_sound_native.c kRules`) are only for what no script plays: REG_LANDING_SE, the status code's play_se and C++ |
| motion-follow articles | an article made with the fighter and never removed whose motion list carries the owner's motion names shows exactly while its list holds that kind, laid out in the owner's model space (Simon's whip; `kFollow`; candidates from `tools/ult/ultartfollow.py`). `fx_only` follow articles run their agent's effect scripts by the owner's motion kind and frame while the article exists (the grapple beam; ult.vfx.follow-fx-only) |
| held articles | a posed article's meshes show by its motion's visibility tracks; held ones attach by the link rule (`kLinked`: the link joint sits on the owner's joint at its rest place and turn, ult.model.link-turn); held articles' effect scripts of the owner's motion kind run (`derive_held_art`) |
| model by the agent's folder | a weapon with no row is drawn from `fighter/<owner>/model/<article>` of its lua agent, at its place, playing its motion, +z along the facing (ult.model.agent-folder; `kNotAgentModel` lists the exceptions). A turn the status code gives (the Crash Bomber's drill) is `kUpForward`; an article the status code turns reads the sim's angle (ult.simon.axe-roll). Items a special makes draw from `item/<kind>/model/body` (ult.model.held-items). The Wild Gunman is one figure of five picked by the sim's kind and the status (ult.duckhunt.gunman-model) |
| articles the sim does not make | the Belay's rope is a joint chain laid between two joints (`ult_draw_ropes`); the Grapple Beam's chain laid from the gun to the ledge (ult.tether.beam-draw); article agents' effect scripts run for follow articles regardless |
| a model that is its owner | Photon Edge's clone is the owner's body in the clone's clip at alpha 0.4 (ult.elight.bunshin-model) |
| scripts a hand-ported item reads | an item's compiled scripts (`effect.lc` / `game.lc`) carry its effects and its boxes' sound args; each item builder sets `Hitbox.sound` |
| Kirby's copies | a weapon made by a fighter not its module's is the donor's kind and agent: its scripts and model folder are the donor's (`add_kirby_copy`, ult.kirby.copy-weapon-scripts); held articles by `FIGHTER_KIRBY_STATUS_KIND_<DONOR>_SPECIAL_N` (ult.kirby.copy-held); copy-only natives and donor set-up values are sim natives. Every per-fighter lookup keyed on the entity's character must be checked against the agent's module (`ult_article_agent`, `ult_kirby_donor`) |
| `ArticleModule::add_motion_partial` | the owner's game script lays a partial motion over its article (the Aegis's to_open / to_close; ult.eflame.esword-open); the owner's game script is read presentation-side (`ult_scan_partial`) |
| sub-fighter script variants | a partner body (Nana) runs `<category>_<motion>_nana` where its module has one (`load_scripts`, `ult_hash40_append`); the partner's turn is a yaw in `pose_root` |
| open | linear gradient sprites along a joint on a weapon's own glow, the Limit-gauge / effect-model handles, sizes of the ink splash sprites, Star Bits' and Sonic's spring spin, Kirby's own copy props, calls in weapon main loops that need work values no port keeps |

## Sound-side rules

| feature | rule |
|---|---|
| sound scripts' conditions | `get_float` / `get_int` / `get_int64` compared with a constant (`ult_sound_script_op`); `get_value_int(SO_VAR_INT_HAVE_ITEM_KIND)` reads the held article's kind (other SO_VAR_INT keys read 0); instance floats a specializer keeps are set per fighter in `ult_game.c` |
| catch-up | on an inherited motion change the skipped frames' commands do not play |
| hit sounds | every attribute reads the game's own table (`ult_audio.c kHitSe`, ult.audio.hit-se-table) |
| nested wrappers in the log | play_landing_se / play_down_se / play_step log a nested play_se at n + 1: one sound (ult.audio.nested-wrapper-log) |
| `.nus3bank` container tones | an empty `.nus3audio` entry is a random (kind 3, weighted children) or layered (kind 1, all children) tone of the bank (`ult_nus3bank_tree`, `ult_tonetree_resolve`); `ultimatesim --sfx-out` shows `frames 0` for the unresolved ones |
| victim motion lines | a held victim's line names a clip of the holder's list with the same hash, played on the victim's skeleton while held (ult.motion.holder-clip) |

## Per-fighter checklist

Repeatable for each fighter; additions come from the features above.

1. **Articles first.** `tools/ult/ultartmodels.py <fighter>` lists weapons the sim makes with a model folder and no draw path (`--all` shows how
   each is drawn); `tools/ult/ultartfollow.py <f>` finds follow articles. One app frame of the fighter idle shows whether its held weapon is there.
   Weapons whose hand offset equals minus a model joint's rest place (`ultmodeltool --fighter OWNER/ARTICLE --meshes`) are links.
2. **Requests.** One headless Eden session of the fighter's scenarios with `--fxlog --soundlog` (a `sp_<f>_moves_fx` scenario with the normals,
   aerials and taunts in a row, the specials, throws, and one per owner note). A scenario that the suite runs with an env (`ULT_LUA=all`,
   `ULT_LUA_SPECIALS=all`, `ULT_ARC`) is another match without it: `tools/ult/ultfxinv.py <f> DIR --md table.md` runs the suite's command per
   scenario; run it with `--port 1` too (hit sets, pummels and the victim's damage effects are filed under the victim's port).
3. **Read the missing / only-ours columns by feature, not by move.** For every missing name, grep the fighter's ACMD for the line that asks it: an
   unbound macro is a format feature; a request at t -1 is permanent; a port -1 request in no script is C++ (check the weapon's model folder);
   an `_s` / `_l` or `001` / `013` pair of one family is a resolver or a work-value condition; an "only ours" request every frame is a native
   returning 0 (`is_exist`). `ultimatesim --lua2cpp-trace` shows every native a status called.
4. **Count the feature over the roster before changing a rule**: `grep -o 'macros::NAME' *.acmd | sort | uniq -c`, `ulteffecttool PKG raw` over the
   roster; a flag on half the handles is not a per-effect switch. Write the rule as a function a synthetic-record test can call.
5. **Audit.** `smdev fuzz ultimate --audit --fighters <f>` (use `SMDEV_BUILD` on your own build): its unbound causes are format features.
6. **Sim differences behind a "missing effect".** `tools/ult/ultdiff SCEN --open`, and compare the status runs: a copy or fighter that stands in
   its first status shows as dozens of "game only" effects. `ULT_LUA_CALLTRACE=1` prints `missing native` for a lua status that faulted.
7. **Draw layer.** `SM_ULTFX_DUMP=<emitter>` prints the record words; `ulteffecttool PKG meshes` (is it a mesh, which model, "(none)" means the
   model is not resolved; `SM_EFF_MESHDBG=1` says why) and `PKG verts`, `PKG opaque`, `PKG secs HANDLE`, `PKG attrs`, `PKG kids`; `SM_ULTFX_SETONLY=<handle>`
   (case-sensitive) with `SM_ULTFX_DBG=1 SM_ULTFX_LIST=1` isolates families. If the requests match, the gap is the draw layer: frames, one move at a time.
8. **Frames.** Eden `--gpu --shots DIR --shot-ticks A-B --shot-ms 2500` against the app's `SM_SHOT_WORLD=1 SM_DEMO_SCRIPT=... --shot-at` with
   `SM_MATCH_CAMERA` close on the fighter (the game's camera looks down about 9 degrees: put the eye `dist x tan 9` above the target before
   judging a ring or disc). The demo script needs the scenario's sticks x 127. The app's `--shot-at` world tick is not always the trace tick
   minus 221: pair frames by the fighter's state. Replay only the move's inputs when later moves play out differently.
9. **Tracing a record field.** `EDEN_DRAWLOG_DETAIL=1` with `EDEN_DRAWLOG_FS=<hashes>` on a 20-tick span; take a wide `EDEN_DRAWLOG_FROM / _TO`
   (the boot's frame offset varies) and find the request by the emitter's clock word. The game applies a request on the record after its log
   tick: the fighter's position of tick t + 1 places a request logged at t. Test any "this handle loops" hypothesis on a second handle of the same flag.
10. **Record**: a claim per rule, a `vfx_rules` / `ultimate_vfx_rules` case per record rule, a `tools/test_ult_notes.py` row per log rule, the
    format features here.

Strays are usually adapter causes found by the per-tick diff, not evaluator rules: a stray far from its owner, look at the instance's tag (`ent`,
`art`, `org`); an origin on another fighter's place is entity 0, (0, 0, 0) a detached instance never placed; a weapon's effect that lags or
stretches, compare the set block's translation and scale words with the weapon's traced place tick by tick first. Drop the game's rows within two
records of a trace's end in any comparison (later requests are filed under the last tick).

## Known gaps

Open format questions, none blocking a port: the loop flag 0x100 (on about half the handles, one-shots included; not a loop switch); the
per-emitter field that keeps a followed handle alive past its emitters' lives; emission by distance; sizes of camera-facing flash models; the
mesh effect shader's second-sampler combine on fighter meshes; wing kinds and extra samplers of ribbons; child emitters' later emissions;
gradient glows and the HDR bloom; SYS_DIRECTION's arrow (its model id is unresolved); SYS_CROWN's emitters; the hit sets' size on electric
hits; Photon Edge's clone tint; the Blazing End's upright spin; weapons the sim does not make (Hero's fireball family, Min Min's beam, Robin's
Thoron, Joker's Eiha); `EFFECT_GLOBAL`.
