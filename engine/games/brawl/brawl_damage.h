// brawl_damage.h — Brawl's damage module and transactor (what a hit does to its victim) and the
// damage statuses (Damage, Damage_Air, Damage_Fly, Damage_Fall, Dead, Standby).
#pragma once
#include "brawl_game.h"

enum {
    BST_GUARD_ON = 0x1A, BST_GUARD = 0x1B, BST_GUARD_OFF = 0x1C, BST_GUARD_DAMAGE = 0x1D, BST_ESCAPE = 0x1E,
    BST_REBOUND_STOP = 0x22, BST_REBOUND = 0x23, BST_ATTACK = 0x24, BST_ATTACK_S4 = 0x2C,
    BST_CATCH = 0x34, BST_CATCH_PULL = 0x35, BST_CATCH_WAIT = 0x39, BST_THROW = 0x3C,
    BST_CAPTURE_PULLED = 0x3D, BST_CAPTURE_YOSHI = 0xEB, BST_YOSHI_EGG = 0xEC, BST_CAPTURE_WAIT = 0x3E, BST_CAPTURE_THROWN = 0x42,
    BST_DAMAGE = 0x43, BST_DAMAGE_AIR = 0x44, BST_DAMAGE_FLY = 0x45, BST_DAMAGE_FLY_ROLL = 0x46, BST_DAMAGE_FALL = 0x49,
    BST_SHIELD_BREAK_FLY = 0x56, BST_FURAFURA = 0x5A, BST_SONG_START = 0x5C, BST_SONG = 0x5D, BST_SONG_END = 0x5E, BST_DEAD = 0xBD, BST_STANDBY = 0x10B,
};


// Formulas (brawl_damage.c)
f32 brawl_knockback(const World *w, const Entity *vic, f32 percent_after, f32 damage, const Hitbox *hb);
f32 brawl_knockback_set(const World *w, const Entity *vic, f32 percent_after, f32 damage, const Hitbox *hb, f32 set_mul);   // (a set knockback times set_mul)
f32 brawl_knockback_weight(const World *w, f32 weight, f32 percent_after, f32 damage, const Hitbox *hb, f32 set_mul);   // (a victim of the given weight, not a fighter)
s32 brawl_hitlag(const World *w, const Entity *e, f32 damage, f32 mul);
// A hitbox's hitlag multiplier, electric hitboxes (element 3) times IC 2028 (calcHitStopFrame's attribute
// multiplier; claim brawl.hit.elec).
// LA-Bit 17 (Paralyze_Damage): set by a Paralyzer hit (ftDamageTransactorImpl::onParalyzeDamage), cleared by a situation change off the air or
// by leaving the damage status on the ground (brawl_hit.c)
enum { BRAWL_LA_BIT_PARALYZE = 17, BRAWL_LA_BIT_PARALYZE_STOP = 55 };   // (55, Paralyze_Stop: set with 17, off when the shake ends: no SDI in it)
enum { BRAWL_ELEMENT_ELEC = 3, BRAWL_ELEMENT_ICE = 4, BRAWL_ELEMENT_CAPE = 7, BRAWL_ELEMENT_SLIP = 8, BRAWL_ELEMENT_SLEEP = 9, BRAWL_ELEMENT_FLOWER = 14, BRAWL_ELEMENT_PARALYZE = 20, BRAWL_ELEMENT_AURA = 21 };
f32 brawl_hitlag_mul(const World *w, const Entity *e, const Hitbox *hb);
s32 brawl_damage_level(const World *w, const Entity *e, f32 hitstun);
f32 brawl_damage_angle(const World *w, const Entity *e, f32 kb, s32 vector, bool air);

