// ssb64_weapon.h — SSB64's weapons (projectiles) on the core's projectile interface
// (sm_article.h; ARCHITECTURE §2.1 "Projectile interface").
//
// A weapon (ref: src/wp/wptypes.h WPStruct) is an SM_KIND_ARTICLE entity made by article_spawn:
//   - Entity.art: kind = nWPKind, id = the weapon's spawn serial (SSB64World.weapon_serial, the
//     count of weapons made this match; the probe numbers them the same way, probes/TRACE.md §2.2),
//     the shared flags (below), the reflect this frame (SM_AOUT_REFLECT, Article.by = the
//     reflector: WPStruct.reflect_gobj) and the credit;
//   - Link.owner: WPStruct.owner_gobj (handed to the reflector by article_take_reflect);
//   - posture.pos / pos_prev: the DObj's translate and coll_data.pos_prev; posture.facing: lr;
//     kin.ch[KIN_SELF]: physics.vel_air; situation: ga; coll: coll_data (the weapon's map_coll
//     diamond);
//   - hit.hb[0..attack_count-1]: WPAttackColl's hitboxes (state New/Transfer/Interpolate =
//     SM_HB_NEW/FIRST/SWEPT, the positions attack_pos[i]); the weapon's four GMAttackRecords are
//     hb[0].rec (SM_REC_* for is_interact_*, SM_REC_CLANK + clank_group for a group_id other than
//     7, rehit = timer_rehit);
//   - the rest of WPStruct: SSB64Weapon, in Entity.game_ext.
//
// The frame (ref: src/wp/wpmanager.c wpManagerMakeWeapon's process priorities; research/survey/
// ssb64.md §A.2): weapons run each pass after every fighter's pass of the same priority, which is
// the core's phase-major order with fighters in the lower slots.
//   pri 3  wpProcessProcWeaponMain: proc_update, move, blast zone, proc_map  -> Collide
//          ... then wpProcessUpdateHitPositions, wpProcessUpdateAttackRecords  -> Place
//   pri 1  wpProcessProcSearchHitWeapon (weapon against weapon)               -> Detect
//          (fighters against weapons, ftMainSearchHitWeapon, run in the fighter's Detect)
//   pri 0  wpProcessProcHitCollisions (the outcomes, in the game's order)     -> Resolve
//
// The shared flags each weapon maps to (ARCHITECTURE §2.1 table, SSB64 column):
//   SM_ARTF_PROJECTILE     every weapon (wpManagerMakeWeapon)
//   SM_ARTF_REFLECTABLE    WPAttackColl.can_reflect (-> proc_reflector); also SM_HBF_REFLECTABLE
//   SM_ARTF_ABSORBABLE     can_absorb (-> proc_absorb); also SM_HBF_ABSORBABLE
//   SM_ARTF_SHIELDABLE     can_shield (-> proc_shield)
//   SM_ARTF_SHIELD_BOUNCE  can_hop (-> proc_hop, when airborne and the shield angle < 135 deg)
//   SM_ARTF_CLANK_FIGHTER  can_setoff with interact_mask & fighters; also SM_HBF_CLANK
//   SM_ARTF_CLANK_ARTICLE  can_setoff with interact_mask & weapons
//   SM_ARTF_PIERCE         the kind's proc_hit returns FALSE (SSB64WeaponDesc.pierce)
//   SM_ARTF_STAGE_END      the kind's proc_map returns TRUE on contact (SSB64WeaponDesc.stage_end)
//   SM_ARTF_FIGHTER_HITLAG never (no fighter weapon sets is_hitlag_weapon)
#pragma once
#include "ssb64_game.h"

