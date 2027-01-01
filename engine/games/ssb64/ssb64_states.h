// ssb64_states.h — internal to SSB64's common-state library: the helpers and entry points the
// state files share (ssb64_states.c movement and ledges, ssb64_attack.c attacks and grabs,
// ssb64_damage.c damage/down/rebound/dead/rebirth, ssb64_guard.c shield and rolls).
#pragma once
#include "sm_param.h"
#include "ssb64_game.h"

// The ledge's regrab lockout (ftCommon's 30-frame cliffcatch_wait), or rule.ledge.regrab_frames when a pack sets it
// (research/rules/knobs.md); the sentinel keeps SSB64's 30.
static inline s32 ssb64_cliff_regrab_wait(const World *w)
{
    s32 v = sm_rule_i(SM_P_RULE_LEDGE_REGRAB_FRAMES, SM_PARAM_GAME_SSB64, (u32)w->tick, 30);
    return v;
}

// --- shorthand -------------------------------------------------------------------------------
#define S64_LR(e) ((e)->posture.facing)
#define S64_STICK_X(e) ((e)->input.stick_x)
#define S64_STICK_Y(e) ((e)->input.stick_y)
#define S64_VEL_AIR(e) ((e)->kin.ch[KIN_SELF])
#define S64_VEL_GROUND(e) ((e)->kin.ch[KIN_SELF_GROUND])
#define S64_VEL_DAMAGE(e) ((e)->kin.ch[KIN_KNOCKBACK])
#define S64_VEL_DAMAGE_GROUND(e) ((e)->kin.ch[KIN_KNOCKBACK_GROUND].x)
#define S64_ANIM_FRAME(e) (ssb64_ext(e)->anim_frame)
#define S64_ANIM_SPEED(e) (ssb64_ext(e)->anim_speed)
#define S64_FLAG(e, i) ((e)->sm.script_flags[i])
#define S64_VARS(e, T) ((T *)(e)->sm.vars)
static inline s32 s64_iabs(s32 v) { return v < 0 ? -v : v; }

// FTCATCHKIND masks, the game's bits (ref: src/ft/ftdef.h FTCATCHKIND_MASK_*): a grab of one kind can't take a
// fighter whose capture_immune_mask has its bit
enum {
    SSB64_CATCH_MASK_NONE = 0, SSB64_CATCH_MASK_YOSHISPECIALN = 1 << 0, SSB64_CATCH_MASK_KIRBYSPECIALN = 1 << 1,
    SSB64_CATCH_MASK_TARUCANN = 1 << 2, SSB64_CATCH_MASK_TWISTER = 1 << 3, SSB64_CATCH_MASK_COMMON = 1 << 4,
    SSB64_CATCH_MASK_CAPTAINSPECIALHI = 1 << 5, SSB64_CATCH_MASK_ALL = 0x3F,
};
enum { SSB64_ELEMENT_NORMAL, SSB64_ELEMENT_FIRE, SSB64_ELEMENT_ELECTRIC, SSB64_ELEMENT_SLASH, SSB64_ELEMENT_COIN,
       SSB64_ELEMENT_FREEZING, SSB64_ELEMENT_SLEEP };

