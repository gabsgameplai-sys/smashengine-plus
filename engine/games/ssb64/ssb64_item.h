// ssb64_item.h — SSB64's common items: the random spawner, the containers and the items they hold.
//
// A common item is a weapon-shaped entity (ssb64_weapon.h, as Link's bomb is): art.kind = 0x20 + nITKind, its
// ITStruct status in SSB64Weapon.phase and its item fields in SSB64Weapon.vars (ItemVars, ssb64_item.c). The decomp
// is the specification (DESIGN §2): src/it/itmanager.c (the appear actor and the container drop table), itmain.c,
// itmap.c, itprocess.c, and src/it/itcommon/it*.c per kind.
//
// What is here (research/ssb64/divergences.toml ssb64.item.scope lists what isn't):
//   - the appear actor (itManagerMakeAppearActor / ...ProcUpdate): the match's item switch (MatchRules.items 1..5 =
//     the appearance rate; the trace's own rate, toggles and first wait under the oracle point "item.rules"), the stage's
//     item weights (MPGroundData.item_weights) and its item map objects;
//   - every common kind falls, rests and vanishes after its pickup wait (itProcessProcItemMain), with its own gravity
//     and rebounds;
//   - the crate, the barrel, the capsule and the egg: hit open (the crate and the barrel past their health), their drop
//     (itMainMakeContainerItem, itBoxCommonCheckSpawnItems) or their explosion;
//   - the light items picked up (LightGet, ssb64_ft_link.c), thrown and dropped; the Maxim Tomato and the Heart
//     Container eaten when picked up (ftCommonLightGetProcDamage), healing a point a frame (FTStruct.damage_heal);
//   - the swing items (Beam Sword, Bat, Fan, Star Rod: ftcommonitemswing.c, the ItemSwing statuses 126..141 and the Star
//     Rod's star) and the shooters (Ray Gun, Fire Flower: ftcommonitemshoot.c, statuses 142..145, the gun's shot and the
//     flower's flame), entered from the attack gates' item branches (ssb64_attack.c).
#include "ssb64_weapon.h"

// nITKind (ref: src/it/itdef.h), the common items
enum {
    SSB64_IT_BOX, SSB64_IT_TARU, SSB64_IT_CAPSULE, SSB64_IT_EGG, SSB64_IT_TOMATO, SSB64_IT_HEART, SSB64_IT_STAR, SSB64_IT_SWORD,
    SSB64_IT_BAT, SSB64_IT_HARISEN, SSB64_IT_STARROD, SSB64_IT_LGUN, SSB64_IT_FFLOWER, SSB64_IT_HAMMER, SSB64_IT_MSBOMB,
    SSB64_IT_BOMBHEI, SSB64_IT_NBUMPER, SSB64_IT_GSHELL, SSB64_IT_RSHELL, SSB64_IT_MBALL, SSB64_IT_COMMON_COUNT
};
#define SSB64_WP_ITEM(k) (0x20 + (k))
// nITType (ref: src/it/itdef.h)
enum { SSB64_ITTYPE_DAMAGE, SSB64_ITTYPE_SWING, SSB64_ITTYPE_SHOOT, SSB64_ITTYPE_THROW, SSB64_ITTYPE_TOUCH, SSB64_ITTYPE_CONSUME,
       SSB64_ITTYPE_FIGHTER };
// nFTItemSwingType (ref: src/ft/ftdef.h): the attack the swing replaces
enum { SSB64_SWING_ATTACK1, SSB64_SWING_ATTACK3, SSB64_SWING_ATTACK4, SSB64_SWING_ATTACKDASH };
static inline bool ssb64_item_is_common(s32 wkind) { return wkind >= 0x20 && wkind < 0x20 + SSB64_IT_COMMON_COUNT; }

