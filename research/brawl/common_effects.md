# Brawl: effects the whole cast shares (dust and friends) — research, 2026-10-20

No code changed. Sources: `brawltool` over all 39 vanilla fighters' subaction and common-action scripts (static count), `tools/fxrec.sh` on 26 scenarios (the game's effect requests from the Dolphin probe against ours), and headless app runs. Scan script and raw results were under /tmp/smashengine/fxdust*, not kept.

## 1. Where the dust comes from

Almost all of it is **script-driven**, from every fighter's own data, and goes through ef_common (file 0; `External Graphic Effect` 11 00/01/02, id = EFLS index):

| ef_common id | name | fighters | sites | where (Mario's data as the example) |
|---|---|---|---|---|
| 10 | DashSmoke | 39 | 272 | Dash subaction |
| 26 | RunSmoke | 39 | 181 | Run, every 7th tick (loop) |
| 28 | TurnSmoke | 34 | 64 | Turn, TurnRun |
| 27 | JumpSmoke | 38 | 78 | JumpF/JumpB takeoff (follows the fighter) |
| 30 | JumpAerial | 31 | 61 | air jump |
| 49 | StepJump | 38 | 76 | |
| 8 / 7 | LandingSmokeS / LandingSmoke | 14 / 10 | 20 / 16 | LandingLight / LandingHeavy (the other fighters put theirs in the common landing action) |
| 11 | DownSmoke | 38 | 114 | Down* subactions; model-only entry 9 on DownBound |
| 33 | AttackSmoke | 39 | 182 | attack subactions (smashes, dash attack, tilts that skid) |
| 39 / 40 | HorizontalSmokeA / B | 39 | 60 / 125 | |
| 37 / 13 | ActionSmokeV / H | 15 / 10 | 27 / 20 | |
| 16 / 17 | SmashFlash / S | 39 | 364 / 335 | smash charge flashes |
| 20 / 21 / 22 | Shield, ShieldSmoke, ShieldDamage | 39 | | |
| 45 / 46 / 47 / 95 / 31 | Piyopiyo, Piyo, Sleep, Screw, CliffCatch | 39 | | stun, sleep, screw attack, ledge grab |

Fighters' own effects (their ef_<name>.pac, `Graphic Effect` 11 1A/1B) are separate and not counted here.

## 2. What we already do

In 26 scenarios (Fox/Marth/Mario/Pikachu/Snake/Ike/Kirby/Lucas/Ness: movement, jumps, landings, rolls, ledge actions, smashes, shield, shield break, down, DI) **every script-driven common effect spawns on the same tick as the game's and with the same attachment**, and slot lifetimes agree to one tick. They are drawn in the app (entry landing shown in a screenshot at 4 ticks after the touch-down: dust puffs and the burst of the entrance's HitNormal). No "not played" events.
Our matches miss only:

## 3. What the game spawns from code (not scripts) and we don't