// --- status variables (the game's fp->status_vars union; StateMachine.vars) -------------------
typedef struct SSB64DamageVars {
    s32 hitstun_tics;
    s32 is_knockback_over;
    s32 status_id;                  // DamageE1/E2: the reaction to enter when hitlag ends
    u32 coll_mask_curr, coll_mask_prev;
    s32 script_id;                  // Thrown*: which SetDamageThrown subroutine (forward / back)
} SSB64DamageVars;
typedef struct SSB64Attack1Vars { s32 is_goto_followup, interrupt_catch_timer; } SSB64Attack1Vars;
typedef struct SSB64GuardVars {
    s32 release_lag, shield_decay_wait, is_release, slide_tics, is_setoff;
    f32 setoff_frames;
    s32 angle_i;                    // the stick's shield octant (ftCommonGuardUpdateShieldAngle)
    f32 angle_f, rotate_range;      // degrees into it; the stick's lean, 0..1
} SSB64GuardVars;
typedef struct SSB64ReboundVars { f32 anim_speed, rebound_timer; } SSB64ReboundVars;
typedef struct SSB64CatchVars { f32 catch_pull_anim_frames, catch_pull_frame_begin; s32 throw_wait; } SSB64CatchVars;
typedef struct SSB64CaptureVars { s32 is_goto_pulled_wait; } SSB64CaptureVars;
// ref: ftcommon.h ftCommonCaptureCaptainStatusVars (capture_flag: SSB64_CAPTURECAPTAIN_*). The catcher's own
// status vars put its flags at the same place (ftCaptainSpecialHiStatusVars.flags), and the game's
// ftCaptainSpecialHiProcCatch writes the catcher's NOUPDATE through this view.
typedef struct SSB64CaptureCaptainVars { u16 capture_flag; } SSB64CaptureCaptainVars;
enum { SSB64_CAPTURECAPTAIN_THROW = 1 << 1, SSB64_CAPTURECAPTAIN_NOUPDATE = 1 << 2 };
typedef struct SSB64ThrownVars { s32 hitstun_tics_unused, status_id; } SSB64ThrownVars;
typedef struct SSB64DownVars { s32 stand_wait, attack_buffer; } SSB64DownVars;
// status_vars.common.dead: the wait, the KO point (dead.pos: the top KOs' camera target) and the top KOs' phase
// (motion_vars.flags.flag1, kept here: the DamageFall script they play could touch the script flags)
typedef struct SSB64DeadVars { s32 wait, phase; Vec3 pos; } SSB64DeadVars;
typedef struct SSB64RebirthVars {
    s32 halo_lower_wait, halo_despawn_wait, halo_number;
    Vec3 pos, halo_offset;
} SSB64RebirthVars;
typedef struct SSB64EscapeVars { s32 itemthrow_buffer_tics; } SSB64EscapeVars;

// --- a fighter's own variables kept across statuses (ref: fttypes.h FTStruct.passive_vars) --------
// In Entity.sm.inst (no status change touches it). SSB64 sets them only when it makes the fighter
// (ftManagerMakeFighter), so a stored charge survives a lost stock; a hit during the charging statuses
// empties it (their proc_damage), and Samus's air recoil count resets on every landing or ledge catch
// (mpCommonSetFighterLandingParams: ssb64_landing_params).
typedef union SSB64PassiveVars {
    struct { s32 is_expend_tornado; } mario;          // Mario, Luigi (ftMarioSpecialLw)
    struct { s32 charge_level; } donkey;              // Giant Punch, 0..FTDONKEY_GIANTPUNCH_CHARGE_MAX
    struct { s32 charge_level, charge_recoil; } samus;   // Charge Shot, 0..FTSAMUS_CHARGE_MAX; air shots since landing
    struct { s32 falcon_punch_unk; } captain;
    struct { s32 unk_0x0; } purin;
    struct { s32 is_thunder_destroy; } pikachu;       // Thunder's bolt is gone (wpPikachuThunderHeadSetDestroy)
    struct { s32 is_thunder_destroy, trail_id; s16 trail_x[12], trail_y[12]; } ness;   // PK Thunder's ball is gone; its recorded places
    struct { EntityHandle boomerang; } link;          // the Boomerang he has out (SM_NO_ENTITY, or a stale handle, none)
    // Kirby (ref: ftkirby.h FTKirbyPassiveVars): the ability he has (the nFTKind of the fighter copied, Kirby's own
    // when none), the charges of the copied Charge Shot and Giant Punch, and Link's boomerang he threw (an entity index)
    struct {
        s32 copy_id, copysamus_charge_level, copysamus_charge_recoil, copydonkey_charge_level, copycaptain_falcon_punch_unk,
            copypurin_unk, is_ignore_losecopy;
        s8 copylink_boomerang;
    } kirby;
} SSB64PassiveVars;
_Static_assert(sizeof(SSB64PassiveVars) <= sizeof(((StateMachine *)0)->inst), "passive vars");
#define S64_PASSIVE(e) ((SSB64PassiveVars *)(e)->sm.inst)
// ref: mpCommonSetFighterLandingParams (the parts that are sim state): a fighter's landing or ledge catch
void ssb64_landing_params(World *w, Entity *e);

