# Engine survey: Smash 4 (Wii U/3DS, 1.1.7) and Smash Ultimate (13.0.x)

Scope: both games in one document, because Ultimate's engine is a direct descendant of
Smash 4's. Each section covers both and then lists the **Δ (differences)**. Neither game has a
decomp. The evidence comes from four places, strongest first for structure:

1. **Ultimate modding SDK symbols**: `skyline-smash` (the `smash` crate), `smashline`, and
   HewDraw Remix (HDR). They bind the game's own exported C++/Lua-bridge symbols, so module,
   function and constant *names* are the game's own (for example `app::lua_bind::KineticModule`,
   `FIGHTER_STATUS_KIND_*`). What those functions *do* is inferred by modders. Names: high
   confidence. Semantics: medium.
2. **Community datamined formulas**: SmashWiki, KuroganeHammer, and rubendal's calculators,
   whose code is partly transcribed from game functions.
3. **Smash 4 tooling**: Sammi-Husky's SALT/Sm4sh-Tools (ACMD and MSC formats), Sm4shExplorer.
4. **Behavioural descriptions**: SmashWiki prose, patch notes.

Confidence tags: **(H)** high, **(M)** medium, **(L)** low. Citations are bracketed keys that
resolve to URLs in the **Sources** table at the end. Repo file paths are relative to the cited
repo root. Everything was checked against repo HEADs cloned 2026-09 (skyline-smash
`bed642e`, smashline 2026-09-16, HDR 2026-07-26).

---

## A. Per-frame pipeline

**Object model (Ultimate).** Every simulated entity is a `BattleObject` with a
`BattleObjectModuleAccessor` (BOMA) that owns its modules. The categories are `FIGHTER`,
`WEAPON` (projectiles and articles), `ITEM`, `ENEMY` and `GIMMICK` [SS-const] (H). The same
module types (Status, Motion, Kinetic, Attack, Ground, …) serve every category. Items have
`ItemKineticModuleImpl`, `ItemMotionAnimcmdModuleImpl` and so on, and weapons have
`WeaponKineticEnergyGravity` [SS-cpp] (H). So the per-frame loop is uniform across object
kinds, and objects differ only in which scripts and params they are bound to (M).

**Status script "lines" (Ultimate).** A status is a bundle of callbacks, one per
`LUA_SCRIPT_STATUS_FUNC_*` slot [SS-const] (H). smashline exposes them as `StatusLine`:
`Pre, Main, End, Init, Exec, ExecStop, Post, Exit, MapCorrection, FixCamera, FixPosSlow,
CheckDamage, CheckAttack, OnChangeLr, LeaveStop, NotifyEventGimmick, CalcParam` [SL-lib] (H).
The documented order [SL-wiki] (M):
- on status entry: `PRE` sets situation, kinetic type, ground-correct mode and keep-flags.
  `INIT` then does status-specific initialisation.
- every frame: `EXEC`, then `MAIN`. MAIN usually runs setup once and then installs a per-frame
  sub-function via `sub_shift_status_main` [HDR-jsq] (H).
- on exit: `END`, then `EXIT`.

The remaining slots are inferred from names and usage (L–M):
- `EXEC_STOP` runs instead of EXEC while the object is in hitstop/hitlag ("stop" =
  `StopModule`). `LEAVE_STOP` fires when hitlag ends.
- `CHECK_ATTACK` / `CHECK_DAMAGE` are hit-event callbacks, for "I hit something" and "I was
  hit".
- `MAP_CORRECTION` runs after ground-collision correction.
- `EXEC_STATUS_POST` (`Post`) is a late per-frame hook.

**Global per-fighter frame hook.** Besides status lines there is a per-fighter "system
line", `L2CFighterCommon::sys_line_system_control_fighter`. HDR hooks it as its
"once-per-fighter-frame" (opff) entry point. Its source comment reads "runs exactly once per
every fighter loaded into a match, every frame" [HDR-opff] (H). Related lines include
`sys_line_status_system_control`, `sys_line_status_shift_control` and
`sys_line_status_end_control` [SS-common] (H names, L semantics).

**Script timing.** ACMD "game" scripts run as coroutines against the motion frame, so they
execute alongside animation advance (see D). Physics comes from summing kinetic energies (see
F). Hitboxes are placed from bone transforms after animation. Hitboxes **interpolate**
between last frame's and this frame's positions, while hurtboxes do not [W-Hitbox] (H).

**Order-sensitive facts (behavioural):**
- Clank (Ultimate): neither fighter can be hit **on the frame the clank occurs**. The winner's
  hitbox may hit on the next frame [W-Prio] (H). In Melee the stronger hit could land the same
  frame, so this is a resolution-order variation point.
- Hit versus grab (Smash 4/Ultimate): hitboxes beat grabs. The grabber takes the hit and the
  grab is released with 3% to the attacker [W-Prio] (H). Simultaneous grabs are a 50/50
  random pick in Smash 4 and cancel into a "grab parry" rebound in Ultimate [W-Prio] (H).
- Parry (Ultimate) adds extra hitlag to both sides on the same hit, so hit resolution must
  know the defender's shield state at contact time [W-PS] (H).

**Unknown:** the exact intra-frame order (input latch → status → motion/ACMD → kinetic →
ground correct → hitbox update → collision → hit resolution) for both games. Nothing public
states it. It would take a disassembly of `app::BattleObjectManager` or `FighterManager`
update, or a runtime trace with a skyline plugin that logs module calls. Smash 4 would need an
IDA/Ghidra pass over the Wii U RPX.

**Smash 4.** Same broad split. Status logic lives in per-fighter **MSC** bytecode scripts
(`.mscsb`, a stack VM with `begin/end/pushInt/call/...` opcodes). Animation-synced events live
in **ACMD** (`.bin` script tables indexed by `motion.mtable`) [SALT-msc][SALT-acmd] (H). The
per-frame order is undocumented (unknown).

**Δ:** Ultimate's lua2cpp status lines (`L2CFighterCommon::status_*`) replace Smash 4's MSC
VM. The names `lua2cpp`, `L2CValue` and `LuaModule` show that the scripts were written in Lua
and compiled to C++ [SS-common] (M). Semantically they play the same role as MSC.

---

## B. Fighter state

**Ultimate's module ownership.** Fields are spread across modules on the BOMA rather than
held in one struct. The list below shows who owns what, taken from function names in
[SS-cpp] (H names, M semantics):

| Concern | Module | Examples |
|---|---|---|
| position, facing (lr), rotation, scale | `PostureModule` | `pos`, `lr`, `set_lr`, `rot` |
| velocities | `KineticModule` + per-energy objects | `get_sum_speed_x/y`, `get_energy(id)` |
| grounded / air / ledge | `StatusModule::situation_kind` | `SITUATION_KIND_GROUND=0, CLIFF=1, AIR=2` [SS-const] |
| damage % | `DamageModule` | `damage`, `add_damage`, `reaction`, `set_damage_mul` |
| generic per-object and per-status vars | `WorkModule` | `get_int/float/flag`, `inc_int`, `count_down_int` |
| params (read-only data) | `WorkModule::get_param_*` | `get_param_float(hash40("air_accel_y"), 0)` |
| hitstop/hitlag | `StopModule` | `set_hit_stop_frame`, `is_hit`, `is_damage` |
| hurtbox state | `HitModule` | `set_status_all`, `set_whole`, `set_xlu_frame_global` |
| input | `ControlModule` | stick, buttons, command flags |
| env collision | `GroundModule` | rhombus (ECB), cliff, touch flags |

**WorkModule variable IDs** encode a data type and a lifetime in their top nibbles
[SS-const] (H, verified on many constants):
- `0x1000_00xx` is an *instance* int (`FIGHTER_INSTANCE_WORK_ID_INT_JUMP_COUNT = 0x10000002`).
- `0x1100_00xx` is a *status* int.
- `0x2000_00xx` is an instance flag. `0x2100_00xx` is a status flag.
- `0x0000_00xx` is an instance float. `0x0100_00xx` is a status float.

Instance vars persist across statuses. Status vars are cleared on status change unless named
in the PRE step's keep-flags (`FIGHTER_STATUS_WORK_KEEP_FLAG_*`) [HDR-jsq] (H). Common status
vars occupy low IDs, and character-specific ones start at about `0x0B`
(`FIGHTER_MIIFIGHTER_STATUS_WORK_ID_FLAG_100KICK_START = 0x2100000B`) [SS-const] (H).

