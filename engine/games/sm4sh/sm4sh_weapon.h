// sm4sh_weapon.h — Smash 4's weapons (the game's articles: projectiles and the like) on the core's
// projectile interface (engine/core/sm_article.h, ARCHITECTURE §2.1 "Projectile interface").
//
// A weapon is an SM_KIND_ARTICLE entity (Entity.art: kind = the game's weapon kind, id = the trace's
// spawn number) whose status logic is its own MSC file run by the interpreter (sm4sh_msc.h), with its
// ACMD game scripts for hitboxes; its natives here: the flight, the life timer's start, where it is
// generated, the stage touch, removal, and the interactions (hits, reflects). What the probe shows of a
// weapon is in probes/cemu ADDRESSES.md "Weapons"; the claims are sm4sh.weapon.*.
//
// The per-fighter table of weapon kinds is Sm4shChar.weapons (loaded with the fighter: the article's
// folder under fighter/<name>/script/{msc,animcmd/weapon}); GENERATE_ARTICLE(n) in an ACMD script makes
// article n. A kind with no MSC of its own (Fox's blaster gun, which only follows his hand) isn't
// simulated: generating it only takes a spawn number, as the game's object does (the probe numbers it).
#pragma once
#include "sm4sh_msc.h"

#define SM4SH_WEAPON_DEFS 16
#define S4_WEAPON_MAGIC 0x57
// The buster arm's stand-in (Mega Man's kind 124, sm4sh_match.c kSimpleWeapons): a number none of his scripts generates (his GENERATE_ARTICLE*
// use 0, 1, 3, 4, 5, 8, 9 and 15; 3 is the Leaf Shield), since the native that makes the arm is not found (claim sm4sh.rockman.buster-arm).
#define S4_ROCKMAN_ARM_ARTICLE 21

