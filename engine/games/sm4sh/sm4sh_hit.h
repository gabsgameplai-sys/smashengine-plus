// sm4sh_hit.h — Smash 4's hit aspect: bones (sm4sh_skel.c), the legs' IK (sm4sh_ik.c), the hit phases
// and the ACMD hit ops (sm4sh_hit.c), the resolution rules and the reaction statuses (sm4sh_damage.c),
// and the statuses a fighter attacks, guards, dodges and grabs in (sm4sh_attack.c).
//
// Whole-body hit statuses (the probe's hit module +0x68): 0 normal, 1 invincible, 2 intangible, 3 off;
// the core's body states are SM_HURT_NORMAL + that.
#pragma once
#include "sm4sh_game.h"

#define S4_HBF_COLLATERAL (1u << 30)   // Hitbox.flags: a collateral box, which skips the fighter its owner holds (sm4sh_hit.c op_hitbox)
#define S4_HBF_NO_ORBITAR_STOP (1u << 29)   // Hitbox.flags: a Special_Hitbox with argument 35 at 0 (the rapid jab's boxes): on Pit's orbitars it drains them without a stop (sm4sh_damage.c resolve_shield)

extern const HitRules kSm4shHitRules;
// The cross-game boundary (sm_xhit.h): Smash 4's side (sm4sh_hit.c), and the victim's rules on an XHit
// (sm4sh_damage.c). sm4sh_xg_knockback: the knockback Smash 4 gives XHit x on vic at percent_before (the
// DAMAGE event's `knockback`).
extern const XgRules kSm4shXgRules;
void sm4sh_xg_decode(const XHit *x, Hitbox *hb);
f32 sm4sh_xg_knockback(World *w, Entity *vic, const XHit *x, f32 percent_before);
f32 sm4sh_kb_damage(const World *w, const Hitbox *hb, f32 s);
f32 sm4sh_rage_mul(World *w, Entity *atk);
s32 sm4sh_hitlag_frames(const World *w, f32 dealt, f32 mul);
f32 sm4sh_elec_mul(const World *w, const Hitbox *hb);
f32 sm4sh_shield_hitlag_mul(f32 mul);   // a shield contact's hitlag multiplier (sm4sh_damage.c)
f32 sm4sh_attacker_push(World *w, Entity *vic, f32 dealt);
void sm4sh_clank_side(World *w, Entity *e, f32 d);

// --- bones (sm4sh_skel.c) ---
// The local pose: the motion at its frame (TransN's movement since frame 0 taken out), blended from
// the old motion's frozen pose. False without a skeleton.
bool sm4sh_pose_local(const World *w, const Entity *e, BonePose *b);
// The model's placement at a facing (turned or mirrored, claim sm4sh.anim.flip), scaled, at the position.
void sm4sh_pose_root(const World *w, const Entity *e, s32 facing, Mat43 *root);
// Every joint's world matrix; returns the joint count (0 without a skeleton).
// The bones' world matrices as the body is shown and hit: the raw pose (sm4sh_pose_world_raw) put through the wide rule (sm_wide.h,
// research/ui/weeb_wide.md) when World.rules.wide is on and e is a fighter. Hurtboxes, the shield, the hold and the drawn model read this;
// the environment's readings (the jostle box, the ledge catch, the slope IK's ankle) read the raw pose, so the ECB is untouched.
u32 sm4sh_pose_world(const World *w, const Entity *e, Mat43 *out);
u32 sm4sh_pose_world_raw(const World *w, const Entity *e, Mat43 *out);
// The rule's map for one fighter at one tick: the factor, the fighter's origin, the neck's shift, which joints are the head's (the neck and below).
typedef struct S4Wide {
    u8 on;
    f32 k, ox, oz, sx, sz;
    u8 head[SM_MAX_BONES];
} S4Wide;
// Set up from the raw matrices `raw` (n of them) and the model's root (the origin the stretch is about). on = 0 when the rule is off, the
// entity is no fighter or the skeleton has no neck.
void sm4sh_wide_begin(const World *w, const Entity *e, const Mat43 *raw, u32 n, const Mat43 *root, S4Wide *out);
void sm4sh_wide_mats(const S4Wide *wd, Mat43 *m, u32 n);               // raw -> stretched, in place
void sm4sh_wide_point(const S4Wide *wd, s32 bone, Vec3 *p);            // a point placed from joint `bone` (or the root: bone < 0), stretched the same way
f32 sm4sh_wide_hit_mul(const World *w);                                // the tested hitbox radius factor of a fighter's box (1 off)
f32 sm4sh_wide_hurt_mul(const World *w, const Entity *vic, const Hurtbox *hu);   // the same for a hurt capsule: 1 on the head's joints (they only move)