Counts in the constant tables: 191 instance ints, 78 instance floats, 227 instance flags, and
52 generic status work IDs [SS-const] (H). Useful examples:
- `INT_JUMP_COUNT` / `INT_JUMP_COUNT_MAX`
- `INT_CLIFF_COUNT`, `INT_CLIFF_NO_CATCH_FRAME` (ledge regrab rules)
- `INT_FRAME_IN_AIR` (ledge intangibility)
- `FLOAT_DAMAGE_REACTION_FRAME` (hitstun remaining)
- `FLOAT_DAMAGE_SPEED_UP_MAG` / `MAX_MAG` (balloon knockback)
- `FLAG_DISABLE_ESCAPE_AIR` (one airdodge per airtime)

**Smash 4.** Same encoding, one generation earlier. SALT's `FighterVariable` decodes a
32-bit ID as `[4-bit DataType: Float=0, Int=1, Flag=2][4-bit Source: LA=0, RA=1,
fighter_param_common=2, fighter_param=3, …][24-bit id]` [SALT-var] (H). LA/RA (inherited from
Brawl naming) correspond to Ultimate's instance/status split, since the nibble values match
(M-H). Param reads go through the same variable namespace (sources 2+).

**Custom state (mods).** HDR adds its own `VarModule` for per-object mod variables, because
WorkModule's slots are fixed per kind [HDR-wiki-env] (H). An engine should make per-fighter
extension state a first-class concept.

**Δ:** The layout is essentially identical. Ultimate adds the instance/status float IDs for
balloon knockback and more ledge and airdodge counters.

---

## C. Action states

**Identification (Ultimate).** `FIGHTER_STATUS_KIND_*` holds 485 common statuses (0x000 to
about 0x1DF) [SS-const] (H). Examples: `WAIT=0x0`, `ESCAPE_AIR=0x22`, `ATTACK_AIR=0x36`,
`DAMAGE_FLY=0x49`, `CLIFF_CATCH=0x76`, `SPECIAL_N=0x1DC` … `SPECIAL_LW=0x1DF`.
Character-specific statuses continue after the common range: `FIGHTER_MARIO_STATUS_KIND_*`
starts at 0x1E0 and `FIGHTER_MARIO_STATUS_KIND_NUM = 0x1E3` [SS-const] (H). **Status**
(logic state) is separate from **motion** (animation kind, a hash40 such as
`attack_air_f`). One status can play several motions, and `MotionModule::change_motion`
switches animation without a status change [SS-cpp] (H).

**What a status carries.** A status carries its script lines (A) plus the PRE
configuration. The PRE step of JumpSquat calls
`StatusModule::init_settings(situation, kinetic_type, ground_correct_kind,
cliff_check_kind, …, keep_flag/int/float masks, …)`. It then calls
`FighterStatusModuleImpl::set_fighter_status_data(…, treaded_kind, …, status_attr)` for
footstool eligibility, "into door" and similar properties [HDR-jsq] (H). So a status
declares:
- its situation (ground or air),
- its **kinetic type** (a velocity-composition preset, see F),
- its ground-collision mode (for example `GROUND_CORRECT_KIND_GROUND_CLIFF_STOP`, which does
  not walk off ledges),
- whether ledge grabbing is checked,
- which work vars survive the transition.

**Transitions and interrupts.** Ultimate uses **transition terms**, which are 169
`FIGHTER_STATUS_TRANSITION_TERM_ID_*` gates such as `CONT_ATTACK_AIR`, `CONT_ESCAPE_AIR`,
`JUMP_START` and `CONT_CATCH`, plus 18 groups [SS-const] (H). Scripts enable and disable them
through `WorkModule::enable_transition_term` / `unable_transition_term`,
`enable_transition_term_group` and a separate *forbid* layer (`enable_transition_term_forbid`)
[SS-cpp] (H). A status's MAIN checks each allowed term against the input command flags
(`CMD_CAT1 & FIGHTER_PAD_CMD_CAT1_FLAG_*`) in priority order and calls
`change_status(new, clear_buffer)` [HDR-jsq] (H).

**IASA** ("interruptible as soon as") is expressed two ways. ACMD can set `CancelModule::enable_cancel` or
turn transition terms on. The **motion_list** also stores a per-motion `cancel_frame`
[SS-cpp][ML] (H). In ACMD, autocancel windows are a flag toggled on and off, for example
`WorkModule::on_flag(FIGHTER_STATUS_ATTACK_AIR_FLAG_ENABLE_LANDING)` on frame 3 and off on
frame 35 in Mario's nair [HDR-mario] (H). The landing status reads that flag and chooses
between landing lag and a normal landing. The landing lag values themselves are params
(`landing_attack_air_frame_n/f/b/hi/lw`) [SS-fp] (H).

**On status change.** The sequence is: END then EXIT of the old status, clear status work
vars (except kept ones), then PRE and INIT of the new status and the kinetic-type swap
[SL-wiki][HDR-jsq] (M). `StatusModule` offers:
- `change_status_request` (deferred, from script),
- `change_status_force` (immediate),
- `status_kind_next`, `prev_status_kind`, `is_changing` [SS-cpp] (H).

The deferred and immediate paths matter for order of operations.

**Smash 4.** MSC scripts implement status logic. ACMD has "STransID" and "STRANS_ON/OFF",
`STRANS_GROUP_ON` and `ENABLE_CANCEL` commands [SALT-cmd] (H). These are the same
transition-term concept, visible in the older script format. The buffer hierarchy (special >
shield > attack > jump > stick) is fixed [W-Buf] (H).

**Δ:** The concept is the same (status + motion + transition terms). Ultimate moves logic to
lua2cpp and adds many character statuses. Behaviour differences live in buffering (L).

---

## D. Move / event scripts (ACMD)

**Categories.** Every motion has up to four parallel script categories: **game**
(gameplay), **effect**, **sound** and **expression** (rumble and face). smashline's `Acmd`
enum is `Game, Effect, Sound, Expression` and the builder has
`game_acmd/effect_acmd/sound_acmd/expression_acmd` [SL-lib][SL-builder] (H). In Smash 4 the
same split exists as separate files (`game.bin`, `effect.bin`, `sound.bin`,
`expression.bin`) keyed through `motion.mtable` [SALT-acmd][S4T] (M). The motion_list
entry names its `game_script` plus a list of `scripts` [ML] (H). All categories run in
parallel and in sync with the animation, and only *game* affects simulation (H).

**Timing semantics (Ultimate).** Timing uses `frame(lua_state, N)`, which waits until motion
frame N, and `wait(lua_state, n)`, which waits n more frames. Commands are guarded by
`is_excute(agent)`, and `FT_MOTION_RATE` changes playback speed. All come from
`app::sv_animcmd` [SS-cpp][HDR-mario] (H names). `is_excute` is false while a script is being
fast-forwarded, for example after a motion change that inherits a frame. Commands then no-op,
but frame bookkeeping continues (M).

**Timing semantics (Smash 4).** ACMD uses `FRAME` (absolute, "synchronous timer") and `WAIT`
(relative, "asynchronous timer"). It has `Set_Frame_Speed` (frame-speed multiplier, FSM),
`Set_Loop`/`Loop_Rest`, `Goto`, `IF/ELSE/ENDIF`, `SWITCH/CASE` and `Script_End`
[SALT-cmd] (H). The binary layout is a header (endianness byte at 0x04, `ActionCount` at
0x08, `CommandCount` at 0x0C) followed by (crc32, offset) pairs per script. Commands are a
crc32 opcode plus fixed-size little- or big-endian params (3DS or Wii U) [SALT-acmd] (H).

**Command families** (Ultimate names from `sv_animcmd`, Smash 4 names from SALT):

| Family | Ultimate | Smash 4 |
|---|---|---|
| hitbox create | `ATTACK`, `ATTACK_ABS` (throws), `CATCH` (grab box) | `Hitbox`, `Extended_Hitbox`, `Special_Hitbox`, `Grab_Collision`, `Throw_Specifier/Applier` |
| hitbox modify/clear | `AttackModule::clear(id)`, `clear_all`, `ATK_POWER`, `ATK_SET_SHIELD_SETOFF_MUL`, `set_size` | `Change_Hitbox_Damage`, `Change_Hitbox_Size`, `Remove_Hitbox`, `Remove_All_Hitboxes` |
| hurtbox state | `HIT_NODE`, `HIT_NO`, `HIT_RESET_ALL`, `HitModule::set_status_all` | `Body_Collision`, `Set_Bone_Intangibility`, `Undo_Bone_Collision` |
| interrupt flags | `WorkModule::on_flag`, `CancelModule::enable_cancel` | `ON_FLAG/OFF_FLAG`, `ENABLE_CANCEL`, `STRANS_*` |
| physics | `ADD_SPEED_NO_LIMIT`, `CLR_SPEED`, `SET_SPEED_EX`, kinetic calls | `Add_Momentum`, `CLR_SPEED_ALL`, `Set_Kinetic_Handler`, `Disallow_*_Movement` |
| articles/projectiles | `ArticleModule::generate_article`, `shoot` | `GENERATE_ARTICLE`, `SHOOT_ARTICLE`, `Fire_Weapon` |
| armor / reflect | `REFLECTOR`/`SEARCH` modules, `DamageModule::set_no_reaction_*` | `Set_Armor`, `REFLECTOR`, `Search_Collision` |
| ECB | `GroundModule::set_rhombus_modify` | `MODIFY_RHOMBUS`, `GROUND_SHAPE_FLAG` |
| gfx/sfx | `EFFECT_FOLLOW`, `PLAY_SE`, `QUAKE`, `FLASH` | `Graphic_Effect*`, `Sound_Effect*`, `Screen_Tint` |