// MatchAssets.game_words[SM_GAME_SSB64]: the item common file (llITCommonDataFileID) and the stage's MPItemWeights (0: none);
// the stage's collision layer (its MPGroundDesc gr_desc[1]: ssb64_stage.h, the moving collision)
enum { SSB64_WORD_ITCOMMON, SSB64_WORD_ITEM_WEIGHTS, SSB64_WORD_GR_LAYER1 };
// ssb64_match_set_stage: load the item common file and keep the stage's weights (`ground` = its MPGroundData)
void ssb64_item_match_setup(MatchAssets *a, vaddr32 ground);

// The item switch of a local match: the kinds simulated here (bit k = nITKind k)
u32 ssb64_item_toggles_default(void);
// Oracle point "item.rules" (a trace's tick 0 x.ssb64.item_rate / item_toggles / item_wait, and the first tick the
// game's status is Go): rate 0 = no spawner.
typedef struct SSB64ItemRulesFeed { s32 rate; u32 toggles, wait, go; } SSB64ItemRulesFeed;

// GameModule.stage_step: the appear actor, once a tick.
void ssb64_item_step(World *w);

// The kind's status procs (ssb64_weapon_desc / ssb64_weapon_desc_of)
const SSB64WeaponDesc *ssb64_item_kind_desc(s32 wkind);
const SSB64WeaponDesc *ssb64_item_desc(const Entity *it);

// itProcessProcItemMain's pickup wait, after proc_update: true when the item vanished (the caller destroys it)
bool ssb64_item_pickup_wait(World *w, Entity *it);
// itProcessProcHitCollisions: the hits taken this frame go on its percent (before proc_damage)
void ssb64_item_take_damage(Entity *it);
// itMainGetDamageOutput (a thrown item hits harder the faster it flies)
s32 ssb64_item_damage(const Entity *it);
// The trace's position (a held item's is its DObj's, under the holder's) and owner (its port)
Vec3 ssb64_item_trace_pos(const World *w, const Entity *it);
s32 ssb64_item_trace_owner(const Entity *it);
// The Bob-omb's DObj on its WalkLeft list (itBombHeiCommonSetWalkLR): the draw's variant 1
bool ssb64_item_bombhei_left(const Entity *it);
// The Motion-Sensor Bomb's armed model shown (itMSBombAttachedInitVars): the draw's variant 1
bool ssb64_item_msbomb_armed(const Entity *it);
// The bumper's look: + 2 set on the floor (its Wait list, itNBumperAttachedInitVars), + 1 lit (palette 1, a hit's flash)
s32 ssb64_item_nbumper_look(const Entity *it);
// Presentation: the item isn't drawn this frame (the despawn blink, an exploding container)
bool ssb64_item_hidden(const Entity *it);
// The FGM its hits play (attack_coll.fgm_id)
u32 ssb64_item_hit_fgm(const Entity *it);
// The trace's item fields (x.ssb64: percent, multi, pickup, hold, landed, thrown, hitstatus), after its "floor_line"
void ssb64_item_trace_x(const Entity *it, FILE *o);