s32 sm4sh_ko_predict(const World *w, const Entity *e);   // GameModule.ko_predict: the KO zoom's check at the hit (sm4sh_damage.c)
// Another skeleton's world matrices (an anchored article's: sm4sh_weapon.c) from its local pose, its roots under `root`.
void sm4sh_pose_chain(const Skeleton *sk, const BonePose *b, const Mat43 *root, Mat43 *out);
// Turn motions (placed at the facing they turn from) and the facing the model is placed at now.
bool sm4sh_turn_motion(s32 motion);
s32 sm4sh_model_lr(const World *w, const Entity *e);
// A joint number (hurtboxes, hitboxes, vl node tables) as a skeleton index, -1 if none.
s16 sm4sh_joint_bone(const Sm4shChar *c, s32 joint);
// Save the displayed pose in Entity.pose.bone (a KO keeps it).
void sm4sh_pose_capture(const World *w, Entity *e);

// --- the legs' IK (sm4sh_ik.c) ---
void sm4sh_slope_cmd(Entity *e, u32 status, s32 frames);
void sm4sh_slope_update(World *w, Entity *e);
void sm4sh_slope_off(Entity *e);
void sm4sh_leg_ik(const World *w, const Entity *e, Mat43 *m, u32 nb);

// --- hit phases (sm4sh_hit.c) ---
void sm4sh_hit_spawn(World *w, Entity *e);
void sm4sh_hit_place(World *w, Entity *e);
// The whole-body status (0..3).
u32 sm4sh_body_status(const Entity *e);
// A fighter lying on the floor (DownBound, DownWait, DownWaitContinue, DownDamage): no plain grab catches it (claim sm4sh.grab.down-immune;
// mech_grab_down_mario).
bool sm4sh_lying_uncatchable(const Entity *e);
// Trace fields: hitboxes, hurtboxes, body, shield; and the tick's events.
void sm4sh_trace_hits(const World *w, const Entity *e, FILE *o);
void sm4sh_trace_events(const World *w, FILE *o);
// ACMD ops of the hit aspect (hitboxes, grab boxes, their removal); true when handled (args as SOP_GAME
// carries them: [0] opcode, [1] branch target, then the command's parameter words).
bool sm4sh_hit_script(World *w, Entity *e, u32 opcode, const u32 *p, u32 np);
void sm4sh_hit_clear_attacks(Entity *e);
void sm4sh_hit_clear_grabs(Entity *e);
// Body_Collision(state) / Set_Bone_Intangibility(joint, state) / Undo_Bone_Collision(state): the whole body's or a part's
// hit status set by a game script (args as sm4sh_hit_script). sm4sh_hurt_reset: every part back to normal (a status change).
void sm4sh_body_script(World *w, Entity *e, u32 opcode, const u32 *p, u32 np);
void sm4sh_hurt_reset(Entity *e);
bool sm4sh_box_meets_sphere(World *w, const Entity *atk, const Hitbox *hb, Vec3 c, f32 r);
// A fighter's virtual hit nodes, fighter_param_vl group 9: a row per hurtbox, {joint, x, y, z, rx, ry, rz}, the offset in the joint's frame and the
// node's turn in degrees (Rz Ry Rx, as Ultimate's virtual nodes); what sticks to a fighter rides the node of the hurtbox it touched (Mega Man's
// Crash Bomb: claim sm4sh.hit.virtual-node). The row of hurtbox h (h itself when its joint is the hurtbox's, else the first row on that joint), -1 none.
s32 sm4sh_hit_node_row(const World *w, const Entity *v, s32 hurt);
// The node's place in the world and, when frame is not NULL, its axes (rows 0..2, unit length, the joint's turn then the node's; row 3 the place).
// False when the row or its joint is missing.
bool sm4sh_hit_node(const World *w, const Entity *v, s32 row, Vec3 *p, Mat43 *frame);
// --- the time scale and Witch Time (sm4sh_slow.c) ---
void sm4sh_slow_begin(World *w, Entity *e);
void sm4sh_slow_after_scripts(World *w, Entity *e);
void sm4sh_slow_status_change(World *w, Entity *e, s32 old);
void sm4sh_search_script(World *w, Entity *e, u32 opcode, const u32 *p, u32 np);
void sm4sh_witch_detect(World *w, Entity *e);
bool sm4sh_wt_budget(World *w, Entity *e, u32 id, const f32 *set, f32 *get);   // (Bayonetta's instance float 0x31, sm4sh_slow.c)
f32 sm4sh_bat_damage_mul(World *w, const Entity *e);   // (Bayonetta's Bat Within, sm4sh_slow.c)
void sm4sh_bat_within(World *w, Entity *e);
bool sm4sh_bayonetta_wait4(const World *w, const Entity *e, s32 prev, s32 motion);   // her Wait plays Wait4

