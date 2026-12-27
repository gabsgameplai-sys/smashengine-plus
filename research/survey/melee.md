# Survey: Super Smash Bros. Melee (NTSC 1.02, GALE01)

**Source of authority:** the 100%-matching decompilation at `~/decomps/melee`.

**Citations** are `path:function`, with paths relative to `src/` unless stated. Unnamed functions keep their address-derived names (`ftCo_800XXXXX`, `ft_800XXXXX`, `fn_800XXXXX`); the hex suffix is the NTSC 1.02 RAM address.

**Constants.** Almost every tuning constant is a field of the common-data struct `p_ftCommonData` (type `ftCommonData`, `melee/ft/types.h`). That struct is loaded at runtime from **PlCo.dat**, which is not in the repo (`orig/GALE01/` is empty). The decomp therefore gives *formulas and field offsets* but usually not *values*.
- **(dat)** marks a value the decomp itself records in a `@datvalue` annotation (`melee/ft/types.h`).
- **(comm.)** marks a community-known value (ssbwiki / 20XX / UnclePunch) that fits the formula shape but was **not** verified from this repo.

**Confidence:** high unless marked otherwise.

---

## A. Per-frame pipeline

### A.1 Scheduler model (important for any engine port)
- **Phase-major scheduling.** Every game object (`HSD_GObj`) registers callbacks ("procs") at numbered priorities. `sysdolphin/baselib/gobj.c:HSD_GObj_RunProcs` runs **priority 0 for every object, then priority 1 for every object, and so on**, walking a per-priority linked list.
  - A phase therefore completes for all fighters, items and stage objects before the next phase starts.
  - Within one priority, objects run in list order (creation / p_link order). This makes **port order matter** for same-phase interactions, e.g. who reads whose position.
- **Deferred mutation.** Object deletion and priority changes requested during a proc are deferred until that proc returns (`HSD_GObj_DelayedProcInfo`).

### A.2 Fighter procs (`melee/ft/fighter.c:Fighter_Create`)
| Pri | Proc | What happens |
|---|---|---|
| 0 | `Fighter_procHitlag` | Decrement the hitlag timer `dmg.x195c_hitlag_frames` and the secondary freeze `dmg.x1954`. At 0, run `post_hitlag_cb` and clear the in-hitlag flag `x2219_b5` (`Fighter_8006D10C`), which also releases a linked grab partner (`x1A5C`). Apply queued mushroom effects. |
| 1 | `Fighter_procAnim` | `pos_delta = cur − prev`; `prev_pos = cur_pos`. Tick status timers (intangibility `x1990`/`x1994`, metal, bunny hood, poison, etc.). **If not in hitlag:** advance the animation, then run the move script (`ftanim.c:ftAnim_8006EBA4`), then the state's **anim_cb** (end-of-anim transitions). Tick colour-anim scripts (`ftcolanim.c:ftCo_800C0408`). |
| 2 | `Fighter_procCpu` | AI writes a virtual pad (`ftCo_0A01.c:ftCo_800B3900`). |
| 3 | `Fighter_procInput` | Latch pad → stick/trigger/button history, deadzones, "frames since" timers (§L). **If not in hitlag:** run the state's **input_cb** (the interrupt/IASA list). |
| 4 | `Fighter_procUpdate` | **If not in hitlag:** run the state's **phys_cb** (writes self velocity/accel); decay knockback and shield-push velocities; integrate position (§F.5). Then `hitlag_cb` (SDI lives here), moving-platform carry (`mpGetSpeed`), and wind. |
| 6 | `Fighter_procMap` | Tick the ECB bottom lock `ecb_lock`; run the state's **coll_cb** (environment collision + ground/air transitions, ledge grab). |
| 7/8 | `procIK` / `procAccessory` | IK and accessory callbacks. |
| 9 | `Fighter_procCollPos` | Update hurtbox and hitbox world positions from bones (`ftColl_8007AE80`, `ft_8007C224`, `ft_8007C6DC`). |
| 12 | `Fighter_procGrabColl` | Grab-box tests vs fighters and items. On success, run `grab_cb` / `grabbed_cb` immediately. |
| 13 | `Fighter_procAttackColl` | Hitbox tests: hit vs hit (clank), hit vs hurt, hit vs shield, reflect/absorb, vs items (`ftColl_80078C70`, `ftColl_8007925C`, `ftColl_8007BAC0`, ...). Results are **logged**, not applied. |
| 14 | `Fighter_procCollResolve` | Shield regen/decay; **apply** the logged hit: damage, knockback (`ftCo_Damage_CalcKnockback`), reaction state; compute hitlag and enter the freeze. Clear the logs. |
| 16 | `Fighter_procDynamics` | Cloth/hair bone dynamics (`ftCo_8009E0A8`); skipped in hitlag. |
| 18 / 22 | `procCamera` / `procPlayer` | Camera box; publish position and facing to the player block. |

### A.3 Item procs (`melee/it/item.c`, around line 967)
Items use the same phase numbers:

| Pri | Proc | Role |
|---|---|---|
| 0 | `Item_802693E4` | Hitlag countdown |
| 1 | `Item_80269528` | Animation + item script (`itanimlist.c:it_802799E4`), lifetime |
| 4 | `Item_802697D4` | Physics + integration + blast zones |
| 5 | `Item_80269978` | Map collision |
| 9 | `Item_80269A9C` | Hitbox positions |
| 11–14 | — | Hit detection and resolution |
| 16 | `Item_8026A788` | — |

### A.4 Stages
Stage objects run at priority 1 and 4 (`gr/ground.c:Ground_801C1CD0` / `Ground_801C1D38`), and per-stage hazard procs at 4. They move collision joints before fighters collide in phase 6 (medium confidence on exact ordering vs the fighter phase 4).

### A.5 Order-sensitive observations
- **Input is read after animation and script (pri 3 > pri 1).** A frame's script events (e.g. the IASA flag) are visible to that same frame's interrupt check. A state entered from an interrupt immediately runs its first anim frame (`Fighter_ChangeMotionState` runs the script for frame 0).
- **Two-phase hit handling.** All hit detection (13) completes for everyone before any resolution (14). **Trades are therefore symmetric**: both fighters' logs are filled before either reacts (`ftcoll.c`, `fighter.c:Fighter_procCollResolve`).
- **Hitlag freezes most procs.** `x2219_b5` gates anim, input_cb, phys and dynamics. Pressed buttons are **OR-accumulated** during hitlag (`fighter.c:Fighter_procInput_Inner1`), which is the only real input buffer in the game.
- **Hitlag on hit is set in phase 14** and takes effect next frame. The hitlag count is decremented at phase 0 of later frames.

---

## B. Fighter state

`struct Fighter` is at `melee/ft/types.h:1297`, about 0x23EC bytes.

| Group | Fields (offset) | Notes |
|---|---|---|
| Identity | `kind`, `player_idx`, `motion_id` (+10), `anim_id` (+14), `is_sub_fighter` | `motion_id` = action state |
| Facing | `facing_dir` (+2C, ±1.0 float) | |
| Velocity components | `x74_self_accel`, `self_vel` (+80), `x8c_kb_vel` (+8C), `x98_atk_shield_kb` (+98), `xA4_unk_vel`, `xD4_unk_vel` (hitlag accumulator), `gr_vel` (+EC, scalar ground speed), `xE4/xE8_ground_accel_1/2`, `xF0_ground_kb_vel`, `xF4_ground_attacker_shield_kb_vel`, `xF8_playerNudgeVel` (fighter-vs-fighter push) | Separate channels, summed only at integration (§F.5) |
| Position | `cur_pos` (+B0), `prev_pos`, `pos_delta` | |
| Ground/air | `ground_or_air` (+E0) | Binary GA_Ground / GA_Air |
| Jumps | `x1968_jumpsUsed`, `x1969_walljumpUsed` | |
| Damage block | `dmg` (+182C): `x1830_percent`, `x1838_percentTemp` (this frame), `kb_applied`, `x18A4_knockbackMagnitude`, `x195c_hitlag_frames`, `armor0/1`, `x18ac_time_since_hit`, `x18ec_instancehitby` | |
| Shield | `shield_health` (+1998), `lightshield_amount` | |
| Script | `x3E4_fighterCmdScript` (CommandInfo), `cmd_vars[4]` (+2200), `throw_flags`, `allow_interrupt` bit | |
| Callbacks | `input_cb`, `anim_cb`, `phys_cb`, `coll_cb`, `cam_cb` (from the state table) + `hitlag_cb`, `pre/post_hitlag_cb`, `deal_dmg_cb`, `shield_hit_cb`, `reflect_hit_cb`, `take_dmg_cb`, `grab_cb`, … (set by state code) | +2190..+21F8 |
| Hit/hurt | `x914[4]` hitboxes, `xDF4[2]` throw hitboxes, `hurt_capsules[15]` | |
| Collision | `coll_data` (+6F0, CollData incl. ECB), `ecb_lock` | |
| Input | `input` (+620) history (3 samples), timers (+670..+68B) | §L |
| Attributes | `co_attrs` (+110, `ftCo_DatAttrs`, copied from PlXx.dat), `dat_attrs` (character-specific) | §F.1 |

**How per-character and per-state variables are held**
- **Per character, persistent:** `union Fighter_FighterVars u` (+222C). One struct per character, e.g. `ftFox_FighterVars`.
- **Per state (motion vars):** `union Fighter_MotionVars mv` (+2340, 0xAC bytes). It is wiped/reused per state and re-interpreted by each state (`mv.co.guard`, `mv.co.escapeair`, ...). The glossary defines "mv" as motion variables (`docs/glossary.md`).
- **Special attributes:** Nana is a full second `Fighter` (`is_sub_fighter`). Kirby copy abilities are handled by character code inside Kirby's vars.

---

## C. Action states

### C.1 Definition
A state is a row in a `MotionState` table (`melee/ft/types.h:991`):
- `anim_id`: index into the character's subaction table, which gives both the animation **and** the move script.
- `x4_flags`: MotionFlags applied on entry.
- a `move_id` byte, used for staling and attack stats.
- a few flag bits, e.g. `x9_b1` "grounded-attack counter".
- five callbacks: **anim_cb, input_cb (IASA), phys_cb, coll_cb, cam_cb**.

