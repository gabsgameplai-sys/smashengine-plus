// brawl_article_int.h — what brawl_article.c shares with the article classes that live in their own files
// (brawl_art_snake.c: Snake's weapons). Not for anything else.
#pragma once
#include "brawl_article.h"
#include "brawl_itemparam.h"

const BrawlChar *brawl_art_char(const World *w, const Entity *a);
const BrawlArticleDef *brawl_art_def(const World *w, const Entity *a);
bool brawl_is_article(const Entity *e);
u32 brawl_art_pose_at(const World *w, const Entity *a, f32 frame, Mat43 *out);
void brawl_art_change_motion(World *w, Entity *a, s32 sub);
Vec3 brawl_art_bone_point(const World *w, const Entity *a, s32 bone, Vec3 off);   // a point on one of the article's bones (as its hitboxes are placed)
void brawl_pikmin_grab_op(World *w, Entity *art, u32 ev, const u32 *pr, u32 np);   // a Pikmin's catch box or throw (brawl_grab.c)
void brawl_art_change_status(World *w, Entity *a, s32 status);
void brawl_art_remove(World *w, Entity *a);
bool brawl_art_motion_ended(const World *w, const Entity *a);
bool brawl_art_motion_ends_now(const World *w, const Entity *a);
// Makes the owner's article `index` as a child of `from` (a weapon making another: a mortar's shell)
Entity *brawl_art_make(World *w, Entity *owner, u32 index, const Entity *from);
// The owner's oldest live article of an index, NULL if none
Entity *brawl_owner_article(World *w, const Entity *owner, u32 index);
s32 brawl_art_var_get_i(World *w, Entity *a, u32 var);
// A script operand pair (type, value) as a float / an int (types: 1 a scalar, 5 a variable, ...)
f32 brawl_art_pair_f(World *w, Entity *a, u32 type, u32 value);
s32 brawl_art_pair_i(World *w, Entity *a, u32 type, u32 value);
f32 brawl_art_var_get_f(World *w, Entity *a, u32 var);
void brawl_art_place_hitboxes(World *w, Entity *a);

// Yoshi's egg (brawl_art_yoshi.c; claims brawl.yoshi.egg-article.*)
void brawl_yoshi_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_yoshi_eject(World *w, Entity *owner, u32 index);
bool brawl_yoshi_move(World *w, Entity *a);
void brawl_yoshi_stage(World *w, Entity *a);
void brawl_yoshi_status(World *w, Entity *a, s32 status);
void brawl_yoshi_hit(World *w, Entity *a);
void brawl_yoshi_star_start(World *w, Entity *owner, Entity *a);
void brawl_yoshi_star_stage(World *w, Entity *a);

// Ness's and Lucas's PSI Magnet ate a projectile of that much damage (brawl_ft_ness.c): it heals them and puts them in SpecialLwHit
void brawl_ness_absorbed(World *w, Entity *vic, f32 damage, Vec3 at);

// The graphic effects of the PSI articles and PSI Magnet, per fighter (brawl_art_pk.c; claim brawl.pk.effects): effect ids are EFLS indexes of the
// fighter's own file (file = ftKind + 1). Ness (kind 0x0A) and Lucas (0x1A) share the code, only these differ.
typedef struct PkFx {
    u32 file;                           // ef_ness 11, ef_lucas 27
    u8 bullet, bullet_end, bomb;        // PK Flash / Freeze: the ball (follows, ends with its Move status), the end puff, the explosion (world)
    u8 thunder_b, thunder_c;            // PK Thunder: each trail unit's effect (the sixth is C)
    f32 thunder_scale, thunder_z;       // ... at that scale and that offset along z
    u8 magnet;                          // PSI Magnet's dome (follows the fighter)
    s32 magnet_bone;
    f32 magnet_y, magnet_z;
    s32 absorb_node;                    // the node the absorption beam points at (Ness 37; Lucas's is not read: brawl.pk.absorb-lucas)
    u16 magnet_sfx, thunder_sfx;        // the sounds the code plays (claim brawl.pk.sound): the Magnet's hold loop, PK Thunder's loop on its first trail unit
} PkFx;
const PkFx *brawl_pk_fx(u8 kind);
void brawl_pk_magnet_start(World *w, Entity *fighter);   // the dome's request (Hold's first init), once per Magnet
void brawl_pk_magnet_end(World *w, Entity *fighter);     // ... and its end

