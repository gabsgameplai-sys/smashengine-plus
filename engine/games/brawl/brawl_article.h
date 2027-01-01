// brawl_article.h — Brawl's articles (Weapon) on the core projectile interface (sm_article.h;
// ARCHITECTURE §2.1 "Projectile interface"), Fox's first: the blaster (the gun his SpecialN holds) and
// its bullets, and his reflector (SpecialLw).
//
// A Brawl article is a StageObject of its own with the fighters' module set: a status (action) with an
// entry script, a motion (subaction) with a main script, work variables, one kinetic energy, attack
// parts, a team. Its data is the owner's moveset (the data header's extra words; BrawlChar.art), its
// class code is the game's (wnFoxBlasterBullet, ...). Here it is an SM_KIND_ARTICLE entity whose
// game_ext is a BrawlArtExt; it runs through the Brawl module's phases after the fighters:
//   act      the motion's frame advances (Weapon::processUpdate -> StageObject::processUpdate)
//   move     the position integrates its energy
//   collide  the stage check (a bullet meeting a floor or wall), then its scripts: the subaction's,
//            the action's, the concurrent loops (the bullet's life), and its Change Action terms
//   place    its hitboxes (bone 0 = the article's own frame: the offset turned by its direction)
//   detect   a bullet against the fighters: reflectors, shields, hurtboxes (brawl_hit.c's Detect
//            leaves articles to brawl_art_detect_fighter); bullets don't meet each other (no setOff)
//   resolve  a hit or a shield ends it (Weapon::notifyEventCollisionAttackCheck), a reflect turns it
//            and hands it over (Weapon::reflect, reflectSettingTeam; article_take_reflect)
// Claims: brawl.fmt.article, brawl.fox.blaster, brawl.fox.bullet, brawl.fox.reflector (research/brawl).
#pragma once
#include "brawl_game.h"
#include "brawl_enemy.h"
#include "sm_article.h"

extern const ArticleRules kBrawlArticleRules;

// Entity slots a match reserves past its fighters for articles (brawlsim; the frontend's item slots).
#define BRAWL_ARTICLE_SLOTS 16

// Article Frame Speed (10 0C): the owner's article of that index plays its motion at `rate`.
void brawl_art_set_rate(World *w, Entity *owner, u32 index, f32 rate);