### C.2 Ranges
- **Common states:** IDs `0..340` are in `ftData_MotionStateList[ftCo_MS_Count]` (`ft/ftdata.h`). The enum is in `ft/kinds/ftCommon/forward.h` (`ftCo_MS_Count` = 341).
- **Character-specific states:** IDs start at `fp->x18` = 341 and index a per-character table, e.g. `ftPp_Init_MotionStateTable` "ftPp_MS_SpecialN = 341" in `ft/kinds/ftPopo/ftpopo.c`.
- **Lookup:** `Fighter_ChangeMotionState` picks from `x1C_actionStateList` (common) or `x20_actionStateList[msid − x18]` (character).

### C.3 Transition: `fighter.c:Fighter_ChangeMotionState(gobj, msid, flags, anim_start, anim_speed, anim_blend, arg3)`
**It resets a large amount of state** unless a keep flag is passed. The keep/skip flags are `Ft_MF_*` in `ft/forward.h`:

| Flag | Keeps / skips |
|---|---|
| `KeepFastFall` | fast-fall flag |
| `SkipHit` | hitboxes are cleared unless set |
| `KeepColAnimHitStatus` | body state (invincible/intangible) is cleared unless set |
| `KeepGfx`, `KeepSfx` | effects |
| `SkipAnimVel` | root-motion seeding |
| `FreezeState` | anim rate 0 for 20 frames (used by specials on hit) |
| `UpdateCmd` | fast-forward the script to `anim_start` |
| `SkipHitStun` | clears the hitstun flag unless set |
| `SkipAttackCount` | — |
| … | 32 bits in total |

**Always reset on a transition:**
- `allow_interrupt` (in state code)
- `cmd_vars` handling
- `reflecting` / absorb, `invisible`, `lstick_angle`
- the drop-through floor skip (`mpClearFloorSkip`)
- the per-state secondary callbacks (hitlag, deal/take damage, shield-hit, …)
- `hitlag_mul` (except states 0xE–0x11)

**On entering while grounded:**
- Peach float is refilled.
- `used_tether` is reset.
- the airdodge/special-fall flags are reset.

**Stale-move instance:** `ft_800890D0` assigns a new *attack instance* ID when the state's `move_id` changes.

**Animation start:**
- `cur_anim_frame = anim_start − anim_speed`.
- Blending with `anim_blend` frames (0 = per-anim default byte, −1 = none).
- If `anim_start ≠ 0`, the script is caught up with a **skip table** that runs flags but not effects (`ftaction.c:ftAction_80073354`).

### C.4 Interrupts and cancel windows
- **Priority-ordered interrupt list.** Each state's `input_cb` is a list of "try X; return if taken" checks. Example, `ftCo_Wait.c:ftCo_Wait_IASA`: SpecialS → Attack100 → … → Catch → S4 → Hi4 → Lw4 → S3 → Hi3 → Lw3 → Attack1 → … → Guard (`ftCo_80091A4C`) → … → Jump → Dash → Squat → Turn → Walk. **Order is gameplay-relevant**: it decides which input wins when several are valid, e.g. dash over turn.
- **IASA** = the script opcode 0x17 sets `fp->allow_interrupt` (`ftaction.c:ftAction_80071950`). The state's input_cb then delegates to the Wait/Fall interrupt list, e.g. `ftCo_AttackS3.c:ftCo_AttackS3_IASA`.
- **Autocancel / L-cancel** use `cmd_vars[0]`, set by script opcode 0x13 in aerials (§J.5).
- **Jab combos:** script opcodes 0x1D/0x1E set `x2218_b1`/`x2218_b2`.
- **Buffering:** there is none in general. Only the hitlag OR-accumulation (§A.5), and a stored jump press in hitstun (`ftCo_Damage.c:doIasa` stores remaining hitstun on a jump press and injects XY when `x14 <= x1D0`).
- **Jump-cancel windows** are just the jumpsquat interrupt list: `ftCo_KneeBend.c:ftCo_KneeBend_IASA` = Attack100, **Catch (JC grab)**, **AttackHi4 (JC up-smash)**, short-hop check.

---

## D. Move / event scripts ("subactions")

### D.1 Format
- **Words.** Big-endian 32-bit words. **Opcode = top 6 bits**, operands are packed in the remaining 26 bits; some commands take extra whole words (`lb/types.h: Command_00`).
- **Fixed-point.** Offsets and sizes are fixed-point `raw/256` (`ftaction.c:ftAction_8007121C`).
- **Interpreter state** `CommandInfo` (`lb/types.h`): float `timer`, `frame_count`, PC `u`, `loop_count`, and a return/loop stack `event_return[]`.
- **Dispatch** (`lb/lbcommand.c:Command_Execute`): opcodes 0x00–0x09 are generic. From 0x0A up, each context (fighter / item / colour-anim / stage-material) supplies a table indexed by `op − 0xA`.
- **Size table for skipping.** `ftaction.c:ftAction_803C0870` gives word sizes for fighter ops 0x0A–0x3A: `5,5,1,1,1,1,1,3,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,3,1,1,1,7,4,1,1,1,1,1,1,1,1,1,1,1,1,1,1,3,3,2,1,4`.

### D.2 Timing: synced to *animation frames*, not game frames
Per frame (`ftaction.c:ftAction_80073240`):
1. `frame_count = cur_anim_frame + x898_unk`.
2. `timer −= frame_speed_mul`.
3. Execute commands while `timer <= 0`. The leftover negative remainder carries over (sub-frame accuracy).

Consequences:
- Changing anim speed (`ftanim.c:ftAnim_SetAnimRate`) automatically speeds up or slows down all script events.
- **Sync wait (0x01)** is relative: `timer += n`.
- **Async wait (0x02)** is absolute: `timer = n − frame_count`.
- **0x08** waits for the animation to wrap.
- The script runs **after** this frame's pose is sampled and **before** `anim_cb` (`ftanim.c:ftAnim_8006EBA4`).
- Items use the same interpreter at their own anim rate (`itanimlist.c:it_802799E4`).
- Colour-anim scripts use **integer game-frame** waits (`lb/lb_013B.c:lb_80014258`).

### D.3 Parallel threads
- **Move script:** one per fighter.
- **Colour-overlay scripts:** three independent slots running alongside it (`fp->x408`, `x488`, `x508`; `ftcolanim.c:ftCo_800C0408`). They are priority-gated (`lb_013B.c:lb_800144C8`) and can spawn GFX, SFX and shake.
- **Part-animations:** per body region (op 0x29) layer on the main animation.
- **Items** have their own script threads.

### D.4 Complete opcode list

**Generic, all contexts** (`lb/lbcommand.c`)
| Op | Function | Meaning |
|---|---|---|
| 00 | `Command_00` | End of script |
| 01 | `Command_01` | Synchronous wait n frames (relative) |
| 02 | `Command_02` | Asynchronous wait until anim frame n (absolute) |
| 03 | `Command_03` | Set loop (push return address + count) |
| 04 | `Command_04` | Execute loop (decrement; jump back or pop) |
| 05 | `Command_05` | Subroutine call (2 words, pointer) |
| 06 | `Command_06` | Return |
| 07 | `Command_07` | Goto (2 words, pointer) |
| 08 | `Command_08` | Wait until the animation loops/ends |
| 09 | `Command_09` | Background flash (`lbBgFlash_80021C48`) |

**Fighter opcodes**
- Exec table `ftaction.c:ftAction_803C06E8`; skip-variant table `ftAction_803C07AC`. Skip variants are used when catching up mid-animation: effects are skipped, flags are applied.
- Sizes are in words.

*Hitbox*
| Op | Function | Size | Meaning |
|---|---|---|---|
| 0B | `ftAction_8007121C` | 5 | **Create hitbox**. See the field layout below this table. |
| 0C | `ftAction_8007162C` | 1 | Adjust hitbox damage (id, dmg) |
| 0D | `ftAction_8007169C` | 1 | Adjust hitbox size |
| 0E | `ftAction_80071708` | 1 | Set a hitbox interaction flag (e.g. can hit items / hit-grabbed-only) |
| 0F | `ftAction_80071784` | 1 | Remove hitbox id |
| 10 | `ftAction_800717D8` | 1 | Remove all hitboxes |
| 22 | `ftAction_80071E04` | 3 | **Throw hitbox** (`xDF4[idx]`): dmg, angle, KBG, WKB, BKB, element, sfx. Applied by throw release. |

Create-hitbox (0B) fields:
- **W0:** id:3, hit group:3, only-hit-grabbed:1, bone:8, damage:10. A new hit group resets the victim list.
- **W1:** size, z-offset.
- **W2:** y, x offsets.
- **W3:** angle:9, KBG:9, WKB:9, item-interaction, ignore-thrown, ignore-scale, clank, rebound.
- **W4:** BKB:9, element:5, shield dmg:s8, sfx severity:3, sfx kind:5, hit-ground:1, hit-air:1.
- Damage is size- and stale-adjusted at creation (`ftColl_8007ABD0`); angle via `ftColl_8007AC9C`.

*Interrupts, flags, script↔code communication*
| Op | Function | Meaning |
|---|---|---|
| 13 | `ftAction_80071820` | Set `cmd_vars[idx] = value`. The general script→code flag, e.g. aerial "L-cancellable" (`cmd_vars[0]`) or "airdodge ends" |
| 14 | `ftAction_800718A4` | Throw flag b3/b4 (+ record `cmd_timer`) |
| 15 | `ftAction_80071908` | `throw_flags_b1` |
| 16 | `ftAction_8007192C` | `throw_flags_b2` (also forces delayed hitlag position application) |
| 17 | `ftAction_80071950` | **IASA**: `allow_interrupt = 1` |
| 18 | `ftAction_80071974` | `throw_flags_b0` (throw release) |
| 1D | `ftAction_80071AE8` | Enable jab-combo continuation |
| 1E | `ftAction_80071B28` | Enable rapid-jab |
| 30 | `ftAction_80072B14` | Misc flag `x221E_b1` |
| 34 | `ftAction_80072C6C` | Joint-rotation flags (`x221C_u16_y`) |
| 35 | `ftAction_80072CB0` | Misc flag `x2225_b2` |

