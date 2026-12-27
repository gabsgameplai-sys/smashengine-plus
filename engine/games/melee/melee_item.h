// melee_item.h — Melee's projectiles and articles on the core entity layer (ARCHITECTURE §2.1).
//
// Melee's projectiles are items (melee src/melee/it/): an Item GObj with its own state table
// (anim/phys/coll callbacks per state), an item command script per state, up to four hitboxes,
// a lifetime, an owner, and a resolution pass after hits (Item_8026A294). Here an item is an
// article on the core's projectile interface (sm_article.h): an Entity of kind SM_KIND_ARTICLE
// spawned with article_spawn and ended with world_despawn, so its slot, its handle (Link) and all
// its bytes are sim state. The shared part is Entity.art: kind (ItemKind), id (Item.x1C), life
// (xD44_lifeTimer), hitlag (xCBC), the reflect this frame (SM_AOUT_REFLECT, by = xC64, dmg_mul /
// speed_mul = xC6C / xC70) and the credit; the owner is Link.owner (Item.owner), handed over on a
// reflect (article_hand_over). The rest of the Item is MeleeItem, in Entity.game_ext.
//
// The frame follows the item procs (ref: item.c:Item_8026862C's HSD_GObj_SetupProc calls), each
// run after every fighter's proc of the same priority, which is the core's phase-major order
// with fighters in the lower slots:
//   0 Item_802693E4 hitlag           -> Act pass 0
//   1 Item_80269528 anim, script     -> Act pass 1
//   4 Item_802697D4 physics, move    -> Move
//   5 Item_80269978 collision        -> Collide
//   9 Item_80269A9C accessory        -> Place
//   11 Item_80269B60 hitbox positions (it_8027137C) -> Place
//   14 Item_8026A294 resolution      -> Resolve
// An item's hitboxes against fighters are detected by the fighter (ftColl_8007925C in
// Fighter_procAttackColl), so they log into the fighter's Detect; the item's own detection
// (fighter hitboxes against item hurtboxes, Item_80269C5C) is not needed by the items here.
//
// Per-kind behaviour (the ItemStateTable callbacks and the ItemLogicTable) is a MeleeItemDef,
// supplied by the fighter that owns the article (melee_specials.h), so each fighter's file holds
// its own projectiles' code.
#pragma once
#include "melee_dyn.h"
#include "melee_skel.h"
#include "sm_data.h"
#include "sm_sim.h"

typedef struct MeleeItemDef MeleeItemDef;

// Item state (Item.msid) callbacks: anim returns true to destroy the item (Item_80269528),
// phys runs before the move (Item_802697D4), coll returns true to destroy it (Item_80269978).
typedef struct MeleeItemState {
    bool (*anim)(World *w, Entity *it);
    void (*phys)(World *w, Entity *it);
    bool (*coll)(World *w, Entity *it);
} MeleeItemState;

// ItemLogicTable (ref: it/kinds/types.h): outcomes of the resolution pass; true = destroy.
struct MeleeItemDef {
    s32 kind;                          // ItemKind
    const char *name;
    const MeleeItemState *states;
    s32 nstates;
    bool (*dmg_dealt)(World *w, Entity *it);      // its hitbox hurt someone (xC34 / xC4C)
    bool (*reflected)(World *w, Entity *it);      // a reflector sent it back (after the owner swap)
    bool (*clanked)(World *w, Entity *it);        // its hitbox met a fighter's (xC48)
    bool (*absorbed)(World *w, Entity *it);
    bool (*shield_bounced)(World *w, Entity *it); // it bounced off a shield (xDCE_b5)
    bool (*hit_shield)(World *w, Entity *it);     // it hit a shield
    void (*destroyed)(World *w, Entity *it);      // ItemLogicTable.destroyed
    bool (*dmg_received)(World *w, Entity *it);   // it took a hit (xCC8 / xCA0): melee_itemhit.c
    bool (*touched)(World *w, Entity *it);        // an inert hitbox touched it (Item.touched, xDCE_b6)
    // held items (melee_helditem.c; ItemLogicTable.picked_up / thrown / dropped / entered_air)
    void (*picked_up)(World *w, Entity *it);
    void (*thrown)(World *w, Entity *it);
    void (*dropped)(World *w, Entity *it);
    void (*entered_air)(World *w, Entity *it);
    // Item.on_accessory (Item_80269A9C, proc 9: before the hitboxes are placed; not in hitlag)
    void (*accessory)(World *w, Entity *it);
    // Item.jumped_on (Item_80269B60, proc 11): a fighter landed on it from above (ft_0819.c:ft_80081A00) while the kind's code had
    // set it (MeleeItem.stomp_cb; a state change clears it); true = destroy (destroy_type 2)
    bool (*jumped_on)(World *w, Entity *it);
    bool cosmetic;                     // no sim effect: not spawned (a serial is still taken)
    f32 (*draw_frame)(const Entity *it); // presentation: the animation frame the model shows (default: Item.x5CC)
    s32 (*draw_face)(const Entity *it);  // presentation: the face frame of animation 0 the model is left in (-1: none)
    // presentation: the root's first child joint, as the kind's code sets it on the JObj: its rotation replaced (true and
    // *rot set: Link's boomerang takes the throwing hand's), or hidden (*hidden: Dr. Mario's taunt pill until it is tossed)
    bool (*draw_child)(const Entity *it, Vec3 *rot, bool *hidden);
    bool grand_scale;                  // presentation: MeleeItem.model_scale scales the model's grandchild joint (HSD_JObjSetScale(itGetJObjGrandchild)), not the root
    bool child_scale;                  // presentation: MeleeItem.model_scale scales the root's first child (it_80272CC0(1): the Lip's Stick's flower), 0: its own
    f32 (*draw_grand_ry)(const Entity *it); // presentation: the grandchild joint's Y rotation (HSD_JObjSetRotationY), NULL: its own
    // presentation: the grandchild joint's translation as the kind's code sets it (HSD_JObjSetTranslate(itGetJObjGrandchild)):
    // false keeps the animation's; true replaces it by *t, or with *neg_rest by minus the animation's own times *t (per axis)
    bool (*draw_grand_t)(const World *w, const Entity *it, Vec3 *t, bool *neg_rest);
    // presentation: the root's world matrix replaced (a beam riding a joint: lb_8000C2F8 constrains it to it); false keeps the item's own
    bool (*draw_root)(const World *w, const Entity *it, f32 m[3][4]);
    bool draw_anim;                    // presentation: its model plays its states' animations (melee_item_model_load_anim)
    u32 art_flags;                     // the shared flags (SM_ARTF_*) the kind maps to (ARCHITECTURE §2.1)
    u8 load_states;                    // states whose scripts load (0: MELEE_ITEM_STATES)
    u8 anim_frames;                    // its states' animation frames are kept (melee_item_anim_advance); 2: states with no animation count too
    // ItemStateTable.anim_id per state: the ItemStateDesc (script, animation) a state plays, -1 none.
    // NULL: state i plays desc i.
    const s8 *descs;
};

