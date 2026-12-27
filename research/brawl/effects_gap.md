# Brawl effects gap: scope note (2026-10-18, no code changed)

Sources: playtests `research/brawl/playtest/*/2026-10-18*.md`; lifter on `foxmarth` dump; headless app runs (main checkout's
build-fe binary, own empty library, logs in /tmp/smashengine/fxscope). V = verified, I = inferred.

## 1. Pipeline today (V)
- Script path: PSA module 0x11 (and article sub-gfx scripts) -> `brawl_psa.c brawl_gfx_op` -> `brawl_gfx_event` -> `SimEvent` kind 0x1100-0x1115
  (`brawl_fxevent.h`; the sim ignores it) -> `engine/fx/vfx.c` queue -> `brawl_vfx.c v_spawn` (EFLS entry of ef_common / ef_<fighter>.pac:
  REFF emitter via `brawl_ptcl.c bp_spawn`, and/or effect model) -> `v_step`/`v_draw`. Wired in `engine/frontend/app/effects.c build_brawl`.
- Everything else Brawl draws on a hit is the HOUSE effect: `effects.c build_house` -> `engine/fx/vfx_house.c vfx_house_derive` reads
  `World.hitlog` (SM_HEV_HIT) and spawns ONE generic spark per hit, coloured by `house_element` (hitbox element: 2 slash, 3 elec, 4 ice, 5 fire,
  6 coin...). Run check: Falcon vs Mario `--demo-fight`: "house effects: 17 hit sparks", Brawl adapter 2 events. No EFLS, no ef_common, no
  victim-bone attachment, no shock/flame body effect, no shake handling in presentation.
- Not drawn (existing divergences): `brawl.art.effects-partial` (sword glows 03/04, continual/screen 0B/0C, hitlag pause, indirect/refraction models,
  stripe/line/point particles, fields), `brawl.art.effects-not-drawn` (anything game code spawns itself).

## 2. Where the game spawns victim-side effects (V, lifted)
Damage time: `soDamageModuleImpl::setGroundDamage/setForceDamage/notifyEventCollisionHit2nd` -> `[this+0x8c]` (the `soDamageEffector`, ftDamageEffectorImpl
vtable 0x80b0c728) -> methods:
- `soDamageEffectorImpl::reqCommonEffectParam` (0x8076b6f0): by hit element ((flags&31) via table 0x80ae5ce8) calls `soEffectModuleImpl::req(id, hitpos, rot, scale)`:
  elem 0/7/18 normal: ids 16 (weak) or 1/81 (+ id 2 oriented to launch angle); 2/17 slash: 5 and 6; 3 electric: 4; 4 freeze: 63 and 64; 5 flame: 3; 6 coin: 87.
  Scale = clamp(f(damage...)). Other elements (1, 8-16 ...) spawn nothing here. Ids index ef_common (inferred: same EFLS table our file 0 reads; check).
- `ftDamageEffectorImpl::reqUniqEffect` (0x8085bdcc): by element, `soEffectModuleImpl::reqCommon(0.0, entry)` = the VICTIM fighter's own common-effect
  script (anim-cmd interpreter on the victim's effect script table) -> body shock/flame effects. This is what puts electricity/fire ON the victim. (I: which table
  holds those scripts; our PSA loader may not read it.)
- `reqShake` (0x8085bb54): `soShakeModule::req` for non-electric stop shakes: frames = int(IC2022 + hitlag*IC2021); electric (3) only shakes in Down_Damage;
  element 20 uses hitlag. `reqEffectScreen` (0x8085beb0), `reqQuake` (0x8085bfec), `reqInvincibleEffect` (id 32).
- Sim: electric shake exists as gameplay (`brawl_damage.c` ra_int[8], `BRAWL_DMG_ELEC`) but presentation never sees a shake request; whether the model
  visibly shakes was not checked (open).
