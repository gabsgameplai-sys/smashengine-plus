// ult_article.h — Ultimate's weapons (articles) on the core's projectile interface (sm_article.h,
// ARCHITECTURE §2.1 "Projectile interface").
//
// In Ultimate a projectile is a weapon battle object (app::Weapon): its own modules (Status, Motion,
// Kinetic, Ground, Attack, Work, Team), its statuses written in lua and compiled into the fighter's
// module (lua2cpp_<fighter>.nro: the agent "<fighter>_<article>", e.g. fox_blaster_bullet), its game
// scripts (ACMD) in the same module, and its params in the fighter's vl.prc (param_blaster_bullet).
// The fighter makes one with ArticleModule::generate_article from a game script. Here a weapon is an
// Entity of kind SM_KIND_ARTICLE (article_spawn): Entity.art holds the shared part (kind =
// WEAPON_KIND_*, id = the probe's spawn ordinal, the life timer, the reflect this frame), Link.owner
// its owner (handed to a reflector), Entity.fighter.chr the character whose params and scripts it
// uses, and UltArticle (Entity.game_ext) the rest.
//
// A weapon runs through the same phases as the fighters, after them (the higher slots):
//   act:     its life counts down (WEAPON_INSTANCE_WORK_ID_INT_LIFE; at 0 it is removed), the motion
//            advances and its game script runs
//   move:    the weapon's energy moves it
//   collide: its ground check (GroundModule::is_touch on its rhombus), then its status's main
//   place:   its hitboxes in world space (the "top" node: the position, turned to face the way it flies)
//   detect:  (the fighters') its hitboxes against their reflectors, shields and hurtboxes, and their
//            hitboxes (a clank)
//   late:    the outcomes: a hit or a shield ends it, a reflect turns it round and hands it over
// Traces: the top-level `items` list (probes/TRACE.md §2.2, ult_trace_items).
#pragma once
#include "ult_game.h"

// WEAPON_KIND_* (skyline-smash lua_const)
enum { ULT_WK_FOX_BLASTER = 0x59, ULT_WK_FOX_BLASTER_BULLET = 0x5A };
// The blaster bullet of Wolf (the same weapon agent code as Fox's: lua2cpp_wolf registers the WEAPON_FOX_BLASTER_BULLET statuses), Mario's fireball and
// Dr. Mario's capsule (WEAPON_KIND_MARIO_FIREBALL / _MARIOD_DRCAPSULE): the bouncing shots (ult_article.c, unverified: no Switch trace of either)
enum { ULT_WK_FALCO_BLASTER_BULLET = 0x85, ULT_WK_WOLF_BLASTER_BULLET = 0xCA, ULT_WK_MARIO_FIREBALL = 0x15, ULT_WK_LUIGI_FIREBALL = 0x53, ULT_WK_MARIOD_DRCAPSULE = 0xD7 };
// FIGHTER_WOLF_GENERATE_ARTICLE_BLASTER_BULLET, FIGHTER_MARIO_GENERATE_ARTICLE_FIREBALL, FIGHTER_MARIOD_GENERATE_ARTICLE_DRCAPSULE
enum { ULT_FALCO_ARTICLE_BLASTER_BULLET = 1, ULT_WOLF_ARTICLE_BLASTER_BULLET = 1, ULT_MARIO_ARTICLE_FIREBALL = 0, ULT_LUIGI_ARTICLE_FIREBALL = 0, ULT_MARIOD_ARTICLE_DRCAPSULE = 0 };
// WEAPON_MARIO_FIREBALL_STATUS_KIND_REGULAR / WEAPON_MARIOD_DRCAPSULE_STATUS_KIND_REGULAR; the capsule's HAVED (held in the side taunt, claim ult.mariod.taunt-capsule)
enum { ULT_WS_SHOT_REGULAR = 0, ULT_WS_CAP_HAVED = 1 };
// The template specials' shot (ult_ft_tmpl.c): not a game WEAPON_KIND (an engine-own kind).
enum { ULT_WK_TMPL_SHOT = 0x7F00 };
// Steve's (ult_pickel_obj.c): the minecart and the anvil (WEAPON_KIND_PICKEL_TROLLEY / _FORGE), and the TNT's
// blast (an engine-own kind: the item's explosion is main's, not modelled as an item here)
enum {
    ULT_WK_PICKEL_TROLLEY = 0x231, ULT_WK_PICKEL_STUFF = 0x236, ULT_WK_PICKEL_FORGE = 0x238, ULT_WK_PICKEL_MELT = 0x241, ULT_WK_PICKEL_FIRE = 0x243,
    ULT_WK_PICKEL_BLAST = 0x7F01,
};
// FIGHTER_PICKEL_GENERATE_ARTICLE_*
enum { ULT_PICKEL_ARTICLE_TROLLEY = 2, ULT_PICKEL_ARTICLE_STUFF = 6, ULT_PICKEL_ARTICLE_FORGE = 8, ULT_PICKEL_ARTICLE_MELT = 0x11, ULT_PICKEL_ARTICLE_FIRE = 0x13 };
// Steve's piston (WEAPON_KIND_PICKEL_PUSHOBJECT 0x23E, FIGHTER_PICKEL_GENERATE_ARTICLE_PUSHOBJECT 0xE): the forward and up throws' piston, a scripted weapon on his place whose own
// game script (pickel_pushobject game_throwf / game_throwhi) holds the box that hits the fighter he throws (ult_article_scripted.inc; claim ult.pickel.piston)
enum { ULT_WK_PICKEL_PUSHOBJECT = 0x23E, ULT_PICKEL_ARTICLE_PUSHOBJECT = 0xE };
// WEAPON_FOX_BLASTER_BULLET_STATUS_KIND_*
enum { ULT_WS_BULLET_FLY = 0, ULT_WS_BULLET_STAY = 1 };
// FIGHTER_FOX_GENERATE_ARTICLE_*
enum { ULT_FOX_ARTICLE_BLASTER = 0, ULT_FOX_ARTICLE_BLASTER_BULLET = 1 };
// Fox's Illusion (WEAPON_KIND_FOX_ILLUSION 0x5B; FIGHTER_FOX_GENERATE_ARTICLE_ILLUSION 2; claim ult.fox.illusion): the rush's hitbox, made at frames 2 and 4 of the motion;
// WEAPON_FOX_ILLUSION_STATUS_KIND_MOVE_GROUND 0 / MOVE_AIR 1 / STOP 2
// The props (PB-U-PROPS, ult_article_props_defs.inc): the game's WEAPON_KIND_* with the 0x20000 bit (the trace writes kind & 0xFFFF)
enum { ULT_WK_PEACH_KASSAR = 0x20067, ULT_WK_DAISY_KASSAR = 0x2006A, ULT_WK_DIDDY_GUN = 0x200A2,
       ULT_WK_IKE_SWORD = 0x200B3, ULT_WK_ROY_SWORD = 0x2016B, ULT_WK_CHROM_SWORD = 0x201B6, ULT_WK_METAKNIGHT_MANTLE = 0x2008D, ULT_WK_LUCINA_MASK = 0x200E3,
       ULT_WK_WIIFIT_BALANCEBOARD = 0x200EE, ULT_WK_WIIFIT_WIIBO = 0x200EF, ULT_WK_LITTLEMAC_SWEAT = 0x200F4, ULT_WK_LITTLEMAC_THROWSWEAT = 0x200F5,
       ULT_WK_JACK_WIREROPE = 0x201F1, ULT_WK_LUCAS_HIMOHEBI2 = 0x20166, ULT_WK_PFUSHIGISOU_VINE = 0x20184, ULT_WK_SHIZUE_FISHINGLINE = 0x201E7, ULT_WK_SONIC_HOMINGTARGET = 0x200D1, ULT_WK_LUCAS_HIMOHEBI = 0x20165,
       ULT_WK_SIMON_WHIPWIRE = 0x201B4, ULT_WK_RICHTER_WHIPWIRE = 0x201C5,
       // the grab articles (PB-ACC-U-VIS, claim ult.props.grab-articles): Samus's and Dark Samus's grapple beam, Toon Link's and Young Link's hookshot and its hand
       ULT_WK_SAMUS_GBEAM = 0x2002D, ULT_WK_SAMUSD_GBEAM = 0x20036, ULT_WK_TOONLINK_HOOKSHOT = 0x200C4, ULT_WK_TOONLINK_HOOKSHOT_HAND = 0x200C5,
       ULT_WK_YOUNGLINK_HOOKSHOT = 0x201A9, ULT_WK_YOUNGLINK_HOOKSHOT_HAND = 0x201AA };   // (family C; the whip wires: PB-ACC-U-VIS)
