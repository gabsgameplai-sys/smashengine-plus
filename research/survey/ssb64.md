# Super Smash Bros. 64 — engine survey

Source: 100%-matching decomp at `~/decomps/ssb64` (US build unless noted; `REGION_US`/`REGION_JP`
differences are called out). All citations are `path:function` relative to that repo; line numbers are
approximate (as of this survey). Confidence: **H** = read directly in code, **M** = inferred from code +
naming, **L** = outside knowledge / not verified here.

Conventions used below:
- "tick" = one call of `gcRunAll` (one gameplay frame).
- Units are the game's world units (Mario terminal fall speed = 44 u/tick, shield sphere radius 30 u × scale).
- Stick values are signed integers clamped to ±80 (`I_CONTROLLER_RANGE_MAX`, `include/macros.h`).
- `lr` = facing, ±1.

---

## A. Per-frame pipeline

### A.1 Scheduler (H)
`src/sys/objman.c:gcRunAll` (≈l.2203) runs:
1. Every GObj's optional `func_run`, in link-id order (rarely used in battle).
2. Then the **process queue by priority, from 5 down to 0**. Every GObj registers processes with a priority
   0–5 (`gcAddGObjProcess`, >=6 is an error). Within one priority, processes are ordered by
   **link id, then by position in that link list** (`objman.c:gcLinkGObjProcess` ≈l.246).
   So each priority is a global "pass" over all objects.

Link ids (`src/sys/objdef.h`): Ground=1, Fighter=3, Item=4, Weapon=5, Effect=6/8, ... (Fighters before
items before weapons within a pass.)

### A.2 Registered passes in battle (H)

| Pri | Stage (`gr`) | Fighter (`ftmanager.c:~858`) | Item (`itmanager.c:415`) | Weapon (`wpmanager.c:304`) | Effect |
|---|---|---|---|---|---|
| 5 | – | `ftMainProcUpdateInterrupt` | – | – | – |
| 4 | stage `proc_update`, `mpCollisionAdvanceUpdateTic` (`grdisplay.c:209`) | `ftMainProcPhysicsMapDefault` | – | – | – |
| 3 | – | `ftMainProcPhysicsMapCapture` | `itProcessProcItemMain` | `wpProcessProcWeaponMain` | `proc_update` |
| 2 | – | `ftMainProcSearchCatch` | – | – | – |
| 1 | – | `ftMainProcSearchHitAll` | `itProcessProcSearchHitAll` | `wpProcessProcSearchHitWeapon` | – |
| 0 | – | `ftMainProcParams` | `itProcessProcHitCollisions` | `wpProcessProcHitCollisions` | – |

So there are **six** fighter processes (the brief said five): PhysicsMap is split into a "default" pass
(4) and a "capture" pass (3). `ftMainProcPhysicsMapDefault` runs physics unless the fighter is the
*dependent* half of a grab pair; `ftMainProcPhysicsMapCapture` runs it only for that dependent half,
one pass later, so a held fighter is positioned after its holder moved (`ftmain.c:ftMainProcPhysicsMapDefault/Capture` ≈l.1918–1940).

### A.3 Fighter tick in detail (H)

**Pass 5 — `ftmain.c:ftMainProcUpdateInterrupt` (≈l.1214)**
1. `status_total_tics++` (unless control disabled).
2. Input latch (see L). Taps/releases are OR-accumulated while in hitlag.
3. Stick tap/hold counters, `tics_since_last_z`.
4. Hitlag countdown: `hitlag_tics--`; on reaching 0: clear `is_knockback_paused`, call `proc_lagend`.
5. If not in hitlag: **advance animation + run motion scripts** (`ftMainPlayAnimEventsAll`): sets root-motion
   baseline, advances figatree keys, updates joint transforms, runs script events *except effects*.
6. Colour-animation scripts (`ftMainRunUpdateColAnim`) — run even in hitlag.
7. Timers that tick **even during hitlag**: `intangible_tics`, `invincible_tics`, `star_invincible_tics`,
   heal-over-time, hammer, damage-shake (`shuffle_tics`). `proc_passive` hook.
8. If not in hitlag: `proc_update` (state logic, anim-end transitions), then `proc_interrupt` (input-driven
   transitions), combo-counter reset, **jostle** velocity computation vs other grounded fighters on the same
   floor line.
9. Clear `coll_data.vel_push`.

**Pass 4/3 — `ftmain.c:ftMainProcPhysicsMap` (≈l.1739)**
1. `pos_prev = TopN.translate`.
2. If not in hitlag: `cliffcatch_wait--`; `proc_physics` (state physics → writes `vel_air`); knockback
   decay (see F/I); **integrate** `pos += vel_air + vel_damage_air`.
3. `proc_lagupdate` (runs even in hitlag — this is where SDI lives).
4. `pos_diff = pos - pos_prev`; if grounded on a line, add that line's platform velocity.
5. Blast-zone/dead check (`ftCommonDeadCheckInterruptCommon`), altitude-warning SFX.
6. `proc_map` (environment collision; usually decides landing/fall/ledge transitions) — Kirby star effect.
7. `proc_slope` (foot/slope contour), recompute all joint world transforms.
8. If not in hitlag: run the deferred **effect events** of the motion script (`ftMainUpdateMotionEventsForwardEffect`) and `proc_accessory`.
9. **Hitbox positioning**: each active hitbox's world position computed from its joint (state machine New → Transfer → Interpolate; see H).

**Pass 2 — `ftMainProcSearchCatch`**: stage hazard objects (`ftMainSearchHitHazard`), then if the fighter
is in a grab state, find the closest grabbable victim and **immediately** run `proc_catch` / `proc_capture`
(status changes happen inside this pass).

**Pass 1 — `ftMainProcSearchHitAll` (≈l.3795)**: the fighter acts as **victim**: resets its hit log,
tests other fighters' hitboxes (`ftMainSearchHitFighter`), items, weapons, stage hazards/floor materials.
Each accepted hit is appended to a 10-entry hit log; damage is queued (`damage_queue`). Then
`ftMainProcessHitCollisionStatsMain` picks the **single strongest hit by knockback** and records its
angle/element/direction.

**Pass 0 — `ftMainProcParams` (≈l.3816)**: shield regen/decay-by-damage; apply queued damage and the chosen
knockback (enter damage state); else shield-stun, else clank-rebound, else attacker-hit callback; else
reflect/absorb reactions. Compute **hitlag** for whichever event happened. Clear all per-tick accumulators.
Sword-trail sampling.

### A.4 Order-sensitive facts (H unless noted)
- All fighters' state/input logic (pass 5) runs before any fighter moves (pass 4). Stage platforms move
  in pass 4 **before** fighters (ground link id 1 < fighter 3).
- All hit *detection* for every object (pass 1) completes before any hit *resolution* (pass 0), so
  simultaneous trades are symmetric. The attacker's hitlag multiplier (electric → 1.5) is written into
  the attacker during the victim's pass-1 processing and read in the attacker's pass-0 (`ftMainProcessHitCollisionStatsMain`).
- Clank checks between two fighters are only done once per pair, when the victim's scan reaches a fighter
  **after itself** in the link list (`is_check_self`, `ftMainSearchHitFighter` ≈l.3060). Jostle direction
  when exactly overlapping also depends on list order (`ftMainProcUpdateInterrupt`).
- Grabs are resolved per-grabber in list order inside pass 2 with immediate status changes: when two
  fighters could grab each other the earlier one in the list wins (M — the victim's `ftMainSetStatus`
  clears `is_catchstatus`).
- Weapons/items move in pass 3, i.e. after fighters, using the fighter state of this tick.
- Motion-script effects spawn after physics/map so particles appear at the post-move position.
- A status change requested while events are "forwarded" flushes the old state's pending effect events
  first (`ftMainSetStatus` start).

---

## B. Fighter state

Main struct: `src/ft/fttypes.h:struct FTStruct` (≈l.960+). Key fields (H):