| id / script | name | caller in the game | seen in |
|---|---|---|---|
| ef_common 12, `reqContinual` | FlyrollSmoke: the tumble smoke trail | `initNormalDamageCommon` of DamageFly | hits_di_down |
| 32 | GuardMark: the shield's hit mark | `soEffectModuleImpl::notifyEventCollisionShield` | hits_shield |
| 23 | Dead: the KO burst | `ftStatusUniqProcessDead::initStatus` | KOs |
| 98 (model) + `reqCommon` script 33 | rebirth platform halo | `ftStatusUniqProcessRebirth` | rebirth |
| 4 HitElec at node 62 | shield-break fly spark | `ShieldBreakFly::initStatus` | hits_shield_break_mario |
| `reqCommon` script 24 / 29 | the fighter's own common-effect scripts at Fall / Damage init (contents not read) | `ftStatusUniqProcessFall/Damage::initStatus` | sp_captain_kick_wall, hits_shield_break |
| `reqScreen` index 1 | screen effect | `reqEffectScreen` | hits_shield_break |
| `reqCommon` script 0 | at every collision change (air to ground and back): spawned nothing in the game's rows | `Fighter::notifyEventChangeCollisionHit` | |
| `cmReqQuake` | camera quakes (Falcon's strong moves, KOs, blasts) | fighter code | several |

The old scope note counted 48 `soEffectModuleImpl::req` call sites in game code; the seven above are the ones the scenarios reached. The call-site list for the rest (wall bounce, tech, floor bounce, ledge, item pickup...) hasn't been walked.

## 4. So why does it look like the dust is missing?

The data says the spawns exist, so the missing piece is likely one of:
1. **Look**, not spawn: the dust is drawn with the headless renderer's blending, particle counts and density (`brawl.art.effects-partial` says the smoke density and timing differ from Dolphin by about a tick; compositing/blend modes are unfinished: effects_gap group e). A soft grey puff with wrong alpha or additive blending reads as "nothing" next to the game's.
2. **Scale and anchoring**: the scripts' `scale` argument and where a node-attached smoke trails (JumpSmoke follows the fighter, landing smoke is world-placed): untested against frames.
3. The user's case is one of the **game-code** list above (the tumble trail, the shield mark, KO) rather than a landing.
Not verified: no Dolphin frames of landing/dash/smash dust against ours exist (every earlier check was on spawn id, tick, life).

## 5. Suggested next work
1. A frame-by-frame comparison for the dust family (Dolphin frame dump of Mario/Fox landing, dash start, jump takeoff, run, turn, down, smash with a ground sweep vs `--shot-at` frames of ours; the probe's frame dump is 4:3 anamorphic, stretch before comparing). Names which of 2 and 1 it is.
2. Add the game-code list in section 3 as sim events (`brawl_art_effect` style emitters from the status init), highest value first: tumble smoke trail, shield GuardMark, KO burst, rebirth halo. Each has its caller and tick from the probe.
3. Walk the remaining `soEffectModuleImpl::req` call sites with `tools/fxrec.sh` on tech, wall bounce, floor bounce, item and ledge scenarios (a few new scenarios) and add the results here.

## Findings (2026-10-20, agent "dust")

**Cause of "the dust is missing": not scale, not blending. The app never started the effects.** Every dash, run, turn, landing, down and attack smoke (ef_common 7, 8, 10, 11, 26, 28, 33 ...) is requested by PSA `11 1A/1B/1C` (the by-ground-material requests, `notifyEventAnimCmd` types 26/27/28). The sim emitted them as events 0x111A..0x111C and `tools/fxdiff.py` counted them as matched spawns, but `brawl_vfx.c v_want` accepted only 0x1100/1/2, 0x1115 and the hit fx, so **none of them was ever started** (`--fx-life-out` showed no `vNew` for them: only 5 of the 15 spawns in `tests/brawl/dust_mario.txt` had a life row). Section 2 above ("we already do it") was a spawn-diff result. Only the entry landing (11 00) and the jump smoke (11 01) were drawn. Fix: accept 0x111A..C and start them like 11 02 (world, at the node, no follow). Claim `brawl.fx.material-effects`.

**After the fix** (game frame at tick T from the probe, ours at session tick T+29; `$SM_CACHE_DIR/dust/sheets/dust_game_before_after.png`, rows: dash, turn, jump, landing, smash, taunt landing; columns: game, before, after): dash and landing smoke match the game in size, position and shape within a tick (landing crop at 3 ticks: same puff radius, same streak count). **Scale is right.** Probe: scale 0.9 / 1 as the scripts ask, `ecNew` scl = scale, world placed, `ecNew pos` = the fighter's feet + (0, 0.01, 0). Lifetimes of the emitters are 3-7 ticks short for dash, turn and attack smoke (divergence `brawl.fx.dust-life`), the landing smoke is within a tick.

**Mario's notes**: the down taunt's dust is `LandingSmokeS` (11 1B, tick 506 of dust_mario) at the landing inside the taunt: a dropped 111B event (fixed). His side special (cape) spawns **no dust in the game** (rows: Supermant1/2 and a model effect only, all matched), so the note is the cape's own effects or the taunt; nothing missing in the dust path.

**Added from game code** (spawn tick, place and lifetime verified with the probe, `tools/fxrec.sh hits_di_down sp_captain_kick_hit hits_lucas_fsmash ...`): the tumble smoke trail (claim `brawl.fx.flyroll-smoke`: reqContinual id 12, node 11, a puff every 5.0 units of the node's path: same ticks as the game for 29 puffs) and the KO burst (claim `brawl.fx.dead-burst`: ef_common 23 world placed at the clamped KO place, z 270 at the left line, 0 at the bottom; matched in 5 scenarios). New helpers `brawl_gfx_world` / `brawl_gfx_continual` (brawl_psa.c), presentation `trails_step` (brawl_vfx.c).

**Not done** (divergence `brawl.fx.game-code-effects-missing`): GuardMark (32), rebirth halo (model 98 at (0,150,0), scale 0.95-0.97, by `attachEffect@ftStatusUniqProcessRebirth` + script 33), shield-break spark, the screen effect and quake; the material table; the diagonal-exit turn of the KO burst; why the game stops FlyrollSmoke after x -194 (ours goes on to the KO). One more extra: Mario's dash cancelled into a smash on its 4th tick spawns a DashSmoke in ours the game does not (`brawl.fx.script-tick-of-status-change`).

## Findings (2026-10-20, agent "wolf-fx")

Wolf's moves were run through `tools/fxrec.sh` (34 scenarios: `tests/brawl_fx/wolf_*`, `sp_wolf_*`): every spawn matches except the items in divergences `brawl.wolf.*`, `brawl.fx.cliff-wait-flash`, `brawl.fx.dash-smoke-life`. Fixed this round: PSA `11 19` (Reflector Start), the blaster beam model (entry 4, loop policy), the reqNode scale (slash / Flash glow overscale), the Reflector ring's period and phase, hit shake kind by situation, HitNormalB, the KO hit flash, endless follow emitters ending with the status. Bugs seen outside the task: Wolf's jab chain (second A press not taken, `brawl.wolf.jab-chain-input`), the app draws a red hitbox outline around the laser in demo shots.

## Findings (2026-10-20, agent "dust2")

**Dust lifetimes were an RNG bug plus a one-tick tail, not an emitter rule.** The game draws every emitter's random numbers from the MSVC LCG (high 16 bits), seeding each emitter from the effect system's global generator when the resource's seed is 0 (all of ef_common's); ours used another LCG and gave the temporary emitters of one parent the same seed, so DashSmoke's four res-68 child bursts shared their draws and the effect ended 3-7 ticks early. A slot ends two ticks after its last particle (probe `ecPt` rows: ecEnd - first zero-particle tick = 2 for 10 effects), ours one. After the fix the deterministic effects are exact (RunSmoke, SmashFlash, JumpSmoke, AttackSmoke) and the random ones agree in distribution over a corpus of 104 scenarios (n=916, mean ours - game -0.5 ticks, was -1.3). Claims brawl.fx.emitter-rng, brawl.fx.slot-tail; divergence brawl.fx.particle-rng-draws.

**Per-material effects** (claim brawl.fx.material-table): the stage archive's SCLA is read and applied at the event (brawl_psa.c). 64 of 74 stages share one table; only materials 10 (123/124 replace the script's), 13 / 18-21 / 25 (nothing), 14 (adds ef_common 128) differ from the default. Stages with those floors: Jungle, Delfino, Pokemon Stadium 1 (10); Metal Gear (13); Summit, Pokemon Stadium 2, Target Smash 4 (14); Target Smash 3 / 5 (18); Plankton (21). Verified on Summit with tests/brawl_fx/mat_ice (IceLanding + LandingSmoke at the landing; equal tick, place, life).

**FlyrollSmoke stops when the launch speed drops under IC 3281** (about 3.94; execNormalDamageCommon removeContinual); it is also not requested at all below it. Puff counts equal the game's in hits_di_down (28), sp_ganon_punch_hit (9), sp_luigi_jump_sweet (5). **KO burst**: rotation and scale from getDeadEffectRotZ (side, corner band IC 3300, scale IC 3301): left 270, right 90 (code), bottom 0, bottom-left corner 324 degrees and 1.2 (seen: Falcon kick and punch), burst placed at the bottom line - 0.01 for every fighter. The extra DashSmoke on a cancelled dash was already fixed by the Ike merge (gfx after the transition check).


## Particle survey: what the game's REFF files use (2026-10-20, agent "ptcl")

`build/brawlefls ISO --survey [-v] [FILE...]` prints one row per REFF emitter reachable from an EFLS entry (through child curves) of ef_common and the 35 fighters' effect files: draw setting (particle type, assist, direction, axis, blend type / src / dst, flags, TEV stages), emitter form, textures, the curve kinds ("p3:11" = particle track type 3 kind 11, "e3:73" an emitter track), and with `-v` texture names, the indirect matrix and the decoded textures' alpha. 1684 emitters, 1662 reachable. (The script that aggregates it is not kept: group the columns.)

| Feature | Emitters (files) | Our renderer |
|---|---|---|
| particle type 3 billboard (assist 0 normal 1194, 2 directional 51, 1 y 17) | 1262 (36) | done |
| type 4 directional (assist 0: 282, 1 crossed: 64) | 346 (33) | done |
| type 2 free quad | 54 (14) | done |
| **types 0 point, 1 line, 5 stripe, 6 smooth stripe** | **0** | not needed: the game's data never selects them (claim brawl.fx.no-stripe-types) |
| lighting mode, fog flag, indirect target stage | 0 each | not needed |
| blend type 1 / src 4 dst 1 (additive) | 1056 | done |
| blend type 1 / src 4 dst 5 (alpha) | 598 | done |
| blend type 3 SUBTRACT (the DarkFlash layers) | 35 | done now (claim brawl.fx.subtract-blend); before, drawn as alpha blends |
| emitter forms: 9 point 939, 8 sphere 358, 0 disc 268, 7 cylinder 80, 5 cube 9, 10 torus 6, 1 line 2 | | done (torus as a disc) |
| curves: colour / alpha 0-7, size 10, scale 11, rotate 12, flipbook 14-16, texture SRT 17-25, child 26 | all | done |
| field 32 gravity 274, 33 speed 387, 38 spin 27 | | done earlier |
| **field 34 magnet 3, 35 newton 6, 36 vortex 10, 39 random 14** (info sizes 20 / 24 / 28 / 12) | 3 / 3 / 7 / 9 effects | done now, from the lift, not seen in a frame (claim brawl.fx.fields) |
| emitter tracks 64-73 (params, scale, rotate, translate, speeds, emission) | 79 emission (19 files), 59 / 30 / 18 / 16 / 8 / 5 / 2 others | done |
| second texture layer (tex2, 3 TEV stages): the smoke family (smokeB + smokeD: dash, landing, flyroll, bound, down, shield, erase, item arrival smokes) | 53 (15) | **not applied** (only texture 1 is drawn) |
| indirect texture with a real texture (Koopa's breath and fire, water ripple / splash, Wario's smell, Ganondorf's entry ...) | 35 (14) | **not applied** (the warp is ignored, the texture drawn flat) |
| **frame-buffer ("FB" texture + projected + indirect)** | **21 (7)**: DamageHadou, DamageShien, BombE (ef_common), Kirby / Dedede Inhale, Fox Illusion, Falco Vision, Meta Knight's mantle, Lucario's Aura Sphere / Hakkei / Shadow Clone | done now as a renderer op (VFX_FB, claim brawl.fx.fb-particles); the effects are subtle |
| draw-order flag (0x800: youngest first) | 4 | done |

Where the "stripe / line / point / lighting / fog" list in the earlier divergence came from is unknown (they are enum members of nw4r::ef, not features of Brawl's data). F.L.U.D.D.'s ribbon is therefore not a particle: see the Mario divergence. The multiply "DarkFlash" suspicion of the Ganondorf dive notes (blend factors 2 / 0) was a misreading: the factor pair is ignored for blend type 3 (subtract).

### How the FB particles work (as built)

`vfx_draw.h VFX_FB`: the renderer copies the viewport when it reaches such an op (`vfx_gl.c fb_copy`) and the fragment shader samples that copy at its own screen position moved by the warp texture (`tex3`, uv set 3) times `fb_k` (the draw setting's indirect matrix element x 2^exponent x `kFbWarp` 0.04 in `brawl_ptcl.c`), colour mix(env, prim, scene), alpha the mask texture's (`tex2`, uv set 2). Without a GL (headless, brawlsim) these are not drawn. Ganondorf's Flame Choke hit (DamageShien) shows it as a faint dark purple haze around the victim. `SM_PTCL_NOFB=1` turns it off.

### Debug switches added

`SM_PTCL_LOG=1` (one stderr line per drawn particle: emitter, type, current texture, size, blend, alpha test, prim / env; `--- frame` between frames), `SM_PTCL_ONLY=a,b` / `SM_PTCL_SKIP=a,b` (draw only / leave out the emitters whose name contains one), `SM_FXMODEL_LOG=1` now also prints each effect-model draw's material (blend, stages, texture alpha, vertex and uv range), `SM_FXPOSE=1` the bones' world scale / position per frame, `SM_FXTEX_DIR=dir` dumps a model draw's first texture as a PPM, `SM_ARTMODEL_LOG=1` an article model's animation folders. With `SM_FXDRAW_SKIP` (existing) these bisect "which layer is this" in a few runs: hiding every particle (`SM_PTCL_ONLY=zzz`) and then models (`SM_FXDRAW_SKIP=255`) is what showed the Ganondorf wedges are an effect-model draw and the pink rectangle his cape.

## Cloth, capes, hair and tails survey (2026-10-20, agent "capes")

Presentation only (`brawl_hair.c`, claims `brawl.hair.havok-chains`, `brawl.hair.pendulum`, divergence `brawl.hair.solver`). Source: `brawlmodeltool --dump` (chains read from each fighter's Etc ARC Havok data; "swing" = bodies with a mass). Visibility: how often the player sees it move in a normal match.

| Fighter | Swinging bones | What | Visibility |
|---|---|---|---|
| Marth, Ganondorf | 9 | CMant/LMant/RMant 02-04 (cape, three strips) | high |
| Ike | 19 | the same cape + LBndn/RBndn (bandana tails), LTare/RTare (tassets), LSune/RSune | high |
| Meta Knight | 15 | Cmant/Lmant/Rmant a-c (cape), Ceri/Leri/Reri (wing tips) | high |
| Peach, Zelda | 20, 18 | hair A-D, skirt F/FL/SL.. 3-5 (Zelda: dress) | high |
| Sheik | 6 | scarf / braid | medium |
| Pit | 5 | Clothes L/R/FL/BL/BR (tunic flaps) | medium |
| Link, Toon Link | 8, 14 | hat tip, scabbard / belt strips | medium |
| Fox, Falco | 5, 7 | tail (Fox), holster / zipper / reflector (Falco) | medium |
| Captain Falcon | 4 | scarf | medium |
| Zero Suit Samus | 7 | ponytail 01-03, side hair | medium |
| Diddy, Lucario, R.O.B. (8 springs), Wolf (3), Snake (5), Sonic (8), Pikmin (5), Lucas/Ness (1), Bowser (1), DK (6) | | hair, spikes, springs | low |

The game's cloth (ph2ndaryWorld::operationGravity) has no velocity: see claim `brawl.hair.pendulum`. Not simulated here (divergence `brawl.hair.solver`): ground / body-capsule collisions, wind and random gusts, the second step branch for bodies with a nonzero centre-of-mass y (`[node+0xc4]`), Samus / weapon lines.

**Link's hat and DK's tuft: same mechanism (2026-10-21, agent "hair")**: both are Havok cloth chains of the fighter's Etc ARC (Link HatAN..HatDN + LHairN/RHairN + side locks, 8 swing; DK Tuno1J/Tuno2J on HeadN plus the Tai1J..Tai5J chain, 6 swing), not a blend-mode or CHR0 matter. The solver's limit reference axes were wrong (claim `brawl.hair.limit-axes`): the cone is centred on the child's rest direction, not the parent's axis. Link's hat now hangs behind the head at idle and trails in a run; DK's tuft is a short point that bobs. Not simulated (divergence `brawl.hair.solver`): collisions, wind, the c4 blend branch. DK's `Tai` chain (a hair strip on the back) is posed too but unreviewed.