// The article data a fighter's items read (ftData.x48_items[i]: ref it/types.h Article).
#define MELEE_ITEM_STATES 10
typedef struct MeleeArticle {
    s32 kind;                          // ItemKind it is registered as (it_8026B3F8)
    DataAddr article;                  // Article
    DataAddr common;                   // Article.x0_common_attr (ItemAttr)
    DataAddr special;                  // Article.x4_specialAttributes
    ScriptId script[MELEE_ITEM_STATES];// ItemStateDesc.xC_script, translated (0 = none)
    u8 has_anim[MELEE_ITEM_STATES];    // the state's desc has an animation (x0_anim_joint)
    Vec3 root_r, root_s;               // the model's root joint rotation / scale (x10_modelDesc)
    Vec3 j1_t, j1_r, j1_s;             // joint 1 (the root's first child): hitboxes on bone 1
    f32 scl;                           // ItemAttr.x60_scale
    u8 spin_level;                     // ItemModelDesc.xC >> 6 & 3: which joint of the model spins (0 the root)
    u8 _pad[3];
} MeleeArticle;

// Item.xDC8/xDCE/... flags the items here use.
enum {
    MIT_HITLAG = 1u << 0,              // xDC8.x9: frozen by hitlag (no anim, phys, move)
    MIT_UNUSED1 = 1u << 1,
    MIT_SHIELD_BOUNCE = 1u << 2,       // xDCE_b5: the shield hit bounces it (x42_b3)
    MIT_BOUNCE_FORCED = 1u << 3,       // xDCE_b4
    MIT_KEEP_OWNER = 1u << 4,          // xDCC_b1: a reflect keeps the owner
    MIT_REFLECT_KEEP = 1u << 5,        // xDCC_b2
    MIT_NO_REFLECT_DMG = 1u << 6,      // xDCC_b0: a reflect doesn't rescale the damage
    // the damage layer (melee_itemhit.c) and held items (melee_helditem.c)
    MIT_OWNER_HITS = 1u << 7,          // xDCE_b0: its owner's hitboxes hit it (set by a drop or throw, it_802754D4)
    MIT_TEAM_HITS = 1u << 8,           // xDCE_b1: its owner's team's do
    MIT_OWNER_ITEMS = 1u << 9,         // xDCE_b2: its owner's other items' hitboxes hit it
    MIT_HELD = 1u << 10,               // xDC8.x13: held by a fighter (no move, no ground items' nudge)
    MIT_THROWN = 1u << 11,             // xDC8.x14: thrown (its hits add the speed term, it_8026B1D4)
    MIT_LIFE = 1u << 12,               // xDC8.x15: the common life timer runs (it_8026B390)
    MIT_TOUCHED = 1u << 13,            // xDCE_b6: an inert hitbox touched it (ItemLogicTable.touched)
    MIT_NO_SFX = 1u << 14,             // xDCD_b2: no pick-up / throw sounds (the turnip's pull)
    MIT_DMG_HITLAG = 1u << 15,         // xDC8.xB: its hitlag is a hit's it took
    MIT_DROP_UPDATE = 1u << 16,        // the next melee_item_set_state is ITEM_DROP_UPDATE's (xC40 = xC44)
    MIT_HIDDEN = 1u << 17,             // the model's JOBJ_HIDDEN (it_8026BB44 / it_8026BB20): not drawn
    MIT_QUIET = 1u << 20,              // xDCF.b2 (it_8027518C: an explosion; the stuck arrow): its destroy plays no effect (ItemSwitch skipped)
    MIT_HITLAG_OFF = 1u << 19,        // xDC8.xC cleared (it_80274C60, an explosion's effect): no hitlag from the damage it deals
    MIT_NO_BLAST = 1u << 21,           // xDCC.b3 clear: past a blast zone it goes on (Corneria's lasers fly 1200 units off the stage, Dolphin trace)
    MIT_HITS_OWNER = 1u << 18,         // xDCD_b5: its hitboxes hit its own fighter (it_80275444: a Link bomb's explosion)
    MIT_RELEASE_ECB = 1u << 22,        // Item.xC1C is the released item's box (it_80275BC8 / it_80275D5C) until it lands (it_80275DFC)
    MIT_NO_NUDGE = 1u << 23,           // xDC8.x1A cleared (it_8026BDB4): no floor push of its own (melee.item.ground-nudge)
    MIT_BLAST = 1u << 24,              // xDD1.b0 (it_8027518C: an explosion): no other item is pushed off it
    MIT_ECB_FIXED = 1u << 25,          // xDCE.b7 cleared (the crate's spawn): its spin doesn't turn its ECB (it_80276214 skips mpColl_800436E4)
    MIT_OWN_LIFE = 1u << 26,           // the kind counts its life down itself (the barrel's rolling, it_8026B3A8 off): it blinks still (it_802728C8)
    MIT_HITS_OWN_ITEMS = 1u << 27,     // xDCD_b7 (it_80275414 / it_8027542C): its hitboxes hit its owner's other items (ownerless: other ownerless ones)
};