Sources: [SS-cpp] for `sv_animcmd` and the modules, [SALT-cmd] for the Smash 4 names (H).

**The hitbox record.** smashline's typed `Attack` action is the cleanest description of what
an Ultimate hitbox carries [SL-attack] (H):

`id, part (hit group), bone, damage, angle {Normal(0–360) | Sakurai=361 | RadialOutward=362
| AttackerVelocity=363 | HalfAttackerVelocity=365 | WeakAutolink=366 | StrongAutolink=367 |
Vector=368}, knockback {Fixed(fkb) | Scaling{growth, base}}, extra_hitstun, radius, shape
{Sphere | Capsule{p1,p2}}, hitlag_mul, sdi_strength_mul, shield_pushback {Off|On|Through|NoStop},
hit_direction (lr check: CheckPos/CheckSpeed/CheckLr/Forward/Backward/Part/BackSlash/Left/Right),
set_weight (weight‑independent), shield_damage {Transcendent | AdditionalDamage(f)},
trip_chance, rehit_rate, reflectable, absorbable, flinchless, disable_hitlag, direct,
target_situations {GROUND|AIR|ODD|IGNORE_DOWN}, target_categories {FIGHTER|ENEMY|ITEM|GIMMICK|
ITEM_ENEMY|FLOOR}, target_parts {BODY|ETC|LEGS|BODY_LEGS|HEAD}, friendly_fire,
collision_effect (collision_attr_* e.g. Fire, Elec, Paralyze, Bury, Sleep, Cutup…),
sound_level, sound, region (Punch/Kick/Sword/…)`

The raw `macros::ATTACK` positional form in HDR's Mario nair matches this order
[HDR-mario] (H). The in-memory `AttackData` struct names the same fields as `power, size,
vector, r_eff (kbg), r_fix (fkb), r_add (bkb), slip, stop_frame (hitlag mul), stop_delay (SDI
mul), node, target_situation/lr/part, attr, sound_*` [SS-cpp] (H).

