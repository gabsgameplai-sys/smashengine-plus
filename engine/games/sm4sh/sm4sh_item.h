// sm4sh_item.h — Smash 4's item module (PB-W-S4-ITEMS): the match's items, from the item switch's spawner to the
// fighters' pickup, carry, throws, drop, catch, and each item family's own life (claims sm4sh.item.*).
//
// An item is a weapon entity (SM_KIND_ARTICLE with Sm4shWeaponExt, sm4sh_weapon.h) whose Sm4shWeaponExt.mitem is set: it has no
// MSC and no owner's weapon table; its definition is the match's item table (Sm4shItemDef, built by the loader from the game's
// data into the stage's data arena, MatchAssets.game_words[SM_GAME_SM4SH][SM4SH_WORD_ITEMS]). Its life is the game's native
// code, so every rule below was read off the Cemu probe's item records (the item pool: state, motion, frame, place) and fitted;
// the numbers the game keeps in its files are cited where they were found (item_common_param.bin, animcmd/item/<name>/).
//
// The item's states are the probe's (the game's item status kinds): 1 born (its first tick), 3 fall, 4 wait (on the floor),
// 2 have (in a hand), 5 throw (thrown, flying), 6 lost (its last tick). A container's break, a bomb's blast and the like are
// their own states past these (S4IT_ST_*).
//
// The fighter's side is the fighter's own MSC (the common item statuses 0x8A ItemLightPickup .. 0x8E ItemThrowHeavy, the swing
// statuses 0x92 .. 0x97 and a gun's fire 0x98 .. 0xA2, run from every fighter's file: sm4sh_msc_own), its motions' item commands (Pickup_Item, Consume_Item,
// THROW_ITEM_OFFSET, the swing's hitboxes on joint 512, the held item's) and the item natives (sys 0x3E) answered here.
#pragma once
#include "sm4sh_weapon.h"

struct Sm4shFs;

#define SM4SH_WORD_ITEMS 1          // game_words[SM_GAME_SM4SH][]: the item table's DataAddr (0 none)
#define S4IT_TABLE_MAGIC 0x53344954u   // "S4IT"
#define S4IT_DEFS 24   // (16 before Pac-Man's eight Bonus Fruit, R8-S4-PACFRUIT)
#define S4IT_MOTIONS 56   // (Mechakoopa's 54: its walk is motion 51)
#define S4IT_GEN 16

// The probe's item states (claim sm4sh.item.states)
enum { S4IT_ST_BORN = 1, S4IT_ST_HAVE = 2, S4IT_ST_FALL = 3, S4IT_ST_WAIT = 4, S4IT_ST_THROW = 5, S4IT_ST_LOST = 6, S4IT_ST_BLAST = 7,
       S4IT_ST_ROLL = 9, S4IT_ST_BOMB_FALL = 10, S4IT_ST_BOMB_STAND = 11 };   // (7 a bomb's blast; 9 a thrown heavy item's roll; 10 / 11 the
                                                                              // Bob-omb's fall and stand before it walks)

// The families (what the game's code does with it; the fighter's MSC asks through sys 0x3E 5 (trait))
enum {
    S4IT_PLAIN = 0,       // carried and thrown only (its throw's box hits)
    S4IT_SWING = 1,       // battering: the attack swings it (the swing statuses 0x92 .. 0x97), the grab button throws it
    S4IT_EAT = 2,         // food: the pickup eats it (ItemLightEat, Consume_Item), healing `heal`
    S4IT_CAPSULE = 3,     // a container a throw breaks (its contents: a draw from the spawn table)
    S4IT_BOMB = 4,        // thrown, it explodes on what it meets (its blast script)
    S4IT_SHOOT = 5,       // a gun: the attack fires it (ItemShoot 0x98: its partial motion's Fire_Weapon makes a shot), the grab button throws it
    S4IT_SHOT = 6,        // a gun's shot (the Ray Gun's raygunshot): made by the fire only, flies straight and goes on a hit
    S4IT_PEEL = 7,        // Diddy Kong's Banana Peel: made by his down special only; lying, its box slips who runs onto it (sm4sh_item_peel_*)
};