// Article code classes (the game's wn* class behind an article kind)
enum {
    BRAWL_ARTC_NONE, BRAWL_ARTC_BLASTER, BRAWL_ARTC_BULLET, BRAWL_ARTC_ILLUSION,
    // Pikachu: Thunder Jolt's ball (wnPikachuThunderJolt, kind 9) and its run along the floor (wnPikachuThunderJolt2, 10),
    // Thunder's cloud (wnPikachuCloud, 12) and bolt (wnPikachuThunder, 11)
    BRAWL_ARTC_JOLT, BRAWL_ARTC_JOLT2, BRAWL_ARTC_CLOUD, BRAWL_ARTC_BOLT,
    // Mario and Luigi: the Cape's article (wn kind 1: no body, it lives with the status), the fireball (kind 0), F.L.U.D.D.
    // (kind 2) and its water drops (kind 72)
    BRAWL_ARTC_CAPE, BRAWL_ARTC_FIREBALL, BRAWL_ARTC_FLUDD, BRAWL_ARTC_WATER,
    // The tethers (Link's and Toon Link's Clawshot, wnLinkHookshot kind 110; Samus's Grapple Beam, kind 132): the hook that
    // carries the grab's catch node out, and wnSimple (kind 133: the hook's head, model only; no id and not traced)
    BRAWL_ARTC_HOOKSHOT, BRAWL_ARTC_SIMPLE,
    // Snake's weapons (brawl_art_snake.c): the mortar (wnSnakeTrenchMortar, kind 19) and its shell (20), the RPG-7 (21), the mine
    // (22), the Cypher (23), C4 (24) and its remote (25), the Nikita launcher (28) and its missile (29)
    BRAWL_ARTC_MORTAR, BRAWL_ARTC_SHELL, BRAWL_ARTC_RPG, BRAWL_ARTC_MINE, BRAWL_ARTC_CYPHER, BRAWL_ARTC_C4, BRAWL_ARTC_C4SW,
    BRAWL_ARTC_NIKITA, BRAWL_ARTC_MISSILE,
    // Snake's Hand Grenade (a BaseItem in the game; the probe's kind 1000 + 89): made by his Generate Article 13
    BRAWL_ARTC_GRENADE,
    // Snake's cardboard box (the taunt's: a BaseItem in the game, the probe's kind 1000 + 83): made by his Appeal's Generate Article 14
    BRAWL_ARTC_BOX,
    // Ike's Aether sword (wnIkeSword, kind 58): made by the first of Aether's statuses at the hand, then spinning where it was thrown
    BRAWL_ARTC_IKESWORD,
    // Zero Suit Samus (brawl_ft_zss.c): the Paralyzer gun (wnSZerosuitParalyzer, kind 98), the Plasma Whip (wnSZerosuitWhip, 65) and the
    // entrance armor (wnSZerosuitArmor, 66); her shot (wnSZerosuitParalyzerBullet, 64) is a BRAWL_ARTC_BULLET
    BRAWL_ARTC_ZGUN, BRAWL_ARTC_ZWHIP, BRAWL_ARTC_ZARMOR,
    // Ness and Lucas (brawl_art_pk.c): PK Flash / PK Freeze (wnNessPKFlash, kind 102; Lucas 77), PK Fire (103; 78), PK Thunder's head (104;
    // 79) and its trail (105; 80), Ness's yo-yo (107) and its head (108), Lucas's Rope Snake (wnLucasHimohebi, 82)
    BRAWL_ARTC_PKFLASH, BRAWL_ARTC_PKFIRE, BRAWL_ARTC_PKTHUNDER, BRAWL_ARTC_PKTRAIL, BRAWL_ARTC_YOYO, BRAWL_ARTC_YOYOHEAD,
    BRAWL_ARTC_HIMOHEBI,
    // Pit (brawl_art_pit.c): the bow (wnPitBow, kind 90: held by his hand, no body) and Palutena's arrow (wnPitBowArrow, 91)
    BRAWL_ARTC_PITBOW, BRAWL_ARTC_ARROW,
    // Bowser's Fire Breath flame (wnKoopaBreath, kind 115; brawl_ft_koopa.c)
    BRAWL_ARTC_KBREATH,
    // Samus (brawl_art_samus.c): the Charge Shot (wnSamusCShot, kind 83), the Bomb (84), the homing Missile (85) and the Super Missile (89)
    BRAWL_ARTC_SCSHOT, BRAWL_ARTC_SBOMB, BRAWL_ARTC_SMISSILE, BRAWL_ARTC_SSMISSILE,
    // ... and the arm cannon her side taunt spins (wnSamusGun, kind 88; article 5), held on her cannon node while the Model Changer hides her own
    BRAWL_ARTC_SGUN,
    // Yoshi (brawl_art_yoshi.c): the egg (wnYoshiTamago, kind 60), thrown or the Egg Lay's shell
    BRAWL_ARTC_TAMAGO,
    // ... and the Yoshi Bomb's stars (wnYoshiStar, kind 59)
    BRAWL_ARTC_STAR,
    // Link (brawl_art_link.c): the bow (wnLinkBow, kind 4), its arrow (wnLinkBowArrow, 5), the boomerang (wnLinkBoomerang, 3) and the Remote
    // Bomb (an item, the probe's 1000 + itKind 85)
    BRAWL_ARTC_LBOW, BRAWL_ARTC_LARROW, BRAWL_ARTC_BOOMERANG, BRAWL_ARTC_BOMB,
    // King Dedede (brawl_art_dedede.c): the Super Dedede Jump's stars (wnDededeStar, kind 49), the Inhale's spat star (wnDededeStarmissile, 53)
    // and the Waddle Dee / Doo of the Waddle Dee Toss (kind 51 / 52)
    BRAWL_ARTC_DSTAR, BRAWL_ARTC_DSMISSILE, BRAWL_ARTC_DWADDLE, BRAWL_ARTC_DBEAM, BRAWL_ARTC_DJET,
    // Kirby (brawl_art_kirby.c): the star a spat or swallowed fighter flies in (wnKirbyStarMissile, kind 8)
    BRAWL_ARTC_KSTAR,
    // ... and Final Cutter's beam along the floor (wnKirbyFinalCutter, kind 7; article 1)
    BRAWL_ARTC_KCUTTER,
    // ... and the Pikmin his Olimar ability plucks and throws (wnKirbyPikmin, kind 150)
    BRAWL_ARTC_KPIKMIN,
    // Wario's bike (wnWarioBike, kind 96; brawl_art_wario.c)
    BRAWL_ARTC_WBIKE,
    // Peach (brawl_art_peach.c): the Parasol's umbrella (wnPeachUmbrella, kind 92), Toad (wnPeachKinopio, 93) and his spores (wnPeachKinopioSpore, 94)
    BRAWL_ARTC_PUMBRELLA, BRAWL_ARTC_PKINOPIO, BRAWL_ARTC_PSPORE,
    // ... and the Vegetable's turnip, an item (the probe's kind 1086)
    BRAWL_ARTC_TURNIP,
    // Zelda's Din's Fire (brawl_art_zelda.c): the flying fire (wnZeldaDein, kind 41) and its burst (wnZeldaDeinS, kind 42)
    BRAWL_ARTC_ZDEIN, BRAWL_ARTC_ZBANG,
    // Diddy Kong (brawl_art_diddy.c): the Peanut Popgun held in his hand (wnDiddyGun, kind 54), the peanut it fires (an item, the probe's 1000 + itKind 84),
    // the Banana Peel (an item, itKind 2) and the rocketbarrel that falls and bursts when the Boost hits a surface (wnDiddyBarrelJet)
    BRAWL_ARTC_DGUN, BRAWL_ARTC_DPEANUT, BRAWL_ARTC_DBANANA, BRAWL_ARTC_DBARREL,
    // Sheik's articles (brawl_art_sheik.c): the needle (wnSheikNeedle, kind 68), the needle in her hand (69), the Chain (wnSheikIronWire, 70) and the Vanish's smoke (wnSheikFusin, 71)
    BRAWL_ARTC_SNEEDLE, BRAWL_ARTC_SHAVE, BRAWL_ARTC_SWIRE, BRAWL_ARTC_SFUSIN,
    // Lucario's Aura Sphere (wnLucarioAuraBall, kind 99; brawl_art_lucario.c) and the burst of his Force Palm (wnLucarioQigong, kind 100)
    BRAWL_ARTC_LBALL, BRAWL_ARTC_LQIG,
    // Mr. Game & Watch (brawl_art_gnw.c): the Chef's food (wnGameWatchSausage, kind 117) and his model-only props (the fire rescuers 118,
    // the parachute 119, the Judge's panel 120, the Oil Panic's spill 121, the attacks' props 123)
    BRAWL_ARTC_GFOOD, BRAWL_ARTC_GPROP,
    // Sonic's spring (wnSonicGimmickJump)
    BRAWL_ARTC_SPRING,
    // Olimar (brawl_art_pikmin.c): a Pikmin (wnPikminPikmin, kind 67) and his Pikmin Chain (wnPikminChain, kind 144)
    BRAWL_ARTC_PIKMIN, BRAWL_ARTC_PCHAIN,
    // The Pokemon Trainer's Pokemon (brawl_art_poke.c): Ivysaur's Razor Leaf (wnPokeFushigisouLeafCutter, kind 73), Bullet Seed (wnPokeFushigisouSeed, 74) and Vine Whip
    // (wnPokeFushigisouVine, 75); Charizard's rocks (wnPokeLizardonRock and RockStone). Squirtle's drops are BRAWL_ARTC_WATER's class; Charizard's flame BRAWL_ARTC_KBREATH's
    BRAWL_ARTC_PLEAF, BRAWL_ARTC_PSEED, BRAWL_ARTC_PVINE, BRAWL_ARTC_PROCK, BRAWL_ARTC_PSTONE,
    // ... and the Trainer's ball (wnPokeTrainerMBall, kind 16: the start, a Pokemon Change, a KO; brawl_art_poke.c brawl_pkball_*)
    BRAWL_ARTC_PBALL,
    // R.O.B. (brawl_art_rob.c): the Robo Beam (wnRobotBeam, kind 46)
    BRAWL_ARTC_RBEAM,
    // ... the Gyro's models (wnRobotGyro..., kinds 45 and 47: made by SpecialLwStart, no body) and the Gyro itself (an item, the probe's 1000 + itKind 87)
    BRAWL_ARTC_RGYROH, BRAWL_ARTC_RGYROT, BRAWL_ARTC_RGYRO,
    // The Ice Climbers' Ice Shot (wnPopoIceShot, kind 109; brawl_art_popo.c)
    BRAWL_ARTC_ICESHOT,
    // ... and the Blizzard's ice (wnPopoBlizzard, kind 101)
    BRAWL_ARTC_BLIZZARD,
    // ... and the Belay's rope (wnPopoRubber, kind 151)
    BRAWL_ARTC_ROPE,
    // The Pokemon Trainer himself (brawl_art_poke.c brawl_trainer_*; claim brawl.pokemon.trainer-body): an article with no hitbox, a body in the background
    BRAWL_ARTC_TRAINER,
    // The Subspace Emissary's enemies (brawl_art_enemy.c, brawl_enemy.h; claims brawl.enemy.*): a walking enemy with its own sim core in BrawlArtExt.en, hit through a
    // hittable piece, hitting fighters of every game as an article does. Debug-spawned only (`--pve-enemy`).
    BRAWL_ARTC_ENEMY,
    // Food (itKind 64, the probe's 1064; brawl_art_food.c, claims brawl.item.food*): a picture item eaten as it is taken up. Mr. Game & Watch's Judge 7 drops an apple
    BRAWL_ARTC_FOOD,
};