Smash 4's `Extended_Special_Hitbox` has the same fields plus `Blockability, Reflectable,
Absorbable, Rehit, IgnoreInvuln, FacingRestrict, TeamDamage, DisableHitlag, NoGFX,
flinchless` [SALT-events] (H). SmashWiki notes that Ultimate folds the old "special hitbox"
properties into every hitbox [W-Hitbox] (H).

**Parallel threads.** Besides the four category scripts per motion, there are:
- status lines (A), which run beside the game ACMD,
- smashline "agent frame" and opff hooks (M).

---

## E. Animation

**Formats.** Ultimate uses `.nuanmb` (SSBH animation). Motions are listed per fighter and
costume folder in `motion/body/cXX/motion_list.bin` [ARC-mot][ML] (H). Smash 4 used `.omo`
animations packed in `.pac` archives, extracted with PACKManager [S4T] (H).

**motion_list (Ultimate)** has one entry per motion kind (hash40) [ML] (H):
- `game_script` (hash), `flags` {`turn, loop, move, fix_trans, fix_rot, fix_scale`, …},
  `blend_frames`, `animations[]` (name, unk),
- `scripts[]` (the category scripts),
- `extra` {`xlu_start, xlu_end, cancel_frame, no_stop_intp`}.

So some frame data lives outside scripts: intangibility windows for getups and techs, and the
cancel frame. HDR edits them via `motion_patch.yaml`, for example
`passive: extra: {xlu_end: 21, cancel_frame: 27}` [HDR-motpatch] (H).

**Root motion.** Motion-driven movement is a kinetic energy (`FIGHTER_KINETIC_ENERGY_ID_MOTION`)
with reset types such as `GROUND_TRANS`, `AIR_TRANS`, `AIR_TRANS_ANGLE` and `CLIFF_TRANS`
[SS-const] (H). The animation's translation ("trans" bone) is extracted to velocity rather
than applied as position. `MotionModule::trans_move_speed`, `set_trans_move_speed_no_scale`
and `trans_tra` expose it [SS-cpp] (H names). The `move` flag in motion_list probably marks
root-motion motions [ML] (M).

**Playback control.** `MotionModule` provides `set_rate`, `set_frame`, `end_frame`, `is_end`,
`change_motion_inherit_frame`, a secondary blend layer (`add_motion_2nd`, `set_weight`) and
partial (layered) motions (`add_motion_partial`) [SS-cpp] (H). The end of an animation is
detected by the status's MAIN polling `MotionModule::is_end` (H by usage, M as the universal
rule). ACMD `FT_MOTION_RATE` (Smash 4: `Set_Frame_Speed`) changes rate mid-move (H).

**Interpolation.** `blend_frames` in motion_list and `set_stop_interpolation` indicate that
blending between motions is data-driven. Whether blending affects hurtbox and hitbox bone
positions (and hence gameplay) is unknown (L). **Bones and hurtboxes:** hitboxes attach to a
bone (`bone`/`node`) with offsets. Hurtboxes attach per joint (`HitModule::set_status_joint`,
params `hit_data` lists) [SS-cpp][PL] (H/M).

**Δ:** The model is the same (bone-attached spheres and capsules, motion-kind-to-script
mapping). The file formats differ (omo/pac and mtable versus nuanmb and motion_list).

---

## F. Physics and movement

### The kinetic energy system (Ultimate, and the Smash 4 lineage)

Velocity is **the sum of several independent "energies"**, each with its own speed,
acceleration, max, brake and limit. They are toggled and reset by the current status's
*kinetic type*. This is the most reusable structural idea in the engine.

- **Energy IDs**: `CONTROL` (stick-driven), `GRAVITY`, `MOTION` (root motion), `STOP`
  (residual momentum and braking, for example momentum carried into a move), `DAMAGE`
  (knockback launch), `JOSTLE` (body push), `ENV_WIND`, `GROUND_MOVEMENT` (moving platforms).
  Several have `*_NO_STOP` variants that keep integrating during hitstop [SS-const] (H names;
  M on NO_STOP semantics).
- **Per-energy data**: `speed, rot_speed, enable, accel, speed_max, speed_brake, speed_limit,
  consider_ground_friction, energy_reset_type` [HDR-energy] (H, reverse-engineered struct).
  The vtable has `update, get_speed, initialize, setup_energy(reset_type, incoming_speed),
  clear_energy, set_speed, mul_accel` [HDR-energy] (H).
- **API**: `KineticModule::change_kinetic(kinetic_type)`, `enable_energy/unable_energy(id)`,
  `suspend_energy/resume_energy`, `get_sum_speed_x/y`, `add_speed`, `mul_speed`,
  `reflect_speed` (wall and ceiling bounces), `clear_speed_all`. Per-energy calls include
  `KineticEnergyNormal::set_accel/set_brake/set_stable_speed/set_limit_speed` and
  `FighterKineticEnergyGravity::set_gravity_coefficient` [SS-cpp] (H).
- **Kinetic types** are 399 presets (`FIGHTER_KINETIC_TYPE_*`: `FALL`, `DASH`, `AIR_ESCAPE`,
  `DAMAGE_AIR`, `DAMAGE_FLY`, plus per-character ones like `CAPTAIN_SPECIAL_HI`). Each says
  which energies are on and how to reset them [SS-const] (H).
- **Reset types** are per energy family. Control has `FALL_ADJUST, FLY_ADJUST, DASH,
  TURN_RUN, MOVE_GROUND, MOVE_AIR, WALL_JUMP, FREE …`. Gravity has `GRAVITY, JUMP_INITIAL,
  SUPER_JUMP_PUNCH …`. Motion has `GROUND_TRANS, AIR_TRANS …`. Stop has `AIR, AIR_BRAKE,
  ESCAPE_AIR_SLIDE …` [SS-const][HDR-control] (H).

HDR reimplements the control energy's update, which reveals the per-frame rule
[HDR-control] (H for HDR, M for vanilla fidelity):
- `accel_x = accel_add_x·sign(stick_x) + accel_mul_x·stick_x`. This is the
  `air_accel_x_add` + `air_accel_x_mul` parameter pair.
- Stick x is zeroed while `DAMAGE_REACTION_FRAME > 0` (no drift in hitstun).
- In `DASH`, the energy holds speed for `dash_speed_keep_frame`. On that frame speed is set
  to `lr·dash_speed`, or added to it if the fighter was already moving that way.

**Launch (DAMAGE energy).** Knockback × 0.03 gives the initial launch speed, which decays by
0.051 per frame along the launch direction. Air friction is disabled meanwhile, but gravity
and fall speed still apply [W-KB] (H). See I for Ultimate's speed-up.

### Movement attributes (Ultimate `fighter_param`)

From the `FighterParam` struct in [SS-fp] (H). HDR's Mario values are illustrative:
`walk_speed_max 1.125, ground_brake 0.061, dash_speed 1.62, run_speed_max 1.6,
jump_squat_frame 4, jump_initial_y ~11.9, jump_y 34, mini_jump_y 13, jump_aerial_y 33.5,
air_accel_x_mul .065, air_accel_x_add .01, air_speed_x_stable 1.0, air_brake_x .016,
air_accel_y .095, air_speed_y_stable 1.8, weight 100` [HDR-fp] (H as HDR values; vanilla may
differ).

| Area | Params |
|---|---|
| walking | `walk_accel_mul/add`, `walk_speed_max`, `walk_slow_speed_mul`, `walk_middle_ratio`, `walk_fast_ratio` |
| traction | `ground_brake` |
| dash and run | `dash_speed`, `run_accel_mul/add`, `run_speed_max` |
| jumps | `jump_squat_frame`, `jump_speed_x`, `jump_speed_x_mul`, `jump_speed_x_max`, `jump_aerial_speed_x_mul`, `jump_initial_y`, `jump_y`, `mini_jump_y`, `jump_aerial_y`, `jump_count_max` |
| air drift | `air_accel_x_mul/add`, `air_speed_x_stable`, `air_brake_x` |
| gravity and fall | `air_accel_y` (gravity), `air_speed_y_stable` (fall speed), `dive_speed_y` (fast fall), `air_brake_y` |
| hitstun-launch gravity | `damage_fly_top_air_accel_y`, `damage_fly_top_speed_y_stable` |
| mass | `weight` |
| landing lag | `landing_frame_light/landing_frame/landing_heavy_frame`, `landing_attack_air_frame_{n,f,b,hi,lw}` |
| shield | `shield_radius`, `shield_break_y` |
| body push | `jostle_front/back/weight` |
| ledge | `cliff_jump_x_speed/y` |
| walls | `wall_jump_type`, `attach_wall_type` |
| footstool | `tread_*` |
| slopes | `slope_*` |
| surface bounces | `passive_wall_*`, `passive_ceil_x_speed` |
| wind | `wind_resistance` |
| scale | `scale` |

Global tunables live in `common.prc`, for example `dash_stick_x`, `run_stick_x`,
`turn_stick_x`, `squat_stick_y`, `jump_flick_y`, `dash_speed_keep_frame`, `re_dash_frame`,
`ground_speed_limit` and `jump_initial_frame` [HDR-common] (H names).

**Smash 4** holds the same concepts in a *positional* (unlabeled) `fighter_param.bin`. The
community labels for it are: `Walk Initial Velocity, Walk Acceleration, Walk Max, Ground
Friction, Dash Initial Velocity, Dash&Run Accel A/B, Run Max, Jump Startup Frames, Jump/Hop/
Air Jump V Initial Velocity, Air Accel A/B, Air Speed, Air Friction, Gravity, Max Fall Speed,
FastFall, N/F/B/U/D-air landing lag, Weight, Number of Jumps, Soft/Hard landing lag, Size,
Shield Size, …` [S4T-fp] (H). Note the same A/B (mul/add) acceleration pairs as Ultimate.

**Quirks.**
- Ultimate **homogenises** vertical launches. Between 70° and 110° it uses
  `damage_fly_top_*` gravity and fall speed (a fixed 1.8 fall speed during hitstun) and does
  *not* add Brawl/Smash 4's gravity bonus `(g−0.075)·5` to vertical launch speed. Weight-
  independent moves are exempt [W-KB][RC-ult] (H).
- HDR clamps hitstun gravity via hooks, which shows this is a single engine hook point
  [HDR-dmg] (H).
- Launch speed caps in the calculator are ±100 horizontal, +10 up and −100 down (air), and
  ±17 on the ground [RC-ult] (M).

**Δ:** Ultimate raises mobility across the cast and adds the damage-fly-top gravity. The
energy architecture is shared.

---

## G. Environment collision

**Fighter shape.** A **rhombus** (the ECB diamond). Its API includes
`GroundModule::get_rhombus`, `modify_rhombus`, `set_rhombus_modify`, `set_rhombus_offset`,
`update_shape`, `set_shape_flag`, `get_shape_kind` and `get_circle_radius` [SS-cpp] (H).
Smash 4 ACMD has `MODIFY_RHOMBUS(_UP/_DOWN/_WIDTH)` and `GROUND_SHAPE_FLAG` [SALT-cmd] (H).
The shape is set by scripts and status rather than by per-frame bone tracking the way
Melee's ECB is (M: HDR's ECB changes are status-driven hooks).

**Stage geometry (LVD, shared by Smash 4 and Ultimate).** An `.lvd` file holds
`collisions[], start_positions[], restart_positions[], camera_regions[], death_regions[]
(blast zones), enemy_generators[], item/FS data…` [LVD] (H). A **Collision** is a polyline of
`vertices[]` and `normals[]`, per-segment **attributes**, `cliffs[]` and a `base` (the base
can bind to a model bone, so moving platforms are "dynamic" collisions) [LVD] (H).
- Segment attributes include material (Rock/Grass/Ice/… 44 kinds), `upper/under/left/right`
  (floor, ceiling and wall classification), `throughable` (drop-through), `cloud`,
  `hang_l/hang_r` (grabbable from the left or right), `not_attach`, `breakable`,
  `immediate_relanding_ban` and `virtual_hit_line_*` [LVD] (H).
- A **cliff** (ledge) is `pos, lr, line index` [LVD] (H).

**Fighter-side ground API.** `GroundModule` provides:
- `is_touch`, `ground_touch_flag`, `get_touch_normal`, `attach_ground`/`detach`,
  `pass_floor`, `set_passable_check`,
- `is_ottotto` (teeter check), `is_near_cliff`, `can_entry_cliff`, `entry_cliff`,
  `hang_cliff_pos`, `leave_cliff`, `set_cliff_check`,
- `ray_check*`, `correct` with `GROUND_CORRECT_KIND_*` [SS-cpp] (H).

A status chooses its ground correct kind in PRE, for example `GROUND_CLIFF_STOP` (stop at
ledges) versus plain ground (run off) [HDR-jsq] (H). That gives teetering and run-off
behaviour per status instead of globally.

**Ledge grab boxes.** Per fighter `cliff_hang_data` (for example `p1_y`) in the fighter's
`vl.prc` [HDR-vl] (H). There are front and back boxes, and the back range is 40% smaller.
Fighters auto-grab unless holding down [W-Edge] (H).

**Unknown:** Ultimate's exact ground/air transition thresholds and slope rules, and Smash 4's
equivalents. Param names like `slope_top_angle_max` exist [SS-fp], but no values or behaviour
are documented.

**Δ:** The LVD format is shared across Smash 4 and Ultimate (one crate handles both) [LVD]
(H). The main behavioural difference: shield and shield-pushback no longer cause edge
slipping from Smash 4 on [W-Shield] (H).

---

## H. Hitboxes / hurtboxes

**Shapes.** Spheres and capsules. Hitboxes **interpolate** (sweep) from the previous frame's
position, while hurtboxes do not [W-Hitbox] (H). The `ATTACK` offset `x2,y2,z2 = None` means
sphere; setting them gives a capsule [SL-attack][HDR-mario] (H).

**Hit groups.** The `part` field lets hitboxes with different parts hit the same target in
one move (multi-hit on the same frame). `id` ranks priority within a part, with the lowest
id connecting [W-Hitbox][SL-attack] (H). Rehit uses `rehit_rate` (in frames). Hit history
is kept per attack group, and `AttackModule::clear_inflict_kind_status` and
`HIT_RESET_ALL` reset it [SS-cpp] (M).

**Clank and priority (Smash 4/Ultimate)** [W-Prio] (H):
- Ground attacks clank. The 9% priority range decides who rebounds.
- Rebound frames are `floor((d+4)·15/8)` in Smash 4. Ultimate uses the stronger hitbox's
  damage for both fighters, capped at 58.
- Aerials don't clank with ground attacks.
- Transcendent hitboxes never clank. Ultimate 9.0.0 made many rapid jabs transcendent.
- Ultimate's `ShieldSetoff::Through` means "clang but no rebound" [W-Hitbox][SL-attack].

**Hurtbox states.**
- `HIT_STATUS_NORMAL=0, INVINCIBLE=1, XLU=2 (intangible), OFF=3` [SS-const] (H).
- Whole-body state: `HitModule::set_whole`, `set_xlu_frame_global`,
  `set_invincible_frame_global`.
- Per-part state: `set_status_joint` [SS-cpp] (H).
- Armor and knockback resistance: `DamageModule::set_no_reaction_mode_status`,
  `set_no_reaction_damage_power`. "Knockback resistance is subtracted after all other
  calculations" [W-KB] (H).

**Collision kinds** are a bitmask: `ATTACK=0, HIT=1, SHIELD=2, REFLECTOR=3, ABSORBER=4,
SEARCH=5, GRAB=6` [SS-const] (H). Shields, reflectors, absorbers, search boxes (proximity
triggers) and grab boxes are all "collisions" of different kinds in one system. Each has a
module: `ShieldModule`, `ReflectorModule`, `AbsorberModule`, `SearchModule`, `CatchModule`
[SS-cpp] (H). Special shields (counters and reflect-shields) come from per-fighter
`*_shield_data_offset1/2, size` params [PL] (H).

**Δ:** Ultimate merges "special hitbox" properties into every hitbox. It adds a
`target_situations` option to skip prone targets, negative shield damage, and a per-hitbox
shieldstun multiplier [W-Hitbox][W-SS] (H).

---

## I. Damage, knockback, hit reactions

### Knockback (both games)

`KB = ((((p/10 + p·d/20) · 200/(w+100) · 1.4) + 18) · s + b) · r` [W-KB] (H)

- `p` is the target's percent **after** the hit.
- `d` is the damage including **0.3×** of the stale factor: `d·(1 − (1−S)·0.3)` for the
  scaling term.
- `w` is weight (100 if weight-independent).
- `s` is knockback growth/100 and `b` is base knockback.

The vs-mode transcription by KuroganeHammer and rubendal is
`((((p+d·S)/10 + (p+d·S)·d·(1−(1−S)·0.3)/20)·1.4·200/(w+100) + 18)·kbg/100 + bkb)·r·rage`
[KH][RC-ult] (H).

Set (fixed) knockback substitutes `d = fkb, p = 10`
(`((1+fkb/2)·200/(w+100)·1.4+18)·kbg/100 + bkb`). It ignores staling. In Ultimate it also
ignores rage. It still depends on weight [W-KB][RC-ult][W-Rage] (H).

Factors in `r` [W-KB][W-CC][W-Rage] (H):
- launch rate (0.5–2.0),
- crouch cancel **0.85×** (both games),
- smash-charge interruption **1.2×** (Smash 4 only, removed in Ultimate),
- buried 0.7× (Smash 4 only),
- rage: Smash 4 `1 + (p−35)/115·0.15` (≤1.15×). Ultimate `1 + (p−35)/115·0.10` (≤1.10×),
  no longer on set knockback. The range is 35–150% attacker damage in both.

Bounces off surfaces cut knockback: 20% in Smash 4, 5% in Ultimate [W-KB] (H).

**Ultimate damage multipliers:** 1v1 with items off gives **1.2×** damage from all sources
[DD] (H). Short-hop aerials deal 0.85× damage [W-SS][RC-ult] (H). The smash charge max
multiplier is 1.4× over 60 frames, as `1 + frames/150` [RC-ult] (M).

### Staling

The queue holds the last **9** connected moves. The reductions per slot are:
- Smash 4: `0.08, 0.07594, 0.06782, 0.06028, 0.05274, 0.04462, 0.03766, 0.02954, 0.022`.
- Ultimate: `0.09, 0.08545, 0.07635, 0.0679, 0.05945, 0.05035, 0.04255, 0.03345, 0.025`.

`S = 1 − Σ` and the freshness bonus is **1.05×** when the move is not in the queue. Ultimate
**stales on shield hits** at 0.85× of the slot factor, and items no longer enter the queue
(battering items excepted) [W-Stale][RC-ult] (H).

### Launch angle and DI/LSI

- **Sakurai angle (361):** 0° under 60 KB, rising to 38° at 88+ KB on grounded targets.
  Aerial targets get about 38° (0.663 rad) [RC-ult] (M).
- **DI:** the maximum deviation is **0.17 rad (~9.74°)** in both games. The deflection is
  proportional to the perpendicular component of the stick against the launch vector
  (`|X·ly − Y·lx|/|l|`). DI needs tumble. Stick values are normalised with deadzones in the
  calculator [W-DI][RC-ult] (H formula, M for Ultimate's exact stick normalisation).
- **LSI** (Smash 4 from 1.0.0, and Ultimate) multiplies launch speed by up to **1.095×**
  (stick up) and down to **0.92×** (stick down). From Smash 4 1.0.4 there is no LSI when the
  angle is in (65°,115°) or (245°,295°). Only on tumbling knockback [W-DI][RC-ult] (H).
- `damage_fly_correction_max` is the Ultimate common param name for the DI angle [HDR-dmg]
  (H).

### SDI / ASDI

- Smash 4: **2 units** per SDI pulse (down from 6). ASDI is 1.33 units. The hitbox multiplier
  is `stop_delay` (for example 2.5× on Bayonetta moves) [W-SDI] (H).
- Ultimate: 2 units per pulse, with a **4-frame lockout between pulses** (the latest input in
  that window is buffered). Every 5 consecutive hits, the next 5 hits get **1.15×** SDI.
  ASDI only works against electric, paralyze, crumple or "autoshift" moves (applied twice).
  Shield SDI is 2/3 distance and horizontal only [W-SDI] (H).
- Param names (Ultimate common): `hit_stop_delay_flick`, `hit_stop_delay_flick_mul`,
  `hit_stop_delay_flick_frame`, `hit_stop_delay_flick_max_count`, `hit_stop_delay_auto_mul`,
  `hit_stop_delay_guard_mul`, `hit_stop_delay_stick` [HDR-common][PL] (H names; HDR's values
  are modded).

### Hitstun and tumble

- Smash 4: `floor(KB·0.4) − 1`, **+1** if tumbling and **+1** if electric [W-HS][KH] (H).
- Ultimate: `floor(KB·0.4) − 1` always, plus per-hitbox **hitstun modifiers**
  (`extra_hitstun`), with a minimum of 4 frames for flinching hits [W-HS][SL-attack] (H).
- Tumble begins at KB ≥ 80 (hitstun ≥ 32). DI, LSI, tech and hitstun-cancel only apply in
  tumble [W-KB][W-Tumble][RC-ult] (H).
- **Hitstun cancel** (both games): airdodge after 40 frames if the current launch speed is
  below 2.5, aerial after 45 frames if below 2.0 [W-HS][RC-ult] (H).

**Ultimate "balloon knockback" (damage fly speed-up).** Tumbling launches that are not set-
knockback play back faster at first, which compresses hitstun. The transcription of
`L2CFighterCommon::FighterStatusDamage_init_damage_speed_up` [BH-gist][RC-ult] (H) is:

```
faf  = hitstun + 1
mag  = lerp(1, max_mag=6, clamp((faf − 30)/(80 − 30), 0, 1))   // damage_fly_speed_up_reaction_frame_min/max
if angle in (45°, 135°]: mag *= lerp(1, angle_rate/100 (=1.0), closeness-to-90°)  // angle_base 90, min_max_angle 45
per frame: ratio = (faf_last·(1−end_rate) − frame)/(faf_last·(1−end_rate) − faf_last), end_rate = 0.70
           mag_now = clamp(ratio,0,1)·mag;  frame -= max(mag_now, 1)