// sys 0x3E 5 (trait) bits the MSC asks about: 2 a shooting item, 4 a swinging one, 8 one an attack throws (the light items)
enum { S4IT_TRAIT_SHOOT = 2, S4IT_TRAIT_SWING = 4, S4IT_TRAIT_THROW = 8 };

typedef struct Sm4shItemDef {
    s32 kind;                     // the game's item kind (the probe's; its name in the kind table, ADDRESSES.md "Items")
    char name[24];                // its folder under animcmd/item and item/ (24: pacmanstrawberry)
    u8 family;                    // S4IT_*
    u8 heavy;                     // carried in both hands (ItemHeavyPickup; not modelled: none of the loaded kinds)
    u8 nmotions;
    u8 bounce_once;               // its first touch of the floor bounces (the balls'): bounce_k of the speed it came down at
    s16 swing_id;                 // its switch number (param/ui/ui_item_switch_db.bin)
    s16 gen_weight;               // its weight in the spawn draw (item_gen_param.bin group 10)
    f32 grav, fall_max;           // its fall: speed y -= grav a tick, to -fall_max (item_common_param.bin, the row fitted)
    f32 ground_dy;                // its place above the floor it stands on
    f32 wait_dy;                  // and once it lies there (its landing animation's last place)
    f32 hold[3];                  // its place in its holder's hand joint's frame
    f32 bounce_k, bounce_min;     // the bounce's share of the speed and the least speed that bounces
    f32 box[4];                   // its pickup box about its place: left, right, bottom, top
    f32 heal;                     // food: the damage it takes off
    f32 throw_mul;                // its throws' speed times this (1: the light items' table)
    f32 throw_mul_y;              // and their y speed times this
    f32 dmg_k;                    // a thrown box's damage per unit of speed over its script's (item_box_damage: 3, the Banana Peel's its own)
    f32 brake;                    // a thrown one's x speed falls by this a tick (the sword's 0.0001, the Smart Bomb's 0.0025)
    s32 life;                     // ticks on the floor before it goes (item_game_param.bin [0]: 1400)
    s8 m_born, m_fall, m_wait, m_have, m_throw, m_lost;
    s8 face;                      // its facing as it is born (1; the food 0, item_food_fox 1011; the Heart Container -1, item_heart_fox 1011)
    u8 hold_arm;                  // its hold offset is in the holder's forearm's frame (RHaveN's grandparent, RArmJ), not the hand's
    f32 born_vy;                  // its fall's first speed (the Heart Container rises 1.5: item_heart_fox 1012)
    // Pac-Man's Bonus Fruit (kinds 129 .. 136, sm4sh_item.c "Bonus Fruit"): its flight's row (fighter_param_vl_pacman group 17 + 4 k, entry 0)
    // and its box's row (group 18 + 4 k, entry 0: the Special_Hitbox command's arguments to the facing at 34, damage at 3), as the game's files hold them; fruit 0 not one
    u8 fruit;                     // 1 + its index (cherry 0 .. key 7)
    f32 fr[13];
    f32 fa[35];
    u32 motion_hash[S4IT_MOTIONS];
    ScriptId game[S4IT_MOTIONS];  // each motion's game script (0 none)
    ScriptId sound[S4IT_MOTIONS];
    ScriptId blast;               // the named game script of its blast (a bomb's, a capsule's break: 0x44E33BA2), 0 none
    ScriptId trap;                // the named game script it lies in (the Banana Peel's 0x7A5154BF: its slipping boxes), 0 none
} Sm4shItemDef;

typedef struct Sm4shItemTable {
    u32 magic;
    u32 ndefs;
    // the spawner (claims sm4sh.item.spawn-*): its place (x drawn in [x0, x1] at height y), the frames between spawns by frequency
    f32 spawn_x0, spawn_x1, spawn_y;
    u32 _pad;
    Sm4shItemDef def[S4IT_DEFS];
} Sm4shItemTable;

// --- loader (sm4sh_item.c; match setup only) ---
// The item table of the match on this stage: every modelled kind's definition (its motions, scripts, numbers) and the spawn
// place from the stage's floors. Appended to `arena` (initialised here when `*have` is false); its address goes to *word.
bool sm4sh_items_build(MatchAssets *a, struct Sm4shFs *fs, const Stage *st, DataArena *arena, bool *have, u32 *word);