#define BRAWL_ART_LOCAL_TERMS 12   // (the Waddle minions' walk has eight)

// An article's runtime state (Entity.game_ext of an SM_KIND_ARTICLE Brawl entity). POD.
typedef struct BrawlArtExt {
    CharId chr;                     // the character whose moveset holds its data (its spawner's)
    u8 index;                       // its article index there (BrawlChar.art)
    u8 code;                        // BRAWL_ARTC_*
    s32 status, prev_status;        // action (-1 none)
    s32 motion;                     // subaction (-1 none)
    f32 frame, rate;                // the motion's frame and rate
    f32 speed[2];                   // its energy (soKineticEnergyNormal), units / frame
    f32 atk_mul;                    // the attack power multiplier (a reflector's; Weapon::setAttackPowerMulPattern)
    f32 pow_mul;                    // its owner's staleness when it was made (BrawlExt.pow_mul)
    f32 hist[4][2];                 // the afterimage: its fighter's last positions, newest first (ftFox's PostureInfo
    u8 nhist;                       // array of 4, held here by the first afterimage of the dash)
    u32 owner_status;               // the owner's status when it was generated (the blaster ends with it)
    // threads: e->scripts[0] the subaction's main, [1] the action's, [2..] concurrent loops
    u8 loop_id[SM_SCRIPT_THREADS_MAX];
    u32 loop_body[SM_SCRIPT_THREADS_MAX];
    ScriptId loop_script[SM_SCRIPT_THREADS_MAX];
    // the action's Change Action terms (02 01): the op's word and its thread's script
    struct { ScriptId script; u16 pc, extra[3]; u8 nextra; s8 id; u8 off; } lterm[BRAWL_ART_LOCAL_TERMS];   // (extra: the 02 04 Additional Requirement ops that follow it; id >= 0: a Change Action Status term, `off` while disabled)
    u8 nlterms;
    u8 fresh;                       // made during this frame: its act and move already passed
    u8 remove;                      // 0C 05 (deactivate): it goes at the end of this frame's step
    u8 visible;
    u8 stage;                       // it met the stage this frame (requirement 0x0C)
    u8 hit;                         // its hitbox hit or was stopped this frame (it ends in Resolve)
    u8 connected;                   // its hitbox connected (requirement 0x0B: the water ends its flight, other articles don't)
    u8 aim_on;                      // F.L.U.D.D.: its nozzle's aim is in force (fludd_aim ran in the Shoot action)
    // the fireball's and the water's energy: its acceleration (gravity), the normal of the surface it touched this frame
    // (Ground.getTouchNormal) and its model's scale (Model.setScale)
    f32 accel[2];
    u8 shell;                       // Yoshi's egg: the Egg Lay's shell around a fighter (not a thrown egg)
    u8 detached;                    // Snake's weapons: ejected (Article Event 02): out of its fighter's hands, Remove Article misses it
    u8 ftype;                       // King Dedede's Waddle minions: the kind (0 Dee, 1 Doo, 2 Gordo; the def is art[index + ftype])
    u8 kc;                          // Kirby's copy ability's article: the donor's ftKind + 1 (the def is the ability's slot, art[index + ftype], brawl_kcopy.h; its files the donor's)
    u8 sync_owner;                  // made by Generate Article (id, true): it goes when its owner leaves owner_status (Weapon::setSyncOwnerStatus)
    f32 root[3][3];                 // the Cypher: its model's root as the hand left it at the release (root_set)
    u8 root_set;
    f32 c4h[2][3];                  // Snake's C4 before it is thrown: where the hand put it this update and the one before
    s32 link;                       // Snake's C4 stuck on a fighter: his handle, the bone and the C4's place in the bone's space
    s16 link_bone;
    f32 link_off[3];
    s8 req_status;                  // Snake's C4: a status 'Set Remote Article SubAction' (08) asked for, taken at the start of its next update (-1 none)
    f32 gspeed;                     // Snake's weapons: the gravity energy's y speed (the energy the trace's vel doesn't show)
    f32 touch_n[2];
    f32 scale;
    // Ness's and Lucas's articles (brawl_art_pk.c): the weapon's energies (id 0 a soKineticEnergyNormal, id 2 a wnKineticEnergyGravity: speed,
    // acceleration, fall limit; bit 0 / 2 of en_on say which are on) and whether the floor was touched this frame
    BrawlEnergy mo;
    f32 gy[3];
    u8 en_on, touch_floor, hb_renew;
    u8 _pad5;
    // PK Thunder's trail: the article it follows (an entity handle, -1 the head), and its own last three positions with their ticks
    s32 pk_parent;
    f32 pk_hist[3][2];
    s32 pk_htick[3];
    // F.L.U.D.D. hangs on its owner's bone as the frame's update left it (before the owner's script changed its motion), and where
    // the owner stood then (art_pose_at)
    Mat43 hip;
    Vec3 hip_owner;
    u8 hip_ok;
    u8 _pad3[3];
    s16 hitlag, hl_pend;            // the Plasma Whip's own hitlag (its hit freezes it, not its fighter) and the one this frame's hit asked for
    // an article script's Switch (Lucario's Aura Sphere picks its subaction by the charge level): the value and whether a case ran, by thread
    s32 switch_value[SM_SCRIPT_THREADS_MAX];
    u8 switch_done[SM_SCRIPT_THREADS_MAX];
    f32 kb_add;                     // Attack.setReactionAdd: added to its hitboxes' base knockback (the water: 35 x the charge)
    // the model's turn about its own x (Posture.setRot x, degrees: Thunder Jolt's run stands on its floor's normal), and
    // whether it stands on the stage (the trace's "ground": the bolt once it has met a floor or its fighter)
    f32 rot_x;
    u8 ground;
    u8 wall;                        // King Dedede's Waddle minions: a wall met this frame in the walk (Ground.isTouch(6)); brawl_art_dedede.c
    u8 _pad2[2];
    // the article that made it (its founder: the bolt's cloud), as an entity handle; -1 none
    s32 founder;
    // work variables (Weapon::Instance::Work: LA-Basic 0 founder, 3 Init_Life, 4 Life)
    s32 la_int[20];
    f32 la_float[8];
    u32 la_bit;
    s32 ra_int[12];
    f32 ra_float[12];
    u32 ra_bit;
    // Wario's bike (brawl_art_wario.c): its fighter's task handle once ridden, the kinetic energy of the gravity unit
    s32 wb_rider;
    u8 wb_air, wb_hb_on;
    Hitbox wb_hb;   // the attack saved while the speed is under the attack's
    // Sheik's Chain (brawl_ft_sheik.c, divergence brawl.sheik.chain-rope): the rope's seven nodes in world space and the tick before's, the ticks of its status, the ticks
    // it has been out, its status when counted, whether the first update has put the nodes in her hand, whether it touched the floor last tick
    f32 ch_node[7][2], ch_prev[7][2], ch_ha[2], ch_hap[2];   // (ch_ha: the hand bone's z axis in the plane, which the first hitbox point sits 0.5 along)
    s32 ch_n, ch_age;
    u8 ch_ast, ch_init, ch_touch, ch_thok;
    f32 ch_th, ch_om, ch_mix;   // the circled stick (brawl_ft_sheik.c chain_circle): its last angle, its smoothed turn a tick, how far the rope is the baked shape
    // Olimar's Pikmin (brawl_art_pikmin*.c): the kinetic type in force (32..57; 0 none), the colour (0 red, 1 yellow, 2 blue, 3 white, 4 purple)
    u8 pk_kin, pk_color, pk_hit;
    s32 pk_vic;                     // the victim it clings to (an entity handle, -1 none), the hurt part and its bone
    s16 pk_part, pk_bone;
    f32 pk_clat;                    // the clatter that shakes it off its victim (frames left)
    u8 j_status;                    // the jostle (brawl_jostle.c) as a fighter's: its status takes part (status data word 3 bit 1), the layer it registered on, the speed index,
    s8 j_layer;                     // the push the last pass left and the depth
    u8 j_idx;
    f32 j_disp, j_z;
    u32 pk_latch;                   // the tick + 1 it clung to its victim in
    f32 pk_wind[2];                 // the wind energy's speed (en_on bit 16): the launch of a Pikmin that was hit, braked 0.05 a tick along itself (claim brawl.pikmin.hurt)
    f32 pk_tr[2];                   // the translation of its motion's first bone it has been moved by (kinetic type 45)
    u32 pk_cmd;                     // the tick + 1 its owner asked it for a status in (that tick's scripts, loops and terms already ran in the change itself)
    // a thread's pending runs of subaction-change terms (04 01 / 02 / 03; per thread 1 + the pc of up to three runs, 0 none): its next Loop Rest holds until one holds
    u16 mterm_pc[8][3];
    u8 waited;                      // by thread: it rested on a pending term since its last Loop Rest (the yield after the rest is then skipped)
    // A Subspace Emissary enemy (BRAWL_ARTC_ENEMY, brawl_art_enemy.c): its sim core, the enemy kind (23 the Primid), its hittable piece's slot (-1 none)
    BrawlEnemy en;
    s8 en_piece;
    u8 en_kind;
} BrawlArtExt;
// The article's gfx thread (the graphic-effect events of its subaction) runs on this script thread; the concurrent loops use 2..5.
#define BRAWL_ART_GFX_THREAD 6
// Its sfx thread (the sound events of the subaction: a minion's hop, a beam's hum; claim brawl.sound.article-own-sfx) runs on this one.
#define BRAWL_ART_SFX_THREAD 7
_Static_assert(sizeof(BrawlArtExt) <= sizeof(((Entity *)0)->game_ext), "BrawlArtExt too big for Entity.game_ext");
static inline BrawlArtExt *brawl_art(Entity *e) { return (BrawlArtExt *)e->game_ext; }
static inline const BrawlArtExt *brawl_cart(const Entity *e) { return (const BrawlArtExt *)e->game_ext; }