// --- helpers from ssb64_states.c ----------------------------------------------------------------
void ssb64s_set(World *w, Entity *e, s32 st);                       // ftMainSetStatus(st, 0, 1, NONE)
void ssb64s_wait_set(World *w, Entity *e);                          // ftCommonWaitSetStatus
void ssb64s_fall_set(World *w, Entity *e);                          // ftCommonFallSetStatus
void ssb64s_wait_or_fall(World *w, Entity *e);                      // mpCommonSetFighterWaitOrFall
void ssb64s_set_ground(Entity *e);                                  // mpCommonSetFighterGround
void ssb64s_set_air(Entity *e);                                     // mpCommonSetFighterAir
void ssb64s_stop_vel_all(Entity *e);                                // ftPhysicsStopVelAll
void ssb64s_clamp_air_x_max(const World *w, Entity *e);             // ftPhysicsClampAirVelXMax
void ssb64s_ground_friction(Entity *e, f32 friction);               // ftPhysicsSetGroundVelFriction
void ssb64s_ground_transfer_air(Entity *e);                         // ftPhysicsSetGroundVelTransferAir
void ssb64s_phys_ground_friction(World *w, Entity *e);              // ftPhysicsApplyGroundVelFriction
void ssb64s_phys_ground_transn(World *w, Entity *e);                // ftPhysicsApplyGroundVelTransN
void ssb64s_phys_ground_friction_or_transn(World *w, Entity *e);    // ftPhysicsApplyGroundFrictionOrTransN
void ssb64s_phys_air_drift_fastfall(World *w, Entity *e);           // ftPhysicsApplyAirVelDriftFastFall
void ssb64s_phys_air_drift(World *w, Entity *e);                    // ftPhysicsApplyAirVelDrift
void ssb64s_phys_air_friction(World *w, Entity *e);                 // ftPhysicsApplyAirVelFriction
void ssb64s_map_on_cliff_edge(World *w, Entity *e);                 // mpCommonProcFighterOnCliffEdge
void ssb64s_map_fall_on_ground_break(World *w, Entity *e);          // mpCommonSetFighterFallOnGroundBreak
void ssb64s_map_fall_on_edge_break(World *w, Entity *e);            // mpCommonSetFighterFallOnEdgeBreak
void ssb64s_map_update_kinetics(World *w, Entity *e);               // mpCommonUpdateFighterKinetics
bool ssb64s_map_on_edge(World *w, Entity *e);                       // mpCommonCheckFighterOnEdge
void ssb64s_wait_interrupt(World *w, Entity *e);                    // ftCommonWaitProcInterrupt
void ssb64s_fall_interrupt(World *w, Entity *e);                    // ftCommonFallProcInterrupt
void ssb64s_damagefall_interrupt(World *w, Entity *e);              // ftCommonDamageFallProcInterrupt
void ssb64s_anim_end_wait(World *w, Entity *e);                     // ftAnimEndSetWait
void ssb64s_anim_end_fall(World *w, Entity *e);                     // ftAnimEndSetFall
void ssb64s_cliffcatch_set(World *w, Entity *e);                    // ftCommonCliffCatchSetStatus
u32 ssb64s_cliff_flag(Entity *e);                                   // ledge catch allowed (regrab lockout)
// The cross-game ledge hooks (XgRules.ledge_held, .ledge_release; sm_xhit.h), in ssb64_states.c.
s32 ssb64_ledge_held(const World *w, const Entity *e, s32 *facing);
void ssb64_ledge_release(World *w, Entity *e);
bool ssb64s_gate_kneebend(World *w, Entity *e);                     // ftCommonKneeBendCheckInterruptCommon
bool ssb64s_gate_pass(World *w, Entity *e);                         // ftCommonPassCheckInterruptCommon
bool ssb64s_ground_gates(World *w, Entity *e);                      // ftCommonGroundCheckInterrupt
f32 ssb64s_stick_angle(const Entity *e);                            // ftParamGetStickAngleRads

// The common checks a fighter's own statuses reuse (ssb64_states.c; Donkey Kong's cargo hold)
s32 ssb64s_walk_status(s32 stick_x);                                // ftCommonWalkGetWalkStatus
void ssb64s_walk_physics(World *w, Entity *e);                      // ftCommonWalkProcPhysics
bool ssb64s_input_wait(const Entity *e);                            // ftCommonWaitCheckInputSuccess
bool ssb64s_input_walk(const Entity *e);                            // ftCommonWalkCheckInputSuccess
bool ssb64s_input_turn(const Entity *e);                            // ftCommonTurnCheckInputSuccess
s32 ssb64s_kneebend_input_common(const World *w, Entity *e);        // ftCommonKneeBendGetInputTypeCommon (1 stick, 2 button)
bool ssb64s_kneebend_button_release(const Entity *e);
void ssb64s_jump_force_button(s32 stick_x, s32 *out_x, s32 *out_y, bool shorthop);   // ftCommonJumpGetJumpForceButton
bool ssb64s_input_pass(Entity *e);                                  // ftCommonPassCheckInputSuccess
void ssb64s_pass_set_param(World *w, Entity *e, s32 status, f32 frame_begin, u32 preserve);   // ftCommonPassSetStatusParam

