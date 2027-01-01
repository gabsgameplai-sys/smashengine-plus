// ult_status.h — Ultimate's movement statuses (ult_status.c), kinetic energies (ult_kinetic.c) and
// ground collision (ult_env.c): the pieces ult_game.c's phases call.
#pragma once
#include "ult_game.h"

// --- statuses (ult_status.c) ---
// The status's exec: its uniq process's per-frame work, before the motion advances. May change
// status (JumpSquat -> Jump).
void ult_status_exec(World *w, Entity *e);
// The status's main: transition checks after the move and the ground correction.
void ult_status_main(World *w, Entity *e);
// Setting a status up (pre: situation, kinetic type; init: motion, work) and leaving one.
void ult_status_enter(World *w, Entity *e, s32 status);
// Sonic's Homing Attack with a target (ult_ft_sonic.c; claims ult.sonic.homing-*)
void ult_sonic_homing_enter(World *w, Entity *e, s32 status);
// ult_special_command.c: Ryu's / Ken's TURN_AUTO (claim ult.ryu.turn-auto)
void ult_spcmd_opponent_refresh(World *w, Entity *e);   // Kazuya / Terry: the opponent side refreshed in every ground status (ult_special_command.c)
bool ult_spcmd_turn_auto_wait(World *w, Entity *e);
void ult_spcmd_wait_refresh(World *w, Entity *e, s32 old);
s32 ult_spcmd_place_facing(World *w, Entity *e, s32 facing);
bool ult_ryu_keeps_depth(World *w, const Entity *e);   // the attacker's jostle depth holds through the stop of a hit with a no_stop_intp motion (claim ult.w51a.stop-depth-nsi)
s32 ult_ryu_turn_redirect(World *w, Entity *e, s32 status);   // TURN -> WALK_BACK (486) for Ryu / Ken with the opponent ahead
s32 ult_pickel_n3_redirect(World *w, Entity *e, s32 status);   // Steve: an N3 (block-building) status the interpreted mining jump asks for -> the hand port's block (ult_ft_pickel.c)
void ult_ryu_exec(World *w, Entity *e);   // ult_ft_ryu.c: Ryu's / Ken's light-strong normals
void ult_ryu_weak_branch(World *w, Entity *e, u64 strong, u64 weak);
void ult_spcmd_wait_pre(World *w, Entity *e, s32 old);
void ult_spcmd_run_brake_attack(World *w, Entity *e);
bool ult_spcmd_turn_auto_enter(World *w, Entity *e, s32 status);
bool ult_spcmd_turn_auto_main(World *w, Entity *e, bool (*wait_group)(World *, Entity *));
// ult_ft_demon.c: Kazuya (claims ult.demon.*)
void ult_demon_damage_taken(World *w, Entity *e);   // Kazuya's Rage state starts at rage_damage percent
void ult_demon_rage_damage(World *w, Entity *e, f32 taken);   // the damage taken in Rage wears the pool down (claim ult.demon.rage-end)
void ult_demon_rage_whiff(World *w, Entity *e, bool rage_drive);   // sub_rage_system: a whiffed grab's 110
void ult_demon_prematch_damage(World *w, Entity *e);   // the starting percent arms Rage for the battle's start
void ult_demon_frame(World *w, Entity *e);   // the warning and the end
void ult_demon_ko(World *w, Entity *e);
// ult_meters.c: the meters the game feeds from its C++ (PB-U-METERS)
void ult_meters_damage(World *w, Entity *e, const Entity *atk, f32 taken);   // the damage event: Joker's gauge, Kazuya's rage pool
void ult_meters_percent_set(World *w, Entity *e);   // the harness's starting percent (the game's damage before the battle runs)
void ult_meters_ink(UltExt *x, f32 add, f32 cap);   // a hit left ink on the fighter (claim ult.inkling.ink-fade)
void ult_meters_spawn(World *w, Entity *e);
void ult_meters_frame(World *w, Entity *e);
void ult_meters_after_main(World *w, Entity *e);
void ult_meters_status(World *w, Entity *e, s32 old, s32 status);
void ult_meters_at_go(World *w, Entity *e);   // (GO: Banjo's feathers shown)
f32 ult_info_standing(const World *w, const Entity *e);   // the fighter information's standing float (+0x370): Lucario's aura and Joker's handicap read it; the stock rule's, 0 without rules (claim ult.info.standing)
void ult_meters_hit(World *w, Entity *atk, const Entity *vic, f32 dealt, bool shield);   // the attacker's own hit handler: Little Mac's KO Meter, Cloud's Limit Gauge
void ult_cloud_limit_charge(World *w, Entity *e);   // the down special's charge frame (event 0x22fdcf904a of SPECIAL_LW_CHARGE's sub status)
f32 ult_cloud_limit_fp_mul(const World *w, const Entity *e, u64 h);
u64 ult_cloud_limit_motion(const Entity *e, u64 kind);
bool ult_cloud_limit_special(const Entity *e);   // LIMIT_BREAK_SPECIAL: his specials and their weapons are the Limit versions   // a special's motion under LIMIT_BREAK_SPECIAL: its "_lb" twin   // Limit Break's light weight table (power_up_limit_break)
void ult_demon_target_hit_status(World *w, Entity *e);   // the Rage Drive's ground script sets the held fighter's hit status in its own tick
bool ult_demon_shut_turn(World *w, Entity *e);   // Wait facing the opponent: no TURN / TURN_DASH, the lifted loop walks back
// ult_ft_demon.c: Kazuya's back dash term (claim ult.demon.walk-back-dash): -1 = not applicable, else the CONT_TURN_DASH term's answer
int ult_demon_turn_dash_term(World *w, Entity *e);
// ult_ft_kamui.c: Corrin's air Dragon Lunge sticks into the floor (claim ult.kamui.lance-floor)
void ult_kamui_lance_floor(World *w, Entity *e);
void ult_kamui_pierce_hit(World *w, Entity *e);           // the lunge's stab pins its victim: TO_PIERCE on (claim ult.kamui.pierce)
bool ult_kamui_pierce_linked(World *w, const Entity *e);   // LINK_NO_KAMUI_PIERCE: the pinned fighter is on Corrin's lance
bool ult_kamui_pierce_stop_end(World *w, Entity *e);       // the stab's stop ran out: into KAMUI_PIERCE
void ult_kamui_pierce_tick(World *w, Entity *e);           // KAMUI_PIERCE's first record: 1.0 nearer Corrin
// ult_ft_demon.c: Kazuya's air special flags are given back on the floor (claim ult.demon.air-special-flags)
void ult_demon_ground_flags(World *w, Entity *e);
// ult_ft_demon_hold.c: Kazuya's Demon Slayer / Rage Drive hold (claim ult.demon.dive-hold)
void ult_demon_link_event(World *w, Entity *h, u64 kind, u64 motion);   // a link event on LINK_NO_CAPTURE: the held fighter's motion, the throw
void ult_demon_hold_offset(const World *w, const Entity *v, const f32 full[3], f32 out[3]);   // the node-frame offset of the held fighter
void ult_demon_hold_begin(World *w, Entity *h, Entity *v, Vec3 prev);   // the catch: the constraint begins where the fighter stood
bool ult_thrown_node_frame(const World *w, const Entity *e, f32 m[3][3]);
bool ult_thrown_rot_active(const World *w, const Entity *e);   // (the thrown fighter's Rot joint is on the thrower's throw joint this tick)
bool ult_demon_held_stop(World *w, Entity *v);
s32 ult_edge_flash_stop(World *w, Entity *victim, s32 attacker, s32 credit);   // Scintilla's flash on the fighter the counter slowed
bool ult_demon_hold_air(const World *w, const Entity *e);   // Kazuya's ground impact statuses before the hop: the situation stays AIR
bool ult_demon_rage_on(const World *w, const Entity *e);   // Kazuya in the Rage state   // the held fighter stands in the holder's catch stop
void ult_sonic_homing_setup(World *w, Entity *e, f32 sp_out[2]);
bool ult_sonic_target(World *w, Entity *e, f32 *tx, f32 *ty);   // (the marker article's place: ult_article_props.inc)
void ult_sonic_homing_tick(World *w, Entity *e);
void ult_sonic_spin_charge_tick(World *w, Entity *e);   // wave 33h: Sonic's Spin Charge rotation speed
void ult_status_exit(World *w, Entity *e, s32 status, s32 next);
// sub_wait_ground_check_common: the ground groups (catch, escape, guard, attack, jump, move); true if
// one requested a status.
bool ult_ground_checks(World *w, Entity *e);
bool ult_attack_groups(World *w, Entity *e);
bool ult_dodge_attack_cancel(World *w, Entity *e);
bool ult_dodge_cancel_open(World *w, Entity *e);
bool ult_dodge_cancel_checks(World *w, Entity *e, bool *handled);
bool ult_escape_roll_check(World *w, Entity *e);
// The rest of the common moveset's entry checks (frontend play; ult_attack.c): tilts and up/down smashes
// on the ground, an aerial or the air dodge in the air, the dash attack or up smash out of Dash / Run,
// the down tilt crouching. True when they changed the status.
bool ult_more_ground_attacks(World *w, Entity *e);
// Whether the fighter has an animation for a motion kind (by name). The attack statuses play the common
// kinds; a fighter whose move is another (Meta Knight's jab, Ryu's and Ken's light/strong jabs) doesn't
// enter the status, instead of standing in a motion that never ends. Mario and Fox have every one.
bool ult_has_motion(World *w, Entity *e, const char *name);
bool ult_air_attack_group(World *w, Entity *e);
// The aerial the stick picks (0 n, 1 f, 2 b, 3 hi, 4 lw; ult_attack.c).
s32 ult_attack_air_kind(World *w, Entity *e);
bool ult_dash_attack_group(World *w, Entity *e);
bool ult_squat_attack_group(World *w, Entity *e);
// The motion a finished wait picks next (sv_fighter_util::switch_wait_motion; a draw, or the harness's table index).
u64 ult_wait_pick(World *w, Entity *e);
// change_status(kind, false) from a status's main (processed at the end of this main).
void ult_request_status(Entity *e, s32 status);
// The hit aspect's statuses (ult_attack.c): false when the status isn't one of them.
bool ult_attack_enter(World *w, Entity *e, s32 status);
bool ult_attack_exec(World *w, Entity *e);
bool ult_attack_main(World *w, Entity *e);
bool ult_cancel_enabled(World *w, Entity *e);
void ult_special_xlu(World *w, Entity *e);   // a special's motion-list intangibility window (ult_attack.c)
void ult_kinetics_no_stop(World *w, Entity *e);   // the energies a hit stop doesn't hold (ult_kinetic.c)
// The air dodge's once per airtime (FIGHTER_INSTANCE_WORK_ID_FLAG_DISABLE_ESCAPE_AIR): allowed now; given back
// (the ground, a ledge, a hit).
bool ult_escape_air_allowed(const Entity *e);
void ult_escape_air_restore(Entity *e);
void ult_escape_used_add(World *w, Entity *e, s32 old);   // the dodges' staleness (ult_attack.c)
void ult_escape_used_tick(World *w, Entity *e, UltExt *x);
f32 ult_shield_scale(World *w, Entity *e, f32 health);
void ult_guard_engine(World *w, Entity *e);
void ult_dodge_engine(World *w, Entity *e);
void ult_getup_xlu_enter(World *w, Entity *e, s32 status);
void ult_dodge_engine_main(World *w, Entity *e);   // the dodges' intangibility from the motion's frames
void ult_guard_engine_enter(World *w, Entity *e, s32 status);   // the shield health and scale the game keeps in C++, for guard statuses run from lua
void ult_shield_recover(World *w, Entity *e);