// The folder under item/ that holds the model of item folder `name` ("common", "melee"): the frontend's item draw (item/<cat>/<name>/model/body)
const char *sm4sh_item_model_cat(const char *name);

// --- the sim ---
const Sm4shItemTable *sm4sh_item_table(const World *w);
const Sm4shItemDef *sm4sh_item_def(const World *w, const Entity *e);
static inline bool sm4sh_is_item(const Entity *e) { return sm4sh_is_weapon(e) && sm4sh_cwext(e)->mitem; }
// The match's spawner (the item switch: World.rules.items), once a tick from the stage step; the oracle point item.spawn takes the
// traced spawns instead of the draws (sm4shsim).
void sm4sh_item_spawner(World *w);
// The oracle point item.spawn on entity 0: the item the trace shows born on this tick (kind -1: none)
typedef struct { s32 kind; f32 x, y; } ItemSpawnFeed;
Entity *sm4sh_item_spawn(World *w, s32 kind, Vec2 pos);
// Villager's felled tree's wood (kind 126): born thrown at pos with that speed (sm4sh_art_dhj.c tree_fall)
Entity *sm4sh_item_wood(World *w, Vec2 pos, f32 vx, f32 vy);
// Pac-Man's Bonus Fruit (claims sm4sh.pacman.fruit-*): his hold's natives (pacman.mscsb, sys 0x21): 0x3EB makes the fruit of his charge in his
// hand, 0x3E8 (each step of the charge) changes it to the next kind, 0x3EA throws it, 0x3E9 (the cancel) puts it away. true when it was his
bool sm4sh_item_fruit_native(World *w, Entity *owner, u32 selector);
// Bowser Jr.'s Mechakoopa (his down special's GENERATE_ARTICLE(8): an item, kind 141; claims sm4sh.koopajr.mechakoopa-*): true when it was his
bool sm4sh_item_mecha_generate(World *w, Entity *owner, s32 article);
// Diddy Kong's down special (SpecialLw 0x155, claims sm4sh.diddy.banana-*): every tick of the status, his peel made into his hand at its frame 3
// and thrown at frame 19 (the game's code); sm4sh_item_peel_out: one of his is in the match (the status's flag 0x21000012 off: the miss motions)
void sm4sh_item_peel_tick(World *w, Entity *f);
// A fighter's weapon that becomes a match item of `kind` where it is, lying (R.O.B.'s Gyro: sm4sh_art_gyro.c), made by `creator`; false when the
const Sm4shItemDef *sm4sh_item_def_kind(const World *w, s32 kind);   // the match's item of that kind (NULL: none)
// table has no such kind. sm4sh_item_made_by: e is such an item of creator's. sm4sh_item_trace_state: its state as the probe numbers it.
bool sm4sh_item_adopt(World *w, Entity *e, s32 kind, const Entity *creator);
bool sm4sh_item_made_by(World *w, const Entity *e, s32 kind, const Entity *creator);
s32 sm4sh_item_trace_state(const World *w, const Entity *e);
bool sm4sh_item_peel_out(World *w, const Entity *f);
// The item's phases (from the weapon's: sm4sh_weapon.c routes an item here)
void sm4sh_item_act(World *w, Entity *e);
void sm4sh_item_move(World *w, Entity *e);
void sm4sh_item_collide(World *w, Entity *e);
void sm4sh_item_resolve(World *w, Entity *e);
void sm4sh_item_late(World *w, Entity *e);
bool sm4sh_item_script(World *w, Entity *e, u32 op, u32 opcode, const u32 *a, u32 n);