// --- gates implemented with their states (ssb64_attack.c, ssb64_guard.c) -------------------------
bool ssb64_gate_catch(World *w, Entity *e);                         // ftCommonCatchCheckInterruptCommon
bool ssb64_gate_catch_dashrun(World *w, Entity *e);                 // ftCommonCatchCheckInterruptDashRun
bool ssb64_gate_attack_s4(World *w, Entity *e);                     // ftCommonAttackS4CheckInterruptCommon
bool ssb64_gate_attack_s4_dash(World *w, Entity *e);                // ... CheckInterruptDash
bool ssb64_gate_attack_s4_turn(World *w, Entity *e, s32 lr);        // ... CheckInterruptTurn
bool ssb64_gate_attack_hi4(World *w, Entity *e);
bool ssb64_gate_attack_lw4(World *w, Entity *e);
bool ssb64_gate_attack_s3(World *w, Entity *e);
bool ssb64_gate_attack_hi3(World *w, Entity *e);
bool ssb64_gate_attack_lw3(World *w, Entity *e);
bool ssb64_gate_attack1(World *w, Entity *e);                       // ftCommonAttack1CheckInterruptCommon
bool ssb64_gate_attack_dash(World *w, Entity *e);
bool ssb64_gate_attack_air(World *w, Entity *e);
bool ssb64_gate_guard_on(World *w, Entity *e);                      // ftCommonGuardOnCheckInterruptCommon
bool ssb64_gate_guard_on_dashrun(World *w, Entity *e, s32 slide);
bool ssb64_gate_escape_dash(World *w, Entity *e);                   // ftCommonEscapeCheckInterruptDash
bool ssb64_gate_escape_special_n_donkey(World *w, Entity *e);       // ftCommonEscapeCheckInterruptSpecialNDonkey
s32 ssb64_escape_status(const Entity *e);                           // ftCommonEscapeGetStatus (-1 none)
void ssb64_escape_set(World *w, Entity *e, s32 status, s32 itemthrow_buffer_tics);   // ftCommonEscapeSetStatus
bool ssb64_gate_appeal(World *w, Entity *e);
void ssb64_throw_update(World *w, Entity *e);                       // ftCommonThrowProcUpdate
const StateDef *ssb64_attack100_state(s32 fkind, s32 status);   // the third jab (Attack13, 220) and the rapid jab (220..222, Link and Captain Falcon 221..223)