```

Params: `damage_fly_speed_up_{reaction_frame_min, reaction_frame_max, max_mag, angle_base,
min_max_angle, angle_rate, end_rate}` [PL] (H). Because the curve saturates at an FAF of 80,
effective hitstun above 200 KB grows at `(KB−200)·0.25` [W-HS][DD] (H).

### Hitlag (hitstop)

- Smash 4: `floor(floor((d·0.3846154 + 5)·h·e)·c)`. `e=1.5` for electric, `c=0.67` for the
  crouching victim, cap 30 (20 when crouch-cancelling). From 1.1.0 a hitlag multiplier above
  1 is scaled by 0.8 on shield hits (minimum 1) [W-HL][KH] (H).
- Ultimate: `floor(floor(floor((d·0.65 + 6)·h·e·s)·p)·c)`. `s=0.67` on shield. `p` is a
  player-count factor running from 1.0 (2 players) to 0.75 (8 players), in steps
  `1, .925, .862, .8116, .77464, .752464, .75`. Crouch 0.67 applies to **both** sides. Cap
  30 [W-HL][RC-ult] (H). rubendal places `p` inside the bracket (`d·0.65·p + 6`), so the
  exact placement is uncertain (M).
- Parry (Ultimate): on direct melee hits the attacker gets +14 extra and the defender +11
  extra hitlag [W-PS][RC-ult] (H).

### Shieldstun and shield damage

- Smash 4 from 1.1.1: `floor(d·0.58·i·p + 2)`. `i=0.5` for indirect/projectile hits and
  `p=0.66` for a perfect shield. Before 1.1.1 it was `floor(floor(d·1.3+2)·0.3)` [W-SS] (H).
- Ultimate: `floor(0.8·d·t·m·proj + 2)`. `t` is 0.725 for smash attacks, 0.33 for aerials
  (not grab aerials or landing hits) and 1 otherwise. `m` is the per-hitbox shieldstun
  multiplier. `proj` is 0.29 for projectiles, dropped if `t` or `m` ≠ 1. The cap is 60
  [W-SS][RC-ult] (H).
- Shield damage multiplier is 1.19× in both games. Pushback is `(shieldstun+2)·0.09` in
  Smash 4 1.1.1+ and `(shieldstun+1)·0.09` in Ultimate, with max 1.3 and 0.15× on a perfect
  shield [W-Shield] (H).

### Techs, meteors, armor

- Ultimate can't tech a surface if launch speed is too high. A ceiling bonk gives a one-time
  3-unit lateral shift [W-SDI] (H).
- Tumble floor bounces need total launch speed ≥ 0.8 in the calculator's model [RC-ult] (M).
- Meteor-cancel behaviour for these games: unknown.
- Armor: `DamageModule::set_no_reaction_mode_status` / `set_no_reaction_damage_power`
  [SS-cpp] (H names).

**Δ summary:**
- hitlag: 0.3846d+5 → 0.65d+6 and multi-player scaling;
- rage: 1.15 → 1.10;
- stale-on-shield;
- balloon knockback;
- vertical-launch gravity homogenisation;
- per-hitbox hitstun and shieldstun modifiers;
- SDI lockout and ramp;
- crouch cancel now also shortens attacker hitlag.

---

## J. Other core systems

**Shields** [W-Shield] (H):

| | Smash 4 | Ultimate |
|---|---|---|
| max HP (effective) | 50 (42.02) | 50 (42.02) |
| depletion per frame | 0.13 | 0.15 |
| regeneration per frame | 0.08 | 0.08 |
| HP after shield break | 25 (50%) | 37.5 (75%) |
| minimum hold | 11 frames (13 before 1.1.4) | 3 frames |
| shield drop lag | 7 frames | 11 frames |
| size | `(HP/50)·0.85·1.05+0.15` | `(HP/50)·0.85+0.15` |

Shield platform-drop exists in Smash 4 and was removed in Ultimate. In Ultimate, shield-grab
startup after shieldstun is 4 frames longer. Rolling out of long blockstrings (at least 10
hits) is allowed from Smash 4 1.1.3 ("shieldstun canceling") [W-SS] (H).

**Perfect shield / parry** [W-PS] (H):
- Smash 4: shield within the first **3 frames** of raising it. No shield damage, about 0.15×
  pushback, 0.66× shieldstun, and "powershield canceling" (any action out of shield).
- Ultimate: **release** the shield. The window is the first **5 frames of the 11-frame drop
  animation**, after at least 3 frames of shield, so the earliest parry is about 4 frames
  after raising. The parry area is always full-shield size. Hitlag bonuses are as in I.
  Canceling into any action is allowed.

The param names include `just_shield`, `continue_just_shield_count` and
`guard_damage_just_shield_disable_frame` [PL] (H names).

**Ledges** [W-Edge] (H):
- **Ledge trump (from Smash 4):** grabbing an occupied ledge pops the holder off into a
  vulnerable state. Ultimate has `CLIFF_ROBBED`, reimplemented in HDR
  `general_statuses/cliffrobbed.rs` [HDR] [W-EG] (H).
- **Ledge intangibility (both games):**
  `60·(a/300) + (44 − p/120·44)` frames, with `a` = airtime (max 300) and `p` = percent
  (max 120). It is granted after the 19-frame grab animation. The range is 23–123 [W-Edge]
  (H). KuroganeHammer's Smash 4 version is `floor(a·0.2 + 64 − p·44/120)` ("24–124"), which
  is the same curve with different indexing [KH] (M).
- **No intangibility on regrab** without landing or being hit (Smash 4 and Ultimate).
- After being hit, a fighter cannot grab ledges for 55 frames (Smash 4)
  (`INT_CLIFF_NO_CATCH_FRAME`, `damage_cliff_no_catch_frame`) [W-Edge][SS-const][PL] (H).
- **Ultimate additions:**
  - a maximum of **6 grabs** per airtime, reset by landing or hitstun (`cliff_max_count`);
  - getup-option intangibility is ×0.8 after the first regrab, ×0.5 after the second, then
    none;
  - the grab animation slows on successive regrabs;
  - a hang limit of 6.5 s.

  Intangibility ends as soon as the fighter drops. There is a "2-frame punish" window before
  intangibility starts (Smash 4 onward) [W-Edge] (H).

**Air dodge** [W-AD] (H):
- Smash 4: neutral only, 28–34 frames total, 21 frames of landing lag. Any number of dodges
  per airtime.
- Ultimate: neutral (`ESCAPE_AIR`, ~49–50 frames, 10 frames of landing lag) and
  **directional** (`ESCAPE_AIR_SLIDE`, >60 frames, 11–19 frames of landing lag, with a
  slingshot start). **One per airtime** (`FLAG_DISABLE_ESCAPE_AIR`), reset by landing, being
  hit or grabbing a ledge. **Dodge staling** reduces intangibility and slide distance.
  Durations are normalised so every fighter falls about the same distance. Ledges can be
  grabbed after frame 24 of a directional dodge.
- Params include `escape_air_slide_speed/distance/stiff_frame/hit_xlu_frame/
  penalty_*/landing_speed_max/end_speed` [PL] (H names).

**Grabs and throws.** A grab is a `CATCH` collision (Smash 4: `Grab_Collision`). Throws are
`ATTACK_ABS` (Smash 4: `Throw_Specifier` / `Throw_Applier`). The victim is linked through
`CaptureModule`, `CatchModule` and `LinkModule` [SS-cpp][SALT-cmd] (H). Grab release,
pummel and weight-dependent throw timing are unknown for Ultimate. rubendal notes the Smash 4
weight-dependent throw formula is "Not used in Ultimate" [RC-ult] (M).

**Items (fighter hooks).** Fighter-side hooks go through `ItemModule` (have, throw, attach).
The per-status transition group check `sub_transition_group_check_ground_item` sits in status
MAIN. Items are separate BattleObjects [SS-cpp][HDR-jsq] (H).

---

## K. Articles / projectiles / character-specific entities

**Ultimate.** **Weapons** (`WEAPON_KIND_*`, 617 kinds) are full BattleObjects with their own
status, ACMD, kinetic and param sets. For example `WEAPON_KIND_MARIO_FIREBALL=0x15`,
`PIKMIN_PIKMIN=0x9D` and `ROSETTA_TICO=0xE6` (Luma) [SS-const] (H).

- **Ownership:** the owner manages them via `ArticleModule`: `generate_article`, `shoot`,
  `change_status`, `change_motion`, `is_exist`, `get_num`, `remove`, `set_visibility`
  [SS-cpp] (H).
- **Children** read parent state via `LinkModule`: `get_parent_object_id`,
  `get_parent_lr`, `get_parent_motion_frame`, model-constraint joints [SS-cpp] (H). Weapon
  hitboxes carry `indirect` info for ownership, staling and damage attribution
  (`AttackModule::set_indirect_info`) [SS-cpp] (H).
- **Specializers:** per-character C++ helpers (`FighterSpecializer_Pikmin`, `_Inkling`,
  `_Pickel` (Steve), `_Brave` (Hero), …) and `WeaponSpecializer_*` hold unique systems such as
  ink, Minecraft materials and MP [SS-cpp] (H).
- **Nana:** Nana is a **separate fighter kind** (`FIGHTER_KIND_POPO=0x4B`,
  `FIGHTER_KIND_NANA=0x4C`).
- **Pokémon Trainer:** `FIGHTER_KIND_PTRAINER=0x72` is a separate fighter from the
  individual Pokémon kinds [SS-const] (H). So "puppet" partners are modelled as fighters or
  weapons linked by LinkModule, not as a special case (M).
- Luma uses a reduced hitstun factor (0.27× knockback) when only Rosalina is hit
  [W-HS][RC-ult] (H).

**Smash 4.** Articles are spawned from ACMD (`GENERATE_ARTICLE`, `SHOOT_ARTICLE`,
`Set_Remote_Article_Action`, `Article_Visibility`) [SALT-cmd] (H). This suggests the same
owner-to-article model. Per-article script files are presumably handled by FITD's `-m` and
motion tables (L).

**Mods.** smashline allows **cloning** fighters and weapons (`src/cloning/fighters.rs`,
`weapons.rs`) and registering new agents by hash [SL] (H). The engine's agent registry is
keyed by name hashes, which makes adding entities data-driven.

---

## L. Input processing

- **Command flags ("cat" flags):** input is interpreted into several categories of command
  bitflags (`CMD_CAT1…`, `FIGHTER_PAD_CMD_CAT1_FLAG_ATTACK_HI4`, `_CATCH`, `_SPECIAL_HI`, …).
  Statuses check these rather than raw buttons [HDR-jsq][SS-const] (H). Each command flag
  has a **life** counter (`ControlModule::get_command_life`,
  `set_command_life_extend`), which is the buffer [SS-cpp] (H).
- **Buffer:** 10 frames in Smash 4 and **9** in Ultimate. The common-param name is
  `precede` (plus `precede_extension`) [W-Buf][HDR-common] (H/M). The Smash 4 hierarchy is
  special > shield > attack > jump > stick, so stick and button can't both be buffered
  [W-Buf] (H).
- **Hold buffer (Ultimate):** an input held through the end of an animation fires when the
  buffer window starts. Full-hop aerials can't be buffered, since an aerial during
  jumpsquat always gives a short hop [W-Buf] (H). HDR's InputModule separates *tap* buffer
  and *hold* ("persist") buffer lifetimes per command [HDR-input] (H), which is a clean
  decomposition.
- **Tap and smash detection:** "flick" windows (`get_flick_x/y`, `jump_flick_y`,
  `escape_flick_y`, `dash_s4_frame`) and stick thresholds (`dash_stick_x`, `run_stick_x`,
  `turn_stick_x`, `squat_stick_y`, `escape_stick_y`) [SS-cpp][HDR-common] (H names).
- **Stick normalisation (calculator model):** raw ±128 (or ±120) with a ±24 deadzone. DI
  angles within 11° of the cardinals snap to them [RC-ult] (M; it may be Smash 4 3DS-derived).
- **Remapping:** Ultimate has per-player button mappings (`gc_l`, `gc_r`, …) and a
  `substick_parameter` table [HDR-controls][HDR-romfs] (M).
- **Multiple controller types** (GC, Pro, Joy-Con). Hardware-specific handling is unknown
  beyond the existence of `ControllerStyle` in HDR code (L).

---

## M. Randomness & determinism

- **Replays** in both games save *inputs + random seed + rules* and re-simulate. They break
  across patches [W-Replay] (H). The simulation must therefore be deterministic per version
  (H). Online play is lockstep delay-based and requires the same property (M, general
  knowledge; no source found).
- **Gameplay RNG sources:** `WorkModule::rnd_int/rnd_float` [SS-cpp] (H); ACMD `IS_RANDOM`
  [SS-cpp] and `Chance` [SALT-cmd] (H); per-hitbox trip chance (`slip`); Smash 4
  simultaneous-grab tie → random [W-Prio] (H); Smash 4 reeling giving random tech-lockout
  [W-Tumble] (H).
- **Precision:** damage and knockback values are single-precision floats from Smash 4 on
  [W-Hitbox] (H). The hitlag, hitstun and shieldstun formulas floor at specific points,
  listed in I. The ordering of floors matters (M).

---

## N. Data & mod formats

**Ultimate.**
- **Archive:** `data.arc` (path-hashed). ARCropolis mounts `sd:/ultimate/mods/<mod>/…` or a
  legacy `rom:/arc/` overlay as the archive root. Files replace by path. Conflicts are
  logged to `conflicts.json` [ARC-usage] (H). Per-mod `config.json` keys (`new-dir-files`,
  `share-to-vanilla`, `share-to-added`, `new-shared-files`, `unshare-blacklist`,
  `preprocess-reshare`) handle added directories and costume slots, and file sharing
  between fighter slots [ARC-cfg] (H).
- **Params:** `.prc`, `.stprm` and `.stdat` share one format, a tree of typed nodes (Bool,
  I8…U32, Float, Hash40, String, List, Struct) keyed by **hash40** [PRC][ARC-prc] (H).
  **hash40** = `(len << 32) | crc32(str)` [SS-lib] (H). Names are recovered from a community
  list of 93,035 labels [PL] (H).
  - `fighter/common/param/fighter_param.prc` holds `fighter_param_table`, one struct per
    fighter.
  - `common.prc` holds global tunables.
  - per-fighter `param/vl.prc` holds `param_special_*`, `cliff_hang_data`, `hit_data`
    (hurtboxes) and shield data [HDR-fp][HDR-vl][PL] (H/M).
  - ARCropolis applies **patches** (`.prcx` binary diff or `.prcxml`) so multiple mods can
    edit one file [ARC-prc] (H).
- **Motion lists:** `motion_list.bin`, patched at runtime via `motdiff`/YAML (ARCropolis
  3.9+) [ARC-mot][ML] (H).
- **Audio:** `nus3audio` patching [ARC-nus] (H).
- **Stages:** `.lvd` [LVD] (H).
- **Code mods:** **Skyline** loads `.nro` plugins from
  `sd:/atmosphere/contents/01006A800016E000/romfs/skyline/plugins/`. ARCropolis itself is a
  plugin [ARC-setup] (H). Plugins hook game functions by symbol or offset
  (`#[skyline::hook(replace = …)]`, `offset = 0x…`, `inline`) [HDR-energy][HDR-jsq] (H).
