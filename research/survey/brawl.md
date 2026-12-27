# Cross-game engine survey: Super Smash Bros. Brawl (NTSC, RSBE01)

Survey date: 2026-09-26. Sources weighted as the brief asked. There is **no usable decomp**:
doldecomp/brawl is 1.2% code-matched on decomp.dev (https://decomp.dev/doldecomp/brawl, 2026-09-05).
So every claim below comes from community research. Treat all of them as tier-3/4 claims until a
trace test confirms them.

Confidence: **H** means several independent sources agree, or it comes from game data or symbol
names. **M** means one good source, or an inference from names or structure. **L** means a guess
or a lone forum-derived claim.

## 0. Source keys (used throughout)

| Key | What | URL |
|---|---|---|
| `W:<Page>` | SmashWiki page, raw wikitext read 2026-09-26 | `https://www.ssbwiki.com/<Page>` |
| `IC#n` | BrawlRE "IC Memory Map". It lists the global battle constants (IC-Basic index n) with their RAM addresses and defaults. This is effectively Brawl's common params table. | https://github.com/BrawlRE/BrawlRE.github.io/blob/main/public/docs/Brawl/Variables/IC_Memory_Map.md |
| `BRE:<file>` | BrawlRE docs, a port of the old Brawl modding wiki | https://github.com/BrawlRE/BrawlRE.github.io/tree/main/public/docs/Brawl |
| `BH:<path>` | Sammi-Husky/BrawlHeaders, community C++ headers used by the decomp and by modders | https://github.com/Sammi-Husky/BrawlHeaders/tree/main/Brawl/Include |
| `MAP` | Brawl function map. Its symbol names come from `.map` files found on the Korean disc (see BRE:Modules/Module_Map_Files.md). | https://github.com/FaultyPine/Brawlback/blob/master/BrawlFuncMap.map |
| `DD` | doldecomp gfTaskScheduler, NONMATCHING | https://github.com/doldecomp/brawl/blob/main/src/sora/gf/gf_task_scheduler.cpp |
| `BLR:<path>` | rukai/brawllib_rs. It parses Brawl files and **runs subaction scripts** to generate frame data, so it is empirically tuned. | https://github.com/rukai/brawllib_rs/tree/main/src |
| `BC:<path>` | BrawlCrate (BrawlBox fork) | https://github.com/soopercool101/BrawlCrate/tree/master/BrawlLib |
| `PSAC` | PSA-Compressor event dictionary with descriptions | https://github.com/TheGag96/pm-hax/blob/master/Better%20PSAC%20Config/Data/Events.txt |
| `PP:<path>` | Project+ codeset source (P+Ex fork, which carries the PM and P+ `.asm` unchanged) | https://github.com/KingJigglypuff/project-plus-ex/tree/master/Build/P+Ex/Source |
| `BBK:<file>` | Brawlback (rollback netplay) notes and code | https://github.com/FaultyPine/Brawlback |

I resolved PP hook addresses to function names with `MAP`, so "PP hook @X → `fn`" means a Project+
code patches the function `fn`.

---

## A. Per-frame pipeline

**Scheduler: phase-major (H for structure, M for exact semantics).**
- `gfTask::ProcessType` has 16 phases in this order: `Default, Begin, Anim, Update, PreMapCorrection,
  MapCorrection, FixPosition, PreCollision, Collision, Catch, Hit, Camera, FixCamera, Effect,
  GameProc, End` (BH:gf/gf_task.h).
- `gfTaskScheduler::process` loops `i = 0..0x10` over phases. Inside each phase it walks the task
  priority lists and calls `task->process(phase)` on every alive, unpaused task (DD, lines ~95-135).
- So **every object finishes phase N before any object starts phase N+1**. This matches Melee's
  "run each proc stage across all GObjs" model. Render happens separately (`renderPre/Opa/Xlu`).
- Task categories include Fighter 0xA, Item 0xB, Weapon (articles and projectiles) 0xC, Ground 6,
  Stage 0x21, Effect 0xE, Camera 0x15, AI 0x24 and SoCollision 0x27 (BH:gf/gf_task.h). Priority
  lists decide the order within a phase. The exact list per category is **unknown**; the
  scheduler's `unk14` array has not been named yet.

**Which object kinds override which phases (H, from symbol names in MAP and virtuals in BH):**

| Phase | StageObject (base) | Fighter | Weapon (article) | BaseItem | Stage/Ground |
|---|---|---|---|---|---|
| Anim | yes | – | – | – | yes |
| Update | yes | **override** | override | override | yes |
| Pre/MapCorrection | yes | – | – | MapCorrection | Stage: MapCorrection |
| FixPosition | yes (+ `processFixPositionPreAnimCmd`) | **override** | override | override | – |
| PreCollision / Collision / Catch | yes | – | – | – | – |
| Hit | yes | **override** | override | override | – |
| FixCamera | yes | override | override | override | Stage |
| GameProc / End | yes | End override | – | GameProc | Ground: GameProc |

**Inferred contents of each phase (M/L; from names only, no decompiled bodies):**
1. Input. `gfPadSystem::updateLow` reads the pads. `ipSwitch::update` maps buttons to logical
   inputs, applies custom controls and records or plays back replays. `soControllerImpl::update`
   then runs `aiInput`/`IpHuman` (BBK:notes/Fracture/Input Path). This happens before fighter
   tasks run; exactly where it sits relative to phase 0 is **unknown**.
2. Anim: `soMotionModule` advances the animation, and `soAnimCmdModule` runs the subaction scripts
   ("AnimCmd" is the internal name for PSA events: `notifyEventAnimCmd` handlers exist on every
   module; MAP). Script events that fire here (hitbox creation, velocity sets, interrupts) change
   state before Update.
3. Update: `Fighter::processUpdate`. This covers status (action) logic (`execStatus`), interrupt
   checks (`soStatusModuleImpl::checkTransition`; BBK notes) and the kinetic-energy sum. PP hooks
   `Fighter::processUpdate` for ledgedash and shake fixes (PP:Project+/LedgeGrab.asm, Shake.asm).
4. PreMapCorrection and MapCorrection: ECB ("rhombus") update and stage collision
   (`soGroundShapeImpl::updateRhombusModify/calcRhombusModify`; MAP via PP:Project+/Memory.asm hooks).
5. FixPosition: final position; also status `execFixPos` callbacks (53 statuses have one; MAP).
6. PreCollision, Collision, Catch, Hit: hitbox and hurtbox registration, detection, grab
   resolution, then hit resolution. Damage and knockback are applied through
   `soDamageModuleImpl::notifyEventCollisionHit2nd` → `soDamageTransactorActor::onDamage` →
   `setupDamageStatusNormal`. PP hooks all three for crouch-cancel knockback, knockback stacking,
   tripping and hitstun (PP:ProjectM/Knockback.asm, Project+/TripRate.asm; MAP).
   `Fighter::notifyEventCollisionAttack` applies staling and enters attacker hitlag
   (PP:ProjectM/Damage.asm @8083FDF8; Project+/InputSystem.asm @8083FC2C).

**Hitlag handling (M).** A dedicated `ftStopModuleImpl` exists (BH/BRE module table), and so does a
`ftKineticEnergyStop` energy (MAP). Statuses have an `execStop` callback that runs **during
hitlag** instead of `execStatus`. SDI is read in `execStop/[ftStatusUniqProcessDamage]`, and ASDI
and DI in `execStatus`/`correctDamageVector/[ftStatusUniqProcessDamageFly]` (MAP ←
PP:ProjectM/DirectionalInfluence.asm). Hitboxes stay active during hitlag (W:Hitlag).

**Order-sensitive notes.**
- Script events run before physics and collision in the same frame, if my Anim-then-Update
  inference holds. PSA interrupts ("Change Action" events) are re-checked every frame after they
  are created (BLR:script_runner.rs).
- The four subaction script threads and any "concurrent infinite loops" run in a fixed order each
  frame (BLR:script_runner.rs `step_script`). Brawllib_rs is empirical, not decompiled (M).

## B. Fighter state

- **Composition, not one big struct (H).** A fighter is a `StageObject` with a `soModuleAccesser`
  holding about 50 module pointers. Each module has a fixed slot: 0 Resource, 1 Model, 2 Motion,
  3 Posture, 4 Ground, 5 Situation, 6 Team, 7 CollisionAttack, 8 CollisionHit, 9/10
  CollisionShield (shield and reflector), 12 CollisionCatch, 14 Damage, 15 Catch, 16 Capture,
  17 ftStop, 18 Turn, 19 Shake, 20 Sound, 21 Link, 22 Visibility, 23 ftController, 24 Camera,
  25 WorkManage (variables), 27 AnimCmd, 28 Status, 29 GeneralTermDecide (requirements), 31
  Kinetic, 33 GenerateArticle, 34 Effect, 35 ftCombo, 36 Area, 39 Physics, 40 Slope, 42
  ItemManage, 44 Jostle, 45 ftAbnormal, 46 Slow, and more (BRE:Modules/Module_Table.md).
  - This is the Smash 4/Ultimate "module accessor" architecture.
- **Posture (H/M):** position `x,y,z` and previous position, scale, `direction` ±1.0 (facing),
  rotation pointer (BRE:Structs/soPostureModuleImpl.md, marked unfinished).
- **Situation:** ground / air / ledge ("air/ground state"). The script event `0E00` sets it
  (BLR:script_ast). PP's airdodge code reads `lbz 8(situation)` with 1 = ground and 2 = air
  (PP:Project+/Memory.asm).
- **Velocities as "kinetic energies" (H for existence, M for semantics).** `soKineticModuleGenericImpl`
  holds a list of `soKineticEnergy` objects and returns `getSumSpeed(attributeMask)`.
  - Attribute masks: `Main, Damage, Extern, Ground, Extern2` (BH:so/kinetic/so_kinetic_energy.h).
  - Fighter energies: `ftKineticEnergyController` (stick drift and walk), `ftKineticEnergyMotion`
    (animation root motion), `ftKineticEnergyGravity`, `ftKineticEnergyDamage` (knockback),
    `ftKineticEnergyStop`, plus `soKineticEnergyGroundMovement`, `soKineticEnergyJostle`
    (body push) and `soKineticEnergyWindNormal` (MAP).
  - "Outside" speed types: `Movement_Ground, Wind, Attack, Damage_Reserved` (BH).
  - Consequence: knockback velocity is a **separate additive component** that decays on its own.
    Fall, gravity and fast-fall build up alongside it, which is the basis of momentum canceling
    (W:Momentum_canceling).
- **Damage and other scalars.** These live in the Damage module and the WorkManage variables.
- **Script variables (H):** three memory classes (BLR:script.rs `VariableMemoryType`;
  BRE:Variables/Overview.md):
  - **IC** (Internal Constant): read-only values or getter functions. Examples: IC-Basic 0 is the
    animation frame, 2 is damage, 3/4 are position, 23/28 are velocities, 38 is knockback, 1005 is
    launch speed, 1010-1028 are stick axes and their previous values. The 2000-3500 and
    23000-23193 ranges are global constants (see `IC#`).
  - **LA** (LongtermAccess): per-fighter persistent variables, typed Basic (int), Float and Bit.
    Examples: `JumpsUsed`=LA-Basic 1, `WallJumpCount`=3, `FootstoolCount`=5, `FallTime`=13,
    `ComboCount`=44, `HitstunFramesRemaining`=56, `MeteorCancelWindow`=57, `TetherCount`=62;
    LA-Float 0 = special landing lag, 1 = special-fall mobility multiplier, 3 = shield charge;
    LA-Bit 0 = IsDead, 8 = HasFinal (BLR:script_ast/variable_ast.rs).
  - **RA** (RandomAccess): scratch variables the scripts use per action. That RA is reset on action
    change is **M** (it is the tooling convention; no code seen).
- **Character-specific C++ state** lives in the per-fighter module `ft_<name>.rel`. That module has
  a constants section (section[4]) of floats (BRE:Fighter_Module_Constants.md). Articles have their
  own variable sets (BRE:Article_Variables.md).

## C. Action states

- **Two levels (H).**
  - An **Action** (a status, `soStatusModuleImpl`, script namespace 0x02) owns the gameplay logic:
    Entry/Exit scripts in the moveset plus C++ `ftStatusUniqProcess*` callbacks.
  - A **Subaction** is the animation plus four parallel scripts: Main, GFX, SFX, Other
    (BLR:sakurai/fighter_data/mod.rs; BLR:script_runner.rs).
  - An action picks or changes its subaction with event `04 00` (optionally restarting the frame).
- **IDs (H).** Common actions `0x000-0x111` are defined in `Fighter.pac`: 0x00 Wait, 0x03 Dash,
  0x0A JumpSquat, 0x1A-0x1D Guard, 0x21 EscapeAir, 0x42-0x4C the damage and tumble family, and so
  on. Character specials start at `0x112`: SpecialN/S/Hi/Lw, then Final at 0x116
  (BRE:Actions.md). Subaction IDs are per character and separate (BRE:Character_Subactions.md).
- **C++ per-status callbacks (H, MAP).** There are 127 `ftStatusUniqProcess<Name>` classes. Their
  methods are `initStatus` (115), `exitStatus` (99), `execStatus` (77), `execFixPos` (53),
  `checkDamage` (39), `execFixPosCounter`, `execStop` (8, hitlag), `notifyEvent`, `leaveStop`,
  `execFixCamera` and `onChangeLr`.
  - Actions without a class use generic handlers. PP points the airdodge's `initStatus` at the
    generic one (PP:Project+/AirDodge.asm).
  - `Fighter::notifyEventChangeStatus` is the state-change hook (BH:ft/fighter.h).
- **Interrupts and cancel windows are data-driven (H)** (BLR:script_ast; PSAC):
  - `02 00`/`02 01` "Change Action" registers an **interrupt**: target action plus a requirement.
    It is re-evaluated every frame while it exists.
  - `02 04`/`02 05` add requirements; `02 06/08/09` enable, disable or toggle an interrupt.
  - `02 0A/0B/0C` enable, disable or clear **interrupt groups**: Main, GroundSpecial, GroundItem,
    GroundCatch, GroundAttack, GroundEscape, GroundGuard, GroundJump, GroundOther, AirLanding,
    CliffCatch, AirSpecial, AirItemThrow, AirLasso, AirDodge, AirAttack, AirTreadjump (footstool),
    AirWalljump, AirJump, PassThroughPlat.
  - `64 00` "Allow Interrupts" is **IASA** (ftCancelModuleImpl).
- **Requirements** are a fixed enum of about 70 entries. Examples: 0x01 AnimationEnd, 0x03
  OnGround, 0x0B HitboxConnects, 0x16 IsOversteppingAnEdge, 0x2B RollADie, 0x30-0x35 button and
  stick checks, 0x4D SDIInput, 0x4E ShieldInputPress (BLR:script.rs). Requirements are evaluated
  by `soGeneralTermDisideModuleImpl::checkEstablishSub` (MAP ← PP:Project+/CustomRequirements.asm).
- **Because IASA lives in the script,** a frame-speed modifier stretches it. Also, "a move cannot be
  interrupted until the script reaches the interruptibility frames". Smash 4 and Ultimate moved
  this into a param file (W:Interruptibility). (H)
- **Buffer (H).** Brawl introduced a universal 10-frame input buffer at the end of most
  animations, with many listed exceptions: tumble, ledge stick options, the first frame of a jump,
  ftilt/dtilt needing the stick released, and more (W:Buffer).
- **Auto-cancel windows** are script flags on aerials. There is no L-cancel in vanilla; landing lag
  per aerial is a fighter attribute (BLR fighter_data `nair_landing_lag`...). Script order bugs
  matter: Dedede's bair auto-cancels before its hitbox-removal event (W:Auto-canceling). (H)

## D. Move / event scripts (PSA / "AnimCmd")

**Binary format (H)** (BLR:script.rs; BRE:Events.md; BC:.../Moveset/MoveDefNode.cs):
- An event is 8 bytes: `[module u8][function u8][argc u8][option u8]` followed by a u32 offset to
  its arguments.
- Each argument is 8 bytes `(type i32, value i32)`. Types: 0 int, 1 scalar (`value/60000`), 2
  pointer (script offset), 3 bool, 4 file, 5 variable (`mem<<28 | dtype<<24 | index`; mem
  IC/LA/RA, dtype int/float/bool), 6 requirement (id plus a NOT flag).
- `00000000` ends a script. PSA fills free space with `FADEF00D` and `FADE0D8A`.
- Module byte → engine module (BRE:Events.md "Table of Modules"): 02 Status, 04 Motion, 05
  Posture, 06 Collision (attack/hit/shield/catch/search), 07 Controller, 08 Ground, 0A Sound,
  0B Visibility, 0C ft<char>, 0D AnimCmd (threads), 0E Kinetic, 10 GenerateArticle, 11 Effect,
  12 WorkManage (variables), 14 Area, 17 Physics, 18 Slope, 1A Camera, 1E Damage (armor), 1F
  ItemManage, 21 ColorBlend, 64 ftCancel.

**Timing semantics (H for definitions, M for edge cases).**
- `00 01` **Synchronous Timer**: wait N frames counted from when the event is reached.
- `00 02` **Asynchronous Timer**: wait until animation frame N, counted from the start of the
  animation (PSAC; BLR `SyncWait`/`AsyncWait`).
- `04 07` **Frame Speed Modifier** scales both animation playback and the script frame counter;
  BLR advances `frame_index` and `animation_index` by the FSM each step. `04 06` sets the animation
  frame, and `04 14` sets both the animation frame and the timer frame. An FSM of 0 means an
  infinite wait.
- `01 01` **Loop Rest** yields for the rest of the frame (BLR).

**Event categories:**

| Category | IDs (ns fn) | Notes / source |
|---|---|---|
| Flow | 00 04 loop (-1 = infinite), 00 05 end loop, 00 07 subroutine, 00 08 return, 00 09 goto, 00 0A if, 00 0B and, 00 0C or, 00 0D else-if, 00 0E else, 00 0F end-if, 00 10-13 switch/case | And/Or change the *currently executing* if-block even when other events sit in between (BLR comments; tested) — **M** |
| Threads | 0D 00 "Concurrent Infinite Loop" (runs a subroutine every frame in parallel, keyed by thread id), 0D 01 remove, 0D 05/06 independent subroutine, 0D 07 thread type | PSAC; BLR. Articles use these for lifetime countdowns (BRE:Articles.md) |
| Action/interrupts | 02 xx, 64 00/01 | see §C |
| Subaction/anim | 04 00 change subaction, 04 06/07/14 timing | |
| Hitboxes | 06 00 Offensive Collision; 06 15 Special Offensive Collision; 06 2B thrown hitbox; 06 01/02 change damage/size; 06 03 delete id; 06 04 delete all; 06 1B move hitbox; 06 14 add damage | argument layout below |
| Grabs/throws | 06 0A grab box, 06 0C/0D delete, 06 0E specify throw, 06 0F apply throw | BLR |
| Hurtbox/body | 06 05 all-hurtbox state, 06 08 per-bone state, 06 06 revert; states Normal / Invincible / Intangible (flashing, no flash, quick flash) | BLR notes that `06 05` with Invincible looks broken — **M** |
| Defensive | 06 17 defensive collision (reflect/absorb type + direction) | BLR |
| Armor | 1E 00 armor type (none, super, heavy-knockback, heavy-damage) + tolerance; 1E 03 add damage | BLR |
| Movement | 0E 00 air/ground, 0E 01 add velocity, 0E 08 set velocity, 0E 02 reset vertical velocity/accel, 0E 06/07 disable movement axis, 17 00 normalize physics, 08 00 edge-slide mode (slide off / stay on / airborne), 05 00 reverse direction, 18 00/01 slope contouring | BLR |
| Ledge | 0C 09 ledge-grab enable (off / front / front+behind) | BLR |
| Articles | 10 00 generate article, 10 01 article event, 10 02 article anim, 10 03 remove, 10 05 visibility | BLR; BRE:Articles.md |
| Variables | 12 00-04 int set/add/sub/inc/dec, 12 06-10 float set/add/sub/mul/div, 12 0A/0B bit set/clear | BLR |
| FX/sound/camera | 0A xx sound, 0C 0B.. voice, 11 xx gfx/sword glow/screen tint, 14 xx wind effect, 1A xx camera/shake, 21 xx color overlay, 07 07 rumble | cosmetic |
| Items | 1F 00-0C pickup/throw/fire/create/visibility | BLR |

**Hitbox argument layout, event `06000D00` with 13 args (H)** (BLR:script_ast/mod.rs; PSAC):
- arg0 packs `bone<<16 | set(part)<<8 | id`.
- arg1 damage (int or variable); arg2 angle.
- arg3 packs `WDSK<<16 | KBG`; arg4 packs `shieldDamage<<16 | BKB`.
- arg5 size; arg6-8 x/y/z offset.
- arg9 trip rate; arg10 hitlag multiplier; arg11 SDI multiplier.
- arg12 is a flags word:
  - effect: 5 bits. 0 normal, 2 slash, 3 electric, 4 freeze, 5 flame, 6 coin, 7 reverse(cape),
    8 trip, 9 sleep, 11 bury, 12 stun, 14 flower, 17 grass, 18 water, 19 darkness, 20 paralyze,
    21 aura, 22 pitfall, 23 down, 24 flinchless.
  - sound level (2 bits) and sound type (5 bits).
  - ground and air target flags; SSE type; clank; direct.
- Special hitbox `06150F00` adds a rehit rate and a second flags word: angle-flip mode,
  stretch-to-bone (capsule), 13 target-category bits, shieldable, reflectable, absorbable,
  remain-grabbed, ignore invincibility, no hitlag, flinchless.
- The engine-side struct `soCollisionAttackData` matches this layout:
  - fields: `m_power, m_offsetPos, m_size, m_vector, m_reactionEffect(KBG), m_reactionFix(WDSK),
    m_reactionAdd(BKB), m_slipChance, m_hitStopFrame, m_hitStopDelay(SDI)`, plus bitfields.
  - `SetOffKind` has Off (transcendent), Thru (trample; "not properly implemented in vBrawl") and
    On (clank).
  - special angles: 361 Sakurai, 362 radial, 363-368 speed/random/sync/pull autolinks
    (BH:so/collision/so_collision_attack_part.h).

**Scripts outside subactions (H).** Common subroutines live in `Fighter.pac` and are called as
"external subroutines" by name (Sakurai-archive external table; BC:SSBB/Types/SakuraiArchive.cs).
PM and P+ patch those common scripts in RAM with Gecko write codes (PP:Injects/MoveDef/*.asm, e.g.
Hitstun.asm, MeteorCancel.asm).

## E. Animation

- **Format (H):** CHR0 bone animations inside BRRES in `Fit<Name>MotionEtc.pac` (or `Motion.pac`)
  (BLR:fighter.rs). Models are MDL0.
- **Per-subaction flags (H):** animation name, "in-translation time" (blend frames), and flags
  `NoOutTransition, Loop, MovesCharacter, FixedTranslation, FixedRotation, FixedScale,
  TransitionOutFromStart` (BLR:sakurai/fighter_data/mod.rs `AnimationFlags`).
- **Root motion (H/M):** when `MovesCharacter` is set, the `TransN` bone's translation drives the
  character's position instead of animating the model; in game this is `ftKineticEnergyMotion`
  (BLR:high_level_fighter.rs ~l.562; MAP).
- **Rate:** the frame-speed modifier (§D) sets it. Blending between animations uses the
  in-translation frames (M). Interpolation between keys is per CHR0 (Hermite/linear); exact
  runtime sampling is **unknown**.
- **End detection:** requirement `AnimationEnd` (0x01) or `AnimationHasLooped` (0x02) in
  interrupts (BLR:script.rs).
- **Hurtboxes follow bones** (capsules attached to bone index); **hitboxes attach to bones** with
  an offset. The ECB is derived from specific bones (§G). (H)

## F. Physics & movement

**Fighter attributes (H):** a fixed struct at `data+attributeOffset` (BLR:sakurai/fighter_data/mod.rs
`fighter_attributes`; names follow the Melee-era spreadsheet and some are unsure):

| Offset | Field | Offset | Field |
|---|---|---|---|
| 0x00 | walk init vel | 0x5C | meteor-cancel delay (per-char) |
| 0x04 | walk accel | 0x60 | number of jumps |
| 0x08 | walk max | 0x64 | gravity |
| 0x0C | ground friction (traction) | 0x68 | terminal velocity |
| 0x10 | dash init vel | 0x74/0x78 | air mobility A/B (accel) |
| 0x14/0x18 | dash/run accel A/B | 0x7C | air max x speed |
| 0x1C | run max | 0x80 | air friction x |
| 0x28 | dash-cancel window (unsure) | 0x84 | fast-fall velocity |
| 0x2C | guard-on max momentum | 0x88 | air x terminal (hard) |
| 0x30 | jumpsquat frames | 0x8C | glide frame window |
| 0x34/0x38 | jump x/y init vel | 0x94-0xA4 | jab2/jab3/ftilt2/3/fsmash2 windows |
| 0x3C | ground→air x mult | 0xB0 | weight |
| 0x40 | jump x max | 0xB4 | model size |
| 0x44 | short-hop y vel | 0xC4-0xCC | shield size, shield-break vel, shield strength |
| 0x48/0x4C | air-jump x/y mult | 0xF4/0xFC | ledge-jump x/y vel |
| 0x50/0x54 | footstool vel (full/short) | 0x138.. | light/normal landing lag, nair..dair landing lag |

- Also: walljump x/y velocity, water, item-throw strength, camera boxes, and weight-dependent-throw
  flags per throw direction.
- Example values (W:Gravity, W:Falling_speed, W:Traction): Fox gravity 0.175, fall speed 1.831,
  fast-fall 2.5634; Dedede fall speed 1.95.
- Most fast-falls are 1.4× fall speed ("40%") with exceptions (Link 66.6%) (W:Fast_fall). (H)

**Global movement constants (M; IC).** Walk sensitivity 0.18 (#3117); dash/pivot/fsmash
sensitivity 0.8 (#3122); dash exit momentum ×0.3 (#3125); run accel ×0.4 (#3127); tap-jump 0.6625
(#3138); fast-fall stick −0.6625 (#3167); platform drop −0.6875 (#3187).
- **Dash-dance window 6 frames** at the start of a dash (#23032; agrees with W:Dash). Next dash
  allowed from frame 15 (#23033).
- Turnaround-B window 20 (#23045); B-reverse 3 (#23043); fast-fall input window 4 (#23039);
  platform-drop window 6 (#23046).

**Behaviour notes (H unless marked):**
- Knockback launch speed = knockback × 0.03, decaying by **0.051 per frame** (#2010, #3294;
  W:Knockback). Air friction is disabled during knockback, but falling speed still applies
  (W:Knockback).
- Knockback speed stacks with gravity and fast-fall, which are separate energies. That is why
  fast-falling after a hitstun cancel reduces vertical launch distance (W:Momentum_canceling).
- **Horizontal drift is blocked until the original hitstun would have ended**, even after a hitstun
  cancel. A double jump bypasses this (W:Hitstun_canceling).
- Momentum commands (velocity events) are ignored during knockback above 0.2 launch speed unless
  LA-Bit 57 is set (#3298) (M). This is the mechanism behind "specials that cancel momentum"
  (Oil Panic, Spinning Kong; W:Momentum_canceling).
- A double jump cancels its animation but not its velocity. "DJC" is gone in Brawl
  (W:Interruptibility). Jump squat is a per-character attribute.
- Wavedash is gone because airdodges keep momentum. Wavelanding is still possible, and its slide
  length depends on air speed, not traction (W:Wavedash).
- Walljump: timer 130 (#23069), decay ×0.96 (#3224), initial H ×0.9 (#3225). Wall-cling timer 180
  frames, halving per consecutive cling (#3230, #23074).
- Footstool: height decay 0.75 (#3226). Footstooled targets can't tech (W:Footstool_Jump).

## G. Environment collision

- **ECB = "rhombus" / "SCD" (stage collision diamond) (H for shape).** `soGroundShapeImpl` has
  shape kinds `Rhombus_Modify`, `Rhombus` and `Rhombus_Follow_Node`, with flags `Fix, No_OFS,
  Min_U, Min_LR, No_Modify, Free_Y, Front_Fix, Up_Fix` and fields `m_rhombusUp/Down/Width`,
  `m_rhombusFollowNode`, `m_downFriction`, `m_collMaterialType`
  (BH:so/ground/so_ground_shape_impl.h).
- **Does it follow the animation? Yes (M).** The misc section per character lists ECB bones plus
  `min_width` and `min_height`. brawllib_rs computes the ECB as the bounding extent of those bones,
  grown to the minimum size, with the bottom clamped to not go below TransN. It labels this
  explicitly as "a guess from my observations" (BLR:high_level_fighter.rs ll.351-395).
  - PM adds "TopN Y Used as SCD Bottom in Air for 10 Frames" (hooking
    `soGroundShapeImpl::updateRhombusModify`), which implies **vanilla Brawl's airborne ECB bottom
    follows the bones from frame 1**. Melee locks it (PP:Project+/Memory.asm; MAP). (M)
- **Correction kinds (H):** `Correct_None, Ground, Ground_Cliff_Stop, Ground_Ottotto (teeter),
  Cliff, Air, Air_Passable, Keep, Ground_Cliff_Stop_Front`.
  - Cliff checks: none, always, always-both-sides, on-drop, on-drop-both-sides (BH, same file).
  - Scripts pick edge behaviour with `08 00` (slide off / stay on / airborne) (BLR).
  - PM "Slide Off Edges in Certain Actions" hooks `soGroundModuleImpl::notifyEventChangeStatus`,
    so edge-slide mode is set per status on status change (PP:ProjectM/Ledge.asm; MAP). (M)
- **Stage geometry (H)** (BC:SSBB/Types/CollisionDef.cs):
  - Points plus planes. Each plane links two points and has a type: Floor 1, Ceiling 2,
    RightWall 4, LeftWall 8.
  - Plane targets: Characters, Items, PokemonTrainer, Bucculus, Crush.
  - Material flags: `DropThrough` (soft platform), `Rotating` (type from angle), `SuperSoft`
    (knocked through at high speed; Skyworld clouds), `LeftLedge`, `RightLedge`, `NoWalljump`,
    plus a material byte (ice, and so on).
  - Collision objects group planes and can bind to a bone, which is how moving platforms work.
- **Supersoft platforms (H).** Launch speed ≥ 2 downward passes through, and hitstun is ×0.5 when
  that happens (#3291-3292; W:Platform).
- **Ledge grab box (H/M).** Per-character `ledge_grab_boxes` (x_left, y, x_padding, height) extend
  from the ECB sides. Reverse grab width is ×0.6 (#3196; "40% less", W:Edge). It is enabled by
  script `0C 09`, front or front+behind. Holding down (stick < −0.66) prevents auto-grab
  (#3192; W:Edge). Ledge snap 3 frames (#23047).
- **Air/ground transitions:** landing and lost-ground notifications
  (`StageObject::notifyLostGround`, `Fighter::notifyEventChangeSituation`; BH). Grounded
  knockback: a launch angle more than 10° below the ground (0.1745 rad) bounces; the grounded
  bounce multiplies vertical speed by 0.8 (#2013-2014).
- **Knockback that does not leave the ground stays grounded (H).** A 0° angle does not tumble
  grounded targets even at ≥32 hitstun; they slide instead (W:Angle).

## H. Hitboxes / hurtboxes

- **Shapes (H).** Hitboxes are spheres. Special hitboxes can stretch to the bone, giving a capsule.
  Hurtboxes are capsules per bone: `offset`, `stretch`, `radius`, `zone` (low/mid/high),
  `grabbable`, `trap_item_hittable` (BLR:sakurai/fighter_data/misc_section.rs; W:Hitbox).
- **Interpolation (H).** A hitbox covers the swept volume from last frame's position to this
  frame's (W:Hitbox). BLR interpolates only if the same id existed last frame in the same set.
  Hurtboxes do not interpolate.
- **Once-per-target (M).** Hitboxes belong to a **set (part)** and the id orders priority within
  it; the lower id wins (W:Hitbox).
  - The hit-list resets when a set becomes empty: deleting every hitbox of the set and then
    creating one "forces rehit" (BLR:script_runner.rs comments).
  - Special hitboxes have a periodic rehit rate.
  - Different parts can each hit on the same frame (Marth usmash; W:Hitbox).
- **Priority / clank (H/M).** Clank if the damage difference is at most 9 (#2037; W:Priority).
  - Rebound exists in data but is "disabled altogether" in Brawl (W:Hitbox). P+ "Rebound Flag
    Works Again" says it was a coding error (PP:Project+/Hitbox.asm).
  - Grabs beat hitboxes, with the grabber armoring through the damage. Simultaneous grabs resolve
    by **port priority** (W:Priority).
- **Hurtbox states (H):** normal, invincible, and intangible (three flash variants), per bone or
  global (BLR). Hitbox flags can ignore invincibility or intangibility (BH `m_isInvalidInvincible`,
  `m_isInvalidXlu`).
- **Armor (H):** super armor, heavy armor by knockback, heavy armor by damage (script `1E 00`).
  Knockback armor subtracts after calculation (W:Knockback). PM adds "Subtractive Knockback Armor"
  (PP:ProjectM/Knockback.asm).
- **Reflect/absorb:** separate shield-type collision groups `soCollisionShieldModuleImpl` (slots 9
  and 10) with Reflector/Absorber presenters (BH:so/collision). Max 7 reflections (#22005).
  Perfect shield *deflects* projectiles without changing their owner (W:Perfect_shield).
- **Hit categories (M):** Player A, Items B, Articles C, Stage hurtboxes 6-9, Boss 5
  (PP:Project+/Hurtbox.asm comment).
- **Tumble collateral hitbox (H).** A tumbling fighter damages others it hits, 1-4%, owned by the
  launcher. It scales between launch speed 2.3 and 3.8 (#3308-3309; W:Knockback).

## I. Damage, knockback, hit reactions

**Knockback (H):** `KB = ((((p/10 + p·d/20) · 200/(w+100) · 1.4) + 18) · s) + b) · r`
(W:Knockback). Terms:
- `p` is post-hit percent. `d` is the damage **including staleness or freshness** (in Melee it was
  unstaled). `w` is weight (100 if weight-independent). `s` = KBG/100. `b` = BKB.
- `r` multiplies launch rate, the handicap/type-effectiveness factor (1.1/0.9 for PT Pokémon),
  size items, and smash-charge interrupt ×1.2 (#3163).
- Set knockback (WDSK): `d` = WDSK and `p` = 10.
- **No crouch-cancel knockback reduction in Brawl.** The constant exists but is unused (#3172
  "(Unused)"; W:Crouch_cancel). CC only multiplies victim hitlag by 0.667 (#3171).
- Frozen targets take ×0.25 knockback (#3341).

**Gravity term (H for existence, M for application):** vertical launch boost
`= 5 · (gravity − 0.075)` applies **only when tumbling** (#3288-3289; W:Knockback, W:Gravity).
Sources say it "increases vertical launch speed … depending on how vertical the angle is". Whether
it adds to the vertical component or scales with sin θ is **unconfirmed**; a trace test is needed.

**Launch (H):** speed = KB × 0.03, decaying 0.051 per frame (#2010, #3294). The results screen's
"mph" is KB/0.03 (W:Knockback). A bounce off a wall, ceiling or ground multiplies knockback by
**0.85** (#3285; "15%", W:Knockback). A meteor on a grounded target counts as a bounce.

**Hitstun (H):** `hitstun = KB × 0.4` (#2002; W:Hitstun). Reaction tiers:
- ≥10 frames: Damage_2 animation; ≥21: Damage_3; **≥32 (KB 80): tumble** (DamageFly) (#2003-2005).
- **Disagreement:** W:Knockback's table puts the tumble minimum at 80.0001 KB. Treat the boundary
  (> vs ≥) as open.
- Rounding (floor or ceil) is **unconfirmed for Brawl**.

**Hitstun canceling (H, one small disagreement).** From tumble or reel:
- airdodge usable on **frame 14** (#23089 "frame you can interrupt"; W:Hitstun "after 13 frames");
- aerial on **frame 26** (#23088).
- **Disagreement:** W:Hitstun says aerials come "after 25 frames" (= frame 26, consistent);
  W:Hitstun_canceling says "after 26 frames". IC data favours frame 26.
- Non-tumble hitstun cannot be canceled, and targets hit by non-tumble knockback **cannot land out
  of it**; they stay in flinch until hitstun ends. Melee allowed landing (W:Hitstun).
- Horizontal air control stays locked until the original hitstun ends (§F).

**Hitlag (H):** `floor(floor((d·0.3846154 + 5) · h · e) · c)` (W:Hitlag; constants #2019/#2020):
- `h` is the per-hitbox multiplier (new in Brawl), `e` = 1.5 for electric (#2028), `c` = 0.67 for
  crouching victims.
- Cap 30 frames, 20 when CC (#2018; W:Hitlag). Zero-damage hits get 0 hitlag.
- A "no hitlag" flag exists. Shielders ignored `h` in Brawl (W:Hitlag).
- Throws can deal victim-only hitlag on release.
- Paralyze uses a separate formula (#2029-2031).

**DI (H):** trajectory DI max **18°** (0.314159 rad, #3290), perpendicular component, stick read
on the last hitlag frame. **Only for tumble knockback** (W:Directional_influence). No LSI (that
started in Smash 4).

**SDI/ASDI (H):**
- SDI distance 6 per pulse, ASDI 3, stick threshold 0.7 (#3173-3175). SDI window 4 (#23041).
- The per-hitbox SDI multiplier (new in Brawl) applies to SDI and ASDI but not shield SDI. Shield
  SDI is ×0.66 (#3176).
- The C-stick can SDI ("double-stick"). Pulses need a new direction per axis (W:Smash_directional_influence).
- **Disagreement:** W:Hitlag and W:SDI say SDI is possible from hitlag frame 2. Grounded SDI
  cannot go upward. PM adds "Enable ASDI Downwards while Grounded", implying vanilla blocks it
  (PP:ProjectM/DirectionalInfluence.asm).

**Sakurai angle 361 (H):** 45° vs airborne targets (#2006). Against grounded targets it is 0°
below KB 60 and scales to 37° at KB 88 (#2007-2009; W:Sakurai_angle table "0/37/45 … 60/88").
Angle 365 (autolink) uses ×0.5 launch speed (#2012). Meteor range is 230°-310° (#22001-2).

**Meteor cancel (H):** jump or up-B after **25 frames** for most characters. Per-character values:
Charizard 30, Ivysaur/Olimar/ZSS 15, MK/Pit 32, Wolf 60, Yoshi 20 (W:Meteor_smash). This is the
attribute at 0x5C (BLR). Only above tumble. The "early press penalty" can be bypassed by
buffering or tap-jump (W:Meteor_smash).

**Knockback stacking (M):** a new hit either replaces the current knockback velocity or not,
decided by relative strength. Threshold ×0.8 (#3296 "KB Velocity Stack/Overwrite Threshold").
There is no vector merging (W:Project_M: "In Brawl, whether to replace the old knockback is
based on the relative strength of the two attacks, and no merging is performed").

**Staling (H)** (W:Stale_Moves):
- 9-slot queue with reductions 0.10, 0.09 … 0.02 (sum 0.54). A move not in the queue gets a
  **freshness bonus ×1.05**.
- Staled damage feeds knockback; that is the big change from Melee.
- Multi-hit later hits are protected. Projectile staleness is per object.
- Pokémon Trainer, Zelda/Sheik and Samus/ZSS transforms reset the queue.
- Some deeply nested subroutine hitboxes escape staling. This is a bug candidate (W:Stale_Moves).

**Tripping (H):** see J.

**Tech (M):** tech window 16 frames (#23052), fail lockout 40 (#23053). P+ changes 16→20
(PP:Injects/Fighter/Constants.asm). Brawl removed the ledge tech and pre-hit tech buffering.
Pressing shield too early in tumble gives an airdodge (W:Tech). No tech for 3 frames after hitlag
in tumble (#23094).

## J. Other core systems

**Shield (H; W:Shield, W:Shieldstun, #3233-3255):**

| Item | Brawl value |
|---|---|
| Max HP | 50 (effective 71.43 because shield damage = dmg × (1 − 0.3)) |
| Depletion / regen | 0.28 / 0.07 per frame |
| Break reset HP | 30 (= 60%) |
| Size | `shieldSize · (0.15 + 0.85·HP/50)` |
| Shieldstun | `floor(d · 0.345)`. The IC form is `floor((1−0.7)·d·1.15 + 2) − 2`, which is equivalent. <2.9% gives 0 stun. |
| Defender pushback | `(d·0.069 + 0.4) · f`, max 1.6; f = 1, or 0.15 on perfect shield |
| Attacker pushback | `d·0.04 + 0.025`, decays by traction × 1.1 (0.05 in air) |
| Shield drop lag / min hold | **wiki 7 / 7** vs **IC 8 (#23080) / 8 (#23076)**; likely a "last lag frame" vs "first actionable frame" convention |
| Perfect shield window | **wiki 3 frames** vs **IC 4 (#23078)**; P+ annotates it "4(3)→3(2)", i.e. value − 1 = effective frames |
| Shield break stun | 400 − 1/frame − 3/input; the minimum-90 clamp "does not work due to coding error" (#3200-3203) |

- There is no analog light shield (Wii-era input). Yoshi's shield is special.

**Ledges (H):**
- Auto-grab while airborne unless holding down. Grabs behind use a ×0.6 box. Ice Climbers can
  share a ledge (W:Edge).
- Intangibility is **23 frames** on grab (#23051; W:Edge table: 23 plus a 23-frame grab animation,
  Pikachu 11).
- Intangibility carries over when letting go (the basis of planking) (W:Edge, W:Planking).
- Hang time is 6 s below 100% and 5 s at or above (#23048 = 360 frames; W:Edge). There are 30
  frames between regrabs (#23050).
- Tethers grab ledges. Edge-hogging blocks grabs. Brawl has no ledge-grab limit (a tournament
  rule), unlike Ultimate.

**Grabs (H/M):**
- Hold time = `90 + 1.7·%`, reduced 1 per frame and 8 per input (#23085, #3259-3260, #3266).
- Grab break from outside damage: 10 total, or 11 in one hit (#2033-2034).
- Throw invulnerability 8 frames (#23086).
- Weight-dependent throw factor = `clamp(weight·0.01, 0.5, 2.0)` (#3272-3274).
- Pivot grab (CatchTurn) is new in Brawl.
- Grab release: ground 30 frames of victim lag; air 50 frames (49 for Jigglypuff) with no drift,
  giving the grabber +21 (W:Grab_release).

**Tripping (H):**
- Dash tap has a **1%** chance, run turnaround **1.25%**. IC gives `(0.02−0)·0.5 + 0` and
  `(0.025−0)·0.5` (#3208-3212; W:Tripping).
- Attacks: base **13.5%** (`(0.25+0.02)/2`, #3206-3207) when KB > 55 (#2032) and the hit doesn't
  lift the target. The hitbox trip rate adds to this; a negative rate disables the base chance.
- IC note: a bonus of 0 "requires Damage_3 animation to trip" (M).
- Tripped fighters sit and have weak getups; auto-stand after 240 frames (#23058).

**Other:**
- Glide (Meta Knight, Pit, Charizard; glide window attribute 0x8C).
- Footstool.
- Crawl, wall cling, tether.
- Bury, sleep, stun, freeze and flower timers with formulas (#3312-3347).
- Items hook through `soItemManageModule` and script namespace 1F.

## K. Articles / projectiles / character-specific entities

- **Articles (H)** are `Weapon` tasks (category 0xC; `processUpdate/[Weapon]` etc. in MAP). They
  carry their own actions, subactions, scripts, attributes and variables (LA/RA per article)
  (BRE:Articles.md, BRE:Article_Variables.md).
  - They are generated by script `10 00 <articleId>`. Articles can spawn sub-articles, and the
    same id means a different thing when called from a parent article (Mario's cape vs FLUDD's
    water).
  - Subaction 1 is often "on hit / end of life". Lifetime is counted in a concurrent loop.
- **Kinetics:** separate energy types (`wnKineticEnergyNormal`, `wnKineticEnergyGravity`) and item
  energies (`itKineticEnergy*`) (MAP). This is the same component model as fighters.
- **Staleness** attaches to the projectile object. If an article replaces itself it re-stales
  (W:Stale_Moves).
- **Nana (Ice Climbers)** is a second `Fighter` that shares the staleness queue, and only Popo
  writes to it (W:Stale_Moves). Grabs can be player-controlled per climber (W:Grab).
- **Pikmin, Pokémon Trainer, Zelda↔Sheik and Samus↔ZSS** are modelled as fighter "change" with
  `changeSucceedCore` / `setupChangeSucceedWork` (BH:ft/fighter.h) (M).
- **Final Smash articles** need `Fit<Name>Final.pac` to be loaded (BRE:Articles.md).

## L. Input processing

- **Pipeline (H):** `gfPadSystem::updateLow`/`PADRead` → `gfPadStatus` → `ipSwitch::update`
  (logical inputs, custom controls, replay record and play) → `soControllerImpl` via
  `IpHuman`/`aiInput` (BBK:notes/Fracture/Input Path).
  - Controllers: GameCube, Wii Remote (solo and +Nunchuk) and Classic.
  - Controller type is erased after `ipSwitch`.
- **Thresholds (M; IC 3117-3195):** tilt thresholds 0.25; smash sensitivity 0.6625; up/down smash
  window 4 frames; spotdodge −0.7; roll 0.7; ledge release 0.25 within ±50°; tumble wiggle 0.8.
- The stick-to-float quantization and deadzone are **unknown**. P+ ships "UCF with Melee
  threshold" and "Directional Input Capped at Distance of 1", so vanilla allows stick magnitude
  above 1 (PP:ProjectM/DirectionalInput.asm, Project+/UCF.asm) (M).
- PM's "Controller Input Lag Fix" suggests an avoidable frame of input latency in vanilla (L).
- **Buffer:** universal 10 frames (W:Buffer). Stick-tilt moves need the stick released.
- **Tap jump** is a setting (requirement 0x2725 TapJumpOn).

## M. Randomness & determinism

- **RNG (H):** `mtRand` LCG, `seed = seed·0x41C64E6D + 0x3039` (BH:mt/mt_prng.h). Brawlback
  seeds `DEFAULT_MT_RAND` and `OTHER_MT_RAND`, so there are at least two streams
  (BBK:Codes/Brawlback/Brawlback.cpp).
- A built-in `mtPrngLog` records callers per game frame, which is a debug aid.
- **Gameplay uses of RNG (H):**
  - trips (dash, turn, attack);
  - DamageFlyRoll animation choice (30% at ≥100% damage, #2017), which changes hurtbox positions;
  - reeling vs tumbling, which is cosmetic but moves hurtboxes (W:Tumbling);
  - angle 364 (random);
  - script `RollADie` (requirement 0x2B), used by Luigi's misfire, Peach's turnips and G&W's Judge;
  - items and Smash Ball drop (`2·int(dmg)%`, #23063);
  - random GFX offsets (cosmetic).
- Brawl replays work: `ipSwitch` records inputs, so the game is deterministic given seed and
  inputs (BBK notes).
- Float precision: Broadway single and double. The constants are f32 (e.g. 0.3846154, not 1/2.6;
  W:Hitlag note). There are no known sim-affecting float quirks documented; **unknown**.

## N. Data & mod formats

**Files (H):**
- `.pac` is a Brawl **ARC** archive (nested files). `.pcs` is the same archive **LZ77 or
  "extended LZ77" compressed** (BLR:arc.rs, compression.rs).
- Per fighter:
  - `Fit<Name>.pac`: moveset data and misc (hurtboxes, ECB, ledge boxes);
  - `Fit<Name>MotionEtc.pac` or `Motion.pac` + `Etc.pac`: animations and effects;
  - `Fit<Name>NN.pac/.pcs`: costume model;
  - `FitKirby<Name>.pac`: Kirby hats;
  - `Fit<Name>Final.pac`;
  - C++ code `ft_<name>.rel`, with its constants in section[4] (BLR:fighter.rs;
    BRE:Fighter_Module_Constants.md).
- Common: `Fighter.pac` (common actions and subroutines) and `sora_melee.rel` (battle code).
- Stages: `STG*.pac` holds collision (`CollisionData`), STDT trap data and models, with code in
  `st_*.rel`.

**Moveset file (H):** a "Sakurai archive". Header: file size, lookup offset/count, section count,
external-subroutine count, then data. Sections and external references are named through a string
table (BC:SSBB/Types/SakuraiArchive.cs).
- The `data` section header is a list of offsets: subaction flags, model visibility, attributes,
  SSE attributes, misc section, common/char action flags, action interrupts, entry/exit actions,
  action "pre", subaction main/gfx/sfx/other script tables, bone refs, entry/exit overrides,
  static and entry articles (BLR:sakurai/fighter_data/mod.rs ll.9-60).
- Tools: BrawlBox/BrawlCrate (reads everything, has a PSA editor), Project Smash Attacks and
  OpenSA (legacy), PSA-Compressor, brawllib_rs (read and simulate)
  (W:List_of_modification_software).
- Events dictionaries: BC:.../Moveset/MoveDefNode.cs (308 entries, e.g. l.564 for 06000D00) and
  PSAC (276).

**Code mods:**
- Gecko `.gct` via Riivolution or the Homebrew launcher. `GCTRM` builds `.asm` into `.gct`.
- **Syriinge** is a runtime C++ hook framework; BrawlHeaders targets it.
- P+ also uses "inject" GCTs that write into the loaded `Fighter.pac` once
  (PP:Injects/README.md).

**How PM / Project+ change Brawl (H for "that", M for full effect):**

| Area | Change | Source |
|---|---|---|
| Global params | Rewrites IC constants in RAM. Examples: tech window 16→20; ledge intangibility 23→31; ledge snap 3→0; shield HP 50→60; shieldstun/pushback constants (1.15→0.35, 2→0.1, 0.7→0); powershield window 4→3; aerial landing-lag mod 0.35→0.1; walljump timer 130→20; meteor range 230-310→260-280; many stick thresholds | PP:Injects/Fighter/Constants.asm |
| Hitstun | Hitstun canceling removed (PM ships modified `Fighter.pac` data; W:Project_M) and non-tumble landing added ("NonTumble Hitstun Canceling v1.4", common-script inject) | PP:Injects/MoveDef/Hitstun.asm; W:Project_M |
| Knockback | Crouch cancel ×2/3 (actions 0x11/0x12); Melee-style knockback stacking ("stacks after 10th frame"); subtractive knockback armor | PP:ProjectM/Knockback.asm (hooks `soDamageModuleImpl::notifyEventCollisionHit2nd`, `soDamageTransactorActor::setupDamageStatusNormal`) |
| DI | DI below tumble; 18° limit with squared input; ASDI on shield; C-stick ASDI; ASDI down while grounded | PP:ProjectM/DirectionalInfluence.asm (`ftStatusUniqProcessDamageFly::correctDamageVector`, `ftStatusUniqProcessDamage::execStop`) |
| Airdodge | Melee directional airdodge: speed 3.1 along the stick angle, decays ×0.9 per frame, 28-frame default, sets a special air/ground state | PP:Project+/AirDodge.asm (`ftStatusUniqProcessEscape`) |
| L-cancel | Shield within a window before landing halves landing lag, plus a flash | PP:Project+/L-Cancel.asm (`ftStatusUniqProcessAttackAir`, `ftStatusUniqProcessLanding`) |
| Staling | Melee reductor table, stale damage but not knockback | PP:ProjectM/Damage.asm |
| Tripping | Random trips removed; only trip rate 1.0 trips | PP:Project+/TripRate.asm; W:Project_M |
| Ledge | No reverse grabs in common actions; Melee edge-grab-box offsets; tether can't edgehog; ledge intangibility 0 after 5 grabs; momentum removed on grab | PP:ProjectM/Ledge.asm, Project+/LedgeGrab.asm |
| ECB | Airborne ECB bottom locked to TopN for 10 frames (Melee-like) | PP:Project+/Memory.asm |
| Hitbox flags | Rebound fixed; new flags (front-only, ignore armor, untechable, KO after 100%) | PP:Project+/Hitbox.asm |
| Buffer | Brawl buffer off, with an optional 3-frame buffer | W:Project_M; PP:Project+/L-Cancel.asm |
| Physics | "Custom Physics Engine": per-action and per-subaction frame-speed and fast-fall control | PP:ProjectM/Modifier/Physics.asm |

## O. Notable quirks / UB-dependent behaviour

**Engine bugs or UB (candidates NOT to reproduce; record them as divergences):**
- Shield-break minimum stun clamp is broken (#3201 "does not work due to coding error"). L-M: it
  is a data-level bug, cheap to reproduce if wanted.
- Rebound property is present but inert ("coding error", PP:Project+/Hitbox.asm; W:Hitbox).
- Stale-move escape for hitboxes nested deep in subroutines (ZSS nair, Galaxia Darkness;
  W:Stale_Moves). This is script-signal propagation.
- Self-interrupting moves don't stale during a chain (W:Stale_Moves).
- Script-order bugs, e.g. Dedede's bair auto-cancel (W:Auto-canceling). These are **data**
  artefacts; reproducing the script VM exactly reproduces them for free.
- `And`/`Or` events leaking into the active if-block (BLR). This matters only if we run scripts
  verbatim.
- The `06 05` Invincible state appears broken (BLR comment) (M).
- Many named glitches (Wolf's arm, tether displacement, grab-release glitch, Ice Climbers
  desyncs) are fixed in P+ (PP titles). Treat most as UB until a trace says otherwise.

**Designed or emergent techniques to keep:**
- hitstun canceling, momentum canceling (bucket braking, Spinning Kong)
- planking via intangibility carry-over
- chain grabs (no DI below tumble, plus gravity bias)
- DACUS, glide toss, wavelanding
- 10-frame buffer tricks: instant turnaround, buffered DACUS
- shield SDI anti-planking
- double-stick SDI
- perfect-shield canceling

## P. Takeaways for a shared engine

**Looks common with Melee (and later games):**
- Knockback formula; launch-speed ×0.03 and ×0.051 decay; hitstun ×0.4; 32-frame tumble line
- Sakurai angle
- Phase-major per-frame processing
- Bone-attached sphere hitboxes with interpolation
- Capsule hurtboxes
- Diamond ECB
- Stage lines with floor/wall/ceiling and ledge flags
- LCG RNG with the same constants as Melee

**Looks like Smash 4/Ultimate:**
- Module-accessor fighter composition (soXxxModule)
- **Kinetic-energy velocity components**
- Status classes with init/exec/exit/stop callbacks
- Data-driven interrupt groups
- Per-hitbox hitlag, SDI and trip multipliers

**Truly Brawl-specific variation points:**
1. Hitstun cancel windows: 14/26 in Brawl vs Smash 4's 40/45 with launch-speed gates.
2. DI and landing gated on tumble; no crouch-cancel knockback.
3. Gravity-dependent vertical launch boost.
4. Staleness in knockback, plus freshness bonus.
5. Random tripping.
6. Momentum-preserving non-helpless airdodge.
7. Universal 10-frame buffer with exceptions.
8. Shield constants: 0.345 stun, 0.15 perfect-shield pushback.
9. Ledge rules: 23-frame intangibility with carry-over, reverse grabs, no regrab limit.
10. Knockback stacking by an "overwrite" threshold.

**Unknowns to resolve by trace:**
- exact sub-phase contents of Anim, Update and MapCorrection
- ECB algorithm (BLR's is a guess)
- how the gravity boost is applied
- rounding of hitstun and shieldstun
- 7-vs-8 and 3-vs-4 off-by-one conventions
- stick quantization

---

## Disagreements & weak spots (summary)

| Topic | Source A | Source B | Resolution plan |
|---|---|---|---|
| Aerial hitstun-cancel frame | W:Hitstun "after 25" / #23088 = 26 | W:Hitstun_canceling "after 26" | Trace; IC favours actionable frame 26 |
| Tumble threshold | #2005 "32 frames" (≥?) | W:Knockback "80.0001 KB" (>) | Trace at KB 80.0 |
| Shield drop / min hold | W:Shield 7 / 7 | #23080 = 8, #23076 = 8 | Likely an off-by-one convention |
| Perfect shield window | W:Perfect_shield 3 | #23078 = 4 ("4(3)" per PP) | value − 1 = effective frames (PP annotation) |
| ECB construction | BLR bone-extent + min size (self-described guess) | none better public | Trace or read `calcRhombusModify` |
| Vertical gravity boost | "adds" (W:Gravity) | "depends on how vertical the angle is" (W:Knockback) | Trace two angles |
| Knockback stacking | W:Project_M "replace by relative strength" | #3296 0.8 threshold (label only) | Trace |
| Hitlag multiplier on shield | W:Hitlag: shields ignore `h` in Brawl | – | Trace |

## Wanted pages (Smashboards; the user fetches them into `research/sources/`)

| Thread | Why |
|---|---|
| http://www.smashboards.com/showthread.php?t=239768 ("The ActionID Thread") | Canonical common action and subaction IDs and semantics; BRE:Actions.md cites it as its source |
| http://www.smashboards.com/showthread.php?t=210557 and t=162546 (Brawl weight and falling-speed calculations) | Original derivations of the weight and gravity attributes and the vertical knockback boost |
| http://www.smashboards.com/showthread.php?t=232957 (percentages characters survive with DI) | DI plus momentum-cancel survival data; good trace-test oracles |
| http://www.smashboards.com/showthread.php?t=182223 ("The Armor Project") and t=163775 (super armor list) | Heavy-armor semantics (knockback vs damage threshold) and Yoshi double-jump armor |
| https://smashboards.com/threads/if-they-didnt-hate-me-before-they-will-now-vayseths-official-chaingrab-thread.237961/ | Grab-release frame numbers and chain-grab conditions (non-tumble, no DI) |
| http://smashboards.com/threads/stuff-that-most-of-us-know-but-which-isnt-really-explained-anywhere.291324/ | Set-knockback and other formula edge cases |
| Magus / Shanus / Dantarion PM research threads on Brawl internals (hitstun, knockback stacking, SCD/ECB, airdodge) in the "Project M" and "Brawl Hacking" subforums, https://smashboards.com/categories/project-m.465/ | Authors of the PP codes; they explain vanilla behaviour that the codes replace (stacking threshold, ECB bottom, DI below tumble). Exact thread URLs are unknown; search "Magus knockback stacking", "SCD bottom", "hitstun canceling PSA". |
| "tinyurl.com/HitboxParam" (hitbox parameter doc cited in PSAC) | Full hitbox flag-bit documentation; likely a Smashboards or Google Docs page |
| Omega Tyrant's momentum-canceling data thread (cited on W:Momentum_canceling) | Per-character momentum-cancel endurance tables, usable as oracles |

---

## Three most important cross-game design implications

1. **Velocity must be a set of named, independently decaying components, not one vector.** Brawl
   (like Smash 4/Ultimate) sums kinetic energies: controller, motion, gravity, damage, stop,
   ground, jostle and wind. Mechanics like momentum canceling, "drift locked until hitstun would
   have ended" and specials that zero only knockback depend on that split. Melee's self/knockback
   split is a special case of it. Make "velocity component list + per-component decay/mask" the
   core abstraction.
2. **The move-script VM and data-driven interrupts are the real variation point, more than the
   formulas.** Several things live in each game's script semantics and are timed through frame
   speed: IASA, auto-cancel, buffer eligibility, hitbox sets and rehit, concurrent threads and
   interrupt groups. Brawl also has async vs sync timers, And/Or quirks and bugs that live in the
   data. A per-game script interpreter that runs the original event streams faithfully reproduces
   a lot of behaviour "for free", including the data-level bugs.
3. **Put hit-resolution rules behind per-game policy objects keyed off a shared pipeline.** Each
   game swaps in its own version of:
   - hitstun-cancel windows,
   - tumble gating of DI, landing and gravity boost,
   - crouch-cancel factors,
   - stale-into-knockback,
   - trip RNG,
   - knockback stacking,
   - shield constants.

   The phase order (anim → update → map-correct → fix-pos → collide → catch → hit) and the
   formulas' skeleton are shared. Brawl's IC table shows these are mostly **constants plus a few
   switches**, so a per-game param table plus a handful of policy hooks should cover 64 → Ultimate.