// K. Rool's Propellerpack (WEAPON_KIND_KROOL_BACKPACK 0x1A0; PB-U-KROOL, claim ult.krool.backpack): a prop of his up special
enum { ULT_WK_KROOL_BACKPACK = 0x201A0 };
// Family B (PB-U-PROPS-B): the props held on a joint of the owner
enum { ULT_WK_PIT_BOW = 0x20090, ULT_WK_PITB_BOW = 0x200E4, ULT_WK_SHEIK_NEEDLEHAVE = 0x20074, ULT_WK_MURABITO_SLINGSHOT = 0x200FC, ULT_WK_MURABITO_UMBRELLA = 0x200F9,
       ULT_WK_MURABITO_BUTTERFLYNET = 0x200FF, ULT_WK_WIIFIT_HULAHOOP = 0x200EC };
enum { ULT_WK_FOX_ILLUSION = 0x5B, ULT_FOX_ARTICLE_ILLUSION = 2, ULT_WS_ILL_GROUND = 0, ULT_WS_ILL_AIR = 1, ULT_WS_ILL_STOP = 2, ULT_WK_FALCO_ILLUSION = 0x86, ULT_FALCO_ARTICLE_ILLUSION = 2 };
// Buddy's egg (WEAPON_KIND_BUDDY_BULLET 0x204; FIGHTER_BUDDY_GENERATE_ARTICLE_BULLET 5; claims ult.buddy.egg-*): FLY (0), EXPLODE (1). Sephiroth's flare (WEAPON_KIND_EDGE_FIRE 0x246;
// FIGHTER_EDGE_GENERATE_ARTICLE_FIRE 0; claims ult.edge.fire-*): FLY_S / M / L (0 / 1 / 2) and BURST_S / M / L (3 / 4 / 5)
enum { ULT_WK_BUDDY_BULLET = 0x204, ULT_BUDDY_ARTICLE_BULLET = 5, ULT_WS_EGG_FLY = 0, ULT_WS_EGG_EXPLODE = 1 };
// Cloud's Blade Beam (WEAPON_KIND_CLOUD_WAVE 0x16C; FIGHTER_CLOUD_GENERATE_ARTICLE_WAVE 0; claims ult.cloud.wave-*): REGULAR (0) flies along the floor, HIT (1) is the record of its hit
enum { ULT_WK_CLOUD_WAVE = 0x16C, ULT_CLOUD_ARTICLE_WAVE = 0, ULT_WS_WAVE_REGULAR = 0, ULT_WS_WAVE_HIT = 1 };
// Ryu's Hadoken (WEAPON_KIND_RYU_HADOKEN 0x15B; FIGHTER_RYU_GENERATE_ARTICLE_HADOKEN 0; claims ult.ryu.hadoken-*): MOVE (0) flies straight; STRENGTH_S 0 / M 1 / W 2 in the fighter's work int 0x11000005
enum { ULT_WK_RYU_HADOKEN = 0x15B, ULT_RYU_ARTICLE_HADOKEN = 0, ULT_WS_HADO_MOVE = 0 };
enum { ULT_WK_KEN_HADOKEN = 0x15E, ULT_KEN_ARTICLE_HADOKEN = 0 };   // Ken's Hadoken, a twin of Ryu's (claim ult.ken.hadoken)
// Bayonetta's Bullet Arts shot (WEAPON_KIND_BAYONETTA_SPECIALN_BULLET 0x16E; FIGHTER_BAYONETTA_GENERATE_ARTICLE_SPECIALN_BULLET 0; claims ult.bayonetta.bullet-*): MOVE (0), STAY (1: it touched the stage)
enum { ULT_WK_BAYO_BULLET = 0x16E, ULT_BAYO_ARTICLE_BULLET = 0, ULT_WS_BBUL_MOVE = 0, ULT_WS_BBUL_STAY = 1 };
// Bayonetta's Wicked Weave limbs (WEAPON_KIND_BAYONETTA_WICKEDWEAVEARM 0x16F, article 1; _WICKEDWEAVELEG 0x170, article 2): the smashes' boxes are theirs (ult_article_scripted.inc, claim ult.bayonetta.wicked-weave)
enum { ULT_WK_BAYO_WWARM = 0x16F, ULT_WK_BAYO_WWLEG = 0x170, ULT_BAYO_ARTICLE_WWARM = 1, ULT_BAYO_ARTICLE_WWLEG = 2 };
// Palutena's articles (claims ult.palutena.*): Explosive Flame (WEAPON_KIND_PALUTENA_EXPLOSIVEFLAME 0x110, article 1: CHECK 0, EXPLODE 1, MISS 2), its reserve (0x111, article 2: WAIT 0), Autoreticle's auto-aim
// bullet (0x112, article 3: SHOT 0) and the reticle (0x113, article 4: STAY 0, VANISH 1)
enum { ULT_WK_PAL_FLAME = 0x110, ULT_WK_PAL_RESERVE = 0x111, ULT_WK_PAL_AIMBULLET = 0x112, ULT_WK_PAL_RETICLE = 0x113 };
enum { ULT_PAL_ARTICLE_FLAME = 1, ULT_PAL_ARTICLE_RESERVE = 2, ULT_PAL_ARTICLE_AIMBULLET = 3, ULT_PAL_ARTICLE_RETICLE = 4 };
enum { ULT_WS_FLAME_CHECK = 0, ULT_WS_FLAME_EXPLODE = 1, ULT_WS_FLAME_MISS = 2 };
// The native side of Palutena's SPECIAL_S (the command 0x37b6ecdcec of its main makes the reserve)
void ult_article_palutena_reserve(World *w, Entity *owner);
// Captain Falcon's model-only articles (claims ult.captain.*): the Blue Falcon of his entrance (WEAPON_KIND_CAPTAIN_BLUEFALCON 0x57, article 1, status ENTRY 4) and the Falcon Punch's copy of his arm (0x58, article 0, SPECIAL_N 0)
enum { ULT_WK_CAPTAIN_BLUEFALCON = 0x57, ULT_WK_CAPTAIN_FALCONPUNCH = 0x58, ULT_CAPTAIN_ARTICLE_FALCONPUNCH = 0, ULT_CAPTAIN_ARTICLE_BLUEFALCON = 1, ULT_WS_CBF_ENTRY = 4 };
// Zelda's Din's Fire (WEAPON_KIND_ZELDA_DEIN 0x6F; FIGHTER_ZELDA_GENERATE_ARTICLE_DEIN 0): existence only (claim ult.zelda.dein-exists)
enum { ULT_WK_ZELDA_DEIN = 0x6F, ULT_ZELDA_ARTICLE_DEIN = 0, ULT_WK_ZELDA_DEIN_S = 0x70, ULT_ZELDA_ARTICLE_DEIN_S = 1 };   // (wave 15e: flight, tame, bang)
// Greninja's Water Shuriken (WEAPON_KIND_GEKKOUGA_SHURIKEN 0x137; FIGHTER_GEKKOUGA_GENERATE_ARTICLE_SHURIKEN 0; claims ult.gekkouga.shuriken-*): START 0 and HOLD 1 ride his hand, SHOT 2 flies, VANISH 3 slows
// Peach's / Daisy's Toad and its spores (claims ult.peach.toad-*; ult_ft_peach_art.inc): WEAPON_KIND_PEACH_KINOPIO / _KINOPIOSPORE, DAISY_*; FIGHTER_<P>_GENERATE_ARTICLE_KINOPIO 1 / _KINOPIOSPORE 2
// the Vegetables (ITEM_KIND_PEACHDAIKON 0x79 / DAISYDAIKON 0x99; FIGHTER_<P>_GENERATE_ARTICLE_DAIKON 3): items modelled as articles like the bombs (claims ult.peach.veg-*)
enum { ULT_WK_PEACH_DAIKON = 0x79, ULT_WK_DAISY_DAIKON = 0x99, ULT_PEACH_ARTICLE_DAIKON = 3 };
enum { ULT_WK_PEACH_KINOPIO = 0x68, ULT_WK_PEACH_SPORE = 0x69, ULT_WK_DAISY_KINOPIO = 0x6B, ULT_WK_DAISY_SPORE = 0x6C, ULT_PEACH_ARTICLE_KINOPIO = 1, ULT_PEACH_ARTICLE_SPORE = 2 };
enum { ULT_WK_GEK_WATER = 0x138, ULT_GEK_ARTICLE_WATER = 1 };   // Greninja's Hydro Pump water (claim ult.gekkouga.water; ult_ft_gekkouga_art.inc)
enum { ULT_WK_GEK_SHURIKEN = 0x137, ULT_GEK_ARTICLE_SHURIKEN = 0, ULT_WS_SHUR_START = 0, ULT_WS_SHUR_HOLD = 1, ULT_WS_SHUR_SHOT = 2, ULT_WS_SHUR_VANISH = 3, ULT_WS_SHUR_MAX_START = 4, ULT_WS_SHUR_MAX_SHOT = 5, ULT_WS_SHUR_MAX_VANISH = 6 };
enum { ULT_WK_EDGE_FIRE = 0x246, ULT_EDGE_ARTICLE_FIRE = 0, ULT_WS_FIRE_FLY_S = 0, ULT_WS_FIRE_BURST_S = 3 };
// Pac-Man's Bonus Fruit, thrown at full charge: the key (ITEM_KIND_PACMANKEY 0x8C; claims ult.pacman.key-*): FLY (5), END (6). The article id is made up (the throw is the status code's msc event, not a generate_article)
enum { ULT_WK_PACMAN_KEY = 0x8C, ULT_PACMAN_ARTICLE_KEY = 0x7100, ULT_WS_KEY_FLY = 5, ULT_WS_KEY_END = 6 };
// Pac-Man's other Bonus Fruit items (ITEM_KIND 133 .. 139; the 0x40000 bit keeps them apart from the weapon kinds of those numbers and from the 0x10000 items) and the held state (ult_ft_pacman_art_fruit.inc)
enum { ULT_WK_PACMAN_CHERRY = 0x40085, ULT_WK_PACMAN_STRAWBERRY = 0x40086, ULT_WK_PACMAN_ORANGE = 0x40087, ULT_WK_PACMAN_APPLE = 0x40088, ULT_WK_PACMAN_MELON = 0x40089,
       ULT_WK_PACMAN_BOSS = 0x4008A, ULT_WK_PACMAN_BELL = 0x4008B, ULT_PACMAN_ARTICLE_CHERRY = 0x7180, ULT_WS_FRUIT_HAVE = 65 };