*Physics and body state*
| Op | Function | Meaning |
|---|---|---|
| 19 | `ftAction_80071998` | Set ground/air state: 0 = ground (land), 1 = air (jumps = 1), 2 = air, all jumps used |
| 1A | `ftAction_80071A14` | Whole-body state: normal / invincible / intangible (`ftColl_8007B62C`) |
| 1B | `ftAction_80071A58` | Set all hurtboxes' state |
| 1C | `ftAction_80071A9C` | Set one hurtbox (by bone) state (partial intangibility) |
| 33 | `ftAction_80072BF4` | Self-damage |
| 38 | `ftAction_80073008` | Start smash-charge window (frames, rate, colour anim) |
| 3A | `ftAction_80073118` | Wind / push effect (bone, timer, offsets, magnitude, decay, angle) |
| 32 | `ftAction_80072B94` | Toggle physics-dynamics bones on a part |

*Model and animation*
| Op | Function | Meaning |
|---|---|---|
| 1F | `ftAction_80071D40` | Model/DObj variant visibility |
| 20 | `ftAction_80071D94` | Restore previous model variants |
| 21 | `ftAction_80071DCC` | Hide all model variants |
| 23 | `ftAction_80071F34` | Held-item visibility |
| 24 | `ftAction_80071F78` | Article visibility flag |
| 25 | `ftAction_80071FA0` | Fighter visibility flag |
| 28 | `ftAction_800726F4` | Texture animation (eyes/mouth) |
| 29 | `ftAction_800727C8` | Part-animation (layered anim on a body region, with blend) |
| 2A | `ftAction_80072894` | Parasol item anim at a rate relative to the fighter |
| 31 | `ftAction_80072B3C` | Sword trail on/off |
| 39 | `ftAction_800730B8` | Model vibrate/shake |

*Articles and items*
| Op | Function | Meaning |
|---|---|---|
| 2D | `ftAction_800729D4` | Beam-sword item hooks |

Projectiles are **not** spawned by script opcodes. Specials' C code spawns them from `cmd_vars` / `throw_flags` set by the script (§K).

*SFX, GFX, rumble, colour*
| Op | Function | Meaning |
|---|---|---|
| 0A | `ftAction_80071028` | Spawn GFX (bone, id, offsets, random range, destroy-on-state-change) |
| 11 | `ftAction_80071B50` | Play or stop SFX (behaviour, id, vol, pan) |
| 12 | `ftAction_80071CCC` | Random "smash" voice |
| 26 | `ftAction_80071FC8` | Random SFX from a list of 6 (`HSD_Randi`, which consumes RNG) |
| 27 | `ftAction_80072320` | Positional/looping SFX |
| 36 | `ftAction_80072CD8` | Footstep SFX+GFX (material-dependent) |
| 37 | `ftAction_80072E4C` | Landing SFX+GFX + rumble |
| 2B | `ftAction_800728F8` | Rumble |
| 2C | `ftAction_8007297C` | Stop rumble |
| 2E | `ftAction_80072A5C` | Start colour-anim |
| 2F | `ftAction_80072ABC` | Reset colour-anim |

**No script opcode changes animation rate.** Rate is set only from C (`ftanim.c:ftAnim_SetAnimRate`).

**Colour-anim opcodes** (`lb/lb_013B.c:lb_803BA248`):

| Op | Meaning |
|---|---|
| 0A | End |
| 0B | Integer wait |
| 0C | Colour/light off |
| 0D | Light rotation + colour |
| 0E | Light colour |
| 0F | Light lerp |
| 10 | Light rotation |
| 11 | Light off |
| 12 | Set colour |
| 13 | Colour lerp |
| 14 | Colour off |
| 15 / 16 / 17 | Fighter extras: GFX / SFX / shake (`ftcolanim.c:ftCo_803C6AD0`) |

**Item script opcodes** (`it/itanimlist.c:it_803F22A8`):

| Op | Meaning |
|---|---|
| 0A | GFX |
| 0B | Hitbox (6 words; damage × item multipliers) |
| 0C | Damage |
| 0D | Size |
| 0E | Remove hitbox |
| 0F | Clear hitboxes |
| 10 | SFX |
| 11–13 | Item vars 0–2 |
| 14 | Var 4 flag |
| 15–17 | Rumble |
| 18 / 19 | Colour-anim start / reset |

---

## E. Animation

- **Format.** HSD `FigaTree` per animation, stored in `PlXxAJ.dat`: one AObj/FObj track set per joint (`lb/lbanim.c:lbAnim_8001E6D8`).
- **Keyframes** (`sysdolphin/baselib/fobj.c`):
  - byte-stream keys with interpolation types CON (step), LIN, SPL0 (Hermite, zero slope), SPL (Hermite + slope), SLP, KEY;
  - Hermite evaluated in `spline.c:splGetHelmite`;
  - values quantized as float or s8/u8/s16/u16 with a per-track fractional shift (`fobj.c:parseFloat`).
- **Frame advance** (`sysdolphin/baselib/aobj.c:HSD_AObjInterpretAnim`):
  - `curr_frame += rate`;
  - looping anims wrap via `fmodf`;
  - non-looping anims set `AOBJ_NO_ANIM` at `end_frame`.
- **End detection:** `ftAnim_IsFramesRemaining` (`lb/lb_00B0.c:lb_8000B074`). Typical `anim_cb`: `if (!ftAnim_IsFramesRemaining) → Wait/Fall` (`ftCo_AttackS3.c:ftCo_AttackS3_Anim`).
- **Rate:** `fp->frame_speed_mul` is set per state entry and by `ftAnim_SetAnimRate`. Landing lag is implemented **by rescaling the landing animation**: `rate = (anim_len + 0.1) / lag` (`ftCo_LandingAir.c`, `ftCo_Landing.c`).
- **Root motion (TransN).** When a per-animation flag is set (`x594_b0`), `ftanim.c:ftAnim_8006E054` does three things:
  1. reads the TransN joint's animated translation;
  2. stores the per-frame delta (`x6A4_transNOffset`);
  3. **zeroes the joint**.

  Physics then consumes the delta as velocity (`ft_084E.c:ft_80085030`: `gr_vel = delta.z × facing`, used by rolls, getups and ledge actions).
- **State blending.** `anim_blend` frames play the new anim on a second skeleton. Each frame `t = rate / (rate + blend_left)`, and each joint does `joint = lerp(joint, target, t)`: translation and scale linear, rotation via quaternion slerp (`ftanim.c:ftAnim_8006E9B4`, `ftAnim_8006FE9C`, `lb_00B0.c:lb_8000C490`).
- **Collision follows bones.**
  - *Hurtboxes* are capsules defined as two offsets on a bone, transformed by the bone world matrix each frame (`lb/lbcollision.c:lbColl_80007ECC`).
  - *Hitboxes* are bone + offset. The previous and current world positions are kept, and the test is a **swept capsule** between them (`ftcoll.c:ftColl_8007AD18`, `lbcollision.c:lbColl_80006E58`).
  - *ECB* is derived from bone positions (§G).

---

## F. Physics & movement

### F.1 Movement attributes (`ftCo_DatAttrs`, `melee/ft/types.h`, loaded from PlXx.dat)

| Category | Attributes |
|---|---|
| Walk | `walk_accel_mul`, `walk_accel_base`, `walk_max_vel`, `slow_walk_max`, `mid_walk_point`, `fast_walk_min` |
| Ground | `ground_friction` (traction), `ground_max_horizontal_velocity` |
| Dash/run | `dash_initial_velocity`, `dash_accel_mul`, `dash_accel_base`, `dash_max_velocity` (run speed), `run_animation_scaling`, `max_run_brake_frames` |
| Jump | `jump_startup_time` (jumpsquat), `jump_h_initial_velocity`, `jump_v_initial_velocity`, `ground_to_air_jump_momentum_multiplier`, `jump_h_max_velocity`, `hop_v_initial_velocity` (short hop), `air_jump_v_multiplier`, `air_jump_h_multiplier`, `max_jumps` |
| Air | `gravity`, `terminal_velocity`, `air_drift_stick_mul` (mobility A), `aerial_drift_base` (mobility B), `air_drift_max`, `aerial_friction`, `fast_fall_velocity`, `air_max_horizontal_velocity` |
| Misc | `standing_turn_frames`, `weight`, `model_scaling`, `initial_shield_size`, ledge-jump h/v |
| Landing lag | `normal_landing_lag`, `landingair{n,f,b,hi,lw}_lag`; special-fall landing lag `fp->x2EC` |
| Wall jump | wall-jump h/v, `wall_jump_min_approach_speed` |

Multi-jump tables for Kirby and Jigglypuff are in `fp->x2D0`.

### F.2 Ground
- **Ground speed is a scalar `gr_vel` along the floor tangent.** `ftcommon.c:ftCommon_SetSelfMovementFromGroundedMovement` computes `self_vel = (n.y·gr_vel, −n.x·gr_vel)`, where n is the floor normal. The same projection is applied to ground accel.
- **Surface friction multiplier `m`:** `ft_GetGroundFrictionMultiplier` → a per-stage material table `mplib.c:mpLib_800569EC` (values such as 1.0, 1.5, 0.9, 0.2, 0.1). Ice Climbers are forced to 1.0. Accelerations are multiplied by m when m < 1.
- **Traction (idle/landing states)** (`ft_084E.c:ft_80084F3C`):
  - `f = ground_friction`;
  - if `|gr_vel| > walk_max_vel`, then `f *= friction_when_above_walk_speed` (**2.0, dat**);
  - `gr_vel` moves toward 0 by f without overshoot (`ftCommon_CalcGroundAccel_Deaccel`).
  - Used by Wait, Turn, KneeBend, Squat, Landing, LandingAir, Guard. **This is why wavedash slides decay at double traction.**