// --- Samus's weapons (brawl_art_samus.c; claims brawl.samus.*) ---
void brawl_samus_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
void brawl_samus_status(World *w, Entity *a, s32 status);
bool brawl_samus_move(World *w, Entity *a);
void brawl_samus_stage(World *w, Entity *a);
void brawl_samus_fixpos(World *w, Entity *a);
void brawl_samus_resolve(World *w, Entity *a);
// A reflector turned it round (Weapon::reflect: art_reflected has taken the common part)
void brawl_samus_reflect(World *w, Entity *a);
bool brawl_samus_hop(World *w, Entity *a, const Hitbox *hb, Vec3 from, Vec3 centre);
// PSA 10 09 on her Charge Shot (article index, the charge counter and its top): it leaves the arm cannon
void brawl_samus_shoot(World *w, Entity *owner, u32 index, s32 charge, s32 top);

// --- Snake's weapons (brawl_art_snake.c; claims brawl.snake.*) ---
// Whether a Brawl article code is one of Snake's
bool brawl_snake_code(u8 code);
// whether a Snake weapon's hitboxes also hit the fighter it is credited to (the explosives)
bool brawl_snake_hits_owner(const BrawlArtExt *x);
// Requirement 0x1C for a Snake article code: another may be made
bool brawl_snake_available(const World *w, const Entity *e, u8 code);
// A graphic effect an article's own code asks for (11 00 / 11 01 with the parameters given; brawl_article.c)
void brawl_art_effect(World *w, Entity *a, u32 id, s32 bone, Vec3 off, Vec3 rot, f32 scale, bool follow, bool ends_with_status);
// A hitbox set by code (id, damage, angle, kbg, bkb, wkb, size, offset, SM_HBF_* flags, the special flags word, element)
void brawl_art_hitbox(World *w, Entity *a, u32 id, f32 damage, s16 angle, f32 kbg, f32 bkb, f32 wkb, f32 size, Vec3 off, u32 flags, u32 special, u32 element);
// The article was made (common fields set): positions it, sets its energies; may set the first motion/status
void brawl_snake_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
// The energy step of a live article (brawl_art_move), true when it handled the whole step
bool brawl_snake_move(World *w, Entity *a);
// Its map/contact check (brawl_art_collide, before the scripts)
void brawl_snake_stage(World *w, Entity *a);
// A script event on one of Snake's articles that needs the class: 10 00 Generate Article from it, 0C 06 ..., true if handled
bool brawl_snake_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np);
// A requirement an article's script asks that needs the class (Snake's articles); returns true if it handled it, *v the answer
bool brawl_snake_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v);
// The article changed status (after the common bookkeeping, before its entry script runs)
void brawl_snake_status(World *w, Entity *a, s32 status);
// PSA 10 01 on a Snake article index (Article Event 02: soGenerateArticleManageModule::shoot -> eject -> unlinkOwner): the
// article goes free of its fighter (the mine is planted, the Cypher let go, C4 armed); `arg` the event's second value or -1
void brawl_snake_eject(World *w, Entity *owner, u32 index, s32 arg);
void brawl_snake_event_box(World *w, Entity *owner, u32 index);   // "10 09": Snake's box is thrown
// Snake's requirement 0x18 on one of his articles: what its state is for the second value
bool brawl_snake_req18(const BrawlArtExt *x, s32 value);
// The article is going: it tells its fighter (the missile: hit or away)
void brawl_snake_removed(World *w, Entity *a);
// After the update's Resolve: the Cypher takes the hand's place from the pose the owner's status change left
void brawl_snake_late(World *w, Entity *a);
// The mine's Inert Collision against a fighter placed this update (it goes off on the first one in it)
void brawl_snake_search(World *w, Entity *a, Entity *vic);
// The article a script's remote status or eject reaches among the owner's of an index: Snake's C4, the newest one still in his hands
Entity *brawl_snake_pick(World *w, Entity *owner, u32 index);
// Resolve: after the article's hits this tick
void brawl_snake_resolve(World *w, Entity *a);