// --- ledges and the revival (ult_cliff.c) ---
// The air statuses' ledge check (sub_transition_group_check_air_cliff): true when it caught one.
bool ult_cliff_check(World *w, Entity *e);
void ult_cliff_pre_kind(Entity *e, s32 kind, s32 kind_was);
bool ult_cliff_scan(World *w, Entity *e, bool hold);   // (the climbers' Belay: the ledge in the box, no catch; ult_cliff.c)
bool ult_cliff_check_force(World *w, Entity *e);
// The ledge point of the held ledge (GroundModule::hang_cliff_pos); GroundModule::entry_cliff; sv_fighter_util::adjust_joint_pos_change_motion
// (begin, then the next change_motion applies).
bool ult_cliff_point(const World *w, const Entity *e, Vec2 *p);
void ult_cliff_entry(World *w, Entity *e);
f32 ult_cliff_catch_rate(const Entity *e);
f32 ult_cliff_xlu_frame(World *w, Entity *e, s32 motion);
bool ult_cliff_ground_trans(const World *w, const Entity *e);
void ult_cliff_up_pos(World *w, Entity *e, Vec2 *p);
void ult_cliff_adjust_begin(World *w, Entity *e, u64 joint);
void ult_cliff_adjust_apply(World *w, Entity *e);
// The cross-game ledge hooks (XgRules.ledge_held, .ledge_release; sm_xhit.h), in ult_cliff.c.
s32 ult_ledge_held(const World *w, const Entity *e, s32 *facing);
void ult_ledge_release(World *w, Entity *e);
bool ult_xg_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi);   // XgRules.jostle_box
// The ledge statuses and the revival: set-up, exec, main (false when the status isn't one of them),
// the move (the position the cliff kinetics give; false: the energies move the fighter) and exit.
bool ult_cliff_enter(World *w, Entity *e, s32 status);
bool ult_cliff_exec(World *w, Entity *e);
bool ult_cliff_main(World *w, Entity *e);
bool ult_cliff_move(World *w, Entity *e);
void ult_cliff_exit(World *w, Entity *e, s32 status, s32 next);
void ult_cliff_lua_entered(World *w, Entity *e, s32 status);
// The air tether (AIR_LASSO_*, ult_cliff.c): the ledge in the tether's box (same: the one it hangs from), and the hook after the status's main
bool ult_tether_ledge(World *w, Entity *e, bool same);
void ult_tether_main(World *w, Entity *e);
void ult_tether_frame_start(World *w, Entity *e);   // (the record's start, before the motion's script: a script's pending ledge box)
bool ult_tether_rhombus(const World *w, const Entity *e, Diamond *out);   // (the hanging fighter's ground rhombus: set_rhombus_modify_air_lasso; false when not hanging)
// Sephiroth's forward air stabbing into a wall (ult_edge_wall.c): after ATTACK_AIR's main
void ult_edge_fair_wall(World *w, Entity *e);
// The wall cling and wall jump's C++ (ult_wall.c). Sides are GROUND_TOUCH_FLAG_LEFT (2, the body's left) / RIGHT (4).
u32 ult_wall_touch(const World *w, const Entity *e);   // the wall sides touched (the contact, or the clinging fighter's wall)
bool ult_wall_attachable(const World *w, const Entity *e, u32 side);
bool ult_wall_touch_pos(const World *w, const Entity *e, u32 side, Vec2 *out);
bool ult_wall_cliff_pos(const World *w, const Entity *e, u32 side, Vec2 *out);
bool ult_wall_attached(const World *w, const Entity *e);
void ult_wall_adjust(World *w, Entity *e, f32 lr, f32 dir);   // sv_fighter_util::adjust_wall
void ult_wall_tick(World *w, Entity *e);
bool ult_wall_main(World *w, Entity *e);
u32 ult_wall_jump_cmd(const World *w, const Entity *e);
bool ult_wall_control_frozen(const World *w, const Entity *e);
void ult_rebirth_prepare(World *w, Entity *e);
// The collision attr of the hitbox the last hit came from (ult_damage.c): the damage log's attr key.
u64 ult_dlog_attr(const World *w, const Entity *e);
// Once a frame after the statuses: the ledge counters and the timed intangibility / invincibility.
void ult_cliff_frame_end(World *w, Entity *e);
void ult_cliff_frame_start(World *w, Entity *e);
// The fighter is in the game's own KO flow past Dead (Standby, Rebirth).
bool ult_reviving(const Entity *e);