// An item's hurtboxes (Article.x8_hurtbones, ItHurtBoneDesc; at most 2: it_8027163C)
#define MELEE_ITEM_HURTS 2

// One item's runtime state (Entity.game_ext of an SM_KIND_ARTICLE entity).
typedef struct MeleeItem {
    s32 msid;                          // Item.msid
    s32 article;                       // index into MeleeChar.articles of article_chr
    CharId article_chr;                // the character whose article it is (the spawner; kept on a reflect)
    u8 _pad0[2];
    u32 flags;                         // MIT_*
    f32 facing;                        // facing_dir (+1 / -1)
    f32 halflife;                      // xD48_halfLifeTimer (lifetime * ItemCommonData.x4C, it_80275158)
    f32 anim_frame, anim_rate;         // x5CC / x5D0
    Vec3 rot, scale;                   // the root JObj's rotation and scale (the hitboxes' frame)
    s32 attack_id;                     // xD88_attackID (the owner's move at the spawn)
    u32 attack_instance;               // xD8C_attack_instance
    f32 dmg_mul;                       // xC3C (1)
    f32 dmg_mul2;                      // xC40 (1)
    // the frame's outcomes (Item_80269CC4 clears them after the resolution)
    s32 dmg_dealt;                     // xC34_damageDealt
    s32 reflect_over;                  // xC4C
    s32 clank_dmg;                     // xC48
    s32 shield_dmg;                    // xC50
    f32 reflect_dir;                   // xC68
    f32 shield_angle;                  // xC54
    Vec3 shield_normal;                // xC58
    s32 hitlag_dmg;                    // xCA8
    f32 hitlag_floor;                  // xCC0: a counter's hitlag floor for the item (the fighter's shield_unk1)
    f32 out_dir;                       // xCB8_outDamageDirection
    s32 victim;                        // xCF4_fighterGObjUnk (entity, -1)
    u32 phantom[4];                    // HitCapsule.victims_2 per hitbox: entities a phantom hit reached
    u32 ignore_id;                     // xAC4_ignoreItemID: items of one id share their hitboxes' victim records (0: none)
    f32 hit_size;                      // x3C: the last hitbox command's size, before its 1/scl
    f32 scl;                           // Item.scl where a kind sets it apart from ItemAttr.x60_scale (it_80274484); 0: the article's
    f32 jscale;                        // the root JObj's scale an item sets itself (HSD_JObjSetScale) on its hitboxes' offsets; 0: none
    Vec3 bone1;                        // joint 1's translation (MeleeArticle.j1_t): bone-1 hitboxes
    Vec3 bone2;                        // joint 2's translation where the kind sets it (Mewtwo's Shadow Ball wobble): bone-2 hitboxes
    u8 bone2_on;                       // a kind that places its bone-2 hitboxes at joint 1's translation + bone2
    u8 _pad_b2[3];
    u8 vars[64];                       // the kind's own variables (Item.xDD4_itemVar)
    u8 vars2[192];                     // more of them for the kinds with a long itemVar (PK Thunder's 16-position history)
    // --- its collision (melee_item_collide_air; ref: Item.x378_itemColl, xD3C_spinSpeed) ---
    Vec3 coll_cur;                     // CollData.cur_pos: where the last collision left it (the next one's start)
    f32 spin;                          // the spinning joint's rotation (it_80274990), the ECB's angle
    f32 spin_speed;                    // xD3C_spinSpeed: added to it each move in the air
    // --- the damage it takes (melee_itemhit.c; ref: Item.xC9C.., Item_80269CC4 clears the frame's) ---
    s32 dmg_taken;                     // xC9C: all it has taken (999 at most)
    s32 dmg_frame;                     // xCA0: this frame's, summed
    s32 dmg_frame_max;                 // xCA4: this frame's largest
    f32 kb;                            // xCC8_knockback: the strongest of this frame's hits
    s32 kb_angle;                      // xCAC_angle
    u32 kb_element;                    // xCC4
    f32 in_dir;                        // xCCC_incDamageDirection: -1 when hit from its right
    s32 src_port;                      // xCB0_source_ply (6: an ownerless item's)
    s32 src;                           // xCEC / xCF0: the fighter credited for the hit (entity, -1)
    s32 touch_by;                      // toucher: the entity whose inert hitbox touched it (-1)
    u8 intangible;                     // xD0C == 2: its hurtboxes take no hits
    u8 nhurt;                          // xAC8_hurtboxNum
    u8 hurt_off;                       // its hurtboxes' HurtCapsule state is Intangible (it_80271508)
    u8 _pad1;
    // --- stepped on (ref: Item.xDD0_flag.b0, xB54, xCFC, xCD0, jumped_on; ft_0819.c:ft_80081A00) ---
    u8 stompable;                      // xDD0_flag.b0: fighters falling onto its top land on it (it_80274CAC / it_80274C88)
    u8 stomp_cb;                       // Item.jumped_on is set (the kind's MeleeItemDef.jumped_on)
    u8 _pad_st[2];
    s32 stomper;                       // xCFC: the fighter that landed on it this frame, entity + 1 (0: none)
    f32 stomp_dir;                     // xCD0: -1 when that fighter is left of it (cleared after the resolution)
    f32 stomp_box[5];                  // xB54: its move last frame (unk_x, unk_y: it_80274D04) and its top (left x, right x, top y)
    // --- held (melee_helditem.c; ref: Item.xDC4, x51C, xD50/xD54, xC44) ---
    s32 holder;                        // the fighter holding it (entity, -1): Item.owner while xDC8.x13
    s32 hold_part;                     // xDC4: the fighter part it hangs from (FtPart)
    u32 throws, lands;                 // xD54_throwNum, xD50_landNum
    f32 throw_mul;                     // xC44: the throw's speed scale (ftCo_80095EFC's)
    // --- catching (ref: Item.xBCC_unk, xBD4_grabRange; it_2725.c:it_80274DFC scales both by the item's scale
    // every time its scale is set: a Peach turnip's grab range is scale^2 once pulled, scale^3 once thrown) ---
    f32 grab_off[2], grab_rng[2];
    // --- presentation: the model's own scale where the kind scales its JObj apart from the item's scl (Din's Fire
    // grows; the hitbox radius takes ItemAttr.scale, not this); 0: Item.scale as it is
    f32 model_scale;
    // --- the root JObj's world position where it isn't the item's (the hitboxes placed this frame use it; cleared after the
    // Place pass): a released held item whose JObj matrix still holds the hold's pose (the Link arrow's first frame)
    Vec3 root_pos;
    u8 root_pos_on;
    u8 cap_on;                         // a kind that sets its hitboxes' two ends itself (Master Hand's beams): cap_a to cap_b, every frame
    u8 _pad_rp[2];
    Vec3 cap_a, cap_b;
    // the rate the state's animation frame (Item.x5CC) advances at where a kind sets its AObjs' rate apart from the item's own
    // anim_rate that times the script (lb_8000BA0C on a child JObj); 0: anim_rate. A state change clears it.
    f32 frame_rate;
    // Item_80268D34: a state's animation swapped for another description's while the state goes on (the Link bomb's fuse):
    // that ItemStateDesc + 1, 0: the state's own. A state change clears it.
    u8 desc_override;
    u8 desc_restart;                   // the swapped animation starts from frame 0 at the next step
    u8 _pad_do[2];
    f32 nudge;                         // x70_nudge.x: the push off the items and fighters it overlaps on the floor (the last move's)
    f32 nudge_next;                    // ... this frame's, set in its proc 1 and moved by the next Move pass
    // the wind it made (an empty crate's blast: lb_800119DC), kept with the item as a fighter's are with the fighter (melee_dyn.h);
    // it goes with the item (the crate's blast outlives its wind's force: claim melee.dyn.wind)
    MeleeWind wind;
    // --- a kind's bulky variables (Sheik's chain: its 20 links and their history), cast by its file ---
    u8 vars_ext[2300];
} MeleeItem;