void ult_article_pacman_hold(World *w, Entity *owner);
bool ult_article_pacman_fruit_out(const World *w, const Entity *owner);   // a thrown fruit of his still flies (SPECIAL_N's target count)   // SPECIAL_N_HOLD's first record makes the held fruit (the fighter's late phase)
// Pac-Man's Fire Hydrant (a weapon in the probe's list, kind 320; FIGHTER_PACMAN_GENERATE_ARTICLE_FIREHYDRANT 2; claims ult.pacman.hydrant-*): FALL (2) from the generate, STAND (1) once it lands, a floor the fighters stand on
enum { ULT_WK_PACMAN_HYDRANT = 320, ULT_PACMAN_ARTICLE_HYDRANT = 2, ULT_WS_HYD_STAND = 1, ULT_WS_HYD_FALL = 2 };
// Buddy's Grenade Egg (ITEM_KIND_BUDDYBOMB 0x1AD, made by the down special's lua with generate_article_enable(9); claims ult.buddy.bomb-*): FLY (5), EXPLODE (7)
enum { ULT_WK_BUDDY_BOMB = 429, ULT_BUDDY_ARTICLE_BOMB = 9, ULT_WS_BBOMB_FLY = 5, ULT_WS_BBOMB_EXPLODE = 7 };
// Sephiroth's other two weapons (claims ult.edge.flare1-*, ult.edge.flash-*): the flame the side special sends ahead (WEAPON_KIND_EDGE_FLARE1 0x248; FIGHTER_EDGE_GENERATE_ARTICLE_FLARE1 2): FLY (0), END (1);
// and the burst of the counter (WEAPON_KIND_EDGE_FLASH 0x247; ..._FLASH 1), which stands before him for 16 frames
enum { ULT_WK_EDGE_FLARE1 = 584, ULT_EDGE_ARTICLE_FLARE1 = 2, ULT_WS_FLARE1_FLY = 0, ULT_WS_FLARE1_END = 1, ULT_WK_EDGE_FLASH = 583, ULT_EDGE_ARTICLE_FLASH = 1 };
// Pyra / Mythra's Photon Edge (side special): a clone of the fighter at each slash (WEAPON_KIND_ELIGHT_BUNSHIN 0x252; FIGHTER_ELIGHT_GENERATE_ARTICLE_BUNSHIN 1; claims ult.elight.bunshin-*) that
// plays the slash's motion special_s<N> (N the fighter's BUNSHIN_NUM) and its hitboxes
// Pyra's flying sword (WEAPON_KIND_EFLAME_ESWORD 0x24C, FIGHTER_EFLAME_GENERATE_ARTICLE_ESWORD 0; claims ult.eflame.esword-*; sp_eflame_art): held (HAVE 0) until the side special's shoot, FLY (1) along
// the weapon's animation, ROTATE (3: the "stay" of the trace) where the motion ends, BACK (4) home to the fighter, who catches it
enum { ULT_WK_EFLAME_ESWORD = 588, ULT_EFLAME_ARTICLE_ESWORD = 0, ULT_WS_ESWORD_HAVE = 0, ULT_WS_ESWORD_FLY = 1, ULT_WS_ESWORD_HOP = 2, ULT_WS_ESWORD_ROTATE = 3, ULT_WS_ESWORD_BACK = 4 };
// Mythra's sword (WEAPON_KIND_ELIGHT_ESWORD 0x251, FIGHTER_ELIGHT_GENERATE_ARTICLE_ESWORD 0): held from the first record (and from the swap's), one more with each Photon Edge clone, which goes with it
enum { ULT_WK_ELIGHT_ESWORD = 593, ULT_ELIGHT_ARTICLE_ESWORD = 0 };
enum { ULT_WK_ELIGHT_BUNSHIN = 594, ULT_ELIGHT_ARTICLE_BUNSHIN = 1, ULT_WS_BUNSHIN_SLASH = 0 };
// Its water (WEAPON_KIND_PACMAN_FIREHYDRANTWATER, kind 321): a flinchless push up (or out to both sides), which the owner feels too. The article id is made up (the hydrant makes it)
enum { ULT_WK_PACMAN_WATER = 321, ULT_PACMAN_ARTICLE_WATER = 0x7101, ULT_WS_WATER_MOVE = 0 };
void ult_article_sword_frame(World *w, Entity *owner);   // (Pyra keeps a held sword: wave 10)
// Does this weapon's hitbox meet the fighter it scores for? (the water; friendly fire of the weapon's ATTACK)
bool ult_article_hits_owner(const Entity *art);
// Does a hit of this weapon put the fighter it scores for in hit stop as well (Pyra / Mythra's clones: the stop is the fighter's)?
bool ult_article_owner_lag(const Entity *art);
// Steve's piston (ult_article_scripted.inc): the thrower when `atk` is a throw's piston hitting the fighter he throws (its hit is the throw's catch-only kind, ult.pickel.piston), else
// NULL; and whether his throw stands still for that hit's stop
const Entity *ult_pickel_piston_thrower(const World *w, const Entity *atk, const Entity *vic);
bool ult_pickel_piston_holds(const World *w, const Entity *e);
bool ult_article_lag_short(const Entity *art);   // its owner's stop is one frame shorter than the victim's (wave 11e)
// The runtime piece of a standing hydrant (PieceDesc.kind = ULT_WK_PACMAN_HYDRANT): the piece rules' step for it
void ult_article_piece_step(World *w, s32 slot);
// Pac-Man's SPECIAL_N_SHOOT throws his held fruit (notify_event_msc_cmd 0x21c851bcd6): the key flies from his hand
void ult_article_pacman_throw(World *w, Entity *owner);
enum { ULT_WK_PACMAN_ESA = 318, ULT_PACMAN_ARTICLE_ESA = 0 };   // (Pac-Man's Power Pellet, ult_ft_pacman_art.inc)
void ult_article_pacman_eat(World *w, Entity *owner);
void ult_rockman_leafshield_tick(World *w, Entity *e);   // (Mega Man's held Leaf Shield: the let-go or the hold's end throws it; ult_ft_rockman_art_leafshield.inc)   // (the msc event of SPECIAL_S_MOVE reaching the pellet)
// Sheik's needle (WEAPON_KIND_SHEIK_NEEDLE; FIGHTER_SHEIK_GENERATE_ARTICLE_NEEDLE as the status code passes it) and its statuses
// (WEAPON_SHEIK_NEEDLE_STATUS_KIND_*: MOVE 0, DROP 1, STAY 2, JUMP 3; claim ult.sheik.needle)
enum { ULT_WK_SHEIK_NEEDLE = 0x73, ULT_SHEIK_ARTICLE_NEEDLE = 0 };
// Pikachu's thunder jolt (WEAPON_KIND_PIKACHU_DENGEKI); the fighter's script makes DENGEKIDAMA (article 0), the ball that turns into it on the floor (claim ult.pikachu.jolt)
enum { ULT_WK_PIKACHU_DENGEKI = 0x4D, ULT_PIKACHU_ARTICLE_DENGEKIDAMA = 0 };
// Mega Man's Metal Blade (an ITEM object in the trace, kind 0x8E; claim ult.rockman.blade): held (state 2) by the script's generate, thrown (state 5) by its shoot_exist
enum { ULT_WK_ROCKMAN_METALBLADE = 0x8E, ULT_ROCKMAN_ARTICLE_METALBLADE = 0x10, ULT_WS_BLADE_HOLD = 2, ULT_WS_BLADE_FLY = 5 };
// ... stuck in the floor (66: a blade flying into it stops 1.81 over it with no attack, for param_metalblade stick_life records, then LOST (6) for one; sp_rockman_bladedir 499 / 939,
// claim ult.rockman.blade-stick), where any fighter can pick it up (ult_article_pickup.inc)
enum { ULT_WS_BLADE_STICK = 66, ULT_WS_BLADE_LOST = 6 };
// Pit's arrow (WEAPON_KIND_PIT_BOWARROW; FIGHTER_PIT_GENERATE_ARTICLE_BOWARROW) and its two stages in the trace (held on the bow 0, flying 1; claim ult.pit.arrow)
enum { ULT_WK_PIT_BOWARROW = 0x91, ULT_PIT_ARTICLE_BOWARROW = 1 };
enum { ULT_WK_PITB_BOWARROW = 0xE5 };   // (Dark Pit's: the same agent code and article id, his own params; claim ult.pitb.arrow)
enum { ULT_WS_ARROW_HOLD = 0, ULT_WS_ARROW_FLY = 1 };
// Samus's charge shot (WEAPON_KIND_SAMUS_CSHOT; FIGHTER_SAMUS_GENERATE_ARTICLE_CSHOT): held on the gun while charging (0), then flying (1)
// Link's arrow (WEAPON_KIND_LINK_BOWARROW; FIGHTER_LINK_GENERATE_ARTICLE_BOWARROW): held, shot, flying, stuck in the stage for a moment (state 2; claim ult.link.arrow)
enum { ULT_WK_LINK_BOWARROW = 0x1F, ULT_LINK_ARTICLE_BOWARROW = 1 };
enum { ULT_WK_TOONLINK_BOWARROW = 0xC3 };
// Young Link's arrow, boomerang and bomb (WEAPON_KIND_YOUNGLINK_BOWARROW 0x1A8, _BOOMERANG 0x1A6; ITEM_KIND_YOUNGLINKBOMB 0x98; claims ult.younglink.*): Link's with his own numbers; the article ids are Link's (1, 2), 7 for the bomb
enum { ULT_WK_YOUNGLINK_BOWARROW = 0x1A8, ULT_WK_YOUNGLINK_BOOMERANG = 0x1A6, ULT_WK_YOUNGLINK_BOMB = 0x98, ULT_YOUNGLINK_ARTICLE_BOMB = 7 };   // (Toon Link's: the same agent code, his own params; claim ult.toonlink.arrow)
enum { ULT_WS_ARROW_STAY = 2, ULT_WS_ARROW_HIT_STICK = 3 };
// Samus's super missile (WEAPON_KIND_SAMUS_SUPERMISSILE; FIGHTER_SAMUS_GENERATE_ARTICLE_SUPERMISSILE): READY drifts and slows, STRAIGHT speeds up (claim ult.samus.supermissile)
enum { ULT_WK_SAMUS_SUPERMISSILE = 0x2B, ULT_SAMUS_ARTICLE_SUPERMISSILE = 6 };
enum { ULT_WS_MISSILE_READY = 0, ULT_WS_MISSILE_STRAIGHT = 1, ULT_WS_MISSILE_EXPLODE = 2 };
enum { ULT_WK_SAMUS_CSHOT = 0x25, ULT_SAMUS_ARTICLE_CSHOT = 0 };
// Samus's homing missile (WEAPON_KIND_SAMUS_MISSILE; FIGHTER_SAMUS_GENERATE_ARTICLE_MISSILE): HOMING flies and steers toward the nearest fighter, H_BURST is its hit (claim ult.samus.missile-homing)
enum { ULT_WK_SAMUS_MISSILE = 0x27, ULT_SAMUS_ARTICLE_MISSILE = 2, ULT_WS_HMISSILE_HOMING = 0, ULT_WS_HMISSILE_BURST = 1 };
// Link's and Toon Link's boomerang (WEAPON_KIND_LINK_BOOMERANG / _TOONLINK_BOOMERANG; FIGHTER_LINK_GENERATE_ARTICLE_BOOMERANG; claim ult.link.boomerang): HAVED in the hand (1), FLY out (2),
// TURN back to the owner (3)
enum { ULT_WK_LINK_BOOMERANG = 0x1D, ULT_WK_TOONLINK_BOOMERANG = 0xC1, ULT_LINK_ARTICLE_BOOMERANG = 2, ULT_LINK_STATUS_SPECIAL_S2 = 0x1E4 };
enum { ULT_WS_BOOM_HAVED = 1, ULT_WS_BOOM_FLY = 2, ULT_WS_BOOM_TURN = 3 };
// Link's bomb (ITEM_KIND_LINKBOMB; FIGHTER_LINK_GENERATE_ARTICLE_LINKBOMB; claim ult.link.bomb): an item in the trace: held in the hand (2), thrown (5), at rest (4)
enum { ULT_WK_LINK_BOMB = 0x78, ULT_LINK_ARTICLE_LINKBOMB = 8 };
enum { ULT_WS_BOMB_HOLD = 2, ULT_WS_BOMB_LAND = 4, ULT_WS_BOMB_THROWN = 5, ULT_WS_BOMB_EXPLODE = 7 };
// Toon Link's bomb (ITEM_KIND_TOONLINKBOMB; FIGHTER_TOONLINK_GENERATE_ARTICLE_TOONLINKBOMB; claim ult.toonlink.bomb): Link's bomb's hold and throw, but it flies on a gentler arc and explodes where it first touches the floor
enum { ULT_WK_TOONLINK_BOMB = 0x7B, ULT_TOONLINK_ARTICLE_TOONLINKBOMB = 8 };
enum { ULT_WS_NEEDLE_MOVE = 0, ULT_WS_NEEDLE_DROP = 1, ULT_WS_NEEDLE_STAY = 2, ULT_WS_NEEDLE_JUMP = 3 };
// Inkling's ink (WEAPON_KIND_INKLING_INKBULLET; FIGHTER_INKLING_GENERATE_ARTICLE_INKBULLET, made by SPECIAL_N_SHOOT's exec every shoot_interval_frame; claim ult.inkling.ink-bullet)
enum { ULT_WK_INKLING_INKBULLET = 0x185, ULT_INKLING_ARTICLE_INKBULLET = 0 };
// Inkling's entrance squid (WEAPON_KIND_INKLING_SQUID 0x187): a weapon the ENTRY status makes at its first frame and ends with it (claim ult.inkling.squid-entry)
enum { ULT_WK_INKLING_SQUID = 0x187, ULT_INKLING_ARTICLE_SQUID = 2 };   // (FIGHTER_INKLING_GENERATE_ARTICLE_SQUID: her up special's and her scripts' squid too, claim ult.r7.inkling-squid)
// The squid's own statuses (WEAPON_INKLING_SQUID_STATUS_KIND_*: NONE -1, SPECIAL_HI_JUMP 0, ROT 1, STOP_CEIL 2, FALL 3), set by her up special's status code
// A fighter status begins (ult_status.c ult_status_enter): Inkling's squid goes unless the new status is one the squid is kept through (claim ult.r7.inkling-squid)
void ult_article_squid_status(World *w, Entity *owner, s32 status);
// Inkling's Splat Bomb (WEAPON_KIND_INKLING_SPLASHBOMB 0x186; FIGHTER_INKLING_GENERATE_ARTICLE_SPLASHBOMB; claim ult.inkling.splatbomb): HAVE in the hand (0), THROWN (1), EXPLODE (2)
enum { ULT_WK_INKLING_SPLASHBOMB = 0x186, ULT_INKLING_ARTICLE_SPLASHBOMB = 1 };
// Inkling's Roller (WEAPON_KIND_INKLING_ROLLER 0x188; FIGHTER_INKLING_GENERATE_ARTICLE_ROLLER; claim ult.inkling.roller) and the ink it leaves (0x189, ARTICLE_ROLLERINK; claim ult.inkling.roller-ink)
enum { ULT_WK_INKLING_ROLLER = 0x188, ULT_INKLING_ARTICLE_ROLLER = 3, ULT_WK_INKLING_ROLLERINK = 0x189, ULT_INKLING_ARTICLE_ROLLERINK = 4 };
// WEAPON_INKLING_ROLLER_STATUS_KIND_*
enum { ULT_WS_ROLLER_START = 0, ULT_WS_ROLLER_WALK = 1, ULT_WS_ROLLER_WALK_TURN = 2, ULT_WS_ROLLER_DASH = 3, ULT_WS_ROLLER_RUN = 4, ULT_WS_ROLLER_RUN_TURN = 5,
       ULT_WS_ROLLER_LANDING = 6, ULT_WS_ROLLER_STOP_WALL = 7, ULT_WS_ROLLER_END = 8 };