// --- grabs of every kind: the capture framework (ssb64_capture.c) --------------------------------
// ref: ftParamSetCatchParams: the status grabs with its attack colls (is_catchstatus), of kind `mask`
// (SSB64_CATCH_MASK_*); proc_catch runs on the grabber when it takes someone, proc_capture on the one
// taken (SSB64_PROC_CATCH* / SSB64_PROC_CAPTURE*, dispatched by ssb64_proc_catch / ssb64_proc_capture).
void ssb64_set_catch_params(Entity *e, u8 mask, u8 proc_catch, u8 proc_capture);
// The start every proc_capture shares (ref: ftCommonCapturePulledProcCapture, ftCommonCaptureCaptainProcCapture,
// ftCommonCaptureKirbyProcCapture ...): the victim's proc_damage, what it held is released (a damage release),
// or, with `release_holder`, the one holding it lets go; then it is held by `holder`, facing it.
void ssb64_capture_begin(World *w, Entity *vic, Entity *holder, bool release_holder);
// ref: ftCommonThrownReleaseThrownUpdateStats: the victim leaves its holder, launched by the holder's
// throw desc (SetThrow), facing `lr`; script_id picks the thrown motion's SetDamageThrown subroutine.
void ssb64_thrown_release_update(World *w, Entity *e, s32 lr, s32 script_id, bool is_proc_status);
// The common grab's procs (ssb64_attack.c)
void ssb64_catchpull_proc_catch(World *w, Entity *e);               // ftCommonCatchPullProcCatch
void ssb64_capturepulled_proc_capture(World *w, Entity *e, Entity *holder); // ftCommonCapturePulledProcCapture
// Captain Falcon's (ssb64_ft_captain.c)
void ssb64_captain_hi_proc_catch(World *w, Entity *e);              // ftCaptainSpecialHiProcCatch
void ssb64_capturecaptain_proc_capture(World *w, Entity *e, Entity *holder); // ftCommonCaptureCaptainProcCapture (ssb64_capture.c)
void ssb64_captain_hi_proc_status(World *w, Entity *e);             // ftCaptainSpecialHiProcStatus
void ssb64_captain_lw_proc_status(World *w, Entity *e);             // ftCaptainSpecialLwProcStatus
void ssb64_captain_lw_proc_hit(World *w, Entity *e);                // ftCaptainSpecialLwProcHit (proc_hit, proc_shield)
bool ssb64_captain_special(World *w, Entity *e, s32 which, bool enter);
// Mario's and Luigi's specials (ssb64_ft_mario.c): the Fireball, Super Jump Punch and Tornado
bool ssb64_mario_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_mario_special_state(s32 status);
void ssb64_mario_n_accessory(World *w, Entity *e);                  // ftMarioSpecialNProcAccessory
// Donkey Kong's and Samus's neutral specials (ssb64_ft_donkey.c, ssb64_ft_samus.c), on the stored charge
bool ssb64_donkey_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_donkey_state(s32 status);
void ssb64_donkey_n_proc_damage(World *w, Entity *e);               // ftDonkeySpecialNProcDamage
// Donkey Kong's cargo hold (ssb64_ft_donkey.c, ssb64_attack.c): ThrowF's end shoulders the victim
void ssb64_donkey_throwf_wait_set(World *w, Entity *e);             // ftDonkeyThrowFWaitSetStatus
void ssb64_donkey_throwf_damage_set(World *w, Entity *e);           // ftDonkeyThrowFDamageSetStatus
bool ssb64_donkey_carrying(const Entity *e);                        // status in ThrowFStart..ThrowFEnd
bool ssb64_donkey_cargo(const Entity *e);                           // carrying, or its throw (ThrowFF, ThrowAirFF)
void ssb64_donkey_xg_let_go(World *w, Entity *e, bool cut);         // another game's cargo gone (cut: mashed out)
void ssb64_shouldered_set(World *w, Entity *vic);                   // ftCommonCaptureShoulderedSetStatus
s32 ssb64_damage_level_kb(f32 knockback);                           // ftCommonDamageGetDamageLevel(ftParamGetHitStun(kb))
void ssb64_breakout_mash(Entity *e);
void ssb64_damage_physics(World *w, Entity *e);                     // ftCommonDamageCommonProcPhysics
void ssb64_thrown_physics(World *w, Entity *e);                     // ftCommonThrownProcPhysics                                // ftCommonCaptureTrappedUpdateBreakoutVars
bool ssb64_samus_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_samus_state(s32 status);
void ssb64_samus_n_proc_damage(World *w, Entity *e);                // ftSamusSpecialNProcDamage
// Ness's PSI Magnet (ssb64_ft_ness.c), on the absorber
bool ssb64_ness_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_ness_state(s32 status);
void ssb64_ness_n_accessory(World *w, Entity *e);                   // ftNessSpecialNProcAccessory
void ssb64_ness_proc_absorb(World *w, Entity *e);                   // ftNessSpecialLwProcAbsorb
const StateDef *ssb64_captain_state(s32 status);
// Link's Boomerang, Spin Attack and Bomb (ssb64_ft_link.c)
bool ssb64_link_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_kirby_copylink_state(s32 status);             // Kirby's Copy Link statuses 287..292
void ssb64_kirby_copylink_set(World *w, Entity *e, bool air);       // ftKirbyCopyLinkSpecialN[Air]SetStatus
const StateDef *ssb64_link_state(s32 status);
void ssb64_link_n_proc_status(World *w, Entity *e);                 // ftLinkSpecialNProcStatus
void ssb64_link_hi_proc_status(World *w, Entity *e);                // ftLinkSpecialHiProcStatus
void ssb64_link_hi_proc_damage(World *w, Entity *e);                // ftLinkSpecialHiProcDamage
void ssb64_link_hi_proc_passive(World *w, Entity *e);               // ftLinkSpecialHiProcEffect
// Held items (Link's bomb) and the LightThrow statuses (ssb64_ft_link.c)
const StateDef *ssb64_item_state(s32 status);                       // LightGet .. LiftTurn, LightThrow*, HeavyThrow* (100..125)
void ssb64_item_heavyget_proc_damage(World *w, Entity *e);          // ftCommonHeavyGetProcDamage
bool ssb64_item_heavythrow_check(World *w, Entity *e);              // ftCommonHeavyThrowCheckInterruptCommon
const StateDef *ssb64_item_dk_heavythrow_state(s32 status);        // Donkey Kong's HeavyThrow* (246..249)
Entity *ssb64_held_item(World *w, Entity *fp);                      // fp->item_gobj
void ssb64_item_destroy_held(World *w, Entity *fp);                 // itMainDestroyItem on a KO
void ssb64_link_on_dead(World *w, Entity *fp);                      // ftManagerDestroyFighterWeapons, the held item
void ssb64_item_throw_set(World *w, Entity *e, s32 status);         // ftCommonItemThrowSetStatus
bool ssb64_item_get_check(World *w, Entity *e);                       // ftCommonGetCheckInterruptCommon
bool ssb64_item_throw_a(World *w, Entity *e);                       // ftCommonLightThrowCheckItemTypeThrow
bool ssb64_item_throw_decide(World *w, Entity *e);                  // ftCommonLightThrowDecideSetStatus (on the A press)
bool ssb64_item_throw_dash(World *w, Entity *e);                    // ... LightThrowDash
bool ssb64_item_throw_guard(World *w, Entity *e);                   // ftCommonLightThrowCheckInterruptGuardOn
bool ssb64_item_throw_escape(World *w, Entity *e, s32 *buffer);     // ftCommonLightThrowCheckInterruptEscape
bool ssb64_item_throw_air(World *w, Entity *e);                     // the aerial branch of ftCommonAttackAirCheckInterruptCommon
void ssb64_item_drop(World *w, Entity *fp);                         // ftSetupDropItem
// Kirby's Final Cutter, Stone, Inhale and copies (ssb64_ft_kirby.c)
bool ssb64_kirby_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_kirby_state(s32 status);
void ssb64_kirby_load_weapons(SSB64Char *c);
void ssb64_kirby_proc_status(World *w, Entity *e, u8 which);      // the ProcStatus of the statuses that set one
// Kirby's copied Giant Punch and Charge Shot run Donkey Kong's and Samus's code on his own statuses
const StateDef *ssb64_kirby_copydonkey_state(s32 status);
void ssb64_kirby_copydonkey_set(World *w, Entity *e, bool air);
const StateDef *ssb64_kirby_copysamus_state(s32 status);
void ssb64_kirby_copysamus_set(World *w, Entity *e, bool air);
void ssb64_kirby_accessory(World *w, Entity *e);                   // a copied ability's proc_accessory
void ssb64_kirby_star_proc_hit(World *w, Entity *e);                // ftCommonThrownCommonStarProcHit
void ssb64_kirby_init(Entity *e);                                  // a new Kirby: no ability copied (ftManagerMakeFighter)
void ssb64_kirby_lose_copy_check(World *w, Entity *e);              // ftKirbySpecialNDamageCheckLoseCopy
void ssb64_kirby_lose_copy_appeal(World *w, Entity *e);             // the taunt (ftCommonAppealSetStatus)
void ssb64_kirby_proc_catch(World *w, Entity *e, u8 which);         // ftKirbySpecialNCatchProcCatch ...
void ssb64_kirby_proc_capture(World *w, Entity *vic, Entity *holder);   // ftCommonCaptureKirbyProcCapture
// Inhale holding another game's fighter (the boundary's hold, sm_xhit.h): his statuses that hold it (XgRules.holding), where it is held
// (XgRules.hold_point: pulled into the mouth, then inside him), and his side of a let-go (true: handled)
bool ssb64_kirby_n_holding(const World *w, const Entity *e);
bool ssb64_kirby_xg_hold_point(World *w, const Entity *e, Vec3 *out);
bool ssb64_kirby_xg_let_go(World *w, Entity *e, u8 how);
const StateDef *ssb64_kirby_common_state(s32 status);               // CaptureKirby, CaptureWaitKirby, ThrownKirbyStar, ThrownCopyStar
// Jigglypuff's Pound, Sing and Rest (ssb64_ft_purin.c)
bool ssb64_purin_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_purin_state(s32 status);
// Yoshi's Egg Throw and Yoshi Bomb (ssb64_ft_yoshi.c)
bool ssb64_yoshi_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_yoshi_state(s32 status);
void ssb64_yoshi_hi_proc_damage(World *w, Entity *e);               // ftYoshiSpecialHiProcDamage
void ssb64_yoshi_proc_status(World *w, Entity *e, u8 which);        // ftYoshiSpecialNProcStatus / AirN / ftCommonYoshiEggProcStatus
void ssb64_yoshi_n_proc_catch(World *w, Entity *e, bool air);       // ftYoshiSpecialNCatchProcCatch / AirNCatchProcCatch
void ssb64_yoshi_capture(World *w, Entity *e, Entity *holder);      // ftCommonCaptureYoshiProcCapture
const StateDef *ssb64_yoshi_common_state(s32 status);               // CaptureYoshi, YoshiEgg
void ssb64_yoshi_egg_trap(World *w, Entity *e);                     // ftCommonYoshiEggProcTrap (a hit on the egg)
// Pikachu's Quick Attack (ssb64_ft_pikachu.c)
bool ssb64_pikachu_special(World *w, Entity *e, s32 which, bool enter);
void ssb64_pikachu_n_accessory(World *w, Entity *e);                // ftPikachuSpecialNProcAccessory
void ssb64_pikachu_jolt_make(World *w, Entity *e, Vec3 pos, Vec3 vel);   // wpPikachuThunderJoltAirMakeWeapon (Kirby's copy too)
void ssb64_mario_fireball_make(World *w, Entity *e, Vec3 pos, s32 index);   // wpMarioFireballMakeWeapon (Kirby's copy too)
void ssb64_fox_blaster_make(World *w, Entity *e, Vec3 pos);          // wpFoxBlasterMakeWeapon (Kirby's copy too)
void ssb64_ness_pkfire_make(World *w, Entity *e, Vec3 pos, Vec3 vel, f32 angle);   // wpNessPKFireMakeWeapon (Kirby's copy too)
const StateDef *ssb64_pikachu_state(s32 status);
extern const StateDef kSSB64CaptureStates[SSB64_ST_COUNT];
// CaptureCaptain's pull (ssb64_capture.c): from the victim's TopN plus its kind's offset to the catcher's hand
// (ftCommonCaptureCaptainUpdatePositions), and a pull clamped to max units
Vec3 ssb64_capturecaptain_offset(World *w, Entity *catcher, Entity *vic);
Vec3 ssb64_capture_clamp(Vec3 v, f32 max);
void ssb64_map_project_floor(World *w, Entity *e);                  // mpCommonUpdateFighterProjectFloor