// --- Link's weapons (brawl_art_link.c; claims brawl.link.*) ---
bool brawl_link_code(u8 code);
void brawl_link_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
void brawl_link_eject(World *w, Entity *owner, u32 index);
bool brawl_link_move(World *w, Entity *a);
void brawl_link_stage(World *w, Entity *a);
void brawl_link_status(World *w, Entity *a, s32 status);
bool brawl_link_requirement(World *w, Entity *a, u32 req, bool *v);
void brawl_link_removed(World *w, Entity *a);
void brawl_link_bounce(World *w, Entity *a);
// The Remote Bomb (an item): Link's SpecialLw makes it, the common item terms ask whether he holds one, the Throw Item event throws it
void brawl_link_bomb_make(World *w, Entity *owner);
bool brawl_link_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
void brawl_link_throw_item(World *w, Entity *owner, f32 ox, f32 oy, bool placed);
// Fighter::notifyThrowItem's smoke and flash for a light-throw motion (Link's, Toon Link's and Peach's; claim brawl.link.throw-fx)
void brawl_item_throw_fx(World *w, Entity *owner, s32 mot, s32 hand);
void brawl_link_resolve(World *w, Entity *a);
bool brawl_link_hits_owner(const BrawlArtExt *x);
f32 brawl_link_bomb_blink_frame(const BrawlArtExt *x);
bool brawl_link_bomb_hung(const World *w, const Entity *a, s32 *bone);
f32 brawl_link_bomb_scale(const World *w, const Entity *a);
f32 brawl_link_bomb_spin(const BrawlArtExt *x, s32 facing);
bool brawl_link_bomb_visible(const World *w, const Entity *a);
// The boomerang is back at Link's node (event 2104): he takes it in his catch if his status allows (ft_link.c); false: the boomerang goes
bool brawl_link_catch(World *w, Entity *owner);
void brawl_link_unlink(World *w, Entity *owner);

// --- King Dedede's weapons (brawl_art_dedede.c; claims brawl.dedede.*) ---
bool brawl_dedede_code(u8 code);
void brawl_dedede_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
// A swallowed fighter leaves its star (Fighter link event 25): the star goes
void brawl_dedede_star_release(World *w, Entity *star);
bool brawl_dedede_move(World *w, Entity *a);
void brawl_dedede_shoot(World *w, Entity *owner, u32 index, s32 action);   // PSA 10 09 (Article.shoot): the Waddle minion leaves his hand in an action
void brawl_dedede_act(World *w, Entity *a);
void brawl_dedede_stage(World *w, Entity *a);
void brawl_dedede_status(World *w, Entity *a, s32 status);
void brawl_dedede_fixpos(World *w, Entity *a);
bool brawl_dedede_motion_ended(World *w, Entity *a);
void brawl_dedede_jump(World *w, Entity *a);
void brawl_dedede_bounce(World *w, Entity *a);   // 0C 06 on a Gordo: the bounce off the floor it met
f32 brawl_gnw_food_spin(const World *w, const Entity *a);
void brawl_dedede_removed(World *w, Entity *a);   // a minion goes: its thrower's count (LA-Basic 64) falls (Fighter::notifyEventLink case 60)
// The minions as a fighter's victims (brawl_hit.c detect / resolve; claim brawl.dedede.follower-hit): the hit area now (false: it cannot be hit), its
// damage so far, and the hit's reaction (damage, hitstun frames, the launch speed, the way it faces afterwards, the hitlag)
bool brawl_dedede_expel(World *w, Entity *owner);                  // the throw with the cap reached: the oldest minion that can be taken goes
Entity *brawl_dedede_pick_target(World *w, const Entity *e);        // the minion in reach of his item pick-up (A), NULL if none
bool brawl_dedede_take(World *w, Entity *owner, Entity *minion);    // SpecialSGet's init: the minion is his and in his hand
void brawl_dedede_release(World *w, Entity *owner, bool thrown);    // a throw cut off with a minion in the hand: let go in the fall, or taken away
bool brawl_dedede_hurt(const World *w, const Entity *a, Vec3 *centre, f32 *radius);
f32 brawl_dedede_percent(const Entity *a);
void brawl_dedede_hit(World *w, Entity *a, f32 damage, f32 hitstun, f32 vx, f32 vy, s32 lr, s32 hitlag);
bool brawl_dedede_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np);   // a script event on a minion that needs the class (10 0E: the Doo's beam)