typedef struct Sm4shWeaponDef {
    char name[24];                // its folder ("blaster_bullet")
    s32 kind;                     // the game's weapon kind (the probe's item kind: Fox's blaster 0x1A, bullet 0x1B)
    s32 article;                  // the owner's article index (GENERATE_ARTICLE's argument)
    Sm4shMscFile *msc;            // NULL: not simulated (presentation only)
    u8 *msc_bytes;                // its .mscsb (streamed with the assets; the file is rebuilt from it)
    u32 msc_size;
    u32 nmotions;
    u32 *motion_hash;             // its motion.mtable
    ScriptId *game;               // each motion's ACMD game script (0 = none)
    ScriptId *sound;              // each motion's ACMD sound script (script/animcmd/weapon/<name>/sound.bin; 0 = none; claim sm4sh.weapon.sound-thread)
    // natives read from the owner's fighter_param_vl (claims sm4sh.weapon.*): per custom variant row
    f32 speed;                    // flight speed (Fox's bullet: group 12 column 4)
    s32 life;                     // life frames: instance int 3, and 4 counting down (group 19 column 0)
    f32 spawn_x, spawn_y;         // where it is generated from the owner (fitted to the probe)
    f32 hold_x, hold_y;           // where a held shot (hold) stands while it is held, if not at the spawn point (0 = the spawn point)
    f32 reflect_life_mul;         // (unused so far)
    u8 prop;                      // 2: an entrance weapon (sm4sh_match.c kEntryArticles; sm4sh_weapon_entry); a presentation-only article of sm4sh_match.c kPropArticles: counted for is_exist, no weapon id taken (the game numbers the mantle-held laser 3, sp_mario_s_laser)
    u8 fly;                       // a simple weapon (no MSC): the motion whose scripts its motion 0 plays (the one with the hitbox; 0 none)
    u8 resident;                  // a companion that lives the whole match (Duck Hunt's duck, kind 268): made by sm4sh_duck_ensure, no MSC, no flight
    // a thrown ball that falls and bounces (Mario's Fireball, Dr. Mario's Megavitamin; sm4sh_weapon.c, claim sm4sh.mario.fireball-flight): the owner's weapon
    // group (vl group 17 row 0): gravity, launch angle in degrees (speed is `speed`), the bounce's vertical speed, where it starts on the ground and in the air
    u8 ballistic;
    // a gliding shot (the Mii Swordfighter's Gale Strike tornado, claim sm4sh.mii.gale-tornado): `speed` ahead, speeding up by glide_ax a tick to
    // glide_vmax, glide_vy down speeding by glide_ay a tick, until its ground point (floor_r under it) meets a floor; then it rides the floor
    u8 glide;
    f32 glide_ax, glide_vmax, glide_vy, glide_ay;
    f32 grav, angle, bounce, bounce_max, bounce_k, floor_r, damage_mul, air_spawn_x, air_spawn_y;   // (the bounce's speed: the fall speed x bounce_k, at least `bounce`, at most bounce_max)
    // An anchored limb (Corrin's dragon parts, sm4sh_match.c kLimbArticles; claim sm4sh.kamui.limb-articles): no MSC and no flight. It
    // stands at its owner's position, its motion is set by the owner (the ACMD's Set_Anchored_Article_Action / SET_FRAME_ARTICLE, the
    // MSC's ArticleModule 0x2715 / 0x2720), its game script holds the move's hitboxes, on joints of its own skeleton hung from the
    // owner's joint `attach` (joint 2000 + k is the article's model.jtb entry k - 1; joint 0 is the article's top, the owner's facing).
    u8 limb;                      // an anchored limb (sm4sh_match.c kLimbArticles); 2 a still one (it stands where made: S4_LIMB_STILL); 3 a joint rider
    s8 limb_hi, limb_lw;          // a joint rider's motion for its owner's up / down smash (-1: none)
    u8 limb_njtb;
    s16 limb_attach;              // the owner's skeleton index the article's root hangs from
    s16 limb_jtb[24];             // joint 2001 + k -> the article's skeleton index (the Phantom uses 2020)
    Skeleton limb_sk;             // the article's skeleton (owned arrays)
    ClipId *limb_clip;            // [nmotions] the animation of each motion (0: none, the rest pose)
    // A ported article (sm4sh_match.c kMscArticles; claim sm4sh.weapon.msc-articles): its own MSC on the article natives of
    // sm4sh_msc_sys_art.c and the kinetic types of sm4sh_weapon.c (art_move). Its parameters (WorkModule's 0x02 floats and 0x12 ints:
    // column k) are the owner's vl group `pgroup`, the custom row; its life is column 0.
    u8 art;                       // S4ART_* (which article: its kinetic types and contact)
    s16 pgroup;
    s16 hold_joint;               // the owner's skeleton index a held article (kinetic type 0) stands at, -1 the owner's position
    s16 shoot_status, hit_status; // the status ArticleModule's shoot (0x271A) and a hit after its stop put it in (-1: a hit removes it, -2: it
                                  // takes the stop and goes on)
    f32 hold_dx, hold_dy, hold_dz;   // its place in the hold joint's frame
    f32 shoot_dx, shoot_dy;       // where a shoot puts it from the owner (facing-signed x)
    f32 shoot_vx, shoot_vy;       // and its speed on that tick
    f32 ground_dy;                // its ground point above its position (a touching article's position is the floor minus this); a straight
                                  // shot's: below it (GroundModule 0x2722 with no mask reads its floor touch: Greninja's water)
    f32 side_r;                   // its wall points: this far either side of its position + side_dy
    f32 side_dy;
    u32 count_int;                // the owner's work int that counts it (reset when it goes; 0 none)
    s16 drop_status, drop_status2;   // a held one dropped when its owner is taken out of the move: the drop's status, then the thrown one
    f32 drop_dx, drop_dy, drop_vx;   // the drop's place by the owner, the thrown speed (fitted)
    f32 drop_dmg_mul;                // its attacks' multiplier once thrown
    s16 straight_col;                // >= 0: kinetic type 0 is a straight flight at this parameter column's speed (Mewtwo's bindball), made at
    f32 spawn_z;                     // the owner + (spawn_x, spawn_y, spawn_z) facing its way; < 0: held (kinetic type 0 the hold)
    s8 life_col;                     // its life's parameter column (instance ints 3 and 4 from its first tick: the Gordo's 0, the water's 1)
    f32 shot_speed, shot_angle;      // straight_col < 0, shot_speed > 0: a straight shot whose speed the game's code holds, at shot_angle
                                     // degrees above its facing (Dedede's star: 1.5 at 20)
    u32 mirror_flag;                 // the owner's status flag (0x21000000 | n) that sends the shot the other way, its place too (the second star)
    u32 back_float;                  // a straight_col shot that flies against a direction the owner holds in its work floats back_float (x) and
                                     // back_float + 1 (y), in world axes (Greninja's Hydro Pump: 0x1000006 / 7, the water flies against his travel)
    u8 stand;                        // not a shot nor held: made at the owner + (spawn_x facing-signed, spawn_y), facing the owner's way, and it
                                     // stays there until a kinetic type moves it (Zelda's Phantom)
    u32 shoot_float;                 // the owner's work float the shoot copies into the article's instance float 4 (the Phantom's charge: 0x1000006)
    u32 init_iflags;                 // the instance flags (bit n: 0x20000000 | n) it is made with (the Phantom's 6)
    // (an article with boxes on its own joints: limb_sk, limb_jtb, limb_clip as a limb's, posed from the article's own place and facing)
    s16 pcol;                        // > 0: its parameters start at this column of the vl group read flat (Villager's flowerpot shares group 16
                                     // with his other articles: its column k is value pcol + k), 0: the variant's row
    s16 first_status;                // the status a generate starts it in (Yoshi's egg: 2, held)
    char anim_prefix[12];            // the prefix of its animations' names the motion table's names lack (Rush Coil's "RushWait" is its motion "Wait")
    u8 pierce;                       // a hit neither stops nor ends it (the flowerpot flies on through Fox)
    char model[8];                   // the folder of its model when that is not `name` (a Pikmin of the colour folder "red" has the model "r")
    s16 aim_joint1;                  // > 0: the owner's skeleton index + 1 a shot made in a throw flies from and along (Fox's gun on RHaveN)
    char pack[8];                    // and of its animations' pack when that is not the model's (every colour's animations are in the "y" pack)
    // (last: the article tables of sm4sh_match.c fill the fields above in order)
    u8 hold;                         // a simple weapon held from its generate until its owner shoots it (a charged special's: sm4sh_match.c kHeldWeapons)
    s16 release_status;              // a held one is let go as its owner enters this status (0: only by a shoot)
    u8 nfaces;                       // an item's faces (Peach's turnip: animcmd/item/peachdaikon/param.bin, pairs of power and weight)
    f32 face_power[8];
    f32 face_weight[8];
    // a held simple weapon whose numbers grow with the charge (Pit's and Dark Pit's arrow, vl group 19 row 0; claim sm4sh.pit.arrow-charge): the
    // charge is 1 + the ticks its owner held charge_status; at the release its speed is speed + charge_speed x the charge, its boxes' damage
    // charge_power0 + charge_power x the charge, its life `life` + charge_life x the charge
    // While held its motion's frame counts on and it faces nowhere (the probe's facing 0); let go it is in status 1. Its boxes' offsets
    // run along its flight (z_forward: the arrow's box 1.5 behind its point, Special_Hitbox's z -1.5, sp_pit_n_charge 335)
    s32 charge_status;
    f32 charge_speed, charge_power0, charge_power, charge_life;
    u8 z_forward;
    // let go aimed up (its owner's status flag hi_flag down: Pit's 0x2100000E, up from SpecialNStart while he aims ahead (FireS), put down by
    // the aim's turn 0x158 for SpecialNHoldHi / FireHi; sp_pit_look's systrace) it flies straight up from
    // (hi_x facing-signed, hi_y) by its owner (sp_pit_look 476: 2.538 behind him and 20.472 up)
    u32 hi_flag;
    f32 hi_x, hi_y;
    // Mewtwo's Shadow Ball (the game's kind 358; claim sm4sh.mewtwo.shadowball): held in motion 0 (status 0) from SpecialNStart and motion 1
    // (status 1) through the hold, let go in motion 2 (status 2) with the charge sball_c (0 .. 1: its ticks over sball_full); its flight weaves
    // about its straight line (sm4sh_weapon.c sball_weave), sball_period ticks a turn
    // Mega Man's Charge Shot (the game's kind 107; claim sm4sh.rockman.charge-shot): made by his forward smash with its smash charge c (0 .. 1, the
    // owner's smash_charge / 60): its speed speed + charge_speed x c, its boxes' radius times 1 + shot_scale x c, its life count (instance int 3)
    // life + charge_life x c, whole
    // and its boxes' power (damage and knockback) shot_pow + shot_pow_charge x c (columns 0 / 1, 1.15 .. 1.95: 10 x 1.95 x 1.05 = 20.475 at a full charge)
    u8 smash_shot;
    f32 shot_scale, shot_pow, shot_pow_charge;
    // Corrin's Dragon Fang Shot ball (ryusensya, kind 383; claim sm4sh.kamui.shot-charge): made by her shot with her charge c (her float 0x1000007,
    // 0 .. 1: the hold's frames over its full count); its speed speed + charge_speed x c, its life life + charge_life x c (whole), its motion 1 (the
    // full ball's script) at c 1 and else motion 0 with its two boxes blended by c (ATK_LERP), its scale (its boxes' radius and the effect that
    // follows it, size_mul) ball_scale + ball_scale_charge x c (her vl group 16 row 0: 1.33 / 2.8, 47 / 45, 0.45 / 1.35)
    u8 bite_charge;
    f32 ball_scale, ball_scale_charge;
    u8 sball;
    f32 sball_full, sball_period;
    f32 sball_kick0, sball_kick1;   // the owner's push back at the release, by the charge (his vl group 12 columns 1 .. 2)
    // Cloud's Blade Beam wave (the game's kind 375; claim sm4sh.cloud.wave): its numbers are his vl group 17, row 0 the plain beam's and row 1 the
    // Limit's (the wave's MSC reads the row its instance int 5 names: 1 from the Limit motions SpecialN_LB / SpecialAirN_LB): column 0 the life, 1 the
    // air speed, 2 the ground's. Its motion is 0 on the ground, 2 in the air, + 1 for the Limit's; a Limit wave's hit stops it where it is (status 1,
    // motion 5 on the ground, 7 in the air), whose script's boxes hit on every 6 frames to its last at 28, and it goes with its boxes
    u8 cwave;
    f32 cwave_life[2], cwave_vair[2], cwave_vground[2];
} Sm4shWeaponDef;