- Game code also spawns effects outside scripts: 48 `soEffectModuleImpl::req` call sites (damage-fly reflect, passive/tech, ...; Fox's own uniq code spawns id 9).
  The sim emits none of these: not generated, not ignored.
So: hit-time victim effects are NOT generated as sim events (only hitlog contact -> house spark). Nothing to "stop ignoring".

## 3. Grouping
| Group | Cause | Fighters | Size | Needs |
|---|---|---|---|---|
| a. victim hit effects (ef_common ids per element, flame/elec bodies, uniq body scripts) | house spark replaces game's `reqCommonEffectParam`/`reqUniqEffect`; no EFLS spawn on hit | ZSS, Falcon (side/up/down, punch flames on victim), Wolf laser shock, Snake explosions on victim (explosion is also the attacker's hitbox effect, element 5 / article explosion script: partly b) | M (new Brawl hit-effect derive using hitlog + ef_common spawn, reuse `v_spawn`; ~400-600) | none; uniq-script part needs reading the victim effect-script table (M more) |
| a2. victim shake | no presentation shake from DamageElec / hit-stop shake | ZSS laser, general | S-M (render-side offset from sim shake state; verify first) | verify sim exposes shake frames |
| b. move-attached effects not wired | effects spawned by fighter/article C++ or by scripts our event path drops (log shows only 3 events for a whole Luigi side-B demo) | Ganon (flame/dive/kick), Luigi (missile flame/smoke, Cyclone), Wolf flash/Reflector, Falcon Punch eagle, Snake rockets | M, per-fighter finds: (1) which are PSA 11 events that fail in `v_spawn` (`st.unknown`) or file-id/bone resolution, (2) which come from uniq code (needs `Effect.req` sites lifted; `BrawlUniq` hook emitting 0x1100-style events) | per-fighter lifts; shared emit helper S |
| c. sword trace (DONE 2026-10-20: brawl_trail.c, claims brawl.trail.*; tube trails of hammers left) | PSA 11 03/04 (sword glow / trace) not implemented in presentation | Ike (and Marth, Link family, Wolf? slashes) | M-L: new ribbon/trace renderer from two bone points per tick | none, independent |
| d. slash scale/lifetime | likely scale arg or model effect lifetime (`mlife = frames`), repeated terminates; Wolf's slashes overscaled and too long | Wolf | S once reproduced (compare EFLS scale vs bone scale, model scale from `fa(BGFX_SCALE)` and effect model anim frames) | Dolphin frame |
| e. compositing/blend | renderer blend modes (TEV, alpha compare, indirect) | all | M-L, undefined; defer | repro per effect |
| f. other | hitlag pause of effects (`effects-partial`) | all | S | none |

## 4. Recommended order and verification
1. Verify (S): does the sim expose the victim's shake? One Dolphin frame of a ZSS laser hit vs ours.
2. b (shared emit helper + Ganon/Luigi/Wolf triage): cheapest user-visible wins, first check `st.unknown` per scenario (log line "Brawl: N effect events ... not played").
3. a (hit effects from ef_common by element, as in reqCommonEffectParam; fixes ZSS/Falcon/Wolf/Snake flames and sparks) then uniq body scripts.
4. d (Wolf slash scale), then c (sword trace), e last.
Verification: Dolphin frames through `tools/emu_match.py`/probes/dolphin (as used for Fox effects, `$SM_CACHE_DIR/brawl_fx/sheets`), ours via
`smashengine --quick --demo-shoot/--demo-fight --shot-at`. No existing effect-spawn probe was found. Needed: a Dolphin probe hook on
`soEffectModuleImpl::req` (0x807a30c4), `::reqCommon` (0x807a4d94) and `efManager` request logging id, bone, pos, scale, tick -> per-tick effect log to diff against our
SimEvents/house events. Also a probe on `soShakeModuleImpl::req` (0x807734a4).