enum { ULT_WS_SB_HAVE = 0, ULT_WS_SB_THROWN = 1, ULT_WS_SB_EXPLODE = 2 };
// Mewtwo's Shadow Ball (WEAPON_KIND_MEWTWO_SHADOWBALL; FIGHTER_MEWTWO_GENERATE_ARTICLE_SHADOWBALL) and Lucario's Aura Sphere (WEAPON_KIND_LUCARIO_AURABALL; FIGHTER_LUCARIO_GENERATE_ARTICLE_AURABALL):
// START (the hold's first frames), CHARGE (counts the charge), SHOOT (the wavering flight), HIT_GROUND (Mewtwo's, untraced); claims ult.ball.*
enum { ULT_WK_MEWTWO_SHADOWBALL = 0x155, ULT_MEWTWO_ARTICLE_SHADOWBALL = 0, ULT_WK_LUCARIO_AURABALL = 0xB4, ULT_LUCARIO_ARTICLE_AURABALL = 0, ULT_WK_LUCARIO_QIGONG = 0xB5, ULT_LUCARIO_ARTICLE_QIGONG = 1 };
enum { ULT_WS_BALL_START = 0, ULT_WS_BALL_CHARGE = 1, ULT_WS_BALL_SHOOT = 2, ULT_WS_BALL_HIT_GROUND = 3 };
// King Dedede's Gordo (WEAPON_KIND_DEDEDE_GORDO; FIGHTER_DEDEDE_GENERATE_ARTICLE_GORDO) and its statuses (claims ult.gordo.*)
enum { ULT_WK_DEDEDE_GORDO = 0xAD, ULT_DEDEDE_ARTICLE_GORDO = 3, ULT_WS_GORDO_START = 0, ULT_WS_GORDO_THROW = 1, ULT_WS_GORDO_DEAD = 6, ULT_WS_GORDO_HOP = 8 };
bool ult_gordo_spin(const Entity *e, f32 *deg, f32 *center_y);   // (the presentation: its spin angle, counter-clockwise, about the centre this high; false while held)
bool ult_gordo_held(const Entity *e, f32 off[2]);   // (the presentation: held in the hand, the node's offset from the ball's centre on the Throw joint, claim ult.gordo.held-throw-joint)
// Robin's thunder (WEAPON_KIND_REFLET_THUNDER; FIGHTER_REFLET_GENERATE_ARTICLE_THUNDER) and its statuses (SHOOT0 / SHOOT1 / SHOOT2 by the tome's kind, GIGA_SPARK; claims ult.tome.*)
enum { ULT_WK_REFLET_THUNDER = 0x11A, ULT_REFLET_ARTICLE_THUNDER = 2, ULT_WS_TOME_SHOOT0 = 0, ULT_WS_TOME_SHOOT1 = 1, ULT_WS_TOME_SHOOT2 = 2, ULT_WS_TOME_SPARK = 3, ULT_WS_TOME_TRON0 = 4, ULT_WS_TOME_TRON1 = 5 };
// Ness's PK Flash (WEAPON_KIND_NESS_PK_FLASH; FIGHTER_NESS_GENERATE_ARTICLE_PK_FLASH) and its statuses (claims ult.flash.*)
enum { ULT_WK_NESS_PK_FLASH = 0x5F, ULT_NESS_ARTICLE_PK_FLASH = 0, ULT_WS_FLASH_MOVE = 0, ULT_WS_FLASH_TAME = 1, ULT_WS_FLASH_BANG = 2, ULT_WS_FLASH_NO_BANG = 3 };