- **Walk** (`ftwalkcommon.c:ftWalkCommon_800E0060`):
  - `a = lsx·walk_accel_mul + sign(lsx)·walk_accel_base`;
  - `target = lsx·walk_max_vel`;
  - if `0 < gr/target < 1`: `a *= (1 − gr/target)·walk_accel_taper_gain`;
  - then `ftCommon_CalcGroundAccel_DashRun(a, target, friction)` (approach target, cap ±`ground_max_horizontal_velocity`).
- **Dash** (`ftCo_Dash.c`):
  - *Entry:* impulse `facing·dash_initial_velocity − gr_vel`, but if the current `gr_vel` opposes facing, it is **added** instead (momentum is not cancelled; `ftCo_Dash_Enter`).
  - *Following frames:* `a = lsx·dash_accel_mul + sign·dash_accel_base`, `target = lsx·dash_max_velocity`, friction = traction × `run_dash_turn_friction_multiplier` (1.0, dat).
- **Run** is the same as dash plus a taper `(1 − gr/target)·run_accel_taper_gain` (`ftCo_Run.c:ftCo_Run_Phys`). Run → TurnRun when `lsx·facing <= x38`; RunBrake otherwise.
- **Turn** (`ftCo_Turn.c`):
  - tilt turn takes `standing_turn_frames`;
  - smash turn = 0 frames;
  - **dashback** = the `just_turned` frame of a smash turn with the stick still ≥ the dash threshold (`ftCo_Turn_IASA`).

### F.3 Air
- **Gravity** (`ftcommon.c:ftCommon_Fall`): `vy −= gravity; vy = max(vy, −terminal_velocity)`. It writes velocity directly.
- **Fast fall** (`ftCommon_CheckFallFast`):
  - requires `vy < 0` (post-apex only), stick y ≤ −`x88`, and `active_timer.lstick.y < x8C` (a fresh flick);
  - then `vy = −fast_fall_velocity` every frame (`ftCommon_FallFast`).
  - Community values: 0.8 / 2 frames (comm.).
- **Drift** (`ftCommon_CalcSelfAccel_DriftFrom` → `AccelToVelClampedFrom`):
  - `a = lsx·air_drift_stick_mul + sign(lsx)·aerial_drift_base`;
  - `target = lsx·air_drift_max`;
  - stick neutral → decelerate by `aerial_friction`;
  - above target in the same direction → decelerate by `aerial_friction` but not below target;
  - opposing → full accel;
  - cap ±`air_max_horizontal_velocity`.
- **Standard air phys** (`ft_081B.c:ft_80084DB0`): CheckFallFast → FallFast | Fall → drift.
- **Jumpsquat** (`ftCo_KneeBend.c`): jump fires when `cur_anim_frame >= jump_startup_time`. **Short hop** if X/Y is released (or the stick drops below `tap_jump_release_threshold`) before that frame (`ftCo_KneeBend_Check_ShortHop`).
- **Takeoff** (`ftCo_Jump.c:ftCo_800CB110`):
  - `vx = vx·ground_to_air_jump_momentum_multiplier + lsx·jump_h_initial_velocity`, clamped to ±`jump_h_max_velocity`;
  - `vy = short ? hop_v_initial_velocity : jump_v_initial_velocity`;
  - no gravity on the first air frame.
- **Double jump** (`ftCo_JumpAerial.c:ftCo_JumpAerial_Enter_Basic`): `vel = (lsx·air_jump_h_multiplier, jump_v_initial_velocity·air_jump_v_multiplier)`. Velocity is **set**, not added; that is the momentum reset. Ness, Yoshi, Peach and Mewtwo use animation-driven double jumps.
- **Leaving the ground** by walking or running off (`ftCommon_8007D5D4`): `jumpsUsed = 1` (you lose the ground jump), `ecb_lock = 10`.
- **Landing** (`ftCommon_8007D6A4`):
  - `gr_vel = clamp(self_vel.x, ±ground_max_horizontal_velocity)`;
  - `vy` is dropped;
  - jumps and walljumps are reset;
  - the ECB is unlocked.

### F.4 Knockback velocity (separate channel, see §I.3)
- **Air:** decays by magnitude along its angle.
- **Ground:** decays via traction on the tangent.

### F.5 Integration (`fighter.c:Fighter_procUpdate`, exact order)
1. `phys_cb` (writes `self_vel` / accels / `gr_vel`).
2. Knockback decay (air: `|kb| −= x204` along angle, zeroed if below; ground: `xF0 −= traction·m·x200`, projected on tangent).
3. Attacker shield-push decay, same shape with `x3E8` / `x3EC`. This step contains the invisible-ceiling bug (§O).
4. `gr_vel += accel1 + accel2`; `self_vel += self_accel`; clear the accels.
5. `pos.xz += playerNudgeVel` (soft fighter-vs-fighter push).
6. `pos += self_vel + kb_vel + atk_shield_kb`. During hitlag with `x2222_b6`, the sum is accumulated in `xD4` and applied later.
7. `hitlag_cb` (SDI) → `pos += mpGetSpeed(floor)` if grounded (moving platform) → `pos += wind`.

**Quirks**
- **Explicit Euler with velocity-before-position.**
- Gravity and knockback both act on separate velocity channels, and **knockback velocity is not affected by gravity or air friction**, only by its own decay. Gravity still acts on `self_vel` during tumble, via the DamageFly phys.

---

## G. Environment collision

### G.1 The ECB
- **Shape.** A 4-point diamond {top, bottom, left, right}, stored as offsets from `cur_pos` (`lb/types.h: ftECB`).
- **CollData** (`fp+0x6F0`) keeps several copies: desired, current, previous sub-step, last-frame, pre-squeeze.

**Source**
- Fighters use a **bone-driven** source: TopN plus 6 per-character ECB bones listed in `ft_data->x44` (`ft_081B.c:ft_80081B38`). It also sets:
  - `x124` = side-point y-offset × scale;
  - min height/width = 10 × scale;
  - the ledge-snap box;
  - `x50` = weight (passed to stage callbacks).
- Items use a **fixed** box: up/down/front/back, optionally rotated (`mpcoll.c:mpColl_LoadECB_Fixed`).
- Some states supply a fixed `ftCollisionBox` (`mpColl_80042C58`).

**Per-frame desired ECB** (`mp/mpcoll.c:mpColl_LoadECB_JObj`)
1. Take the AABB of the 6 bones' world positions relative to `cur_pos`.
2. Pad each side by 2.0, unless flag 4.
3. Handle small sizes: width < max(4, min width) → re-centre around x = 0; height similarly around its midpoint. As written, this does not *grow* the box to the minimum. Medium confidence on intent; the code is as stated.
4. Clamp the sides to at least ±2 (flag 8 forces ±1).
5. **Grounded (flag 1): `bottom.y = 0`.** The bottom point is pinned to TopN, i.e. the feet position. Airborne: `bottom.y = max(bottom.y, 0)`.
6. Side points go at `x124 + mid-height`.
7. Sanitize (`mpColl_80042384`): top ≥ bottom + 1, left ≤ −1, right ≥ 1; side y values stay strictly between top and bottom.

**Air ECB bottom lock**
- When `CollData_X130_Locked` is set, the bottom point is preserved across reloads (`mpColl_LoadECB`).
- *Set:* leaving the ground (`ftCommon_8007D5D4`: `ecb_lock = 10`; all-jumps-used variant `ftCommon_8007D60C`: 5).
- *Cleared:* on landing (`ftCommon_UnlockECB` via `ftCommon_8007D6A4`) or when the timer ends (`fighter.c:Fighter_procMap`).
- Effect: for 10 frames after takeoff the ECB bottom stays at foot level. This is what makes platform landings and waveland timing consistent.

**No temporal smoothing.** The ECB reaches the desired shape by the end of the frame. However, the move is **swept in sub-steps** (G.2).

### G.2 Movement resolution (`mp/mpcoll.c`)
**Sub-stepping** (`mpColl_80043754`):
- `d = max(|Δpos.x|, |Δpos.y|, each ECB point's change)`.
- If d > 6, use `steps = floor(d/6) + 1`.
- Each step: interpolate the ECB toward the desired shape (`mpCollInterpolateECB`, `t = 1/(steps − step)`), advance position by vel/steps, broad-phase cull joints by an AABB, then run the collision callback.
- Stop early on landing or snapping.

**Air collision** (`mpColl_80046904`, flags 1 = stay airborne, 2 = platform-pass callback, 4 = may grab ledge), iterated until stable:
1. **Walls:** left then right, twice. Each sweeps the relevant ECB points and edges between the previous and current diamond, including a swept-quad test unless the ECB is "tiny" (< 6). Up to 9 walls are collected, then the fighter is pushed out. If both walls hit: horizontal squeeze.
2. **Ceiling:** the top point is swept.
3. **Floor:** the **bottom point** is swept from `prev_pos + prev_ecb.bottom` to `cur_pos + ecb.bottom`. A platform that is the current `floor_skip` line is ignored.
4. On a floor hit: snap (or stay airborne under flag 1) and re-check the ceiling. If both floor and ceiling hit: vertical squeeze.
5. **Ledge grab** (§G.5) only if no floor was touched, flag 4 is set, and `cur.y < prev.y` (falling).

**Ground collision** (`mpColl_8004ACE4`)
1. Walls, then ceiling.
2. Floor-follow: project the bottom point onto the current floor chain (`mplib.c:mpLib_8004DD90_Floor`: walk prev/next links; y = lerp + 0.0001; 0.1 of slop at chain ends).
3. When the projection leaves the chain, one of three edge policies applies:

| Flag | Policy | Function | Used by |
|---|---|---|---|
| 0 | **Run off** | Set `floor_skip`, then air collision; the caller enters Fall | Run/Dash (`ft_081B.c:ft_800844EC`) |
| 1 | **Teeter / stop unless pushing** | Stop only if facing the edge and `|lstick_x|` < `teeter_walk_threshold` (**0.75, dat**) and no wall is in the way; sets `Collide_Edge` → Ottotto (teeter) | Walk / Landing / RunBrake (`ft_80084280` → `ftCo_8009A3C8`); `mpColl_8004A678_Floor` |
| 2 | **Always stop** | `mpColl_8004A45C_Floor` | Jab etc. (`ft_80084104`) |