// --- resolution (sm4sh_damage.c) ---
// Staleness: a hitbox's damage as dealt (fresh moves x 1.05, claim sm4sh.stale.fresh).
f32 sm4sh_stale_mul(const Entity *atk, s32 move, u32 instance);
s32 sm4sh_stale_move(const World *w, const Entity *e);   // a hit's staleness move: the special's, else the motion
f32 sm4sh_stale_take(Entity *atk, s32 move, u32 instance);
f32 sm4sh_stale_damage(const World *w, const Entity *atk, const Hitbox *hb);
// An anchored limb's hit stops its owner `frames` (sm4sh_damage.c; the motion holds, no creep).
void sm4sh_attack_stop_plain(World *w, Entity *e, s32 frames);
// DamageModule add_damage (sys 0x24 9): the fighter's own damage, logged as the probe logs it (sm4sh_damage.c)
void sm4sh_self_damage(World *w, Entity *e, f32 amount);
void sm4sh_on_clank(World *w, Entity *other, u32 ho, Entity *self, u32 hs);
void sm4sh_grab_phase(World *w, Entity *e);
bool sm4sh_catched_drain(const World *w, const Entity *atk, const Entity *vic);   // atk's box on the fighter its Nosferatu holds (sm4sh_damage.c)
// Grabs and projectiles across games (sm_xhit.h; sm4sh_damage.c, sm4sh_hit.c).
const Entity *sm4sh_stale_owner(const World *w, const Entity *atk);
void sm4sh_xg_describe(World *w, const Entity *atk, const Hitbox *hb, XHit *x);
bool sm4sh_xg_hold_point(const World *w, const Entity *g, Vec3 *out);
s32 sm4sh_xg_holding(const World *w, const Entity *g);
void sm4sh_xg_let_go(World *w, Entity *g, u8 how);
bool sm4sh_xg_capturable(const World *w, const Entity *v, const Entity *g);
bool sm4sh_xg_test_grab(World *w, Entity *v, const XHit *box, u32 hurt);
void sm4sh_xg_capture(World *w, Entity *v, const Entity *g);
void sm4sh_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir);
Vec3 sm4sh_xg_hold_anchor(const World *w, const Entity *v);
void sm4sh_xg_held_hit(World *w, Entity *v, const XHit *h);
void sm4sh_xg_release(World *w, Entity *v, u8 how, const XHit *h);
void sm4sh_xg_egg(World *w, Entity *e, const XEggLay *lay);   // (sm4sh_inhale.c)
void sm4sh_egg_lay_xg(World *w, Entity *g);                   // (sm4sh_inhale.c)
void sm4sh_egg_lay_hit(World *w, Entity *e, Entity *v);       // (sm4sh_damage.c)
void sm4sh_hit_late(World *w, Entity *e);
#define S4_RESOLVE_STAGES 4
extern const HitStage kSm4shResolve[S4_RESOLVE_STAGES];
// The throw ops (Throw_Specifier sets the throw's hit, Throw_Applier deals it).
bool sm4sh_throw_script(World *w, Entity *e, u32 opcode, const u32 *p, u32 np);