// The flicker angle of a charged ball's wavering flight on the tick it takes its random step (oracle point "ball.angle", ultimatesim.c): in, the weapon's id (the probe's spawn ordinal),
// the flicker speed x scale after this tick's turn (mul) and the kinetic step (kin); out, the angle the traced path shows. claim ult.ball.flicker-draw.
typedef struct UltBallFeed { u32 id, tick; f32 mul, kin, angle; } UltBallFeed;
// A charged ball's flicker state (the lua work: FLICKER_COUNTER / ANGLE / SPEED / ACCEL, FX / FY, and the kinetic path PX / PY)
typedef struct UltBallSt { s32 cntr; f32 ang, spd, acc, fx, fy, px, py; } UltBallSt;

// A weapon agent's work variables (WorkModule on a weapon, ult_lua_wpn.c): the ids a status wrote with their values (a flag 0/1, an int, a float's bits); few are ever set
#define ULT_WWK_N 28
typedef struct UltWpnWork { u8 n, _pad[3]; u32 id[ULT_WWK_N], v[ULT_WWK_N]; } UltWpnWork;

typedef struct UltArticle {
    s32 status, prev_status;  // the weapon's status (WEAPON_<KIND>_STATUS_KIND_*)
    u32 status_frame;         // its CURRENT_FRAME (frames in the status)
    s32 life, init_life;      // WEAPON_INSTANCE_WORK_ID_INT_LIFE / INT_INIT_LIFE
    u64 motion;               // MotionModule::motion_kind (hash40)
    f32 frame, rate;          // the motion's frame and rate (a weapon's motion has no clip here)
    f32 speed[2];             // its energy's speed (KineticModule::get_sum_speed)
    f32 power_mul;            // AttackModule's power multiplier (a reflect's attack_mul)
    f32 speed_mul;            // the speed multiplier reflects applied
    f32 react_mul;            // AttackModule::set_reaction_mul_3rd: the knockback its hits give x this (0 = none; Shadow Flare's last ball, claim ult.edge.flare2-last-power)
    u64 hb_attr[SM_HITBOXES]; // each hitbox's collision attr (hash40)
    u8 rec_new[SM_HITBOXES];  // victims (bit per entity < 8) each hitbox recorded this frame
    u8 visible;               // VisibilityModule (STAY hides it)
    u8 ended;                 // removed at the end of this frame's late phase
    u8 touched;               // its rhombus touched the stage this frame (GroundModule::is_touch)
    u8 fresh;                 // made this frame (its first act, move and collide are skipped)
    s8 hit_victim;            // this frame's hit: the fighter it hurt (entity index), -1 none
    s8 shield_victim;         // this frame's shield contact, -1 none
    s8 clank_other;           // this frame's clank: the other entity, -1 none
    u8 pending;               // made this frame, in play from the next (not traced, not tested)
    u8 air;                   // made in the air (the air's shoot offset)
    u8 reflected;             // reflected at least once (its hits no longer enter a staleness queue)
    u8 frozen;                // in its attacker hitlag this frame (nothing moves, its hitboxes keep their places)
    u8 shoot_next;            // the owner ordered the shoot (a status code's native): it takes it on its next update
    s16 hit_hurt;             // the hurtbox the last hit named (Link's arrows stick shorter in a head)
    u8 stick_head;
    u8 touched_hit;           // a boomerang's FLY made a hit (Attack.is_infliction): it turns back when the stop is over
    u8 no_stale;              // an item's attacks are not staled and take no freshness bonus (the Metal Blade: 5 -> 6.0 under the 1v1 multiplier)
    u8 over_hit;              // the stuck arrow's hitbox stands where its whole step ended on that record (claim ult.link.arrow)
    f32 over_pos[2];
    s32 hitlag;               // its attacker hitlag left (the trace's hitlag)
    f32 lerp;                 // a charge weapon's hitbox lerp ratio (the charge)
    u32 use;                  // a needle's staleness use: its owner's attack and status run when it was made (0: the weapon kinds that stale per hit)
    u8 pm_status;             // power_mul is the weapon's status multiplier (AttackModule +0x1E0: Dr. Mario's capsule), which the knockback's damage term does not take
    f32 stale_fix;            // the ink bullet's staleness multiplier, fixed when it is made (0: the kinds that read the queue at the hit; claim ult.inkling.ink-stale)
    f32 clank_power;          // the other side's damage in that clank
    u32 born;                 // the World tick it was made on
    f32 grav;                 // ULT_WK_TMPL_SHOT: its fall per frame
    s32 pkw[8];               // Steve's articles' own work (ult_pickel_obj.c)
    UltBallSt bl, bl_next;    // the charged balls' flicker (ult_article.c): the shown update and the one ahead
    Vec3 bl_save[4][2];       // their hitboxes' shown places while the sweep goes to the update ahead (the balls' and Gordo's)
    u8 bl_back;
    u8 abs_age;               // eaten by an absorber (PSI Magnet, ult_absorber.c): the ticks since + 1, 0 = not eaten
    s8 abs_by;                // ... the absorber's entity index
    f32 abs_heal;             // ... the heal it gives when it is gone
    f32 abs_cx, abs_cy;       // ... the magnet's centre of the update before (the circle turns about it, a moving absorber drags it a tick late)
    f32 abs_shrink;           // ... this tick's pull toward the centre
    f32 abs_ang, abs_rad;     // ... its angle (degrees) and radius around the magnet's centre
    u8 notest;                // made a hitbox in this tick's collide phase: the game tests it from the next tick (cleared in the late phase; wave 5)
    u8 sp_flag;               // the weapon enables the safe position: its first boxes show pos_prev swept from the founder's rhombus centre (ult_article_safe_pos.inc)
    u32 sp_done;              // the World tick + 1 its first set of boxes was placed on (0 = not yet)
    f32 pkf[8];
    f32 path_hist[40][2];       // a wave 5 weapon's path (Lucas's PK Thunder: the head's places of the last ticks, newest first)
    f32 hb_react[SM_HITBOXES]; // AttackModule::set_add_reaction_frame_revised per hitbox: frames added to the victim's reaction (wave 5, claim ult.hit.add-reaction)
    // a weapon on the interpreter (wave 10, ult_lua_wpn.c, status_interpreter.md 26a): its agent object's changes, its work variables, the status it asked for, the situation before this one
    UltLuaPod lua;
    UltWpnWork wk;
    s32 next_status;          // change_status asked by its lua (taken after the loop that asked), -1 none
    u8 prev_sit;              // the situation of the update before (G.PREV_SITUATION_KIND)
    u8 gcorrect;              // GroundModule::correct kind + 1 (0 = never set)
    s16 kt;                   // KineticModule::change_kinetic type (WEAPON_KINETIC_TYPE_*), -1 none
    u8 wpn_b[4];              // the weapon model's own bytes (the bike: ...)
    f32 wpn_f[6];             // and floats
    // its sound script's thread (Entity.scripts[ULT_SOUND_THREAD]; ult_sound.c ult_sound_weapon): the motion and frame it last ran at, the World tick + 1 of that run
    u64 snd_motion;
    f32 snd_frame;
    u32 snd_tick;
    f32 dmg_mul;              // the maker's damage-only status multiplier when it was made (a short hop's aerial: mini_jump_attack_mul; 0 = none; claim ult.gamewatch.bomb-damage)
    s16 poison_frames;        // AttackModule::set_poison_param(id, frames, interval, damage, _) of its boxes (Joker's fire: 361 / 45 / 1.0, Eigaon 321 / 40 / 1.5; 0 = not set)
    u8 poison_int;
    f32 poison_dmg;
} UltArticle;
_Static_assert(sizeof(UltArticle) <= sizeof(((Entity *)0)->game_ext), "UltArticle too big for Entity.game_ext");
static inline UltArticle *ult_art(Entity *e) { return (UltArticle *)e->game_ext; }
static inline const UltArticle *ult_cart(const Entity *e) { return (const UltArticle *)e->game_ext; }