4. Finally check for a *different* floor crossed by the bottom point (`mpColl_8004A908_Floor`), which handles slope and step transitions.

**Ground↔air transitions** are decided entirely by the state's `coll_cb` choosing one of these wrappers:
- *Land:* `ft_80082B1C`. If `self_vel.y` is above a threshold → Wait-type; otherwise Landing.
- *Fall:* when the run-off policy finds no floor.
- Scripts can force the state with op 0x19.

### G.3 Stage geometry (`mp/types.h`)
- **MapCollData:** vertices, lines, 5 line ranges (Floor, Ceiling, RightWall, LeftWall, Dynamic), joints.
- **MapLine** `{v0, v1, prev/next ×2, hi_flags, lo_flags}`:
  - kind bits: Floor 1, Ceiling 2, RightWall 4, LeftWall 8;
  - `LINE_FLAG_PLATFORM 0x100` = pass-through;
  - `LINE_FLAG_LEDGE 0x200` = grabbable;
  - `0x400` = a dynamic line becomes a platform;
  - low byte = **material** (Basic, Rock, Grass, …, Ice, …), which drives the friction table and footstep SFX.
  - Two link sets: `*_id1` is preferred when enabled and the endpoints are within distance² < 4 (`mpLineGetNext`).
- **Joints:** groups of lines bound to a stage JObj.
  - Each frame, vertices are transformed by the joint matrix and the previous positions are kept (`mplib.c:mpLib_80055E9C`).
  - Collision against moved lines uses **remapping** (`mpRemap2d`): a point's parameter t on the old segment maps to the new one. This yields platform **velocity carry** (`mpGetSpeed`, applied in `Fighter_procUpdate`).
- **Dynamic lines** are re-classified by slope (`mpJointUpdateDynamics`): |slope| ≤ tan 60° → floor; ceilings ≤ tan 30°; otherwise walls. Static lines keep their authored kind.
- **Stage hooks:** joint callbacks on land and ceiling contact receive the fighter weight (`mpCollEnd`), e.g. for sinking platforms.
- **Pool limits:** 2048 verts, 1536 lines, 256 joints (`mplib.c:mpLibLoad`). Islands are contiguous floor/ceiling chains (`mpisland.c:mpIsland_8005A728`).

### G.4 Drop-through and edges
- **Platform drop** (`ftCo_Pass.c:ftCo_80099F1C`): stick y ≤ −`x464` with a fresh flick (`active_timer.lstick.y < x468`) on a platform → Pass state, `vy = x46C`, `floor_skip` = this line.
- **Staying on platforms while falling** is a coll callback: land only if the line is not a platform or stick y > `x25C` (`ftCo_FallSpecial.c:ftCo_80096CC8`).
- `floor_skip` is cleared on every state change (`fighter.c:Fighter_ChangeMotionState` → `mpClearFloorSkip`).

### G.5 Ledge grab box
- **Box:** per character, `ledge_snap_x / ledge_snap_y / ledge_snap_height` (`ftData_x44_t`) × scale. During normal air collision the height is multiplied by `p_ftCommonData->x1CC` (`ft_081B.c:ft_80081DD4`).
- **Test** (`mpcoll.c:mpColl_80044164` for left ledges; `800443C4` mirrors it for right ledges):
  - search AABB: x from `min(prev.x, cur.x)` to `max(...) + ecb.right.x + snap_x`; y = `[min(prev.y, cur.y) + snap_y − h/2, max + snap_y + h/2]`, i.e. **swept over the frame**;
  - find the nearest floor with the LEDGE flag;
  - accept if the contact is within 5.0 of the edge, the ECB bottom is outside and below the edge, and line-of-sight is clear (`mpCheckMultiple`).
- **Preconditions:**
  - the state's coll_cb uses a ledge-capable wrapper;
  - `x2064_ledgeCooldown == 0`;
  - not holding down (`ftcliffcommon.c:ftCliffCommon_80081298`: `lstick.y > −x480`);
  - falling;
  - facing selects which side is tested.
- **Ledge occupancy (edge-hog):** blocked if another fighter has the on-ledge flag `x221D_b7` on a connected ledge (`ft_081B.c:ft_80082E3C`).
- **On catch** (`ftCliffCommon_80081370`): CliffCatch (motion 252); position = ledge vertex + TransN offset.
- **CliffWait** (`ftCo_CliffWait.c:ftCo_8009A804`):
  - intangibility `x49C` frames (`ftColl_8007B760`);
  - auto-drop timer `percent < x488 ? x48C : x490`;
  - on drop → DamageFall-type state and `ledgeCooldown` is set.
- **Options:** Quick vs Slow (percent < `x488`) climb, attack, roll, jump (`ftCo_CliffWait.c` IASA).
- **Regrab invincibility** is not reset on regrab: `ftColl_8007B760` takes `max` with the existing timer. Medium confidence on the full community "no invincibility on regrab without landing" rule; the relevant flags reset on ground state entry (`Fighter_ChangeMotionState`) and were not traced further.

### G.6 Items and projectiles
- Same collision engine with a fixed or rotated box (`it/itmaplib.c:it_80275D5C`).
- Point sweeps for chains and tethers (`mpColl_80048844`).
- Bounce helpers for walls and ceilings (`it_80276308`).
- Items ride platforms via `mpGetSpeed` (`it/item.c:Item_802697D4`).

---

## H. Hitboxes / hurtboxes

- **Hitbox** (`lb/types.h: HitCapsule`, 0x138 bytes):
  - fields: damage, angle, KBG, WKB, BKB, element, shield damage, SFX, bone, offset, scale;
  - flags: hit ground/air, clank, rebound, item interaction;
  - **prev/current world centres** (x58/x4C);
  - **two 12-entry victim lists**.
  - Per-fighter counts: 4 attack hitboxes (`x914[4]`), 2 throw hitboxes (`xDF4[2]`), 1 thrown-body hitbox (`x1064`).
- **Shape:** sphere swept between last and current frame, i.e. a capsule (`lbcollision.c:lbColl_80006E58`). Hurtboxes are true capsules on bones, up to 15 per fighter (`hurt_capsules[15]`).
- **Hit groups / once per target:** on contact the victim is added to all active hitboxes with the same group (`lbColl_80008688`). A later check rejects victims already listed (`lbColl_8000ACFC`). A new group id in op 0x0B resets the list. For items, list entries carry a **rehit timer** (`x40_b4`).
- **Detect then resolve:** each hitbox–hurtbox pair logs `(damage, kb, dir, element)`. For the victim, `ftColl_8007A06C` picks the entry with the **largest knockback** among all hits that frame.
- **Clank / priority** (`ftcoll.c:ftColl_8007699C`):
  - a side is cancelled if `own_dmg − x3CC < other_dmg` (`x3CC` = 9, comm.), so within 9% both clank;
  - fighter-vs-fighter clank is only checked when **both are grounded** (`ftColl_80078C70`), so **aerial attacks never clank with fighters**;
  - a **rebound** (grounded, flag `x40_b1`) sends the attacker to Rebound with `x191C = dmg·x3D0 + x3D4` (`fighter.c:Fighter_procCollResolve` → `ftCo_80099D9C`).
- **Trades:** symmetric, because of two-phase resolution (§A.5).
- **Phantom hits:** if the overlap is below `x7A8` (`hit->coll_distance`), only the attacker gets hitlag and no knockback is dealt. Half damage is applied later (`ftColl_8007BE3C`).
- **Hurtbox states:**
  - per fighter `x1988` / `x198C`: 0 normal, 1 invincible (contact registers with hitlag and SFX but no damage), 2 intangible (skipped entirely);
  - per capsule state, used by op 0x1C (partial intangibility);
  - timed intangibility `x1990`/`x1994` (ledge, respawn, post-hitlag).
- **Armor:**
  - knockback armor subtracted from kb (`dmg.armor0` Bowser/Nana, `armor1` Yoshi double jump);
  - "HP" armor `dmg.x1834` (Kirby stone) absorbs damage first (`ftColl_80076640`).
- **Grabs:** grab boxes are hitbox-type capsules, tested in the **earlier** phase 12 (`fighter.c:Fighter_procGrabColl`). That means **grab beats attack in the same frame**, because the grab resolves before attack collision (medium-high).
- **Reflect / absorb:** a separate bubble type (`ftColl_CreateReflectHit`, `ftColl_CreateAbsorbHit`) with max damage and speed/damage multipliers. Resolution callbacks are `reflect_hit_cb` and `ftData_OnAbsorb[kind]`.
- **Shields:** a bubble on a shield bone, scaled by health and lightshield (§J.1).

---

## I. Damage, knockback, hit reactions (exact as computed)

### I.1 Knockback (`ft/ftcoll.c:ftColl_80079AB0`, macro `KNOCKBACK`)
```
w      = weight_victim * cd->xF4                      // xF4 = 0.01 (comm.)
wterm  = cd->xF8 - (w*cd->xF8)/(1 + w)               // = 2/(1+w) = 200/(weight+100) with xF8 = 2 (comm.)
if WKB != 0:  inner = x118*x110 + x114*(x118*WKB)    // "set knockback": p fixed = x118 (10), d = WKB
else:         p = percent_before + damage_this_frame (staled)
              inner = x110*p + x114*(p*d)            // x110 = 0.1, x114 = 0.05; d = UNSTALED (charged) damage
kb = defRatio * atkRatio * ruleRatio *
     ( 0.01*KBG * ( x11C * wterm * inner + x120 ) + BKB )     // x11C = 1.4, x120 = 18 (comm.)
kb = min(kb, cd->x108)                                // 2500 (comm.)
```
- The formula (combined constants are community values) is: `kb = ((((p/10 + p·d/20) · 200/(W+100) · 1.4) + 18) · KBG/100 + BKB) · ratios`.
- **Staling reduces knockback only through `p`**, because `d` is the unstaled value (`ftColl_8007ABD0`: `unk_count` unstaled, `damage` staled).
- **Ratios:**
  - `ruleRatio` = VS damage-ratio rule (`gm_8016B248`);
  - attack/defence = handicap (`Player_GetAttackRatio` / `GetDefenseRatio`).