| Group | Fields | Notes |
|---|---|---|
| Identity | `fkind`, `player`, `team`, `handicap`, `pkind` (Man/Com/Key/Demo), `costume`, `detail` | |
| Position | **TopN root joint** `joints[nFTPartsJointTopN]->translate` (= `DObjGetStruct(fighter_gobj)`) | Position *is* the root joint. `coll_data.p_translate` points at it. |
| Facing | `lr` ∈ {−1, +1}; TopN `rotate.y = lr·90°` set on every status change | |
| Velocities (`physics`) | `vel_air` (self, xyz), `vel_ground` (self, x along floor + z depth), `vel_damage_air` (knockback xy), `vel_damage_ground` (knockback along floor), `vel_jostle_x/z` | Self vs knockback are separate channels, summed at integration. |
| Env | `ga` (ground/air), `coll_data` (floor/ceil/wall line ids, floor angle/normal, flags, ECB `map_coll`, ledge box), `jumps_used`, `cliffcatch_wait` | |
| Damage | `percent_damage` (s32, cap 999), `damage_queue`, `damage_lag`, `damage_knockback`, `damage_angle/element/lr/index/joint_id`, `damage_player`, `damage_mul`, `damage_resist` (HP armor), `knockback_resist_status/passive` | |
| Timers | `hitlag_tics`, `intangible_tics`, `invincible_tics`, `star_invincible_tics`, `shuffle_tics`, `status_total_tics`, `playertag_wait`, `acid_wait`, `damagefloor_wait` | |
| Hit state | `hitstatus` (whole body), `special_hitstatus` (timed), `star_hitstatus` (Starman), per-hurtbox `damage_colls[11].hitstatus` | Hierarchy of four sources; all must be Normal to take damage. |
| Shield | `shield_health` (max 55), `shield_damage(_total)`, `shield_lr`, `is_shield/is_reflect/is_absorb`, `special_coll` | |
| Attacks | `attack_colls[4]`, `is_attack_active`, `attack_damage`, `attack_shield_push`, `attack_rebound`, `motion_attack_id`, `motion_count`, `stat_flags/stat_count` | |
| Grab | `catch_gobj` / `capture_gobj`, `catch_mask`, `capture_immune_mask`, `throw_desc`, `is_catch_or_capture` | |
| Scripts | `motion_scripts[2][2]`, `motion_vars.flags.flag0..3` (script → code flags), `anim_desc` flags | |
| Callbacks | `proc_update/interrupt/physics/map` (from status table); `proc_slope/accessory/damage/trap/hit/shield/passive/lagupdate/lagstart/lagend/status/catch/capture` (set by code) | Status change resets all non-table hooks to NULL except `proc_slope`. |

Per-state variables: a union `status_vars` (`status_vars.common.damage`, `.guard`, `.kneebend`, … and
per-character unions) — reused storage, meaning is status-specific (`src/ft/ftcommon.h`, ≈l.450–720).
Per-character persistent variables: `passive_vars` union (e.g. Mario tornado-used flag, `ftmanager.c` ≈l.583).
Per-character constants: `FTAttributes` (`fttypes.h:870`), loaded from `<Char>Main` reloc files.

Note: `motion_vars.flags` are **not** cleared on status change by the core; each status's setter clears
what it uses (e.g. `ftcommonattack1.c` ≈l.139). (H)

---

## C. Action states

### C.1 Identification (H)
- `status_id` is an integer in one global space (`src/ft/ftdef.h` `FTCommonStatus`, ≈l.493–720):
  - `0..` "Null" states (DeadDown, DeadLeftRight, DeadUpStar, DeadUpFall, Sleep, Entry) → `dFTCommonNullStatusDescs`.
  - `nFTCommonStatusActionStart..` common actionable/reaction states → `dFTCommonActionStatusDescs`
    (Wait, Walk, Dash, Run, jumps, Attack*, Damage*, Guard*, Cliff*, Catch/Capture/Thrown*, item states…).
  - `>= nFTCommonStatusSpecialStart` → per-character table `dFTMainSpecialStatusDescs[fkind]` (`ftmain.c:~80`).
  - `0x10000`/`0x1000F` opening/demo states, `0x20000` chardata offset (`ftdef.h:19–21`).
- Named ranges are used for semantics: `DamageStart..DamageEnd`, `GuardStart..End`, `ItemSwingStart..End`, etc.