// The reaction status a hit gives (may adjust the level and set BRAWL_DMG_GROUNDED).
s32 brawl_damage_status(World *w, Entity *e, BrawlDamage *d);
void brawl_ground_bounce(World *w, Entity *e, BrawlDamage *d);   // a launch into the floor at level 3 bounces up (IC 2013 / 2014)
// Trips (claim brawl.trip): mtRand's randf as a gameplay draw (the trace's raw value when the harness serves it), and
// ftUtil::isSlip (requirement 0x2714: the dash, run, walk and landing kinds 1..4) / isSlipDamage (a hit's bonus).
f32 brawl_randf(World *w, Entity *e, const char *purpose);
bool brawl_slip(World *w, Entity *e, s32 kind);
bool brawl_slip_damage(World *w, Entity *e, f32 bonus);
// Apply a resolved hit to the victim: percent, the damage log, the reaction status and its energies.
void brawl_damage_apply(World *w, Entity *e, const BrawlDamage *d);
bool brawl_armor_holds(const Entity *e, f32 knockback);
// The flower (Jigglypuff's Rest, element 14): a hit starts or lengthens it, every frame out of hitlag counts it (brawl_damage.c)
void brawl_flower_tick(World *w, Entity *e);
bool brawl_flower_prop(const World *w, const Entity *e, Mat43 *place, f32 *frame);   // the flower item as drawn (render-side)
void brawl_flower_item_update(World *w, Entity *e);   // the flower item on a fighter's head: its tick, after the fighter's (brawl_game.c collide)

// Uniq processes of the damage statuses (brawl_status.c dispatches to these). Each returns false if
// `status` isn't one of them.
bool brawl_damage_init(World *w, Entity *e, s32 status);
bool brawl_damage_exec(World *w, Entity *e, s32 status);
bool brawl_damage_exec_stop(World *w, Entity *e, s32 status);
bool brawl_damage_exit(World *w, Entity *e, s32 status, s32 next);
bool brawl_damage_fixpos(World *w, Entity *e, s32 status);
void brawl_damage_fly_se(World *w, Entity *e);   // the launch's crowd sound, after the frame's fix position
// The end-of-frame KO check (the stage's blast zone).
void brawl_check_dead(World *w, Entity *e);
bool brawl_ko(const World *w, const Entity *e);
s32 brawl_ko_predict(const World *w, const Entity *e);   // GameModule.ko_predict (brawl_damage.c)
// The frame hitlag ends (automatic SDI); after the frame's energies (the DI event's launch).
void brawl_damage_leave_stop(World *w, Entity *e);
void brawl_damage_post(World *w, Entity *e);

// The guard statuses and the shield (brawl_guard.c): regeneration at the start of the frame, the
// uniq processes (false if `status` isn't Guard_On, Guard or Guard_Damage), the end of hitlag.
void brawl_guard_regen(World *w, Entity *e);
bool brawl_guard_init(World *w, Entity *e, s32 status);
bool brawl_guard_exec(World *w, Entity *e, s32 status);
bool brawl_guard_exec_stop(World *w, Entity *e, s32 status);
bool brawl_guard_exit(World *w, Entity *e, s32 status, s32 next);