// nWPKind (ref: src/wp/wpdef.h)
enum { SSB64_WP_FIREBALL, SSB64_WP_BLASTER, SSB64_WP_CHARGESHOT, SSB64_WP_SAMUSBOMB, SSB64_WP_CUTTER, SSB64_WP_EGGTHROW, SSB64_WP_YOSHISTAR,
       SSB64_WP_BOOMERANG, SSB64_WP_SPINATTACK, SSB64_WP_THUNDERJOLTAIR, SSB64_WP_THUNDERJOLTGROUND, SSB64_WP_THUNDERHEAD,
       SSB64_WP_THUNDERTRAIL,
       SSB64_WP_PKFIRE = 0x0D, SSB64_WP_PKTHUNDERHEAD, SSB64_WP_PKTHUNDERTRAIL,
       SSB64_WP_LGUN_AMMO = 0x14, SSB64_WP_FFLOWER_FLAME, SSB64_WP_STARROD_STAR, SSB64_WP_KINDS_ = 0x20,
       // the fighters' items (nITKind + 0x20; the trace's kind for them): Ness's PK Fire pillar, Link's bomb
       SSB64_WP_ITEM_PKFIRE = 0x20 + 20, SSB64_WP_ITEM_LINKBOMB = 0x20 + 21 };
static inline bool ssb64_wp_is_item(s32 kind) { return kind >= 0x20; }

// The kind's WPDesc procs (ref: src/wp/wptypes.h WPDesc). Each returns true when the weapon is to
// be destroyed (wpMainDestroyWeapon). NULL = the proc is NULL.
typedef bool (*SSB64WeaponProc)(World *w, Entity *wp);
typedef struct SSB64WeaponDesc {
    s32 kind;                     // nWPKind
    const char *name;             // trace kind_name
    SSB64WeaponProc proc_update, proc_map, proc_hit, proc_shield, proc_hop, proc_setoff, proc_reflector, proc_absorb;
    SSB64WeaponProc proc_damage;  // an item's (ITStruct.proc_damage): a fighter's hit on its damage collision
    bool pierce;                  // proc_hit keeps it (SM_ARTF_PIERCE)
    bool stage_end;               // proc_map ends it on contact (SM_ARTF_STAGE_END)
    // WPStruct.proc_dead (set by the kind's make, not in WPDesc): past the map bounds; true destroys it
    SSB64WeaponProc proc_dead;
} SSB64WeaponDesc;

// WPStruct's fields the core's entity doesn't hold (Entity.game_ext of a weapon).
typedef struct SSB64Weapon {
    vaddr32 attr;                 // WPAttributes in the match's arena
    s32 player;                   // WPStruct.player: the owner's port (4 = none); follows reflects
    f32 vel_ground;               // physics.vel_ground
    // WPAttackColl (ref: src/wp/wptypes.h)
    s32 damage;                   // base damage (a reflect rescales it)
    f32 stale;                    // staleness multiplier taken at the spawn (ftParamGetStale)
    s32 element, angle, shield_damage, priority;
    u32 kbs, kbw, kbb;
    f32 size;                     // hitbox radius (attr size * 0.5)
    Vec3 offsets[2];
    s32 attack_state;             // nGMAttackState* (0 off, 1 new, 2 transfer, 3 interpolate)
    s32 attack_count;
    s32 motion_attack_id;         // staleness identity of the move that made it ...
    u32 motion_count;             // ... and its instance
    u8 interact_mask;             // GMHITCOLLISION_FLAG_* (1 fighters, 2 weapons, 4 items)
    u8 can_setoff, can_rehit_fighter, can_rehit_shield;
    u8 can_hop, can_reflect, can_absorb, can_not_heal;
    u8 can_shield, is_hitlag_victim, is_hitlag_weapon, is_static_damage;
    // the frame's outcomes (wpProcessProcHitCollisions reads and clears them)
    s32 hit_normal_damage, hit_refresh_damage, hit_attack_damage, hit_shield_damage;
    f32 shield_collide_angle;
    Vec3 shield_collide_dir;
    s8 absorb_by;                 // absorb_gobj (entity index), -1
    u8 phase;                     // a weapon that swaps its procs (Samus's bomb exploding, an item's status): ssb64_weapon_desc_of
    u8 is_hold;                   // ITStruct.is_hold: carried by its owner (no movement, map, or hits)
    u8 owner_none;                // ITStruct.owner_gobj == NULL: it hits its maker too (itMainClearOwnerStats)
    u32 group_id;
    Vec3 rotate, scale;           // the DObj's rotate and scale (hitbox offsets and the model)
    // an item's damage collision and the hits it took (ref: ITStruct.damage_coll, damage_*, hit_lr)
    u8 damage_status;             // ITDamageColl.hitstatus (nGMHitStatus*)
    s8 hit_lr, damage_lr;
    u8 is_damage_all;             // ITStruct.is_damage_all: its maker's hits hurt it too
    s32 damage_queue, damage_highest, damage_lag, hitlag_tics;
    s8 damage_by;                 // the fighter that hit it last (entity index), -1
    u8 _pad2[3];
    Vec3 damage_offset, damage_size;
    u8 vars[96];                  // the kind's weapon_vars (an item's item_vars and bookkeeping)
} SSB64Weapon;
_Static_assert(sizeof(SSB64Weapon) <= sizeof(((Entity *)0)->game_ext), "SSB64Weapon too big for Entity.game_ext");
static inline SSB64Weapon *ssb64_weapon(Entity *e) { return (SSB64Weapon *)e->game_ext; }
static inline const SSB64Weapon *ssb64_cweapon(const Entity *e) { return (const SSB64Weapon *)e->game_ext; }