_Static_assert(sizeof(MeleeItem) <= sizeof(((Entity *)0)->game_ext), "MeleeItem too big for Entity.game_ext");
static inline MeleeItem *melee_item(Entity *e) { return (MeleeItem *)e->game_ext; }
static inline const MeleeItem *melee_citem(const Entity *e) { return (const MeleeItem *)e->game_ext; }
static inline bool melee_is_item(const Entity *e) { return e->kind == SM_KIND_ARTICLE; }

// Entity slots a match keeps for items (the harness's entity cap: fighters + this).
#define MELEE_ITEM_SLOTS 16

static inline bool melee_item_reflected(const Entity *e) { return (e->art.outcome & SM_AOUT_REFLECT) != 0; }

// Setup: load one of a fighter's articles (ftData.x48_items[i]) at match setup, registered as
// ItemKind `kind` (the fighter's Init_OnLoad it_8026B3F8 calls): its attributes, root joint and
// every state's command script (added to the match's scripts).
void melee_article_load(const DataArena *a, MatchAssets *ma, DataAddr article, s32 kind, const char *name,
                        MeleeArticle *out);

// --- spawning (ref: item.c:Item_80268B18 / Item_8026862C) ------------------------------------
typedef struct MeleeItemSpawn {
    s32 kind;                          // ItemKind
    const Entity *owner;               // the fighter (x0_parent_gobj), NULL
    Vec3 pos;                          // spawn position (SpawnItem.pos / prev_pos)
    f32 facing;
    s32 state;                         // initial state (Item_80268E5C); -1: set it later
    bool ground;                       // Item_80268B5C (grounded) instead of 80268B18
} MeleeItemSpawn;
// Spawn an item; NULL when the match has no free slot or the kind isn't loaded. A cosmetic
// kind takes its serial and returns NULL.
Entity *melee_item_spawn(World *w, const MeleeItemSpawn *s);
// A common item (melee_itco.h: kinds 0 .. 0x22, MeleeItem.article MELEE_ART_COMMON + kind) of the match's common Articles, its
// kind's spawned logic left to the caller (melee_itco_spawn); NULL when its Article isn't loaded (a serial is taken) or no slot is free
Entity *melee_item_spawn_common(World *w, s32 kind, const Entity *owner, Vec3 pos, Vec3 vel, f32 facing, bool ground);
// ref: itmaplib.c:it_80276100 — the initial collision of an air spawn with SpawnItem.x44_flag.b0 set: the item collides once at its
// spawn point (a floor under it lifts it by its ECB). Call it right after melee_item_spawn for the kinds that start at the floor.
void melee_item_settle(World *w, Entity *it);
// The stage's own Yaku item (it/kinds/ityaku.c, grMaterial_801C8CFC): a hitbox the stage places on one of its joints and switches
// with the item state (0 off, 2 the damage state: the script the stage file's ALDYakuAll gives state 2). It has no fighter and no
// article of a fighter's: `script` is that state-2 script (0: none), played by melee_item_stage_state. Never moves by itself, is
// never reflected, absorbed or clanked (its logic's callbacks are the stage's).
#define MELEE_ART_CANNON (-2)   // MeleeItem.article of a Corneria cannon's Yaku item: it has the capsule hurtbox of grMaterial_801C8DE0
#define IT_STAGE_YAKU 160   // ItemKind of the items the stages make (the probe's `kind`)
extern const MeleeItemDef kMeleeYaku;
Entity *melee_item_stage_spawn(World *w, Vec3 pos);
// A stage's own articles (Corneria's lasers: the stage file's itemdata; melee_gr_cn_items.c): spawned with no fighter behind them, the
// state set by the caller.
#define IT_ARWING_LASER 234
#define IT_GREATFOX_LASER 235
extern const MeleeItemDef kMeleeGreatFoxLaser, kMeleeArwingLaser;
const char *melee_gr_item_name(s32 kind);
Entity *melee_item_stage_spawn_kind(World *w, s32 kind, Vec3 pos, f32 facing);
void melee_item_stage_state(World *w, Entity *e, s32 msid, ScriptId script);
// Take an item serial without spawning (a cosmetic item the engine doesn't simulate).
u32 melee_item_take_serial(World *w);
// ref: item.c:Item_8026A8EC — destroy (the kind's destroyed callback, then the slot is freed).
void melee_item_destroy(World *w, Entity *it);
// The same with the item's destroy_type (Item.destroy_type, ItemSwitch): MELEE_DESTROY_TIMEOUT (0: its anim callback or life timer
// ran out: ItemAttr.destroy_gfx / destroy_sfx), _COLLIDE (1: its collision callback ended it) and _HIT (2: a hit, reflect, clank or
// shield outcome ended it) play the item's destroy / break effect and sound; _BLAST (3) and _NONE (4: Item.destroy_type's
// initial value, which a fighter's own Item_8026A8EC call leaves) play nothing. The effect and sound are cosmetic events.
enum { MELEE_DESTROY_TIMEOUT = 0, MELEE_DESTROY_COLLIDE = 1, MELEE_DESTROY_HIT = 2, MELEE_DESTROY_BLAST = 3, MELEE_DESTROY_NONE = 4 };
void melee_item_destroy_t(World *w, Entity *it, int destroy_type);
// ref: item.c:Item_80268E5C — change state: new callbacks, the state's script started and
// stepped once (ITEM_ANIM_UPDATE).
void melee_item_set_state(World *w, Entity *it, s32 msid);
// Item_80268E5C's flag ITEM_HIT_PRESERVE (1 << 4)
enum { MELEE_ISF_HIT_PRESERVE = 1u << 4 };
void melee_item_set_state_ex(World *w, Entity *it, s32 msid, u32 flags);
// ref: it_2725.c:it_80275158 — both life timers
void melee_item_set_lifetime(const World *w, Entity *it, f32 frames);
// ref: itcoll.c:it_80272460 — a hitbox's damage: `dmg` raw, staled by the owner's queue
void melee_item_set_hitbox_damage(World *w, Entity *it, Hitbox *hb, u32 dmg);
// ref: ithitbox.c:it_80275640 — every live hitbox's damage times mul (it_80272460 of the product)
void melee_item_scale_damage(World *w, Entity *it, f32 mul);
// ref: it_2725.c:it_80274594 — the item takes its owner's scale (1 for every fighter here) and
// its hitboxes their size without the 1/scl (it_80275534(x3C))
void melee_item_owner_scale(Entity *it);
// ref: itgroundcoll.c:it_8026D9A0 (it_80276214 + mpColl_800477E0): the item's collision as the game runs it, on the
// core's resolver (env_air): its ECB (ItemAttr.x40's box at the item's scale, turned by the model's spin angle,
// mpcoll.c:mpColl_LoadECB_Fixed) grows from last frame's shape to the new one along the move; a floor pushes out
// without landing. Returns the SM_COLL_* contacts (CollState: the normals).
u32 melee_item_collide_air(World *w, Entity *it);
// ref: itgroundcoll.c:it_8026D564 (mpColl_8004B108): the item's ground move; true while it stays on its floor (it leaves it at an end)
bool melee_item_collide_ground_mask(World *w, Entity *it, u32 *mask);
// ref: itgroundcoll.c:it_8026D62C (mpColl_8004B108): the item rides the floor it is on; false when it left it
// ref: itgroundcoll.c:it_8026D8A4 (mpColl_8004B2DC): the same, stopping at the floor's ends (*mask: SM_COLL_EDGESTOP_L / _R there)
bool melee_item_collide_ground_stop(World *w, Entity *it, u32 *mask);
bool melee_item_collide_ground(World *w, Entity *it);
// ref: itmaplib.c:it_80276100 — a spawn with the initial-collision flag (SpawnItem.x44_flag.b0): the item, spawned at its
// MeleeItemSpawn.pos, is collided from `from` (SpawnItem.pos, a fighter's ECB centre) with the landing air collision
void melee_item_initial_collision(World *w, Entity *it, Vec3 from);
// The same with the ECB source set by the item itself (CollData.ecb_source: up, down, front, back; Bowser's flame
// sets 3 each every frame) instead of ItemAttr.x40's box
u32 melee_item_collide_air_src(World *w, Entity *it, f32 up, f32 down, f32 front, f32 back);
// The same with the resolver's air flags (SM_AIR_*): 0 lands on a floor (it_8026DA08, mpColl_800471F8)
u32 melee_item_collide_air_ex(World *w, Entity *it, u32 air_flags);
// the scale of the item's ECB source box (ItemAttr.x40): its model scale, times ItemCommonData.xE8 while it flies released (MIT_RELEASE_ECB)
f32 melee_item_ecb_scale(const World *w, const Entity *it);
// ref: itmaplib.c:it_80275DFC — the released item's full box back (Item.xC1C = xC0C). Only the landing callers restore it: the
// wrappers it_8026E414 .. it_8026E7E0 on any floor contact, it_8026E15C / E248 / E32C through it_8026DC24 on the first landing
// (landNum <= 1), Link's bomb's flight through it_80275D5C; a bare air collision (it_8026DA08, it_8026E0F4) or a ground one keeps it
void melee_item_restore_ecb(Entity *it);
// ref: it_2725.c:it_80274658 + it_80274A64 — the spin speed for this frame (item->spin_spd, scaled, signed by the
// facing and the velocity) and the spinning joint turned by it (in the air)
void melee_item_spin(const World *w, Entity *it);
// the same with the speed set once by the caller (the Egg Throw's: it_80274658's argument is its throw's) and turned each move
void melee_item_spin_start(const World *w, Entity *it, f32 arg1);
void melee_item_spin_turn(Entity *it);
// ref: itmaplib.c:it_8027781C on the core's contacts (melee_item_collide_air): mirrors off every surface hit
bool melee_item_mirror_coll(World *w, Entity *it, u32 mask);
// ref: it_2725.c:it_80272860 — the item's gravity g per frame on its vertical speed, held under `cap`
void melee_item_gravity(Entity *it, f32 g, f32 cap);
// ref: itmaplib.c:it_8027781C — mirror the velocity off the surfaces `env` names, at ItemAttr.x58 of its speed;
// true if it bounced (floor: the floor's normal)
bool melee_item_mirror(World *w, Entity *it, u32 env, Vec2 floor);
// ref: it_2725.c:it_80272560 — hitbox idx off, then all four placed again
void melee_item_hitbox_off(Entity *it, u32 idx);
// ref: it_2725.c:it_80274484 — the item at scale `s` (Item.scl: its model, hitbox frame, later hitboxes' 1/scl), its hitboxes their
// size without the 1/scl (it_80275534(x3C)), its pick-up range and boxes times s (it_80274DFC / it_80274E44: 1 leaves them)
void melee_item_set_scl(World *w, Entity *it, f32 s);
// ref: it_2725.c:it_80272674 — hitbox idx (off) on again, its records kept, placed where it is now
void melee_item_hitbox_on(Entity *it, u32 idx);
// ref: itgroundcoll.c:it_8026EA20 -> mplib.c:mpCheckAllRemap: the stage line the segment a-b
// crosses nearest a (its index in *line), and the crossing in *out
bool melee_item_map_segment(const World *w, Vec2 a, Vec2 b, Vec2 *out, s32 *line);
// The rays (itRay_ItemVars: scale, angle, speed, the position before the move): Fox's and Falco's laser, the Ray Gun's shot
// (melee_ft_fox.c). ref: it/kinds/inlines.h:Item_UpdateRayAnimation (+ it_80273130), the phys (the position kept),
// it_8029C4D4 (through the stage: its life to 1), Item_BounceRayOffShield
bool melee_ray_anim(World *w, Entity *it, f32 max_scale, f32 divisor);
void melee_ray_phys(World *w, Entity *it);
bool melee_ray_coll(World *w, Entity *it);
bool melee_ray_shield_bounced(World *w, Entity *it);
// The flames (itKoopaFlame_ItemVars at the item's vars): Bowser's breath and the Fire Flower's (melee_ft_koopa.c). Its velocity is
// speed * (sin, cos)(angle), normalized into vel (the Phys); the Coll's ECB is 3 every way and a contact turns its angle toward the
// surfaces' normals (summed onto the last direction, or from nothing when `fresh`: the Fire Flower's it_802993E0)
typedef struct MeleeFlame {
    Vec3 dir, vel;
    f32 angle, speed, scale;
    s32 frames;
    s32 gfx, spawned;   // Bowser's: x48_gfx (the mouth's direction pick: which fire effect), x44_spawned
} MeleeFlame;
void melee_flame_phys(World *w, Entity *it);
bool melee_flame_coll(World *w, Entity *it, bool fresh);
// The item's kind definition and article (NULL if unknown).
const MeleeItemDef *melee_item_def(const World *w, const Entity *it);
const MeleeArticle *melee_item_article(const World *w, const Entity *it);
// Its Article special attributes (Article.x4_specialAttributes) in the match's arena.
const u8 *melee_item_special(const World *w, const Entity *it);
// The owner as an entity (NULL if none).
Entity *melee_item_owner(World *w, const Entity *it);