// --- kinetics (ult_kinetic.c) ---
// KineticModule::change_kinetic: the energies of a kinetic type (FIGHTER_KINETIC_TYPE_*).
void ult_change_kinetic(World *w, Entity *e, s32 type);
extern bool ult_kin_explicit;   // set while a status's lua asks Kinetic.change itself (not the pre's init_settings): the RESET type then keeps the pushing side of the jostle (claim ult.jostle.reset-pusher)
bool ult_kinetic_add_speed(World *w, Entity *e, f32 sx, f32 sy);   // KineticModule::add_speed from a game script (ult_kinetic.c)
void ult_kinetic_left_floor(World *w, Entity *e);                  // a status's set_situation(AIR) from the floor under a type set up there (ult_kinetic.c)
f32 ult_gravity_next_step(const World *w, const Entity *e);   // the vertical step the gravity energy takes in the owner's coming move (ult_kinetic.c)
void ult_change_kinetic_script(World *w, Entity *e, s32 type);   // KineticModule::change_kinetic from a game script (ult_kinetic.c)
void ult_add_speed(Entity *e, f32 vx, f32 vy);   // KineticModule::add_speed (ult_kinetic.c)
// Every enabled energy updates; the position moves by their sum.
void ult_kinetics_update(World *w, Entity *e);
void ult_start_turn_tick(World *w, Entity *e);   // the status-start turn's window (ult_kinetic.c; claim ult.input.special-reverse)
// A hit stop's creep: the motion energy alone, from the creeping motion's root motion.
void ult_kinetics_creep(World *w, Entity *e);
bool ult_trans_move_on(const World *w, const Entity *e);   // the motion moves the fighter by its Trans joint (a following weapon stands without that move: ult.props.follow-place)
void ult_kinetics_stop_jostle(World *w, Entity *e);   // the jostle energy through an attacker's own stop (ult_kinetic.c)
// The jostle pass (every fighter's jostle energy from the others' positions), before the move.
void ult_jostle_update(World *w);
// A ledge status's jostle (its energy's update; the x it moves the fighter).
f32 ult_jostle_placed(World *w, Entity *e);
// KineticModule::get_sum_speed(MAIN): the enabled energies except jostle.
void ult_sum_speed(const Entity *e, f32 out[2]);
void ult_sum_speed_rec(const Entity *e, f32 out[2]);   // (the record's sum)
void ult_sum_speed_all(const Entity *e, f32 out[2]);   // (ALL attributes: the damage energies too)
// Reset one energy (KineticEnergy::reset_energy): type, initial speed.
void ult_energy_reset(World *w, Entity *e, s32 id, s32 reset, f32 sx, f32 sy);
void ult_knock_back_setup(World *w, Entity *e, f32 dist, s32 frames);   // the ground hit's knock back (ult_kinetic.c)
void ult_energy_reset_lua(World *w, Entity *e, s32 id, s32 reset, f32 sx, f32 sy);   // (a status's lua asks: also the over-speed brake)
void ult_energy_enable(Entity *e, s32 id, bool on);
// Reset and enable the control energy (a landing turn resets it TURN).
void ult_control_reset(World *w, Entity *e, s32 reset, f32 sx);
// Reset the stop energy (reset type 0 GROUND, 7 AIR, 0x13 RUN_BRAKE) with a speed x.
void ult_stop_reset(World *w, Entity *e, s32 reset, f32 sx);
void ult_hit_reduct(World *w, Entity *e);   // a status that slows its motion by param hit_reduct_coef for its first hit_reduct_count hits (Captain Falcon's Falcon Kick; ult_kinetic.c)
// The directional air dodge's stop energy: speed (sx, sy) braking by (bx, by) a frame, gravity and control off;
// and its end: the stop's speed on as air control (uncapped) and gravity.
void ult_escape_air_stop(World *w, Entity *e, f32 sx, f32 sy, f32 bx, f32 by);
void ult_escape_air_slide_params(World *w, Entity *e, f32 *speed, s32 *frames);   // (ult_attack.c: with the staleness)
void ult_escape_air_kine_fall(World *w, Entity *e);