// Hitlag (StopModule) at the start of the tick, after the controller: true while the fighter is stopped
// (its status, motion and energies hold; an attacker's motion creeps on; a victim's SDI).
bool sm4sh_hitstop_tick(World *w, Entity *e);
// Whether the fighter's stop runs on the game's victim counter (the probe's hitlag_victim, the MSC's sys 0x30 selector 1): a victim's stop,
// or an attacker's plain stop (its events log no attacker hitlag: looped boxes, Dolphin Slash, ...). The shield does not grow back through it.
bool sm4sh_stop_plain(World *w, Entity *e);
void sm4sh_reverse_tick(World *w, Entity *e);   // (a cape's turn, sm4sh_damage.c reverse_hit)
// The attacker's creep through a stop (after sm4sh_hitstop_tick said stopped): its motion and root motion.
void sm4sh_creep_move(World *w, Entity *e);
// Out of a stop: the hitstun count, and on the first tick after the damage stop DI and ASDI.
void sm4sh_damage_tick(World *w, Entity *e);
// After the energies moved the fighter: the launch event of the tick the damage stop ended.
void sm4sh_damage_after_move(World *w, Entity *e);
// A held fighter's place at its grabber's hold point (the move phase).
void sm4sh_capture_follow(World *w, Entity *e);
void sm4sh_capture_cut(World *w, Entity *g, Entity *v);   // the hold's time-out: the held fighter slides off (CaptureCut)
void sm4sh_release_damage(World *w, Entity *g, Entity *v);   // the released grab's damage (Throw_Specifier 1) on the fighter g let go of

