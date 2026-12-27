// brawl_kirby_copy.h — Kirby's copy abilities in the sim (brawl_ft_kirby_copy.c): the state, its gain and loss, and Kirby's status hooks that hand a
// copy status (0x133..0x1BF) to the donor's code under the donor's own status id.
#pragma once
#include "brawl_game.h"
#include "brawl_kcopy.h"
#include "brawl_uniq.h"

// The ability Kirby wears (NULL none)
const BrawlKcopy *brawl_kirby_copy(const Entity *kirby);
// ref: ftKirby (m96:d3e8) setCopyAbility: the swallowed fighter `victim` gives Kirby its ability when the sim runs it (LA-Bit 66, LA-Basic 72 / 73); false:
// nothing is gained (the fighter has none, or the sim does not run it)
bool brawl_kirby_copy_gain(World *w, Entity *kirby, const Entity *victim);
// ref: m96:d5c4 (copy cancel): the ability goes; `star` the hat's star flying off (taunt), otherwise lost for good (KO, a hit)
void brawl_kirby_copy_lose(World *w, Entity *kirby, bool star);
// ref: m96:b108 (Fighter::notifyEventChangeStatus override): a KO or a taunt takes the ability
void brawl_kirby_copy_status_changed(World *w, Entity *kirby, s32 next);
// ref: m96:d334 (notifyEventOnDamage): a hit takes the hat now and then (a draw over IC 24001)
void brawl_kirby_copy_damaged(World *w, Entity *kirby);
// B (SpecialN, 0x112): with an ability the status goes on at once into the ability's first status (ref: ftKirbyStatusUniqProcessSpecialN::initStatus)
bool brawl_kirby_copy_special_n(World *w, Entity *kirby);
// The ftKind whose code runs `e`'s status now: the donor's for Kirby in a status of the ability he wears (the sim runs), else his own
s32 brawl_kirby_copy_code_kind(const World *w, const Entity *e);

// The BrawlUniq hooks of Kirby for the copy statuses: each returns false (and does nothing) for a status that is not one of an ability the sim runs
void brawl_kcopy_update(World *w, Entity *e);
bool brawl_kcopy_init(World *w, Entity *e, s32 status);
bool brawl_kcopy_exec(World *w, Entity *e, s32 status);
bool brawl_kcopy_exit(World *w, Entity *e, s32 status, s32 next);
bool brawl_kcopy_fixpos(World *w, Entity *e, s32 status);
bool brawl_kcopy_fixpos_pre(World *w, Entity *e, s32 status);
bool brawl_kcopy_exec_stop(World *w, Entity *e, s32 status);
void brawl_kcopy_attack(World *w, Entity *e, s32 status);
bool brawl_kcopy_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev);
void brawl_kcopy_energy(World *w, Entity *e, int id, int post);
bool brawl_kcopy_hold(World *w, Entity *e, s32 status, f32 damage);
void brawl_kcopy_lr_changed(World *w, Entity *e, s32 status);
void brawl_kcopy_late(World *w, Entity *e, s32 status);
void brawl_kcopy_countered(World *w, Entity *e, Entity *atk, f32 damage);
bool brawl_kcopy_counter_sphere(World *w, const Entity *e, Vec3 *c, f32 *r);
s32 brawl_kcopy_catch_status(World *w, Entity *g, s32 action);
bool brawl_kcopy_link_event(World *w, Entity *g, Entity *v, s32 event);
void brawl_kcopy_inhale_event(World *w, Entity *e, Entity *from, s32 event, f32 a, f32 b);
bool brawl_kcopy_can_catch(World *w, const Entity *e, const Entity *v);
// The fighter's status as the donor's code numbers it while that code runs for Kirby (BrawlExt.kb_ic on): the donor's own id of a status of the block
s32 brawl_kirby_copy_own_status(const Entity *e);
// A common status entered from one of the ability's (the donor's init_common, with the previous status in the donor's numbers)
bool brawl_kcopy_init_common(World *w, Entity *e, s32 status);
// The hit of a status of an ability leaves the attacker unfrozen (the donor's no_attacker_stop; the block names the ability)
bool brawl_kcopy_no_attacker_stop(s32 status);
// The art[] slot of Kirby's Generate Article `index` (11, 13, 14): the worn ability's slot for its donor's article, `index` itself when there is none
u32 brawl_kirby_copy_art_index(const World *w, const Entity *kirby, u32 index);