### C.2 What a state carries (H) — `FTStatusDesc` (`fttypes.h:504`)
- `mflags`: motion id (index into the character's motion table → animation file + script offset + anim flags) and a
  **motion attack id** (for staling).
- `sflags`: stat flags (attack id for 1P bonus stats, is_smash, ga, is_projectile).
- Four callbacks: `proc_update`, `proc_interrupt`, `proc_physics`, `proc_map`.
- `FTMotionDesc` (`fttypes.h:67`): `anim_file_id`, script `offset` (0x80000000 = none), `FTAnimDesc` bitfield
  (use TransN root motion, use X/Y-rot helper joints, 24 per-joint "hidden part" bits, submotion script,
  AnimJoint vs figatree, translate-scale, shield-pose, anim-locks).

### C.3 Transitions & cancel windows (H/M)
- Transitions are imperative: `proc_interrupt` calls an ordered list of `*CheckInterrupt*` predicates; the
  first that returns TRUE has already changed state (e.g. landing: `ftcommonlanding.c` macro lists
  specials → grab → smashes → tilts → jab → shield → taunt → jump → dash → drop-through → pipe).
- End of animation: `ftanimend.c:ftAnimEndCheckSetStatus` tests `gobj->anim_frame <= 0` (see E).
- "IASA"-like windows are **script flags**: scripts set `flag0..flag3`, code reads them (e.g. jab follow-up
  window `ftcommonattack1.c` flag1; aerial landing-lag window flag1 in `ftcommonattackair.c:ftCommonAttackAirProcMap`).
- **Z-cancel** (64's L-cancel): landing during an aerial with flag1 set normally goes to the move's
  LandingAir state, but if Z was pressed within the last 10 ticks (`tics_since_last_z <= 10`,
  `FTCOMMON_ATTACKAIR_SMOOTHLANDING_TICS_MAX`) it becomes a normal landing. Landing with `vel_y > −20` skips landing lag
  entirely (goes to Wait). (H)
- Landing lag: Light landing anim speed 1.0; after fast-fall (`is_fastfall && vel_y <= −tvel_fast`) "heavy" landing at
  anim speed 0.5. Landing is interruptible after anim frame 4 (`FTCOMMON_LANDING_INTERRUPT_BEGIN`). (H)
- No general action buffer (see L).

### C.4 What happens on a state change — `ftmain.c:ftMainSetStatus` (≈l.4365) (H)
Governed by a `FTSTATUS_PRESERVE_*` bitmask (`ftdef.h:39–54`): Hit, ColAnim, Effect, FastFall, HitStatus,
ModelPart, SlopeContour, TexturePart, PlayerTag, ThrowPointer, ShuffleTime, LoopSFX, DamagePlayer,
AfterImage, Rumble. Unless preserved:
- clears all hitboxes, throw pointer, whole-body/per-part hit statuses, hurtbox overrides, model/texture
  part swaps, unlocked colour anims, attached effects, fast-fall, loop SFX, afterimage.
- Always: reflect/absorb/shield off, hitstun flag off, `damage_mul = 1`, `knockback_resist_status = 0`,
  `damage_knockback_stack = 0`, catch flags off, ledge-hold off, `ignore_line_id = -1`, z velocity 0,
  TopN rotation reset to facing, `status_total_tics = 0`.
- Staling bookkeeping: if the new state's motion attack id differs from the current one (or is None) a
  new global **motion_count** instance number is allocated (`ftParamSetMotionID`).
- Loads animation (per-state file into a per-fighter heap buffer), resets joints to bind pose, re-parents
  TransN if root motion is used, sets anim speed.
- Script slot 0 starts; if `frame_begin != 0` scripts are **fast-forwarded** (only structural events run,
  see D.3); otherwise all events at frame 0 run immediately.
- Installs the four table callbacks, sets `proc_slope`, NULLs every other hook.

---

## D. Move / event scripts ("motion scripts")

### D.1 Format (H)
- Stream of 32-bit words; opcode in the top 6 bits (`GC_FIELDSET(op, 26, 6)`), operands bit-packed in the
  rest; multi-word commands follow. Macros: `src/ft/ftdef.h` ≈l.120–260; enum `FTMotionEvent` ≈l.929.
- Scripts live in `<Char>MainMotion` / `SubMotion` reloc files; motion table gives an offset.
- Interpreter: `ftmain.c:ftMainParseMotionEvent` (≈l.152).

### D.2 Timing semantics (H) — `ftMainUpdateMotionEventsAll` (≈l.697)
- Each script has `script_wait` (float). Every animation step: `script_wait -= anim_speed`; then execute
  events while `script_wait <= 0`.
- **SyncWait n**: `script_wait += n` (relative, in animation frames; scales with anim speed).
- **AsyncWait n**: `script_wait = n − anim_frame` (wait until absolute animation frame n).
- On status entry `script_wait = anim_speed − frame_begin`, so frame-0 events fire the same tick.
- **PauseScript**: `script_wait = F32_MAX`; the script resumes only when `anim_frame < anim_speed`, i.e.
  when the animation loops back to its start.
- Frame speed: timing is in *animation frames*, so changing `anim_speed` stretches script timing (H).

### D.3 Threads and execution phases (H)
- `motion_scripts[2][2]`: two **threads** (index 1 = "parallel" thread, started by `SetParallelScript`, only if
  free), each held in two copies:
  - copy `[0]` runs in pass 5 with the animation; **effect events are skipped** there while
    `is_events_forward` is set.
  - copy `[1]` is a snapshot run again at the end of PhysicsMap (`ftMainUpdateMotionEventsForwardEffect`) which
    only executes flow control (End/Wait/Loop/Subroutine/Return/Goto/Pause/SetDamageThrown) and **Effect** events.
  - Net effect: gameplay events happen before physics; visual effects are emitted after movement.
- Fast-forward mode (`ftMainUpdateMotionEventsForward`, used when entering a state mid-animation): skips
  hitboxes, sounds, flags 0–2, jump counters, colour anims, rumble, afterimage; still runs flow control,
  hurtbox/hit-status/model/texture/throw/parallel/slope/hide-item and Flag3 events.
- Demo-mode fighters skip hitbox creation/damage edits and rumble.
- Flow-control stack: `p_goto[]` + `script_id` stack pointer; LoopBegin pushes 2 slots (return address + count).

### D.4 Complete opcode list (`FTMotionEvent`, values 0–51) (H)

| # | Name | Words | Meaning |
|---|---|---|---|
| **Flow control** ||||
| 0 | End | 1 | Terminate this script thread. |
| 1 | SyncWait n | 1 | Wait n animation frames (relative). |
| 2 | AsyncWait n | 1 | Wait until animation frame n (absolute). |
| 32 | LoopBegin n | 1 | Push loop start + count n. |
| 33 | LoopEnd | 1 | Decrement count; jump back if non-zero, else pop. |
| 34 | Subroutine addr | 2 | Push return address, jump to addr. |
| 35 | Return | 1 | Pop and jump to return address. |
| 36 | Goto addr | 2 | Unconditional jump. |
| 37 | PauseScript | 1 | Suspend until the animation loops. |
| 46 | SetParallelScript addr | 2 | Start thread 1 at addr (if thread 1 idle). |
| 13 | SetDamageThrown table | 2 | If holding a thrown fighter: call the per-(script_id, victim fkind) subroutine from table, else skip. Used for character-specific throw victim behaviour. |
| **Hitboxes** ||||
| 3 | MakeAttackColl | 5 | Create/overwrite hitbox slot (id 0–3, group, joint, damage, can_rebound, element, diameter→radius = size/2, offset xyz, angle, KB scale, KB weight (fixed KB), hit-air/hit-ground bits, shield damage, SFX level/kind, KB base). Damage is **staled at creation**. New group → fresh hit records (copied from another active hitbox of same group if any). |
| 4 | MakeAttackCollScaled | 5 | Same, but offset divided by model `size` (offset stays constant regardless of model scale). |
| 5 | ClearAttackCollID id | 1 | Disable one hitbox. |
| 6 | ClearAttackCollAll | 1 | Disable all hitboxes. |
| 7 | SetAttackCollOffset | 2 | Move a hitbox's joint-local offset. |
| 8 | SetAttackCollDamage | 1 | Change damage (re-staled). |
| 9 | SetAttackCollSize | 1 | Change radius. |
| 10 | SetAttackCollSoundLevel | 1 | Change hit SFX level. |
| 11 | RefreshAttackCollID id | 1 | Clear hit records of a hitbox (allow rehit). |
| **Grab/throw** ||||
| 12 | SetThrow desc | 2 | Point `throw_desc` at a throw descriptor (damage, angle, KB params, element, thrown status). |
| **Body state / hurtboxes** ||||
| 27 | SetHitStatusPartAll s | 1 | Set every hurtbox's status (Normal/Invincible/Intangible). |
| 28 | SetHitStatusPartID j,s | 1 | Set one joint's hurtbox status. |
| 29 | SetHitStatusAll s | 1 | Set whole-body hit status. |
| 30 | ResetDamageCollPartAll | 1 | Restore hurtbox shapes from attributes. |
| 31 | SetDamageCollPartID | 4 | Override one hurtbox's offset and size. |
| **Movement / physics** ||||
| 25 | SetAirJumpAdd | 1 | Become airborne, zero z, `jumps_used++`. |
| 26 | SetAirJumpMax | 1 | Become airborne, zero z, `jumps_used = jumps_max`. |
| 47 | SetSlopeContour flags | 1 | Enable foot/body slope contouring. |
| **Script→code flags** ||||
| 21–24 | SetFlag0..3 v | 1 | Write `motion_vars.flags.flagN` (state code interprets). |
| **Audio** ||||
| 14 | PlayFGM id | 1 | One-shot SFX. |
| 15 | PlayLoopSFXStoreInfo id | 1 | Start looping SFX (stopped on state change unless preserved). |
| 16 | StopLoopSFX | 1 | Stop looping SFX. |
| 17 | PlayVoiceStoreInfo id | 1 | Voice clip (only if character has voices). |
| 18 | PlayLoopVoiceStoreInfo id | 1 | Voice that is cut on action change. |
| 19 | PlayFGMStoreInfo id | 1 | SFX whose handle is kept (cut when hit lands). |
| 20 | PlaySmashVoice | 1 | Random one of 3 smash voices (**consumes global RNG**). |
| **Visual** ||||
| 38 | Effect | 4 | Spawn particle effect at joint + offset with random scatter xyz (**consumes RNG**). |
| 39 | EffectItemHold | 4 | Same, with offset scaled for held item. |
| 40 | SetModelPartID j,m | 1 | Swap a joint's mesh variant (e.g. hand shapes). |
| 41 | ResetModelPartAll | 1 | Restore meshes. |
| 42 | HideModelPartAll | 1 | Hide swappable meshes. |
| 43 | SetTexturePartID | 1 | Swap texture frame (faces/eyes). |
| 44 | SetColAnim id,len | 1 | Start a colour-overlay script. |
| 45 | ResetColAnim | 1 | Stop colour overlay. |
| 48 | HideItem v | 1 | Show/hide held item. |
| 51 | SetAfterImage | 1 | Sword-trail sampling mode. |
| **Controller** ||||
| 49 | MakeRumble | 1 | Start rumble pattern. |
| 50 | StopRumble | 1 | Stop rumble pattern. |

Colour-animation (`GMColScript`) scripts are a second, independent tick-based script system per fighter
(`ftmain.c:ftMainUpdateColAnim`) that can also spawn effects; out of scope for rules.

---

## E. Animation

- **Format (H)**: "figatree" = per-joint streams of 16-bit AObjEvent16 commands (`src/ft/ftanim.c:ftAnimParseDObjFigatree`).
  Commands set targets for up to 10 tracks (rot xyz, trans xyz, scale xyz, TraI) selected by a flag mask,
  with an optional duration payload: SetVal (linear), SetValRate / SetVal0Rate (cubic Hermite with slopes),
  SetValAfter (step), SetTargetRate, Block (wait), Loop (jump back), SetTranslateInterp (path spline), SetFlags, End.
  Fixed-point decode (`ftAnimGetTargetValue`): rotation ×1/512 (rad), translation ×1/4, scale ×1/4096;
  rates: rot ×1/512, trans ×1/32, scale ×1/8192; TraI ×1/16384.
  Some motions use the general 32-bit AnimJoint format instead (`is_anim_joint` flag) (H).
- **Interpolation (H)**: per-track AObj with kind Linear (`base + t·rate`), Cubic (`gcGetInterpValueCubic`, Hermite with
  start/end rates), Step (`objanim.c` ≈l.676).
- **Clock (H)**: `anim_wait -= anim_speed; anim_frame += anim_speed` per step; keys are consumed while
  `anim_wait <= 0`. `anim_speed` set per status (`gcSetAnimSpeed`), e.g. heavy landing 0.5.
- **End detection (H)**: the End command sets `anim_frame = leftover anim_wait (<= 0)`; so
  `gobj->anim_frame <= 0` is the universal "animation finished" test (`ftanimend.c`). Loop resets `anim_frame`.
  Positive-frame checks (e.g. "`anim_frame <= 3`") therefore mean "first 3 frames".
- **Root motion (H)**: when `is_use_transn_joint` is set, the TransN joint is detached from the visible
  chain (`ftMainSetStatus` re-parents it as a sibling) and its per-frame delta becomes velocity:
  - ground: `vel_ground.x = (TransN.z − prev.z)·scale.z`, `vel_ground.z = (TransN.x − prev.x)·(−lr)·scale.x`,
    sign-flipped if the model is rotated opposite to `lr` (`ftphysics.c:ftPhysicsApplyGroundVelTransN`);
  - air: delta in the TransN local (z,y) plane rotated by TransN `rotate.z` (`ftPhysicsGetAirVelTransN`) (used by Ness/Yoshi double jump).
  `anim_vel` stores last frame's TransN translation (`ftMainPlayAnim`).
- **Anim locks / translate scales**: per-character masks of joints not driven by animation; per-joint
  translation scaling for size variants (Giant DK/Kirby hats) (`ftparam.c:ftParamUpdateAnimKeys`).
- **Hurt/hit boxes follow bones (H)**: hurtboxes are defined in joint space; hitboxes have a joint + local
  offset; both are transformed by the current joint matrices each tick (see H). Shield sphere follows YRotN.
- **Environment box does NOT follow animation (H)**: the ECB is a fixed per-character diamond (G).

---

## F. Physics & movement

### F.1 Per-character movement attributes (`FTAttributes`, `fttypes.h:870`) (H)
`size`, walk anim lengths (slow/mid/fast), `walk_speed_mul`, `traction`, `dash_speed`, `dash_decel`,
`run_speed`, `kneebend_anim_length` (jumpsquat), `jump_vel_x`, `jump_height_mul`, `jump_height_base`,
`jumpaerial_vel_x`, `jumpaerial_height`, `air_accel`, `air_speed_max_x`, `air_friction`, `gravity`,
`tvel_base`, `tvel_fast`, `jumps_max`, `weight` (a knockback *multiplier*), `dash_to_run`,
`jostle_width/x`, ECB `map_coll`, `cliffcatch_coll`, `hit_detect_range`, `shield_size`, `shield_break_vel_y`.

Sample values (from `src/relocData/*Main.c`):

| Char | weight | gravity | tvel | tvel_fast | traction | jumpsquat |
|---|---|---|---|---|---|---|
| Mario | 1.0 | 2.4 | 44 | 70 | 1.5 | 3 |
| Fox | 1.0 | 4.0 | 60 | 96 | 2.0 | 3 |
| DK | 0.84 | 3.0 | 56 | 89 | 1.7 | 6 |
| Samus | 0.92 | 1.9 | 42 | 67 | 2.0 | 3 |
| Luigi | 1.0 | 2.1 | 42 | 67.5 | 0.7 | 3 |
| Link | 0.96 | 3.2 | 64 | 102 | 2.0 | 7 |
| Kirby | 1.19 | 2.4 | 48 | 76 | 1.4 | 3 |
| Jigglypuff | 1.3 | 2.0 | 38 | 60.5 | 1.1 | 6 |
| Falcon | 0.96 | 3.4 | 60 | 100 | 1.8 | 4 |
| Ness | 1.1 | 2.7 | 55 | 88.25 | 2.0 | 3 |
| Pikachu | 1.16 | 3.0 | 52 | 83 | 2.0 | 3 |
| Yoshi | 0.93 | 2.7 | 55 | 88 | 1.6 | 5 |

### F.2 Integration order (H) — `ftMainProcPhysicsMap`
`proc_physics` (updates `vel_air` / `vel_ground`) → knockback decay → `pos += vel_air + vel_damage_air` →
`proc_lagupdate` → moving-platform velocity → collision. Explicit Euler, one step per tick; collision
is sub-stepped (G.4).

### F.3 Ground movement (H) — `src/ft/ftphysics.c`
- Ground velocity is a scalar along the floor (`vel_ground.x`, in facing space) converted every tick:
  `vel_air.x = lr·floor_normal.y·vel_ground.x + vel_jostle_x`, `vel_air.y = lr·(−floor_normal.x)·vel_ground.x`
  (`ftPhysicsSetGroundVelTransferAir`). Depth `z` is clamped to ±60 and jostle pushes toward z=0.
- Friction: `ftPhysicsSetGroundVelFriction(f)`: move `vel_ground.x` toward 0 by f, clamp at 0.
  Standard friction `f = dMPCollisionMaterialFrictions[floor_material] · traction`
  (`mpcollision.c:13`: material 0 → 4.0, 1 → 3.0, 2 → 3.0, 3 → 1.0 (ice-like), 4/5 → 2.0, others 4.0).
- Walk (`ftcommonwalk.c`): state chosen by |stick x|: ≥62 fast, ≥26 middle, else slow;
  `target = |stick_x|·walk_speed_mul`; if `vel < target` snap to target (instant acceleration), else
  decelerate by `traction` down to target (`ftPhysicsSetGroundVelAbsStickRange`).
- Dash (`ftcommondash.c`): initiated by |x| ≥ 56 with the stick crossed ±20 less than 3 ticks ago;
  `vel = dash_speed`; from anim frame 7 decelerate by `dash_decel` per tick; after `dash_to_run` frames,
  x·lr ≥ 50 → Run.
- Run: `vel = run_speed` constant. RunBrake: friction `traction·1.25`. Turn/TurnRun negate `vel_ground`.
- Jostle (`ftMainProcUpdateInterrupt`): two grounded fighters on the same floor line whose
  `|Δx (with jostle_x offsets)| < w1 + w2` push at ±6.75 u/tick in x and ±3 in z.

### F.4 Air movement (H) — `ftphysics.c`
- Gravity: `vel_y −= gravity; if (vel_y < −tvel_base) vel_y = −tvel_base` (`ftPhysicsApplyGravityClampTVel`).
- Fast-fall trigger (`ftPhysicsCheckSetFastFall`): `!is_fastfall && vel_y < 0 && stick_y ≤ −53 && tap_stick_y < 4`.
  While fast-falling, **every tick** `vel_y = −tvel_fast` (instant, no acceleration) (`ftPhysicsApplyFastFall`).
- Horizontal drift (`ftPhysicsApplyAirVelDrift`), in this order each tick:
  1. If `|vx| > air_speed_max_x`: `vx −= sign(vx)·1.0`, not overshooting below the max; **skip** steps 2–3.
  2. Else if `|stick_x| ≥ 8`: `vx += stick_x·air_accel`, clamp to ±air_speed_max_x.
  3. Then air friction always: move vx toward 0 by `air_friction` (clamp at 0).
  Quirk: friction applies even while holding the stick, so the steady-state max is
  `air_speed_max_x − air_friction` and effective accel is `80·air_accel − air_friction` (Mario: 30−0.2; 2.0−0.2).
- `ftPhysicsApplyAirVelFriction` (used in hitstun): gravity + step 1 + friction, no stick drift.
- After hitstun ends in a damage state, drift and fast-fall become available (`ftCommonDamageCommonProcPhysics`).

### F.5 Jumps (H)
- Jumpsquat (`ftcommonkneebend.c`): lasts `kneebend_anim_length` animation frames. Input sources:
  stick (y ≥ 53 with `tap_stick_y ≤ 3`) or any C button. During squat, the **maximum stick y seen** is kept
  as `jump_force`.
- Short hop: button jump where the C button was released within the first 3 squat frames
  (`FTCOMMON_KNEEBEND_SHORTHOP_FRAMES`).
- Ground jump velocity (`ftcommonjump.c:ftCommonJumpSetStatus`):
  - stick: `vy_in = max(jump_force, 53)`, `vx_in = stick_x`;
  - button (`ftCommonJumpGetJumpForceButton`): `k = sqrt(1 − (|stick_x|/80)²)`;
    full: `vy_in = 17·k + 63`, short: `vy_in = 9·k + 36`; if `vx²+vy² > 80²` then `vy_in = sqrt(80² − vx²)`;
    floor at 63 (full) / 36 (short); cap 77; then truncated to s32 (both components).
  - `vel_air.y = vy_in·jump_height_mul + jump_height_base`; `vel_air.x = vx_in·jump_vel_x`.
  - So **analog jump height**: stick-jump height depends on how far up the stick is (53..80).
- Aerial jump (`ftcommonjumpaerial.c:ftCommonJumpAerialSetStatus`): `vel_y = (80·jump_height_mul + jump_height_base)·jumpaerial_height`
  (stick height ignored, fixed 80), `vel_x = stick_x·jumpaerial_vel_x`. Kirby/Jigglypuff multi-jumps use per-jump
  velocity tables × (stick_y/80); Ness/Yoshi double jumps are root-motion driven (TransN). Yoshi double jump has
  knockback armor 140 (US) / 110 (JP).

### F.6 Knockback velocity decay (H) — `ftMainProcPhysicsMap`
- Air: `θ = atan2(vy, vx)`; `vx −= 1.7·cos θ`, `vy −= 1.7·sin θ`; if either component changed sign, zero both.
  (Constant 1.7 u/tick² deceleration along the launch vector, independent of weight/gravity.) Also zeroes `vel_damage_ground`.
- Ground: if `vel_damage_ground == 0` take `vel_damage_air.x`; move toward 0 by
  `material_friction·traction·0.25`; reproject along floor: `vel_damage_air = (n.y·v, −n.x·v)`.
- On landing with knockback (`ftparam.c:ftParamVelDamageTransferGround`): ground knockback velocity = `vel_damage_air.x`
  clamped to ±250.
- Self velocity and gravity continue independently (knockback does not suppress gravity).

---

## G. Environment collision

### G.1 Body shape (H)
- **Fixed diamond ECB per character**: `MPObjectColl {top, center, bottom, width}` from attributes
  (Mario: top 320, center 190, bottom 0, width 150), copied into `coll_data.map_coll` at spawn
  (`ftmanager.c:849`). It does **not** follow animation or bones.
- Ledge-grab box: `cliffcatch_coll` (x, y offset; Mario 400, 360) — a segment test from previous to current
  position offset by this vector must hit a floor line with the CLIFF flag, facing the ledge, within 800 u
  of the edge (`mpprocess.c:mpProcessCheckTestLCliffCollision` ≈l.1031).

### G.2 Stage geometry (H) — `src/mp/mptypes.h`, `mpdef.h`
- Vertices (s16 x,y) with a 16-bit flag word: high byte = surface flags (`PASS` = drop-through,
  `CLIFF` = grabbable edge), low byte = **material** (common, 3 = low-friction, damaging fire/spikes floors,
  pipes, detect).
- Lines are grouped by kind: floor, ceiling, right wall, left wall, with prev/next edge links.
- Groups ("yakumono") can be bound to animated DObjs → moving platforms. Each tick
  `mpCollisionAdvanceUpdateTic` updates them; riders get the line's velocity added (`mpCollisionGetSpeedLineID`),
  only on the first collision sub-step.
- Stage bounds: `map_bound_*` (weapons die outside), blast zones, `alt_warning` altitude beep.

### G.3 Ground/air rules (H)
- Grounded moves call e.g. `mpCommonProcFighterOnEdge` (stop at edge), `...OnCliffEdge` (teeter:
  `ftCommonOttottoSetStatus`), `...OnFloor` → fall when floor lost. Edge stop snaps position onto the
  edge vertex (`mpcommon.c:mpCommonCheckSetFighterCliffEdge`; comment notes this snap causes the "Dream Land
  teleport").
- Teeter condition: facing away from the edge and stick not pushed ≥60 over it; the game checks that
  the ECB wouldn't intersect a wall at the edge.
- Airborne: landing via `mpCommonCheckFighterLanding`; drop-through: platforms with PASS flag ignored while
  `ignore_line_id` is set (stick y ≤ −53 with tap < 4 for Pass; −44 in FallSpecial).
- Ledge regrab lockout `cliffcatch_wait = 30` ticks after leaving/being hit on ledge. Ledge hang time
  1080 ticks below 100%, 480 at ≥100% (`ftcommoncliffcatchwait.c`), after which the fighter drops. Ledge
  actions have slow variants at ≥100% (`FTCOMMON_CLIFF_DAMAGE_HIGH`).

### G.4 Sub-stepping (H) — `mpprocess.c:mpProcessUpdateMain` (≈l.399)
If `|Δx|` or `|Δy|` this tick > 250, the move is split into `floor(maxΔ/250)+1` equal steps and
collision runs per step (max ≈ 11 at the 2500 knockback cap). Wall tests, floor tests and edge
adjustments are run per step via a callback (`mpCommonRunFighterAllCollisions`).

### G.5 Slopes (M)
Floor angle/normal stored in `coll_data.floor_angle` and used for velocity projection (F.3). `proc_slope`
(`mpCommonUpdateFighterSlopeContour`) tilts feet / body visually when a script enables slope contour.

---

## H. Hitboxes / hurtboxes

### H.1 Hitboxes ("attack colls") (H)
- 4 per fighter (`attack_colls[4]`), weapons 2 positions (`WEAPON_ATKCOLL_NUM_MAX`).
- Shape: **sphere** of radius = script size/2, attached to a joint + local offset, transformed to world
  (`gmcollision.c:gmCollisionGetFighterPartsWorldPosition`).
- Temporal interpolation: state machine per hitbox (`ftMainProcPhysicsMap`):
  New (just created) → compute position, state = **Transfer** (tested as a point/sphere this tick) →
  next tick **Interpolate**: `pos_prev = old pos_curr`, tested as a **swept sphere (capsule)** from
  prev to curr.
- Attributes: damage (int, staled), angle (0–360, 361 = Sakurai), KB scale, KB base, KB weight (fixed KB),
  element (normal, fire, electric, slash, coin, freezing, sleep), shield damage (additive), can_rebound,
  hit-air / hit-ground filters, SFX kind/level, group id.
- **Once-per-target**: each hitbox has 4 victim records (`GMATTACKREC_NUM_MAX`); a victim already
  recorded as hurt/shielded/clanked is skipped. Hitboxes with the same **group id** share records (copied
  on creation). If all 4 slots are full, slot 0 is overwritten (`ftMainSetHitInteractStats`) — with 5+
  victims a hitbox can rehit (see O).
- Refresh: script `RefreshAttackCollID`; weapons can be multi-hit with rehit timer 16 ticks
  (`WEAPON_REHIT_TIME_DEFAULT`).
- Coarse culling: each victim has `hit_detect_range` (box above/below/sides) tested first
  (`gmCollisionCheckAttackInFighterRange`).

### H.2 Hurtboxes ("damage colls") (H)
- Up to 11 per fighter (`damage_colls[11]`), from `attr->damage_coll_descs`. Each is an **axis-aligned box in
  its joint's local space** (offset + half-size), with `placement` (low/mid/high → which flinch animation),
  `is_grabbable`, and own hit status.
- Test (`gmCollisionTestRectangle`): hitbox segment endpoints transformed into joint space; box expanded by
  hitbox radius/joint scale; segment clipped against the box (Cohen–Sutherland style). So the capsule is
  approximated as a segment vs an inflated box (corners are square, not rounded).
- Scripts can override a hurtbox's offset/size or hit status per joint.

### H.3 Hit statuses (H) — `gmdef.h:GMHitStatus`
None (hurtbox disabled), Normal, Invincible (hit connects — hitlag/effects, records set — but no damage),
Intangible (not tested at all). Four layers: whole-body `hitstatus`, timed `special_hitstatus`
(`invincible_tics`/`intangible_tics`), Starman `star_hitstatus`, per-hurtbox status. Damage requires all
Normal; hurt tests are skipped if any whole-body layer is Intangible.

### H.4 Priority / clank / trade (H) — `ftmain.c:ftMainUpdateAttackStatFighter`, `ftMainSetHitRebound`
- Fighter-vs-fighter hitbox clashes are only tested when **both fighters are grounded** (aerial hitboxes
  never clank with fighters) (`ftMainSearchHitFighter` ≈l.3065).
- 10-damage rule: A is "stopped" if `A.damage − 10 < B.damage`; symmetric, so within 9 both stop.
  A stopped hitbox records the other hitbox's group (no longer hits that fighter) and the owner may rebound:
  `attack_shield_push = max damage`; if `can_rebound` and grounded:
  `attack_rebound = shield_push·1.62 + 4` (US; 1.75 JP) → `ReboundWait` status.
- Trades: independent — both hits are logged in pass 1 and both resolved in pass 0.
- Vs weapons/items: same 10-damage rule, no grounded requirement (weapon-vs-fighter). Weapon vs weapon also clash.
- Resolution priority for a projectile hitting a fighter (`ftMainSearchHitWeapon`): reflect → absorb →
  shield → hurtbox. For fighter hitboxes: shield → hurtbox (a shield hit marks the record so the hurtbox
  test is skipped).

### H.5 Grab boxes (H)
Grabs use ordinary hitboxes while the grabber is in a catch state (`is_catchstatus`). Pass 2 tests them
against victims' **grabbable** hurtboxes that aren't Invincible/Intangible, skipping ghosts, Master Hand,
teammates (without team attack) and victims whose `capture_immune_mask` matches the grab kind. The
closest by |Δx| wins (`ftMainUpdateCatchStatFighter`).

### H.6 Reflect / absorb / shields (H)
- `special_coll` shape per move; reflect: projectile ownership, team, player, handicap switch to reflector,
  damage `= damage·1.8 + 0.99` (US; 1.5 JP), capped 100 (`wpprocess.c:wpProcessProcHitCollisions`).
  If projectile damage > reflector's `damage_resist` threshold, the reflector breaks (`ShieldBreakFlyReflector`).
- Absorb (Ness PSI Magnet): heals `(s32)(damage·2.0)` %.
- Shield: sphere radius 30 at the YRotN joint scaled by `((0.65·health/55) + 0.35)·shield_size/30`
  (Yoshi: constant size) (`ftcommonguard1.c:ftCommonGuardUpdateShieldCollision`). Body hurtboxes of limbs
  are set intangible while shielding (`ftcommonguard1.c` ≈l.53).

---

## I. Damage, knockback, hit reactions

### I.1 Damage (H)
- Staling (`ftparam.c:ftParamGetStaledDamage`): `if (s != 1) damage = (s32)(damage·s + 0.999)`.
- Captured victim (`ftParamGetCapturedDamage`): if grabbed, `d = (s32)(d·0.5 + 0.999)`; always
  `d = (s32)(d·damage_mul + 0.999)` (`damage_mul` 1.0 except e.g. Yoshi egg 0.5).
- HP armor (`ftMainCheckGetUpdateDamage`): `damage_resist −= d`; when it drops ≤0 the armor breaks and the
  overflow is taken as damage.
- Multiple hits in one tick: `damage_queue` = sum; `damage_lag` = max single hit (for hitlag).
- Applied in pass 0 (`ftParamUpdateDamage`): `percent += damage_queue`, cap 999. Held item may drop:
  `damage > rand(60)` or (shooting item empty and 50%).

### I.2 Knockback (H) — `ftparam.c:ftParamGetCommonKnockback` (≈l.1451)
All float (f32), in this exact order:
```
if (kb_weight != 0)    // "set/fixed" knockback
    kb = (((1 + 10·kbw·0.05)·weight·1.4 + 18)·(kbs·0.01) + kbb)
         · (damage_ratio·0.01) · HC[atk−1][0]
    kb = kb · HC[def−1][1]
else
    p  = (f32)(percent + damage_queue)            // victim % before this tick + all damage this tick
    kb = ((((p·0.1) + (p·hit_damage·0.05))·weight·1.4 + 18)·(kbs·0.01) + kbb)
         · (damage_ratio·0.01) · HC[atk−1][0]
    kb = kb · HC[def−1][1]
if (kb >= 2500) kb = 2500
```
- `weight` is a per-character multiplier (higher = lighter; Jigglypuff 1.3, DK 0.84).
- `damage_ratio` = VS-mode damage % setting; `HC` = handicap table (`ftcommondata.c:dFTCommonDataHandicapTable`),
  column 0 = attacker's output, column 1 = defender's intake; handicap 9 = neutral (1.0/1.0) in stock-handicap mode.
  Stage hazards use handicap 9; Barrel Cannon uses a copy without the damage-ratio factor
  (`ftParamGetGroundHazardKnockback`).
- Throws: same function with `percent = victim percent` and `recent = hit = throw damage` (unstaled) (`ftcommonthrown2.c` ≈l.143).
- Backup-data error flag `RANDOMKNOCKBACK` replaces kb with `rand()·200` (debug/robustness path, see O).
- Strongest hit wins: among all hits this tick the one with the largest kb supplies angle, element,
  direction and hurtbox placement (`ftMainProcessHitCollisionStatsMain`).
- Modifiers in pass 0 (`ftMainProcParams`), in order:
  1. crouching (Squat/SquatWait): `kb ·= 2/3` (**crouch cancel**);
  2. armor: `kb −= max(knockback_resist_status, knockback_resist_passive)`, floor 0
     (Metal Mario 30, Giant DK 48 passive; Yoshi double jump 140 US).

### I.3 Launch angle (H) — `ftcommondamage.c:ftCommonDamageGetKnockbackAngle`
- Normal: degrees → radians.
- 361 (Sakurai): airborne victim → 43°; grounded: kb < 32 → 0°, else
  `1° + ((kb − 32)/0.099998474)·42.5°` clamped to 42.5° (effectively a step to 42.5° just above kb 32.1).
- Weapons/items with angle 362 ("bumper"): angle = atan of (victim center − attacker) (`ftMainGetBumperDamageAngle`).
- Direction: attacker x < victim x → sent right. For projectiles/items moving faster than 5 u/tick, direction is
  the projectile's travel direction.
- Launch velocity: `vx = −cos(θ)·kb·lr_face`, `vy = sin(θ)·kb` where the victim is turned to face the
  hit (`lr = damage_lr`). Self velocity is zeroed.
- Grounded victim: if the launch vector is within 90° of the floor normal → airborne. Else, if tumble-level
  (below): airborne; if >100° from the normal it **bounces off the floor** with `vy = −vy·0.8`
  (impact-wave + quake effects). Else (weak, into the floor) the victim slides along the floor
  (`vel_damage_ground`).

### I.4 Hitstun & reaction level (H)
- `hitstun = (s32)(kb / 1.875)`, minimum 1 (`ftParamGetHitStun`, `ftCommonDamageInitDamageVars`).
- Level by hitstun (float, before truncation): <12 → light flinch, <24 → medium, <32 → heavy,
  ≥32 → launched ("Fly"/tumble). i.e. **tumble at kb ≥ 60**.
- Ground flinch states chosen by hurtbox placement (Lw/N/Hi); aerial flinch Air1–3.
- Tumble variants: FlyTop if angle in (70°,110°); else FlyRoll with 50% chance when percent ≥ 100
  (**consumes RNG**); else FlyLw/N/Hi.
- Electric element: during hitlag the victim is in DamageE1/E2 and switches to the real reaction when hitlag ends.
- Sleep element → FuraSleep.
- Hitstun decrements in the damage state's `proc_update`; at 0 the state becomes actionable (air: fall
  interrupts; ground: wait interrupts), animation continues. Tumble landing without tech → DownBounce.
- A knockback ≥ 65000 flags a 1-tick invincibility after hitlag (edge case).

### I.5 Hitlag (H) — `ftparam.c:ftParamGetHitLag` (≈l.1511)
```
hitlag = (s32)( (s32)(damage·(1/3) + 5) · mul )      // US: +5 ; JP: +4
if (status_at_frame_start is Squat/SquatWait) hitlag = (s32)(hitlag · 2/3)
```
- `damage` = `damage_lag` (max single hit taken) for victims; `shield_damage` (max hit on shield) for
  shielders; `attack_shield_push` for clanks/shield hits; `attack_damage` (max dealt, after capture halving)
  for attackers.
- `mul` = 1.5 for electric hits, applied to **both** attacker and victim; else 1.0.
- During hitlag: no animation, scripts, `proc_update/interrupt/physics`, no position integration, hitbox
  positions frozen; input taps accumulate; timers in A.3 step 7 still tick.
- Damage-shake duration: `(s32)(hitlag·1.3)` (`ftParamSetDamageShuffle`) (visual).
- Weapons generally have no hitlag (`is_hitlag_weapon` only set for Link's spin attack).
- Knockback stacking during hitlag: a new hit while in hitlag (`is_knockback_paused`) only replaces the
  reaction if `kb ≥ previous_kb + 30`; otherwise only damage/colour flash (`ftCommonDamageUpdateMain`).

### I.6 DI (H)
- **No trajectory DI**: nothing reads the stick to change launch angle.
- **SDI only** (`ftcommondamage.c:ftCommonDamageCommonProcLagUpdate`, installed as `proc_lagupdate` on
  damage): each hitlag tick, if `stick_x² + stick_y² ≥ 53²` and the stick was newly tapped
  (`tap_stick_x < 4 || tap_stick_y < 4`), `pos += stick·2.1` (US; 1.5 JP) per axis (up to 168 u), then
  tap counters are consumed. No ASDI.

### I.7 Knockback decay — see F.6 (1.7 u/tick² along launch direction in air).

### I.8 Techs (H/M)
`FTCOMMON_PASSIVE_BUFFER_TICS_MAX 20`: a tech input (Z, `tics_since_last_z < 20`) before hitting the floor in tumble
triggers Passive (in place) / PassiveStand F/B by stick x ≥ 20 (`ftCommonDamageAirCommonProcMap` →
`ftCommonPassive*CheckInterruptDamage`). Wall hits: `WallDamage` bounce with 15 ticks intangibility
(`ftcommonwalldamage.c`). Missed tech → DownBounce → DownWait (auto-stand after 180 ticks).

### I.9 Staling (H) — `ftparam.c:ftParamGetStale`, `ftParamUpdateStaleQueue`
- Per player ring of 5 `{attack_id, motion_count}`; pushed only when a hit **damages another player's hurtbox**
  (not on shield/whiff/self), and only once per move instance (`motion_count`).
- Lookup walks from the newest entry backwards up to 4 steps; the **first** match with a different
  instance returns `[0.75, 0.82, 0.89, 0.96][i]` by recency; if the newest entry is the *current* instance it is
  skipped (extends the search by one). No match → 1.0.
- So staling is **not cumulative**: only the most recent prior use matters.
- Evaluated when the hitbox is created/damage-edited, not at hit time. Projectiles store a stale factor at spawn.

### I.10 Meteor cancel / crouch cancel / armor
- Meteor cancel: not present in core (no code path found) (M).
- Crouch cancel: kb ×2/3 and hitlag ×2/3 (I.2, I.5) (H).
- Armor: knockback subtraction (status/passive) and damage-HP armor (Kirby Stone: 38% US / 50% JP) (H).
- Grabbed fighter hit: released if the hit's `damage_queue ≥ 6` (`FTCOMMON_DAMAGE_CATCH_RELEASE_THRESHOLD`) or if it has knockback per
  `ftCommonDamageUpdateMain` rules; otherwise they stay held and only flash (H).

---

## J. Other core systems

### J.1 Shields (H) — `ftcommonguard1.c`, `ftcommonguard2.c`, `ftMainProcParams`
- Health: max 55 (s32). While shielding: −1 every 16 ticks (`FTCOMMON_GUARD_DECAY_INT`). Not shielding
  and health < 55: +1 every 10 ticks (`shield_heal_wait`).
- Damage: `shield_damage_total += damage + hitbox.shield_damage` for every hit this tick; applied once in
  pass 0. `≤ 0` → break: health reset to 30, `ShieldBreakFly` (launch vy = `shield_break_vel_y`), then dizzy
  (breakout 400 ticks default, mash reduces, min 90 US).
- Shield stun: `setoff = max_hit_damage·1.62 + 4` ticks (US; 1.75 JP) (`ftCommonGuardSetOffSetStatus`);
  pushback `vel_ground.x = ±setoff·2.0`, decayed by normal friction.
- Release lag 8 ticks (`FTCOMMON_GUARD_RELEASE_LAG`); shield tilt by stick into 8 poses; no powershield/parry.
- Shield grab: throw damage halved (`is_shield_catch`) (`ftcommonthrown2.c`).
- Projectiles that `can_hop` bounce off shields at shallow angles (< 135°) (`wpProcessProcHitCollisions`).

### J.2 Ledges (H/M)
Grab via G.1 box; grab sets `is_cliff_hold`, grounds the fighter at the edge vertex; ledge intangibility is
applied by the CliffCatch/Wait motion scripts' hit-status events (M). Options: climb, attack, roll (escape),
drop (stick ≥ 20), slow variants at ≥100%. Hit off the ledge → 30-tick regrab lockout. Timed drop after
1080/480 ticks. No ledge-occupancy rule (M).

### J.3 Grabs / throws (H)
- Grab = hitbox in catch state (H.5); on success `proc_catch` (grabber) and `proc_capture` (victim) run.
- Capture wait: mash to escape (stick ≥ 40 counts) (`FTCOMMON_CAPTURE_MASH_STICK_RANGE_MIN`).
- Throw: `SetThrow` script points at `FTThrowHitDesc {status_id, damage, angle, kbs, kbw, kbb, element}`;
  release computes knockback (I.2), subtracts armor, staled damage, applies via
  `ftCommonDamageInitDamageVars` with a forced status (thrown). Thrown victim gets character-specific
  animation subroutines via `SetDamageThrown`. Thrown fighters can act as projectiles (their hitboxes
  are cleared when knockback speed < 70) (`ftCommonDamageCommonProcPhysics`).
- Throw direction chosen by stick; F/B based on facing.

### J.4 Items — fighter-core hooks only (H/M)
- `item_gobj` held; pickup ranges `attr->item_pickup` (light/heavy boxes); throw velocity/damage scales
  per character (`itemthrow_vel_scale/damage_scale`).
- Item statuses are common fighter states (LightThrow*, HeavyThrow*, ItemSwing*, ItemShoot*, Hammer*).
- Star: `star_hitstatus`; Hammer: separate state machine + music; Heal: `damage_heal` decrements percent 1/tick.
- Items have their own hit/hurt boxes, hitlag flag, and the same attack record system (`itprocess.c`).
- Fighter damage may drop a held item (I.1).

---

## K. Articles / projectiles / character entities (H)
- Projectiles are **weapons** (`src/wp/`): separate GObjs with `WPStruct` (owner_gobj, player, team,
  handicap, lifetime, `attack_coll` with up to 2 positions and flags `can_reflect/absorb/shield/hop/rehit`,
  stale factor), their own physics (`gravity` + `terminal velocity` clamps the **2D speed magnitude**,
  `wpmain.c:wpMainApplyGravityClampTVel`), map collision, and outcome callbacks:
  `proc_update, proc_map, proc_hit, proc_shield, proc_hop, proc_setoff (clank), proc_reflector, proc_absorb, proc_dead`.
  Returning TRUE destroys the weapon (`wpprocess.c`).
- Weapons have **no hurtboxes**; interactions are hitbox-vs-hitbox (clank), vs fighter hurt/shield/reflect/absorb,
  vs item hurtboxes.
- Spawn from character code (special moves), e.g. Mario fireball, Samus charge shot/bomb, Link boomerang
  (with return-to-owner logic), Pikachu thunder (weapon spawning weapons), Ness PK Thunder (controllable).
- Stage/item-spawned weapons exist (Pokémon, Poké Ball monsters) — `WEAPON_FLAG_PARENT_*` indicates parent class.
- No companion fighters (no Nana), no puppets. Kirby copy ability = Kirby status set + copied data.
  Master Hand is a fighter kind with its own states.

---

## L. Input processing (H) — `ftmain.c:ftMainProcUpdateInterrupt`, `sys/controller.c`
- Raw stick (s8) copied from controller poll; **clamped to ±80**; no deadzone, no rescaling or quantization.
  (A corrupted-backup flag halves stick range.)
- R is remapped to **A+Z** (grab) at latch; Z is shield; C buttons jump; per-fighter Z mask.
- CPU and scripted ("Key") players feed the same `FTPlayerInput` struct.
- Buttons: `tap = newly pressed`, `release = newly released`; during hitlag these **accumulate** (OR),
  and are cleared when hitlag starts (`ftMainProcParams`) — a hitlag-length input buffer.
- Stick timing counters per axis: `tap_stick_x/y` = ticks since the stick crossed ±20 (reset to 1 on the
  crossing tick, capped 254; 254 when within ±19). `hold_stick_*` same. State logic uses thresholds:
  | Action | Condition |
  |---|---|
  | Dash | \|x\| ≥ 56, tap_x < 3 |
  | Walk fast/mid | \|x\| ≥ 62 / ≥ 26 |
  | Run continue | x·lr ≥ 50 |
  | Turn | x·lr ≤ −20 |
  | Stick jump | y ≥ 53, tap_y ≤ 3 (aerial: y ≥ 53) |
  | Fast-fall | y ≤ −53, tap_y < 4 |
  | Drop through / crouch | y ≤ −53, tap_y < 4 |
  | F-smash | \|x\| ≥ 56, tap_x < 3 |
  | Up/Down smash | y ≥ 53 / ≤ −53, tap_y < 4 |
  | Tilts | ≥ 20 |
  | SDI | magnitude ≥ 53 and tap < 4 |
  | Roll | ≥ 56, tap < 4 |
- `tics_since_last_z` drives both the Z-cancel window (≤ 10) and the tech window (< 20,
  `ftcommonpassive.c`); it is forced to "never" when a hit lands (`ftCommonDamageInitDamageVars`), so Z presses
  before the hit don't count.
- Angle helpers (`ftParamGetStickAngleRads`) for tilt/smash angle variants (±7°/±21° etc.).

---

## M. Randomness & determinism (H)
- **One LCG**: `seed = seed·214013 + 2531011` (32-bit), `src/sys/utils.c`. `RandFloat = ((seed>>16)&0xFFFF)/65536`,
  `RandIntRange(n) = (u16)(seed>>16)·n/65536`. The seed pointer can be redirected (only the "How to Play"
  demo does so, `scexplain.c`).
- Gameplay draws: FlyRoll choice (50%), item drop on hit (`rand(60)`), smash voice pick, Thundershock gfx,
  KO effects (1/6), pipe (25%), sleep stock steal target, CPU AI (65 calls in `ftcomputer.c`),
  items/Pokémon/stage hazards, **and visual particles** (`lbparticle.c`, `efmanager.c`, effect scatter in
  `ftParamMakeEffect`).
- Consequence: visual effects and audio choices perturb the gameplay RNG stream. Worse, whether an effect
  event consumes RNG depends on `is_effect_skip`/`is_muted` and on fast-forward mode (skipped events draw
  nothing). A faithful reproduction must emit effects (or at least their RNG draws) in the same order.
- Time-based RNG (`osGetTime`) is used only in menus (random character/stage select).
- Floats: all physics in f32 with explicit `(s32)` truncations noted above; knockback uses `__cosf/__sinf`
  (libultra implementations — bit-exactness requires matching those), `syUtilsArcTan2` custom atan2.
- Global tick order dependencies listed in A.4.

---

## N. Data & mod formats
- Game data are "relocData" files (numbered, relocatable pointer chains), decompiled to C in
  `src/relocData/` (H). Per character:
  - `<Char>Main` — `FTAttributes` (movement, ECB, hurtbox descriptors, parts, sounds), thrown-status table.
  - `<Char>MainMotion` / `SubMotion` — motion scripts (`ftMotionCommand[]` arrays).
  - `FT<Char>Anim<Name>` — one figatree per animation (loaded on demand into a per-fighter heap).
  - `<Char>Model`, `ShieldPose`, `Special1/2` (weapon attributes), sprites.
  - Status tables and state logic are **code**, not data (`src/ft/ftchar/*/*status.h`).
- Stages: `gr` files with `MPGeometryData` (vertices, line groups, yakumono, map objects), bounds, item/hazard setup (H).
- Modding scene (L): Smash Remix (large romhack with its own asm framework), community hitbox/frame-data
  displays, GameShark codes; the decomp itself (C + relocData C) is now the most practical base.

---

## O. Notable quirks / UB-dependent behaviour

Candidates **not** to reproduce by default (bugs/UB):
- **Hit-record overflow**: 5th distinct victim overwrites record 0 → a hitbox can hit a fighter twice (`ftMainSetHitInteractStats`) (H).
- **Reflector staling oversight (US)**: reflected projectile keeps the original owner's attack id → the reflector's
  staling queue receives the *original* move (`ftMainUpdateReflectorStatWeapon` comment) (H).
- **Dream Land teleport**: edge-snap writes the edge vertex position directly (`mpCommonCheckSetFighterCliffEdge`) (H per comment).
- **Backup error flags** (half stick range, random knockback `rand·200`) triggered by corrupted save data (H).
- Shield break reset `(fkind == Yoshi) ? 30 : 30` — dead code (H).
- Shield regen uses float `== 0.0F` on a decremented counter (works since integer-valued) (H).
- Hit log capped at 10 entries per victim per tick; extra hits are dropped silently (`sFTMainHitLogs[10]`) (H).
- Sakurai angle quasi-discontinuity at kb 32 (probably designed as a ramp, divisor 0.1 makes it a step) (M).

Designed/emergent techniques players use (reproduce):
- Z-cancelling (I, C.3), shield dropping via release-lag rules (M), SDI (2.1 u/tap), crouch cancel,
  analog jump heights, instant fast-fall, 10-damage clank rule with no aerial clanks, non-cumulative staling,
  hitlag input accumulation (buffering during hitlag), knockback-stacking rule (+30), jostle push,
  shield pushback, instant-walk acceleration.

---

## P. Takeaways for a shared engine

**Likely common across games (core):**
- Pass-based tick: input/state → physics → map collision → hitbox placement → global detection →
  global resolution → hitlag. Detection-before-resolution symmetry is shared with Melee (L).
- Split velocity channels (self vs knockback, ground-scalar vs air vector) and knockback decay along the launch vector.
- Action state = {animation, event script, update/interrupt/physics/map callbacks}, with a preserve-mask on state change.
- Swept-sphere hitboxes on joints, per-joint hurtboxes, hit groups + per-victim records, element/angle/KB-base/growth/set-KB.
- The knockback formula family (`(p/10 + p·d/20)·W·1.4 + 18)·g/100 + b`), 361 angle, hitstun ∝ kb.

**Distinctive to 64 (must be variation points):**
- Weight as a direct multiplier (not `200/(w+100)`); hitlag `floor(d/3)+5`; hitstun `kb/1.875`; tumble at kb 60;
  decay 1.7; knockback cap 2500; no trajectory DI; SDI 2.1× stick; crouch cancel ×2/3 on both kb and hitlag.
- Staling = most-recent-occurrence lookup in a 5-slot queue, applied at hitbox creation.
- Clank rule "damage−10 <" and ground-only fighter clanks.
- Fixed (non-animated) diamond ECB; hurtboxes as joint-space boxes (not capsules).
- Motion-script timing tied to animation frames (sync/async waits scale with anim speed), two threads,
  and an effect-deferral second pass.
- Air drift where friction is applied after stick acceleration; instant fast-fall; analog stick-jump height;
  C-button short hop window.
- Shield: 55 HP, time decay 1/16, regen 1/10, break → 30.

---

## Summary: three most important cross-game design implications

1. **Make the formula layer fully data/plug-in driven, including rounding.** 64 differs from later games not only in
   constants but in *structure* (weight as multiplier, non-cumulative staling, SDI-only DI, hitlag cast order,
   `+0.999` ceil-ish damage rounding, where armor/crouch-cancel apply). The engine should expose knockback,
   hitstun, hitlag, staling, DI and clank as swappable rule modules with exact integer/float conversion points,
   not parameterised versions of one formula.

2. **Adopt a two-phase (detect-all, then resolve-all) tick with explicit, configurable pass ordering.** 64's
   priority passes make trades symmetric but still leak list-order dependence (clank pairing, jostle, grab
   races, capture-pair physics one pass later). The shared engine should define the pipeline stages explicitly
   and make per-game ordering quirks deliberate policy, so a game module can opt into them.

3. **Treat event scripts, animation time and RNG as one coupled subsystem.** 64 schedules script events in
   animation-frame time (scaling with anim speed), defers effect events to after collision, fast-forwards scripts
   when entering mid-animation, and lets visual effects consume the gameplay RNG. For determinism and replay
   fidelity the engine needs a script VM with pluggable opcode sets and timing modes, and an RNG model where
   cosmetic draws can be either faithfully interleaved (accuracy mode) or split into a separate stream (clean mode).