// The ground Thunder Jolt's animation frame (WPStruct's gobj anim_frame; the renderer plays its model from it).
f32 ssb64_pikachu_jolt_anim_frame(const Entity *wp);

// Entity slots a match keeps for weapons (ssb64sim's entity cap: fighters + this).
#define SSB64_WEAPON_SLOTS 16

// Match setup: the fighter kind's weapon attributes and reflector volume (loaded with the character).
void ssb64_char_load_weapons(SSB64Char *c, s32 fkind);

// ref: wpmanager.c wpManagerMakeWeapon (WEAPON_FLAG_PARENT_FIGHTER, WEAPON_FLAG_COLLPROJECT): a
// weapon of `kind` (its attributes are `owner`'s character's) at `pos`. NULL if the match has no
// free slot (the game's 32 WPStructs), after taking its serial as the game would.
Entity *ssb64_weapon_make(World *w, Entity *owner, s32 kind, Vec3 pos);
// ref: itManagerMakeItem: a common item of weapon kind `kind` (0x20 + nITKind) with ITAttributes `attr` at `pos`, no owner;
// `parent` (ITEM_FLAG_PARENT_ITEM | ITEM_FLAG_COLLPROJECT): the container it comes out of. NULL when there's no room.
Entity *ssb64_weapon_make_item(World *w, s32 kind, vaddr32 attr, Vec3 pos, const Entity *parent);
// ... with or without WEAPON_FLAG_COLLPROJECT (the spawn swept from the owner's position)
Entity *ssb64_weapon_make_ex(World *w, Entity *owner, s32 kind, Vec3 pos, bool collproject);
// ... with the weapon's WPAttributes given (a nonzero `attr`; Kirby's copied abilities make other fighters' weapons)
Entity *ssb64_weapon_make_attr(World *w, Entity *owner, s32 kind, Vec3 pos, bool collproject, vaddr32 attr);
// WEAPON_FLAG_PARENT_WEAPON (no COLLPROJECT): a weapon made by weapon `parent`, taking its owner, player, lr and
// staleness. (Made in the parent's proc_update, the game appends it to the weapon link, so it runs later in the
// same pass: the caller runs its ssb64_weapon_main at once when its slot comes before the parent's.)
Entity *ssb64_weapon_make_from_weapon(World *w, Entity *parent, s32 kind, Vec3 pos);
// ... with WEAPON_FLAG_COLLPROJECT: swept from the parent's position with its diamond
Entity *ssb64_weapon_make_from_weapon_ex(World *w, Entity *parent, s32 kind, Vec3 pos, bool collproject);
// ref: wpManagerGetGroupID: weapons sharing a group (not 0) share their attack records
// (wpProcessUpdateHitInteractStats)
u32 ssb64_weapon_group_id(World *w);
// ref: mpCommonRunWeaponCollisionDefault: the weapon swept from its owner's position to its own
void ssb64_weapon_coll_project(World *w, Entity *wp, const Entity *owner);
// ref: wpProcessUpdateHitPositions
void ssb64_weapon_update_hit_positions(Entity *wp);
// ref: wpMainVelSetLR: the facing follows the velocity
void ssb64_weapon_vel_set_lr(Entity *wp);
// ref: itMainRefreshAttackColl: records cleared, the sweep restarted (an item's new attack)
void ssb64_weapon_refresh_attack(Entity *wp);
// the shared flags and hitboxes re-derived from the weapon's attack fields
void ssb64_weapon_sync(Entity *wp);
// ref: syVectorRotateAbout3D (ssb64_ft_fox.c)
Vec3 ssb64_rotate_about(Vec3 v, Vec3 d, f32 angle);
f32 ssb64_vec_angle_diff(Vec3 a, Vec3 b);   // syVectorAngleDiff3D (ssb64_ft_fox.c)
// ref: wpmain.c wpMainDestroyWeapon
void ssb64_weapon_destroy(World *w, Entity *wp);
// ref: wpmain.c wpMainGetStaledDamage
s32 ssb64_weapon_damage(const Entity *wp);
// ref: wpmain.c wpMainReflectorSetLR (fp = the new owner)
void ssb64_weapon_reflector_set_lr(World *w, Entity *wp);