## Open questions
- Does `soEffectModuleImpl::req` id for the common damage effects index ef_common's EFLS directly (inferred yes)?
- Where is the table `reqCommon` interprets (victim's effect script section?) and does `brawl_moveset.c` load it?
- Callers of the effector's vt+0x1c (the lifter labels the call from `notifyEventCollisionHit2nd`; slot does not match reqInvincibleEffect's args): unresolved.
- Luigi/Ganon/Falcon/Wolf/Snake code sites (the cached dump holds only Fox/Marth/Mario/MK; need a dump with them live).

## Measured with the effect-spawn probe (2026-10-18)

Tool: `tools/fxrec.sh SCENARIO...` (Dolphin probe `BRAWL_PROBE_FX`, `brawlsim --fx-out`, `tools/fxdiff.py`; how-to in docs/porting/brawl-facts.md section 11).
All five hit scenarios were recorded headless, the same input scripts as the suite; traces and diffs in /tmp/smashengine/fxprobe (diff/NAME.txt). Ticks are the
trace rows' ticks; the game's and our tick of a script request are equal (every matched pair has dt 0).

**Open question 1, answered: yes.** `req`'s id is `file << 16 | EFLS index`, the PSA graphic id, and file 0 is ef_common: the damage effector's ids resolve to
`PtcCommonHitCut` (5, plus the model entry 6), `PtcCommonHitFire` (3), `PtcCommonHitElec` (4), `PtcCommonDamageFire` (18), `PtcCommonDamageElec` (19), exactly the
names the note's table predicted (the EFLS names come from `build/brawlefls`). Fighter files are `ftKind + 1` (`ef_szerosuit`, `ef_captain`, `ef_wolf`).

Per scenario, on the hit tick (game vs ours; "ours" = script events + the house spark; p1 is the victim):