// The ported articles (Sm4shWeaponDef.art).
enum { S4ART_NONE = 0, S4ART_GORDO = 1, S4ART_BINDBALL = 2, S4ART_POT = 3, S4ART_EGG = 4, S4ART_STAR = 5, S4ART_WATER = 6, S4ART_PHANTOM = 7, S4ART_SPRING = 8,
       S4ART_RUSH = 9, S4ART_CRASH = 10, S4ART_LEAF = 11, S4ART_BLADE = 12,
       S4ART_HADOKEN = 13,   // (9-12: Mega Man's Rush Coil, Crash Bomber, Leaf Shield, Metal Blade; 13: Ryu's Hadoken)
       S4ART_PIKMIN = 14,    // (Olimar's Pikmin: one weapon per party member, sm4sh_pikmin.c; the colour is Sm4shWeaponDef.pgroup)
       S4ART_THUNDER = 15, S4ART_GIGAFIRE = 16, S4ART_ELWIND = 17,   // (Robin's Thunder tomes, Arcfire, Elwind's blades: sm4sh_weapon.c art_reflet_*)
       S4ART_PKTHUNDER = 18, S4ART_PKFLASH = 19,   // (Ness's and Lucas's PK Thunder head and PK Flash / PK Freeze: sm4sh_art_vet.c)
       S4ART_WBIKE = 20, S4ART_SMISSILE = 21,   // (Wario's bike, Samus's Super Missile: sm4sh_art_vet.c)
       S4ART_ROCKET = 22,    // (Villager's Lloid Rocket: sm4sh_weapon.c art_rocket_*)
       S4ART_SEED = 23, S4ART_SPROUT = 24, S4ART_WATERING = 25, S4ART_TREE = 26,   // (Villager's Timber: sm4sh_weapon.c art_timber_*)
       S4ART_ARROW = 27, S4ART_BOOMERANG = 28,   // (Link's Hero's Bow arrow and Gale Boomerang: sm4sh_art_link.c)
       S4ART_LBOMB = 29,     // (Link's bomb: an item of the item module, sm4sh_art_link.c bomb_*)
       S4ART_HMISSILE = 30, S4ART_SBOMB = 31, S4ART_CSHOT = 32,   // (Samus's homing Missile, Morph Ball Bomb and Charge Shot: sm4sh_art_samus.c)
       S4ART_TURNIP = 33,    // (Peach's Vegetable turnip: an item of the item module, sm4sh_art_peach.c)
       S4ART_PKFIRE = 34,    // (Ness's PK Fire: the bullet and its pillar, sm4sh_weapon.c art_pkfire_*)
       S4ART_DEIN = 35, S4ART_DEIN_S = 36,   // (Zelda's Din's Fire: the flame and its explosion, sm4sh_weapon.c art_dein_*)
       S4ART_IRONBALL = 37,   // (the Mii Brawler's Shot Put: sm4sh_weapon.c, claim sm4sh.mii.shot-put)
       S4ART_BSHOOT = 38,     // (the Mii Gunner's Lunar Launch blast: sm4sh_weapon.c, claim sm4sh.mii.lunar-launch)
       S4ART_CAN = 39,        // (Duck Hunt's can: sm4sh_art_dhj.c)
       S4ART_CLAY = 40,       // (Duck Hunt's clay pigeon: sm4sh_art_dhj.c)
       S4ART_RCLOWN = 41,     // (Bowser Jr.'s falling Clown Car, Abandon Ship: sm4sh_art_dhj.c)
       S4ART_SLING = 42, S4ART_BULLET = 43, S4ART_BBALL = 44,   // (Villager's slingshot, its shot and his bowling ball: sm4sh_art_dhj.c)
       S4ART_CLOUD = 45, S4ART_KAMINARI = 46,   // (Pikachu's Thunder: its cloud and bolts, sm4sh_art_pika.c)
       S4ART_DISCARD = 47,   // (Robin's spent tome and Levin Sword thrown away: items, sm4sh_art_robin.c)
       S4ART_GUNMAN = 48, S4ART_GUNBULLET = 49,   // (Duck Hunt's Wild Gunman and his shot: sm4sh_art_dhj.c)
       S4ART_LSHURIKEN = 50, S4ART_CHAKRAM = 51, S4ART_RAPIDSHOT = 52,   // (the Mii Swordfighter's Shuriken of Light and Chakram, the Gunner's Laser Blaze: sm4sh_art_dhj.c)
       S4ART_ESA = 53,     // (Pac-Man's Power Pellet: steered by his stick, its path his move follows; sm4sh_art_dhj.c)
       S4ART_SPITSTAR = 54, S4ART_LAYEGG = 55, S4ART_HAT = 56,   // (the inhale's spat star, Egg Lay's egg, Kirby's copy hat: sm4sh_art_inhale.c)
       S4ART_TRAMP = 57,   // (Pac-Man's trampoline: a place his fall bounces off; sm4sh_art_dhj.c tramp_*)
       S4ART_ILLUSION = 58,   // (Fox's Illusion, Falco's Falco Phantasm: sm4sh_art_more.c)
       S4ART_CANNON = 59,   // (Bowser Jr.'s Clown Cannon ball: sm4sh_art_more.c)
       S4ART_BREATH = 60,   // (Bowser's Fire Breath flame: sm4sh_art_more.c)
       S4ART_YSTAR = 61,   // (Yoshi's Yoshi Bomb landing stars: sm4sh_art_more.c)
       S4ART_HYDRANT = 62, S4ART_HWATER = 63,   // (Pac-Man's Fire Hydrant and its water: sm4sh_art_more.c, R7-S4-ARTS2)
       S4ART_ASHOOTER = 64, S4ART_HKNUCKLE = 65, S4ART_GRENADE = 66, S4ART_GBOMB = 67,   // (Mega Man's Air Shooter and Hard Knuckle: sm4sh_art_more.c, R8-S4-ARTS3)
       S4ART_SBURST = 68, S4ART_SBURST_S = 69,
       S4ART_HOOP = 70,
       S4ART_BALLOON = 71, S4ART_HELMET = 72,
       S4ART_PWATER = 73,
       S4ART_STUMP = 74,
       S4ART_GWRESCUE = 75, S4ART_GWCHUTE = 76,   // (Mr. Game & Watch's Fire: the Rescue and the Parachute, sm4sh_art_dhj.c, claim sm4sh.gamewatch.parachute-article)   // (Villager's felled tree's stump: sm4sh_art_dhj.c, claim sm4sh.murabito.tree-chop)
       S4ART_JOLT = 77, S4ART_JOLTG = 78,   // (Pikachu's Thunder Jolt: the ball in the air (dengekidama) and on a surface (dengeki), sm4sh_art_pika.c)
       S4ART_SGRENADE = 79,   // (Sheik's Burst Grenade: an item of the item module, sm4sh_art_sheik.c; R7-S4-PEACHZELDA)
       S4ART_GYRO = 80,   // (R.O.B.'s Gyro fired: an item, sm4sh_art_gyro.c, claim sm4sh.robot.gyro-shot)
       S4ART_BLAST = 81,   // (a blast an attack leaves where it is made: Charizard's Flare Blitz explosion, Lucario's Force Palm; it stands and lives its life out)
       S4ART_GSHURIKEN = 82 };   // (Greninja's Water Shuriken: Samus's Charge Shot's hooks, sm4sh_art_samus.c, claim sm4sh.gekkouga.shuriken; R8-S4-GRENINJA)
//   // (Mario's F.L.U.D.D. water: sm4sh_art_more.c pw_*, R2-S4-ARTICLES)   // (Wii Fit Trainer's Super Hoop: sm4sh_art_more.c, R9-S4-ARTS4)   // (the Mii Gunner's Stealth Burst and its blast: run as Din's Fire, R9-S4-ARTS4)