- **Throws** use a fixed weight `cd->x10C` (100, comm.) instead of the victim's (`ftCo_Throw.c:ftCo_800DDDE4`).
- **Charge smash** (`ft_0DF0.c:ftCo_800DEEB8`): `dmg *= (x2120_damageMul − 1)·(held/holdMax) + 1`, where 1.3667 at max is comm.
- **Post-multipliers** (`ftCo_Damage.c:ftCo_Damage_CalcKnockback`):
  - crouching (Squat/SquatWait): `kb *= kb_squat_mul` = **crouch cancel** (2/3, comm.);
  - frozen: `kb *= kb_ice_mul`;
  - victim charging a smash: `kb *= kb_smashcharge_mul`;
  - non-1 Y-scale: `ftCo_CalcYScaledKnockback`;
  - then `kb −= max(armor0, armor1)` (+ metal armor); `kb = max(kb, kb_min)`.
- **No gravity or fall-speed term.** Unlike later games, knockback does not scale with victim gravity.
- **Direction:** away from the attacker's x. Angle 362 = direct vector to the hurtbox centre. For items, direction comes from the item velocity if fast.

### I.2 Hitstun and reaction level (`ftCo_Damage.c:ftCo_8008DCE0`)
```
hitstun = max(1, (int)(kb * cd->x154))            // x154 = 0.4 (comm.)
s = kb*x154; level = s<x158 ? 0 : s<x15C ? 1 : s<x160 ? 2 : 3   // level 3 = tumble (DamageFly); kb ≥ 80 (comm.)
```
- **Countdown:** hitstun decrements each frame (`ftCo_8008F744`). At 0 the fighter is actionable; in tumble, it is actionable via the Fall interrupts.
- **Reaction state:** from the table `ftCo_803C5520[air][level][hurtbox height]` (DamageHi/N/Lw 1–3, DamageAir1–3, DamageFlyHi/N/Lw).
- **Level 3 extras:** DamageFlyTop when the angle is in (`x234`, `x238`). DamageFlyRoll when `percent ≥ x23C` and `HSD_Randf() < x240` (**RNG-dependent animation**).

### I.3 Launch speed, angle, decay
- **Speed:** `v = kb · cd->x100` (0.03, comm.); `vx = −v·cos(a)·dir`, `vy = v·sin(a)`.
- **Aerial L/R held on hit:** if airborne in Jump/Fall/DamageFall/EscapeAir with a recent digital L/R press, `v *= x190` (`ftCo_Damage_CheckAirMotion`). A little-known multiplier.
- **Sakurai angle (361)** (`ftCo_Damage_CalcAngle`):
  - air → `x144` (45°);
  - ground: `kb < x14C` → 0°; else `deg = x148·(kb − x14C)/(x150 − x14C) + 1`, capped at `x148` (44°).
- **Grounded victim** (angle vs floor normal):
  - < 90° → launched;
  - ≥ 90° with level < 3 → stays grounded and slides (`xF0_ground_kb_vel`);
  - ≥ 90° with level 3 → launched; beyond `90° + x1E8` → bounces off the ground: `vy = −vy·x1EC` (0.8, comm.).
- **Re-hit combination** (`ftCo_Damage_CalcVel`):
  - `time_since_hit < xFC` → overwrite;
  - otherwise per component: opposite signs add, same sign keeps the larger.
- **Decay** (`fighter.c:Fighter_procUpdate`):
  - air: `|v| −= x204_knockbackFrameDecay` along the current angle (0.051, comm.); 0 if below;
  - ground: traction-based (§F.5);
  - landing clamps kb.x to `max_grounded_kb_on_landing`.

### I.4 Hitlag (`ftcommon.c:ftCommon_CalcHitlag`, applied in `fighter.c:Fighter_procCollResolve`)
```
t = (int)(dmg * x198 + x19C)          // 1/3, 3 (comm.)
r = (int)(t * mul)                    // mul = x1960_vibrateMult: x1A4 (1.5, comm.) for ELECTRIC, VICTIM ONLY
if state ∈ {Squat, SquatWait}: r = (int)(r * x1A0)   // crouch-cancel hitlag (2/3, comm.)
hitlag = clamp(max(r, x1964), .., x194)              // x194 cap = 20 (comm.); x1964 = shield/item minimum
```
- **Which `dmg` is used:** integer damage, depending on the role: victim (`x183C`), attacker (`x1914`), clank (`int_value`), shielder (`x19A4`), shield attacker (`x1924`), phantom (`x1840`).
- The **state at the start of the frame** is used for the crouch check.
- **Grab partners** share hitlag (`fighter.c:Fighter_UnkRecursiveFunc_8006D044` freezes the linked `x1A5C`).

### I.5 DI / SDI / ASDI (`ftCo_Damage.c`)
- **SDI**, every hitlag frame (`ftCo_Damage_OnEveryHitlag`). Condition: `allow_sdi`, `|L|² ≥ sdi_min_stick_mag²`, and x or y crossed the smash deadzone (0.25, dat) within `sdi_stick_window` frames. Effect: `pos += L · sdi_pos_scale`; both axis timers are stamped (0.7 / 6 units, comm.). **Each new crossing grants another SDI**, hence the "quarter-circle" and "wiggle" SDI techniques.
- **ASDI**, on hitlag exit (`ftCo_Damage_OnExitHitlag`): if `|C| ≥ sdi_min_stick_mag`, `pos += C·x4BC`; otherwise, if `|L| ≥ min`, `pos += L·x4BC` (3 units, comm.). The C-stick overrides the control stick.
- **Trajectory DI**, right after ASDI (`ftCo_8008E5A4`):
  ```
  perp² = (vy*Lx - vx*Ly)² / |v|²                    // squared perpendicular stick component
  ang   = atan2(vy,vx) + rad(x1A8) * sign(cross(v,L)) * perp²     // x1A8 = 18°
  v     = |v| * (cos ang, sin ang)
  if L/R held: |v| *= x1AC
  ```
  Magnitude is unchanged, except for the L/R multiplier. The rotation uses the **squared** perpendicular component (non-linear).
- **Post-hitlag invincibility:** if `kb > x12C`, `x130` frames (`ftColl_8007B7A4`).
- **Shield SDI/ASDI:** x-only, along the floor tangent (`ftCo_Guard.c:ftCo_80093240` / `ftCo_800932DC`).

### I.6 Techs, missed techs, meteor cancel
- **Tech input:** frames since the last digital L/R press `x680 < x250` (20, comm.) **and** the gap between that press and the previous one `x684 ≥ x1C` (40, comm.). This is the **lockout**: pressing again within 40 frames of an earlier press disqualifies the tech (`ftCo_DownAttack.c:ftCo_800986B0`; counters in `fighter.c:Fighter_procInput`). The tech window is **measured backwards from contact** and is not a buffered state.
- **Floor contact while tumbling** (`ftCo_80090184`):
  - `|Lx| ≥ x254` → tech roll (PassiveStandF/B);
  - else tech in place (Passive);
  - else missed tech → DownBound (knockdown).
- **Walls and ceilings:** wall tech / wall-tech-jump (`ftCo_PassiveWall.c:ftCo_800C1D38`, jump if XY within `x250` or stick y ≥ tap threshold), ceiling tech (`ftCo_PassiveCeil.c:ftCo_800C23A0`), or bounce (`ftCo_800C17CC`).
- **Non-tumble landing** (`ftCo_Damage_Coll`): speed thresholds `x1E0` / `x1E4` choose DownBound, Landing, or normal.
- **Meteor cancel:** a spike angle in `[unk_kb_angle_min, max]` (not 361) arms a lockout of `x7F0` frames (8, comm.). After it, a jump or up-B while `kb_vel.y < 0` zeroes knockback velocity (`ftcoll.c:ftColl_8007AC68`, `ftCo_Damage.c:doIasa`).

### I.7 Stale moves (`ft/ft_0881.c:ft_80089118`, `pl/plstale.c`)
- **Queue:** a per-player 10-slot ring of (move_id, attack_instance); only the most recent **9** are scanned.
- **Multiplier:** `mul = 1 − Σ Fighter_804D6548[i]` over slots i (newest first) whose move_id matches. The table values are 0.09, 0.08, …, 0.01 (comm.).
- **`move_id == 1`** (e.g. non-attacks) never stales. **No freshness bonus** exists in the code.
- **Recorded** on a damaging hit to a fighter (not shields, not self). A multi-hit move is recorded **once per attack instance**. A new instance is assigned on each state entry whose move_id changes (`ft_800890D0`).
- **Scope:** staling multiplies **damage**, and knockback indirectly via p. Debug ROMs skip it.

### I.8 Other
- Damage is capped at 999% (`fighter.c:Fighter_TakeDamage_8006CC7C`).
- Items knocked out of hand on hit are **RNG-dependent** (`fighter.c:Fighter_8006CDA4`).

---

## J. Other core systems