- **smashline** lets plugins replace or add ACMD scripts, status lines, per-frame callbacks
  (`on_line`), object events (`on_init/on_start/on_end/on_fini`) and new agents. It supports
  priority layering (`Low/Default/High`) and costume-slot scoping [SL-lib][SL-builder] (H).
  It can also load data-driven JSON ACMD (`SmashlineScriptV0 {agent, category, replace,
  actions[]}`) through `acmd-engine` [SL-acmd] (H).
- Decompiled vanilla ACMD for reference: [WUB-dump] (H).

**Smash 4.**
- The Wii U `dt/ls` archive is extracted by DTLS. Sm4shExplorer rebuilds patch folders for
  SDCafiine and targets v304/1.1.7 [S4T][S4E] (H).
- Fighter data: ACMD `game/effect/sound/expression.bin` plus `motion.mtable`, MSC `.mscsb`,
  and `.omo` in `.pac` [SALT-acmd][SALT-msc][S4T] (H).
- Params are **positional** `.bin`, and PARAM tooling rebuilds only about 80% of files
  [S4T][S4T-fp] (H).
- FITX decompiles and recompiles ACMD to text `.acm` for 3DS (little-endian) and Wii U
  (big-endian) [S4T] (H).
- **Frame data:** KuroganeHammer (Smash 4 and Ultimate) [KH].