// Drawing (render-side, claim brawl.art.draw): the article's bones in world space as its model has them (index = MDL0 bone),
// and which model it draws (the character kind, the Etc ARC group, F.L.U.D.D.'s costume-file flag) at what scale; false when
// it has no model or is hidden.
u32 brawl_art_pose(const World *w, const Entity *a, Mat43 *out);
bool brawl_art_unplaced(const World *w, const Entity *a);
// Samus's Grapple Beam (its 83-bone chain is stretched along x to span the beam): effects that ride its nodes take their place, not the stretch (claim brawl.samus.gbeam-effect)
bool brawl_art_is_gbeam(const World *w, const Entity *a);
// Snake's Remote Missile: its root turns with its heading, so the effects on its node 0 take that node's pose, not the article's place (claim brawl.snake.missile-draw)
bool brawl_art_is_nikita_missile(const World *w, const Entity *a);
// The fighter's model is constrained to its tether grab's article (the Clawshot, the Grapple Beam, the Plasma Whip, the Rope Snake), so its head
// cursor goes over its rough position instead of its ground shape (ftExternalValueAccesser::getCursorPos; claim brawl.hud.tag-constraint). Read only.
bool brawl_cursor_constrained(const World *w, const Entity *e);
u32 brawl_kirby_prop(const World *w, const Entity *k, s32 *idx, s32 *group, Mat43 *out);   // Kirby's Hammer head / Stone body (its Etc group), as drawn
f32 brawl_art_material_frame(const World *w, const Entity *a);
s32 brawl_art_held_needles(const World *w, const Entity *a);
bool brawl_art_node_shown(const World *w, const Entity *a, u32 node);
s32 brawl_art_flash_owner(const World *w, const Entity *a);   // the fighter whose flash overlay the article's model takes (Meta Knight's mantle), or -1
bool brawl_art_draw_shift(const World *w, const Entity *a, Vec3 *delta, f32 *roll, f32 *len);   // (a clinging Pikmin: its model rides the victim's part; *len > 0: stretched to that length along its up axis)
s32 brawl_art_digit(const World *w, const Entity *a);
bool brawl_art_shown(const World *w, const Entity *a);
bool brawl_art_draw_info(const World *w, const Entity *a, s32 *kind, s32 *group, bool *costume, f32 *scale);

