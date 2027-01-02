// melee_itco.h — Melee's common items (ItCo.dat: the item switch's items, kinds 0 .. 0x22) and the random item spawner.
//
// ref: melee src/melee/it/itspawn.c (the spawner and its pick tables), it/itdrop.c (a container's drop), gr/stage.c:Stage_80224FDC
// and gr/ground.c:Ground_801C2D24 / Ground_801C28CC / Ground_801C2AE8 (the stage's item spots, its weight of each kind and its
// spawn-time scale), it/kinds/it*.c (each kind's states and logic).
//
// A common item is an article on the core entity layer like a fighter's (melee_item.h): its MeleeItem.article is MELEE_ART_COMMON +
// kind and its Article comes from the match's items block (MELEE_WORD_ITEMS), loaded at match setup for the kinds simulated here
// (melee_itco_simulated). The spawner runs in the stage step while MatchRules.items is on (1 .. 5: the game's item frequency 0 .. 4)
// with the item switch MeleeWorld.item_mask (default: every simulated kind); a trace sets both from its record (oracle "item.rules").
#pragma once
#include "melee_item.h"

#define MELEE_ITCO_KINDS 0x23    // It_Kind_Capsule .. It_Kind_M_Ball (It_Common_End = It_Kind_L_Gun_Ray)
#define MELEE_ITCO_ARTS 0x2B     // the kinds of the common Articles list (itPublicData x4): the common items and theirs, to EvYoshiEgg
#define MELEE_ART_COMMON 4000    // MeleeItem.article of a common item: MELEE_ART_COMMON + its ItemKind

// ItemKind (it/forward.h) of the common items named here
enum {
    MIT_K_CAPSULE = 0x00, MIT_K_BOX = 0x01, MIT_K_TARU = 0x02, MIT_K_EGG = 0x03, MIT_K_KUSUDAMA = 0x04, MIT_K_TARUCANN = 0x05,
    MIT_K_BOMBHEI = 0x06, MIT_K_DOSEI = 0x07, MIT_K_HEART = 0x08, MIT_K_TOMATO = 0x09, MIT_K_STAR = 0x0A, MIT_K_BAT = 0x0B,
    MIT_K_SWORD = 0x0C, MIT_K_PARASOL = 0x0D, MIT_K_G_SHELL = 0x0E, MIT_K_R_SHELL = 0x0F, MIT_K_L_GUN = 0x10, MIT_K_FREEZE = 0x11,
    MIT_K_FOODS = 0x12, MIT_K_MSBOMB = 0x13, MIT_K_FLIPPER = 0x14, MIT_K_S_SCOPE = 0x15, MIT_K_STARROD = 0x16, MIT_K_LIPSTICK = 0x17,
    MIT_K_HARISEN = 0x18, MIT_K_F_FLOWER = 0x19, MIT_K_KINOKO = 0x1A, MIT_K_DKINOKO = 0x1B, MIT_K_HAMMER = 0x1C, MIT_K_WSTAR = 0x1D,
    MIT_K_SCBALL = 0x1E, MIT_K_RABBITC = 0x1F, MIT_K_METALB = 0x20, MIT_K_SPYCLOAK = 0x21, MIT_K_M_BALL = 0x22,
    // the common items' own items (It_Kind_L_Gun_Ray ..)
    MIT_K_L_GUN_RAY = 0x23, MIT_K_STARROD_STAR = 0x24, MIT_K_LIPSTICK_SPORE = 0x25, MIT_K_S_SCOPE_BEAM = 0x26, MIT_K_L_GUN_BEAM = 0x27,
    MIT_K_HAMMER_HEAD = 0x28, MIT_K_F_FLOWER_FLAME = 0x29, MIT_K_EVYOSHIEGG = 0x2A,
};

// Oracle point "item.rules" (a trace's tick 0 x.melee.item_freq / item_mask): the match's frequency (-1 none) and switch
typedef struct MeleeItemRulesFeed { s32 freq; u32 mask_lo, mask_hi; } MeleeItemRulesFeed;

// ItemCommonData (it_804D6D28)
const u8 *melee_itco_data(const World *w);

// The kind's definition (NULL: not simulated) and whether it is simulated.
const MeleeItemDef *melee_itco_def(s32 kind);
// ref: itgroundcoll.c:it_8026E15C, for the fighters' items too: falling, its air collision; a contact bounces it (it_80276FC4), and on a
// floor it lands when slow enough (it_8026DDFC, it_8026DC24: its speed stopped, it_802725D4, it_8026DD5C), then `landed` runs
void melee_itco_air_land(World *w, Entity *it, void (*landed)(World *, Entity *));
// The item switch of a local match: every simulated kind (bit k = ItemKind k)
u64 melee_itco_mask_default(void);