// --- the fighters' specials (ult_ft_fox.c) ---
// sub_transition_group_check_ground_special / _air_special: a special command the fighter has a status
// for (true when it changed the status).
bool ult_special_group(World *w, Entity *e);
bool ult_special_command(World *w, Entity *e);   // Ryu's / Ken's command inputs (ult_ft_fox.c)
bool ult_special_enter(World *w, Entity *e, s32 status);
bool ult_special_exec(World *w, Entity *e);
bool ult_special_main(World *w, Entity *e);
void ult_special_exit(World *w, Entity *e, s32 status, s32 next);
// A status change's kept status work (init_settings' keep masks): flags (bit n: 0x21000000 | n) and
// ints (bit n: 0x11000000 | n).
void ult_special_keep(s32 status, u32 *keep_flags, u32 *keep_ints);
// The special statuses that stop at the stage's edge (GROUND_CORRECT_KIND_GROUND_CLIFF_STOP[_ATTACK]).
bool ult_special_cliff_stop(World *w, const Entity *e);
// The approximate specials of the fighters without their own code (ult_ft_tmpl.c), FALL_SPECIAL and
// LANDING_FALL_SPECIAL: false when the status isn't theirs.
bool ult_tmpl_has(World *w, Entity *e, s32 status);
// Steve (ult_ft_pickel.c, ult_pickel_obj.c): his specials and down air, his materials and tools, his objects
// (blocks, the crafting table, TNT, the minecart, the anvil). The cart's catch is any Ultimate fighter's status.
bool ult_pickel_is(World *w, const Entity *e);
void ult_pickel_block_lift(World *w, Entity *e);   // Steve's block made around his feet: the next ground check starts from above its top (claim ult.pickel.block-lift)
bool ult_pickel_uncorrected(World *w, const Entity *e);   // Steve's interpreted cart ride (GroundModule::correct(NONE)): the ground correction stays off
bool ult_pickel_can_ride(World *w, Entity *e);        // the FighterSpecializer_Pickel queries the interpreted statuses make
bool ult_pickel_can_tnt(World *w, Entity *e);
bool ult_pickel_find_table(World *w, Entity *e);
s32 ult_pickel_material_num(const Entity *e, s32 kind);
bool ult_pickel_tool_held(const Entity *e);
bool ult_pickel_script_int(const Entity *e, u32 id, s32 *v);   // Steve's instance works his scripts branch on (the held tool's material ...); false: not one
f32 ult_pickel_tool_dur(const Entity *e, s32 kind);
s32 ult_pickel_tool_mat(const Entity *e, s32 kind);
f32 ult_pickel_init_dur(World *w, const Entity *e, s32 tool, s32 mat);
s32 ult_pickel_generate_num(World *w, const Entity *e, s32 kind);
bool ult_stop_creeps(World *w, Entity *e);   // false in a motion flagged no_stop_intp (ult_game.c)
bool ult_pickel_hand_keeps(World *w, Entity *e, s32 status);   // a status of Steve's the hand port keeps even when ULT_LUA_SPECIALS names him (ult_ft_pickel.c)
bool ult_pickel_has(World *w, Entity *e, s32 status);
bool ult_pickel_enter(World *w, Entity *e, s32 status);
bool ult_pickel_exec(World *w, Entity *e);
bool ult_pickel_main(World *w, Entity *e);
void ult_pickel_exit(World *w, Entity *e, s32 status, s32 next);
void ult_pickel_entered(World *w, Entity *e, s32 status);   // after a status change's set-up
void ult_pickel_frame(World *w, Entity *e);
void ult_fighter_fx_frame(World *w, Entity *e);   // effects a fighter's own frame code asks for: Byleth's sword aura (ult_ft_fxnat.c)
void ult_pickel_tick(World *w, Entity *e);                  // the status exec's start: the specials' overlay
void ult_pickel_status_change(World *w, Entity *e, s32 next);
bool ult_pickel_jump_locked(const Entity *e);
bool ult_pickel_trace_lw(const Entity *e, s32 *state, s32 *prev, s32 *kinetic, u32 *energies);   // the trace's name for the redstone walk (the game's LW_WAIT / WALK / WALK_BACK 0x214 .. 0x216)
s32 ult_pickel_prev_fix(Entity *e, s32 old);   // PREV_STATUS_KIND after the redstone walk
bool ult_pickel_glide_shape(World *w, const Entity *e);                // Steve's glide (and its crash into the floor, DAMAGE_FLY_REFLECT_D): the ground shape is the pose's box (claim ult.pickel.glide-rhombus)
bool ult_pickel_restrict(const Entity *e);                  // mining, a swing: walk, jump, fall only
s32 ult_pickel_overlay(const Entity *e);                    // the overlay on his movement status: 0 none, 1 a swing (the game's ATTACK_* family), 2 mining / building / redstone (SPECIAL_*)
s32 ult_pickel_landing(World *w, Entity *e, s32 dflt);   // the status Steve's swing lands in (the up air's LANDING_ATTACK_AIR)
void ult_pickel_head_update(World *w, Entity *e);           // the mining head bow, a tick's step (from motion_update)
bool ult_pickel_walk_back(const Entity *e);                 // the walk is a WALK_BACK (facing kept, walk_*_b)
void ult_pickel_walk_dir(Entity *e, bool back);
bool ult_pickel_attack_start(World *w, Entity *e, bool air);   // the jab / tilts / n-air / up air: a swing over the movement
bool ult_pickel_keeps_attack(const Entity *e, s32 from, s32 to);   // a status change that keeps the hitboxes
void ult_pickel_catch_line(World *w, Entity *e);           // the held fighter's target: the reeled line's end
bool ult_pickel_reeling(World *w, const Entity *e);                   // CATCH_PULL goes on until the line is in
bool ult_pickel_guard(World *w, Entity *e);                 // GUARD(_ON)'s loop: the special re-makes the table
f32 ult_pickel_walk_mul(World *w, const Entity *e);
f32 ult_walk_speed_mul(World *w, Entity *e);   // FLOAT_WALK_SPEED_MUL (Greninja's hold walk)
bool ult_cpp_stop_loop(World *w, Entity *e);   // Charizard's blown status: the loop goes on in the stop of its first tick
bool ult_cpp_duck_smash(World *w, Entity *e);   // (Duck Hunt's smash statuses: the script runs five frames behind the motion, ult.w54b.duckhunt-smash-delay)
f32 ult_cpp_script_bias(World *w, Entity *e);   // (Bayonetta's After Burner Kick, up: the script waits after its rate return count from the frame before; claim ult.bayonetta.afterburner-script)
void ult_cpp_inflicted(World *w, Entity *e, bool shield);   // Charizard's Flare Blitz: a contact with a fighter raises IS_STATUS_CHANGE_BLOWN (ult.plizardon.blown)
void ult_cpp_hit_stop(World *w, Entity *e);   // the tick after a contact, in the hit stop (Banjo's Beak Bomb speed)
void ult_cpp_contact(World *w, Entity *e, bool shield);   // Banjo's Beak Bomb: a contact raises HIT_FIGHTER and counts it (ult.buddy.beakbomb-hit)
bool ult_gekkouga_hold(World *w, Entity *e);   // his side special's hold (ult.gekkouga.hold-start): true when it asks for SPECIAL_S
// His game-script ops (tools, conditions); true when taken (*next: SM_SOP_NEXT or a branch target).
bool ult_pickel_script(World *w, Entity *e, u32 op, const u32 *args, u32 nargs, u32 *next);
void ult_pickel_inflicted(World *w, Entity *e);             // an attack's first contact: the tool's wear
const char *ult_pickel_status_label(s32 status);
s32 ult_pickel_material(World *w, const Entity *e, s32 kind);   // -1: not Steve
s32 ult_pickel_tool(World *w, const Entity *e, s32 tool, f32 *dur);   // material (-1 none), -2: not Steve
bool ult_pickel_craft_preview(World *w, const Entity *e, s32 cost[7]);   // what a craft now would pay per material; false: nothing to craft (or not Steve)
extern const PieceRules kUltPieceRules;
// A form swapped in (ult_players.c): its down special plays special_lw_out, then ends.
void ult_tmpl_swap_in(World *w, Entity *e);
// Players with several bodies (ult_players.c): GameModule.bodies; e may swap forms now; the swap at the
// end of the down special's first motion (true: e handed the player over and is dormant now).
u32 ult_bodies(s32 kind, SmBodySpec *out, u32 max);
bool ult_can_swap(World *w, const Entity *e);
bool ult_form_swap(World *w, Entity *e);
// Pyra <-> Mythra on the interpreted statuses (ult_players.c, claim ult.elight.swap): the departing form's SPECIAL_LW_STANDBY (481) hands the
// player to the other form, which is a body with no status (-1) for ULT_ELEM_LIMBO ticks, then enters SPECIAL_LW_OUT (482).
void ult_element_entered(World *w, Entity *e, s32 status);   // after a status change's set-up
void ult_element_frame(World *w, Entity *e);                 // the swap's enable flag, each tick
void ult_cpp_after_main(World *w, Entity *e);                  // Pikachu / Pichu: the air Thunder's dive (claim ult.pikachu.thunder-air-fall)
void ult_cpp_late(World *w, Entity *e);                  // Ike's Quick Draw sensor (claim ult.ike.quickdraw-sense)
void ult_element_after_exec(World *w, Entity *e);            // a Pokemon's down special request (SEND_POKEMON_CHANGE), after the status code
bool ult_element_limbo(World *w, Entity *e);                 // a body with no status (-1): its act (true: it is in the limbo)
bool ult_is_limbo(const Entity *e);
bool ult_is_pokemon(const World *w, const Entity *e);         // Squirtle, Ivysaur, Charizard (ult_players.c)
bool ult_poke_ko_due(World *w, Entity *e, f32 *extra);         // a KO'd Pokemon whose Trainer sends the next one out (ult_players.c)
Entity *ult_poke_ko_handover(World *w, Entity *e);           // ... and its hand-over: the next Pokemon's body, in REBIRTH
bool ult_body_unseen(const Entity *e);   // (the body the game does not show: Yoshi's egg, a form change's limbo, an Inhale's victim)
// Terry's move strength (ult_dolly.c)
void ult_dolly_decide(World *w, Entity *e);
u32 ult_dolly_decide_flag(void);
// Hero's magic points (ult_brave.c)
void ult_brave_set_sp(UltExt *x, f32 v);
void ult_brave_add_sp(UltExt *x, f32 d);
void ult_brave_hit_gain(World *w, Entity *atk, const Entity *vic, f32 power, bool shield);   // Hero's magic points from his landed attacks (claim ult.brave.sp-hit-gain)
void ult_brave_spawn(World *w, Entity *e);
void ult_brave_frame(World *w, Entity *e);
bool ult_brave_check_attack(World *w, Entity *e, s32 victim, bool shield);   // Zap / Zapple / Kazap's CHECK_ATTACK: the spark's target (claim ult.brave.spark-target); true: the status's lua line is not run
f32 ult_brave_hit_stop_mul(const World *w, const Entity *e);   // Hero's own stop on his side special's hits (hit_stop_mul_s / _m / _l, claim ult.brave.zap-stop)
void ult_wario_frame(World *w, Entity *e);   // (Wario's gas count and Chomp's bite rate: ult_ft_wario.c)
void ult_wario_bite_heal(World *w, Entity *atk, Entity *vic);
void ult_curse_start(World *w, Entity *e, s32 frames, s32 interval, f32 damage);   // (wave 20d: ult_curse.c, Joker's curse)
void ult_curse_frame(World *w, Entity *e);
s32 ult_brave_status_redirect(World *w, Entity *e, s32 status);
bool ult_brave_steel_pushes(const World *w, const Entity *e);   // Hero's Steel status (his jostle energy is off) still pushes the fighter that runs into him (claim ult.brave.steel-jostle)
f32 ult_brave_rebirth_extra(World *w, Entity *e, bool consume);   // (Hero's Crash: the revival waits crash2_add_rebirth_wait_frame longer, ult.brave.crash-death)
void ult_brave_open_menu(World *w, Entity *e);
s32 ult_brave_command_from_index(const UltExt *x, s32 idx);
void ult_brave_decide(World *w, Entity *e, s32 cmd);
void ult_brave_on_start(World *w, Entity *e);
f32 ult_brave_size_mul(const World *w, const Entity *e);   // Big / Small (ult.brave.various-size)
f32 ult_brave_slow_mag(const World *w, const Entity *e);   // Slow (ult.brave.various-slow): 1/4 or 1
bool ult_brave_slow_skip(World *w, Entity *e);
void ult_slow_set(World *w, Entity *e, s32 mag, s32 frames);   // SlowModule::set: 1/mag for frames + 1 ticks (Witch Time, Foresight; ult_brave.c)
void ult_slow_set_at(World *w, Entity *e, s32 mag, s32 frames, s32 tick0);   // the same counted from tick0 (Greninja's Substitute: from the end of the attacker's stop)
bool ult_slow_is_set(const Entity *e);   // the slow on it is a SlowModule::set one (ult_slow_set), not Hero's whole-match Slow
bool ult_bayo_batwithin_hit(World *w, Entity *e, Entity *atk, f32 taken, s8 ev_atk);   // ult_slow_dodge.c
bool ult_bayo_witch_xlu(const World *w, const Entity *e);   // the stance's timed XLU runs
void ult_bayo_witch_search(World *w, Entity *e);   // Bayonetta's stance search (ult.bayonetta.witch-search), ult_slow_dodge.c; called by the hit detect
f32 ult_bayo_witch_screen(const World *w);   // Witch Time's screen darkening now, 0 .. 1 (presentation; claim ult.bayonetta.witch-time-fx)
void ult_bayo_witch_frame(World *w, Entity *e);   // Bayonetta's Witch Time clock each tick: the slow time's recovery (ult.bayonetta.witch-time-duration)
bool ult_elight_foresight_hit(World *w, Entity *e, Entity *atk, f32 taken, s8 ev_atk);   // Mythra's Foresight (ult.elight.foresight), ult_slow_dodge.c
void ult_elight_foresight_frame(World *w, Entity *e);   // its window and timers each tick
bool ult_elight_foresight_xlu(const World *w, const Entity *e);   // its intangibility runs
void ult_slow_start_counter(World *w, Entity *atk);   // Corrin's Counter Surge (ult.kamui.counter)
void ult_slip_tick(World *w, Entity *e);                // the no-slip count of SLIP_DAMAGE (ult_damage_slip.inc)
void ult_slow_start_slip(World *w, Entity *atk);      // Little Mac's Slip Counter (ult.littlemac.slip-slow)
bool ult_slow_slip_cut(const World *w, const Entity *e);
void ult_slow_slip_end(UltExt *x);
void ult_slow_clear(UltExt *x);   // SlowModule::clear: the object's own slow ends (ult.lua.slow-clear)
void ult_slow_start_edge(World *w, Entity *atk);      // Sephiroth's Scintilla (ult.edge.counter-slow)
bool ult_brave_slow_creeping(const World *w, const Entity *e);
void ult_kinetics_slow_creep(World *w, Entity *e, f32 mag);
bool ult_brave_freeze(World *w, Entity *e);
bool ult_brave_frozen(const World *w, const Entity *e);
bool ult_brave_pad_held(const World *w, const Entity *e);   // the tick being simulated is a frozen one: the record keeps the last sampled pad
void ult_brave_after_exec(World *w, Entity *e);   // Hocus Pocus' Sleep (ult.brave.various-sleep)
f32 ult_brave_attack_up(const World *w, const Entity *e, bool blow);
f32 ult_brave_taken_mul(const World *w, const Entity *e);
f32 ult_brave_blown_mul(const World *w, const Entity *e);   // Speed Up: the knockback Hero takes (ult.brave.speedup-blown)   // Attack Up: the damage Hero takes (ult.brave.attack-up-taken)   // Attack Up's damage / knockback factor (ult.brave.attack-up)
f32 ult_brave_tread_mul(const World *w, const Entity *e, bool mini);   // Speed Up: the tread jump's factor (ult.brave.speedup-tread)
f32 ult_brave_speed_fp(const World *w, const Entity *e, u64 hash, f32 v);   // Speed Up's buff on a fighter_param (ult.brave.speedup-params)
void ult_brave_status_entered(World *w, Entity *e, s32 status);
void ult_brave_flying_target(World *w, const Entity *e, f32 out[3]);   // Zoom's landing place
// Shulk's Monado Arts menu (ult_shulk.c): the press opens it, SPECIAL_N_ACTION follows
void ult_shulk_frame(World *w, Entity *e);
void ult_shulk_entered(World *w, Entity *e, s32 status);
void ult_shulk_tick(World *w, Entity *e);
void ult_shulk_sword(World *w, Entity *e, bool hand);   // the Monado drawn / put away: the art's colour goes with it (cosmetic events)
bool ult_shulk_jump_art(const World *w, const Entity *e);
f32 ult_shulk_art_mul(const World *w, const Entity *e, u64 hash);
f32 ult_shulk_taken_mul(const World *w, const Entity *e);   // the damage Shulk takes under his art (ult.shulk.art-damage)
f32 ult_shulk_blown_mul(const World *w, const Entity *e);   // the knockback he takes
f32 ult_shulk_power(const World *w, const Entity *e, bool blow);   // what his attacks deal: the damage / the knockback   // the active art's factor on a fighter_param (1: none)
// The Ice Climbers' Nana, a partner body (ult_nana.c)
bool ult_is_nana(const World *w, const Entity *e);
void ult_nana_act(World *w, Entity *e);                      // the start of her act: where the game puts her
void ult_nana_hit_stop(World *w, Entity *leader, s32 hitlag);   // the leader's attack landed with this hit stop: the partner's motion creeps (claim ult.nana.hitlag-slow)
Entity *ult_nana_partner(World *w, Entity *e);               // the other climber of the player, NULL when none is in play
void ult_nana_command(World *w, Entity *e, u64 msg, u64 arg);
void ult_capture_stop_tick(World *w, Entity *e);                                // the grab hold's count through the held fighter's hit stop
bool ult_nana_cpu(World *w, Entity *partner, Entity *lead, InputRaw *out);       // GameModule.follow_cpu: a neutral pad in the Belay
void ult_nana_collide(World *w, Entity *e);                              // the start of her collide: the couple form's constraint
void ult_nana_entered(World *w, Entity *e, s32 status);                  // after a status change's set-up          // a command to the partner through the link
bool ult_nana_msc(World *w, Entity *e, u64 cmd, const f32 *arg, bool *answer);   // the climbers' msc commands about each other (true: answered)
// Rosalina's Luma, a companion body (ult_tico.c): its own frame in place of the common one (act, move,
// collide), and Rosalina's part of it (Luma out with her, its revival wait) at the start of her act.
bool ult_is_tico(const World *w, const Entity *e);
u64 ult_tico_motion_alias(const Entity *e);      // (a common motion it has no clip of: its own damage clip for a damage status, else 0 = keep its motion)
f32 ult_tico_script_bias(World *w, Entity *e);   // (the Luma's attack scripts measure their frames one behind its motion: claim ult.w53a.luma-script-clock)
void ult_tico_act(World *w, Entity *e);
void ult_tico_move(World *w, Entity *e);
void ult_tico_command(World *w, Entity *lead, u64 cmd, f32 ratio);   // Rosalina's SHOOT sends the Luma its shot (ult_tico.c)
bool ult_tico_with(const World *w, const Entity *lead);   // her Luma is with her (not free after a Luma Shot): her SPECIAL_N pre's question (ult_tico.c)
void ult_tico_recall(World *w, Entity *lead);   // SPECIAL_N_RETURN calls the free Luma back (ult_tico.c)
void ult_tico_collide(World *w, Entity *e);
bool ult_tico_listed(const World *w);   // the trace lists the Luma as an item (row 0, id 1000)
void ult_tico_trace_row(const World *w, FILE *o);
void ult_tico_owner(World *w, Entity *lead);
// The motion's frame advance (MotionModule update: scripts, root motion), for a frame run outside act.
void ult_motion_advance(World *w, Entity *e);
// The spawn's init on an entity in place (a form waking up; its chr, port, position and facing set).
void ult_fighter_reinit(World *w, Entity *e);
bool ult_tmpl_enter(World *w, Entity *e, s32 status);
bool ult_tmpl_exec(World *w, Entity *e);
bool ult_tmpl_main(World *w, Entity *e);
void ult_tmpl_exit(World *w, Entity *e, s32 status, s32 next);
void ult_tmpl_keep(s32 status, u32 *keep_ints);
// The ground jump check (sub_transition_group_check_ground_jump; ult_status.c).
bool ult_ground_jump(World *w, Entity *e);
// sub_air_check_fall_common: the landing, the ledge, the specials, aerials and the air dodge, the aerial jump
// (true when it changed the status; ult_status.c).
bool ult_air_checks(World *w, Entity *e);
// The act-out rules (rule.act.*, the rhythm fight's mode; ult_status.c): a lag status left on a new input from its rule's frame, through
// Wait's groups on the ground or Fall's in the air; with World.rules.turbo & 4 (Turbo-always) a common normal at any frame too.
// ult_act_window: would a new input leave e's status now; ult_act_cancel (ult_status_chain, before the status's main): one did (the request is
// in next_status); ult_act_cancels: how many since the process began (statistics only).
bool ult_act_window(const World *w, const Entity *e);
bool ult_act_cancel(World *w, Entity *e);
u32 ult_act_cancels(void);
bool ult_tread_check(World *w, Entity *e);   // ult_tread.c (claim ult.tread-jump.trigger): the stomp on a head, before the air jump
void ult_tread_place(World *w, Entity *e);
void ult_tread_tick(World *w, Entity *e);
bool ult_tread_linked(World *w, Entity *e);
bool ult_flier(World *w, Entity *e);   // Pit / Dark Pit: the air jump is FLY (claim ult.pit.fly)