// The Pokemon Trainer's props as the render draws them (brawl_art_poke.c): the Trainer himself (what 0: subaction 462.., frame, yaw in degrees) and his ball
// (what 1: state 0..6, frame), at `pos`, of the player `port`. False for any other article.
typedef struct BrawlPokeProp { s32 what, port, sub, state; f32 frame, yaw; Vec3 pos; } BrawlPokeProp;
bool brawl_poke_prop(const World *w, const Entity *a, BrawlPokeProp *out);

// Ness's and Lucas's PSI articles (brawl_art_pk.c; claims brawl.pk.*)
bool brawl_pk_code(u8 code);
bool brawl_samus_code(u8 code);
void brawl_pk_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
bool brawl_pk_move(World *w, Entity *a);
void brawl_pk_stage(World *w, Entity *a);
void brawl_pk_after_scripts(World *w, Entity *a);
bool brawl_pk_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v);
void brawl_pk_status(World *w, Entity *a, s32 status);
void brawl_pk_eject(World *w, Entity *owner, u32 index, s32 arg);
void brawl_pk_contact(World *w, Entity *a, Entity *vic, int kind);
void brawl_pk_removed(World *w, Entity *a);
void brawl_pk_resolve(World *w, Entity *a);
// Ness's smash attacks' yo-yo: made by Attack_Lw4_Start / Attack_Hi4_Start (lw: the down smash), taken up by Attack_Lw4 / Attack_Hi4
void brawl_pk_yoyo_make(World *w, Entity *owner, bool lw);
void brawl_pk_yoyo_takeup(World *w, Entity *owner);
// How much of its hitboxes' sizes the article's contact tests use (claim brawl.pk.hit-scale)
f32 brawl_pk_hit_scale(const World *w, const Entity *a);
void brawl_pk_energy(World *w, Entity *a, u32 code, u32 id);

// Match-wide Brawl state (World.game_ext[SM_GAME_BRAWL]).
typedef struct BrawlWorld {
    u32 article_serial;             // articles generated so far: the next one's id (the probe counts
                                    // Weapon::activate the same way, the entrance's wnSimple left out)
    u32 item_serial;                // items made so far (Snake's grenades: BaseItem::activate)
    u32 spawn_seq;                  // R.O.B.'s articles and Gyros made so far: the probe lists them in the order they were made (BrawlArtExt.la_int[11])
    // The Subspace Army waves (brawl_pve_step; research/brawl/subspace.md section 30)
    u8 pve_phase;                   // 0 not begun, 1 the break before a wave, 2 a wave in play
    u8 pve_wave;                    // the wave in play or last played (1 on; saturates at 255)
    u16 pve_left;                   // enemies of the wave still to come
    u16 pve_spawned;                // enemies made in the match: each one's index (its own random stream)
    u16 pve_waves_cleared;          // waves whose enemies were all defeated
    u32 pve_at;                     // the tick the next wave / next enemy / the wave's give-up comes
    u8 _pad[6];
} BrawlWorld;
_Static_assert(sizeof(BrawlWorld) <= sizeof(((World *)0)->game_ext[0]), "BrawlWorld too big");
static inline BrawlWorld *brawl_world(World *w) { return (BrawlWorld *)w->game_ext[SM_GAME_BRAWL]; }

// --- data (match setup) ------------------------------------------------------------------------------
typedef struct BrawlFighterData BrawlFighterData;
typedef struct BrawlMoveset BrawlMoveset;
// The fighter's articles, own constants and reflector from its moveset. `translate` makes a script.
// Kirby's copy abilities: the donor's article definition with the scripts and constants of the article struct at `v` of a copy file's moveset
void brawl_article_def_override(BrawlArticleDef *d, const BrawlMoveset *ms, const DataArena *a, DataAddr v, const char *tag,
                                ScriptId (*translate)(const BrawlMoveset *ms, DataAddr at, const char *name, void *user), void *user);
// ... with the subaction tables (main, gfx, sfx) and their count given (a struct with a table per kind: Kirby's Pikmin's colours)
void brawl_article_def_override_ex(BrawlArticleDef *d, const BrawlMoveset *ms, const DataArena *a, DataAddr v, const char *tag,
                                   ScriptId (*translate)(const BrawlMoveset *ms, DataAddr at, const char *name, void *user), void *user,
                                   DataAddr smain, DataAddr sgfx, DataAddr ssfx, u32 ns);
void brawl_articles_load(BrawlChar *c, const BrawlFighterData *f, const DataArena *a,
                         ScriptId (*translate)(const BrawlMoveset *ms, DataAddr at, const char *name, void *user),
                         void *user);
// The articles' models and motions (brawl_files.h BrawlArtFiles, by each article's id): their skeletons into `arena`,
// their CHR0s as clips of `a` (BrawlArticleDef.skel / .clip). After brawl_articles_load.
typedef struct BrawlFs BrawlFs;
typedef struct BrawlFighterFiles BrawlFighterFiles;
void brawl_articles_load_models(BrawlChar *c, MatchAssets *a, DataArena *arena, const BrawlFs *fs,
                                const BrawlFighterFiles *ff);

// The tether tip (claim brawl.tether.tip): where the grabber's catch node (ThrowN) is while its hook is out, in the world;
// false when no hook is out (the node is then where its pose has it). `age`: the frames the catch box on the node has been out
// (Samus's tip is a table by them), -1 for none.
bool brawl_art_tether_tip(const World *w, const Entity *g, s32 age, Vec3 *tip);
// the scale of a Charge Shot's effect (it grows with the charge); false for any other article
bool brawl_samus_cshot_scale(const World *w, const Entity *a, f32 *scale);
bool brawl_zelda_fx_scale(const World *w, const Entity *a, f32 *scale);
// How far past its hitbox's size an attacker's hitbox reaches in a reflector, absorber, shield or counter test: Din's Fire's burst its posture scale, 1 else
f32 brawl_zelda_reach_scale(const Entity *atk);
// The Z-air hitbox on the tether's tip (AirCatch 0x7F: Samus's beam, Link's and Toon Link's Clawshot) when `bone` is the one it rides
bool brawl_air_tether_tip(const World *w, const Entity *e, s32 bone, Vec3 *p);
// Zero Suit Samus's (brawl_ft_zss.c), which brawl_art_tether_tip asks for her
bool brawl_zss_tip(const World *w, const Entity *g, s32 age, Vec3 *tip);
s32 brawl_zss_pull_frames(const Entity *g);
f32 brawl_zss_whip_pull_frame(const Entity *g);