// Statuses of the hit aspect (sm4sh_attack.c, sm4sh_damage.c): set-up, exec and main; false when the
// status isn't one of them.
bool sm4sh_attack_enter(World *w, Entity *e, s32 status);
bool sm4sh_attack_exec(World *w, Entity *e);
bool sm4sh_attack_main(World *w, Entity *e);
void sm4sh_hold_tick(World *w, Entity *e);   // the hold's timer (sm4sh_attack.c)
bool sm4sh_hold_cut(World *w, Entity *e);
// Donkey Kong's cargo carry (sm4sh_cargo.c): the carrier's statuses (0x160 .. 0x16E, his only) and the held fighter's (0xBF .. 0xC1)
bool sm4sh_cargo_able(const World *w, const Entity *g);
bool sm4sh_cargo_status(const World *w, const Entity *e, s32 s);
bool sm4sh_cargo_held_status(s32 s);
bool sm4sh_cargo_timed(const World *w, const Entity *e);
void sm4sh_cargo_start(World *w, Entity *g, Entity *v);
void sm4sh_cargo_let_go(World *w, Entity *g, Entity *v);
// The command grabs of the specials and the inhale's hold (sm4sh_inhale.c): a special's grab box that connects (its rule), the catch, the
// caught fighter's statuses (0xDF, 0xE3, 0xE2: enter, the move phase's place, main), the grabber's hold timer, the swallowed one not drawn.
bool sm4sh_special_capture_able(const World *w, const Entity *g, u32 action);
void sm4sh_special_capture(World *w, Entity *g, Entity *v, u32 action);
bool sm4sh_special_capture_foreign(World *w, Entity *g, Entity *v, u32 action);   // another game's fighter: the holder's half (sm4sh_inhale.c)
bool sm4sh_inhale_victim_status(s32 s);
bool sm4sh_inhale_enter(World *w, Entity *e, s32 status);
void sm4sh_inhale_follow(World *w, Entity *e);
void sm4sh_capture_ko(World *w, Entity *e);   // a KO ends the hold the fighter is held in (sm4sh_inhale.c)
bool sm4sh_inhale_main(World *w, Entity *e);
bool sm4sh_inhale_timed(const World *w, const Entity *g);
bool sm4sh_inhale_hidden(const World *w, const Entity *e);
bool sm4sh_inhale_holding(const World *w, const Entity *g);   // the grabber in its capture, swallow or hold statuses
struct Sm4shMscCtx;
bool sm4sh_inhale_sys(struct Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);   // the hold's walk and turn natives
void sm4sh_inhale_exec(World *w, Entity *e);
bool sm4sh_capture_hip_place(World *w, Entity *e);
void sm4sh_capture_hip_after(World *w, Entity *v);   // its place at the throw itself (the launch applied: sm4sh_damage.c throw_hit)   // thrown out of an oriented link: placed by its HipN this tick, no move (sm4sh_inhale.c)
bool sm4sh_egg_lay_inside(const Entity *e);                  // in Egg Lay's egg (0xED; sm4sh_inhale.c)
void sm4sh_egg_lay_damage(World *w, Entity *e, f32 dealt);  // a hit on it: the break nearer (sm4sh_inhale.c)
void sm4sh_egg_lay_stop_tick(Entity *e);                     // a tick of its fighter's stop: the break counts on (sm4sh_inhale.c)
#define S4_EGG_DAMAGE_MUL 0.66F                               // the share of a hit's damage the egg's fighter takes (claim sm4sh.yoshi.egg-hit)
bool sm4sh_capture_victim(const Entity *v);   // in one of the other specials' capture statuses (sm4sh_inhale.c kVictims)
bool sm4sh_capture_held_by(const World *w, const Entity *v, const Entity *atk);   // held in another special's capture by atk (sm4sh_inhale.c)
bool sm4sh_capture_throw_keeps(const World *w, const Entity *v);                   // a throw's hit on it deals its damage only
bool sm4sh_capture_throw_place(World *w, Entity *g, Entity *v);                    // the throw lets go of it where it is
bool sm4sh_capture_sys(World *w, Entity *e, u32 id, const u32 *a, u32 n, u32 *ret);
void sm4sh_throw_now(World *w, Entity *e, u32 id);   // a throw's hit at once, Throw_Specifier id's (sm4sh_damage.c)   // the capture grabber's CatchModule natives
bool sm4sh_cargo_enter(World *w, Entity *e, s32 status);
bool sm4sh_cargo_exec(World *w, Entity *e);
bool sm4sh_cargo_main(World *w, Entity *e);
// The footstool (sm4sh_tread.c): the air group's test, the five statuses, the per-frame wait, the jump's speed factor
bool sm4sh_tread_check(World *w, Entity *e);
bool sm4sh_tread_enter(World *w, Entity *e, s32 status);
bool sm4sh_tread_exec(World *w, Entity *e);
bool sm4sh_tread_main(World *w, Entity *e);
void sm4sh_tread_tick(Entity *e);
f32 sm4sh_tread_jump_mul(World *w, Entity *e, bool mini);
// The wall jump and the cling (sm4sh_wall.c): the wall touch of the frame's move (from the ground correction), the air group's test, the statuses, the per-frame waits
void sm4sh_wall_touch(World *w, Entity *e, f32 side_y0);
bool sm4sh_wall_check(World *w, Entity *e);
bool sm4sh_wall_enter(World *w, Entity *e, s32 status);
bool sm4sh_wall_exec(World *w, Entity *e);
bool sm4sh_wall_main(World *w, Entity *e);
void sm4sh_wall_tick(World *w, Entity *e);
void sm4sh_wall_leave(World *w, Entity *e, s32 old_status);
bool sm4sh_wall_fly_check(World *w, Entity *e);
bool sm4sh_wall_reflect_hold(const Entity *e);
bool sm4sh_wall_bounce_check(World *w, Entity *e);
s32 sm4sh_wall_floor(World *w, Entity *e);          // the tumble meeting the floor: the tech, the floor's bounce or the knockdown (sm4sh_wall.c)
void sm4sh_damage_fly_motion(World *w, Entity *e);  // the tumble's motion by the launch and its rate for the hitstun (sm4sh_damage.c)
void sm4sh_attack_stop_tick(World *w, Entity *e);   // an attack press during hitlag (Ryu's jab series buffers it, sm4sh.ryu.jab-series)
bool sm4sh_damage_enter(World *w, Entity *e, s32 status);
// A split's twin taking over another body's hitstun (sm4sh_split.c).
void sm4sh_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self);
bool sm4sh_damage_exec(World *w, Entity *e);
bool sm4sh_damage_main(World *w, Entity *e);
// The KO's mode (instance int 0x1000002E, msc script_220; sm4sh_damage.c): the blast, the star KO, the screen KO
enum { S4_DEAD_NORMAL = 0, S4_DEAD_STAR = 1, S4_DEAD_FALL = 2 };
// A common effect the game's code asks (the star KO's DeadFlash): args the common entry, pos xyz, size (sm4sh_vfx.h S4VFX_EV_COMMON)
enum { S4_EV_COMMON_FX = 0x7E62 };
s32 sm4sh_dead_mode(const World *w, const Entity *e);
// Dead by the stock rules' position check (GameModule.respawn, before the game's own KO check): the blast (mode 0, as script_220 starts it).
void sm4sh_dead_by_rules(World *w, Entity *e);
// The tumble's launch sound (snd_se_common_futtobi_s / m / l): each tick after the move, in the damage statuses (sm4sh_damage.c).
void sm4sh_damage_fly_se(World *w, Entity *e);
s32 sm4sh_dead_rebirth_wait(World *w, Entity *e);   // Standby's wait after this KO (msc script_226)
// A fighter in the screen KO, for drawing: its place in the camera's space (status floats 0xA .. 0xC; the game draws it there in front
// of the camera, script_225). false: not in one.
bool sm4sh_dead_fall_view(const World *w, const Entity *e, Vec3 *cam_pos);
// The ground attack group (the MSC's catch, attack, escape and guard checks, scripts 42-45); true
// when it changed the status.
bool sm4sh_ground_attack_group(World *w, Entity *e);
// The rest of the common moveset's entry checks (frontend play; sm4sh_attack.c): an aerial or the air
// dodge from the air statuses, the dash attack or up smash from Dash and Run, the down tilt crouching.
bool sm4sh_air_attack_group(World *w, Entity *e);
// The aerial the stick picks now (0 n, 1 f, 2 b, 3 hi, 4 lw; the neutral one where the fighter has no motion of that kind): the C
// AttackAir's choice, and the MSC's ControlModule attack-air kind (sys 0xE 0x10, that plus one).
s32 sm4sh_air_kind(World *w, Entity *e);
bool sm4sh_dash_attack_group(World *w, Entity *e);
bool sm4sh_squat_attack_group(World *w, Entity *e);
// Shield health outside the guard statuses (recovery).
void sm4sh_shield_recover(World *w, Entity *e);
f32 sm4sh_shield_size(World *w, Entity *e, f32 health);