// --- match setup (melee_game.c) ------------------------------------------------------------------------------------------------------
// melee_match_begin: the simulated kinds' Articles (itPublicData x4, it_804D6D24), their scripts added to the match
void melee_itco_load(const DataArena *a, MatchAssets *ma, DataAddr pub);
// melee_match_set_stage: the stage's weight of each kind (Ground_801C28CC) and its spawn-time scale (Ground_801C2AE8) from its
// grGroundParam (0: none) and StKind
void melee_itco_stage(const DataArena *a, DataAddr grparam, s32 stkind);
// melee_match_end: the block (MELEE_WORD_ITEMS) in the arena
DataAddr melee_itco_block(DataArena *a);
// The common Article of `kind` in this match (NULL when not loaded)
const MeleeArticle *melee_itco_article(const World *w, s32 kind);

// --- the match --------------------------------------------------------------------------------------------------------------------------
// The random spawner (itspawn.c:fn_8026C88C), once a frame from the stage step; the first call sets it up (it_8026D018).
// Returns the item it made this frame (NULL none).
Entity *melee_itco_step(World *w);
// ref: itdrop.c:it_8026C75C(&it_804A0E50) — a container's pick: a kind from the drop table (the switch's kinds from the Bob-omb on,
// by the stage's weights), -1 none. `purpose` names the draw (the container's caller).
s32 melee_itco_pick_drop(World *w, const char *purpose);
// A common item of `kind` at `pos` with its spawned logic run (Item_80268B18 + Item_8026A810); NULL when it isn't simulated or there
// is no room. The caller's velocity is set after (the container's drop: it_8026F53C).
Entity *melee_itco_spawn(World *w, s32 kind, const Entity *owner, Vec3 pos, f32 facing);
// ref: it_26B1.c:it_8026B4F0 / it_8026B47C — a healing item (eaten when picked up, ftpickupitem_8009447C) and its heal
bool melee_itco_heals(const World *w, const Entity *it, s32 *amount);
// Presentation: the model is hidden this frame by its life's blink (it_802728C8: the last ItemCommonData.x34 frames, one frame in
// every x44)
bool melee_itco_blink_hidden(const World *w, const Entity *it);
// The fan's held states (it/kinds/itharisen.c), asked for by its holder's HarisenSwing (melee_helditem.c): its opening animation
// (states 3 .. 6) at `rate`, and its growth on a hit (it_802927E8) or back to its own scale (it_8029282C)
void melee_itco_fan_open(World *w, Entity *it, s32 state, f32 rate);
void melee_itco_fan_grow(World *w, Entity *it, bool grow);
// The Star Rod's and the Lip's Stick's shot (ftstarrodswing.c:ft_800CD914, ftlipstickswing.c:ft_800CDB9C, their holder's
// accessory4_cb while it swings): the shot's sound its script names (cmd_vars[0], the empty one's own without ammo), and on the
// script's throw flag b0 the star / spore at the item's muzzle (its special attributes' x4 in the hand's frame; cmd_vars[1] its kind)
void melee_itco_shot_acc(World *w, Entity *f, Entity *it);
// ref: it_26B1.c:it_8026B594 — a held shooter out of ammo
bool melee_itco_empty(const Entity *it);
// The Ray Gun (it/kinds/itlgun.c) in its holder's LGunShoot (ft_0CDF.c): its shooting pose (it_8028E938) and the shot on the script's
// throw flag (ftCo_800CE1D4, the state's accessory4_cb)
void melee_itco_lgun_shoot(World *w, Entity *it);
void melee_itco_lgun_acc(World *w, Entity *f, Entity *it);
// The Super Scope (itsscope.c): the charge level `frames` held makes (it_80291CF4), the level it fires with the ammo left (it_80291DAC,
// -1 empty), the level's cost spent (it_80291F14), the muzzle in the hand's frame (it_80291CCC) and a beam fired (it_80291FA8)
s32 melee_itco_scope_level_raw(const World *w, const Entity *it, s32 frames);
s32 melee_itco_scope_level(const World *w, const Entity *it, s32 frames);
void melee_itco_scope_spend(const World *w, Entity *it, s32 level);
Vec3 melee_itco_scope_muzzle(const World *w, const Entity *it);
void melee_itco_scope_fire(World *w, Entity *it, Entity *owner, Vec3 pos, s32 level, f32 facing);
// The Fire Flower (it/kinds/itfflower.c) in its holder's FireFlowerShoot (ft_0CE3.c): it opens (it_80292E64) and closes (it_80292EAC),
// and a flame leaves `pos` (it_80292F14) while it has fuel
void melee_itco_fflower_open(World *w, Entity *it);
void melee_itco_fflower_close(World *w, Entity *it);
void melee_itco_fflower_flame(World *w, Entity *it, Entity *owner, Vec3 pos, f32 facing);
// The Lip's Stick's flower on a fighter's head (ftcommon.c:ftCommon_8007FC7C .. 8007FFD8, MeleeHit.flower): grown by the frame's
// Lip's Stick hits (the end of Fighter_procAttackColl), its damage tick and end (Fighter_procAnim), shaken off by the pad
// (procInput, not in hitlag), ended by a KO
void melee_flower_detect(World *w, Entity *f);
void melee_flower_tick(World *w, Entity *f);
void melee_flower_input(World *w, Entity *f);
void melee_flower_dead(World *w, Entity *f);