// --- the fighter side ----------------------------------------------------------------------------------
// PSA 10 xx on a fighter: 10 00 Generate Article (index), 10 05 visibility; `pr` the op's pairs.
void brawl_psa_article(World *w, Entity *e, u32 ev, const u32 *pr, u32 np);
// A fighter changed status: its articles that end with it go (the blaster).
void brawl_art_owner_status(World *w, Entity *e, s32 status);
// The fighter's reflector this frame: on in its reflector statuses, placed on its bone (Place).
void brawl_reflector_place(World *w, Entity *e, const Mat43 *m, u32 nb);
// The lr a hit by this article gives its victim (it faces the way the article came from), 0 when the hit's
// position decides (not a Brawl article of ours).
f32 brawl_art_damage_lr(const World *w, const Entity *a, const Entity *victim);
// Requirement 0x1C, "Article Available" (index): another of the fighter's articles of that index may be made. Thunder's
// cloud is one at a time (the second Thunder of the probe's scenarios never overlaps it); the rest aren't limited
// (claim brawl.req.article-available, unverified).
bool brawl_art_available(const World *w, const Entity *e, s32 index);
// Requirements 0x15 (the fighter's article of that index exists) and 0x18 (Snake's: it is in the state the second value asks)
bool brawl_art_exists(const World *w, const Entity *e, s32 index);
bool brawl_art_state_req(const World *w, const Entity *e, s32 index, s32 value);
// Thunder (Pikachu's cloud and bolts; claim brawl.pikachu.thunder), for its uniq processes (brawl_ft_pikachu.c):
// SpecialThunder's catch check with the fighter's node 24 (true: a bolt of its cloud meets it, and the bolts from that
// one on stop there), SpecialThunderHit's per-frame stop height, and the cloud going when the hit ends.
bool brawl_art_thunder_catch(World *w, Entity *e, Vec3 node);
void brawl_art_thunder_stop(World *w, Entity *e, f32 y);
void brawl_art_thunder_end(World *w, Entity *e);

// Mario (brawl_ft_mario.c): Article.removeExist(index), the owner's article of that index goes (the Cape at the end of
// SpecialS), and F.L.U.D.D.'s charge ratio set on its article (LA-Float 1, the water's size and speed).
void brawl_art_remove_index(World *w, Entity *owner, u32 index);
u32 brawl_art_active_num(World *w, const Entity *owner, u32 index);   // (the owner's articles of that index that are out, shot ones included)
void brawl_art_fludd_charge(World *w, Entity *owner, f32 ratio);

// --- the article's phases (brawl_game.c / brawl_hit.c dispatch SM_KIND_ARTICLE entities here) ---------
void brawl_art_act(World *w, Entity *e);
void brawl_art_move(World *w, Entity *e);
void brawl_art_collide(World *w, Entity *e);
void brawl_art_collide_fresh(World *w, Entity *owner);   // the articles the owner's status change just made, in the hit phase
void brawl_art_place(World *w, Entity *e);
// A fighter as the victim of every live article (in spawn order): reflector, shield, hurtboxes.
void brawl_art_detect_fighter(World *w, Entity *vic);
void brawl_art_detect_items(World *w, Entity *vic);
void brawl_art_detect_fresh(World *w, Entity *vic);
void brawl_art_detect_minion(World *w, Entity *minion);   // the Doo's beams against one of his other minions
void brawl_art_detect_iceshot(World *w, Entity *ice);      // the other team's weapons against an Ice Shot's hit area
// The boundary (sm_xhit.h): a bullet described on another game's fighter, and what came back for it.
u32 brawl_art_xg_out(World *w, const Entity *a, const Entity *t, XHit *out);
void brawl_art_xg_back(World *w, Entity *a, const XHit *h, const XHitResult *r);
void brawl_art_resolve(World *w, Entity *e);
void brawl_art_late(World *w, Entity *e);