// Phases (GameModule.collide, HitRules.place / detect / resolve for weapons).
void ssb64_weapon_main(World *w, Entity *wp);         // wpProcessProcWeaponMain to proc_map
void ssb64_weapon_place(World *w, Entity *wp);        // wpProcessUpdateHitPositions, ...UpdateAttackRecords
void ssb64_weapon_detect(World *w, Entity *wp);       // wpProcessProcSearchHitWeapon (all pairs, once a frame)
void ssb64_weapon_resolve(World *w, Entity *wp);      // wpProcessProcHitCollisions

// The fighter's side (ref: ftmain.c ftMainSearchHitWeapon): every weapon against fighter `vic`,
// run in its Detect after the fighters (ftMainProcSearchHitAll's order).
void ssb64_weapon_detect_fighter(World *w, Entity *vic);
// The contact handlers (also called with fed contacts, oracle point "hit.contacts").
void ssb64_weapon_on_hurt(World *w, Entity *wp, u32 hb, Entity *vic, u32 hurt);     // ...UpdateDamageStatWeapon
void ssb64_weapon_on_shield(World *w, Entity *wp, u32 hb, Entity *vic, f32 angle, Vec3 dir);
void ssb64_weapon_on_shield_fed(World *w, Entity *wp, u32 hb, Entity *vic);        // the angle from the shape test
void ssb64_weapon_on_reflect(World *w, Entity *wp, u32 hb, Entity *vic);            // ...UpdateReflectorStatWeapon
void ssb64_weapon_on_absorb(World *w, Entity *wp, u32 hb, Entity *vic);             // ...UpdateAbsorbStatWeapon
void ssb64_weapon_on_clank_fighter(World *w, Entity *wp, u32 hb, Entity *ft, u32 fhb);   // ...UpdateAttackStatWeapon

// The boundary (sm_xhit.h): a weapon described on another game's fighter, and what came back for it.
u32 ssb64_weapon_xg_out(World *w, const Entity *wp, const Entity *t, XHit *out);
void ssb64_weapon_xg_back(World *w, Entity *wp, const XHit *h, const XHitResult *r);
// The FGM a weapon's hit plays (its attack_coll's fgm_id, WPAttributes.sfx), SSB64_FGM_NONE for none: cosmetic.
u32 ssb64_weapon_hit_fgm(const World *w, const Entity *wp);

// The projectile interface's entry points for SSB64 weapons (GameModule.article).
extern const ArticleRules kSSB64ArticleRules;