// Game events in the hit log (after the core's SM_HEV_*), and HitEvent.game slots.
enum { S4_HEV_LAUNCH = 10 };
// Hitbox.game of a fighter's box: bits 0..2 the attack level + 1 (ATTACK_SET_ATTACK_LEVEL), bits 8..11 its FacingRestrict + 1 (sm4sh_hit.c op_hitbox)
#define S4_HB_LR_SHIFT 8u
#define S4_HB_LR(hb) ((s32)(((hb)->game >> S4_HB_LR_SHIFT) & 0xFu) - 1)
// bits 12..13: the side of the victim the box may hit (the ACMD's HITBOX_MOD commands on the box's part): S4_HB_CHECK_FRONT its front (the attacker on the
// side it faces; ATTACK_SET_CHECK_FRONT), S4_HB_CHECK_BACK its back (ATTACK_SET_CHECK_BACK), S4_HB_CHECK_FRONT_LR facing against the attacker's lr
// (ATTACK_SET_CHECK_FRONT_LR: Mewtwo's Disable). Claim sm4sh.hit.check-front.
#define S4_HB_CHECK_SHIFT 12u
#define S4_HB_CHECK_MASK (3u << S4_HB_CHECK_SHIFT)
enum { S4_HB_CHECK_FRONT = 1, S4_HB_CHECK_BACK = 2, S4_HB_CHECK_FRONT_LR = 3 };
// bit 14: the box is weight-set (HITBOX_MOD Set_Weight_All_Hitboxes(1) / Set_Weight_Hitbox(id, 1)): a fighter it sends into DamageAir falls by
// common 842 (0.087) a frame for its first common 844 (10) frames (sm4sh_damage.c damage_energies; claim sm4sh.hit.weight-set-gravity)
#define S4_HB_WSET (1u << 14)
// The HITBOX_MOD command (ATTACK_SET_CHECK_FRONT / _BACK / _FRONT_LR(part)) as a check, -1 another command.
s32 sm4sh_hb_check_op(u32 opcode);
// Mark every live box of `part` with the check, and a box just made with the check its part's live boxes have (the game keeps it by part).
void sm4sh_hb_check_set(Hits *h, u32 part, s32 check);
void sm4sh_hb_check_inherit(Hits *h, u32 id);