// --- Zelda's Din's Fire (brawl_art_zelda.c; claims brawl.zelda.*) ---
bool brawl_zelda_code(u8 code);
void brawl_zelda_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_zelda_status(World *w, Entity *a, s32 status);
void brawl_zelda_act(World *w, Entity *a);
bool brawl_zelda_move(World *w, Entity *a);
void brawl_zelda_fixpos(World *w, Entity *a);
void brawl_zelda_stage(World *w, Entity *a);
bool brawl_zelda_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np);

// --- Sheik's articles (brawl_art_sheik.c; claims brawl.sheik.*) ---
bool brawl_sheik_code(u8 code);
void brawl_sheik_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_sheik_status(World *w, Entity *a, s32 status);
bool brawl_sheik_move(World *w, Entity *a);
void brawl_sheik_stage(World *w, Entity *a);
bool brawl_sheik_hit(World *w, Entity *a);
void brawl_sheik_chain_step(World *w, Entity *a);   // (brawl_ft_sheik.c: the Chain's rope, one tick, in the article's collide phase)
// --- Lucario's Aura Sphere (brawl_art_lucario.c; claims brawl.lucario.*) ---
bool brawl_lucario_code(u8 code);
void brawl_lucario_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
void brawl_lucario_status(World *w, Entity *a, s32 status);
void brawl_lucario_act(World *w, Entity *a);
bool brawl_lucario_move(World *w, Entity *a);
void brawl_lucario_shoot(World *w, Entity *owner, u32 index);   // 10 01 on article 0: the ball leaves his hands
Entity *brawl_lucario_ball(World *w, Entity *owner);   // the ball in his hands (not a shot one), NULL if none
void brawl_lucario_stage(World *w, Entity *a);   // the shot ball meeting a line (requirement 0x0C)
void brawl_lucario_recoil(World *w, Entity *owner, s32 level);   // brawl_ft_lucario.c: the kick-back of the shot (soModuleAccesser::set_recoil)

// --- Kirby's star (brawl_art_kirby.c; claims brawl.kirby.*) ---
bool brawl_kirby_code(u8 code);
void brawl_kirby_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
void brawl_kirby_act(World *w, Entity *a);
void brawl_kirby_status(World *w, Entity *a, s32 status);
bool brawl_kirby_move(World *w, Entity *a);
s32 brawl_kpik_variation(World *w, Entity *owner);
void brawl_kpik_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
void brawl_kpik_shoot(World *w, Entity *owner, u32 index);
void brawl_kpik_status(World *w, Entity *a, s32 status);
bool brawl_kpik_move(World *w, Entity *a);
void brawl_kpik_stage(World *w, Entity *a);
// --- Wario's bike (brawl_art_wario.c; claims brawl.wario.bike.*) ---
void brawl_wbike_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
// execStatus (before the motion's update), the energy step, the map correction (before the scripts) and execFixPos (after them)
void brawl_wbike_act(World *w, Entity *a);
bool brawl_wbike_move(World *w, Entity *a);
void brawl_wbike_stage(World *w, Entity *a);
void brawl_wbike_fixpos(World *w, Entity *a);
void brawl_wbike_status(World *w, Entity *a, s32 status);
bool brawl_wbike_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v);
// An event the rider sends his bike (Link.sendEventParents(6, event)): 1109 from the Start's exit, with his speed
void brawl_wbike_event(World *w, Entity *a, s32 event, f32 v0, f32 v1);
// Wario's dropped bike (the bike article gone on as the item, kind 1092): state 4 at rest, 2 in his mouth
enum { BRAWL_WITEM_KIND = 1092, BRAWL_WITEM_REST = 4, BRAWL_WITEM_EATEN = 2 };
Entity *brawl_wbike_item(World *w, const Entity *owner);
// the dropped bike as a heavy item any fighter takes up and throws (brawl_art_wario.c; claims brawl.item.heavy, brawl.item.param-block)
bool brawl_wbike_pickable(const Entity *a);
void brawl_wbike_take(World *w, Entity *e, Entity *a);
bool brawl_wbike_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
void brawl_wbike_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed);
void brawl_wbike_resolve(World *w, Entity *a);
f32 brawl_wbike_item_damage(const BrawlArtExt *x);
bool brawl_wbike_hurt(const World *w, const Entity *a, Vec3 *c, f32 *r);   // the lying bike item's hit area (a sphere), while a fighter's hitbox can hit it
void brawl_wbike_hit(World *w, Entity *a, f32 damage, s32 hitlag);        // a hit it takes: its damage off its life, its hitlag, the break
void brawl_wbike_item_eaten(World *w, Entity *a, bool done, Vec3 mouth);
bool brawl_wbike_item_row(const Entity *a, s32 *state);