// --- entries used across files ----------------------------------------------------------------
void ssb64_catch_set(World *w, Entity *e);                          // ftCommonCatchSetStatus
void ssb64_catch_release(World *w, Entity *e);                      // ftCommonCatchCaptureSetStatusRelease
void ssb64_thrown_lose_grip(World *w, Entity *e);                   // ftCommonThrownReleaseFighterLoseGrip
void ssb64_thrown_decide_lose_grip(World *w, Entity *e, Entity *other); // ftCommonThrownDecideFighterLoseGrip
void ssb64_thrown_release_damage(World *w, Entity *e);              // ftCommonThrownSetStatusDamageRelease
void ssb64_thrown_release_nodamage(World *w, Entity *e);            // ftCommonThrownSetStatusNoDamageRelease
// Grabs across games (sm_xhit.h; ssb64_attack.c).
void ssb64_xg_throw(World *w, Entity *e, Entity *v, s32 lr);
void ssb64_xg_lay(World *w, Entity *e, Entity *v, s32 damage);   // (Egg Lay's lay of another game's fighter)
void ssb64_xg_shoulder(World *w, Entity *e, Entity *v);          // (Donkey Kong's cargo of another game's fighter: the shouldering)
bool ssb64_yoshi_n_holding(const World *w, const Entity *e);
bool ssb64_xg_hold_point(const World *w, const Entity *g, Vec3 *out);
s32 ssb64_xg_holding(const World *w, const Entity *g);
void ssb64_xg_let_go(World *w, Entity *g, u8 how);
bool ssb64_xg_capturable(const World *w, const Entity *v, const Entity *g);
void ssb64_xg_capture(World *w, Entity *v, const Entity *g);
void ssb64_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir);
void ssb64_xg_egg(World *w, Entity *e, const XEggLay *lay);   // (ssb64_ft_yoshi.c)
Vec3 ssb64_xg_hold_anchor(const World *w, const Entity *v);
void ssb64_xg_held_hit(World *w, Entity *v, const XHit *h);
void ssb64_xg_release(World *w, Entity *v, u8 how, const XHit *h);
f32 ssb64_xg_knockback(World *w, const Entity *vic, const XHit *x, f32 percent_before);
void ssb64_thrown_update_damage(World *w, Entity *e);               // ftCommonThrownUpdateDamageStats
void ssb64_guard_setoff_set(World *w, Entity *e);                   // ftCommonGuardSetOffSetStatus
void ssb64_shieldbreak_set(World *w, Entity *e);                    // ftCommonShieldBreakFlyCommonSetStatus
void ssb64_furasleep_set(World *w, Entity *e);                      // ftCommonFuraSleepSetStatus
void ssb64_shieldbreak_fly_set(World *w, Entity *e);                // ftCommonShieldBreakFlySetStatus
void ssb64_rebound_wait_set(World *w, Entity *e);                   // ftCommonReboundWaitSetStatus
void ssb64_damagefall_set(World *w, Entity *e);                     // ftCommonDamageFallSetStatusFromDamage
void ssb64_damage_goto(World *w, Entity *e);                        // ftCommonDamageGotoDamageStatus
void ssb64_damage_update_main(World *w, Entity *e);                 // ftCommonDamageUpdateMain
void ssb64_damage_flyroll_pitch(Entity *e);                         // ftCommonDamageFlyRollUpdateModelPitch
void ssb64_downbounce_set(World *w, Entity *e);                     // ftCommonDownBounceSetStatus
bool ssb64_dead_check(World *w, Entity *e);                         // ftCommonDeadCheckInterruptCommon
void ssb64_dead_enter(World *w, Entity *e);                         // the same, KO'd wherever it is
void ssb64_proc_passive(World *w, Entity *e);                       // the status's proc_passive
void ssb64_proc_lagupdate(World *w, Entity *e);                     // proc_lagupdate
void ssb64_capture_pulled_physics(World *w, Entity *e);             // ftCommonCapturePulledProcPhysics
void ssb64_capture_attach(World *w, Entity *e, Vec3 *pos, Vec3 *rot);   // ftCommonCapturePulledRotateScale
void ssb64_split_fallspecial(World *w, Entity *e);                  // a split's twin waking helpless (ssb64_split.c)
s32 ssb64s_kneebend_left(World *w, const Entity *e);                // a split's carry: the squat's frames left
void ssb64s_kneebend_split(World *w, Entity *e, s32 n);              // ... a twin's squat with n left
void ssb64_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self);   // ... its hitstun