// --- frame phases (called by melee_game.c / melee_hit.c for SM_KIND_ARTICLE entities) ---------
void melee_item_act_pass(World *w, Entity *it, u32 pass);
void melee_item_move(World *w, Entity *it);
void melee_item_collide(World *w, Entity *it);
void melee_item_place(World *w, Entity *it);
void melee_item_resolve(World *w, Entity *it);
// Script ops of item command scripts (MELEE_SOP_IT_*).
void melee_item_script_op(World *w, Entity *it, u32 op, const u32 *args, u32 nargs);

// --- fighters against items (ref: ftcoll.c:ftColl_8007925C, called by the fighter's Detect) ----
// Every item's hitboxes against fighter `vic`: reflector, absorber, clank, shield, hurtboxes.
void melee_item_detect_fighter(World *w, Entity *vic);
// A world point on the item's root joint (lb_8000B1CC on the item's JObj), for hitboxes.
Vec3 melee_item_point(const Entity *it, Vec3 off);

// --- items taking hits (melee_itemhit.c; ref: item.c:Item_80269C5C, proc 13, after the fighters') --
// Fighters' hitboxes against its hurtboxes (it_802703E8), other items' hitboxes against it and the
// item-against-item clanks (it_802706D0), then the strongest hit's knockback (it_80270E30). The
// outcome (Item.xCA0 / xCC8) is applied by its Resolve (Item_8026A294's dmg_received branch).
void melee_item_detect(World *w, Entity *it);
// Its hurtboxes from its Article (it_8027163C), at spawn.
void melee_item_init_hurt(World *w, Entity *it);

