# Subspace enemies: the audit of what runs (PB-M-SSEAUDIT, 2026-12-08)

The player found many enemies "wonky" after the passes of subspace.md §8..§21. This audit puts every enemy kind that runs in the
engine next to the game on four counts (motion and AI, hits, sounds and effects, what a headless screenshot shows), lists what is
wrong with evidence, and ranks the fixes by shared cause. One trivial fix was made (§4); everything else is for the next agents
(the plan's G.2..G.4).

## 1. Evidence and how to get it again

**The game.** `run_probe.py --adventure 9000 --adventure-level AABBCCDD --adventure-every 10 --no-music --config SYSCONF.IPL.AR=False
--frames-out DIR` (subspace.md §18; the AR setting gives 4:3 frames, not 16:9 squeezed) takes **36 s** a level on a Mac mini, so recordings
are cheap. Only a level that is a step of `sqAdventure` starts this way (the probe logs `step 1 -> N`); a level id that is not a step
runs level 010001 instead. The probe's player stands still and jabs, so a level that scrolls (most of them) never brings its enemies
on screen. Kept (cache drive, not in the repo; frames every 10 fields from the level's start, field ~3700):

| recording | step | enemies seen | use |
|---|---|---|---|
| `PB-M-SSEAUDIT/rec030001` (the stadium) | 10 | Primid, Boom Primid, Spaak (the arena's waves) | Primid AI and attacks, the Spaak's look |
| `PB-M-SSEAUDIT/rec06000100` (the Jungle) | 51 | one Goomba walking up to DK | Goomba size, walk, notice hop, run |
| `PB-M-SSEAUDIT/rec05010200` (Sea of Clouds part) | 45 | Boom Primid | throw rate and range |

Started but showing no enemy (scrolling, or a cutscene / fighter fight): 07000100, 08010100, 09020100, 10010100. Not steps (no level started):
09020200, 14000500, 05010300, 07000200, 22000200, 24000200, 06000300, 14010100, 12000300, 22000100, 06000200, 27000200,
14010500, 14010600, 22000300. The probe has no enemy state in its trace (no `emManager` walk), so the game side is frames only: positions,
poses and sizes by eye, never numbers. That is the main limit of this audit (fix F1).

**Ours.** For every kind: `smashengine --quick --game brawl --fighter mario --fighter2 mario --pve-enemy brawl:KIND --pve-count 1
--demo-pve --headless --shot-at 240,270,..,1200` with `SM_ENEMY_LOG=1 SM_SFX_LOG=1 SM_FXLIFE_LOG=1` (status changes with x and facing,
every sound asked for, every effect), shots every 30 ticks (`PB-M-SSEAUDIT/ours/KIND/`), summarised by status, duration and sound.
The two Marios stand at both ends of Final Destination; P1 jabs from tick 240 (left until 600, then right), P2 stands. The sound / effect
presence audit (`SM_ENEMY_AUDIT` + `tools/enemy_fx_audit.py`, §16) was rerun over the 18 archive kinds (`PB-M-SSEAUDIT/fxdump/`).
Note: two fighters on opposite sides is not a level's setup; some of the turning below comes from it (§3 C3).

**The lift.** `brawl_relimg.py` + `brawl_lift.py` (§2.1) over a fresh image; the whole of m41 lifted to one file in 3 s
(`PB-M-SSEAUDIT/lift/m41.txt`) answered every "where is this cleared / read" question by grep.

## 2. One row per enemy

Columns: motion / AI, hits (damage, knockback, hit points), sounds and effects (presence audit, game / ours), the screenshot. "Ticks" are
the app's World ticks of the survey run named; "status N x d" is a status entered N times lasting d ticks.

| enemy | motion and AI | hits | sounds / effects | screenshot |
|---|---|---|---|---|
| **Primid** (23) | Wrong before §4's fix: once its punch had landed, every later Punch lasted 1 tick, Kick 1, then Push (survey `primid_before`: Punch x3 [11,1,1], Kick x3 [1,1,1], Push x3 61). Fixed: Punch 11 -> Kick 11-12 -> Push 61. Still wrong: it never waits (status 7 Wait lasts 1 tick every time, 13 of 51 changes are 1-tick statuses) and races the arena run -> Sliding (50 ticks, 60 units each, 4-5 times a run) -> turn -> run. In the game (rec030001 fields 3880..3970, 4960..5190) the far Primids stand at their spots for 100+ frames facing the player while only the near one engages (headbutt jump, slide, punch). Cause not found: candidates are the Wait's drawn length (65 06..09 range records) and the zone / weight switch of record 62 (C1). | Damage from the archive's 06 19 (plain Primid 4% / 5% branch, claim brawl.enemy.hitbox-branch); hit points 10 + 1.4 D (14.62 at the debug spawn) match SSBWiki's table; kill blow and launch from the lift (§9, §12). Not compared to the game in numbers (no trace). | 79 / 80 (left: the bullet's 8829, reached only by a kill blow in the bullet status) | Passes through fighters (shot 660 of `primid_before`: inside P2); a HeadButtHi jump reaches ~70 units up (shot 720), not checked against the game. |
| **Metal Primid** (28) | Same machine; HardPunchHold 49 ticks (drawn time 48.5, fine). RunLoop 104 ticks x3 then brake: long runs between the fighters. | 22 + 2.2 D; its blows hurt (frontend_enemy). | 77 / 79 (Wait1_Metal 9562 at frame 98 of 101 never reached; HardPunchHold's ef_prim 41 counted once) | Metal look constant (divergence brawl.enemy.metal-look). |
| **Sword Primid** (35) | Turn spam: status 9 Turn x4 / 57 x5 and 22 one-tick statuses in 970 ticks. Swings SwordAttackN / F / Dash. | "hurt NO" against a standing fighter (frontend_enemy brawl:mario row): its blade falls short (divergence brawl.enemy.variant-reach: the 06 19 arguments 10 / 11 / 15 not read). | 80 / 81 | Sword drawn on bone 19, glow on the hand (§12). |
| **Big Primid** (31) | Big motions run; Punch 21 then Kick 83. | 28 + 3.6 D. Drawn and hit at the plain Primid's size: the game's is about twice (divergence brawl.enemy.big-scale; claim big-scale-search: not found). | 78 / 80 | Same height as Mario in the survey shots. |
| **Boom Primid** (32) | Turn spam: Turn x25 and 47 one-tick statuses in 970 ticks; 3 throws (1 ground, 2 air). Record 25 (turn to a slot behind it) fires for slot 1, then slot 0, then 1 ... every 21 ticks (log: "AI record 25 (slot 1)", "(slot 0)" alternating), because a fighter is on each side (C3). In the game (rec05010200) it stands at range and throws the boomerang every ~60-80 frames, jumping for air throws now and then. | Boomerang 8% (angle 60, kbg 35, r 2.2), returns and is caught (§15). | 82 / 83 | Boomerang spin, glow on its tips (§16 shots). |
| **Fire Primid** (33) | Turn spam: Turn x31, 51 one-tick statuses; FlameBreath x3. Same cause as the Boom Primid. | Flame 4% (45, 14, r 1.4), fire type. | 81 / 82 | -- |
| **Scope Primid** (34) | ScopeRapidN x4, Charge x4, ChargeShot x3: shoots steadily; hits both fighters (bomb_damage sounds on both). Plausible. | Shot 3%, charge shot 14%. | 79 / 81 (the shots' pack entry 1 ef_common 25 on two weapons) | -- |
| **Goomba** (0) | Overlap turn spam: after running into P2 it flips RunL / RunR every tick with a 30-tick RunTurn between (log 365..430: RunR 1 tick, RunTurnR 30, RunL 1 ...), grinding over the fighter (15 contact hits on P2 in 970 ticks). The side test is the game's (m41:24794 -> 24660, the target's x against its own); the cause is that it stands inside the fighter (no jostle, divergence brawl.enemy.jostle). In the game (rec06000100 fields 4020..4220) it walks up slowly, hops once when it notices (RunHold: a jump with landing dust), runs, passes and turns away. Ours has no visible hop in RunHold (unchecked: likely the motion's TransN Y held at rest, C5). | 4 + 0.8 D; the run's one 06 19 hitbox. | 18 / 19 (Landing's `11 1B 0`, the empty ef_common 0: nothing either side) | **Too big**: as tall as 0.88 of Mario (shot 660, `goomba_ours.jpg`); in the game it is about half DK's crouched height (~0.55-0.6 of Mario). Scale source unknown (C4). |
| **Mite** (16) | Waits, turns, JumpTackle / JumpKickHold / JumpKick x5 each, Landing x11. Plausible. | 4 + 0.6 D, 2% blows. | 14 / 14 | Small as in the game (claim brawl.enemy.mite-size). Not seen in a recording. |
| **Paratroopa** (25) | Hovers at P2's head and bites forever: Fly (12) 1 tick / Bite (13) 40 ticks, 23 bites, x -43..-36 the whole run (7 hits on P2). No drift or swoop path between bites in the debug spawn (its path flight needs a generator path; claim path-energy). | 6 + 1 D; bite 4% x2. frontend_enemy's `kinds` row: its defeat plays no dying sound or burst (last status 4), while the fxrows row (forced dying status) does: the natural defeat takes another way. | 13 / 18 (8832 / 8829 / 9272 / 9274 and the landing effect: the Koopa mode's, §18) | Lies flat in Bite (a lunge; not compared). |
| **Pacci** (2) | Float 1 tick -> FlyChase -> Attack x7 (90 ticks each). Plausible. | 6 + 1.2 D, six 1% blows. | 20 / 20 | Fine by eye. |
| **Jyakeel** (3) | Wait only (no path in the debug spawn): hangs where spawned. Expected for a path creature. | No damage taken (word 0 = -1), 5% x3 on touch. | 13 / 24 (the other variants' branches) | -- |
| **Killer** (13) | Flight 179 / 225: flies its course and off. Fine. Homing (`homingkiller`): FlightHoming 133 / 53, turns as §19. | 4 + 0.7 D, 3% body, 6% explosion. | 13 / 13 | Turned model (§19), not compared to a game frame. |
| **Bytan** (20) | Multiplies (CopyBirth x8, three copies). **Copies never land**: each is born 55 units ahead (x 18.7), enters CopyFall (14) and stays in it to the run's end (log ents 3..5: CopyFall at 340 / 446 / 570, no later status); shot 600 shows one at the top edge of the screen. CopyFall sets energy 3 to record 21 (accel -0.01, gravity-like) and energy 4 to record 20 (accel 0.054, direction 35790 = the brake on energy 3): ours brakes the fall to a hover (C6). Never jumped at a fighter (AttackJump unreached). | 6 + 0.5 D. | 25 / 32 (AttackJump / CopyBorn / landing sounds unreached) | Copies hang off screen. |
| **Auroros** (4) | Float -> AttackStart -> AttackLoop (1 tick) -> Pierce x4: dives and sticks. Plausible; its grab not run. | -- | 14 / 15 (Fly 9362: path flight) | Stuck in the floor (PierceLoop 87), as meant. |
| **Spaak** (15) | Flies high (shots 300..510 near the top of the view), chases, shoots x6. "hurt NO" in frontend_enemy (its shots fly over a standing fighter). In the game (rec030001 5000..5190) it hovers low, about a fighter's height over the floor, inside its cloud. | -- | 21 / 25 (its weapons' pack entries 1 / 8) | **Its cloud is missing**: the game's Spaak is a large white cloud with the spiked balls around it; ours shows a small white head and the spiked balls only (`v_set2.jpg` row 1). Either a looping effect or a translucent mesh not drawn (C7). |
| **Floow** (21) | FlyN / CurseAttack x6 (121 ticks). §19 said the curse was not reached; it is now. "hurt NO" in frontend_enemy (its curse needs the search area of its 06 20). | -- | 15 / 16 | Hard to see in the shots (thin, above the crop); no game recording. |
| **R.O.B. Launcher** (40) | Overlap turn spam: Turn x25 (35 ticks each) with RunPunch lasting 1 tick 23 times: stands on P2 turning (divergence brawl.enemy.jostle). | Punch lands (punch_hit_m). | 25 / 25 | On top of P2 the whole run. |
| **Giant Goomba** (8, PB-M-SSENEW) | Walk (16) -> notice (unit 0, 100 x 40) -> AttackRunStart (9) -> RunL / R (11) into the fighter. Used to start in 7 (its stomp's Collapses) and die at once. Untraced (no step level brings one on screen). | 18 + 6 D; RunL's two 14% hitboxes hurt (frontend_enemy). | 28 / 28 | Drawn at its model's size (no game frame to compare). |
| **Hammer Bro** (19, PB-M-SSENEW) | Wait -> Hammer (13) x1..2 -> JumpSquat -> Jump (10) -> Fall (0) -> JumpHammer (12) -> Landing. Jumps ~90 high (its push held at the record's floor; claim brawl.enemy.jump-carry). Untraced. | 6 + 0.9 D; the hammer (4%) arcs and falls (word 23) and hurts. | 13 / 15 (Wait's 9275 at an unreached frame, Landing's 111B) | Off the top of the view at the jump's top on Final Destination. |
| **R.O.B. Blaster** (37, treads, PB-M-SSENEW) | Wait (7) / aim (16) -> BeamAttack (15) 39, Turn 34, head statuses 24: as the trace of level 280201 (`lv1c020100.jsonl`). Fired never before (10 0D not run). | 8 + 0.9 D; beam 6%. | 22 / 22 | Same model as the game's frame (280201, field 4680). |
| **R.O.B. Blaster** (38, flying, PB-M-SSENEW) | Hover (6) -> Fly (7) -> 8 -> DistanceBeamStart / Hold / Shot 9 / 35 / 30, as the trace. Flew off left at once before (no start status, gravity). Its beam passes over a standing fighter from its height. | beam 6%. | 21 / 21 | -- |
| **Ticken** (17, PB-M-SSE-NEXT) | Walk (7) at 0.566 -> notice -> Tackle (13): wind-up, then the charge (its TransN curve, claim brawl.enemy.transn-curve) -> Walk. Against the trace of level 070001: Walk 0.55 / Tackle 0.675 a frame (claim brawl.enemy.motion-speed), Tackle 147..153 ticks (game 162..172, ended against a wall there). Takes its JumpFly attack at a fighter above it (not in the trace). | 14 + 2.4 D Tackle blows; 20.5 HP at the trace's tier. Defeat: BulletMode, then status 5 (no burst). | 23 / 23 | Tall egg-bird about 1.3x Mario (its scale value 1, as traced). |
| **Autolance** (41, PB-M-SSE-NEXT) | Walk (8, 0 rising to 0.6 a frame as traced) -> Move2 (15) -> Attack1 / AttackHi (16 / 17) / Launching (18..20). Walks only a few ticks in the debug arena (its target always near; the trace's walked 170 from its start). | Its thrusts hurt; LaunchingEnd's weapon not made (divergence brawl.enemy.autolance-launch). | 32 / 33 (dying status's first-frame 9486) | Cart and lance turned as it rolls. |
| **Roturret** (6, PB-M-SSE-NEXT) | Float (4) -> LockonStart (6) -> LockonLoop (7, 74) -> Rapid (8, 33) -> RapidEnd (10, 40): holds its place (air statuses), turns toward its target. Untraced. | Four 2% shots a Rapid, along its facing (divergence brawl.enemy.roturret-aim). | 21 / 21 (table 15, claim brawl.enemy.table15) | Barrel turned toward its target. |
| **R.O.B. Launcher** (39, PB-M-SSENEW: loads, not in the list) | Wait -> HomingMissile -> Wait every ~260 ticks. | Its missile is inert (divergence brawl.enemy.robohoming-missile). | -- | -- |
| **Buckot** (9, PB-M-SSE-NEXT2) | Float (4) -> Fly (6) over its target -> AttackStart / Attack / AttackEnd (8 / 9 / 10) -> Fly, as levels 090001 / 100205 / 240001 (29 / 33..48 / 29; ours 29 / 37..48 / 29). Hovers 35 over the fighter's floor (IC-Basic 3 / 4, claim brawl.enemy.ic-pos). | Its Attack's weapons (1 / 2 / 6 + 2.6 D) hurt. | 16 / 17 (its weapons' end effect, divergence brawl.enemy.buckot-weapons) | Hovers over P2. |
| **Armight** (12, PB-M-SSE-NEXT2) | ScreenIn (4) 120 -> Float -> TurnAir 44 -> Fly -> SwordAttack 124 / RollingFly 59, as level 220003. Rarely Shoots (divergence brawl.enemy.armight-shoots). | SwordAttack's blows hurt. | 18 / 18 | Large beside Mario; no game frame compared. |
| **Roader** (14, PB-M-SSE-NEXT2) | Wait -> WheelSpin 25 -> AttackMove -> AccelTurnHiStart (0x2727, claim brawl.enemy.energy-stopped) -> AttackMove: rolls back and forth over the fighter. One traced Roader (100205: Move 97, WheelSpin 25, AttackMove 36, killed). | Its blows were in a subroutine (claim brawl.enemy.subroutine-blows): hurt now; its no-damage boxes left out (divergence brawl.enemy.zero-blows). | 33 / 33 | Wheel and dust trail as expected. |
| **Trowlon** (30, PB-M-SSE-NEXT2) | Fly (5) -> ShiftFlyDown (14) onto the fighter -> ShiftFlyHigh (15) -> ShiftFlyUp2 / 4 (17) or ShiftFlyUp (13), as level 240001; its rise fitted with the records' per-D terms (claim brawl.enemy.kinetic-per-d). Dives to the floor, the game's 25 over it (divergence brawl.enemy.trowlon-dive). | Its Fly blows hurt. | 14 / 15 (the bound 8832) | Rising off the top of the view. |

## 3. Shared causes, ranked (the fix list)

Each with the kinds it touches, the evidence above, and an estimate for one agent (hours of focused work, scoped tests included).

1. **F1 / enabler: the enemies in the Dolphin probe's trace** (all kinds). The probe walks fighters and weapons, not enemies, so every
   AI number in this audit is ours only. Enemies are StageObjects with the module accessor at +0x1B4 (§2.2) and their class vtables in
   sora_enemy.rel's data section (module 41's section 5 is 0x21760 bytes): walk `gfTaskScheduler`'s tasks each tick and keep those whose
   vtable lies in module 41's sections; log kind, position, facing (posture), status, motion and frame, HP (LA-Float 1). Also let
   `--adventure` hold the stick right (a scrolling level's enemies then come on screen). Then `tools/sidebyside.py`-style pairing is
   possible. **4-6 h.** Everything below gets cheaper and surer with it.
2. **C1: the Primids never wait** (Primid and every variant; the most visible "wonky" in a level, where the game keeps distant Primids
   standing). Ours: Wait lasts 1 tick, then record 62's switch picks a run or an attack at every range. Look first at the Wait status's
   drawn time (65 06..09 into LA-Float, compared with counter 2, as the HardPunchHold's was in §18) and at record 62's zone switch
   weights against `IC[43032]` (slot 1 is P1's second fighter in the game, P2 is slot 2: m41:2a21c sets bit 1 / 2 for entry 0's main /
   other fighter, bit 4 / 8 for entry 1's; ours numbers the fighters in play 0, 1, ... so P2 reads slot 1's weight 10, not slot 2's 20).
   With F1 a direct comparison of Wait durations. **3-5 h.**
3. **C2: no jostle between enemies and fighters** (Goomba, R.O.B., Primids, every walker; divergence brawl.enemy.jostle, open). An enemy
   that runs into a standing fighter stays inside it, and the game's own side test then flips each tick: the Goomba's and the R.O.B.'s
   turn spam, the Primid inside P2. The Brawl fighters' jostle (soGroundModule's push between StageObjects) applied to enemy pieces.
   **3-4 h** (shared engine code; check the rollback restore test).
4. **C3: the two-sided turn** (Boom, Fire, Sword Primids). Record 25 turns toward any slot behind; with one fighter on each side it
   alternates forever. The arbitration (m41:29008) evaluates every slot as ours does, so the game might do the same with players on both
   sides; but the slot numbering of C1 changes the weights, and the game's preferred-slot draw (`[ai+0x38]`) keeps a target. Re-run
   after C1's slot mapping with one fighter, then decide. **1-2 h** (mostly verification).
5. **C4: model scale of the level-file kinds** (Goomba for sure; check Paratroopa, Pacci, Bytan, Spaak against frames). The Goomba is
   ~1.5x too big. The game sets no scale in m41 outside weapons (claim brawl.enemy.big-scale-search), so look at the model: a root bone's
   scale in the MDL0, a scale track in the CHR0s, or the level's EPBM. Measure in a game frame next to a known fighter (rec06000100
   field 4120: Goomba ~55 px, DK crouched ~115 px). The Big Primid's missing 2x may be the same mechanism. **2-4 h.**
6. **C5: vertical motion in the motions** (Goomba's notice hop; check the Primid's HeadButtHi height, Mite's jumps). The model is posed
   with TransN at rest for character-moving motions (§8); a hop that lives in TransN Y is lost or must come from the energies. Compare
   RunHold's TransN Y track with the status's kinetic records. **1-2 h.**
7. **C6: the Bytan's copies hover** (Bytan). CopyFall's energy 4 record 20 (direction 35790, read in §14 as "a brake on energy 3")
   cancels record 21's -0.01 fall. Read what 35790 brakes in m41's kinetic code (claim brawl.enemy.energies) -- likely the horizontal
   push only, or a brake toward a limit -- and whether CopyFall should keep energy 5 (the birth's 3 a frame at 45 degrees). **1-2 h.**
8. **C7: the Spaak's cloud** (Spaak). Find what draws it: a looping effect in its Wait / Flight subactions (`brawltool enemyscripts 15`,
   11 xx events) or a translucent cloud mesh in its Brres skipped by the model loader; compare with rec030001 field 5100. **1-3 h.**
9. **C8: the Sword and Big Primids' reach** (open divergence brawl.enemy.variant-reach): the Sword's 06 19 arguments 10 / 11 / 15, the
   Big's size (C4). **2 h** after C4.
10. **Smaller rows**: the Paratroopa's natural defeat without dying sound / burst (frontend_enemy `kinds` row, last status 4: follow
    which status its kill takes, 1 h); the Spaak's shots over a standing fighter and its cruising height (needs F1); the Floow's curse
    area (06 20, §19); the Bytan's AttackJump never reached (after C6). The sound / effect presence audit has no other gap worth a pass:
    every kind is at 78-100 % of what its archive can play, and the misses are unreached statuses (§16, §18, §19).

Suggested split for G.2..G.4: (a) F1 alone; (b) C1 + C3 (the Primid family's AI); (c) C2 (jostle) + C5; (d) C4 + C8 + C7 (looks and
sizes); C6 and the small rows to whichever finishes first.

## 4. Fixed in this pass

- **The AI's record of the slots its blows hit is cleared at each status change** (`brawl_enemy_psa.c`, brawl_enemy_change_status). Ours
  kept the bit (LA-Basic 23, requirement 0x2720) forever; the game clears `emAIModuleImpl +0x30` in the status change (m41:a2a4 ->
  m41:2a40c), and sets it from its attack observer (m41:2a21c). Effect: the Primid family's combo (records 33 / 34: Punch -> Kick -> Push)
  now plays the Kick for its 11 frames instead of 1 and no longer skips straight to the Push after the first hit of a run. With the Kick
  played, its frame-10 sound and effect land at motion frame 9.9: the shared relative-wait countdown at the rate 1.1 meets 0 one step
  early (a float tie); recorded as divergence brawl.enemy.wait-rel-tie and allowed for in frontend_enemy's frame check.
  Sim change (an enemy's statuses), no layout change.

## 4a. Done after the audit

- **F1** (PB-M-SSEPROBE): the probe's adventure runs write the enemies' trace (subspace.md section 23); `tools/brawl_enemy_runs.py` compares status runs.
- **C1** (PB-M-SSEPROBE): the Primids wait. Causes: the search units' intervals, the preferred-slot gate of the arbitration, the slot numbering, the order of
  the status loop and the AI with the same-motion rule, the loop length (subspace.md section 23). Left: the level's per-enemy intervals (divergence
  brawl.enemy.search-interval-level).
- **C3** (PB-M-SSEPROBE): re-checked after C1: with the preferred-slot gate and unit 11's 30-frame interval the two-sided turn is rare (Boom 3, Fire 8, Sword 1
  turns in 970 ticks); nothing more to do for it.
- **C2** (PB-M-SSEJOSTLE): the enemies jostle (claim brawl.enemy.jostle). Every enemy has a jostle module with priority 7 and the data {0.1, 0.1, 0.1, 1.4}
  (its own value block, m41:108 / 22760 / 229f8): a fighter (8) pushes an enemy at 0.1 a frame and is not pushed, enemies push each other, a status takes part
  by its descriptor's bit 1. The push is slow against a run, so a running enemy still passes through a standing fighter; the audit's turn spam was mostly the
  search intervals PB-M-SSEPROBE fixed (survey after both, seed 7: R.O.B. 17 turns in 1000 ticks, each after a 5..9-tick run past the fighter, Goomba 4). Left:
  the enemy's area is its hittable box, and other games' fighters do not jostle enemies (divergence brawl.enemy.jostle).
- **C5** (PB-M-SSEJOSTLE): the jumps were not in the motions but in the energies, and two rules cut them (claim brawl.enemy.hop): the status change did not set
  the situation (an air status's loop saw the floor and stopped every energy: the Goomba never hopped), and the brake record against a gravity-like energy 3 was
  not taken off the vertical speed (the Primid's status 22 rose ~43). Now against the probe's traces: the Goomba's notice hop 5.53 high, 18 ticks (the game's
  5.59, 18, level 060001); the Primid's jump 20.4 high, 33 ticks (the game's 15..23, 29..36, level 030001); the Primid's HeadButtHi (status 46) has the same
  records and was not seen in a trace. Left: the jumps' horizontal speed (divergence brawl.enemy.jump-horizontal); the RunHold lasts 44 ticks against the game's 68
  (`brawl_enemy_runs.py` on level 060001: its 65 09 hold time likely counts from the landing, not read); the Mite's jumps were not traced (no level recorded
  holds a Mite).

- **C4** (PB-M-SSELOOKS): each kind's model is drawn at its own value 3047 (claim brawl.enemy.model-scale; the probe's `BRAWL_PROBE_EMNODES` reads the drawn
  nodes' matrices: Goomba 1.2, Primids 1.4, Pacci 1.5, Spaak 1). The audit's row had it backwards: ours was drawn at 1, so the Goomba was **smaller** than
  the game's, not 1.5x bigger. The blows' bones move with the scale (the offset does not). The Big Primid's 3047 is the Primid's: its size is still open.
- **C8** (PB-M-SSELOOKS): the 06 19 layout, read off the game's attack parts (`BRAWL_PROBE_EMHITS`, claim brawl.enemy.hitbox-event): size is argument 12,
  the offset 14 / 15 / 16, and damage, kbg, set and base knockback each carry a per-D rate (4 / 7 / 9 / 11). The importer had the damage rate as the size,
  set knockback as base knockback and the size as the offset's y: every enemy blow and weapon had the wrong size and place. 155 traced Primid / Boom Primid /
  Spaak parts now match in place, size and power, except the Rush's looped re-issues (divergence brawl.enemy.script-loops). The Sword's blade parts sit at
  5 and 12 along its blade; frontend_enemy's standing fighter is still not hurt by it (AI placement, divergence brawl.enemy.variant-reach).
- **C7** (PB-M-SSELOOKS): the Spaak's cloud is seven flat cards on billboard nodes, drawn edge-on until the enemy draw turned billboard nodes to the camera
  (claim brawl.enemy.billboard).
- **C6** (PB-M-SSELOOKS): the Bytan's copies fall and land. CopyBorn / CopyFall put their gravity on energy 3 with 66 0B, which only exchanges a record on an
  energy that is on, and the brake word (35790) braked energy 3 only, so the 45-degree birth push on energy 5 never decayed. A walker now takes a gravity record
  on any energy, and the brake acts on every pushing energy (inferred; the Mite's jump is unchanged).
- Found on the way: the boomerang's first place differs from ours (divergence brawl.enemy.weapon-spawn-place).
- **C6 again, item 10** (PB-M-SSEFIX3, subspace.md section 26): a Bytan level in the probe (240001, step 193, reached with the new `BRAWL_PROBE_ADVWARP` carry)
  showed the brake rule above was the wrong way round: 35790 is a gravity and 35789 the travel braked along its direction (claim brawl.enemy.travel-gravity, fitted
  on the Bytan copy, the Goomba's hop and the Primid's jump). The copies now fall as the game's frame for frame, and the AttackJump is reached and leaps along its
  aim (its angle still flatter than the game's: divergence brawl.enemy.attackjump-aim). The Paratroopa's "natural defeat" is a launch through the blast zone,
  which ends in the area-out status as the game's does; the Spaak's height (the game's at least 10 over the floor, ours on it), the Floow's 06 20, the Goomba's
  RunHold length (the game draws 67.5 where the record gives 47.5) and the level's search intervals are left, with what was measured.

- **The motion's speed and the TransN curve** (PB-M-SSE-NEXT, subspace.md section 28): a type 1 kinetic record is the motion's step (traced on six kinds), and a
  moving motion carries the enemy along its TransN curve; the Ticken, the Autolance and the Roturret are in. The Borboras' wind (14 03) and the Autolance's launch
  weapon are not run.

- **The next kinds** (PB-M-SSE-NEXT2, subspace.md section 29): the Buckot, the Armight, the Roader and the Trowlon; type 0 kinetic records take their per-D
  terms, IC-Basic 3 / 4 are the place, 0x2727 an energy stopped, a subaction's subroutine blows; the Generators' records read (they drive GEG1s by a trigger).

- **R9-SSE-ENEMIES** (subspace.md section 31): the enemies' sounds and effects with fighters and stages of other games (the app's Brawl adapters); every enemy's own
  effect file (0x7D..0xC4); the Sword Primid's reach (a hitbox id put up again is the one in force); the Auroros's spawn height. Into the pool: the Sword Primid,
  the R.O.B. Sentry, both R.O.B. Blasters, the Autolance, the Armight. Still out, with causes: the Jyk (invincible, as the game's), the Bytan (aim), the R.O.B.
  Launcher (missile), the Auroros (no rise after its pierce), the Trowlon (no ToFall after its dive).

## 5. Lessons for the next agent

- `--adventure-level` takes the step table's hex id, whose bytes are the file name in decimal: file 140101 is `0e010100`, 280201 is `1c020100` (claim brawl.adv.step-ids).
  An id that is no step silently runs level 010001; the probe now prints the step list then. Find which step files hold a kind with
  `brawltool GAME adventure LEVEL GEG1` over the step levels before recording (PB-M-SSENEW).
- Record first, it is cheap: 36 s a level. But pick levels that are `sqAdventure` steps and that do not scroll (the stadium 030001 is the
  best one: Primid, Boom Primid, Sword Primid, Spaak in waves around a standing player); the Jungle 060001 shows one Goomba.
- `SM_ENEMY_LOG=1` with `--quick ... --pve-enemy` and a summariser of status durations finds the "wonky" fast: 1-tick statuses and turn
  counts point straight at the record that fires (the log names it and its slot).
- Read the game's own numbers before reasoning from a frame: the probe's enemy rows can carry the drawn nodes (`BRAWL_PROBE_EMNODES=N`), the attack parts
  (`BRAWL_PROBE_EMHITS=1`) and the weapons' places (`BRAWL_PROBE_EMWEAPONS=1`); one 30 s stadium run settled the scale and the 06 19 layout that frames had misled.
- Lift all of m41 to one file once and grep it for field writes (`[a0+0x30] = 0`): it found the clear site in two greps where the lifter's
  `xref field` found nothing (the AI module's class is not typed at those sites).
- A jump that does not happen: print the enemy's position and energies each tick (en_on, the speeds and directions) beside the game's trace of the same status
  before reading the kinetic code. The Goomba's hop was a status-change rule (the situation), not a motion track, and the trace's per-frame dy fixed the
  gravity in one look. `brawltool GAME enemy K` now prints the records' per-D terms, the own value block and the status descriptors' word 3.
- The enemy trace answers "how long does it hold this status" in one 13 s probe run: log the counters and the search units (`ctr`, `su`) and any work
  variable (`BRAWL_PROBE_EMVARS`) before reading the lift for a timer; a status that ends at only some motion loops is an ordering question, not a timer.

- `--adventure-level` takes the step id in hex, not the file's digits (0x16000300 is 220003.pac); subspace.md section 26 lists the steps. A level whose enemies
  are far from its start: `BRAWL_PROBE_ADVWARP` carries the player there (slowly: the camera's blast zone kills a fast carry; an arena room holds its camera).
- To read a kinetic rule, print the trace's per-frame dx / dy (second differences give the accelerations) and fit the records against them before reading the
  kinetic code: three kinds and twenty minutes settled what the lifted m41:1dc70 had not in two passes (PB-M-SSEFIX3).
- Before porting a kind, measure its motion frame's step per game frame in the traces (by kind, status and motion) next to `brawltool GAME enemy K`'s kinetic
  records: a status that lasts the wrong time is often its motion playing at the wrong speed (type 1 records), not its AI (PB-M-SSE-NEXT).
- Before trusting a kind's survey, check its subactions' blows in `brawltool GAME enemy K`: "hitboxes 0" on an attack subaction means its blows are in a
  subroutine or a branch the importer did not follow (the Roader ran over fighters unhurt). And read the start of each record's per-D column: a status whose
  speed is right at D 0 but wrong in the trace is its per-D term (PB-M-SSE-NEXT2).
- An enemy "with no effects" may be a bank that is not mapped: the app's effect stats line ("N not played") and SM_FXLIFE_LOG's gids (file number in the top 16 bits)
  find it in one run; the bank order is the game's resource enum (brawl_fx_banks.h). And an enemy silent only beside non-Brawl fighters is the app's adapter list,
  not the sim (R9-SSE-ENEMIES).
- A blow that falls short with the right data: check which of the subaction's 06 19 sets is in force; print the parts (`SM_ENEMY_POS=1`'s enhit lines, with the motion
  frame) beside the probe's `BRAWL_PROBE_EMHITS=1` rows at the same motion frame (R9-SSE-ENEMIES: the Sword Primid's second set was never used).