// --- the light items on the turnip's machine (brawl_art_items.c; claims brawl.item.light.*) ---
typedef struct BrawlLightItem {
    s32 itkind, wn_kind;    // the game's item kind and the probe's (1000 + itKind)
    s32 wait_kind;          // the holder's wait animation kind (ItemManage.haveItem's: 5 the light items' ItemWait, 0 a swing item's plain Wait)
    f32 step, loop;         // its animation: frames a tick (held, and thrown unless fly_step is set), and its length
    f32 fly_step;           // 0, or the frames a tick it steps in the air
    f32 gravity, friction, terminal, radius;   // thrown: the fall, the x friction, the fall limit, the floor test's centre height
    f32 sx, sy;             // the item's throw scale on the fighter's throw table row (speed, angle): x gets s squared, y s (turnip s 0.7, Saturn 0.82, Bob-omb and sword 1; claim brawl.item.throw-scale)
    f32 drop_vy;            // a down throw: 0 places it on the floor (it ends), else it leaves upward at this speed
    f32 dmg_base, dmg_k;    // the hit's damage: base + k v - 0.4 (v: its speed), the hitbox's power being base
    f32 bounce_k, bounce_c; // after its hit: -k vx, k vy + c
    f32 floor_k;            // a floor after its hit bounces it once at this fraction; 0: the floor ends it (an item that has not hit always ends)
    f32 shield_dmg;
    s32 hand_sub;           // the hand's holding animation: the fighter's subaction 6 PickUp .. 9 Smash (ItemHandGrip 8), 0 none
    u32 trait;              // ItemManage.getHaveItemInfo's trait word: 8 the light throw by A, 4 a swing item (the sword)
} BrawlLightItem;
#define BRAWL_LIGHT_ITEMS 4
extern const BrawlLightItem kBrawlLightItems[BRAWL_LIGHT_ITEMS];
s32 brawl_light_item_index(s32 wn_kind);
// Every item's throw spin (claim brawl.item.throw-spin): the rotation energy -(f[3], f[4], f[5]) of its ItmParam record (x and z the other way when it goes left),
// added to its posture's turn each frame and braked 0.02 a frame. ang / spd: degrees about x, y, z and the turn a frame
void brawl_item_spin_throw(const World *w, s32 itkind, f32 vx, f32 spd[3]);
void brawl_item_spin_step(f32 ang[3], f32 spd[3]);
// Its model's scale (ItmParam f[40], claim brawl.item.model-scale) and the posture turn a turnip-machine item is drawn with (render)
f32 brawl_light_item_scale(const World *w, const BrawlArtExt *x);
bool brawl_light_item_turn(const Entity *a, f32 out[3]);
// The life of a lying item (brawl_art_items.c): its count down, the vanish at 0 (true when it went), the blink of its last 180 frames (render)
bool brawl_item_life_tick(World *w, Entity *a, s32 *life);
bool brawl_item_blink_hidden(const World *w, s32 itkind, s32 life);
f32 brawl_sonic_spring_turn(const Entity *a);   // Sonic's spring: its RotN's turn about z (degrees; brawl_art_sonic.c)