// --- ground (ult_env.c) ---
void ult_env_spawn(World *w, Entity *e);
// Ground correction after the move: follow the floor, land, or leave the ground.
void ult_env_update(World *w, Entity *e);
void ult_env_push_to_floor(World *w, Entity *e, f32 from_y);
// The rhombus from the pose (the airborne shape; also a hanging fighter's, for the jostle pairs).
Diamond ult_air_rhombus(World *w, Entity *e);
bool ult_env_rhombus_cached(const World *w, const Entity *e, f32 *side_y);   // (the rhombus centre height of this tick's collide phase, kept for a fighter with a weapon whose first boxes are to come: ult_env.c, claim ult.w52b.spawn-pos-prev)
bool ult_env_rhombus_prev(const World *w, const Entity *e, f32 *side_y);   // (Inkling's: the previous tick's, claim ult.w54f.ink-lag)
void ult_set_situation(World *w, Entity *e, Situation s);
void ult_air_time_landed(World *w, Entity *e);   // (the once-per-air locks a landing gives back: ult_game.c kAirTimeWork, claim ult.air-special-locks)
// native code the game runs when a status flag goes on (Terry's strength decision)
void ult_flag_native(World *w, Entity *e, u32 id);
// GroundModule::is_ottotto(d): the floor ends less than d ahead of a grounded fighter.
bool ult_is_ottotto(const World *w, const Entity *e, f32 d);
bool ult_is_ottotto_lr(const World *w, const Entity *e, f32 lr, f32 d);   // (GroundModule::is_ottotto_lr: the same test toward lr)
void ult_leave_near_ottotto(World *w, Entity *e, f32 d, f32 inset);   // (the game scripts' FT_LEAVE_NEAR_OTTOTTO: ult_env.c)