// --- the fighter's side ---
// The common item code's effects and sounds as a fighter takes or lets go of an item (claim sm4sh.item.common-fx): the pick-up / catch, a throw
// (by the thrower's motion), the air's Z-drop. Presentation events only; the match items' pick-up and throws ask them here, a fighter's own item (Link's bomb, Peach's
// turnip) from its article's code
enum { S4IT_FX_PICK = 0, S4IT_FX_THROW = 1, S4IT_FX_ZDROP = 2 };   // (a throw's by the thrower's motion)
void sm4sh_item_hand_fx(World *w, Entity *f, s32 what);
bool sm4sh_item_smash_throw(s32 motion);
void sm4sh_item_land_se(World *w, Entity *e, s32 kind, f32 vx, f32 vy);   // an item of `kind` touches the floor at that speed: its landing sound, a hard touch's effect (claim sm4sh.item.land-se)
void sm4sh_item_lost_poof(World *w, Entity *e);   // the common lost poof from e (claim sm4sh.fx.item-lost-poof)
void sm4sh_item_motion_se(World *w, Entity *e, s32 kind, u32 motion_hash);   // the frame-0 sounds of that item motion's sound script, from e   // an item of `kind` touches the floor: its landing sound (claim sm4sh.item.land-se)   // a smash throw's motion (ItemLightThrowF4 .. Lw4, the air's, the heavy F4 / B4)
Entity *sm4sh_item_of(World *w, const Entity *holder);             // the match item in its hand, NULL none
u32 sm4sh_item_traits(const World *w, const Entity *holder);       // S4IT_TRAIT_* of the held item (0 none)
// Its holder's Wait is the plain Wait1, not WaitItem: a battering item, a gun (item_bat_fox 1157, item_raygun_fox 1157), the Banana Peel (Fox
// holding it: Wait's motion 0, sp_diddy_lw_pick 482 .. 507; claim sm4sh.diddy.banana-pickup)
bool sm4sh_item_wait_plain(const World *w, const Entity *holder);
s32 sm4sh_item_pickable(World *w, const Entity *f);                // light items in its pickup box
s32 sm4sh_item_pickable_heavy(World *w, const Entity *f);         // heavy items in its pickup box (ItemHeavyPickup 0x8B)
bool sm4sh_item_pickable_eat(World *w, const Entity *f);           // the nearest pickable one is food
bool sm4sh_item_pickup(World *w, Entity *f);                       // ACMD Pickup_Item / Pickup_Item2: the nearest one into the hand
bool sm4sh_item_generate(World *w, Entity *f, s32 kind);              // ACMD Generate_Item(kind): a new item into the hand (Peach's rare pulls)
void sm4sh_item_consume(World *w, Entity *f);                      // ACMD Consume_Item: the food in the hand eaten
bool sm4sh_item_throw(World *w, Entity *f, f32 dx, f32 dy);        // THROW_ITEM_OFFSET from the holder's place
void sm4sh_item_action(World *w, Entity *f, s32 action);         // ITEM_ACTION(n) of a swing: the held item's motion starts again
void sm4sh_item_zdrop(World *w, Entity *f);                         // the grab button in the air: the item let go, no speed (thrown state)
u32 sm4sh_item_cmd(const World *w, const Entity *f);               // the item command word an attack with it makes (sm4sh_artl_item_cmd)
// A gun's fire (ItemShoot 0x98, claims sm4sh.item.shoot*): the partial motion on the upper body (MotionModule 0x17 part 1, the status's MSC) runs
// on its own clock and script thread (SM4SH_PART_THREAD); its game script's Fire_Weapon makes the shot.
#define SM4SH_PART_THREAD 4       // Entity.scripts[4]: the partial motion's game script
#define SM4SH_PART_SND_THREAD 5   // Entity.scripts[5]: its sound script (cosmetic: Villager's watering can's Special_L02, claim sm4sh.murabito.water-partial)
bool sm4sh_part_sys(World *w, Entity *f, u32 id, const u32 *a, u32 n, u32 *ret);   // the partial layer's natives (MotionModule part 1)
void sm4sh_item_part_step(World *w, Entity *f);                    // once a tick with the fighter's motion: the partial motion's frame and script
void sm4sh_item_fire(World *w, Entity *f);                          // ACMD Fire_Weapon: the held gun fires (a shot, one less in it)
// sys 0x3E (ItemModule) and the swing rate (sys 0x40 1): true when answered
bool sm4sh_item_sys(World *w, Entity *f, u32 id, const u32 *a, u32 n, u32 *ret);
// The joint the swing's boxes on joint 512 ride (the holder's RHaveN, standard joint 25), -1 none
s16 sm4sh_item_hand_bone(const World *w, const Entity *f);