// --- the fighter's side (ftcommonget.c, ftcommonitemthrow.c: ssb64_ft_link.c) -----------------------------------------
// nITWeight (ref: src/it/itdef.h)
enum { SSB64_ITWEIGHT_HEAVY, SSB64_ITWEIGHT_LIGHT };
// The weight of a common item lying where it can be picked up (-1: it can't be)
s32 ssb64_item_pickup_weight(const Entity *it);
// A common heavy item (the crate, the barrel)
bool ssb64_item_heavy(const Entity *it);
// The holder's item joint's world position (joint_itemheavy_id for a heavy item, else joint_itemlight_id)
Vec3 ssb64_item_hand_pos(World *w, Entity *fp, bool heavy);
// ITStruct.type of a held item (Link's bomb: Throw)
s32 ssb64_item_type(const Entity *it);
// itMainCheckShootNoAmmo
bool ssb64_item_shoot_no_ammo(const Entity *it);
// ftCommonItemSwingSetStatus (`swing` SSB64_SWING_*): the held swing item's attack
void ssb64_item_swing_set(World *w, Entity *fp, s32 swing);
// ftCommonItemShootSetStatus: the held shooter fired (false: not built for its kind)
void ssb64_item_lgun_accessory(World *w, Entity *fp);      // ftCommonLGunShootProcAccessory
void ssb64_item_fflower_accessory(World *w, Entity *fp);   // ftCommonFireFlowerShootProcAccessory
bool ssb64_item_shoot_air_set(World *w, Entity *fp);       // ftCommonItemShootAirSetStatus
void ssb64_item_damage_drop(World *w, Entity *fp, s32 damage);   // ftParamUpdateDamage's held item
bool ssb64_item_shoot_set(World *w, Entity *fp);
// The items' own weapons (the Star Rod's star; NULL for other kinds)
const SSB64WeaponDesc *ssb64_item_weapon_desc(s32 kind);
// The ItemSwing statuses (126..141; NULL otherwise)
const StateDef *ssb64_item_swing_state(s32 status);
// ftCommonHarisenSwingProcHit
void ssb64_item_harisen_proc_hit(World *w, Entity *fp);
// itMainSetFighterHold
void ssb64_item_set_hold(World *w, Entity *it, Entity *fp);
// itMainSetFighterThrow (drop = itMainSetFighterDrop): the held item leaves the hand
void ssb64_item_release(World *w, Entity *it, Entity *fp, Vec3 vel, f32 throw_mul, bool drop, bool smash);
// ftCommonLightGetProcDamage: a Consume-type item in the hand is eaten (true: it was, and is gone)
bool ssb64_item_consume(World *w, Entity *fp, Entity *it);
// ftMainProcUpdateInterrupt's damage_heal: a point of damage healed a frame
void ssb64_item_heal_tick(World *w, Entity *fp);
// The hammer (ref: fthammer.c). ftHammerCheckHoldHammer; ftHammerUpdateStats (ftMainProcUpdateInterrupt, after the heal: its
// time runs out, it goes and a hammer status ends in Wait or Fall).
bool ssb64_hammer_held(World *w, Entity *fp);
void ssb64_hammer_tick(World *w, Entity *fp);
// The items' music (ref: ftparam.c ftParamTryPlayItemMusic, ftParamTryUpdateItemMusic): SSB64World.item_bgm and SSB64_EV_BGM.
void ssb64_item_music_play(World *w, u32 bgm);
void ssb64_item_music_update(World *w);
// ftMainUpdateDamageStatItem's Touch branch (the Starman): true if `it` is a Touch item (then nothing else of the hit applies).
bool ssb64_item_touch(World *w, Entity *it, Entity *fp);
// ftMainProcUpdateInterrupt's star_invincible_tics: the Starman's time runs out (its music at the warning).
void ssb64_star_tick(World *w, Entity *fp);
// The fighter's hammer statuses (ssb64_ft_link.c; ref: ftcommonhammer*.c), the gates the common statuses hand to them
// (ftCommonWaitSetStatus, ftCommonFallSetStatus, the KneeBend / Pass checks, ftCommonDamageFallProcInterrupt) and its
// interrupt (ftHammerProcInterrupt, the ground hitstun's end).
void ssb64_hammer_wait_set(World *w, Entity *e);
void ssb64_hammer_fall_set(World *w, Entity *e);
bool ssb64_hammer_gate_kneebend(World *w, Entity *e);
bool ssb64_hammer_gate_pass(World *w, Entity *e);
bool ssb64_hammer_gate_damagefall(World *w, Entity *e);
void ssb64_hammer_interrupt(World *w, Entity *e);
void ssb64_hammer_fall_interrupt(World *w, Entity *e);
// The held item at the hand's joint (drawn there; it has no movement of its own)
void ssb64_item_hold_pos(World *w, Entity *it);