// --- motion (ult_game.c) ---
// The motion's Trans translation at a frame (model units; 0 without the bone).
Vec3 ult_trans_at(const World *w, const Entity *e, s32 motion, f32 frame);
// Bayonetta's Bullet Arts (ult_ft_bayonetta_guns.c): the guns' arm commands of her game scripts (true: taken), the hold's stand-still for the motion's update,
// the hold's frame after the motion's advance, and the set's reset at a status change
bool ult_bayo_guns_notify(World *w, Entity *e, u32 cmd, u32 slot, u32 shots, u32 rounds, u32 hold, u32 tail);
bool ult_bayo_guns_frozen(World *w, Entity *e);
void ult_bayo_guns_tick(World *w, Entity *e);
void ult_bayo_guns_reset(World *w, Entity *e);
// ... and her suit given to the smashes' Wicked Weave: notify_event_msc_cmd(0x25fd66ecef, frames, _, end) of her expression scripts (true: taken)
bool ult_bayo_summon_notify(World *w, Entity *e, u32 cmd, u32 frames, u32 end);
void ult_bayo_summon_leave(World *w, Entity *e, s32 old, s32 status);
f32 ult_anim_snap(f32 frame);   // the frame the game samples a clip at: a whole one when within 0.01 of it (claim ult.motion.trans-frame-snap)
const UltMotionDef *ult_motion_def(const World *w, const Entity *e, s32 motion);
s32 ult_trail_rebound_status(void);   // FIGHTER_STATUS_KIND_TRAIL_REBOUND (the fighter whose hit Sora's Counterattack took), -1 before the lua constants load