**Δ:** Positional binary params become hash-keyed trees. Opcode-crc32 ACMD becomes lua2cpp
native code, patched through a symbol/offset hook runtime. The shared ideas are hashed names
for scripts and motions, and data-driven hitbox records.

---

## O. Notable quirks / UB-dependent behaviour

**Candidates not to reproduce (they come from implementation quirks):**
- Ultimate's "air dodge landing lag glitch": airdodge, then a helpless special, gives about
  ⅓ landing lag [W-AD] (H). It looks like leftover status state.
- Ultimate reeling sometimes gives +1 hitstun, "cause unknown" [W-HS] (H).
- Attacker shield pushback is uncapped, and huge damage can push the attacker offstage
  ("Kamikaze glitch"). Ultimate excludes spirit damage from this [W-Shield] (H).
- Luma's hitstun factor interacting with the new speed-up [W-HS] (H) is a design quirk, not
  UB.

**Designed or emergent techniques to keep:**
- ledge trumping, parry, directional airdodge wavedash/waveland [W-EG][W-AD] (H);
- shieldstun canceling on long blockstrings (designed from Smash 4 1.1.3) [W-SS] (H);
- hitstun canceling [W-HSC] (H);
- the Smash 4 "2-frame punish" on ledge grabs [W-Edge] (H).

**Unknown:** memory-layout glitches in these games. They are rarer than in Melee and
Brawl. SmashWiki's glitch category pages per game would answer this.

---

## P. Takeaways for a shared engine

**Common with other Smash games:**
- the same knockback formula since Melee;
- 0.4 hitstun, 0.03 launch speed and 0.051 decay (from Brawl);
- sphere/capsule hitboxes with hit groups and interpolation;
- the ECB rhombus;
- per-move script events synced to animation frames;
- a status/action state machine with interrupt gates.

**Distinctive to this lineage, needing variation points:**
1. **Velocity as a sum of named energies**, reconfigured per state by a kinetic preset. This
   generalises Melee's self/knockback velocity split and should be the core physics model,
   with each game supplying presets.