bool ult_art_pending_safe_pos(const World *w, const Entity *owner);   // a weapon of this fighter enables the safe position and has not placed its first boxes (ult_article_safe_pos.inc)
extern const ArticleRules kUltArticleRules;
// The game's native code the interpreted statuses of some fighters rely on, run before the status's main each tick (Palutena's target search: claim ult.palutena.target)
void ult_article_native_status(World *w, Entity *e);
// A free-flying shot whose maker's FT_MOTION_RATE after the generate takes effect on time (Cloud's Blade Beam: sp_cloud_art 363), not a tick late as after a held weapon (claim ult.acmd.deferred-free-shot)
bool ult_article_prompt_rate(const Entity *made);

// ArticleModule::generate_article(owner, article_id): the fighter's article (NULL when the kind isn't
// modelled or the entity cap is reached).
Entity *ult_article_generate(World *w, Entity *owner, s32 article_id);
// A census hook (ultimatesim --census, PB-U-MODELS; NULL otherwise): told every generate request with the weapon it made (NULL: none). Changes nothing.
extern void (*ult_article_census_fn)(const World *w, const Entity *owner, s32 article_id, const Entity *made);
// generate_article_enable ignores the owner's own weapons of that id (the breaths)
bool ult_article_enable_many(const World *w, const Entity *owner, s32 article_id);
// ENTRY's start (ult_status.c): the fighters whose entrance makes a weapon (Inkling's squid) make it.
void ult_article_entry(World *w, Entity *owner);
const char *ult_article_entry_agent(const char *fighter, u32 i);
void ult_article_entry_props(World *w, Entity *owner);   // GameModule.entry (live play): the entrance props (pipe, Arwing, parasol ...; claim ult.entry.props)
// ArticleModule::is_exist / remove_exist on the owner's modelled articles of that id (the interpreted statuses' calls).
bool ult_article_exists(const World *w, const Entity *owner, s32 article_id);
bool ult_article_exists_or_made(const World *w, const Entity *owner, s32 article_id);   // (the sound thread's IS_EXIST_ARTICLE: also one the status's main makes later this tick)
// The flying PK Thunder head (Lucas's or Ness's) of the owner, the parent of its LINK_NO_PK_THUNDER; NULL when none
Entity *ult_article_pkthunder_link(const World *w, const Entity *owner);
// ArticleModule::set_visibility_whole(owner, article, on): the owner's articles of that id shown or hidden (UltArticle.visible; claim ult.article.visibility-whole)
void ult_article_set_visibility(World *w, const Entity *owner, s32 article_id, bool on);
void ult_article_set_visibility_th(World *w, const Entity *owner, s32 article_id, bool on, bool delayed);
// ArticleModule::get_num: how many of the owner's articles of that id are out
s32 ult_article_count(const World *w, const Entity *owner, s32 article_id);
s32 ult_article_thunder_active(const World *w, const Entity *owner, s32 kind);
void ult_article_tron_release(World *w, const Entity *owner);   // Robin's Thoron beams in TRON0 go to TRON1 (FighterSpecializer_Reflet::exit_special_n_tron_hold)
void ult_article_remove(World *w, const Entity *owner, s32 article_id);
// K. Rool's stock ends: his Crownerang and crown item go, listed in this frame and gone in the next (ult_ft_krool_art.inc)
void ult_krool_crown_articles_end(World *w, const Entity *owner);
// --- weapon agents on the interpreter (wave 10; ult_lua_wpn.c, research/ultimate/status_interpreter.md 26a) -------------------------------------------------------------------------
// A weapon whose own statuses are lua of its agent (Wario's bike) is an article like the others; ult_lua_wpn.c binds the weapon-side natives (WorkModule, StatusModule, KineticModule, GroundModule,
// MotionModule, LinkModule ... on the article) and calls these for what the game's C++ does around the lua: the model (ult_ft_wario_art.inc for the bike) answers them.
// The weapon's agent: its fighter's module and its agent name (the UltWeaponDef's fighter and agent); false for a weapon that is not on the interpreter.
bool ult_article_agent(World *w, const Entity *art, const char **module, const char **agent);
// The weapon agents a fighter's module has (every weapon def of that fighter with a lua agent, each once), up to max into out;
// returns how many. For loading them ahead of the match (ult_lua_prewarm).
u32 ult_article_fighter_agents(const char *fighter, const char **out, u32 max);
const char *ult_article_kind_agent(s32 kind);   // a weapon kind's agent name, NULL when it has no def
bool ult_prp_tether_joint(s32 kind, u64 *joint);   // a tether rope prop (ult_article_props.inc PRP_TETHER) and the owner's joint it leaves from
// Work variables of a weapon agent (a flag 0 / 1, an int, a float's bits): unwritten ids read 0.
u32 ult_wpn_get(const UltArticle *a, u32 id);
// The work values a hand-ported weapon keeps in fields of its own, as its agent's scripts read them (WorkModule::is_flag / get_int / get_float on the weapon): false for
// an id it does not keep (an interpreted weapon: ult_wpn_get). Samus's charge shot FLOAT_CHARGE; Ryu's / Ken's Hadoken FLAG_COMMAND, INT_TYPE, INT_STRENGTH (PB-E5-RYU).
bool ult_article_hand_work(const Entity *e, u32 id, u32 *v);
void ult_wpn_set(UltArticle *a, u32 id, u32 v);
// The weapon work-value table (PB-U-WLUA): what a weapon's own status / sound code would read for a work id, for every weapon the sim makes. An interpreted weapon
// answers from its work variables; a hand-ported one from the fields its port keeps (WEAPON_INSTANCE_WORK_ID_INT_LIFE = its life, Ridley's breath's BOUND_NUM = its
// bounces, the ink bullet's FLAG_HIT / HIT_WALL ...: ult_lua_wpn.c kHandWork). The ULT_AWK_* ids stand for module queries the code makes (Ground.is_touch, a hit this
// frame). Read only; false when the weapon keeps nothing for that id (the value then reads 0).
enum { ULT_AWK_TOUCH = 0xF0000001u, ULT_AWK_HIT = 0xF0000002u, ULT_AWK_STATUS_FRAME = 0xF0000003u };
bool ult_wpn_work(const World *w, const Entity *art, u32 id, u32 *v);
// The model's answers (defaults: nothing happens, no touch). kt: WEAPON_KINETIC_TYPE_*; kind: GROUND_CORRECT_KIND_*; mask: GROUND_TOUCH_FLAG_*; link_no: WEAPON_*_LINK_NO_*.
void ult_wpn_kinetic_change(World *w, Entity *art, s32 kt);
void ult_wpn_ground_correct(World *w, Entity *art, s32 kind);
bool ult_wpn_ground_touch(World *w, Entity *art, u32 mask);
void ult_wpn_motion(World *w, Entity *art, u64 motion, f32 frame, f32 rate, bool inherit);
void ult_wpn_link_event(World *w, Entity *art, s32 link_no, u64 event);
void ult_wpn_set_rate(World *w, Entity *art, f32 rate);
// A new status clears the weapon's status work (flags 0x21.., ints 0x11.., floats 0x01..) unless its init_settings kept it.
void ult_wpn_status_work(UltArticle *a, bool keep);
// The owner fighter of a weapon article (NULL if gone).
Entity *ult_wpn_owner(World *w, const Entity *art);

