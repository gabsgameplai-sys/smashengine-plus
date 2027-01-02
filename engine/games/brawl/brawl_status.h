// brawl_status.h — Brawl's status table, uniq processes and kinetic energies (brawl_status.c), and
// the fix-position phase (brawl_psa.c).
#pragma once
#include "brawl_game.h"

// The status's per-frame exec (ref: soStatusModuleImpl::execStatus -> the uniq process).
void brawl_damage_fall_enable(BrawlExt *x);   // (Damage_Fall's air groups once its no-action time is out)
void brawl_status_exec(World *w, Entity *e);
// The status's execStop on a hitlag frame (SDI and the like).
void brawl_status_exec_stop(World *w, Entity *e);
// Energies update and the position integrates their sum (ref: soKineticModuleGenericImpl).
void brawl_kinetics_update(World *w, Entity *e);
// After the map correction: whether the fighter stands on the ground, for next frame's ground movement
// energy (brawl_kinetics_update).
void brawl_ground_movement_note(Entity *e);
// The fix-position phase: subaction and action scripts, then the transition check.
void brawl_fix_position(World *w, Entity *e);
// Status name as the probe prints it (NULL if unknown).
const char *brawl_status_name(s32 status);

// Status entry pieces brawl_change_status uses (brawl_status.c).
void brawl_status_exit(World *w, Entity *e, s32 status, s32 next);
void brawl_status_fixpos(World *w, Entity *e);
void brawl_status_post(World *w, Entity *e);                  // after the transition check (processHit)                // the uniq process's fix-position part
void brawl_status_enter(World *w, Entity *e, s32 status);   // situation, energies, uniq init

// The combo module (brawl_psa.c): per-frame update, status change.
void brawl_combo_update(Entity *e);
void brawl_combo_status(Entity *e, s32 status);

// ref: ftKineticTransactor::changeKinetic: the energies of a kinetic type (brawl_status.c).
void brawl_change_kinetic(World *w, Entity *e, s32 type);
// ref: ftStatusUniqProcessAttackAirInheritJumpAerialM / ftStatusUniqProcessEscapeAirInheritJumpAerialM (initStatus 0x8089D138 / 0x8089D50C,
// execFixPos 0x8089D418 / 0x8089D670): the uniq processes the builders of Ness, Lucas and Yoshi set for Attack_Air (0x33) and Escape_Air (0x21)
// (Status.setUniqProc 51 / 33). Out of an air jump's motion (25 / 26) the jump's animation stays as the 2nd one at full weight and kinetic 79
// carries its rise until that animation ends (then 19); claim brawl.jump.aerial-inherit. Called from those fighters' init_common / fixpos_common.
void brawl_inherit_jump_aerial_init(World *w, Entity *e, s32 status);
void brawl_inherit_jump_aerial_fixpos(World *w, Entity *e, s32 status);
void brawl_walk_util_init(World *w, Entity *e, const s32 tab[3], f32 mul);
void brawl_walk_util_exec(World *w, Entity *e, const s32 tab[3], f32 mul);
// A stop / damage energy reset to a speed that brakes by `brake` per frame (mode 2: the airborne
// damage decay), and enabled (brawl_status.c).
void brawl_energy_reset(Entity *e, int id, s32 mode, f32 sx, f32 sy, f32 brake);
// An energy's resetEnergy(mode, speed) as the game's uniq processes call it, then turned on (brawl_status.c).
void brawl_ke_reset(World *w, Entity *e, int id, s32 mode, f32 sx, f32 sy);
void brawl_control_mul_x(Entity *e, f32 accel_mul, f32 speed_mul);
// ftStatusUniqProcessShoot's walks (Snake's grenade hold, brawl_ft_snake.c): false when `status` is not RA-Basic 2 / 3
bool brawl_shoot_walk_init(World *w, Entity *e, s32 status);
bool brawl_shoot_walk_exec(World *w, Entity *e, s32 status);
// Donkey Kong's cargo walk (Shoulder_Walk, 0x122): the walk's speed and motion pick on motions 474 / 473 / 472
void brawl_cargo_walk_init(World *w, Entity *e, bool heavy_item);   // (Shoulder_Walk 0x122; SuperLiftWalk 0x118 with a heavy item: motions 465 / 464 / 463)
void brawl_cargo_walk_exec(World *w, Entity *e, bool heavy_item);
void brawl_walk_init_tab(World *w, Entity *e, const s32 tab[3], f32 mul);   // a walk on three motions (fast, middle, slow) at a speed scale
void brawl_walk_exec_tab(World *w, Entity *e, const s32 tab[3], f32 mul);
// Kinetic.addSpeed (ftKineticTransactor::addSpeed): x times the facing to the first enabled of the control, stop, motion
// energies, y to the first of gravity, stop, motion (brawl_psa.c).
void brawl_add_speed(World *w, Entity *e, f32 sx, f32 sy);

// Helpers shared by the runtime files.
Vec3 brawl_transn_now(const World *w, const Entity *e);
u32 brawl_button_mask(s32 slot);
void brawl_pad_clear_log(Entity *e);
void brawl_set_motion_frame(World *w, Entity *e, f32 frame);
// A subaction's animation end frame and TransN's translation there (0 if it has none).
f32 brawl_motion_end(const World *w, const Entity *e, s32 sub);
Vec3 brawl_motion_transn_end(const World *w, const Entity *e, s32 sub);
Entity *brawl_spawn_entry_at(World *w, CharId chr, s32 port, Vec3 pos, s32 facing, bool mid_frame, s32 slot);
void brawl_advance_created(World *w, Entity *e);   // run the rest of a mid-frame creation's frame
// Leave / land on the ground (situation change; ref: soSituationModuleImpl via soGroundModule).
void brawl_set_situation(World *w, Entity *e, Situation s);

// The jostle (brawl_jostle.c): the pass over every Brawl fighter (soJostleManager, the end of the last frame's
// processHit, run as this frame begins), the jostle energy's update (brawl_kinetics_update) and the box other
// games' bodies meet (XgRules.jostle_box).
void brawl_jostle_update(World *w);
void brawl_jostle_energy(World *w, Entity *e);
bool brawl_xg_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi);

// The approximate specials' template (brawl_special.c): a fighter status without a uniq process here
// ends with its motion, lands, and can't run forever; status entry keeps the chain's bookkeeping.
// The turn module (soTurnModuleImpl): a uniq process starts a turn (set); it updates once a frame before the
// status exec; brawl_turn_angle gives the model's y rotation (degrees) on top of turn_lr's facing.
void brawl_turn_set(Entity *e, u8 table);
void brawl_turn_update(const World *w, Entity *e);
f32 brawl_turn_angle(const World *w, const Entity *e);
void brawl_turn_end(Entity *e);
// the gravity energy's parameters (accel, terminal speed: reset_gravity's), its speed kept
void brawl_gravity_params(World *w, Entity *e);
// ftUtil::isBodyUp: lying face up (Down's motion, requirement 0x2715)
bool brawl_body_up(const World *w, const Entity *e);
void brawl_sp_exec(World *w, Entity *e);
void brawl_sp_enter(World *w, Entity *e, s32 status);

// A soKineticEnergyNormal step on a BrawlEnergy (the articles' energies: brawl_art_pk.c)
void brawl_energy_normal_update(BrawlEnergy *en);
// The floor friction of the fighter's touched floor material (the stage's SCLA; 1 in the air or without an entry). Claim brawl.ke.floor-friction.
f32 brawl_floor_friction(const World *w, const Entity *e);