### J.1 Shields (`ftCo_Guard.c`, `fighter.c:Fighter_procCollResolve`)
- **Health:** max `x260`.
- **Per frame** while not shielding: `+= x27C`, capped.
- **Per frame** while shielding: `−= x284·(hitDamage·(1 − (ls·(x2E0 − x2DC) + x2DC))) + x288`. The constant `x288` is the hold decay; ls = lightshield amount. Health < 0 → **shield break**, and health is reset to `x280`.
- **Hit damage to shield:** `x19A0 += max(0, dmg + hitbox shield_dmg)` (`ftColl_80076CBC`). A powershield takes none.
- **Lightshield:** `ls = (trigger − 0.3)/(1 − 0.3)` from the analog trigger (`ftCo_Guard.c` around line 319). Digital press forces trigger = 1.0.
- **Size:** `size = initial_shield_size · ((health/max)·(ls·(x2D8 − x2D4) + x2D4)·(1 − x264) + x264)` (`ftCo_Guard.c:inlineB0`). Yoshi's is fixed.
- **Shieldstun** (`ftCo_80092ED8`): `f = x28C·(dmg·(1 − (ls·(x2E8 − x2E4) + x2E4))) + x290`, applied by rescaling the GuardSetOff animation.
- **Victim push:** `f·x294` (× `x2BC` unless powershielding), capped at `x298`.
- **Attacker push** (grounded attacker only): `±(ls·dmg·x3E0 + x3E4)`, so lightshielding pushes the attacker away more.
- **Powershield:** a **digital** L/R press within `powershield_input_window` frames of the trigger crossing 0.25 (`ftCo_80091A4C`) enters a state with a **reflect bubble** (size `x2A8`, damage × `x2AC`, speed × `x2B0`, max damage = shield health; `ftCo_8009370C`).
- **Shield drop:** see §J.5.
- **Guard IASA order** (`ftCo_Guard_IASA`): release → item → spotdodge → roll → grab → jump → **platform drop** last.

### J.2 Ledges
See §G.5.

### J.3 Grabs and throws
- **Grab collision** runs in phase 12 (before attacks). On success, `grab_cb` (grabber) and `grabbed_cb` (victim) run immediately (`fighter.c:Fighter_procGrabColl`).
- **Grab-escape timer** (`ftCo_CapturePulled.c:ftCo_800DA824`): `timer = percent·x368 + x354 + x358·(x35C − handicap) + x360·(x364 − port_rank)`.
- **Mashing** (`ftcommon.c:ftCommon_GrabMash`): each frame `−= grab_timer_decrement`, and `−= x3A8` per new button press or new stick quadrant change (threshold `x308`).
- **Throws:** the throw hitbox (op 0x22) is applied at release (`throw_flags_b0`, op 0x18). Throw knockback uses the fixed weight (§I.1). Grabber and victim are linked (`x1A5C`) and share hitlag.

### J.4 Item hooks the fighter core needs
- held item pointer `item_gobj`;
- pickup attributes `x294_itPickup`;
- throw/swing states (`ftCo_ItemThrow`, `ftswing.c`);
- drop-on-hit (RNG);
- item-script-driven hitboxes;
- `it_8027B4A4` for catch;
- special item states: hammer, parasol, mushrooms, star rod, bunny hood, metal box, poison.

Fighter procs tick all of the timed items (`fighter.c:Fighter_procAnim`).

### J.5 Melee-specific techniques: emergent vs explicitly coded
| Technique | Mechanism | Verdict |
|---|---|---|
| **L-cancel** | `ftCo_LandingAir.c:ftCo_LandingAir_EnterWithLag`: if the aerial set `cmd_vars[0]` (via op 0x13) and "frames since LR pressed" `x67F < xE4` (7, comm.) → `lag = max(1, (int)(lag/xE8))` (÷2, comm.). If `cmd_vars[0] == 0` (**autocancel window**), the fighter lands with `normal_landing_lag`. LR includes analog trigger > 0.3 and **Z** (Z sets LR + A with trigger 0.35 in `Fighter_procInput`). | **Explicit.** |
| **Wavedash / waveland** | Airdodge velocity = `escapeair_force · (cos θ, sin θ)` of stick angle, fixed magnitude, deadzone → 0 (`ftCo_EscapeAir.c:ftCo_80099A9C`). Decays by `escapeair_decay` per frame with no gravity (`ftCo_EscapeAir_Phys`). On floor contact → LandingFallSpecial (10 frames, comm.). **Landing converts `self_vel.x` into `gr_vel`, clamped** (`ftCommon_8007D6A4`), and the slide decays at 2× traction above walk speed (`ft_80084F3C`). Jumpsquat → airdodge on frame 1 of air gives the "wavedash". | **Emergent** from airdodge + landing-velocity conversion + the jumpsquat interrupt. |
| **Dash dance** | Dash IASA allows a re-dash in the opposite direction during the early window (`x4C`) (`ftCo_Dash.c:ftCo_Dash_IASA`). | **Explicit window**, emergent use. |
| **Dashback** | Smash turn (`frames_to_turn = 0`) then Dash on the `just_turned` frame if the stick is ≥ the dash threshold (`ftCo_Turn.c:ftCo_Turn_IASA`). | **Explicit**, with an emergent failure mode (below). |
| **Dashback failure (UCF fixes)** | Smash detection = "stick crossed 0.25 within N frames" (`active_timer`). Values under 0.28 are zeroed, so the crossing frame is the first sample outside the deadzone. If that sample lands between the deadzone and `dash_smash_stick_threshold` (a slow physical flick sampled mid-travel), Wait's IASA falls through to a **tilt turn** (`ftCo_Turn_CheckInput`). The dash can then only fire on the single `just_turned` frame and only if the smash was latched within the window (`fn_800C9C2C`). | **Emergent** from sampling + interrupt order. UCF is a code mod, not in the decomp. |
| **Shield drop** | Guard IASA checks spotdodge (stick y ≤ `x314` fresh flick) **before** platform drop (y ≤ −`x464`, `ftCo_8009A080`). A shield drop only happens if y lands between the two thresholds, or the spotdodge window has expired (`ftCo_Guard.c:ftCo_Guard_IASA`). On a GameCube stick's octagonal gate the "notches" land in that band. | Drop **explicit**; the narrow window is **emergent** from ordering + thresholds. UCF widens it. |
| **JC grab / JC up-smash / JC shine** | Jumpsquat's interrupt list includes Catch and AttackHi4 (`ftCo_KneeBend_IASA`). Shine uses character state code. | **Explicit.** |
| **Crouch cancel** | kb × `kb_squat_mul` and hitlag × `x1A0` when in Squat/SquatWait at hit time. | **Explicit.** |
| **Amsah / tech-slide** | Grounded, level < 3 → slide, no launch (§I.3), combined with ASDI down. | **Emergent.** |
| **Moonwalk, extended dashback, pivot** | Momentum-preserving dash entry (`ftCo_Dash_Enter` adds `init` when `gr_vel` opposes facing) + frame-1 turn states. | **Emergent.** |
| **Edge-cancel** | Landing states use the "teeter unless pushing" edge policy, while some land/attack states use "run off", which drops into Fall and discards landing lag. | **Emergent** from per-state coll policies (medium). |
| **Powershield reflect** | Powershield state creates a reflect bubble. | **Explicit.** |
| **SDI wiggle / QC-SDI** | Timer re-arm on each new deadzone crossing. | **Emergent.** |
| **Invisible ceiling** | Bug (§O). | **UB-like bug.** |

---

## K. Articles / projectiles / character-owned entities

- **Projectiles and articles are Items.** Examples: Fox laser, Link boomerang, Samus bombs, Peach turnips, Sheik chain, Ice Climbers' blizzard/ice/string. They are separate `Item` GObjs with:
  - their own state tables (`ItemStateTable`: anim, phys, coll callbacks);
  - their own script thread (item opcode table, §D.4);
  - their own hitboxes (6-word create), own ECB, own hitlag.
  - Owner-specific vars are in `it/itCharItems.h` (e.g. `itClimbersIce_ItemVars`, `itNesspkthundertrail_ItemVars`).
- **Spawning** happens from character C code (`ft/kinds/<char>/*.c`) when a script flag or `cmd_var` is seen, usually in `anim_cb` / `phys_cb`. There is no generic "spawn article" opcode. Each fighter's data file carries its article descriptors (`ftData.x48_items`).
- **Linking:** the item stores its owner (ownership is used for staling via `plStale_UpdateStaleMovesFromItem`, attack ratio, team). The fighter stores `item_gobj` / special-item pointers.
- **Nana** (Ice Climbers) is a **second full Fighter** (`is_sub_fighter`, kind `Ft_Kind_Nana`) driven by the CPU module in a special "follow" mode:
  - Each frame Popo's inputs are recorded into a **30-entry ring buffer**: stick/C-stick quantised to s8 (×127/×128), triggers, buttons, position, facing (`ftCo_0A01.c:ftCo_800B0918`, `CpuFighter.xFC[30]`). Nana replays them with a lag via a read pointer.
  - When she is too far away or desynced, she switches to follow AI (`ftCo_800B101C`, `ftCo_800B0E98`). Her AI level is set to `min(9, popo_percent/20)`.
  - Special cases are handled in state code (`ftCo_0A01.c` around lines 7324–7338).
- **Kirby copy abilities, Zelda↔Sheik transform:** implemented in character code by swapping state tables and data (`ft/kinds/ftKirby`, `ftZelda`, `ftSeak`). Not detailed here.

---

## L. Input processing

- **Hardware path** (`gm/gmmain.c:gmMain_8015FD24`, `sysdolphin/baselib/controller.c:HSD_PadClampCheck3`):
  - raw sticks are **circle-clamped to radius 80** (scaled by 80/r if r > 80, truncated to integers), then normalized by /80;
  - that gives **0.0125 steps**, i.e. 161 values per axis;
  - triggers are clamped and scaled to 140;
  - pads are queued (5-deep) and consumed once per game frame.
- **Deadzones** (`fighter.c:Fighter_procInput`), applied per axis independently:
  - each axis with `|v| <= 0.28` (dat) → 0, so the smallest usable value is 23/80 = **0.2875**;
  - trigger `<= 0.3` (dat) → 0.
- **Digital overrides:**
  - digital L/R → trigger = 1.0 + the virtual `LR` button;
  - analog trigger > 0 after deadzone → `LR`;
  - **Z → `LR` + `A`, trigger = 0.35** (dat). This is why Z works as a shield/L-cancel/grab button.
- **Smash / tap detection** uses "frames since the axis crossed ±0.25" timers (`active_timer.lstick.x/y`):
  - reset to 0 on the crossing frame, count up while outside (saturate at 254), 254 when inside;
  - consumers stamp them to 254 to "eat" the input.
  - The smash deadzone 0.25 is below the 0.28 deadzone, so "crossing" really means "first non-zero sample".