// Trace export: every weapon, in spawn order, as the probe's "items" list (probes/TRACE.md §2.2).
void ssb64_trace_items(const World *w, FILE *o);
// A contact event's weapon id in its game[] (HitEvent.game[SSB64_EV_ITEM] = id + 1; 0 = a fighter's).
#define SSB64_EV_ITEM 7

// The kind's code (the fighters' files: ssb64_ft_fox.c ...).
const SSB64WeaponDesc *ssb64_weapon_desc(s32 kind);
// The procs this weapon runs now (ref: WPStruct.proc_*, which a weapon's code may replace: Samus's bomb, once it explodes)
const SSB64WeaponDesc *ssb64_weapon_desc_of(const Entity *wp);
extern const SSB64WeaponDesc kSSB64WeaponBlaster;
extern const SSB64WeaponDesc kSSB64WeaponFireball;      // ssb64_ft_mario.c
extern const SSB64WeaponDesc kSSB64WeaponChargeShot;   // ssb64_ft_samus.c
extern const SSB64WeaponDesc kSSB64WeaponSamusBomb, kSSB64WeaponSamusBombExplode;
extern const SSB64WeaponDesc kSSB64WeaponThunderHead, kSSB64WeaponThunderTrail;   // ssb64_ft_pikachu.c
extern const SSB64WeaponDesc kSSB64WeaponThunderJoltAir, kSSB64WeaponThunderJoltGround;
extern const SSB64WeaponDesc kSSB64WeaponPKThunderHead, kSSB64WeaponPKThunderTrail;   // ssb64_ft_ness.c
extern const SSB64WeaponDesc kSSB64WeaponPKFire, kSSB64WeaponPKFirePillar;
extern const SSB64WeaponDesc kSSB64WeaponBoomerang, kSSB64WeaponSpinAttack;   // ssb64_ft_link.c
const SSB64WeaponDesc *ssb64_link_bomb_desc(u8 status);                       // ssb64_ft_link.c: the bomb's item status
s32 ssb64_link_bomb_damage(const Entity *wp);                                 // itMainGetDamageOutput
void ssb64_link_bomb_hold_pos(World *w, Entity *wp);                           // the bomb at the hand's joint
Vec3 ssb64_link_bomb_trace_pos(const Entity *wp);                              // its DObj's translate for the trace
extern const SSB64WeaponDesc kSSB64WeaponCutter;   // ssb64_ft_kirby.c
extern const SSB64WeaponDesc kSSB64WeaponEggThrow, kSSB64WeaponEggBurst, kSSB64WeaponYoshiStar;   // ssb64_ft_yoshi.c

// --- fighters' reflectors (ref: FTStruct.is_reflect / special_coll) ----------------------------------
// FTSpecialColl kinds (nFTSpecialCollKind*)
enum { SSB64_SPC_FOX_REFLECTOR, SSB64_SPC_NESS_REFLECTOR, SSB64_SPC_NESS_ABSORB };
// Turn the fighter's reflector on with its character's FTSpecialColl (ref: fp->special_coll = ...;
// fp->is_reflect = TRUE), and off.
void ssb64_reflector_on(World *w, Entity *e);
void ssb64_reflector_off(Entity *e);
// The fighter's absorber on with an FTSpecialColl (ref: fp->is_absorb = TRUE; fp->special_coll = ...); off with
// ssb64_reflector_off. Its Resolve reaction: ssb64_proc_absorb.
void ssb64_absorber_on(World *w, Entity *e, vaddr32 coll);
// Resolve (ftMainProcParams' absorb_lr branch): the absorber's own reaction (Ness's SpecialLwHit)
void ssb64_proc_absorb(World *w, Entity *e);
// Place: the reflector's world position (Hits.reflect.pos) from its joint.
void ssb64_reflector_place(World *w, Entity *e);
// Resolve (ftMainProcParams' reflect_lr branch): the reflector's own reaction, by its kind.
void ssb64_proc_reflect(World *w, Entity *e);
// Fox (ssb64_ft_fox.c): ref: ftFoxSpecialLwHitSetStatus
void ssb64_fox_speciallw_hit_set(World *w, Entity *e);