// ref: ftCommonFallSpecialSetStatus (drift is a fraction of air_speed_max_x; landing_lag the landing's anim speed)
void ssb64_fallspecial_set(World *w, Entity *e, f32 drift, bool is_fall_accelerate, bool is_goto_landing, f32 landing_lag,
                           bool is_allow_interrupt);
void ssb64_landingfallspecial_set(World *w, Entity *e, bool is_allow_interrupt, f32 anim_speed);
void ssb64s_wait_or_landing(World *w, Entity *e);                   // mpCommonSetFighterWaitOrLanding
void ssb64s_gravity(Entity *e, f32 gravity, f32 tvel);              // ftPhysicsApplyGravityClampTVel
bool ssb64s_air_x_dec(Entity *e, f32 clamp);                        // ftPhysicsCheckClampAirVelXDec
void ssb64s_air_x_stick(Entity *e, s32 min, f32 vel, f32 clamp);    // ftPhysicsClampAirVelXStickRange
// ftPhysicsGetAirVelTransN: the motion's TransN this frame as an air velocity (x along the facing's
// world x, y, z); ftPhysicsApplyAirVelTransNAll sets the whole of vel_air to it.
Vec3 ssb64s_air_vel_transn(const Entity *e);
void ssb64s_air_x_friction(Entity *e, f32 friction);                // ftPhysicsApplyAirVelXFriction
f32 ssb64s_material_friction(const Entity *e);                      // dMPCollisionMaterialFrictions[floor material]

// --- specials: the common gates' per-fighter entries (ref: dFTCommonSpecial*StatusList) ----------
enum { SSB64_SPECIAL_N, SSB64_SPECIAL_HI, SSB64_SPECIAL_LW, SSB64_SPECIAL_AIR_N, SSB64_SPECIAL_AIR_HI, SSB64_SPECIAL_AIR_LW };
// Whether the fighter's special `which` is implemented; with `enter`, enter it. A fighter without
// it keeps what it was doing (the gate passes on), as before specials existed.
bool ssb64_fox_special(World *w, Entity *e, s32 which, bool enter);
const StateDef *ssb64_fox_state(s32 status);

// State tables of the other files (sparse, indexed by status id; NULL name = not there).
extern const StateDef kSSB64AttackStates[SSB64_ST_COUNT];
extern const StateDef kSSB64DamageStates[SSB64_ST_COUNT];
extern const StateDef kSSB64GuardStates[SSB64_ST_COUNT];
// Mario's own statuses we implement (from SSB64_ST_SPECIALSTART).
const StateDef *ssb64_mario_state(s32 status);