// A weapon entity's Entity.game_ext.
typedef struct Sm4shWeaponExt {
    Sm4shMscState msc;            // the VM's state (sm4sh_msc_state_of)
    u8 magic;                     // S4_WEAPON_MAGIC
    u8 def;                       // Sm4shChar.weapons index of its owner's character
    s8 lr;                        // facing
    u8 situation;                 // 0 ground, 2 air (the game's)
    CharId chr;                   // the spawner's character (its defs)
    u8 created;                   // made this tick (its first frame already ran)
    u8 removed;                   // asked to go (sys 21 selector 9, a hit): despawned in Late
    u8 motion_changed;
    u8 hit_ground;                // the last touch test's result bits
    s32 status, prev_status, next_status;
    s32 motion;
    f32 frame, rate;
    f32 speed[2];                 // the flight energy
    s32 iint[16];                 // instance ints 0..15 (3 the life's start, 4 the life, 5 the variant; the egg's 8 its break's life; Duck Hunt's can 9 and 15)
    u32 iflag;                    // instance flags 0x20000000 | n (n < 32)
    s32 sint[4];                  // status ints
    f32 sfloat[4];                // status floats
    u32 sflag;                    // status flags 0x21000000 | n
    f32 atk_mul;                  // damage multiplier (reflects)
    s32 move;                     // staleness identity: the owner's motion when it fired, and its attack instance
    u32 instance;
    s32 ground_correct;
    f32 status_frame;
    s16 hb_joint[SM_HITBOXES];
    u8 stop;                      // a limb's hitlag: frames its motion holds (its owner holds as long)
    s8 shot_dir;                  // a ported shot's way: 1 its facing, -1 the other (Sm4shWeaponDef.mirror_flag)
    u8 stand_air;                 // a standing article made in the air (the Phantom: it reaches its place behind the owner over 4 ticks)
    u8 stand_age;                 // a standing article's ticks since it was made (to 255)
    f32 frame0;                   // a limb's motion frame its game script started at (SET_FRAME_ARTICLE: the script counts from there)
    f32 owner_creep;              // a limb held through its owner's stop: how far the owner's frame crept meanwhile (its resuming step falls short by it)
    // a ported article's (Sm4shWeaponDef.art): its kinetic type (StatusModule's init_settings), the touches of this tick by side
    // (GroundModule 0x1A 0xA: 1 up, 2 the right wall, 4 the left, 8 down) with each side's touch point and normal (0x1B 3..6)
    u8 kin;
    u8 touch;
    u8 hit_pending;               // it hit: its hit status follows the stop
    s8 hit_lr;                    // away from the one it hit (the hop's facing)
    s8 stuck_vic;                 // the Crash Bomb's victim (an entity index, -1 none) and where it sits on it
    s8 stuck_node;                // its victim's virtual hit node, the row + 1 (0 none: then stuck_off from the victim's place; sm4sh_hit_node)
    f32 stuck_off[3];
    f32 touch_at[4][4];           // [side bit index] x, y, normal x, normal y
    s32 sint_hi[8];               // status ints 4..11 (the Gordo's 6 stop count, 7 bounces left, 8 the hop's life)
    s32 gen_status;               // its owner's status when it was made (a held one goes when the owner leaves it)
    u8 drop_pending;              // dropped: the thrown status follows
    s8 drop_to;                   // the fighter whose hit made the owner drop it
    u8 main_stopped;              // a main run inside a stop (StopModule's is_stop answers 1)
    u8 straight;                  // flying straight (no brake, no gravity, no touch of its own)
    u8 slide;                     // sliding on the ground to a stop (the Phantom's kinetic type 0x20)
    u8 fade;                      // ticks left of its fade in / out (0x21 0x3E8 / 0x3E9): instance flag 5 is up meanwhile, and at its end
    u8 fade_in;                   // instance float 2 (its opacity) reads 1 after a fade in, 0 after a fade out
    u8 pk_box;                    // PK Thunder's head against its owner's body box: 1 in it since it was made, 0 out of it (claim sm4sh.pk.thunder2-box)
    f32 ifloat[12];               // instance floats 0x00000000 | n (Duck Hunt's can uses 0 .. 0xB)
    f32 atk_add;                  // AttackModule's power added to its boxes' damage (0x2E 0x272D: the Phantom's charge x 1.2)
    u8 changing;                  // a ported Mega Man article: its status was changed this tick and its main has not run yet (StatusModule 0x18 6 reads 1)
    u8 shoot_pending;             // its owner's game script let it go (SHOOT_ARTICLE): the shoot is made at its own next update
    u8 hb_face[SM_HITBOXES];      // each box's FacingRestrict argument
    u32 snd_tick;                 // the world tick + 1 its sound thread was started on (a motion started twice in a tick plays its sounds once)
    s32 snd_motion;               // and for which motion
    u16 kin_age;                  // ticks its kinetic type has moved it (the Lloid Rocket's flight takes no fall on its first step)
    s8 rider;                     // the fighter riding it (an entity index, -1 none: the Lloid Rocket's rider)
    u8 held;                      // a held simple weapon (Sm4shWeaponDef.hold) not yet let go
    u8 limb_lag;                  // a limb whose motion's game script runs a frame behind it (set from a special's script: sm4sh_limb_motion_ex)
    f32 atk_pow;                  // > 0: its boxes' damage times this before the other multipliers, the knockback's too (the ridden Lloid Rocket's 2.3)
    u8 caught;                    // caught by a fighter's Pocket or Gravitational Pull: that fighter's entity index + 1 (0 none); its own update stops, the catch moves it
    u8 caught_n;                  // ticks it has been pulled in
    u8 searched;                  // the explosion's search box has been tested (Samus's bomb: sm4sh_art_samus.c)
    u8 mitem;                     // a match item of the item module (sm4sh_item.h): `def` indexes the match's item table, no owner's weapons
    f32 caught_from[3];           // where the pull started
    f32 heading;                  // PK Thunder's head: its flight's angle (radians, world axes; claim sm4sh.pk.thunder-steer)
    f32 size_mul;                 // its boxes' radius times this (0: 1; PK Flash's burst grows with its charge: claim sm4sh.pk.flash-burst)
    f32 charge;                   // a charged simple weapon's charge (0 .. 1: Corrin's ball, Sm4shWeaponDef.bite_charge)
    Hitbox wb_hb;                 // Wario's bike: its first box while too slow to hit (claim sm4sh.wario.bike-attack), and whether it holds one
    u8 wb_hb_on;
    u8 wb_first_air;              // and its first tick off the floor (the speed set to the idle one)
    u8 hit_any;                   // it hit since its last main (AttackModule 0x2726: Link's boomerang turns back; sm4sh_art_link.c)
    f32 accel[2];                 // its flight's acceleration (KineticModule 0xF on energy 0: Duck Hunt's can, sm4sh_art_dhj.c)
    u8 shot_wait;                 // a shot asked before it can be taken (Duck Hunt's can: sm4sh_art_dhj.c); the clay's: ticks to the duck's last shot
    u8 atk_off;                   // its boxes stand but hit nothing (AttackModule 0x2722 (1): Duck Hunt's clay, slower than its column 7)
    f32 brake[2];                 // its flight's brake toward rest (KineticModule 0x10 on energy 0: Duck Hunt's clay, sm4sh_art_dhj.c)
    u8 unlisted;                  // the probe does not list it (Villager's Pocket's release shot: a weapon of the stored one's fighter, owned by him)
    s8 grav;                      // caught by Rosalina's Gravitational Pull (its orbit's way: 1 counter-clockwise, -1 clockwise; 0 a Pocket's catch):
                                  // caught_from holds the orbit's angle (radians) and radius
    u8 vis_mesh;                  // VisibilityModule 0x2711 (0, mesh): the one of its model's VIS meshes shown, + 1 (0: the model's own); presentation
                                  // only (Duck Hunt's Wild Gunman: his kind's sprite, sm4sh_art_dhj.c)
    f32 spin;                     // its turn in the screen's plane so far (degrees): Duck Hunt's can's spin energy (energy 1) summed a tick; presentation
    f32 tree_base[2];             // Villager's felled tree: where it stood (its fall's place is its clip's TreeN translation added to it)
    s8 tree_fall;                 // and the fall's motion (12 TreeCutR, 16 TreeCutL; 0 standing)
    // Olimar's Pikmin (sm4sh_pikmin.c): its place at the end of each of the last ticks (a ring by tick: the one behind it trails it 4 ticks late),
    // and its air follow (1 on the trail behind the one in front, 2 coming down to its place when Olimar has landed; claim sm4sh.pikmin.air-trail)
    f32 pk_hx[S4PIK_TRAIL], pk_hy[S4PIK_TRAIL];
    u8 pk_air;                    // (3: fell off an edge on its own)
    u8 pk_jumped;                 // and that fall's jump back up was used
    u8 staled;                    // its first hit put its use in its owner's staleness queue (its later hits add none: sm4sh_damage.c weapon_late)
} Sm4shWeaponExt;

_Static_assert(sizeof(Sm4shWeaponExt) <= sizeof(((Entity *)0)->game_ext), "Sm4shWeaponExt too big for Entity.game_ext");
static inline Sm4shWeaponExt *sm4sh_wext(Entity *e) { return (Sm4shWeaponExt *)e->game_ext; }
static inline const Sm4shWeaponExt *sm4sh_cwext(const Entity *e) { return (const Sm4shWeaponExt *)e->game_ext; }
static inline bool sm4sh_is_weapon(const Entity *e)
{
    return e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_SM4SH && e->game_ext[sizeof(Sm4shMscState)] == S4_WEAPON_MAGIC;
}