// Catch and capture statuses (brawl_grab.c): Catch_Pull, Capture_Pulled / Wait / Thrown, Throw.
bool brawl_grab_init(World *w, Entity *e, s32 status);
bool brawl_grab_exec(World *w, Entity *e, s32 status);
bool brawl_grab_fixpos(World *w, Entity *e, s32 status);
void brawl_catch_cut(World *w, Entity *e);   // Catch.catchCut: let a held fighter go (Capture_Cut) with the 06 0E use-1 power (brawl_grab.c)
bool brawl_dead_check_pos(World *w, Entity *e, Vec3 *out);   // the place Fighter::checkDead tests: HipN for a held victim (brawl_grab.c)
bool brawl_grab_exit(World *w, Entity *e, s32 status, s32 next);
void brawl_cling_event(World *w, Entity *g, s32 event, s32 arg);
// The place a cling (Falcon's and Ganondorf's Dive, Diddy's Monkey Flip) carries the grabber's XRotN to: its victim's XRotN in its rest pose
// for one of ours, another game's fighter's hold anchor (xg_hold_anchor_at). False: no victim held.
bool brawl_cling_target(World *w, const Entity *g, Vec2 *out);
void brawl_cling_cut(World *w, Entity *g);   // Diddy Kong's events 34 / 35 to the fighter clinging to him (brawl_ft_diddy.c)
// Donkey Kong's cargo (brawl_grab.c; brawl_ft_donkey.c): the victim's statuses Shouldered_Donkey_Start / Shouldered_Donkey /
// Shouldered_Donkey_Thrown (0xD9..0xDB) and the link events between the pair.
#define BRAWL_IS_SHOULDERED(s) ((s) >= 0xD9 && (s) <= 0xDB)
void brawl_cargo_event(World *w, Entity *g, s32 event, s32 arg);        // Link.sendEventNodes(0, event 27 / 28) to g's victim
void brawl_cargo_cut(World *w, Entity *g, bool damage);                 // Catch.catchCut(0, 0) of g's cargo hold: the victim is let go
void brawl_link_event_parent(World *w, Entity *v, s32 event);           // Link.sendEventParents(0, event) from v (script op 0F 03)
// The Freeze status (brawl_ice.c): Ice 0xCA, Ice_Jump 0xCB
enum { BST_ICE = 0xCA, BST_ICE_JUMP = 0xCB };
#define BRAWL_ICE_FRESH_BIT 30   // RA-Bit 30: the block formed and has not met the floor yet
void brawl_ice_collide(World *w, Entity *e);
f32 brawl_ice_angle(const World *w, const Entity *e, u32 element, u32 level, f32 angle);
bool brawl_ice_init(World *w, Entity *e, s32 status);
bool brawl_ice_exec(World *w, Entity *e, s32 status);
bool brawl_ice_exec_stop(World *w, Entity *e, s32 status);
bool brawl_ice_fixpos(World *w, Entity *e, s32 status);
bool brawl_ice_exit(World *w, Entity *e, s32 status, s32 next);
void brawl_ice_check_damage(World *w, Entity *e, u32 element, f32 damage);
f32 brawl_ice_radius(const World *w, const Entity *e);
void brawl_ice_block_gfx(World *w, Entity *e);
// The KO's mode (LA-Basic 41 Dead_Mode, Fighter::Dead::Mode): the blast, the star KO, the screen KO (brawl_damage.c)
enum { BRAWL_LA_DEAD_MODE = 41, BRAWL_DEAD_MODE_NORMAL = 0, BRAWL_DEAD_MODE_STAR = 1, BRAWL_DEAD_MODE_FALL = 2 };
s32 brawl_dead_rebirth_wait(World *w, Entity *e);   // Standby's wait after this KO (ftStatusUniqProcessDead::exitStatus)
// A fighter in the screen KO, for drawing: its place in the camera's space (RA-Float 8..10; execFixCamera puts it at the inverse camera
// matrix times that, facing the camera). false: not in one.
bool brawl_dead_up_fall_view(const Entity *e, Vec3 *cam_pos);   // the ice model's effect (ftUtil::setIceEffect)
f32 brawl_ice_jump_y(const World *w, const Entity *e);
f32 brawl_ice_jump_x(const World *w, const Entity *e);
f32 brawl_ice_damage_mul(World *w, const Entity *e);
f32 brawl_ice_reaction_mul(World *w, const Entity *e);
// Yoshi's Egg Lay, the victim's side (brawl_egg.c)
void brawl_egg_swallowed(World *w, Entity *v);
void brawl_egg_capture_exit(World *w, Entity *v, Entity *g, s32 next);
void brawl_egg_laid(World *w, Entity *g, Entity *v);
bool brawl_egg_init(World *w, Entity *e, s32 status);
bool brawl_egg_exec(World *w, Entity *e, s32 status);
bool brawl_egg_fixpos(World *w, Entity *e, s32 status);
bool brawl_egg_exit(World *w, Entity *e, s32 status, s32 next);
bool brawl_egg_hit(World *w, Entity *e, const BrawlDamage *d);