// --- Peach's weapons (brawl_art_peach.c; claims brawl.peach.*) ---
bool brawl_peach_code(u8 code);
bool brawl_peach_hold_root(const World *w, const Entity *a, Mat43 *root);
void brawl_peach_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
bool brawl_peach_move(World *w, Entity *a);
bool brawl_peach_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
s32 brawl_peach_hand_sub(const World *w, const Entity *e);
void brawl_peach_item_action(World *w, Entity *e, s32 action);
void brawl_peach_throw_item(World *w, Entity *owner, f32 ox, f32 oy, bool placed);
void brawl_peach_lw_init(World *w, Entity *e);
void brawl_peach_stage(World *w, Entity *a);
void brawl_peach_resolve(World *w, Entity *a);
bool brawl_peach_hits_owner(const BrawlArtExt *x);
bool brawl_peach_is_bomb(const BrawlArtExt *x);   // a pulled Bob-omb (itKind 6), not a vegetable or another light item
s32 brawl_peach_item_hitlag(const BrawlArtExt *x);
// An item the fighter holds (Link's Remote Bomb, Peach's turnip): its kind, its wait animation and its trait word (ItemManage.haveItem's answers)
bool brawl_item_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
// PSA 1F 0E / 1F 01 Throw Item
void brawl_item_throw(World *w, Entity *owner, f32 ox, f32 oy, bool placed);
// The held item let go with no speed of its own (a Half n Half swap putting him to sleep: brawl_split.c, research/crossgame.md §18.16): its
// ground down throw's drop at his feet where the item has one, else its throw with no throw motion (no throw row: no speed; its throw sound)
void brawl_item_release(World *w, Entity *owner);
void brawl_peach_drop_item(World *w, Entity *owner);
s32 brawl_item_pickable_size(World *w, const Entity *e);
// 1F 00 Pickup Item: the nearest item in the fighter's item-get area is his (a lying banana, or a thrown one, turnip or banana still in the air; claims
// brawl.item.pickup, brawl.item.catch)
bool brawl_item_pickup(World *w, Entity *e);
u32 brawl_item_pickable_trait(World *w, const Entity *e);
// Whether an item at `p` is in the item-get area of fighter `e` (dx: its distance in front of him)
bool brawl_item_reach(const Entity *e, Vec3 p, f32 *dx);
// The node a holder's item rides: its RHaveN in the joint table of `nb` bones, -1 if none
s32 brawl_have_node(const World *w, const Entity *holder, u32 nb);
bool brawl_banana_catchable(const Entity *a);
// The item kind (itKind) of an item lying on the floor, -1 when it is not one (the item jostle, brawl_jostle.c; brawl_article.c brawl_item_lying_kind asks them all)
s32 brawl_banana_lying_kind(const Entity *a);
s32 brawl_turnip_lying_kind(const World *w, const Entity *a);
s32 brawl_zarmor_lying_kind(const Entity *a);
s32 brawl_food_lying_kind(const Entity *a);
s32 brawl_item_lying_kind(const World *w, const Entity *a);
// A lying item's push along its floor and its fall off the floor's edge (brawl_art_items.c; claim brawl.item.lying-fall): each item's rest height over its floor and
// the start of its fall
void brawl_item_lying_push(World *w, Entity *a, f32 dx);
f32 brawl_item_floor_y(const World *w, s32 line, Vec2 at, f32 x);
f32 brawl_banana_rest(void);
void brawl_banana_fall(World *w, Entity *a);
f32 brawl_zarmor_rest(const World *w);
void brawl_zarmor_fall(World *w, Entity *a);
f32 brawl_food_rest(const World *w);
void brawl_food_fall(World *w, Entity *a);
f32 brawl_turnip_rest(const World *w, const Entity *a);
void brawl_turnip_fall(World *w, Entity *a);
bool brawl_banana_take(World *w, Entity *e, Entity *a);
bool brawl_turnip_catchable(const Entity *a);
bool brawl_bomb_catchable(const Entity *a);
void brawl_bomb_take(World *w, Entity *e, Entity *a);
void brawl_turnip_take(World *w, Entity *e, Entity *a);
bool brawl_banana_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
void brawl_banana_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed);
void brawl_peach_late(World *w, Entity *a);