// --- held items (melee_helditem.c; ref: it/item.c Item_8026AB54 / 8026ABD8 / 8026AC74 / 8026AD20,
// it/it_2725.c it_802742F4 / it_80273748 / it_80273F34, ft/kinds/ftCommon/ftCo_ItemThrow.c) -----------
// A fighter holds at most one item (Fighter.item_gobj; the second slot x1978 is the heavy items'). The
// held item's JObj hangs from the fighter's part (an RObj constraint); its Item.pos is left where it
// was until the item is let go, and the throw places it at the hand.
Entity *melee_held_item(World *w, const Entity *f);
bool melee_item_heavy(const World *w, const Entity *it);   // ItemAttr.x0_is_heavy (itIsHeavy)
// ref: ftlib.c:ftLib_IsItemVisible (it_8026EECC's test for an item with an owner): whether the holder lets the item it
// holds be drawn: not while the holder is invisible, nor while its script hid its held item (MeleeExt.item_hidden).
// Presentation reads it; true for any item that is not `f`'s held one.
bool melee_item_shown_by_holder(const World *w, const Entity *f, const Entity *it);
// ref: ftcommon.c:ftCommon_8007F5CC's callbacks: the held item hidden (shown false) or shown again moves the hand's pose
void melee_hand_item_vis(World *w, Entity *e, bool shown);
// ItemAttr.x0_hold_kind (itGetHoldKind): how a fighter holds it
s32 melee_held_hold_kind(const World *w, const Entity *it);
// ref: Item_8026AB54 (it_802742F4, then its picked_up logic) with fp->item_gobj set: `f` holds `it`
// from Fighter part `part`.
void melee_item_give(World *w, Entity *it, Entity *f, s32 part);
// The same without fp->item_gobj (Item_8026AB54 alone): the item hangs from the part but isn't the fighter's
// held item (Samus's Charge Shot in her hand).
void melee_item_attach(World *w, Entity *it, Entity *f, s32 part);
// How the held item leaves the hand (melee_item_release).
enum { MELEE_RELEASE_PLACE,   // Item_8026ABD8: let go where the hand is (its velocity `vel` as given)
       MELEE_RELEASE_DROP,    // Item_8026AC74: dropped from `pos` (the dropped logic)
       MELEE_RELEASE_THROW,   // Item_8026AD20: thrown from `pos` (the thrown logic)
       MELEE_RELEASE_LET_GO }; // it_2725.c:it_8027429C: let go at the holder's part, no logic, its owner's
                               // hits still pass it by (no it_802754D4)