// ArticleModule::change_status / change_motion / motion_kind / get_joint_pos on a modelled article (Inkling's Roller; the others ignore them)
void ult_article_change_status(World *w, Entity *owner, s32 article_id, s32 status);
void ult_article_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);
extern bool ult_article_chm_inherit;   // set by the lua call just before ult_article_change_motion: ArticleModule::change_motion's `inherit frame` argument (transient, read within the call)
u64 ult_article_motion_kind(const World *w, const Entity *owner, s32 article_id);
bool ult_article_joint_pos(const World *w, const Entity *owner, s32 article_id, u64 joint, f32 out[3]);
// The same with an offset in the joint's own frame (an effect's or a box's offset on the joint).
bool ult_article_joint_pos_off(const World *w, const Entity *owner, s32 article_id, u64 joint, const f32 off[3], f32 out[3]);
// FighterSpecializer_Inkling::generate_rollerink / is_paintable_rollerink (claim ult.inkling.roller-ink)
Entity *ult_article_rollerink(World *w, Entity *owner);
bool ult_article_paintable(World *w, const Entity *owner);
// A template special's shot (ult_ft_tmpl.c; approximate): a straight (or falling) weapon with one
// hitbox on its top node, made at the owner's position plus the offset, facing the owner's way.
typedef struct UltShot {
    f32 vx, vy, grav;         // speed (forward, up), fall per frame
    s32 life;
    f32 ox, oy;               // offset from the owner (forward, up)
    f32 dmg, size;
    s32 angle;
    f32 kbg, bkb;
    u8 pierce;
} UltShot;
Entity *ult_article_shot(World *w, Entity *owner, const UltShot *d);
// Steve's articles (ult_pickel_obj.c): is the kind his; his weapon made by generate_article; a weapon's motion
// (its game script, by name or hash40); the phases' parts that are his kinds' own.
bool ult_pkobj_kind(s32 kind);
f32 ult_pkobj_anim_frame(const Entity *e);   // (the trace's anim_frame of Steve's cart: 0 until its hit)
bool ult_pkobj_ridden(const Entity *e);   // (Steve's cart with its rider)
f32 ult_pkforge_node_dy(const Entity *e);   // (the anvil's node while it rises: 0.3 up a frame from -1.2, claim ult.w52d.anvil-rise)
bool ult_pkobj_new_events(const Entity *e);   // (Steve's cart logs its hit as hit + damage with attacker_item: sp_pickel_steve_cart 395)
Entity *ult_pkobj_generate(World *w, Entity *owner, s32 article_id);
// WorkModule::get_int on one of Steve's objects from the interpreted statuses (the cart's WEAPON_PICKEL_TROLLEY_INSTANCE_WORK_ID_INT_PICKEL_JUMP_DISABLE_FRAME, 0x10000021)
s32 ult_pkobj_work_int(World *w, const Entity *obj, u32 id);
void ult_article_motion(World *w, Entity *e, const char *agent, u64 script);
void ult_pkobj_act(World *w, Entity *e);
void ult_pkobj_move(World *w, Entity *e);
void ult_pkobj_collide(World *w, Entity *e);
void ult_pkobj_late(World *w, Entity *e);
// The phases for an SM_KIND_ARTICLE entity of this game (ult_game.c, ult_hit.c dispatch here).
void ult_article_act(World *w, Entity *e);
void ult_article_move(World *w, Entity *e);
void ult_article_collide(World *w, Entity *e);
void ult_article_place(World *w, Entity *e);
void ult_article_late(World *w, Entity *e);
// A weapon's game script op (ult_game.c script_flow); the core's next op or a branch target.
u32 ult_article_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
void ult_master_axe_event(World *w, Entity *owner, u64 event);   // (wave 37d: Byleth's landing statuses tell the axe)
// Does the probe log this weapon kind's hits as a hit event plus a damage event naming the item (the recordings of 2026-10-26 afternoon on; the older
// traces of Fox / Mario show the damage event alone)?
bool ult_article_new_events(const Entity *e);
// Does a hit by this weapon leave it without hitlag (Samus's super missile explodes at once; its damage event's hitlag_attacker is 0)?
bool ult_article_no_attacker_lag(const Entity *e);
bool ult_article_knocks_back_as_owner(const Entity *e);   // the hit slides a grounded victim out of the owner's jostle box (claim ult.hit.knock-back-weapon)
// A weapon whose every hit stops it a fixed number of ticks (Greninja's full-charge shuriken: shoot_hit_stop_frame 3, its record shows 2): true with the attacker hitlag in *lag.
bool ult_article_own_use_skips(const Entity *e);   // does the staleness skip this weapon's own earlier pieces (Greninja's shuriken)?
bool ult_article_fixed_lag(const World *w, const Entity *e, s32 *lag);
// Min Min's left fist: its script's last-but-one flag (arg 27) is set but the victim stops all the same (sp_tantan_fsmash_hit 343: Fox hitlag 11)
bool ult_article_fist_stops_victim(const Entity *art);
// Is this weapon's damage-0 hit left out of the trace's events (Snake's Nikita missile in flight)?
bool ult_article_silent_zero(const Entity *art);
bool ult_article_shield_logged(const Entity *art);   // (Pyra's / Mythra's sword: its contact with a shield is a bare shield event, as the Yoshi egg's; claim ult.w51f.sword-shield)
// Is this weapon gone in the tick of its hit, so that the probe logs the victim's damage without an attacker (Young Link's arrow)?
bool ult_article_hit_bare(const Entity *art);
// Does this weapon's hitbox launch along its speed (ATTACK_LR_CHECK_SPEED) rather than its facing (the cross of Simon and Richter)?
bool ult_article_lr_speed(const Entity *art);
bool ult_article_lr_pos(const Entity *art);   // the Ice Shot with no speed: its launch runs away from its place (47g)
// The held item (ItemModule slot 0): ArticleModule::generate_article_have_item makes a modelled item and puts it in the owner's hand; ult_item_held is it (NULL none);
// the game script's THROW_ITEM_OFFSET lets it go from (ox forward, oy up) of the owner (ItemModule::throw_item); ult_item_throw returns false with nothing held.
Entity *ult_item_generate_have(World *w, Entity *owner, s32 article_id);
bool ult_item_pull_blocked(World *w, Entity *owner, s32 article_id);   // a have-item article's make refused: one out (Young / Toon Link's bombs: one in the hand)
f32 ult_veg_stop_damage(const Entity *atk, f32 dealt);   // the damage the Vegetable's hit stop reads (without its throw multiplier)
void ult_veg_pull(World *w, Entity *owner);   // Peach's / Daisy's down special puts a Vegetable in the hand (ult_ft_peach_art_pull.inc)
Entity *ult_item_held(World *w, Entity *owner);
Entity *ult_item_held_peek(World *w, const Entity *owner);   // (the same without forgetting a stale handle: a query that changes nothing, ult_split.c)
// Picking items up (ult_article_pickup.inc, PB-U-ITEMS): is an item lying in the fighter's item area (ItemModule::get_pickable_item_size LIGHT), take it into the hand
// (ItemModule::pickup_item; false with none), and the fighter that holds an item (NULL none).
bool ult_item_pickable(World *w, Entity *f);
void ult_blade_recall(World *w, Entity *owner);   // Mega Man's special with his Metal Blade out (stuck in the floor): it goes, LOST seven records later
bool ult_item_pickup(World *w, Entity *f);
bool ult_article_detonate(World *w, Entity *bomb);   // Link's Remote Bomb blast: the bomb goes off
bool ult_item_throw(World *w, Entity *owner, f32 ox, f32 oy);
bool ult_item_throw_data(const World *w, const Entity *owner, f32 *speed, f32 *angle);   // item.prc item_throw_data by the owner's throw motion (claim ult.item.throw-data)
bool ult_item_drop(World *w, Entity *owner);   // (the Z-drop: MA_MSC_CMD_ITEM_THROW_DROP_ITEM, claim ult.item.zdrop)
void ult_item_throw_angle(World *w, Entity *owner, f32 angle, f32 speed);   // (the status code's item!(7, angle, speed): Sheik's Burst Grenade, wave 17c)
// ArticleModule::shoot(owner, article_id): the owner's held weapon of that id is let go (Pit's arrow).
// `delayed`: the status code's native (Link's): the weapon takes the order on its next update; the game scripts' (Pit's, Samus's) act at once.
void ult_article_shoot(World *w, Entity *owner, s32 article_id, bool delayed);
// ArticleModule::change_status(owner, article_id, status): the owner's modelled article of that id takes the status (the charged balls' CHARGE, from the fighter's hold).
// A charged ball's reach as a multiple of its hitbox size: the model's scale at the charge over the model's own size (claim ult.ball.reach)
f32 ult_article_ball_reach(World *w, const Entity *e);
f32 ult_article_radius_scale(World *w, const Entity *e, const Hitbox *hb);   // the scale the hit loop puts on a weapon's box size (ult_hit_radius.c)
// The fighter a weapon's hits are credited to (Article.credit), NULL none.
Entity *ult_article_credit_fighter(World *w, const Entity *e);
// Detection (a fighter's Detect, ult_hit.c): the weapons' hitboxes against this fighter's reflector
// (ReflectorModule): a reflectable hitbox that reaches it is reflected (recorded; the weapon takes it
// in its late phase) and doesn't go on to the fighter's shield or hurtboxes.
void ult_article_detect_reflect(World *w, Entity *vic);
// Projectile against projectile (article_detect_articles with Ultimate's policy), once a frame.
void ult_article_detect_articles(World *w);
// Clank of a weapon's hitbox with another entity's (a fighter's): record it for the weapon's side.
void ult_article_clank(World *w, Entity *a, u32 hb, Entity *other, u32 ohb);
// Trace: the top-level "items" list (TRACE.md §2.2), "" without weapons.
void ult_trace_items(const World *w, FILE *o);
bool ult_sonic_spring_air(const World *w, const Entity *owner);   // Sonic's newest spring was made in the air (the Spring Jump's air speed mul)