extern const ArticleRules kSm4shArticleRules;

const Sm4shWeaponDef *sm4sh_weapon_def(const World *w, const Entity *e);
// GENERATE_ARTICLE(article) from a fighter's ACMD: makes the weapon and runs its first frame (the game
// creates it during the owner's motion update and runs its MSC entry, status change and main at once).
void sm4sh_weapon_generate(World *w, Entity *owner, s32 article);
void sm4sh_art_spawn_from(World *w, Entity *art, s32 article);   // the owner's article made at this one's place (Din's Fire's explosion)
// The match start's entrance weapon of this fighter (Mario's pipe, Fox's Arwing ...; claim sm4sh.entry.weapons): made with the entrance, stands at the
// fighter's place and facing, plays its EntryL / EntryR animation at the fighter's entrance frame, gone when the entrance ends. Presentation only.
void sm4sh_weapon_entry(World *w, Entity *owner);
// Phases (sm4sh_game.c dispatches to these for weapons).
void sm4sh_weapon_act(World *w, Entity *e);
// Start a weapon's motion: its frame 0 and its game script (Olimar's Pikmin change motion with their status: sm4sh_pikmin.c).
void sm4sh_weapon_motion_start(World *w, Entity *e, s32 motion);
void sm4sh_weapon_move(World *w, Entity *e);
void sm4sh_weapon_collide(World *w, Entity *e);
void sm4sh_weapon_place(World *w, Entity *e);
void sm4sh_weapon_late(World *w, Entity *e);
// Detection against one victim fighter, before the core's hurtbox pass: reflectors (a reflected
// weapon's hitbox group then skips the victim), then the core does shields and hurtboxes.
void sm4sh_weapon_detect_reflect(World *w, Entity *vic);
// The resolution of this tick's reflects and hits for a weapon (its Resolve).
void sm4sh_weapon_resolve(World *w, Entity *e);
// The fighter side of a reflect: the reflector's status on the reflect (Fox: SpecialLwHit).
void sm4sh_weapon_reflector_resolve(World *w, Entity *e);
// ACMD ops on a weapon (hitboxes, their power); true when handled.
bool sm4sh_weapon_script(World *w, Entity *e, u32 op, u32 opcode, const u32 *args, u32 nargs);
// An anchored limb of `owner` (Sm4shWeaponDef.limb): its motion and frame as the owner sets them (ACMD Set_Anchored_Article_Action,
// SET_FRAME_ARTICLE; MSC ArticleModule 0x2715, 0x2720). False when the article isn't a live limb.
bool sm4sh_limb_motion(World *w, Entity *owner, s32 article, s32 motion);
// The same with the motion's game script a frame behind it (lag: set from a special status's scripts, as a weapon's motion: Corrin's Dragon Lunge
// spear, its stab's boxes at the record's frames 3 / 9, not the script's 2 / 8; claim sm4sh.kamui.lance-stick)
bool sm4sh_limb_motion_ex(World *w, Entity *owner, s32 article, s32 motion, bool lag);
bool sm4sh_limb_frame(World *w, Entity *owner, s32 article, f32 frame);
// The owner's anchored limbs (Sm4shWeaponDef.limb 1) put at its place now: after its MSC sets its position (sm4sh_msc_sys.c PostureModule 3).
void sm4sh_limbs_follow(World *w, Entity *owner);
// A weapon kind that is an anchored limb (sm4sh_match.c kLimbArticles): the sim makes it, the entrance's included.
bool sm4sh_limb_kind(s32 kind);
// Remove `owner`'s limb `article` (-1: every limb): Remove_Article, ArticleModule 0x2711. True when it was a limb.
bool sm4sh_limb_remove(World *w, Entity *owner, s32 article);
// The owner's status changed from `from` to `to`: its limbs go unless `to` carries the move on (claim sm4sh.kamui.limb-remove).
void sm4sh_limb_status(World *w, Entity *owner, s32 from, s32 to);
// The ported articles (Sm4shWeaponDef.art): their parameter column k, the kinetic type an init_settings asks (it starts the type's
// speeds), the bounce off a touched surface (the article's native 0x21 0xA), ArticleModule's shoot from the owner (0x20 0x271A:
// the article to its shoot status at once, its first main run), and the natives (sm4sh_msc_sys_art.c; true with *ret when bound).
f32 sm4sh_art_param(const World *w, const Entity *e, u32 k);
void sm4sh_art_kinetic(World *w, Entity *e, s32 kin);
void sm4sh_art_bounce(World *w, Entity *e, f32 x, f32 y, f32 angle);
bool sm4sh_art_shoot(World *w, Entity *owner, s32 article);
// ArticleModule's change_status (0x20 0x2714) and change_motion (0x20 0x2715) from the owner on its ported article; false when none is out.
bool sm4sh_art_status(World *w, Entity *owner, s32 article, s32 status);
s32 sm4sh_art_status_of(World *w, const Entity *owner, s32 article);   // (its live ported article's status, -1 for none)
bool sm4sh_art_is(World *w, const Entity *owner, s32 article, u8 art);
bool sm4sh_art_status_only(World *w, Entity *owner, s32 article, s32 status);   // the status change, its main left to its own update   // the owner's live article of that number is that ported article
bool sm4sh_art_owner_motion(World *w, Entity *owner, s32 article, s32 motion);
// A ported article's motion end frame (its animation's last frame; 0 with none) and whether its motion is at its end.
f32 sm4sh_art_motion_end(const World *w, const Entity *e);
void sm4sh_art_shoot_later(World *w, Entity *owner, s32 article);
// Villager's shoot (ArticleModule 0x2719) on his Lloid Rocket: what it does is his status int 3 (sm4sh_weapon.c); false when it is not out.
bool sm4sh_art_rocket_shoot(World *w, Entity *owner, s32 article);
// Villager's Pocket (claim sm4sh.murabito.pocket): the catch box his SpecialN sets (MSC sys 0x31 box kind 0x15) takes the first other fighter's weapon inside
// it on his next update (his status flag 0x2100000D); the pull (his sys 0x21 0x3EB answers 1 on the 6th tick), the store (0x3F0 answers 1 on the 15th tick
// of 0x158, the weapon goes and his int 0x89 holds the stored kind).
void sm4sh_pocket_exec(World *w, Entity *v);
bool sm4sh_pocket_pulled(World *w, const Entity *v);
void sm4sh_pocket_store_begin(World *w, Entity *v);
bool sm4sh_pocket_store(World *w, Entity *v);
bool sm4sh_pocket_release(World *w, Entity *v);   // 0x3ED (0): the stored weapon flies again as his (claim sm4sh.murabito.pocket-release)
// ArticleModule 0x2719 on an article the game lets go on the call's tick (the Leaf Shield): its shoot at once; false for the others.
bool sm4sh_art_shoot_now(World *w, Entity *owner, s32 article);
// SHOOT_EXIST_ARTICLE(article) from the owner's game script: Mega Man's held Metal Blade (article 15) is thrown (sm4sh_weapon.c blade_*).
void sm4sh_blade_shoot(World *w, Entity *owner, s32 article);
// A held simple weapon of that article (Sm4shWeaponDef.hold: a charged special's shot) is let go from the owner's spawn point at its
// speed; false when the owner holds none.
bool sm4sh_weapon_release_held(World *w, Entity *owner, s32 article);
bool sm4sh_art_alive(World *w, const Entity *owner, s32 article);
bool sm4sh_rockman_leaf_up(World *w, const Entity *owner);
bool sm4sh_art_held_alive(World *w, const Entity *owner, s32 article);   // one of them not yet let go (Yoshi's egg's is_exist)
u32 sm4sh_art_count(World *w, const Entity *owner, s32 article);   // how many live ported articles of that number `owner` has (ArticleModule 0x20 1)
bool sm4sh_art_remove(World *w, Entity *owner, s32 article);       // takes a ported article away (ArticleModule 0x2711); true when one went
bool sm4sh_art_take(World *w, Entity *owner, s32 article);         // takes any ported article of that number away (Villager's seed: ArticleModule 0x2712)
bool sm4sh_art_take_held(World *w, Entity *owner, s32 article);    // the same, only one still in its first status (not yet let go)
void sm4sh_art_motion(World *w, Entity *e, s32 motion, f32 rate);
bool sm4sh_msc_sys_art(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// The veterans' articles whose flight is the game's code (sm4sh_art_vet.c, PB-S4-VETERANS: PK Thunder's head, PK Flash / PK Freeze, Wario's bike): whether the
// def is one, its set-up once made and placed (before its first status), and its flight (true when handled).
bool sm4sh_artv_is(const Sm4shWeaponDef *d);
void sm4sh_artv_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d);
// The owner's detonate (ArticleModule 0x2719) of its PK Flash / PK Freeze, after the article's step of the tick: it stops for its burst.
void sm4sh_artv_detonate(World *w, Entity *owner, s32 article);
bool sm4sh_artv_move(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_artv_after_main(World *w, Entity *e, const Sm4shWeaponDef *d);
// The kinetic type its status asks for (init_settings, change_kinetic), and the x speed the probe reads of it (Wario's bike: 0 at its idle speed).
void sm4sh_artv_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin);
f32 sm4sh_artv_trace_vx(const World *w, const Entity *e);
// Link's articles (sm4sh_art_link.c, PB-W-S4-LINK: the Hero's Bow arrow, the Gale Boomerang), called through the hooks above: whether the def is one,
// its set-up once made, the shoot's floats and place (before its shoot status), its kinetic type and flight (true when handled), its hits (true when
// handled), the owner's Article_Event on it, and the natives its MSC calls that the shared article table does not answer.
bool sm4sh_artl_is(const Sm4shWeaponDef *d);
void sm4sh_artl_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d);
void sm4sh_artl_shoot(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_artl_shoot_place(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_artl_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin);
bool sm4sh_artl_move(World *w, Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_artl_resolve(World *w, Entity *e, s32 hitlag);
void sm4sh_artl_event(World *w, Entity *owner, s32 article);
bool sm4sh_artl_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// Samus's homing Missile and Morph Ball Bomb (sm4sh_art_samus.c, PB-W-S4-SAMUS), called through the hooks above: whether the def is one, its set-up
// once made, its kinetic type and flight, its stage touches (true when handled) and the natives its MSC calls that the shared table does not answer.
bool sm4sh_arts_is(const Sm4shWeaponDef *d);
void sm4sh_arts_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d);
void sm4sh_arts_shoot(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_arts_charge(World *w, const Entity *owner, u32 ratio_bits);   // Samus's hold's charge ratio onto her held Charge Shot (sys 0x21 0x3E8)
bool sm4sh_arts_held(World *w, const Entity *owner, s32 article);   // a held Charge Shot of that article number (its SHOOT_EXIST_ARTICLE)
void sm4sh_arts_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin);
bool sm4sh_arts_move(World *w, Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_arts_contact(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_arts_after_main(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_arts_lerp(Entity *e, f32 c);   // a two-box ATK_LERP(0, 1) blended by c into box 0 (the Charge Shot's, the Shadow Ball's)
bool sm4sh_arts_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// Greninja's Water Shuriken (sm4sh_art_samus.c, R8-S4-GRENINJA): his 0x21 0x3F3 starts the held one's charge (status 1); the shoot's status by
// the charge (2, or 4 at the full charge); the game script's ATK_LERP(a, b) blends its two boxes by the charge (true when handled)
void sm4sh_arts_gshuriken_charge(World *w, Entity *owner);
void sm4sh_art_status_now(World *w, Entity *e, s32 status);   // (sm4sh_weapon.c: the change and its main, at once)
s32 sm4sh_arts_shoot_status(const Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_arts_gs_lerp(Entity *e, const Sm4shWeaponDef *d, u32 a, u32 b);
// Duck Hunt's, Bowser Jr.'s, Pac-Man's and Villager's articles (sm4sh_art_dhj.c, PT-S4-DHJRPACVILL), through the hooks above and these: whether the def
// is one, its set-up once made, its kinetic type and flight, its stage touches and its hits (true when handled), and the natives its MSC calls.
bool sm4sh_artd_is(const Sm4shWeaponDef *d);
void sm4sh_artd_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d);
void sm4sh_artd_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin);
bool sm4sh_artd_move(World *w, Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_artd_contact(World *w, Entity *e, const Sm4shWeaponDef *d);
void sm4sh_artd_after_main(World *w, Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_artd_resolve(World *w, Entity *e, s32 hitlag);
bool sm4sh_artd_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// Villager's Balloon Trip balloons and helmet (sm4sh_art_dhj.c, claim sm4sh.murabito.balloon-ride): no MSC run, the game's code places them on his
// joints; made by his generate, let go by his change_status (6, 3) or by his leaving the up special, the helmet gone with it. Their tick's parts.
bool sm4sh_ride_is(const Sm4shWeaponDef *d);
void sm4sh_ride_generate(World *w, Entity *owner, s32 def);
void sm4sh_ride_act(World *w, Entity *e);
void sm4sh_ride_move(World *w, Entity *e);
void sm4sh_ride_collide(World *w, Entity *e);
bool sm4sh_ride_status(World *w, Entity *owner, s32 article, s32 status);   // (false: not one of them)
bool sm4sh_ride_shoot(World *w, Entity *owner, s32 article);   // ArticleModule 0x2719 on the balloons (false: not one of them)
// An article fighters' boxes hit (sm4sh_hit.c article_target_detect; claim sm4sh.hit.article-target): its damage shape while it takes hits (a capsule
// a .. b of radius r), and its hit callback for box hbi of atk (false: the box passes it by)
bool sm4sh_art_target_shape(const World *w, const Entity *e, Vec3 *a, Vec3 *b, f32 *r);
bool sm4sh_art_target_hit(World *w, Entity *e, Entity *atk, u32 hbi);
// Villager's felled tree once it has bounded (its bound, then lying): the fall's motion and frame it is posed at, and the trunk's turn since
// (radians; sm4sh_art_dhj.c). The fall itself plays its own motion, mirrored, its trunk's travel in its place (claim sm4sh.murabito.tree-fall)
bool sm4sh_art_tree_pose(const World *w, const Entity *e, s32 *clip_motion, f32 *frame, f32 *turn);
void sm4sh_ride_owner_status(World *w, Entity *owner, s32 to);
// The articles of task R6-S4-ARTS (sm4sh_art_more.c), reached through the sm4sh_artd_* hooks (which forward to these) and the first status of one made
bool sm4sh_artm_is(const Sm4shWeaponDef *d);
void sm4sh_art_set_status(World *w, Entity *e, s32 status);   // a ported article's status change, its init and its main
s32 sm4sh_artm_first(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d);
void sm4sh_artm_generate(World *w, Entity *e, Entity *owner, const Sm4shWeaponDef *d);
void sm4sh_artm_kinetic(World *w, Entity *e, const Sm4shWeaponDef *d, s32 kin);
bool sm4sh_artm_move(World *w, Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_artm_contact(World *w, Entity *e, const Sm4shWeaponDef *d);
bool sm4sh_artm_resolve(World *w, Entity *e, const Sm4shWeaponDef *d, s32 hitlag);
bool sm4sh_artm_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// the Fire Hydrant as a target of the fighters' boxes (sm4sh_art_target_shape / _hit forward here; claim sm4sh.pacman.hydrant-struck)
bool sm4sh_artm_target_shape(const World *w, const Entity *e, Vec3 *a, Vec3 *b, f32 *r);
bool sm4sh_artm_target_hit(World *w, Entity *e, Entity *atk, u32 hbi);
// the hydrant as a body that pushes fighters (sm4sh_jostle.c), standing or launched: its middle x, its bottom and top, its half width, the
// factor of its push's overlap against the brake's (10 standing, 1 launched)
// the hydrant's box with no damage while it stands or falls, which hits no fighter (sm4sh_hit.c)
bool sm4sh_artm_box_inert(const World *w, const Entity *e, const Hitbox *hb);
bool sm4sh_artm_push_body(const World *w, const Entity *e, f32 *x, f32 *y0, f32 *y1, f32 *half, f32 *mul);
bool sm4sh_artm_made_is(const Sm4shWeaponDef *d);
void sm4sh_artm_made(World *w, Entity *e, const Sm4shWeaponDef *d);
// Mario's F.L.U.D.D. (sm4sh_art_more.c pw_*): his SpecialLwShoot's init asks the pump into its shooting status (ArticleModule 0x2713 (2, 1)): the shots
// begin; every tick after his main the pump's own work runs (the nozzle's aim, a shot of water every span)
void sm4sh_artm_pump_start(World *w, Entity *owner);
void sm4sh_artm_pump_step(World *w, Entity *owner);
extern const struct PieceRules kSm4shPieceRules;   // (the runtime pieces' rules: Pac-Man's hydrant's floor, sm4sh_art_more.c)
// Duck Hunt's neutral special press while his can is out shoots the can and is no special (true: the press is taken; claim sm4sh.duckhunt.can-shot)
bool sm4sh_artd_can_press(World *w, Entity *owner);
bool sm4sh_artd_clay_side_press(World *w, Entity *owner);   // (a side special press with his clay out shoots it and starts no special)
// The fighter game script's unk_0A7BF1D4(article, n) (Villager's air attacks' slingshot, his forward smash's bowling ball): the article made, true when it
// is one of sm4sh_art_dhj.c's; and the commands of such an article's own game script on its own articles (the slingshot's GENERATE_ARTICLE(0) and
// Set_ExAnchored_Article_Action(0, 2) on its shot), true when handled.
bool sm4sh_artd_fighter_generate(World *w, Entity *owner, s32 article);
bool sm4sh_artd_sprout_sys(World *w, Entity *e, u32 sel, u32 *ret);   // (the sprout's sys 0x2A: its tree, sm4sh_art_dhj.c)
bool sm4sh_artd_script(World *w, Entity *e, u32 opcode, u32 p0, u32 p1);
// The box of Duck Hunt's Wild Gunman's shot (sm4sh_art_dhj.c): the kind's box only, a line from the muzzle (p, its place) ahead; true when handled
bool sm4sh_artd_box(World *w, Entity *e, u32 i, Hitbox *hb, Vec3 p);
bool sm4sh_artd_mii(const Sm4shWeaponDef *d);   // (the Mii Swordfighter's Shuriken of Light and Chakram, the Gunner's Laser Blaze: sm4sh_art_dhj.c)
void sm4sh_artd_mii_made(World *w, Entity *e, const Sm4shWeaponDef *d);
u8 sm4sh_weapon_stage_touch(World *w, const Entity *e);   // the stage lines its move crossed this tick (1 a floor, 2 / 4 a wall, 8 a ceiling)
bool sm4sh_artd_esa_owner(World *w, Entity *owner, u32 sel, u32 *ret);
bool sm4sh_spring_catch(World *w, Entity *f);       // a falling fighter caught by Sonic's standing spring: status 0xCA (sm4sh_weapon.c)
bool sm4sh_artd_tramp_touch(World *w, Entity *e);   // Pac-Man's fall onto his trampoline: the bounce or the break (sm4sh_art_dhj.c)
void sm4sh_artd_tramp_ride(World *w, Entity *e);    // his place on it while it bounces or breaks under him
void sm4sh_artd_esa_made(World *w, Entity *e);   // its made tick's place, after his move   // Pac-Man's own calls on his Power Pellet (sys 0x21 0x3EC / 0x3EE)
// Pikachu's Thunder (sm4sh_art_pika.c, PT-S4-PIKAROBIN): the cloud his Thunder makes, its bolts, the strike on him; no MSC run (claim
// sm4sh.pikachu.thunder-bolt). Its phases are called from sm4sh_weapon.c.
bool sm4sh_artk_is(const Sm4shWeaponDef *d);
void sm4sh_artk_cloud_generate(World *w, Entity *owner, s32 def);
void sm4sh_artk_act(World *w, Entity *e);
void sm4sh_artk_move(World *w, Entity *e);
void sm4sh_artk_collide(World *w, Entity *e);
void sm4sh_artk_jolt_generate(World *w, Entity *owner, s32 def, CharId chr);
void sm4sh_artk_jolt_base(const Entity *e, Mat43 *base);   // (the ground ball's frame on its surface: sm4sh_weapon.c limb_place)
// A ported article's own joint `joint` (2000 + k) at its motion's frame `frame`, posed as its boxes are (limb_place): false without its skeleton
bool sm4sh_weapon_own_joint(World *w, Entity *e, s32 joint, f32 frame, Vec2 *out);
// The first crossing of a step a -> b with the stage's lines of every kind moved `off` out along their normals (toward a): the crossing and the
// line's unit normal there
bool sm4sh_weapon_offset_cross(World *w, Vec2 a, Vec2 b, f32 off, Vec2 *hit, Vec2 *n);
// Robin's spent tome or sword thrown away (sm4sh_art_robin.c; claim sm4sh.reflet.discard-item): made as his throw-away status begins (`bit`: the
// queue's lowest, 0 .. 6 a tome, 7 the sword); its phases are called from sm4sh_weapon.c.
bool sm4sh_artr_is(const Sm4shWeaponDef *d);
// R.O.B.'s Gyro (sm4sh_art_gyro.c; claim sm4sh.robot.gyro-shot): made by his fire (0x15F) as its script's flag 0x2100000E goes on; one at a time
bool sm4sh_artg_is(const Sm4shWeaponDef *d);
bool sm4sh_artg_out(const World *w, const Entity *owner);
void sm4sh_artg_fire_tick(World *w, Entity *owner);
void sm4sh_artg_act(World *w, Entity *e);
void sm4sh_artg_move(World *w, Entity *e);
void sm4sh_artg_collide(World *w, Entity *e);
void sm4sh_weapon_box_args(World *w, Entity *e, const f32 *args);   // a Special_Hitbox's 41 script arguments on a weapon
void sm4sh_artr_discard(World *w, Entity *owner, s32 bit);
void sm4sh_artr_act(World *w, Entity *e);
void sm4sh_artr_move(World *w, Entity *e);
void sm4sh_artr_collide(World *w, Entity *e);
f32 sm4sh_artr_spin(const World *w, const Entity *e, f32 alpha);   // its drawn tumble once thrown (radians about the camera axis; claim sm4sh.reflet.discard-spin)
// The captures' articles (sm4sh_art_inhale.c; claims sm4sh.inhale.star-article, sm4sh.yoshi.egg-lay-article): the spat star made as the grabber `g`
// lets `v` go as the star (its speed along the star's direction on that tick), and Egg Lay's egg made as `v` is laid; each stands on its fighter
// and goes when that fighter leaves the star / the egg. Their phases are called from sm4sh_weapon.c.
bool sm4sh_arti_is(const Sm4shWeaponDef *d);
void sm4sh_arti_star_make(World *w, Entity *g, Entity *v, f32 speed);
void sm4sh_arti_egg_make(World *w, Entity *g, Entity *v);
void sm4sh_arti_hat_make(World *w, Entity *g);    // Kirby's copy: his hat on him
void sm4sh_arti_copy_lose(World *w, Entity *g);   // and its loss (a taunt): the star he lets go
// The model folder (fighter/kirby/model/<folder>) of the copy's hat or the whole-body model the copy wears (*whole true: fitkirbydonkey replaces
// his body), by the copied fighter's kind (Kirby's work int 0x100000A4); NULL with no copy or none known. Render-side.
// Kirby in a copy status (his neutral special's past its first, a copy held): the copied fighter's character in the match, else -1
s32 sm4sh_kirby_copy_chr(const World *w, const Entity *kirby);
const char *sm4sh_kirby_copy_model(const World *w, const Entity *kirby, bool *whole);
void sm4sh_arti_act(World *w, Entity *e);
void sm4sh_arti_move(World *w, Entity *e);
void sm4sh_arti_collide(World *w, Entity *e);
// A weapon's motion one frame on: its frame, its status frame, its sound and game scripts (as a ported article's act)
void sm4sh_weapon_advance(World *w, Entity *e);
// Link's bomb (S4ART_LBOMB, the item kind 115; claims sm4sh.link.bomb-*): no MSC of its own, its whole life is the game's code. The pull (his MSC's
// ArticleModule 0x2728 (7)) puts it in his hand; THROW_ITEM_OFFSET in his item throw's motion throws it; its phases are called from sm4sh_weapon.c.
void sm4sh_artl_bomb_pull(World *w, Entity *owner, s32 def);
bool sm4sh_artl_bomb_held(const World *w, const Entity *owner);
// The bomb as drawn (presentation: models.c and the effects' fuse joint, sm4sh_vfx.c): its size and its roll in the screen's plane (radians, + counter-
// clockwise) at `alpha` past the tick, the fuse's tip (joint 4) SM4SH_BOMB_FUSE_Y over its place, turned with it. Claims sm4sh.toonlink.bomb-draw, sm4sh.toonlink.bomb-fx.
void sm4sh_artl_bomb_draw(const World *w, const Entity *e, f32 alpha, f32 *scale, f32 *roll);
#define SM4SH_BOMB_FUSE_Y 6.0F   // (the fuse's tip in the model, FireAM at rest: HaveN, AllN, StringN and FireAM's binds; the two models' differ by 0.03)
u32 sm4sh_artl_item_cmd(const Entity *e);   // the item command word an attack with it in hand makes (the item throw's direction: its global 29)
void sm4sh_artl_bomb_throw(World *w, Entity *owner, f32 dx, f32 dy);
bool sm4sh_artl_bomb_throw_held(World *w, Entity *owner);   // Throw_Item2: from his hand's place
void sm4sh_artl_remove(World *w, Entity *owner, s32 article);   // Remove_Article: Toon Link's caught boomerang
bool sm4sh_artl_bomb_drop(World *w, Entity *owner);   // the Z-drop in the air: no speed, from the hand
void sm4sh_artl_bomb_act(World *w, Entity *e);
void sm4sh_artl_bomb_move(World *w, Entity *e);
void sm4sh_artl_bomb_collide(World *w, Entity *e);
void sm4sh_artl_bomb_resolve(World *w, Entity *e);
// Peach's turnip (S4ART_TURNIP, the item kind 116; claims sm4sh.peach.turnip-*): as Link's bomb, no MSC. Her SpecialLw's GENERATE_ARTICLE(2) pulls it,
// THROW_ITEM_OFFSET in her item throw throws it (true when she held one); its phases are called from sm4sh_weapon.c.
void sm4sh_artp_turnip_pull(World *w, Entity *owner, s32 def);
bool sm4sh_artp_turnip_held(const World *w, const Entity *owner);
bool sm4sh_artp_turnip_throw(World *w, Entity *owner, f32 dx, f32 dy);
bool sm4sh_artp_turnip_drop(World *w, Entity *owner);   // the Z-drop in the air: no speed, from the hand
bool sm4sh_artp_turnip_throw_held(World *w, Entity *owner);   // Throw_Item2: from her hand's place
void sm4sh_artp_turnip_act(World *w, Entity *e);
void sm4sh_artp_turnip_move(World *w, Entity *e);
void sm4sh_artp_turnip_collide(World *w, Entity *e);
void sm4sh_artp_turnip_resolve(World *w, Entity *e);
f32 sm4sh_artp_turnip_damage(f32 power, f32 vx, f32 vy);   // a thrown turnip's damage by its face's power and its speed
// Sheik's Burst Grenade (S4ART_SGRENADE, the item kind 139; claims sm4sh.sheik.grenade-*): as Peach's turnip, no MSC. Her side special's MSC makes
// it (ArticleModule 0x2728 (5)), throws it (ItemModule 7) and pulls it (ArticleModule 0x271A (5)): sm4sh_artsg_sys answers those (true when it did);
// its phases are called from sm4sh_weapon.c
bool sm4sh_artsg_sys(World *w, Entity *owner, u32 id, const u32 *a, u32 n, u32 *ret);
void sm4sh_artsg_act(World *w, Entity *e);
void sm4sh_artsg_move(World *w, Entity *e);
void sm4sh_artsg_collide(World *w, Entity *e);
void sm4sh_artsg_resolve(World *w, Entity *e);
bool sm4sh_artsg_hidden(const Entity *e);   // (presentation: the explosion shows its effect alone)
// An item in the fighter's hand (Link's bomb or Peach's turnip): Wait plays WaitItem, an attack throws it (the common item throw 0x8C)
bool sm4sh_item_held(const World *w, const Entity *owner);
// The item numbering the probe gives the item module's objects (1000 + n; the Metal Blade's and the bomb's ids)
u32 *sm4sh_item_serial(World *w);
// A ported article's place at its owner's hold joint (Sm4shWeaponDef.hold_joint and its offset)
void sm4sh_art_hold_place(World *w, Entity *e, const Entity *owner);
f32 sm4sh_artv_trace_vy(const World *w, const Entity *e);
// Trace export: the tick's items (probes/TRACE.md §2.2).
void sm4sh_trace_items(const World *w, FILE *o);
// The match-wide weapon spawn counter (World.game_ext): the trace's item ids.
u32 *sm4sh_weapon_serial(World *w);
// The stage's floors and blast zone for the articles that move by their own rules (the Pikmin).
bool sm4sh_weapon_floor_cross(World *w, Vec2 a, Vec2 b, f32 *hy);
// The first line of this kind (SM_LINE_*) the segment a -> b crosses: where, and its normal turned back toward a (Pac-Man's Power Pellet)
bool sm4sh_weapon_line_cross(World *w, Vec2 a, Vec2 b, u8 kind, f32 *hx, f32 *hy, f32 *nx, f32 *ny);
// Rosalina's Gravitational Pull (claim sm4sh.rosetta.pull-capture): her SpecialLw's catch box (sys 0x31 0, box kind 0x1D) is up for the status; each
// tick a weapon of another fighter inside it after its move is taken into orbit (sm4sh_weapon.c); her exec takes the box down when the status ends
void sm4sh_grav_box(World *w, Entity *v, bool on);
void sm4sh_grav_exec(World *w, Entity *v);
bool sm4sh_weapon_out_of_blast(World *w, Vec2 p);

// Duck Hunt's duck (claims sm4sh.duckhunt.*): the resident weapon of kind 268 the game keeps for the whole match. Its
// presence, its motion changes at a smash's start and attack, and the place its boxes take 5 ticks into a smash are
// what the traces show of it (the smashes' boxes are the duck's).
void sm4sh_duck_ensure(World *w);                                   // makes the duck of every Duck Hunt that has none
void sm4sh_duck_status(World *w, Entity *fighter, s32 status);      // a smash's start or attack status: the duck's motion restarts
void sm4sh_duck_place(World *w, Entity *fighter, Vec3 pos);         // a smash box got its place: the duck stands there
#define S4_DUCK_BOX_ACTIVE 2   // the last ticks of a box's life it is placed (before them it is unplaced)
void sm4sh_duck_motion(World *w, Entity *fighter, s32 motion);   // the duck's motion from its frame 0 (the clay's shots)
void sm4sh_duck_shot(World *w, Entity *fighter, Vec3 at, bool fire);   // its shot's box at that place for this tick's hits (fire), else hitting nothing
u8 sm4sh_duck_box_life(const World *w, const Entity *fighter, s32 motion);   // a new box's life in ticks (0: an ordinary box)
f32 sm4sh_duck_box_dy(s32 motion, u32 hb_id);   // how far the duck's animation lifts a smash box above the script's height (the forward smash's, measured)
bool sm4sh_duck_box_new(const World *w, const Entity *fighter, Vec3 *out);   // a smash box made this tick, unplaced: where it will stand (presentation)