// The Subspace Emissary's enemies (brawl_art_enemy.c; research/brawl/subspace.md). A match holds the data of up to BEN_KINDS kinds (BrawlEnemySet at BRAWL_WORD_ENEMY).
// brawl_enemy_data: the first kind's BrawlEnemyData (NULL: none built); brawl_enemy_data_of: the kind's (NULL: not in the match); brawl_enemy_edata: an enemy entity's own.
// brawl_enemy_make: an enemy of `kind` at (x, y) in Brawl units, with its hittable piece; `index` numbers it for its own random stream. brawl_enemy_view: its pose for drawing.
bool brawl_enemy_code(u8 code);
const BrawlEnemyData *brawl_enemy_data(const World *w);
const BrawlEnemyData *brawl_enemy_data_of(const World *w, s32 kind);
const BrawlEnemyData *brawl_enemy_edata(const World *w, const Entity *a);
// the debug spawn: `count` enemies around the fighters at the match's start from a kind list (brawl_enemy.h, BEN_KINDS bytes): taken in turn, or with `draw` each enemy's
// kind drawn from the list (ben_draw: the match seed, `draw_seed` and its number). `made` (count entries, or NULL) gets each enemy's kind, -1 where none was made.
// The Subspace Army mode (MatchRules.pve; GameModule.pve_step): waves of enemies from brawl_pve_pool's kinds, once a tick of play. brawl_pve_pool fills a kind list (BEN_KINDS bytes,
// brawl_enemy.h) with every kind the waves can draw (the match's assets must hold them); brawl_pve_wave: the wave in play (0 none yet), `cleared` (or NULL) how many were cleared.
void brawl_pve_step(World *w);
u32 brawl_pve_pool(u8 *list);
s32 brawl_pve_wave(const World *w, s32 *cleared, s32 *live);
// The Tabuu fight (MatchRules.pve SM_PVE_TABUU): NONE in any other match; FIGHT while he has hit points; DEFEATED while his defeat plays out; OVER once it has (the players
// won). `hp` / `hp_max` (or NULL): his hit points left and at the start (the HUD's bar), 0 without him.
enum { BRAWL_BOSS_NONE, BRAWL_BOSS_FIGHT, BRAWL_BOSS_DEFEATED, BRAWL_BOSS_OVER };
s32 brawl_boss_phase(const World *w, f32 *hp, f32 *hp_max);
// The boss's enemy kind in that fight (his gauge's icon and name: app/hud_sse.c), -1 none. Read only.
s32 brawl_boss_kind(const World *w);
s32 brawl_enemies_spawn(World *w, const u8 *kinds, s32 count, bool draw, u32 draw_seed, s32 *made);
Entity *brawl_enemy_make(World *w, s32 kind, f32 x, f32 y, bool facing_right, u32 index);
Entity *brawl_enemy_make_on_path(World *w, s32 kind, f32 x, f32 y, bool facing_right, u32 index);   // a flier set to fly its motion path (the Paratroopa's status 5)
// CopyBirth (65 17, brawl_enemy_psa.c): a copy of `maker`'s kind made at (x, y), linked to it, one generation on, in status `st` and attached to it until that status ends
Entity *brawl_enemy_copy(World *w, Entity *maker, f32 x, f32 y, s32 st);
void brawl_enemy_act(World *w, Entity *a);
// Its bones as drawn (render side: the model and motions are the frontend's, which sets the hook; its effects on bones read them, brawl_vfx.c): `out` model to
// world, one per bone of its model; the count, 0 without the hook or when it isn't drawn.
typedef u32 (*BrawlEnemyPoseFn)(const World *w, const Entity *e, Mat43 *out, u32 max);
void brawl_enemy_set_pose_fn(BrawlEnemyPoseFn fn);
u32 brawl_enemy_pose(const World *w, const Entity *e, Mat43 *out, u32 max);
void brawl_enemy_resolve(World *w, Entity *a);
bool brawl_enemy_view(const World *w, const Entity *a, s32 *kind, s32 *sub, f32 *frame, Vec3 *pos, bool *right);
// An enemy with posed hurt parts (Tabuu): their bounding box this frame (Brawl units), for the cameras. false: none posed.
bool brawl_enemy_extent(const Entity *a, Vec2 *lo, Vec2 *hi);
// Its model's orientation for drawing (brawl_enemy_orient: the facing and the turn its rotation energies gave it, row-major, columns the model's axes); false when it is
// not turned (the facing alone)
bool brawl_enemy_view_orient(const World *w, const Entity *a, f32 out[9]);
// The node values its code sets over the motion (Tabuu's SparkBit bits: brawl_skel.h BrawlNodeSet), for drawing it and its effects on bones; the count.
struct BrawlNodeSet;
u32 brawl_enemy_view_nodes(const World *w, const Entity *a, struct BrawlNodeSet *out, u32 max);
extern const PieceRules kBrawlPieceRules;
// The enemy's scripted machine (brawl_enemy_psa.c): one update (its AI, status and motion threads; the caller has set its slots, floor and edge), its status and motion
// changes, and the SOP_GAME ops of its threads (brawl_art_script_flow hands them over).
void brawl_enemy_psa_update(World *w, Entity *a);
void brawl_enemy_change_status(World *w, Entity *a, s32 status);
void brawl_enemy_change_motion(World *w, Entity *a, s32 sub);
u32 brawl_enemy_script_flow(World *w, Entity *a, ScriptThread *th, u32 op, const u32 *args, u32 nargs);
// The enemies' weapons (the 65 0E event's wnemSimple: the Boom, Fire and Scope Primids'; brawl_art_enemy.c, claims brawl.enemy.weapon-*). An enemy entity with en.wp set is one.
// brawl_ewpn_make: the weapon of descriptor `desc` (BrawlEnemyData.wpn) thrown by `owner` from (x, y); brawl_ewpn_message: a 6E 00 02 / 03 message to the owner's weapons of `slot`
// (5101 ends them: the catch; 5103 sets the proc `value` names on the one just made: Tabuu's split clones 32, comets 34); brawl_ewpn_view: its pose for drawing (model group, place, the turn about z in degrees, scale, facing, age); the scripts' threads are psa.c's.
Entity *brawl_ewpn_make(World *w, Entity *owner, s32 desc, f32 x, f32 y);
void brawl_ewpn_message(World *w, Entity *owner, s32 slot, s32 msg, s32 value);
// brawl_ewpn_live: how many of the owner's weapons are in flight
u32 brawl_ewpn_live(const World *w, const Entity *owner);
bool brawl_ewpn_view(const World *w, const Entity *a, s32 *kind, s32 *desc, Vec3 *pos, f32 *rot, f32 *scale, bool *right, s32 *age);
void brawl_ewpn_act(World *w, Entity *a);
void brawl_enemy_wpn_start(World *w, Entity *a, const BrawlEnemyWpn *wp);
void brawl_enemy_wpn_step(World *w, Entity *a);
void brawl_enemy_wpn_pack(World *w, Entity *a, const BrawlEnemyWpn *wp, u32 i);   // the anim-cmd pack's entry i at once (the procs' ends: life, floor)
void brawl_enemy_wpn_proc_end(World *w, Entity *a, const BrawlEnemyWpn *wp, u32 proc);   // a shot proc's end: 0 its life (ShellErase), 1 the floor (ShellHitGround), 2 a hit (ShellHitEtc)
void brawl_enemy_wpn_back(Entity *owner);
void brawl_enemy_wpn_burst(World *w, Entity *a, const BrawlEnemyWpn *wp, u32 b);   // Tabuu's bullet bursts: its block's script b (0 the split clone's, 1 the comet's) at once   // the boomerang is back within its thrower's reach (the Catch's AI record on)
// SOP_GAME on an article's thread (GameModule.script_flow routes article entities here).
u32 brawl_art_script_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs);