#include "ult_article_tier1.h"
#include "ult_article_tier2.h"
#include "ult_article_tier3.h"
#include "ult_article_tier4.h"
#include "ult_ft_wiifit_art.h"
#include "ult_article_breath.h"
#include "ult_ft_ptrainer_art.h"
#include "ult_ft_snake_art.h"
#include "ult_article_explosion.h"
#include "ult_ft_wario_art.h"
#include "ult_ft_brave_art.h"
#include "ult_ft_rockman_art.h"
#include "ult_ft_szerosuit_art.h"
#include "ult_ft_jack_art_fire.h"
#include "ult_ft_kirby_art.h"
#include "ult_ft_pikachu_art.h"
#include "ult_ft_koopajr_art.h"
#include "ult_ft_rosetta_art.h"
#include "ult_ft_reflet_art.h"
#include "ult_ft_tantan_art.h"
#include "ult_ft_jack_art.h"
#include "ult_ft_simon_art.h"
#include "ult_ft_mewtwo_art.h"
#include "ult_ft_edge_art.h"
#include "ult_ft_trail_art.h"
#include "ult_ft_murabito_art_tree.h"
#include "ult_ft_shizue_art_rod.h"
#include "ult_ft_gaogaen_art.h"
#include "ult_ft_demon_art.h"
#include "ult_ft_rockman_art_buster.h"
#include "ult_ft_dolly_art.h"
#include "ult_ft_link_art.h"
#include "ult_ft_murabito_art_weeds.h"
#include "ult_ft_mii_art.h"
#include "ult_article_simple.h"
#include "ult_ft_koopajr_art_mechakoopa.h"
// R4-U-ITEMS (ult_article_throwaway.inc): FighterSpecializer_Reflet::throwaway_sword (the spent Levin Sword leaves his hand); ITEM_THROW's init with a spent tome in
// THROWAWAY_TABLE (the book in his hand; true: the throw plays item_light_throw_drop); macros::THROW_ITEM_REFLET (the book leaves the hand)
void ult_reflet_sword_throwaway(World *w, Entity *owner);
bool ult_reflet_book_have(World *w, Entity *owner);
void ult_reflet_book_throw(World *w, Entity *owner);