// --- bones (ult_skel.c) ---
// The local pose (the motion at its frame, blended from the captured pose while a blend runs).
void ult_pose_local(const World *w, const Entity *e, BonePose *b);
// The same for the joints `mask` marks (nonzero; NULL: all): those come out as the whole pose's, the others are not meant to be read.
void ult_pose_local_jostle_mask(const World *w, const Entity *e, BonePose *b, const u8 *mask);
// Mark joint j and its ancestors in mask (the joints a world matrix of j is built from).
void ult_joint_chain_mark(const UltChar *c, s32 j, u8 *mask);
// Keep the displayed pose as the next blend's source.
void ult_pose_capture(const World *w, Entity *e);
// The model's placement (the "top" node): scale, facing, position.
void ult_pose_root(const World *w, const Entity *e, Mat43 *root);
void ult_pose_root_posture(const World *w, const Entity *e, Mat43 *root);   // ... at the posture's facing, whatever the motion turns round (hitboxes on "top")
// Stance mirroring: the fighter mirrors its model to face left (else it turns it).
bool ult_pose_flips(const World *w, const Entity *e);
// The facing a motion is placed at (a turn motion's is the one it turns from).
s32 ult_pose_lr(const World *w, const Entity *e, s32 motion, s32 facing);
s32 ult_pose_lr_shown(const World *w, const Entity *e, s32 motion, s32 facing);   // (the pose a motion change blends from: no fighter-own status rule in a status's first tick)
// Turn the captured pose round 180 degrees (a blend across a change of placement).
void ult_pose_capture_turn(const World *w, Entity *e);
// World matrices of every bone (Mat43 rows); returns the bone count.
u32 ult_pose_world(const World *w, const Entity *e, Mat43 *out);
// The wide rule (sm_wide.h): ult_pose_world is the game's pose stretched along x and z about the fighter's place with the neck and the joints under it carried
// unstretched; ult_pose_world_raw is the pose as the animation makes it, which the environment collision (the rhombus, the ledge) and the pose's own bookkeeping read.
// ult_wide_k: the factor in force for this entity (1: the rule is off, or it is no fighter, or it hangs from its grabber).
u32 ult_pose_world_raw(const World *w, const Entity *e, Mat43 *out);
f32 ult_wide_k(const World *w, const Entity *e);
void ult_wide_apply(const struct UltChar *c, f32 k, f32 ox, f32 oz, Mat43 *m, u32 n);   // the same map on a pose's matrices (n joints)
Vec3 ult_wide_point(const World *w, const Entity *e, const Mat43 *raw, u32 n, s32 bone, Vec3 p);   // a point of joint `bone` (-1: the fighter's own node) from the raw pose, the map applied
// ModelModule::set_joint_rotate / clear_joint_srt: a joint turned after the animation, kept in Pose.target (ult_skel.c)
void ult_joint_rotate_set(World *w, Entity *e, u64 joint, const f32 deg[3], s32 compose, s32 order);
void ult_joint_rotate_clear(World *w, Entity *e, u64 joint);
void ult_joint_rotate_clear_all(Entity *e);
#define ULT_BONE_TRANS (SM_BONE_GAME0 << 1)   // Pose.target[j].s is the joint's local translation (ult_joint_translate_set)
void ult_joint_translate_set(World *w, Entity *e, u64 joint, f32 x, f32 y, f32 z);
bool ult_joint_world(const World *w, const Entity *e, u64 hash, Vec3 *out);
bool ult_joint_world_raw(const World *w, const Entity *e, u64 hash, Vec3 *out);   // (the unstretched pose: the ledge catch's hip)
bool ult_joint_world_offset(const World *w, const Entity *e, u64 hash, Vec3 off, Vec3 *out);   // (a point in the joint's own frame)