// --- Diddy Kong's weapons (brawl_art_diddy.c; claims brawl.diddy.*) ---
bool brawl_diddy_code(u8 code);
bool brawl_diddy_item(u8 code);   // the peanut and the banana: items (an id from the item count, no struct)
void brawl_diddy_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
bool brawl_diddy_move(World *w, Entity *a);
void brawl_diddy_stage(World *w, Entity *a);
void brawl_diddy_resolve(World *w, Entity *a);
void brawl_diddy_peanut_countered(World *w, Entity *a);
// SpecialN's shot: a peanut at `pos` with the speed `vel`
Entity *brawl_diddy_peanut_make(World *w, Entity *owner, Vec3 pos, Vec2 vel);
bool brawl_diddy_banana_make(World *w, Entity *owner);
void brawl_diddy_banana_drop(World *w, Entity *owner);
void brawl_diddy_banana_throw(World *w, Entity *owner, Vec2 vec);
s32 brawl_diddy_banana_count(const World *w);
f32 brawl_diddy_banana_damage(const BrawlArtExt *x);
void brawl_diddy_late(World *w, Entity *a);
// --- Mr. Game & Watch's articles (brawl_art_gnw.c; claims brawl.gnw.*) ---
// --- Sonic's spring (brawl_art_sonic.c; claims brawl.sonic.spring.*) ---
bool brawl_sonic_code(u8 code);
void brawl_sonic_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_sonic_owner_status(World *w, Entity *owner, Entity *a, s32 status);
void brawl_sonic_status(World *w, Entity *a, s32 status);
bool brawl_sonic_move(World *w, Entity *a);
void brawl_sonic_stage(World *w, Entity *a);
bool brawl_sonic_requirement(World *w, Entity *a, u32 req, bool *v);
void brawl_sonic_spring_step(World *w, Entity *a);

bool brawl_gnw_code(u8 code);
void brawl_gnw_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_gnw_status(World *w, Entity *a, s32 status);
bool brawl_gnw_move(World *w, Entity *a);
void brawl_gnw_stage(World *w, Entity *a);
void brawl_gnw_hit(World *w, Entity *a);
// Mr. Game & Watch's Oil Panic ate a projectile of that much damage (brawl_ft_gamewatch.c)
void brawl_gnw_absorbed(World *w, Entity *vic, f32 damage, Vec3 at);