// --- Olimar's Pikmin (brawl_art_pikmin*.c, brawl_ft_olimar.c; claims brawl.pikmin.*) ---
// Olimar's queue: the trail of his positions the Pikmin follow (ftPikmin's soArrayVector of records, +0x1fe8c) and the Pikmin following him (his list at +0x1fe08),
// held in his Entity.pose (17 KB nothing in Brawl uses).
#define PK_RING 40
#define PK_MAXQ 8
#define PK_MAXACT 8
#define PK_MAXOUT 12
typedef struct PkRec { f32 x, y; s8 lr; u8 cls, bits, _p; } PkRec;
typedef struct PkQueue {
    u8 init, nring, order, _p;
    s32 nq, nact, nout;
    EntityHandle q[PK_MAXQ];      // the Pikmin following him, front first (the source list of ftPikmin +0x1fd08)
    EntityHandle act[PK_MAXACT];  // the ones his move has taken out of it (the active list)
    EntityHandle out[PK_MAXOUT];  // the ones out on their own: thrown, latched, back from it (his list at +0x1fe08); they rejoin the queue when they are done
    PkRec ring[PK_RING];          // ring[0] the newest record
} PkQueue;
PkQueue *brawl_pkq(Entity *owner);
bool brawl_pikmin_code(u8 code);
s32 brawl_pikmin_variation(World *w, Entity *owner);   // the colour of the next Pikmin (ftPikminTransactor::getPikminVariation)
void brawl_pikmin_owner_update(World *w, Entity *owner);   // ftPikmin::processUpdate: the trail and the queue (out of hitlag)
bool brawl_pikmin_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np);   // a script event of a Pikmin that needs the class (0E 00: the kinetic type)
void brawl_pikmin_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0);
void brawl_pikmin_status(World *w, Entity *a, s32 status);
void brawl_pikmin_act(World *w, Entity *a);
bool brawl_pikmin_move(World *w, Entity *a);
void brawl_pikmin_stage(World *w, Entity *a);
void brawl_pikmin_fixpos(World *w, Entity *a);
bool brawl_pikmin_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v);
bool brawl_pikmin_motion_ended(World *w, Entity *a);
bool brawl_pikmin_available(World *w, const Entity *owner);
bool brawl_pikmin_hold_node(const World *w, const Entity *owner, Mat43 *out);   // the matrix of the node a Pikmin holds a victim on
bool brawl_pikmin_ground_hidden(s32 status);   // the statuses whose trace row reads off the ground though the scripts' ground requirements hold (striking, catching)
bool brawl_pikmin_chain_place(const World *w, const Entity *a, Vec3 *p, f32 *roll);
bool brawl_pikmin_chain_draw_place(const World *w, const Entity *a, Vec3 *p, f32 *roll, f32 *len);   // drawn: laid end to end from the held ledge to his hand (*len its share)   // a Pikmin on the Chain (status 47, 48): its place and the roll about z that lays its top along the chain
bool brawl_pikmin_cling_hit(const World *w, const Entity *a, s16 bone, Vec3 *p);   // the clinging Pikmin's attack hitbox: the victim node's matrix on a fixed offset (claim brawl.pikmin.cling-place)
bool brawl_pikmin_hit_pos(const World *w, const Entity *a, s16 bone, Vec3 off, Vec3 *p);   // a hitbox of a Pikmin on a victim's part or on the Chain: where it is (true), else it stays
void brawl_chain_fixpos(World *w, Entity *a);   // the Chain's own status 1 (the reach) and 2
void brawl_chain_hand(World *w, Entity *owner);   // Olimar's hand node for the Chain, each frame of the move
s32 brawl_pikmin_hurt_area(const World *w, const Entity *a, Vec3 c0[2], Vec3 c1[2], f32 r[2]);   // a Pikmin's hit area (2 capsules) while an opponent's hitbox can hit it: how many (0 none)
void brawl_pikmin_hit(World *w, Entity *a, f32 damage, f32 kb, s32 angle, f32 lr, u32 element);   // wnPikminPikmin's damage handler (m113:191a4)
bool brawl_pikmin_search(World *w, Entity *a, Entity *vic);   // a thrown Pikmin's Inert Collision against a fighter: it latches (true)
// What Olimar's statuses ask of his Pikmin (ftPikmin's manager, m113:243dc ..)
s32 brawl_pikmin_take(World *w, Entity *owner, s32 n);                    // takes up to n of the queue's front that can be used into the active list; the active count
Entity *brawl_pikmin_active(World *w, Entity *owner, s32 i);              // the i-th active Pikmin, NULL none
void brawl_pikmin_command(World *w, Entity *p, s32 status);               // vf1bc: asks a Pikmin for a status (a dying one takes none)
void brawl_pikmin_send_out(World *w, Entity *owner);                      // the active ones go to the out list (m113:24654)
void brawl_pikmin_whistle(World *w, Entity *owner);                       // Pikmin Order: the queue sorted by colour from the next in turn (m113:24d94)
void brawl_pikmin_unhide(World *w, Entity *owner, s32 status);           // the Pikmin hidden at the ledge (51) come out at his place to `status` (m113:b91c)
s32 brawl_pikmin_ic_i(World *w, const Entity *a, u32 idx);
f32 brawl_pikmin_ic_f(World *w, const Entity *a, u32 idx);
s32 brawl_pikmin_switch(World *w, Entity *a, s32 base);   // Switch 1000: the next idle motion (m113:23140)

// Pit's bow and arrow (brawl_art_pit.c; claims brawl.pit.*)
void brawl_pit_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0);
// 10 01 (Article Event 02) index: soGenerateArticleManageModule::shoot -> ftPitTransactor::shootArticle (the nocked arrow flies)
void brawl_pit_shoot(World *w, Entity *owner, u32 index);
// the arrow's own update (wnPitBowArrowStatusUniqProcessFly::execStatus: the owner's stick turns it)
void brawl_pit_arrow_act(World *w, Entity *a);
// the arrow's Fly status begins (initStatus: its damage and velocity)
void brawl_pit_arrow_status(World *w, Entity *a, s32 status);
// the arrow was reflected (wnPitBowArrow::reflect: its angle turns half a circle)
void brawl_pit_arrow_reflect(World *w, Entity *a);
// the arrow's step (true: done)
bool brawl_pit_arrow_move(World *w, Entity *a);
void brawl_pit_arrow_stage(World *w, Entity *a);
// 10 03 Remove Article (an article id: Pit's bow is 1, his arrow 2) and 10 02 ONLY Article Event
void brawl_pit_remove(World *w, Entity *owner, u32 id);
void brawl_pit_event(World *w, Entity *owner, u32 ev);

// --- trace (probes/TRACE.md §2.2) -------------------------------------------------------------------------
// The top-level "items" list: every live article in spawn order (omitted when there are none).
void brawl_trace_items(const World *w, FILE *o);
void brawl_trace_trainer(const World *w, FILE *o);   // ,"trainer":[{...}] as the probe logs him (research; the compare ignores the key)
// A fighter's "reflect" field while its reflector is up.
void brawl_trace_reflector(const World *w, const Entity *e, FILE *o);

// Samus's held Charge Shot's place for what follows it (brawl_article.c).
bool brawl_samus_held_place(const World *w, const Entity *a, Vec3 *pos, s32 *lr);

// The subaction (6..9) of the hand animation laid over a holding fighter's hand: ItemHandGrip 8 for a sword, 0 where the hand stays as the motion has it (brawl_skel.c)
s32 brawl_item_hand_sub(const World *w, const Entity *e);
s32 brawl_have_node(const World *w, const Entity *holder, u32 nb);   // the node a holder's item rides: its RHaveN, -1 if none

// Food (itKind 64; brawl_art_food.c, claims brawl.item.food*): a food of `variation` (0..28; 0 the apple) falling from `pos`, made by `owner` (whose article list
// has the food: Mr. Game & Watch's), NULL if it could not be made; and 1F 03 Consume Item: the food in his hand is eaten (true if there was one)
Entity *brawl_food_make(World *w, Entity *owner, Vec3 pos, s32 variation, s8 lr);
bool brawl_food_consume(World *w, Entity *e);
u32 brawl_food_trait(const World *w);
s32 brawl_food_variation(const Entity *a);
f32 brawl_food_material_frame(const Entity *a);