// --- the legs' IK (ult_ik.c; claims ult.anim.slope, ult.anim.leg-ik) ---
// An expression script's slope!(cmd, status, frames): taken at the frame's ult_slope_update.
void ult_slope_cmd(Entity *e, u32 cmd, u32 status, s32 frames);
// Once a frame, after the scripts: the slope status, each leg's blend.
void ult_slope_update(World *w, Entity *e);
// A status change: a hit's damage status turns the legs off at once.
void ult_slope_status(Entity *e, s32 status);
// The legs' IK on the world matrices (ult_pose_world): each grounded leg that's on reaches for its
// ankle moved onto the floor.
void ult_leg_ik(const World *w, const Entity *e, Mat43 *m, u32 nb);
// Whether ult_leg_ik would leave a pose of this fighter as it is this tick (no leg with a weight: in the air, or no slope under it).
bool ult_leg_ik_idle(const World *w, const Entity *e);
// A held fighter's pull toward its grabber (the CAPTURE kinetic's stop_no_stop energy).
void ult_capture_pull(World *w, Entity *e, f32 speed[2]);
void ult_thrown_place(World *w, Entity *e);

bool ult_master_axe_main(World *w, Entity *e);   // Byleth's Aymr meeting the floor turns SPECIAL_LW into SPECIAL_LW_HIT (ult_ft_master.c)
bool ult_thunder_main(World *w, Entity *e);   // Pikachu's / Pichu's Thunder: the first bolt reaching the caster turns it into SPECIAL_LW_HIT (ult_ft_pikachu.c)
// ult_ft_tantan.c: Min Min's right-arm swap (claim ult.tantan.arm-swap)
void ult_tantan_special_lw(World *w, Entity *e);
void ult_tantan_tick(World *w, Entity *e);   // Min Min's FLAG_ATTACK_AIR_HOP is cleared on the ground (claim ult.tantan.air-hop-ground)