enum { S4_EV_HITSTUN = 0, S4_EV_DI_X = 1, S4_EV_DI_Y = 2, S4_EV_SDI_X = 3, S4_EV_SDI_Y = 4, S4_EV_STALE = 5, S4_EV_ITEM = 6,
       S4_EV_ARMOR = 7 };
// A weapon the probe does not list (Sm4shWeaponExt.unlisted: Villager's Pocket's release shot) takes this id; the probe names no attacker for its
// hits and reads their damage and knockback as 0 (sp_murabito_n_laser_385 490: the percent rises 2.793)
#define S4_UNLISTED_ITEM_ID 990   // (ARMOR: the hit was taken by armour, sm4sh_damage.c; the probe logs its damage, knockback and hitlag as 0)
// A weapon's HIT event (SM_HEV_HIT, attacker an article) also keeps its hitbox in the slots the DAMAGE / LAUNCH events use: the centre (f32 bits),
// the radius and the element, for the effects' ghost hook when the hit despawns the weapon (sm4sh_vfx_hit_ghost)
enum { S4_EV_GHOST_X = 0, S4_EV_GHOST_Y = 1, S4_EV_GHOST_Z = 2, S4_EV_GHOST_R = 3, S4_EV_GHOST_EL = 4 };

// Oracle feeding of detection (sm4shsim --feed hits): a victim's contacts this tick.
#define S4_FEED_CONTACTS 8
typedef struct Sm4shContactFeed {
    u32 n;
    struct { u8 kind; s8 attacker, hitbox, other; } c[S4_FEED_CONTACTS];
} Sm4shContactFeed;