void melee_item_release(World *w, Entity *it, Vec3 pos, Vec3 vel, f32 mul, u32 how);
// The item's state animation frame (Item.x5CC) for a kind whose MeleeItemDef asks (anim_frames): the
// state's HSD_AnimJoint advances and holds at its end (HSD_JObjAnimAll / lbGetJObjCurrFrame).
void melee_item_anim_advance(World *w, Entity *it);
// ref: lb_00B0.c:lb_8000B09C — the state's animation has played to its end (needs MeleeItemDef.anim_frames)
bool melee_item_anim_finished(const World *w, const Entity *it);
// ref: item.c:Item_802694CC — one step of the state's animation, then of its command script
void melee_item_step(World *w, Entity *it);
// the same (Item_802694CC), under the name the Zelda/Sheik code uses
void melee_item_anim_update(World *w, Entity *e);
// The item's attach bone's local translation, negated (ItemModelDesc.x8_bone_attach_id; it_80273748's sp3C):
// where its root sits from the hand that holds it.
Vec3 melee_item_attach_back(const World *w, const Entity *it);
// The same for an Article in arena `a` (a held prop the sim does not make: the renderer's blaster guns)
Vec3 melee_article_attach_back(const DataArena *a, DataAddr article);
// ref: it_26B1.c:it_8026B1D4 — a hitbox's damage on a hit: a thrown item adds a speed term.
f32 melee_item_hit_damage(const World *w, const Entity *it, const Hitbox *hb);
// ref: itcoll.c:itColl_BounceOffVictim / it_2725.c:it_80273030 (the turned item's speed)
void melee_item_bounce_off_victim(const World *w, Entity *it);