| Scenario | Hit tick | Game spawns | We spawn |
|---|---|---|---|
| `hits_jab` (Marth jab, slash) | 324 | `req` ef_common 5 HitCut + 6 (model) at the contact point, scale 0.468, from `reqCommonEffectParam`; `reqCommon` script 2; `shakeReq` kind 1, 7 frames; `reqAfterImage` (Marth's sword trail) the tick before | one house spark (element 2); nothing else |
| `sp_captain_punch_hit` (Falcon Punch, flame) | 339 | `req` ef_common 3 HitFire (scale 1); `reqNode` ef_common 18 DamageFire at bone -2 ON the victim (script=true, run by `reqCommon` index 6), **re-spawned every 6 ticks** (345, 351 ... 405 and on, while the victim is in the damage state); `shakeReq` 15 frames; `cmReqQuake` x2 | one house spark (element 5, flame); all 7 of the Punch's and the dash/turn smoke's own requests before the hit match (the eagle model, flash and hold are requested by both, so a missing eagle would be a presentation matter, not a missing spawn) |
| `sp_captain_kick_hit` (Falcon Kick, flame) | 301 | HitFire 3; DamageFire 18 on the victim (`reqCommon` 5); `shakeReq` 11 frames; `cmReqQuake` 1 | house spark (flame); the kick's FK flame/dash smoke match |
| `sp_captain_boost_hit` (Raptor Boost, side special) | 308 | HitFire 3; DamageFire 18 on the victim (`reqCommon` 6); `shakeReq` 9 frames; `cmReqQuake` 1. At tick 304 an element-1 contact spawns nothing in the game | house spark (flame) at 308, and an element-1 spark at 304 (the game has none) |
| `sp_wolf_laser_hit` (new; blaster, electric) | 311 | HitElec 4 (scale 1); `reqNode` ef_common 19 DamageElec at bone -2 on the victim (`reqCommon` index 8); no shake (electric shakes only in Down_Damage, as read) | nothing: the bullet's article ends on the hit, so `vfx_house_derive` sees no attacker and spawns no spark |
| `sp_zss_paralyzer_hit_marth` (Paralyzer) | 316 | `req` ef_szerosuit 7 `PtcSzerosuitParalyzerHit` from `ftDamageTransactorImpl::onParalyzeDamage` (game code, not a script); `reqCommon` 2; `shakeReq` kind 1, **21 frames**; no ef_common hit effect (`reqCommonEffectParam` spawns nothing for this element) | nothing at all (same article-ended reason); the shot's own effects (muzzle flash, bullet) match |

So of the playtest complaints:
- **Victim flame / electric effects: confirmed, with ids.** The game puts DamageFire (18) / DamageElec (19) on the victim's whole body (bone -2) through the victim's own
  `reqCommon` script (indices measured: 2 normal hit, 5 Falcon Kick, 6 Falcon Punch and Raptor Boost, 8 Wolf's electric; the index is not just the element), plus the
  hit-point spark from the damage effector (HitFire 3 / HitElec 4 / HitCut 5+6). We spawn neither body effect nor the element's hit spark: one generic house spark.
- **Victim shake: confirmed.** `soShakeModule::req` kind 1 on every non-electric hit, frames 7 (jab) / 9 / 11 / 15 (Falcon) / 21 (ZSS), from
  `ftDamageEffectorImpl::reqShake` = int(IC 2022 + hitlag x IC 2021); we have no shake request at all. Camera quake (`cmQuake::reqQuake`) comes with Falcon's strong hits.
- **ZSS and Wolf shots get no spark at all in our engine** (article ended on the hit); the game's ZSS hit effect is `ef_szerosuit` 7 from game code, Wolf's is ef_common 4 + 19.
- Counts per hit tick in the game: 2-3 id-carrying spawns, 1 body script, 0-1 shake, 0-2 quakes; ours: 1 house spark or 0.
- Our Marth Run emits the same gfx request up to 147 times a tick (the game 1 per 7 ticks): flagged in the probe doc, presentation dedup unverified.

**Open question 2 (partly):** `reqCommon(0.0, index)` interprets a script of the victim's own effect module (`[module+0x6c]` table, `+0x70` script area, set in the module's
constructor from the builder's config) with the anim-cmd interpreter; the commands it runs reach `notifyEventAnimCmd`, so they log as `script=true` requests (the
DamageFire/Elec ones above). Where in the fighter's data the table is and whether `brawl_moveset.c` loads it: not checked.
Callers of `ftDamageEffectorImpl::reqUniqEffect`/`reqShake`/`reqQuake`/`reqEffectScreen`: `soDamageTransactorActor::setupDamageStatusNormal` (observed live); `reqCommonEffect`: `soDamageModuleImpl::notifyEventCollisionHit2nd`.
`reqInvincibleEffect` and `reqBeatDown` never fired in these scenarios.

## Implemented: victim-side hit effects (2026-10-18, group a, a2, article-ended hits)

- **Sim** (`brawl_hit.c hit_fx`): each Brawl hit emits one cosmetic `BRAWL_EV_HIT_FX` SimEvent (0x10004; not state, no layout change, NETPLAY_BUILD_ID unchanged) for the
  victim: element, hit point, damage, knockback, lr, angle, hitlag, level, shake frames (int(IC2022 + hitlag x IC2021); hitlag for element 20; none for electric/freeze),
  camera quake kind (level 3, airborne, IC 2035/2036). Emitted where the hit resolves, so hits by articles that end on the hit (Wolf laser, ZSS Paralyzer) work.
- **Plan** (`brawl_hitfx.c brawl_hitfx_plan`, shared by the renderer and `brawlsim --fx-out`): the ef_common spawns by element with the game's scale rule, the body effect
  script (DamageFire 18 / DamageElec 19 on bone -2, repeated), shake, quake. Claims brawl.fx.hit-spark / hit-body-script / hit-shake / hit-quake.
- **Presentation**: `brawl_vfx.c hit_fx_spawn` (world-placed spark via the existing `start_inst`; body script as a respawning record; victim shake and quake tables stepped on the
  display clock, cancelled with the event on rollback). The victim shake reaches the model through a new `VfxGame.body_shake` hook -> `models_set_shake_source` (world offset
  on the bones), the quake through the Brawl adapter's `camera_shake` (shown on Brawl stages). The house spark is switched off for Brawl victims when the Brawl adapter exists
  (`effects.c build_house`). Debug: `SM_HITFX_LOG=1` prints one stderr line per hit.
- **Run bug**: cause was `brawl_sound.c run()` ignoring `SOP_WAIT_LOOP` (01 00), so the closing Goto looped to the guard (146 events a tick); the queue did not dedup them
  (different seq numbers). Fixed in the thread; the run smoke now matches the game (one per 7 ticks).
- **Probe diff after** (hit tick, spawn/body/shake sections): `hits_jab`, `sp_captain_punch_hit`, `sp_captain_kick_hit`, `sp_captain_boost_hit`, `sp_wolf_laser_hit`,
  `sp_zss_paralyzer_hit_marth`: no game-only rows for the hit effects, body effects (all 12/8/12/8 repeats) or shakes; no ours-only extras (the stray element-1 spark is gone).
  Remaining game-only rows are not hit-victim effects: Falcon's own attack quakes (cmReqQuake from fighter code at the Punch and Kick, x1 each), KO effects, and the Marth
  `reqAfterImage` sword trail (group c).
- **Remaining**: body-script table not read (counts hard-coded by element and level, divergence brawl.fx.hit-body-script; flame level 1 guessed; index differs by more than
  element: 5 vs 6 for Kick vs Punch fits damage level); shake/quake amplitude approximate (brawl.fx.hit-shake); electric shake only in Down_Damage not made; hits on armour and
  throws make no effects; normal/freeze/coin hit sparks follow the lift without a probe scenario; Falcon's own quakes. The DamageElec body effect draws as a few small sparks
  beside the victim's feet rather than electricity over the body (see the screenshots in the task report): a renderer/emitter-shape matter, not chased.

## 2026-10-19: lifetimes, electric body effect, shake (measured)

See docs/porting/brawl-facts.md 12.1 and claims brawl.fx.life / body-points / common-effect-table / shake-table. Done: lifetime probe and `fxdiff --life`; headless adapter
lifetimes (`brawlsim --fx-life-out`); electric body effect at body points; Paralyzer hit no longer stuck (capped, interpolated: divergence brawl.fx.paralyzer-life);
models with animations no longer outlive their frames; shake table. Remaining: the flame body still follows the root (game: body points, world); the script's colour flash;
the camera quake (data not read); electric level 3; the end of ParalyzerHit by the paralysis; the slash spark's look during its 22 ticks (lifetime equals the game's);
the Fox/Falco/Wolf blaster's own blast (ef_wolf 5) now matches (13 vs 12) but its look was not checked; the ecTraceMgr sword trails.
Electric hit sources seen in the game's data: elements 3 (Wolf blaster, Pikachu jolt) plus ParalyzerHit (element 20); Pikachu thunder / Ness PK Thunder scenarios still show game-only spawns that are their own article effects, not this path.

## 2026-10-19 (b): why the slash spark "lasted too long"
Cause: effect models' VIS0 was not evaluated (all parts drawn for the 21-frame life). HitCut shows parts on frames 1-10 only, the shock wave 4-11. Fixed in `brawl_vfx.c draw_model`
(brawl-facts 12.2, claim brawl.fx.vis0); applies to every effect model with an AnmVis (Falcon Punch model, HitFire, landing smoke, Wolf blaster...). Not done: Dolphin frame capture
of the original to compare brightness/size per tick (the data gives the visibility windows exactly; the shock-wave ring we now draw on frames 4-11 was not compared with the game's pixels).