2. **Transition-term gating**: named gates enabled by scripts, checked against categorized,
   life-counted command flags. This expresses IASA, autocancel, jump-cancel and buffering
   uniformly across games.
3. **Instance- versus status-scoped work variables with keep masks**. Clearing on state change
   is explicit and data-declared.
4. **Hit-reaction knobs** per game: hitlag formula, player-count scaling, rage, staling
   table (and whether shield hits stale), balloon speed-up, vertical-launch gravity
   override, per-hitbox hitstun and shieldstun modifiers, SDI lockout and ramp, and
   parry-on-release versus press-to-powershield.
5. **Ledge policy**: trump behaviour, intangibility formula, regrab counters and penalties.
6. **Airdodge policy**: count per airtime, directional or not, staling, landing lag.

---

## Wanted pages (Smashboards blocks agents)

| Thread | Why |
|---|---|
| https://smashboards.com/threads/ultimate-buffering-system.465269/ | primary source for Ultimate's hold-buffer and 9-frame buffer; would clarify command-life semantics |
| https://smashboards.com/threads/the-specifics-of-trajectory-di.437171/ | exact DI and stick normalisation maths (Smash 4) |
| http://smashboards.com/threads/vectoring-the-replacement-to-directional-influence-in-smash-4.368780/ | origin of LSI findings, including pre-1.0.4 behaviour |
| http://smashboards.com/threads/new-mechanic-the-rage-effect.368987/ | rage discovery and validation data |
| https://smashboards.com/threads/ultimate-ground-movement-analysis-turbo-edition.392367/ | dash, run, turn and traction behaviour (the title suggests Smash 4); needed to pin down ground-movement integration order |
| http://smashboards.com/threads/1-1-4-patch-notes.430023/ and .../1-1-5-patch-notes.433162/ | Smash 4 datamined param diffs (shield, ledge and hitlag changes by version) |
| Any Smash 4 "hitlag/shieldstun/ledge intangibility formula" research threads (KH cites them) | to reconcile KH's and SmashWiki's indexing (the ledge formula's 23–123 vs 24–124) |

Also wanted, off Smashboards:
- the smashline wiki "Status Scripts" page (it returned 404 to the fetcher; seen only via a
  search snippet);
- BenHall-7's damage-speed-up gist [BH-gist] (seen only via rubendal's transcription);
- vanilla `common.prc` values dumped with labels, to replace HDR-modified values.

---

## Sources

| Key | URL |
|---|---|
| W-KB | https://www.ssbwiki.com/Knockback |
| W-HS | https://www.ssbwiki.com/Hitstun |
| W-HL | https://www.ssbwiki.com/Hitlag |
| W-Rage | https://www.ssbwiki.com/Rage |
| W-Stale | https://www.ssbwiki.com/Stale-move_negation |
| W-DI | https://www.ssbwiki.com/Directional_influence |
| W-SDI | https://www.ssbwiki.com/Smash_directional_influence |
| W-Shield | https://www.ssbwiki.com/Shield |
| W-SS | https://www.ssbwiki.com/Shieldstun |
| W-PS | https://www.ssbwiki.com/Perfect_shield |
| W-Edge | https://www.ssbwiki.com/Edge |
| W-EG | https://www.ssbwiki.com/Edgeguarding#Ledge_trumping |
| W-Buf | https://www.ssbwiki.com/Buffer |
| W-AD | https://www.ssbwiki.com/Air_dodge |
| W-CC | https://www.ssbwiki.com/Crouch_cancel |
| W-Tumble | https://www.ssbwiki.com/Tumbling |
| W-Prio | https://www.ssbwiki.com/Priority |
| W-Hitbox | https://www.ssbwiki.com/Hitbox |
| W-HSC | https://www.ssbwiki.com/Hitstun_canceling |
| W-Replay | https://www.ssbwiki.com/Replay |
| DD | https://dragdown.wiki/wiki/SSBU/Damage_&_Knockback |
| KH | http://kuroganehammer.com/Smash4/Formulas |
| RC-ult | https://github.com/rubendal/SSBU-Calculator (js/formulas.js, js/knockback.js) |
| BH-gist | https://gist.github.com/BenHall-7/fb584467c316739f123cd32994b61336 |
| SS-cpp / SS-const / SS-common / SS-lib / SS-fp | https://github.com/ultimate-research/skyline-smash (src/cpp.rs, src/lua_const.rs, src/common.rs, src/lib.rs, src/params/fighter_param.rs) |
| SL / SL-lib / SL-builder / SL-attack / SL-acmd | https://github.com/HDR-Development/smashline (crates/smashline/src/lib.rs, builder.rs; crates/actions/src/attack.rs; crates/acmd-engine/src/asset.rs; src/cloning/) |
| SL-wiki | https://github.com/blu-dev/smashline/wiki/Status-Scripts |
| HDR | https://github.com/HDR-Development/HewDraw-Remix |
| HDR-energy / HDR-control / HDR-dmg | HDR fighters/common/src/function_hooks/energy/{mod,control,damage}.rs |
| HDR-jsq | HDR fighters/common/src/general_statuses/jumpsquat.rs |
| HDR-opff | HDR fighters/common/src/opff/mod.rs |
| HDR-mario | HDR fighters/mario/src/acmd/aerials.rs |
| HDR-input / HDR-controls | HDR dynamic/src/modules/input.rs; fighters/common/src/function_hooks/controls.rs |
| HDR-common / HDR-fp / HDR-vl / HDR-motpatch / HDR-romfs | HDR romfs/source/fighter/common/param/{common,fighter_param}.prcxml; romfs/source/fighter/*/param/vl.prcxml; romfs/source/fighter/*/motion/body/motion_patch.yaml; romfs/source/param/game/ |
| HDR-wiki-env | https://github.com/HDR-Development/HewDraw-Remix/wiki/The-Environment |
| ARC | https://github.com/Raytwo/ARCropolis |
| ARC-usage / ARC-setup / ARC-prc / ARC-mot / ARC-nus | https://github.com/Raytwo/ARCropolis/wiki (Usage, Setup, Param-Patching, MotionList-Patching, NUS3Audio-Patching) |
| ARC-cfg | ARCropolis src/modfs/handlers/config.rs |
| PL | https://github.com/ultimate-research/param-labels (ParamLabels.csv) |
| PRC | https://github.com/ultimate-research/prc-rs (src/param.rs) |
| ML | https://github.com/ultimate-research/motion_lib (src/mlist.rs) |
| LVD | https://github.com/ultimate-research/lvd-rs (lvd_lib/src/lvd.rs, objects/collision*) |
| WUB-dump | https://github.com/WuBoytH/SSBU-Dumped-Scripts |
| S4T / S4T-fp / SALT-events | https://github.com/Sammi-Husky/Sm4sh-Tools (README; PARAM/templates/Fighter_Param.txt; SM4SHCommand/Events.cfg) |
| SALT-acmd / SALT-cmd / SALT-msc / SALT-var | https://github.com/Sammi-Husky/SALT (SALT/Scripting/AnimCMD/ACMDFile.cs, CMD_INFO.cs; Scripting/MSC/MSCFile.cs, MSC_INFO.cs; Scripting/FighterVariable.cs) |
| S4E | https://github.com/Deinonychus71/Sm4shExplorer |

---

## Summary: three cross-game design implications

1. **Model velocity as named, individually toggled energies, reconfigured per state.** Use
   Ultimate's `KineticModule` with the CONTROL/GRAVITY/MOTION/STOP/DAMAGE/JOSTLE/… energies
   and kinetic-type presets. This subsumes every Smash game's velocity handling: Melee's
   self/knockback/ground split, Brawl's momentum and Ultimate's damage speed-up. The
   per-game differences then become presets and energy-update rules, not engine forks.
2. **States should be declarative bundles**: situation, kinetic preset, ground-correct mode,
   keep-masks for scoped variables, named transition gates, and lifecycle hooks
   (pre/init/exec/main/exec-stop/end/exit, plus hit callbacks). Frame-synced, category-split
   scripts (game/effect/sound/expression) and a hash-keyed data layer (params, motion list)
   drive them. Both games already use this. Adopting it as the core lets older games be
   expressed as data plus a few game-specific hooks.
3. **Keep hit resolution as a pipeline of parameterised stages**:
   - knockback formula;
   - multipliers (rage, crouch, charge, 1v1 damage);
   - staling (including the shield-hit rule);
   - hitlag (formula, player-count scaling, crouch or parry sides);
   - hitstun (base, modifiers, tumble threshold, speed-up);
   - launch (0.03/0.051, gravity rules, DI/LSI);
   - SDI (distance, lockout, ramp);
   - shieldstun and pushback.

   Almost every Smash 4 → Ultimate change is a swapped constant or an added stage, so a
   stage-per-concern pipeline with per-game tables is the right variation mechanism.