// The fighter's side (ftCo_ItemThrow.c, ftpickupitem.c):
// ref: ftCo_800957F4 — enter an item throw state (msid ftCo_MS_LightThrowF.. LightThrowAirLw4)
void melee_item_throw_enter(World *w, Entity *e, s32 msid);
// The item branch of the attack gates (ftCo_Attack1 / S3 / Hi3 / Lw3 / S4 / Hi4 / Lw4 / Dash _CheckInput):
// true when a held item turned the input into a throw (the gate then returns true).
enum { MELEE_HG_ATTACK1, MELEE_HG_S3, MELEE_HG_HI3, MELEE_HG_LW3, MELEE_HG_S4, MELEE_HG_HI4, MELEE_HG_LW4, MELEE_HG_DASH };
bool melee_held_attack_gate(World *w, Entity *e, u32 which, f32 sign, bool cstick);
// The grab gates' item branch (ftCo_Catch.c): ftCo_800951D0, ftCo_80095254, ftCo_800952DC
enum { MELEE_HC_CATCH, MELEE_HC_DASH, MELEE_HC_DASH_ATTACK };
bool melee_held_catch_gate(World *w, Entity *e, u32 which);
// ftCo_80094E54 with a held item: A throws it as the forward (or back) smash throw, LightThrowF4 / B4 (the dash's first
// frames; the roll's glide toss)
bool melee_held_a_throw4(World *w, Entity *e, bool back);
// Catching an item (ref: ftpickupitem.c, ftCo_Attack100.c):
// ftpickupitem_80094790 — an A attack's first act when an item is in reach: the pick-up state (ftCo_MS_LightGet);
// true when it started (the attack doesn't).
bool melee_pickup_try(World *w, Entity *e);
// ref: ftCo_Lift.c:ftCo_800974C4 (MCB_HEAVY_DROP): the held item let go where it is (Item_8026ABD8 with no speed)
void melee_heavy_drop(World *w, Entity *e);
// ftCo_800D7100 — in the air, a Z (A with a shield button) takes a light item in reach at once; no motion change
bool melee_gate_item_catch(World *w, Entity *e);
// ftCo_800D705C — the same input with nothing in reach opens the catch window (an air dodge's start and its frames)
bool melee_gate_item_catch_open(World *w, Entity *e);
// ftCo_800D71D8 — each frame of a window: an item in reach is caught
void melee_item_catch_window(World *w, Entity *e);
// ref: ftCo_ItemThrow.c:ftCo_80095328 — the air states' throw (and drop) of a held item
bool melee_held_air_gate(World *w, Entity *e);
// ref: ftCo_AttackAir.c:checkItemThrowInput — the aerial `aerial` (its msid) shoots a held shot item instead (true when it did)
bool melee_held_shoot_air(World *w, Entity *e, s32 aerial);
// ref: ftCo_ItemThrow.c:ftCo_80095EFC (accessory4_cb MCB_ITEM_THROW_ACC): the hand's position, the release
void melee_item_throw_acc(World *w, Entity *e);
// ref: fighter.c:Fighter_8006CDA4 — a launch may knock the held light item loose (HSD_Randi(x418) < damage)
void melee_held_on_damage(World *w, Entity *e, f32 damage);
// ref: ft_0D31.c:ftCo_800D331C — a KO destroys the held item
void melee_held_on_dead(World *w, Entity *e);
// A held item's grip (ftAnim_80070FB4 / 80070E74 / 80070904): the pickup asks for the hand's pose (put on
// now when at_once), a motion change puts the asked poses on, and the animation step lays them over the
// hand's joints.
void melee_hand_on_pickup(World *w, Entity *e, const Entity *it, bool at_once);
void melee_hand_motion_change(Entity *e);
// melee_hand_pose_apply puts the pose on the animation skeleton (pose.target) and copies those joints onto the
// drawn pose; while a pose holds them (FighterBone.flags_b5) no animation set on that skeleton touches them:
// melee_hand_keep_target puts them back from `before` (a copy of pose.target) after a write.
void melee_hand_pose_apply(const World *w, Entity *e);
bool melee_hand_holds(const Entity *e);
void melee_hand_keep_target(const World *w, Entity *e, const BonePose *before);
// The item throw states (ftCo_MS_LightGet.. HeavyThrowLw4), NULL for others.
typedef struct MeleeStateDef MeleeStateDef;
const MeleeStateDef *melee_helditem_state_def(s32 msid);
// ref: ft_0CD1.c:ft_800CD31C (MCB_SWING_HIT): a hit during a swing puts the held item's hand pose back (OnItemPickup(1))
void melee_swing_hit(World *w, Entity *e);
void melee_fan_hit(World *w, Entity *e);    // MCB_FAN_HIT
void melee_fan_deal(World *w, Entity *e);   // MCB_FAN_DEAL
void melee_fflower_acc(World *w, Entity *e);   // MCB_FFLOWER_ACC: the Fire Flower's stream (ft_0CE3.c:ftCo_800CE650)
void melee_fflower_hit(World *w, Entity *e);   // MCB_FFLOWER_HIT: it closes (ftCo_800CE620)
void melee_scope_start_hit(World *w, Entity *e);   // MCB_SCOPE_START_HIT: the Super Scope's charge spent (fn_800D7938)
void melee_scope_hit(World *w, Entity *e);         // MCB_SCOPE_HIT: the hand's hold back (fn_800D8378)
void melee_scope_rapid_acc(World *w, Entity *e);   // MCB_SCOPE_RAPID_ACC: Rapid's shot (fn_800D80F4)
void melee_scope_fire_acc(World *w, Entity *e);    // MCB_SCOPE_FIRE_ACC: Fire's shot (fn_800D86B8)

// The projectile interface's entry points for Melee items (GameModule.article).
extern const ArticleRules kMeleeArticleRules;

// --- trace export ---------------------------------------------------------------------------
// Every simulated item, in spawn order, as the probe's "items" list (probes/TRACE.md §2.2).
void melee_trace_items(const World *w, FILE *o);