- **Thresholds by use:**

  | Use | Threshold | Window |
  |---|---|---|
  | Tap jump | y ≥ **0.6625** (dat) | **4** frames (dat) |
  | Relaxed tap jump (Dash/Run/TurnRun) | **0.5625** (dat) | — |
  | Dash / smash | `dash_smash_stick_threshold` (0.8, comm.) | `dash_smash_window` (2 frames, comm.) |
  | Walk | 0.18 (dat; dead because of 0.28) | — |
  | Teeter | 0.75 (dat) | — |

- **Frames-since-press counters:** A (`x67C`), B (`x67D`), XY (`x67E`), LR (`x67F`), digital L/R (`x680`), with the previous interval in `x683`/`x684`. Also frames since jump/special/etc. (`Fighter_UnkIncrementCounters_8006ABEC`).
- **C-stick:** edge-detected (`ft_0DF1.c:ftCo_800DF1C8`); zeroed in 1P modes. Aerial C-stick direction comes from `atan2` against `x20_radians`.
- **Buffering:** none, except hitlag OR-accumulation (§A.5) and the hitstun jump store (§C.4).
- **Remapping:** none in gameplay; the single-button mode strips inputs (`gm_8016B0FC`).

---

## M. Randomness & determinism

- **Generator:** one global LCG (`sysdolphin/baselib/random.c`): `seed = seed·214013 + 2531011`; `Rand = seed>>16`; `Randf = (seed>>16)/65536`; `Randi(n) = n·Rand/65536`.
- **Seeding:** seeded from `OSGetTick()` at boot (`gm/gmmain.c` around line 156). The title screen advances it over time (`gm/gmtitle.c`).
- **Shared stream.** Gameplay, CPU AI, **particle generators** (`baselib/generator.c`), SFX pitch jitter (`ft_0877.c:ft_PlaySFX`), random-SFX script ops, idle animations (`ftwaitanim.c`) and stages all draw from the **same stream**. Cosmetic events therefore perturb gameplay randomness. No explicit per-frame advance was found in the match loop.
- **Gameplay RNG:**
  - Peach turnip selection (`ftpeachspeciallw.c`);
  - Peach fsmash item (`ftpeachattacks4.c`);
  - G&W Judge (`ftgamewatchspecials.c`) and sausages (`ftgamewatchspecialn.c`);
  - Luigi misfire (`ftluigispecials.c`);
  - Kirby losing an ability (`ftkirbyspecialn.c`);
  - DamageFlyRoll animation choice (`ftCo_8008DCE0`);
  - item knock-out on hit (`Fighter_8006CDA4`);
  - item and stage spawns (`it/itspawn.c`, `gr/*`).
  - **No tripping** exists in Melee.
- **Floating point:**
  - All physics is single-precision float with PowerPC semantics (fused multiply-add, `frsqrte` in some paths).
  - Frequent `(int)` truncations in hitlag and hitstun.
  - `atan2/cos/sin` round-trips in knockback decay mean the decay is **not** an exact scalar multiply.
  - Replay-perfect determinism needs bit-exact `sinf/cosf/atan2f` equivalents. Slippi achieves this only by running the original binary (external knowledge, medium).

---

## N. Data & mod formats

- **Container:** everything is HSD archive `.dat` files (relocatable data with a symbol table; `lb/lbarchive.c`).
- **Per character** (example: `ft/kinds/ftFox/ftfox.c`, strings around line 411):
  - `PlFx.dat`, symbol `ftDataFox`: `ftData` holds common attributes (`ftCo_DatAttrs`), special attributes, **subaction table** (`Fighter_WaitAnimData`: name, anim offset/size in AJ, **script pointer**, anim flags), hurtbox defs (`x30`), ECB bones and ledge box (`x44`), SFX table, article descriptors, dynamics.
  - `PlFxNr/Or/La/Gr.dat` (costume models + matanims).
  - `PlFxAJ.dat` (all FigaTree animations, loaded on demand).
  - `PlFxDViWaitAJ.dat` etc. (demo anims).
- **Common data:** `PlCo.dat` (`ftCommonData`, all global tuning constants, the stale table, the ECB for items, etc.).
- **Items:** `ItCo.dat`; per-character articles live inside `PlXx.dat`.
- **Stages:** `GrXx.dat` (StageInfo: camera, blast zones, `MapCollData` collision, yakumono params, item data; `gr/types.h:StageInfo`) plus per-stage C callbacks (`gr/gr*.c`, `StageCallbacks`).
- **Code/data split:** state logic, physics and interrupts are **C code**. Timing, hitboxes and effects are **data scripts**. Constants are **data**.
- **Modding scene** (external):
  - **Crazy Hand** / **DAT Texture Wizard** (DTW) for `.dat` editing;
  - **HSDRaw / HSDLib** (general HSD editor);
  - **m-ex** (adds characters/stages by extending these tables);
  - **20XX** / **UnclePunch Training Mode** (Gecko code + dat patches);
  - **UCF** (Gecko code patching dashback/shield-drop input handling);
  - **Slippi** (Dolphin fork + Gecko codes, rollback netplay, replay format recording per-frame pre/post state).

---

## O. Notable quirks / UB-dependent behaviour

**Bugs / undefined-behaviour-style (candidates NOT to reproduce)**
- **Invisible ceiling glitch** (`fighter.c:Fighter_procUpdate`): when the attacker's air shield-push velocity falls below its decay threshold, the code writes `pAtkShieldKB->x = p_kb_vel->y = 0`. It zeroes the **knockback** y velocity instead of the push y. The decomp flags this as `@bug`.
- **Minimum-size ECB code** re-centres instead of enlarging (`mpColl_LoadECB_JObj`). Possibly intended; low confidence that it is a bug.
- **Tech lockout and SDI re-arm** depend on raw counter semantics (u8 saturating at 255/254).
- **Global RNG shared with particles:** cosmetic effects change gameplay outcomes.
- Many character-specific glitches (e.g. Ice Climbers desync, freeze glitches, "Black hole" / stale-pointer glitches with items) come from stale GObj pointers and memory layout. They are not audited here; search ssbwiki "Glitches" per character.

**Designed or emergent techniques players rely on** (keep them expressible)
- Wavedash/waveland, L-cancel, dash dance, moonwalk, SDI/ASDI/DI, crouch cancel and ASDI-down (Amsah), JC grab/shine, shield drop, edge-cancel, ledge-hog, meteor cancel, tech chasing (from tech lockout), multishine.
- UCF-corrected behaviours (dashback, shield-drop window) exist only because of hardware sampling. An engine should expose these as **input-policy variation points**.

---

## P. Takeaways for a shared engine

**Likely common with other Smash games** (confirm in their surveys)
- A state machine with per-state `{anim, script, input/phys/coll callbacks}` and a priority-ordered interrupt list.
- Move scripts synced to *animation* frames (rate-scaled), with hitbox create/modify/clear, IASA flag, body state and script→code variables.
- Bone-attached swept-sphere hitboxes, capsule hurtboxes, hit groups and victim lists.
- A knockback formula of the `((p/10 + p·d/20)·200/(W+100)·1.4 + 18)·KBG/100 + BKB` family; hitstun = kb × const; launch speed = kb × const with linear decay.
- Separate velocity channels (self / knockback / ground / push) summed at integration.
- Line-segment stages with floor/wall/ceiling/platform/ledge flags and joint-driven moving collision.

**Melee-distinctive (variation points)**
- **Input model:** 80-radius clamp, 0.2875 minimum, "frames since axis crossed 0.25" smash timers, Z = LR + A + 0.35 analog, digital vs analog L/R distinction (powershield, tech and airdodge need digital), OR-accumulated hitlag input as the only buffer.
- **Physics details:** double traction above walk speed; landing converts air x-velocity to ground speed (wavedash); airdodge fixed magnitude with multiplicative decay; set-not-add double-jump velocity; momentum-preserving dash entry.
- **Knockback details:** no gravity term; crouch-cancel kb and hitlag multipliers; DI = 18° × perp²; SDI per new deadzone crossing; ASDI with C-stick priority; tumble at level 3; tech lockout via press-interval; meteor-cancel lockout; aerial clank disabled vs fighters; the "L/R held" kb multiplier.
- **ECB:** bone-AABB diamond with a pinned bottom when grounded, a 10-frame bottom lock after takeoff, 6-unit sub-stepping, and per-state edge policies (run off / teeter / stop).
- **Staling:** 9-deep, no freshness bonus, reduces knockback only via percent.

---

## Summary: three most important cross-game design implications

1. **Separate "what the state machine does" from "what the script and data say", and keep both first-class.** Melee splits behaviour into C state callbacks (interrupt lists, physics, collision policy) and data scripts timed in animation frames (hitboxes, IASA, body state, `cmd_vars`), with every constant in data files.
   - The engine should expose state tables and callbacks as composable modules.
   - Scripts should run on a **rate-scaled animation clock**, with a two-way flag channel (`cmd_vars`, throw flags, interrupt flag).
   - Numeric tuning (PlCo-style common data) should be a per-game parameter set.

2. **Model the frame as ordered global phases with deferred hit resolution, and make phase order a game parameter.** Melee's results depend on a phase-major schedule: anim/script → input/interrupts → physics → map → hitbox positions → grab → attack detect → resolve. That order explains symmetric trades, grab-beats-attack, same-frame interrupts, and the hitlag input buffer.
   - Other games differ in exactly these orderings (buffer systems, shield/hit priority).
   - A shared engine needs an explicit, per-game-configurable pipeline, not implicit call order.

3. **Input handling and "emergent techniques" are rules, not UI.** Wavedash, dashback, shield drop, SDI and the tech lockout arise from specific input-sampling semantics:
   - circle clamp and deadzones;
   - crossing timers;
   - digital vs analog triggers;
   - interrupt ordering;
   - velocity carry on landing.

   To host every game faithfully (and optionally UCF-style fixes), the engine needs a **pluggable input-interpretation layer** and **per-game physics policies**, such as landing velocity conversion, friction multipliers above walk speed, jump velocity set vs add, and knockback gravity scaling (absent in Melee). These must not be hard-coded.