// --- the Pokemon Trainer's Pokemon (brawl_art_poke.c; claims brawl.ivysaur.*) ---
bool brawl_pkart_code(u8 code);
void brawl_pkart_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
void brawl_pkart_act(World *w, Entity *a);
bool brawl_pkart_move(World *w, Entity *a);
void brawl_pkart_touch(World *w, Entity *a);   // 0C 06 on the Razor Leaf: it met the stage
void brawl_pkart_stage(World *w, Entity *a);
Entity *brawl_pkball_make(World *w, Entity *owner, s32 port, s32 type, Vec3 pos, s32 limbo);   // the Trainer's ball: type 0 the start's, 1 a Pokemon Change's (limbo: its blank), 2 a KO's
// The Pokemon Trainer himself (claim brawl.pokemon.trainer-body): made once for a player with his Pokemon, stepped at the article's act, told what the Pokemon do
enum { BRAWL_TE_CHANGE, BRAWL_TE_KO, BRAWL_TE_SPECIAL, BRAWL_TE_APPEAL };
Entity *brawl_trainer_ensure(World *w, s32 port);
Entity *brawl_trainer_find(World *w, s32 port);
void brawl_trainer_step(World *w, Entity *a);
void brawl_trainer_event(World *w, s32 port, s32 ev, s32 arg, const Entity *pk, const Vec2 *at);   // (at: a KO's restart point)
void brawl_pkball_step(World *w, Entity *a);
void brawl_pkball_collide(World *w, Entity *a);
void brawl_pkart_lbreath_start(World *w, Entity *owner, Entity *a);   // Charizard's Flamethrower flame (brawl_art_poke.c)
void brawl_pkart_status(World *w, Entity *a, s32 status);   // a Pokemon article's status was changed (the Rock's Crushed init)
void brawl_pkart_rock_shoot(World *w, Entity *owner, Entity *rock);   // Charizard's Rock Smash cut by a hit once the rock is taken: it is let go (status 3)
bool brawl_pkart_event(World *w, Entity *a, u32 code, u32 np, const u32 *pr);   // a Pokemon article's script event of the article module
void brawl_art_stage_ball(World *w, Entity *a, f32 depth);   // a circle under the article meeting a floor (x->stage, the touch normal)
// --- R.O.B.'s weapons (brawl_art_rob.c; claims brawl.rob.*) ---
bool brawl_rob_code(u8 code);
void brawl_rob_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
bool brawl_rob_move(World *w, Entity *a);
void brawl_rob_stage(World *w, Entity *a);
void brawl_rob_bounce(World *w, Entity *a);   // 0C 06 (wnRobotBeam::notifyEventAnimCmd): it touched a surface
s32 brawl_rob_gyro_count(World *w, const Entity *owner);   // the Gyros of the fighter out (itManager::getItemNum(87), here the fighter's own)
void brawl_rob_gyro_make(World *w, Entity *owner);          // SpecialLw's release (m120 0x81092BFC): the thrown Gyro
void brawl_rob_gyro_resolve(World *w, Entity *a);   // after its hits: the Gyro bounces off its victim
bool brawl_gyro_catchable(const Entity *a);
bool brawl_gyro_reach(const Entity *e, Vec3 p, f32 *dx_out);
void brawl_gyro_take(World *w, Entity *e, Entity *a);
bool brawl_gyro_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
void brawl_gyro_late(World *w, Entity *a);
void brawl_gyro_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed);
// --- The Ice Climbers' articles (brawl_art_popo.c; claims brawl.popo.*) ---
bool brawl_popo_code(u8 code);
void brawl_popo_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_popo_shoot(World *w, Entity *owner, u32 index);
void brawl_popo_kinetic(World *w, Entity *a, s32 type);
void brawl_popo_act(World *w, Entity *a);
bool brawl_popo_move(World *w, Entity *a);
void brawl_popo_stage(World *w, Entity *a);
void brawl_popo_status(World *w, Entity *a, s32 status);
void brawl_popo_hit(World *w, Entity *a, u32 outcome);

// --- Zero Suit Samus's Power Suit pieces as items (itKind 90; brawl_art_zarmor.c, claims brawl.zss.armor, brawl.zss.armor-item) ---
bool brawl_zarmor_is_item(const BrawlArtExt *x);
void brawl_zarmor_release(World *w, Entity *a);
void brawl_zarmor_number(World *w, const Entity *owner);
void brawl_zarmor_move(World *w, Entity *a);
bool brawl_zarmor_pickable(const Entity *a);
bool brawl_zarmor_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
void brawl_zarmor_take(World *w, Entity *e, Entity *a);
void brawl_zarmor_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed);
f32 brawl_zarmor_hit_add(const BrawlArtExt *x);
void brawl_zarmor_resolve(World *w, Entity *a);
void brawl_zarmor_late(World *w, Entity *a);
s32 brawl_zarmor_hang_bone(const World *w, const Entity *a);
bool brawl_zarmor_turn(const Entity *a, f32 out[3]);
bool brawl_zarmor_blink_hidden(const World *w, const BrawlArtExt *x);   // the blink of its last 180 frames (render)

// --- food (itKind 64; brawl_art_food.c, claims brawl.item.food*) ---
void brawl_food_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
bool brawl_food_move(World *w, Entity *a);
void brawl_food_stage(World *w, Entity *a);
void brawl_food_late(World *w, Entity *a);
bool brawl_food_pickable(const Entity *a);
void brawl_food_take(World *w, Entity *e, Entity *a);
bool brawl_food_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait);
