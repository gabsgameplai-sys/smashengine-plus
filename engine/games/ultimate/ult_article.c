// ult_article.c — Ultimate's weapons on the core's projectile interface (ult_article.h).
//
// Modelled: Fox's blaster bullet (WEAPON_KIND_FOX_BLASTER_BULLET). Its statuses are lua2cpp_fox.nro's
// agent fox_blaster_bullet (registered by the agent's set-up at lua2cpp_fox+0x660; read with
// probes/switch/status_funcs.py and lua_status.py):
//   FLY  pre +0x17A0: SITUATION_KIND_AIR, WEAPON_KINETIC_TYPE_NORMAL, GROUND_CORRECT_KIND_AIR
//        main +0xCC0: the substatus +0x12B0 (the life: WEAPON_INSTANCE_WORK_ID_INT_LIFE counts down
//        each frame, at 0 the weapon is removed) and the loop +0x1480 (in its first 6 frames the
//        ground check looks the way it flies, then all round: GroundModule::is_touch -> STAY)
//   STAY pre +0x19E0 (WEAPON_KINETIC_TYPE_RESET), main +0xE00: hidden, motion "stay", attacks cleared
// Its game script is the agent's game_fly (fox.acmd): ATTACK 3% at once, ATK_POWER 2 two frames later,
// 1.4 seven after that. Its params: vl.prc param_blaster_bullet (life), param_special_n
// (blaster_shoot_x / _y, blaster_air_shoot_x / _y, blaster_shoot_speed).
// What main's weapon code does with them (the spawn point, the reflect) is read off the probe's traces
// (claims ult.fox.bullet-*).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_art_turn.h"
#include "ult_fxreq.h"
#include "ult_audit.h"
#include "ult_sound.h"
#include "ult_sound_native.h"
#include "ult_ft_gamewatch_art.h"
#include "ult_ft_duckhunt_art_gunman.h"
#include "ult_ft_robot_art.h"
#include "ult_ft_pikmin_art.h"
#include "ult_ft_pikmin_art_chain.h"
#include "ult_ft_tantan_art_grab.h"
#include "ult_ft_krool_art.h"
#include "ult_article_throwaway.h"
#include "ult_krool_crown.h"
#include "ult_krool_waist.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_math.h"
#include "ult_status.h"
#include "ult_work.h"
#include "sm_player.h"

#define H(s) ult_h40(s)

static u32 crc(const char *s) { return ult_crc32(s, strlen(s)); }

// --- the kinds --------------------------------------------------------------------------------------------

typedef struct UltWeaponDef {
    s32 kind;                 // WEAPON_KIND_*
    const char *fighter;      // the character whose article it is
    s32 article_id;           // its FIGHTER_<KIND>_GENERATE_ARTICLE_*
    const char *agent;        // its lua agent (the ACMD agent)
    const char *name;         // trace kind_name
    u32 flags;                // the shared flags (SM_ARTF_*) its ATTACK and its statuses give it
    const char *params;       // the bouncing shots' vl.prc group (param_fireball / param_drcapsule), else NULL
    f32 loop;                 // the weapon's motion loops at this frame (its animation is not imported: read off the trace), 0 = plays once
} UltWeaponDef;

// The shared flags (ARCHITECTURE §2.1): game_fly's ATTACK is reflectable and absorbable (its 25th/26th
// arguments); the bullet ends on a hit (param is_penetration 0), on a shield, and on the stage (FLY ->
// STAY). It meets no other hitbox, a fighter's or a weapon's (claim ult.fox.bullet-transcendent: the
// probe's two lasers passed through each other), so no CLANK flags, and its hitboxes lose SM_HBF_CLANK.
static const UltWeaponDef kWeapons[] = {
    { ULT_WK_FOX_BLASTER_BULLET, "fox", ULT_FOX_ARTICLE_BLASTER_BULLET, "fox_blaster_bullet", "fox_blaster_bullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_STAGE_END, NULL, 0.0F },
    // Fox's Illusion (claim ult.fox.illusion; sp_fox_ground): a hitbox on the owner's place one tick behind, the second one of the rush a shadow with none
    { ULT_WK_FOX_ILLUSION, "fox", ULT_FOX_ARTICLE_ILLUSION, "fox_illusion", "fox_illusion", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    // Falco Phantasm's afterimage (claim ult.falco.illusion, wave 18d): Fox's Illusion article with Falco's params and scripts
    { ULT_WK_FALCO_ILLUSION, "falco", ULT_FALCO_ARTICLE_ILLUSION, "falco_illusion", "falco_illusion", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    // Buddy's egg (claims ult.buddy.egg-*; sp_buddy_art): a missile-type shot thrown at param_bullet missile_angle, falling, spinning, bouncing off the floor on a rhombus, exploding at a hit or its life's end
    { ULT_WK_BUDDY_BULLET, "buddy", ULT_BUDDY_ARTICLE_BULLET, "buddy_bullet", "buddy_bullet", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_bullet", 0.0F },
    // Sephiroth's flare (claims ult.edge.fire-*; sp_edge_art): accelerates along its facing, bursts a frame after the hit
    { ULT_WK_EDGE_FIRE, "edge", ULT_EDGE_ARTICLE_FIRE, "edge_fire", "edge_fire", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_fire", 0.0F },
    // Cloud's Blade Beam (claims ult.cloud.wave-*; sp_cloud_art): a wave along the floor at param_wave speed_ground, its power falling at frame 18 (the script), gone at a hit
    { ULT_WK_CLOUD_WAVE, "cloud", ULT_CLOUD_ARTICLE_WAVE, "cloud_wave", "cloud_wave", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_wave", 0.0F },
    // Ryu's Hadoken (claims ult.ryu.hadoken-*; sp_ryu_art): a straight shot at param_hadoken speed_<strength> for life_<strength> ticks, gone the update after its hit
    { ULT_WK_RYU_HADOKEN, "ryu", ULT_RYU_ARTICLE_HADOKEN, "ryu_hadoken", "ryu_hadoken", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_hadoken", 0.0F },
    // Ken's Hadoken: Ryu's twin on his own params (claim ult.ken.hadoken; sp_ken_art)
    { ULT_WK_KEN_HADOKEN, "ken", ULT_KEN_ARTICLE_HADOKEN, "ken_hadoken", "ken_hadoken", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_hadoken", 0.0F },
    // Bayonetta's shot (claims ult.bayonetta.bullet-*; sp_bayonetta_art): from her gun joint, param_specialn_bullet speed along shoot_angle, life 10
    { ULT_WK_BAYO_BULLET, "bayonetta", ULT_BAYO_ARTICLE_BULLET, "bayonetta_specialn_bullet", "bayonetta_specialn_bullet", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_specialn_bullet", 0.0F },
    // (PB-W-U-DESYNC4: the Wicked Weave limbs of her smashes, scripted weapons on her place: ult_article_scripted.inc, claim ult.bayonetta.wicked-weave)
    { ULT_WK_BAYO_WWARM, "bayonetta", ULT_BAYO_ARTICLE_WWARM, "bayonetta_wickedweavearm", "bayonetta_wickedweavearm", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    { ULT_WK_BAYO_WWLEG, "bayonetta", ULT_BAYO_ARTICLE_WWLEG, "bayonetta_wickedweaveleg", "bayonetta_wickedweaveleg", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    // Steve's piston (claim ult.pickel.piston): the forward and up throws' scripted weapon on his place, its box on the thrown fighter (ult_article_scripted.inc)
    { ULT_WK_PICKEL_PUSHOBJECT, "pickel", ULT_PICKEL_ARTICLE_PUSHOBJECT, "pickel_pushobject", "pickel_pushobject", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    // Palutena's articles (claims ult.palutena.*; sp_palutena_art): the reticle on the target and its auto-aim bullets, Explosive Flame and its reserve
    { ULT_WK_PAL_RETICLE, "palutena", ULT_PAL_ARTICLE_RETICLE, "palutena_autoreticle", "palutena_autoreticle", 0, NULL, 0.0F },
    { ULT_WK_PAL_AIMBULLET, "palutena", ULT_PAL_ARTICLE_AIMBULLET, "palutena_autoaimbullet", "palutena_autoaimbullet", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_autoaimbullet", 0.0F },
    { ULT_WK_PAL_RESERVE, "palutena", ULT_PAL_ARTICLE_RESERVE, "palutena_explosiveflame", "palutena_explosiveflame_reserve", 0, NULL, 0.0F },
    { ULT_WK_PAL_FLAME, "palutena", ULT_PAL_ARTICLE_FLAME, "palutena_explosiveflame", "palutena_explosiveflame", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_explosiveflame", 0.0F },
    // Captain Falcon's Blue Falcon (his entrance) and Falcon Punch's copy (claims ult.captain.*; sp_captain_art): articles with a model and no hitbox, at his place, their motion counting on
    { ULT_WK_CAPTAIN_BLUEFALCON, "captain", ULT_CAPTAIN_ARTICLE_BLUEFALCON, "captain_bluefalcon", "captain_bluefalcon", 0, NULL, 0.0F },
    { ULT_WK_CAPTAIN_FALCONPUNCH, "captain", ULT_CAPTAIN_ARTICLE_FALCONPUNCH, "captain_falconpunch", "captain_falconpunch", 0, NULL, 0.0F },
    // Zelda's Din's Fire (claim ult.zelda.dein-exists): only its existence is modelled (the side special's charge counts down while it is out), for param_dein life ticks; no flight, no hitbox
    { ULT_WK_ZELDA_DEIN, "zelda", ULT_ZELDA_ARTICLE_DEIN, "zelda_dein", "zelda_dein", 0, "param_dein", 0.0F },
    // Greninja's Water Shuriken (claims ult.gekkouga.shuriken-*; sp_gekkouga_art): held on his hand while it charges, let go by the script's shoot into a straight flight at param_shuriken speed_min (a tap), then slowing
    { ULT_WK_GEK_SHURIKEN, "gekkouga", ULT_GEK_ARTICLE_SHURIKEN, "gekkouga_shuriken", "gekkouga_shuriken", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_shuriken", 0.0F },
    // Peach's / Daisy's Toad (a model that follows the owner) and its spores (claims ult.peach.toad-*, ult_ft_peach_art.inc)
    { ULT_WK_PEACH_KINOPIO, "peach", ULT_PEACH_ARTICLE_KINOPIO, "peach_kinopio", "peach_kinopio", 0, NULL, 0.0F },
    { ULT_WK_PEACH_SPORE, "peach", ULT_PEACH_ARTICLE_SPORE, "peach_kinopiospore", "peach_kinopiospore", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_kinopiospore", 0.0F },
    { ULT_WK_PEACH_DAIKON, "peach", ULT_PEACH_ARTICLE_DAIKON, "peach_daikon", "peachdaikon", SM_ARTF_PROJECTILE, NULL, 0.0F },
    { ULT_WK_DAISY_DAIKON, "daisy", ULT_PEACH_ARTICLE_DAIKON, "daisy_daikon", "daisydaikon", SM_ARTF_PROJECTILE, NULL, 0.0F },
    { ULT_WK_DAISY_KINOPIO, "daisy", ULT_PEACH_ARTICLE_KINOPIO, "daisy_kinopio", "daisy_kinopio", 0, NULL, 0.0F },
    { ULT_WK_DAISY_SPORE, "daisy", ULT_PEACH_ARTICLE_SPORE, "daisy_kinopiospore", "daisy_kinopiospore", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_kinopiospore", 0.0F },
    { ULT_WK_GEK_WATER, "gekkouga", ULT_GEK_ARTICLE_WATER, "gekkouga_water", "gekkouga_water", SM_ARTF_PIERCE, "param_water", 0.0F },   // (Hydro Pump's water columns, ult_ft_gekkouga_art.inc)
    // wave 4 (research/ultimate/status_interpreter.md 20a; ult_article_tier1.inc): Kamui's Dragon Fang Shot and the models of her other specials
    { ULT_WK_KAMUI_RYUSENSYA, "kamui", ULT_KAMUI_ARTICLE_RYUSENSYA, "kamui_ryusensya", "kamui_ryusensya", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_ryusensya", 0.0F },
    { ULT_WK_KAMUI_DRAGONHAND, "kamui", ULT_KAMUI_ARTICLE_DRAGONHAND, "kamui_dragonhand", "kamui_dragonhand", 0, NULL, 0.0F },
    { ULT_WK_KAMUI_SPEARHAND, "kamui", ULT_KAMUI_ARTICLE_SPEARHAND, "kamui_spearhand", "kamui_spearhand", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_spearhand", 0.0F },
    { ULT_WK_KAMUI_WATERDRAGON, "kamui", ULT_KAMUI_ARTICLE_WATERDRAGON, "kamui_waterdragon", "kamui_waterdragon", 0, NULL, 0.0F },
    // Pac-Man's key (claims ult.pacman.key-*; sp_pacman_art): the Bonus Fruit at full charge, an ITEM thrown straight at 3.8, through what it hits
    { ULT_WK_PACMAN_KEY, "pacman", ULT_PACMAN_ARTICLE_KEY, "pacman_key", "pacman_key", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    { ULT_WK_PACMAN_CHERRY, "pacman", ULT_PACMAN_ARTICLE_CHERRY, "pacman_cherry", "pacman_cherry", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_PACMAN_STRAWBERRY, "pacman", ULT_PACMAN_ARTICLE_CHERRY + 1, "pacman_strawberry", "pacman_strawberry", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_PACMAN_ORANGE, "pacman", ULT_PACMAN_ARTICLE_CHERRY + 2, "pacman_orange", "pacman_orange", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_PACMAN_APPLE, "pacman", ULT_PACMAN_ARTICLE_CHERRY + 3, "pacman_apple", "pacman_apple", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_PACMAN_MELON, "pacman", ULT_PACMAN_ARTICLE_CHERRY + 4, "pacman_melon", "pacman_melon", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_PACMAN_BOSS, "pacman", ULT_PACMAN_ARTICLE_CHERRY + 5, "pacman_boss", "pacman_boss", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_PACMAN_BELL, "pacman", ULT_PACMAN_ARTICLE_CHERRY + 6, "pacman_bell", "pacman_bell", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    // Pac-Man's Fire Hydrant (claims ult.pacman.hydrant-*; sp_pacman_art): dropped from his place at the down special's frame 9, a floor to stand on once it lands, its water at first_shoot_frame
    { ULT_WK_PACMAN_HYDRANT, "pacman", ULT_PACMAN_ARTICLE_HYDRANT, "pacman_firehydrant", "pacman_firehydrant", SM_ARTF_PIERCE, "param_firehydrant", 0.0F },
    { ULT_WK_PACMAN_WATER, "pacman", ULT_PACMAN_ARTICLE_WATER, "pacman_firehydrantwater", "pacman_firehydrantwater", SM_ARTF_PIERCE, "param_firehydrantwater", 0.0F },
    // Pyra / Mythra's Photon Edge clones (claims ult.elight.bunshin-*; sp_elight_art): a clone of the fighter at each slash, with the slash's hitboxes on its own node
    { ULT_WK_ELIGHT_BUNSHIN, "elight", ULT_ELIGHT_ARTICLE_BUNSHIN, "elight_bunshin", "elight_bunshin", SM_ARTF_PIERCE, NULL, 0.0F },
    // Sephiroth's flame (sp_edge_art 496): a plain flight for param_flare1 life frames, then its end
    { ULT_WK_EDGE_FLARE1, "edge", ULT_EDGE_ARTICLE_FLARE1, "edge_flare1", "edge_flare1", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_flare1", 0.0F },
    // Sephiroth's burst (sp_edge_art 658): stands where the counter made it
    { ULT_WK_EDGE_FLASH, "edge", ULT_EDGE_ARTICLE_FLASH, "edge_flash", "edge_flash", SM_ARTF_PIERCE, "param_flash", 0.0F },
    // Buddy's Grenade Egg (claims ult.buddy.bomb-*; sp_buddy_art 630): thrown up and back at a random angle, spinning, bouncing by the egg's rules, exploding at the end of its life
    { ULT_WK_BUDDY_BOMB, "buddy", ULT_BUDDY_ARTICLE_BOMB, "buddy_bomb", "buddy_bomb", SM_ARTF_PIERCE, "param_buddybomb", 0.0F },
    // Falco's bullet: Fox's again (lua2cpp_falco registers the same statuses), Falco's params and scripts (claim ult.falco.bullet)
    { ULT_WK_FALCO_BLASTER_BULLET, "falco", ULT_FALCO_ARTICLE_BLASTER_BULLET, "falco_blaster_bullet", "falco_blaster_bullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_STAGE_END, NULL, 0.0F },
    // Wolf's bullet: the same agent code (lua2cpp_wolf registers WEAPON_FOX_BLASTER_BULLET's statuses), Wolf's params and scripts (claim ult.wolf.bullet, unverified)
    { ULT_WK_WOLF_BLASTER_BULLET, "wolf", ULT_WOLF_ARTICLE_BLASTER_BULLET, "wolf_blaster_bullet", "wolf_blaster_bullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_STAGE_END, NULL, 0.0F },
    // The bouncing shots (claim ult.article.bounce-shot, unverified): a straight throw at param angle, falling by gravity_accel, bouncing off the floor
    { ULT_WK_MARIO_FIREBALL, "mario", ULT_MARIO_ARTICLE_FIREBALL, "mario_fireball", "mario_fireball",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_fireball", 0.0F },
    { ULT_WK_LUIGI_FIREBALL, "luigi", ULT_LUIGI_ARTICLE_FIREBALL, "luigi_fireball", "luigi_fireball",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_fireball", 12.0F },
    { ULT_WK_MARIOD_DRCAPSULE, "mariod", ULT_MARIOD_ARTICLE_DRCAPSULE, "mariod_drcapsule", "mariod_drcapsule",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_drcapsule", 0.0F },
    // Pit's arrow (claim ult.pit.arrow; sp_pit_arrow): held on the bow from the generate, let go by the script's shoot, then a straight flight at param_bowarrow speed
    { ULT_WK_PIT_BOWARROW, "pit", ULT_PIT_ARTICLE_BOWARROW, "pit_bowarrow", "pit_bowarrow",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_bowarrow", 0.0F },
    // Dark Pit's arrow (claim ult.pitb.arrow; sp_pitb_ground): Pit's with the Silver Bow's params
    { ULT_WK_PITB_BOWARROW, "pitb", ULT_PIT_ARTICLE_BOWARROW, "pitb_bowarrow", "pitb_bowarrow",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_bowarrow", 0.0F },
    // Link's arrow (claim ult.link.arrow; sp_link_arrow): Pit's arrow's hold and shot, at an angle, falling, and stuck where it lands
    { ULT_WK_LINK_BOWARROW, "link", ULT_LINK_ARTICLE_BOWARROW, "link_bowarrow", "link_bowarrow",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_bowarrow", 0.0F },
    // Toon Link's arrow (claim ult.toonlink.arrow; sp_toonlink_arrow*): Link's arrow with his params (speed 2 .. 4.4, 5 degrees up, a small fall)
    { ULT_WK_TOONLINK_BOWARROW, "toonlink", ULT_LINK_ARTICLE_BOWARROW, "toonlink_bowarrow", "toonlink_bowarrow",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_bowarrow", 0.0F },
    // Young Link's arrow and boomerang (claims ult.younglink.arrow / -boomerang; sp_younglink_art / _away): Link's with his own params and places
    { ULT_WK_YOUNGLINK_BOWARROW, "younglink", ULT_LINK_ARTICLE_BOWARROW, "younglink_bowarrow", "younglink_bowarrow",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_bowarrow", 0.0F },
    { ULT_WK_YOUNGLINK_BOOMERANG, "younglink", ULT_LINK_ARTICLE_BOOMERANG, "younglink_boomerang", "younglink_boomerang",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_boomerang", 0.0F },
    // Samus's super missile (claim ult.samus.supermissile; sp_samus_missile)
    { ULT_WK_SAMUS_SUPERMISSILE, "samus", ULT_SAMUS_ARTICLE_SUPERMISSILE, "samus_supermissile", "samus_supermissile",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_supermissile", 0.0F },
    // Samus's homing missile (claim ult.samus.missile-homing; sp_samus_missile_n / _air)
    { ULT_WK_SAMUS_MISSILE, "samus", ULT_SAMUS_ARTICLE_MISSILE, "samus_missile", "samus_missile",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_missile", 0.0F },
    // Samus's charge shot (claim ult.samus.cshot; sp_samus_cshot): held while the charge builds, shot at the charge's speed with its hitbox lerped by the charge
    { ULT_WK_SAMUS_CSHOT, "samus", ULT_SAMUS_ARTICLE_CSHOT, "samus_cshot", "samus_cshot",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_cshot", 0.0F },
    // Dark Samus's charge shot, missile and super missile (twins of Samus's: lua2cpp_samusd registers the same statuses; her own params; sp_samusd_art)
    { ULT_WK_SAMUSD_CSHOT, "samusd", ULT_SAMUSD_ARTICLE_CSHOT, "samusd_cshot", "samusd_cshot",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_cshot", 0.0F },
    { ULT_WK_SAMUSD_MISSILE, "samusd", ULT_SAMUSD_ARTICLE_MISSILE, "samusd_missile", "samusd_missile",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_missile", 0.0F },
    { ULT_WK_SAMUSD_SUPERMISSILE, "samusd", ULT_SAMUSD_ARTICLE_SUPERMISSILE, "samusd_supermissile", "samusd_supermissile",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_supermissile", 0.0F },
    // Ridley's Plasma Breath fireball (claims ult.ridley.breath-*; sp_ridley_art / _away): launched at param_breath's angle and speed, falling by accel_y a tick, bouncing off the floor, 50 ticks
    { ULT_WK_RIDLEY_BREATH, "ridley", ULT_RIDLEY_ARTICLE_BREATH, "ridley_breath", "ridley_breath", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_breath", 0.0F },
    // Villager's articles (claims ult.murabito.*; sp_murabito_art): the Lloid Rocket (READY, FLY, BURST), the balloons and helmet of Balloon Trip, the seed and sprout of Timber, the entrance's house
    { ULT_WK_MURABITO_CLAYROCKET, "murabito", ULT_MURABITO_ARTICLE_CLAYROCKET, "murabito_clayrocket", "murabito_clayrocket", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_clayrocket", 0.0F },
    { ULT_WK_MURABITO_BALLOON, "murabito", ULT_MURABITO_ARTICLE_BALLOON, "murabito_balloon", "murabito_balloon", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_HELMET, "murabito", ULT_MURABITO_ARTICLE_HELMET, "murabito_helmet", "murabito_helmet", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_SEED, "murabito", ULT_MURABITO_ARTICLE_SEED, "murabito_seed", "murabito_seed", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_SPROUT, "murabito", ULT_MURABITO_ARTICLE_SPROUT, "murabito_sprout", "murabito_sprout", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_TREE, "murabito", ULT_MURABITO_ARTICLE_TREE, "murabito_tree", "murabito_tree", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_tree", 0.0F },   // (wave 35e: Timber's tree, ult_ft_murabito_art_tree.inc)
    { ULT_WK_MURABITO_WATER, "murabito", ULT_MURABITO_ARTICLE_WATER, "murabito_sprinkling_water", "murabito_sprinkling_water", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_sprinkling_water", 0.0F },
    { ULT_WK_MURABITO_STUMP, "murabito", 0x100, "murabito_stump", "murabito_stump", 0, NULL, 0.0F },   // (made by the tree itself)
    { ULT_WK_MURABITO_HOUSE, "murabito", ULT_MURABITO_ARTICLE_HOUSE, "murabito_house", "murabito_house", 0, NULL, 0.0F },
    { ULT_WK_MURABITO_FIREWORK, "murabito", ULT_MURABITO_ARTICLE_FIREWORK, "murabito_firework", "murabito_firework", SM_ARTF_SHIELDABLE, NULL, 0.0F },   // (wave 53b: the up smash's firework, ult_ft_murabito_art_weeds.inc)
    // (PB-W-U-DESYNC4: the dash attack's flowerpot and the forward smash's bowling ball, ult_ft_murabito_art_weeds.inc; their game_throwed / game_fall boxes are reflectable in the game, not here; is_penetration 1)
    { ULT_WK_MURABITO_FLOWERPOT, "murabito", ULT_MURABITO_ARTICLE_FLOWERPOT, "murabito_flowerpot", "murabito_flowerpot", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_flowerpot", 0.0F },   // (no reflect: not modelled)
    { ULT_WK_SHIZUE_POT, "shizue", ULT_SHIZUE_ARTICLE_POT, "shizue_pot", "shizue_pot", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_pot", 0.0F },   // (wave PT1219 round 6: Isabelle's, the same lua and params)
    { ULT_WK_MURABITO_BOWLINGBALL, "murabito", ULT_MURABITO_ARTICLE_BOWLINGBALL, "murabito_bowlingball", "murabito_bowlingball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_bowlingball", 0.0F },
    { ULT_WK_MURABITO_WEEDS, "murabito", ULT_MURABITO_ARTICLE_WEEDS, "murabito_weeds", "murabito_weeds", 0, NULL, 0.0F },   // (wave 53b: the down tilt's weed)
    // Sonic's spring (claims ult.sonic.spring-*; sp_sonic_art): made under him by the up special, squats, springs for 48 frames, waits; it removes itself after param_gimmickjump exist_frame
    { ULT_WK_SONIC_GIMMICKJUMP, "sonic", ULT_SONIC_ARTICLE_GIMMICKJUMP, "sonic_gimmickjump", "sonic_gimmickjump", 0, "param_gimmickjump", 0.0F },
    // Byleth's Failnaught (claims ult.master.arrow-*; sp_master_art): the arrow is held on the bow, let go by the shoot and flies straight at param_arrow1 speed_x for life frames; the other weapons are the models of his other specials
    { ULT_WK_MASTER_ARROW1, "master", ULT_MASTER_ARTICLE_ARROW1, "master_arrow1", "master_arrow1", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_arrow1", 0.0F },
    { ULT_WK_MASTER_ARROW2, "master", ULT_MASTER_ARTICLE_ARROW2, "master_arrow2", "master_arrow2", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_arrow2", 0.0F },
    { ULT_WK_MASTER_BOW, "master", ULT_MASTER_ARTICLE_BOW, "master_bow", "master_bow", 0, NULL, 0.0F },
    { ULT_WK_MASTER_AXE, "master", ULT_MASTER_ARTICLE_AXE, "master_axe", "master_axe", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_axe", 0.0F },
    // Ness's yo-yo head (PB-W-U-DESYNC4, claim ult.ness.yoyo-hit): the up / down smash's boxes are its own game scripts', on Ness's Throw joint (ult_article_scripted.inc)
    { ULT_WK_NESS_YOYO_HEAD, "ness", ULT_NESS_ARTICLE_YOYO_HEAD, "ness_yoyohead", "ness_yoyohead", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    { ULT_WK_MASTER_SPEAR, "master", ULT_MASTER_ARTICLE_SPEAR, "master_spear", "master_spear", 0, NULL, 0.0F },
    { ULT_WK_MASTER_SWORD, "master", ULT_MASTER_ARTICLE_SWORD, "master_sword", "master_sword", 0, NULL, 0.0F },
    { ULT_WK_MASTER_BATON, "master", ULT_MASTER_ARTICLE_BATON, "master_baton", "master_baton", 0, NULL, 0.0F },
    { ULT_WK_MASTER_SWORDFLARE, "master", ULT_MASTER_ARTICLE_SWORD2, "master_swordflare", "master_swordflare", 0, NULL, 0.0F },
    // Snake's grenade (claims ult.snake.grenade-*; sp_snake_art): an item he pulls the pin of (the pin is a model), throws on an arc (param_special_n throw_*), bouncing on the floor, exploding after param_snakegrenade life
    { ULT_WK_SNAKE_GRENADE_ITEM, "snake", ULT_SNAKE_ARTICLE_GRENADE, "snake_grenade", "snake_grenade", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_snakegrenade", 0.0F },
    { ULT_WK_SNAKE_GRENADE_PIN, "snake", ULT_SNAKE_ARTICLE_GRENADE_PIN, "snake_grenade_pin", "snake_grenade", 0, NULL, 0.0F },
    // the morph ball's bomb (claim ult.samusd.bomb; sp_samusd_art): up at firing_speed_y, falling, bursting when its life is out; its hits do not end it
    { ULT_WK_SAMUS_BOMB, "samus", ULT_SAMUS_ARTICLE_BOMB, "samus_bomb", "samus_bomb", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_bomb", 0.0F },
    { ULT_WK_SAMUSD_BOMB, "samusd", ULT_SAMUSD_ARTICLE_BOMB, "samusd_bomb", "samusd_bomb", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_bomb", 0.0F },
    // Mega Man's Metal Blade (claim ult.rockman.blade; sp_rockman_buster): an item the neutral special makes and throws; it goes through what it hits (param_metalblade is_penetration 1)
    { ULT_WK_ROCKMAN_METALBLADE, "rockman", ULT_ROCKMAN_ARTICLE_METALBLADE, "rockman_metalblade", "rockman_metalblade",
      SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_metalblade", 0.0F },
    // Pikachu's thunder jolt (claim ult.pikachu.jolt; sp_pikachu_jolt): its hitbox rides the Sphere node of its own model, which swings over the floor and lands 26 on
    { ULT_WK_PIKACHU_DENGEKI, "pikachu", ULT_PIKACHU_ARTICLE_DENGEKIDAMA, "pikachu_dengeki", "pikachu_dengeki",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    // the boomerangs (claim ult.link.boomerang; sp_link_boomerang, sp_toonlink_boomerang): held, thrown by the script's shoot, flying out slowing, turning back at a hit, steering at the owner's waist
    { ULT_WK_LINK_BOOMERANG, "link", ULT_LINK_ARTICLE_BOOMERANG, "link_boomerang", "link_boomerang",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_boomerang", 0.0F },
    { ULT_WK_TOONLINK_BOOMERANG, "toonlink", ULT_LINK_ARTICLE_BOOMERANG, "toonlink_boomerang", "toonlink_boomerang",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_boomerang", 0.0F },
    // Toon Link's bomb (claim ult.toonlink.bomb; sp_toonlink_bomb)
    { ULT_WK_TOONLINK_BOMB, "toonlink", ULT_TOONLINK_ARTICLE_TOONLINKBOMB, "toonlink_bomb", "toonlink_bomb",
      SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_toonlinkbomb", 0.0F },
    // Link's bomb (claim ult.link.bomb; sp_link_bomb): an item the down special pulls into the hand (generate_article_have_item) and a throw lets go; it bounces on the floor, bounces off a fighter and rests
    { ULT_WK_LINK_BOMB, "link", ULT_LINK_ARTICLE_LINKBOMB, "link_bomb", "link_bomb",
      SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_linkbomb", 0.0F },
    // Young Link's bomb (claim ult.younglink.bomb; sp_younglink_art): Link's item with linkbomb_limit_frame 220: held in the hand, it explodes on its owner
    { ULT_WK_YOUNGLINK_BOMB, "younglink", ULT_YOUNGLINK_ARTICLE_BOMB, "younglink_bomb", "younglink_bomb",
      SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_linkbomb", 0.0F },
    // Sheik's needle (claim ult.sheik.needle; sp_sheik_needle*): a straight flight (param_needle speed, life), a hop on the match's first hit, a stay on the stage
    { ULT_WK_SHEIK_NEEDLE, "sheik", ULT_SHEIK_ARTICLE_NEEDLE, "sheik_needle", "sheik_needle",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_needle", 0.0F },
    // Inkling's ink (claim ult.inkling.ink-bullet; sp_inkling_ink*): a bullet every shoot_interval_frame of the neutral special's shoot status, flying at default_speed along the
    // aim with a fall of accel_y a frame, a life that grows with the bullets already shot, gone at the stage
    { ULT_WK_INKLING_INKBULLET, "inkling", ULT_INKLING_ARTICLE_INKBULLET, "inkling_inkbullet", "inkling_inkbullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_inkbullet", 0.0F },
    // Inkling's entrance squid (claim ult.inkling.squid-entry; sp_inkling_roller, sp_inkling_splashbomb): shown for the entrance's first 16 frames, gone with the entrance
    { ULT_WK_INKLING_SQUID, "inkling", ULT_INKLING_ARTICLE_SQUID, "inkling_squid", "inkling_squid", 0, NULL, 0.0F },
    // Inkling's Roller (claim ult.inkling.roller; sp_inkling_roller): the side special's vehicle; its attacks are its motions' scripts, on its model's neck node; the fighter's status code
    // changes its status and motion. The ink it leaves (claim ult.inkling.roller-ink) stays on the floor for param_rollerink's life
    { ULT_WK_INKLING_ROLLER, "inkling", ULT_INKLING_ARTICLE_ROLLER, "inkling_roller", "inkling_roller", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    { ULT_WK_INKLING_ROLLERINK, "inkling", ULT_INKLING_ARTICLE_ROLLERINK, "inkling_rollerink", "inkling_rollerink", 0, "param_rollerink", 0.0F },
    // Inkling's Splat Bomb (claim ult.inkling.splatbomb; sp_inkling_splashbomb): held in the hand, thrown on the charge, bouncing on the floor, exploding when its life is out
    { ULT_WK_INKLING_SPLASHBOMB, "inkling", ULT_INKLING_ARTICLE_SPLASHBOMB, "inkling_splashbomb", "inkling_splashbomb",
      SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_splashbomb", 0.0F },
    // the charged balls (claims ult.ball.*; sp_mewtwo_shadowball, sp_lucario_aurasphere): held through START and CHARGE, let go by the script's shoot into a straight flight that wavers (SHOOT)
    { ULT_WK_MEWTWO_SHADOWBALL, "mewtwo", ULT_MEWTWO_ARTICLE_SHADOWBALL, "mewtwo_shadowball", "mewtwo_shadowball",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_shadowball", 0.0F },
    // Lucario's Force Palm burst (claim ult.lucario.qigong; sp_lucario_palmhit): made at frame 24 of SPECIAL_S param_special_s offset_x ahead and offset_y up, three boxes for two frames, gone at its script's end
    { ULT_WK_LUCARIO_QIGONG, "lucario", ULT_LUCARIO_ARTICLE_QIGONG, "lucario_qigong", "lucario_qigong", SM_ARTF_PIERCE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    { ULT_WK_LUCARIO_AURABALL, "lucario", ULT_LUCARIO_ARTICLE_AURABALL, "lucario_auraball", "lucario_auraball",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_auraball", 0.0F },
    // Ness's PK Flash (claims ult.flash.*; sp_ness_pkflash): flies on the fighter's order, stops (TAME) when the button is let go, then explodes (BANG)
    { ULT_WK_NESS_PK_FLASH, "ness", ULT_NESS_ARTICLE_PK_FLASH, "ness_pkflash", "ness_pk_flash",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_pkflash", 0.0F },
    // Robin's thunder (claims ult.tome.*; sp_reflet_thunder): Thunder / Elthunder / Arcthunder by the tome's kind, the bolt of Arcthunder turns into a spark where it hits
    { ULT_WK_REFLET_THUNDER, "reflet", ULT_REFLET_ARTICLE_THUNDER, "reflet_thunder", "reflet_thunder",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_thunder", 0.0F },
    // King Dedede's Gordo (claims ult.gordo.*; sp_dedede_gordo): held, thrown, spinning and bouncing, hopping away from what it hit, then dead
    { ULT_WK_DEDEDE_GORDO, "dedede", ULT_DEDEDE_ARTICLE_GORDO, "dedede_gordo", "dedede_gordo",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_gordo", 0.0F },
};

static bool bullet_kind(s32 kind) { return kind == ULT_WK_FOX_BLASTER_BULLET || kind == ULT_WK_WOLF_BLASTER_BULLET || kind == ULT_WK_FALCO_BLASTER_BULLET; }
static bool arrow_kind(s32 kind) { return kind == ULT_WK_PIT_BOWARROW || kind == ULT_WK_PITB_BOWARROW; }
static bool smissile_kind(s32 kind) { return kind == ULT_WK_SAMUS_SUPERMISSILE || kind == ULT_WK_SAMUSD_SUPERMISSILE; }
static bool hmissile_kind(s32 kind) { return kind == ULT_WK_SAMUS_MISSILE || kind == ULT_WK_SAMUSD_MISSILE || kind == ULT_WK_MIIGUNNER_MIIMISSILE; }   // (the Mii Gunner's: R7-U-MIIARTS2, claim ult.mii.weapon-missile)
// the homing Missile's param group (Samus's param_missile, the Gunner's param_miimissile: the same h_* names)
static const char *hm_pg(const Entity *e) { return e->art.kind == ULT_WK_MIIGUNNER_MIIMISSILE ? "param_miimissile" : "param_missile"; }
static bool larrow_kind(s32 kind) { return kind == ULT_WK_LINK_BOWARROW || kind == ULT_WK_TOONLINK_BOWARROW || kind == ULT_WK_YOUNGLINK_BOWARROW; }
static bool cshot_kind(s32 kind) { return kind == ULT_WK_SAMUS_CSHOT || kind == ULT_WK_SAMUSD_CSHOT || kind == ULT_WK_MIIGUNNER_GUNNERCHARGE; }   // (the Mii Gunner's Charge Blast: R6-U-MIIARTS, claim ult.mii.weapon-charge-blast)
static bool blade_kind(s32 kind) { return kind == ULT_WK_ROCKMAN_METALBLADE; }
static void blade_fly_fx(World *w, Entity *e);
static bool rate_scaled_kind(s32 kind) { return kind == ULT_WK_YOUNGLINK_BOWARROW || kind == ULT_WK_WARIO_BIKE || kind == ULT_WK_KAMUI_SPEARHAND || kind == ULT_WK_NESS_YOYO_HEAD; }   // (the weapons whose game script's FT_MOTION_RATE is honoured; the others' scripts leave the rate as the status set it)
static bool bomb_kind(s32 kind) { return kind == ULT_WK_LINK_BOMB || kind == ULT_WK_TOONLINK_BOMB || kind == ULT_WK_YOUNGLINK_BOMB; }
static bool ylb_kind(s32 kind) { return kind == ULT_WK_YOUNGLINK_BOMB; }   // (wave 7, ult_article_tier4.inc)
static bool pn_kind(s32 kind) { return kind == ULT_WK_DIDDY_PEANUT; }   // (wave 7, ult_article_tier4.inc)
static bool ew_kind(s32 kind) { return kind == ULT_WK_EFLAME_ESWORD || kind == ULT_WK_ELIGHT_ESWORD; }
static void ew_place(World *w, Entity *e);
static bool mw_kind(s32 kind);   // (wave 37d: Byleth's axe, ult_article_scripted.inc)
static void mw_place(World *w, Entity *e);
static bool yy_change_status(World *w, Entity *owner, s32 article_id, s32 status);   // (Ness's yo-yo head, ult_article_scripted.inc)
static void zp_place(World *w, Entity *e);   // (wave 17c, ult_ft_zelda_art_phantom.inc)
static bool bg_fuse(World *w, Entity *e, bool stopped);    // (wave 31c, ult_ft_sheik_art.inc: the Burst Grenade's fuse)
static void zp_attack_note(Entity *e, const u32 *args, u32 nargs);
static void zp_build_next(Entity *e);
f32 ult_art_power_add(const Entity *e);   // (AttackModule::set_power_add_status of a weapon: Zelda's Phantom, ult_ft_zelda_art_phantom.inc)
static void ew_clone_sword(World *w, Entity *owner, const Entity *clone);
static void ew_clone_gone(World *w, const Entity *clone);   // (wave 10, ult_ft_wario_art.inc)
static bool wb_kind(s32 kind) { return kind == ULT_WK_WIIFIT_BALL || kind == ULT_WK_WIIFIT_SUN; }   // (wave 9, ult_ft_wiifit_art.inc)
static void pn_end2(const Entity *e, Vec3 *out);
static bool sc_kind(s32 kind);   // (wave 11c, ult_ft_snake_art.inc)
static void sc_end2(const Entity *e, const Hitbox *hb, Vec3 *out);
static bool ylb_act(World *w, Entity *e);
static void ylb_explode_init(World *w, Entity *e);
static bool tbomb_kind(s32 kind) { return kind == ULT_WK_TOONLINK_BOMB; }   // (Toon Link's explodes on the floor; Link's bounces)
static bool boom_kind(s32 kind) { return kind == ULT_WK_LINK_BOOMERANG || kind == ULT_WK_TOONLINK_BOOMERANG || kind == ULT_WK_YOUNGLINK_BOOMERANG; }
static bool key_kind(s32 kind) { return kind == ULT_WK_PACMAN_KEY || (kind >= ULT_WK_PACMAN_CHERRY && kind <= ULT_WK_PACMAN_BELL); }   // (Pac-Man's Bonus Fruit, all eight: ult_ft_pacman_art_fruit.inc)
static void fruit_generate(World *w, Entity *owner, Entity *e);
static void fruit_status(World *w, Entity *e, s32 status);
static void fruit_hit(World *w, Entity *e);
static void fruit_move(World *w, Entity *e);
static void fruit_late(World *w, Entity *e);
static void fruit_throw(World *w, Entity *owner);
static bool hyd_kind(s32 kind) { return kind == ULT_WK_PACMAN_HYDRANT; }
static bool water_kind(s32 kind) { return kind == ULT_WK_PACMAN_WATER; }
static bool bunshin_kind(s32 kind) { return kind == ULT_WK_ELIGHT_BUNSHIN; }
static bool flare1_kind(s32 kind) { return kind == ULT_WK_EDGE_FLARE1 || dbl_kind(kind); }   // (the Devil Blaster rides the flame's sites: hooks of ult_ft_demon_art.inc)
static bool bbomb_kind(s32 kind) { return kind == ULT_WK_BUDDY_BOMB; }
static bool flash_burst_kind(s32 kind) { return kind == ULT_WK_EDGE_FLASH || kind == ULT_WK_LUCARIO_QIGONG; }   // (a stationary burst; Lucario's Force Palm burst rides it, wave 43e)
static bool p31_veg(s32 kind) { return kind == ULT_WK_PEACH_DAIKON || kind == ULT_WK_DAISY_DAIKON; }
static void wr_place(World *w, Entity *e);   // (wave 36a: the Fishing Rod, ult_ft_shizue_art_rod.inc)
static bool wt_kind(s32 kind);   // (wave 35e: Timber's sprout, tree and water, ult_ft_murabito_art_tree.inc)
static bool wt_tree(s32 kind);
static bool vfw_kind(s32 kind);   // (wave 53b: Villager's weeds and firework, ult_ft_murabito_art_weeds.inc)
static bool vfp_kind(s32 kind);   // (PB-W-U-DESYNC4: his flowerpot and bowling ball, ult_ft_murabito_art_weeds.inc)
static bool dh_kind(s32 kind);   // (Duck Hunt's can and clay, ult_ft_duckhunt_art.inc)
static void dh_late(World *w, Entity *e);   // (their held place, wave 54b)
static void vfw_place(World *w, Entity *e);
static void vfw_seed_place(World *w, Entity *e);
static void wt_place(World *w, Entity *e);
static bool shw_kind(s32 kind);   // (the held jab's whip, ult_ft_simon_art_whip.inc)
static bool shw_allow;   // (the generate is the hold's own: no other request of article 0 makes it)
static bool shw_change_status(World *w, Entity *owner, s32 article_id, s32 status);
static void shw_place(World *w, Entity *e);
static bool hw_kind(s32 kind);   // (wave 34c: Simon's and Richter's Holy Water, ult_ft_simon_art.inc)
static bool mk_kind(s32 kind);   // (R7-U-MECHAKOOPA: Bowser Jr.'s Mechakoopa, ult_ft_koopajr_art_mechakoopa.inc)
static bool si_kind(s32 kind);   // (R4-U-ITEMS: Robin's spent book and sword, Villager's wood, ult_article_throwaway.inc)
static bool item_kind(s32 kind) { return si_kind(kind) || mk_kind(kind) || p31_veg(kind) || blade_kind(kind) || bomb_kind(kind) || boom_kind(kind) || key_kind(kind) || kind == ULT_WK_SNAKE_GRENADE_ITEM || kind == ULT_WK_DIDDY_PEANUT ||  kind == ULT_WK_WIIFIT_BALL || kind == ULT_WK_SHEIK_BURSTGRENADE || hw_kind(kind); }   // (the probe reads no weapon life on an item)
// a weapon held by its owner until the script's shoot (Pit's arrow, Samus's charge shot): its hold is status 0, its flight 1
static bool held_kind(s32 kind) { return arrow_kind(kind) || larrow_kind(kind) || cshot_kind(kind) || blade_kind(kind); }
// (the held status of a held kind: the arrows' 0, the blade's 2)
static bool hold_status(s32 kind, s32 st) { return st == (blade_kind(kind) ? ULT_WS_BLADE_HOLD : ULT_WS_ARROW_HOLD); }
static bool bow_kind(s32 kind) { return arrow_kind(kind) || larrow_kind(kind); }
static bool egg_kind(s32 kind) { return kind == ULT_WK_BUDDY_BULLET; }
static bool fire_kind(s32 kind) { return kind == ULT_WK_EDGE_FIRE; }
static bool wave_kind(s32 kind) { return kind == ULT_WK_CLOUD_WAVE || kind == ULT_WK_DOLLY_WAVE; }
// the kinds that run through xart_* (Buddy's egg, Sephiroth's flare, Pac-Man's key and the wave 2 articles below)
static bool hado_kind(s32 kind) { return kind == ULT_WK_RYU_HADOKEN || kind == ULT_WK_KEN_HADOKEN; }
static bool bbul_kind(s32 kind) { return kind == ULT_WK_BAYO_BULLET; }
static bool gshu_kind(s32 kind) { return kind == ULT_WK_GEK_SHURIKEN; }
static bool gwat_kind(s32 kind) { return kind == ULT_WK_GEK_WATER; }
static bool p31_kind(s32 kind) { return p31_veg(kind) || kind == ULT_WK_PEACH_KINOPIO || kind == ULT_WK_PEACH_SPORE || kind == ULT_WK_DAISY_KINOPIO || kind == ULT_WK_DAISY_SPORE; }   // (ult_ft_peach_art.inc)
static void p31_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void p31_status(World *w, Entity *e, s32 status);
static void p31_act(World *w, Entity *e);
static void p31_move(World *w, Entity *e);
static void p31_collide(World *w, Entity *e);
static void p31_late(World *w, Entity *e);
static void p31_veg_hit(World *w, Entity *e);
void ult_veg_launch(World *w, Entity *owner, Entity *e);   // (ult_ft_gekkouga_art.inc)
static bool tcl_kind(s32 kind) { return kind == ULT_WK_PIKACHU_CLOUD || kind == ULT_WK_PICHU_CLOUD; }   // (Thunder's cloud and bolts, ult_ft_pikachu_art.inc)
static bool tbo_kind(s32 kind) { return kind == ULT_WK_PIKACHU_KAMINARI || kind == ULT_WK_PICHU_KAMINARI; }
static bool tdu_kind(s32 kind) { return kind == ULT_WK_PIKACHU_UPDUMMY || kind == ULT_WK_PICHU_UPDUMMY; }
static bool thu_kind(s32 kind) { return tcl_kind(kind) || tbo_kind(kind) || tdu_kind(kind); }
static bool rcl_kind(s32 kind) { return kind == ULT_WK_KOOPAJR_REMAINCLOWN || kind == ULT_WK_KOOPAJR_KART; }   // (Bowser Jr.'s Abandon Ship clown car, ult_ft_koopajr_art.inc)
static void rcl_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void rcl_status(World *w, Entity *e, s32 status);
static void rcl_act(World *w, Entity *e);
static void rcl_move(World *w, Entity *e);
static void rcl_hit(World *w, Entity *e);
static void rcl_collide(World *w, Entity *e);
static bool r6_place(World *w, Entity *e);
static void r6_shoot(World *w, Entity *owner, Entity *e);
static bool r6_change_status(World *w, Entity *owner, s32 article_id, s32 status);
static bool r6_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);
static bool r6_kind(s32 kind);   // (wave PT1219 round 6: ult_article_simple.inc, dispatched through the sbit_* functions)
static bool sbit_kind(s32 kind) { return r6_kind(kind) || kind == ULT_WK_SHIZUE_BULLET || kind == ULT_WK_LINK_SWORDBEAM || kind == ULT_WK_SNAKE_TRENCHMORTAR || kind == ULT_WK_SNAKE_TRENCHMORTAR_BULLET || kind == ULT_WK_EDGE_FLARE2 || kind == ULT_WK_EDGE_FLAREDUMMY || kind == ULT_WK_MEWTWO_BINDBALL || kind == ULT_WK_ROCKMAN_ROCKBUSTER || kind == ULT_WK_ROCKMAN_CHARGESHOT || kind == ULT_WK_ROCKMAN_ARM || kind == ULT_WK_ROSETTA_STARPIECE || kind == ULT_WK_ROSETTA_RING || kind == ULT_WK_EFLAME_FIREPILLAR || kind == ULT_WK_MURABITO_BULLET; }   // (Rosalina's Star Bits and Gravitational Pull ring, ult_ft_rosetta_art.inc)
static bool smb_kind(s32 kind);
static void smb_late(World *w, Entity *e);
static bool tdu_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);   // (wave 26d: Quick Attack's dummy, ult_ft_pikachu_art.inc)
static bool smt_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);   // (wave 50c: Snake's Trench Mortar, ult_ft_snake_art_mortar.inc)
static void sbit_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void sbit_status(World *w, Entity *e, s32 status);
static void sbit_act(World *w, Entity *e);
static void sbit_move(World *w, Entity *e);
static void sbit_hit(World *w, Entity *e);
static void sbit_collide(World *w, Entity *e);
static bool miu_kind(s32 kind);   // (R6-U-MIIARTS: the Miis' weapons, ult_ft_mii_art.inc)
static bool miu_held_kind(s32 kind);
static const char *miu_stale_move(const Entity *e);
static void miu_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void miu_status(World *w, Entity *e, s32 status);
static void miu_act(World *w, Entity *e);
static void miu_move(World *w, Entity *e);
static void miu_hit(World *w, Entity *e);
static void miu_collide(World *w, Entity *e);
static bool miu_shoot(World *w, Entity *owner, Entity *e);
static bool miu_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);
static bool miu_change_status(World *w, Entity *owner, s32 article_id, s32 status);
static Vec3 miu_muzzle(World *w, Entity *owner, const char *joint, f32 sx, f32 sy, Vec3 *hand);
static bool tm_kind(s32 kind);   // (Min Min's arm articles, ult_ft_tantan_art.inc)
static void tm_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void tm_status(World *w, Entity *e, s32 status);
static void tm_act(World *w, Entity *e);
static void tm_move(World *w, Entity *e);
static void tm_hit(World *w, Entity *e);
static void tm_up_gone(World *w, const Entity *rope);
static void tm_collide(World *w, Entity *e);
static bool tm_place_hb(World *w, Entity *e, Hitbox *hb);
static bool tmp_kind(s32 kind);
static bool tm_flag(const Entity *e, u32 id, bool *val);
static bool tms_kind_(s32 kind);
static bool rg_kind(s32 kind);   // (Robin's Arcfire and Elwind, ult_ft_reflet_art.inc)
static void rg_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void rg_status(World *w, Entity *e, s32 status);
static void rg_act(World *w, Entity *e);
static void rg_move(World *w, Entity *e);
static void rg_hit(World *w, Entity *e);
static void rg_collide(World *w, Entity *e);
static bool trl_kind(s32 kind);   // (Sora's Thunder and Blizzard, ult_ft_trail_art.inc)
static void trl_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void trl_status(World *w, Entity *e, s32 status);
static void trl_act(World *w, Entity *e);
static void trl_move(World *w, Entity *e);
static void trl_hit(World *w, Entity *e);
static void trl_collide(World *w, Entity *e);
static const struct UltWeaponDef *trl_def(s32 article_id);
static bool trl_script_op(World *w, Entity *e, u32 op, u32 name, const u32 *args, u32 nargs, u32 *ret);
static bool dy_kind(s32 kind) { return kind == ULT_WK_JACK_DOYLE; }   // (Joker's Arsene, ult_ft_jack_art.inc)
static void dy_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void dy_status(World *w, Entity *e, s32 status);
static void dy_act(World *w, Entity *e);
static void dy_move(World *w, Entity *e);
static void dy_hit(World *w, Entity *e);
static void dy_collide(World *w, Entity *e);
static void dy_late(World *w, Entity *e);
static bool lfire_kind(s32 kind);   // (ult_article_tier2.inc)
static bool lthun_kind(s32 kind);
static bool mpump_kind(s32 kind);
static bool mwat_kind(s32 kind);
static void mwat_sweep(Entity *e);
static void pz_sweep(Entity *e);   // (Squirtle's Water Gun, ult_ft_ptrainer_art.inc)
static bool yeg_kind(s32 kind);   // (ult_ft_yoshi_art.inc)
static void yeg_place(World *w, Entity *e);   // (ult_ft_yoshi_art.inc: Egg Throw's egg in the air, after the owner's move)
static bool mpw_change_status(World *w, Entity *owner, s32 article_id, s32 status);   // (ult_ft_ness_art_pkfire.inc)
static void thu_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void thu_collide(World *w, Entity *e);
static void gwat_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void gwat_fresh(World *w, Entity *e);
static Vec3 gwat_hb_place(const Entity *e, const Hitbox *hb);
static void gwat_lookback(Entity *e);
static void nfire_lookback(Entity *e);   // (ult_ft_ness_art_pkfire.inc)
static void safepos_flag(UltArticle *a, const char *name);   // (ult_article_safe_pos.inc)
static void safepos_spawn_prev(World *w, Entity *e, Hitbox *hb);
static bool entp_kind(s32 kind);   // (the live entrance's props, ult_article_entry_defs.inc)
#include "ult_article_props_defs.inc"
static bool cbf_kind(s32 kind) { return kind == ULT_WK_CAPTAIN_BLUEFALCON || kind == ULT_WK_LUCAS_DOSEITABLE || entp_kind(kind); }   // (Lucas's entrance table: the same model-only article, claim ult.lucas.doseitable)
static bool cpun_kind(s32 kind) { return kind == ULT_WK_CAPTAIN_FALCONPUNCH; }
static bool zdein_kind(s32 kind) { return kind == ULT_WK_ZELDA_DEIN; }   // (Din's Fire: a model-only article, claim ult.zelda.dein-exists)
static bool pret_kind(s32 kind) { return kind == ULT_WK_PAL_RETICLE; }
static bool pbul_kind(s32 kind) { return kind == ULT_WK_PAL_AIMBULLET; }
static bool pres_kind(s32 kind) { return kind == ULT_WK_PAL_RESERVE; }
static bool pfla_kind(s32 kind) { return kind == ULT_WK_PAL_FLAME; }
static bool pal_kind(s32 kind) { return pret_kind(kind) || pbul_kind(kind) || pres_kind(kind) || pfla_kind(kind); }
static bool illusion_kind(s32 kind) { return kind == ULT_WK_FOX_ILLUSION || kind == ULT_WK_FALCO_ILLUSION; }
static bool pel_kind(s32 kind);   // (wave 32e: Pac-Man's Power Pellet, ult_ft_pacman_art.inc)
static bool pel_owner_on(const Entity *own);   // (PB-U-OBJECTS: the pellet goes with a cut move)
static void pel_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void pel_status(World *w, Entity *e, s32 status);
static void pel_act(World *w, Entity *e);
static void pel_move(World *w, Entity *e);
static void pel_collide(World *w, Entity *e);
static bool dhg_kind(s32 kind);   // (wave 34e: Duck Hunt's Wild Gunman and his shot, ult_ft_duckhunt_art_gunman.inc)
static void dhg_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void dhg_status(World *w, Entity *e, s32 status);
static void dhg_act(World *w, Entity *e);
static void dhg_move(World *w, Entity *e);
static void dhg_place(World *w, Entity *e);
static void dhg_hit(World *w, Entity *e);
static bool rgy_kind(s32 kind);   // (wave 35d: R.O.B.'s Gyro and its holder, ult_ft_robot_art.inc)
static void rgy_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void rgy_status(World *w, Entity *e, s32 status);
static void rgy_act(World *w, Entity *e);
static void rgy_move(World *w, Entity *e);
static void rgy_place(World *w, Entity *e);
static bool cr_kind(s32 kind);   // (wave 34d: K. Rool's Crownerang, ult_ft_krool_art.inc)
static bool ci_kind(s32 kind);   // (K. Rool's crown item, ult_ft_krool_art.inc)
static void ci_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void ci_place(World *w, Entity *e);
static void kbp_place(World *w, Entity *e);   // (K. Rool's Propellerpack's box, ult_ft_krool_art.inc)
static bool ci_lying(const Entity *e);
static void ci_pickup(World *w, Entity *f, Entity *e);
static void ci_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy);
static Entity *pk_holder(World *w, const Entity *it);
static void pk_hold_place(World *w, Entity *e, Entity *owner);
static void si_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void si_act(World *w, Entity *e);
static void si_move(World *w, Entity *e);
static void si_place(World *w, Entity *e);
static void si_hit(World *w, Entity *e);
static bool si_lying(const Entity *e);
static void si_pickup(World *w, Entity *f, Entity *e);
static void si_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy);
static void wd_tree_bound(World *w, Entity *tree);
static void mk_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void mk_act(World *w, Entity *e);
static void mk_move(World *w, Entity *e);
static void mk_place(World *w, Entity *e);
static void mk_hit(World *w, Entity *e);
static void mk_late(World *w, Entity *e);
static bool mk_lying(const Entity *e);
static void mk_pickup(World *w, Entity *f, Entity *e);
static void mk_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy);
static bool mk_strikable(const World *w, const Entity *art, f32 *r);
static bool mk_struck(World *w, Entity *art, Entity *atk, u32 hbi);
static void wd_tree_tick(World *w, Entity *tree);
static void dbl_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);   // (wave 37g: Kazuya's Devil Blaster, ult_ft_demon_art.inc)
static void dbl_motion(World *w, Entity *e, s32 status);
static void dbl_act(World *w, Entity *e, f32 was);
static void dbl_move(World *w, Entity *e);
static void dbl_collide(World *w, Entity *e);
static void dly_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);   // (wave 48a: Terry's Burst and Fire, ult_ft_dolly_art.inc)
static void dly_motion(World *w, Entity *e, s32 status);
static void dly_act(World *w, Entity *e, f32 was);
static void dly_move(World *w, Entity *e);
static void dly_collide(World *w, Entity *e);
static void dly_place(World *w, Entity *e);
static void dly_hit(World *w, Entity *e);
static bool rp_kind(s32 kind);   // (wave 36b: Incineroar's Alolan Whip rope, ult_ft_gaogaen_art.inc)
static void rp_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void rp_status(World *w, Entity *e, s32 status);
static void rp_act(World *w, Entity *e);
static void rp_move(World *w, Entity *e);
static void cr_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void cr_place(World *w, Entity *e);
static bool gfd_kind(s32 kind);   // (wave 33f: Mr. Game & Watch's Chef food, ult_ft_gamewatch_art.inc)
static void gfd_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
Entity *gfd_entry(World *w, Entity *owner);
static void gwb_shoot(World *w, Entity *owner, Entity *e);
static bool olm_kind(s32 kind);   // (wave 34a: Olimar's Pikmin, ult_ft_pikmin_art.inc)
static void olm_status(World *w, Entity *e, s32 status);
static void olm_act(World *w, Entity *e);
static void olm_move(World *w, Entity *e);
static void olm_collide(World *w, Entity *e);
static void olm_hit(World *w, Entity *e);
static bool olc_state(s32 st);   // (wave 36e: Olimar's Chain, ult_ft_pikmin_art_chain.inc)
static void olc_status(World *w, Entity *e, s32 status);
static void olc_act(World *w, Entity *e);
static void olc_hit(World *w, Entity *e);
static Vec3 olc_hb_place(const Entity *e, const Hitbox *hb, Vec3 p);
static void olc_move(World *w, Entity *e);
static bool olc_script_op(World *w, Entity *e, u32 op, u32 name, const u32 *args, u32 nargs, u32 *ret);
static Vec3 olm_hb_place(const World *w, const Entity *e, const Hitbox *hb, Vec3 p);
static void olm_make(World *w, Entity *owner, Entity *e, const struct UltWeaponDef *d);
static void gfd_status(World *w, Entity *e, s32 status);
static void gfd_act(World *w, Entity *e);
static void gfd_move(World *w, Entity *e);
static bool xart_kind(s32 kind) { return si_kind(kind) || mk_kind(kind) || rp_kind(kind) || trl_kind(kind) || tm_kind(kind) || cr_kind(kind) || ci_kind(kind) || olm_kind(kind) || pel_kind(kind) || dy_kind(kind) || p31_kind(kind) || egg_kind(kind) || fire_kind(kind) || key_kind(kind) || wave_kind(kind) || hado_kind(kind) || bbul_kind(kind) || pal_kind(kind) || cbf_kind(kind) || cpun_kind(kind) || zdein_kind(kind) || gshu_kind(kind) || gwat_kind(kind) || gfd_kind(kind) || dhg_kind(kind) || rgy_kind(kind) || thu_kind(kind) || rcl_kind(kind) || sbit_kind(kind) || rg_kind(kind) || hyd_kind(kind) || water_kind(kind) || bunshin_kind(kind) || flare1_kind(kind) || flash_burst_kind(kind) || bbomb_kind(kind) || dly_kind(kind) || prp_kind(kind) || miu_kind(kind); }   // (the articles of the sections 'Buddy's egg and Sephiroth's flare' and the wave 2 ones below)
static bool needle_kind(s32 kind) { return kind == ULT_WK_SHEIK_NEEDLE; }
static bool ink_kind(s32 kind) { return kind == ULT_WK_INKLING_INKBULLET; }
static bool squid_kind(s32 kind) { return kind == ULT_WK_INKLING_SQUID; }
static bool sbomb_kind(s32 kind) { return kind == ULT_WK_INKLING_SPLASHBOMB; }
static bool roller_kind(s32 kind) { return kind == ULT_WK_INKLING_ROLLER; }
static bool rink_kind(s32 kind) { return kind == ULT_WK_INKLING_ROLLERINK; }
static bool jolt_kind(s32 kind) { return kind == ULT_WK_PIKACHU_DENGEKI || kind == ULT_WK_PICHU_DENGEKI; }
static bool gordo_kind(s32 kind) { return kind == ULT_WK_DEDEDE_GORDO; }
static bool tome_kind(s32 kind) { return kind == ULT_WK_REFLET_THUNDER; }
static bool flash_kind(s32 kind) { return kind == ULT_WK_NESS_PK_FLASH || kind == ULT_WK_LUCAS_PK_FREEZE; }
static bool ball_kind(s32 kind) { return kind == ULT_WK_MEWTWO_SHADOWBALL || kind == ULT_WK_LUCARIO_AURABALL; }   // (ult_wball section below)
static bool shot_kind(s32 kind) { return kind == ULT_WK_MARIO_FIREBALL || kind == ULT_WK_MARIOD_DRCAPSULE || kind == ULT_WK_LUIGI_FIREBALL; }

#include "ult_article_tier2_defs.inc"
#include "ult_article_tier3_defs.inc"
#include "ult_article_tier4_defs.inc"
#include "ult_ft_wiifit_art_defs.inc"
#include "ult_article_breath_defs.inc"
#include "ult_ft_ptrainer_art_defs.inc"
#include "ult_ft_snake_art_defs.inc"
#include "ult_ft_wario_art_defs.inc"
#include "ult_ft_eflame_art_defs.inc"
#include "ult_ft_popo_art_defs.inc"
#include "ult_ft_brave_art_defs.inc"
#include "ult_article_explosion_defs.inc"
#include "ult_ft_rockman_art_defs.inc"
#include "ult_ft_szerosuit_art_defs.inc"
#include "ult_ft_jack_art_fire_defs.inc"
#include "ult_ft_kirby_art_defs.inc"
#include "ult_ft_pikachu_art_defs.inc"
#include "ult_ft_koopajr_art_defs.inc"
#include "ult_ft_rosetta_art_defs.inc"
#include "ult_ft_reflet_art_defs.inc"
#include "ult_ft_trail_art_defs.inc"
#include "ult_ft_pacman_art_defs.inc"
#include "ult_ft_jack_art_defs.inc"
#include "ult_ft_mewtwo_art_defs.inc"
#include "ult_ft_rockman_art_buster_defs.inc"
#include "ult_ft_edge_art_defs.inc"
#include "ult_ft_gamewatch_art_defs.inc"
#include "ult_ft_duckhunt_art_gunman_defs.inc"
#include "ult_ft_robot_art_defs.inc"
#include "ult_ft_gaogaen_art_defs.inc"
#include "ult_ft_demon_art_defs.inc"
#include "ult_ft_dolly_art_defs.inc"
#include "ult_ft_link_art_defs.inc"
#include "ult_ft_mii_art_defs.inc"   // (R6-U-MIIARTS: the Miis' weapons)
#include "ult_article_simple_defs.inc"
#include "ult_ft_simon_art_defs.inc"
static bool hw_released(const Entity *x);
static void hw_place(World *w, Entity *e);
#include "ult_ft_pikmin_art_defs.inc"
#include "ult_ft_krool_art_defs.inc"
#include "ult_article_throwaway_defs.inc"
#include "ult_ft_koopajr_art_mechakoopa_defs.inc"
#include "ult_ft_tantan_art_defs.inc"
#include "ult_article_entry_defs.inc"
// Diddy's Banana Peel (ult_ft_diddy_art_banana.inc, included with wave 7b at the end): the shoot and the item throw reach it from here
static bool bn_kind(s32 kind);
static void bn_shoot(World *w, Entity *owner, Entity *e);
static void bn_item_throw(World *w, Entity *owner, Entity *e, Vec3 at, f32 vx, f32 vy);
static Entity *pk_holder(World *w, const Entity *it);   // (ult_article_pickup.inc)
static const UltWeaponDef *prp_def(const char *fighter, s32 article_id);   // (PB-U-PROPS, ult_article_props.inc)
static void prp_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static bool prp_has_agent(const char *agent);
static void prp_status(World *w, Entity *e, s32 status);
static void prp_act(World *w, Entity *e);
static void prp_collide(World *w, Entity *e);
static bool prp_change_status(World *w, Entity *owner, s32 article_id, s32 status);
static void prp_wpn_motion(World *w, Entity *e, u64 motion, f32 frame, f32 rate, bool inherit);
static bool prp_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);
#define ULT_WK_MARIOD_CAPSULEBLOCK 0x100DB   // WEAPON_KIND_MARIOD_CAPSULEBLOCK | 0x10000: Dr. Mario's entrance pill stack, whose one motion is "entry" (not entry_l / entry_r)
static bool entp_kind(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEntry); i++)
        if (kWeaponsEntry[i].kind == kind) return true;
    return false;
}
static bool bike_kind(s32 kind);   // (wave 10, ult_ft_wario_art.inc)
static bool ic_kind(s32 kind);     // (wave 11b, ult_ft_popo_art.inc)
static void ic_tilt(const Entity *e, Vec3 *p);   // (wave 14f, ult_ft_popo_art.inc)
static bool hf_kind(s32 kind);     // (wave 11d: Hero's Flash, ult_ft_brave_art.inc)
static bool hs_kind(s32 kind);     // (Hero's Frizz, spark and bolts, ult_ft_brave_art_spell.inc)
static bool hs_place(World *w, Entity *e);
static bool ex_kind(s32 kind);     // (wave 11e, ult_article_explosion.inc)
static bool ex_boom(s32 kind);     // (Charizard's explosion alone)
static bool rc_kind(s32 kind);     // (wave 15c, ult_ft_rockman_art.inc)
static bool cb_kind(s32 kind);     // (wave 16c: the Crash Bomber, ult_ft_rockman_art_crashbomb.inc)
static bool lf_kind(s32 kind);     // (wave 16c: the Leaf Shield)
static void lf_shoot(World *w, Entity *e);
static void lf_end2(World *w, Entity *e, u32 slot, Vec3 *out);
static void sspring_collide(World *w, Entity *e);   // (wave 15c: Sonic's spring bounces a falling fighter)
static void bike_place_hb(World *w, Entity *e, Hitbox *hb);
static const UltWeaponDef *weapon_def(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPopo); i++)
        if (kWeaponsPopo[i].kind == kind) return &kWeaponsPopo[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsBrave); i++)
        if (kWeaponsBrave[i].kind == kind) return &kWeaponsBrave[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsExplosion); i++)
        if (kWeaponsExplosion[i].kind == kind) return &kWeaponsExplosion[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRockman); i++)
        if (kWeaponsRockman[i].kind == kind) return &kWeaponsRockman[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSzerosuit); i++)
        if (kWeaponsSzerosuit[i].kind == kind) return &kWeaponsSzerosuit[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsJackFire); i++)
        if (kWeaponsJackFire[i].kind == kind) return &kWeaponsJackFire[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsKirby); i++)
        if (kWeaponsKirby[i].kind == kind) return &kWeaponsKirby[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPikachu); i++)
        if (kWeaponsPikachu[i].kind == kind) return &kWeaponsPikachu[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsKoopajr); i++)
        if (kWeaponsKoopajr[i].kind == kind) return &kWeaponsKoopajr[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRosetta); i++)
        if (kWeaponsRosetta[i].kind == kind) return &kWeaponsRosetta[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMewtwo); i++)
        if (kWeaponsMewtwo[i].kind == kind) return &kWeaponsMewtwo[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRockmanBuster); i++)
        if (kWeaponsRockmanBuster[i].kind == kind) return &kWeaponsRockmanBuster[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEdge); i++)
        if (kWeaponsEdge[i].kind == kind) return &kWeaponsEdge[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsReflet); i++)
        if (kWeaponsReflet[i].kind == kind) return &kWeaponsReflet[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTrail); i++)
        if (kWeaponsTrail[i].kind == kind) return &kWeaponsTrail[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPacman); i++)
        if (kWeaponsPacman[i].kind == kind) return &kWeaponsPacman[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsJack); i++)
        if (kWeaponsJack[i].kind == kind) return &kWeaponsJack[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsGamewatch); i++)
        if (kWeaponsGamewatch[i].kind == kind) return &kWeaponsGamewatch[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsDuckhuntGunman); i++)
        if (kWeaponsDuckhuntGunman[i].kind == kind) return &kWeaponsDuckhuntGunman[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRobot); i++)
        if (kWeaponsRobot[i].kind == kind) return &kWeaponsRobot[i];
    if (kind == ULT_WK_GAOGAEN_ROPE) return &kWeaponsGaogaen[0];
    if (kind == ULT_WK_DEMON_BLASTER) return &kWeaponsDemon[0];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsDolly); i++)
        if (kWeaponsDolly[i].kind == kind) return &kWeaponsDolly[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsLink); i++)
        if (kWeaponsLink[i].kind == kind) return &kWeaponsLink[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMii); i++)
        if (kWeaponsMii[i].kind == kind) return &kWeaponsMii[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMiiC); i++)
        if (kWeaponsMiiC[i].kind == kind) return &kWeaponsMiiC[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMiiH); i++)
        if (kWeaponsMiiH[i].kind == kind) return &kWeaponsMiiH[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSimple); i++)
        if (kWeaponsSimple[i].kind == kind) return &kWeaponsSimple[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEntry); i++)
        if (kWeaponsEntry[i].kind == kind) return &kWeaponsEntry[i];
    if (prp_kind(kind)) return prp_def_of_kind(kind);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSimon); i++)
        if (kWeaponsSimon[i].kind == kind) return &kWeaponsSimon[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPikmin); i++)
        if (kWeaponsPikmin[i].kind == kind) return &kWeaponsPikmin[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsKrool); i++)
        if (kWeaponsKrool[i].kind == kind) return &kWeaponsKrool[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsThrowaway); i++)
        if (kWeaponsThrowaway[i].kind == kind) return &kWeaponsThrowaway[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMechakoopa); i++)
        if (kWeaponsMechakoopa[i].kind == kind) return &kWeaponsMechakoopa[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTantan); i++)
        if (kWeaponsTantan[i].kind == kind) return &kWeaponsTantan[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPtrainer); i++)
        if (kWeaponsPtrainer[i].kind == kind) return &kWeaponsPtrainer[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSnake); i++)
        if (kWeaponsSnake[i].kind == kind) return &kWeaponsSnake[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsWario); i++)
        if (kWeaponsWario[i].kind == kind) return &kWeaponsWario[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEflame); i++)
        if (kWeaponsEflame[i].kind == kind) return &kWeaponsEflame[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsWiifit); i++)
        if (kWeaponsWiifit[i].kind == kind) return &kWeaponsWiifit[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsBreath); i++)
        if (kWeaponsBreath[i].kind == kind) return &kWeaponsBreath[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTier4); i++)
        if (kWeaponsTier4[i].kind == kind) return &kWeaponsTier4[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeapons); i++)
        if (kWeapons[i].kind == kind) return &kWeapons[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTier2); i++)
        if (kWeaponsTier2[i].kind == kind) return &kWeaponsTier2[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTier3); i++)
        if (kWeaponsTier3[i].kind == kind) return &kWeaponsTier3[i];
    return NULL;
}

// Every weapon table weapon_def searches (the props' too), for ult_article_fighter_agents.
static const struct { const UltWeaponDef *t; u32 n; } kWeaponTables[] = {
    { kWeaponsPopo, SM_ARRAY_COUNT(kWeaponsPopo) },
    { kWeaponsBrave, SM_ARRAY_COUNT(kWeaponsBrave) },
    { kWeaponsExplosion, SM_ARRAY_COUNT(kWeaponsExplosion) },
    { kWeaponsRockman, SM_ARRAY_COUNT(kWeaponsRockman) },
    { kWeaponsSzerosuit, SM_ARRAY_COUNT(kWeaponsSzerosuit) },
    { kWeaponsJackFire, SM_ARRAY_COUNT(kWeaponsJackFire) },
    { kWeaponsKirby, SM_ARRAY_COUNT(kWeaponsKirby) },
    { kWeaponsPikachu, SM_ARRAY_COUNT(kWeaponsPikachu) },
    { kWeaponsKoopajr, SM_ARRAY_COUNT(kWeaponsKoopajr) },
    { kWeaponsRosetta, SM_ARRAY_COUNT(kWeaponsRosetta) },
    { kWeaponsMewtwo, SM_ARRAY_COUNT(kWeaponsMewtwo) },
    { kWeaponsRockmanBuster, SM_ARRAY_COUNT(kWeaponsRockmanBuster) },
    { kWeaponsEdge, SM_ARRAY_COUNT(kWeaponsEdge) },
    { kWeaponsReflet, SM_ARRAY_COUNT(kWeaponsReflet) },
    { kWeaponsTrail, SM_ARRAY_COUNT(kWeaponsTrail) },
    { kWeaponsPacman, SM_ARRAY_COUNT(kWeaponsPacman) },
    { kWeaponsJack, SM_ARRAY_COUNT(kWeaponsJack) },
    { kWeaponsGamewatch, SM_ARRAY_COUNT(kWeaponsGamewatch) },
    { kWeaponsDuckhuntGunman, SM_ARRAY_COUNT(kWeaponsDuckhuntGunman) },
    { kWeaponsRobot, SM_ARRAY_COUNT(kWeaponsRobot) },
    { kWeaponsDolly, SM_ARRAY_COUNT(kWeaponsDolly) },
    { kWeaponsLink, SM_ARRAY_COUNT(kWeaponsLink) },
    { kWeaponsMii, SM_ARRAY_COUNT(kWeaponsMii) },
    { kWeaponsMiiC, SM_ARRAY_COUNT(kWeaponsMiiC) },
    { kWeaponsMiiH, SM_ARRAY_COUNT(kWeaponsMiiH) },
    { kWeaponsSimple, SM_ARRAY_COUNT(kWeaponsSimple) },
    { kWeaponsEntry, SM_ARRAY_COUNT(kWeaponsEntry) },
    { kWeaponsSimon, SM_ARRAY_COUNT(kWeaponsSimon) },
    { kWeaponsPikmin, SM_ARRAY_COUNT(kWeaponsPikmin) },
    { kWeaponsKrool, SM_ARRAY_COUNT(kWeaponsKrool) },
    { kWeaponsThrowaway, SM_ARRAY_COUNT(kWeaponsThrowaway) },
    { kWeaponsMechakoopa, SM_ARRAY_COUNT(kWeaponsMechakoopa) },
    { kWeaponsTantan, SM_ARRAY_COUNT(kWeaponsTantan) },
    { kWeaponsPtrainer, SM_ARRAY_COUNT(kWeaponsPtrainer) },
    { kWeaponsSnake, SM_ARRAY_COUNT(kWeaponsSnake) },
    { kWeaponsWario, SM_ARRAY_COUNT(kWeaponsWario) },
    { kWeaponsEflame, SM_ARRAY_COUNT(kWeaponsEflame) },
    { kWeaponsWiifit, SM_ARRAY_COUNT(kWeaponsWiifit) },
    { kWeaponsBreath, SM_ARRAY_COUNT(kWeaponsBreath) },
    { kWeaponsTier4, SM_ARRAY_COUNT(kWeaponsTier4) },
    { kWeaponsTier2, SM_ARRAY_COUNT(kWeaponsTier2) },
    { kWeaponsTier3, SM_ARRAY_COUNT(kWeaponsTier3) },
    { kWeaponsPRP, SM_ARRAY_COUNT(kWeaponsPRP) },
};

u32 ult_article_fighter_agents(const char *fighter, const char **out, u32 max)
{
    u32 n = 0;
    for (u32 k = 0; k < SM_ARRAY_COUNT(kWeaponTables); k++)
        for (u32 i = 0; i < kWeaponTables[k].n; i++) {
            const UltWeaponDef *d = &kWeaponTables[k].t[i];
            if (!d->agent || !d->fighter || strcmp(d->fighter, fighter)) continue;
            bool have = false;
            for (u32 j = 0; j < n && !have; j++) have = !strcmp(out[j], d->agent);
            if (!have && n < max) out[n++] = d->agent;
        }
    return n;
}

// The next item id (the probe's spawn ordinal of a modelled weapon), counted per match in UltWorld.
static u32 next_item_id(World *w) { return ult_world(w)->items_spawned++; }

// Palutena's target search (the game's native code, run in the SPECIAL_N status: not found; claim ult.palutena.target). From the motion's frame 7 it sets TARGET_EXIST when an enemy fighter stands in the
// forward cone (param_special_n special_n_auto_target_deg_angle 90: within 45 degrees of the facing, seen from her waist) and TARGET_POS to the target's waist joint plus a fitted offset
static const f32 kPalTargetOff[3] = { -0.0635F, -0.0187F, 0.4522F };
// The target the search finds this tick (read only): the nearest enemy fighter's waist in the cone, false if none or the search isn't running
static bool pal_target_find(const World *w, const Entity *e, Vec3 *out)
{
    const UltExt *x = ult_cext(e);
    if (x->status != UST_SPECIAL_N || strcmp(ult_char((World *)w, e)->base.name, "palutena")) return false;
    bool has = false;
    (void)ult_wk_get_flag((UltExt *)x, 0x2100000Cu, &has);
    if (has || x->frame < 7.0F) return false;
    Vec3 me = e->posture.pos;
    (void)ult_joint_world((World *)w, (Entity *)e, H("waist"), &me);
    f32 lr = (f32)e->posture.facing, best = 1e30F;
    bool found = false;
    for (s32 k = 0; k < w->nentities; k++) {
        const Entity *t = &w->entities[k];
        if (t->kind != SM_KIND_FIGHTER || t == e || t->game != SM_GAME_ULTIMATE) continue;
        Vec3 wj = t->posture.pos;
        if (!ult_joint_world((World *)w, (Entity *)t, H("waist"), &wj)) continue;
        f32 dx = (wj.x - me.x) * lr, dy = wj.y - me.y, ady = dy < 0.0F ? -dy : dy;
        if (dx <= 0.0F || ady > dx || ady > ult_vl((World *)w, (Entity *)e, "param_special_n", "special_n_auto_target_distance")) continue;   // (the cone, and the sight line's width: 11 against the 57 of the fallen Fox; bracketed by sp_palutena_away)
        if (dx < best) best = dx, *out = wj, found = true;
    }
    return found;
}

void ult_article_native_status(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Vec3 tp;
    if (!pal_target_find(w, e, &tp)) return;
    (void)ult_wk_set_flag(x, 0x2100000Cu, true);
    (void)ult_wk_set_float(x, 0x01000007u, tp.x + kPalTargetOff[0]);
    (void)ult_wk_set_float(x, 0x01000008u, tp.y + kPalTargetOff[1]);
    (void)ult_wk_set_float(x, 0x01000009u, tp.z + kPalTargetOff[2]);
}

// The Autoreticle is out, or SPECIAL_N's main makes it later in this tick (the search finds a target now). The sound thread runs before the status's main here, after it in
// the game: Palutena's sound_specialn asks IS_EXIST_ARTICLE(AUTORETICLE) at frame 8, the frame the reticle is made (claim ult.audio.sound-exist-article; PT-U-UI)
bool ult_article_exists_or_made(const World *w, const Entity *owner, s32 article_id)
{
    if (ult_article_exists(w, owner, article_id)) return true;
    Vec3 tp;
    return article_id == ULT_PAL_ARTICLE_RETICLE && pal_target_find(w, owner, &tp);   // (the search stops once TARGET_EXIST is set: then the reticle is out)
}

static void set_status(World *w, Entity *e, s32 status);
// The owner's live article of that kind (the reserve the flame takes its place from)
static Entity *owner_article(World *w, const Entity *owner, s32 kind)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == kind && world_entity(w, o->art.spawner) == owner && !ult_cart(o)->ended) return o;
    }
    return NULL;
}

// ref: lua2cpp_palutena palutena_autoreticle STAY main (+0x1b80: motion stay, life 60 in its own work int), palutena_autoaimbullet SHOT main (+0xb60), palutena_explosiveflame CHECK / EXPLODE (+0x194b0 ..)
// and the fighter's scripts / native code: made by SPECIAL_N's main loop (reticle at the target, bullets on the discharge span) and by SPECIAL_S (the reserve, natively; the flame at frame 22)
static void palutena_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    UltExt *ox = ult_ext(owner);
    f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    f32 tx = 0.0F, ty = 0.0F, tz = 0.0F;
    (void)ult_wk_get_float(ox, 0x01000007u, &tx);
    (void)ult_wk_get_float(ox, 0x01000008u, &ty);
    (void)ult_wk_get_float(ox, 0x01000009u, &tz);
    if (pret_kind(d->kind)) {
        e->posture.pos = e->posture.pos_prev = v3(tx, ty, tz);
        a->init_life = a->life = 0;
        a->pkw[0] = 58;
        set_status(w, e, 0);
    } else if (pbul_kind(d->kind)) {
        // the staff's tip: 6.3 along the y row of her haver joint's matrix (scale included; the three shots of sp_palutena_art equal it to 1e-3; claim ult.palutena.staff-tip)
        Vec3 hand = owner->posture.pos;
        {
            Mat43 mm[SM_MAX_BONES];
            u32 nb = ult_pose_world(w, owner, mm);
            s16 b = ult_bone_find(ult_char(w, owner), H("haver"));
            if (b >= 0 && (u32)b < nb) hand = v3(mm[b].m[3][0] + 6.3F * mm[b].m[1][0], mm[b].m[3][1] + 6.3F * mm[b].m[1][1], mm[b].m[3][2] + 6.3F * mm[b].m[1][2]);
        }
        e->posture.pos = e->posture.pos_prev = hand;
        f32 dx = tx - hand.x, dy = ty - hand.y, len = sm_sqrtf(dx * dx + dy * dy), sp = ult_vl(w, owner, d->params, "speed");
        a->speed[0] = len > 0.0F ? dx / len * sp : lr * sp;
        a->speed[1] = len > 0.0F ? dy / len * sp : 0.0F;
        a->init_life = (s32)ult_vl(w, owner, d->params, "life");
        a->life = a->init_life - 2;
        e->art.life = (f32)a->life;
        set_status(w, e, 0);
    } else if (pres_kind(d->kind)) {
        Vec3 wj = owner->posture.pos;
        (void)ult_joint_world(w, owner, H("waist"), &wj);
        bool smash = false;
        (void)ult_wk_get_flag(ox, 0x2100000Cu, &smash);
        e->posture.pos = e->posture.pos_prev = v3(wj.x + lr * ult_vl(w, owner, "param_special_s", smash ? "special_s_flick_generate_range" : "special_s_generate_range"), wj.y, wj.z);
        a->init_life = 30;
        a->life = 29;
        e->art.life = (f32)a->life;
        e->situation = SM_GROUND;
        set_status(w, e, 0);
    } else {
        const Entity *rs = owner_article(w, owner, ULT_WK_PAL_RESERVE);
        Vec3 at = rs ? rs->posture.pos : owner->posture.pos;
        e->posture.pos = e->posture.pos_prev = v3(at.x, at.y, 0.0F);
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->stale_fix = ult_stale_mul(w, e, (s32)(u32)H("special_s"), a->use);   // (every hit takes the freshness of the queue when it is made: 1.5 x 1.05 x 1.2 = 1.89 each time; claim ult.palutena.flame-hits)
        set_status(w, e, ULT_WS_FLAME_CHECK);
    }
}

void ult_article_palutena_reserve(World *w, Entity *owner)
{
    if (strcmp(ult_char(w, owner)->base.name, "palutena")) return;
    (void)ult_article_generate(w, owner, ULT_PAL_ARTICLE_RESERVE);
}

// wave 4 (ult_article_tier1.inc, included at the end)
static bool t1_kind(s32 kind);
static bool t1_single(s32 kind);
static bool t1_new_events(s32 kind);
static bool t1_zs_along(s32 kind);
static bool t1_no_attacker_lag(s32 kind);
static void t1_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void t1_status(World *w, Entity *e, s32 status);
static void t1_act(World *w, Entity *e);
static void mhelmet_place(World *w, Entity *e);
static void t1_move(World *w, Entity *e);
static void t1_collide(World *w, Entity *e);
static bool t1_change_motion(World *w, Entity *owner, s32 article_id, u64 motion);
static bool t1_shoot(World *w, Entity *owner, Entity *e);
static bool t1_change_status(World *w, Entity *owner, s32 article_id, s32 status);
static void t1_hit(World *w, Entity *e);

// (Steve's up smash block too: the swing's FT_MOTION_RATE 10 of frame(13) slows the step after the one reaching 12.0, sp_pickel_steve_pt1231_usmash_di 414)
// (Piranha Plant's poison breath: its shoot's motion rates fall on their frames, 20 and 30 of special_s_shoot, sp_packun_s_breath 409 .. 430)
bool ult_article_prompt_rate(const Entity *made) { return made && made->kind == SM_KIND_ARTICLE && (made->art.kind == ULT_WK_PICKEL_STUFF || trl_kind(made->art.kind) || t1_kind(made->art.kind) || wave_kind(made->art.kind) || hado_kind(made->art.kind) || bbul_kind(made->art.kind) || pal_kind(made->art.kind) || gshu_kind(made->art.kind) || made->art.kind == ULT_WK_PACKUN_POISONBREATH); }
bool ult_article_no_attacker_lag(const Entity *e) { return e->kind == SM_KIND_ARTICLE && ((r6_kind(e->art.kind) && e->art.kind != ULT_WK_ROCKMAN_HARDKNUCKLE) || trl_kind(e->art.kind) || tm_kind(e->art.kind) || cr_kind(e->art.kind) || gfd_kind(e->art.kind) || dhg_kind(e->art.kind) || e->art.kind == ULT_WK_SHEIK_FUSIN || rg_kind(e->art.kind) || t1_no_attacker_lag(e->art.kind) || illusion_kind(e->art.kind) || egg_kind(e->art.kind) || fire_kind(e->art.kind) || key_kind(e->art.kind) || hyd_kind(e->art.kind) || water_kind(e->art.kind) || bunshin_kind(e->art.kind) || flare1_kind(e->art.kind) || flash_burst_kind(e->art.kind) || bbomb_kind(e->art.kind) || wave_kind(e->art.kind) || hado_kind(e->art.kind) || bbul_kind(e->art.kind) || pfla_kind(e->art.kind) || tome_kind(e->art.kind) || smissile_kind(e->art.kind) || hmissile_kind(e->art.kind) || larrow_kind(e->art.kind) || dly_kind(e->art.kind)); }
// ref: main+0x6D8560 (claim ult.hit.knock-back-weapon): only the Illusion afterimages of Fox / Falco are traced to take the owner's box (sp_fox_ground 509); a bomb's explosion does not (sp_younglink_ground 856)
bool ult_article_knocks_back_as_owner(const Entity *e) { return e->kind == SM_KIND_ARTICLE && (illusion_kind(e->art.kind) || e->art.kind == ULT_WK_LUCARIO_AURABALL || e->art.kind == ULT_WK_LINK_SWORDBEAM); }   // (the Aura Sphere thrown point blank: sp_lucario_aura100 429, claim ult.hit.knock-back-weapon)
bool ult_article_new_events(const Entity *e) { return e->kind == SM_KIND_ARTICLE && (mk_kind(e->art.kind) || si_kind(e->art.kind) || trl_kind(e->art.kind) || rgy_kind(e->art.kind) || tm_kind(e->art.kind) || cr_kind(e->art.kind) || ci_kind(e->art.kind) || olm_kind(e->art.kind) || gfd_kind(e->art.kind) || dhg_kind(e->art.kind) || t1_new_events(e->art.kind) || rcl_kind(e->art.kind) || (sbit_kind(e->art.kind) && !smb_kind(e->art.kind)) || rg_kind(e->art.kind) || p31_veg(e->art.kind) || illusion_kind(e->art.kind) || egg_kind(e->art.kind) || fire_kind(e->art.kind) || key_kind(e->art.kind) || hyd_kind(e->art.kind) || water_kind(e->art.kind) || bunshin_kind(e->art.kind) || flare1_kind(e->art.kind) || flash_burst_kind(e->art.kind) || bbomb_kind(e->art.kind) || wave_kind(e->art.kind) || hado_kind(e->art.kind) || bbul_kind(e->art.kind) || pfla_kind(e->art.kind) || gordo_kind(e->art.kind) || (tome_kind(e->art.kind) && ult_cart(e)->status >= ULT_WS_TOME_SHOOT2) || needle_kind(e->art.kind) || ink_kind(e->art.kind) || smissile_kind(e->art.kind) || hmissile_kind(e->art.kind) || (larrow_kind(e->art.kind) && e->art.kind != ULT_WK_YOUNGLINK_BOWARROW) || blade_kind(e->art.kind) || bomb_kind(e->art.kind) || boom_kind(e->art.kind) || roller_kind(e->art.kind) || sbomb_kind(e->art.kind) || dly_kind(e->art.kind) || (gshu_kind(e->art.kind) && ult_cart(e)->status >= ULT_WS_SHUR_MAX_SHOT) || miu_kind(e->art.kind)); }
bool ult_article_own_use_skips(const Entity *e) { return e->kind == SM_KIND_ARTICLE && (gshu_kind(e->art.kind) || r6_kind(e->art.kind) || hs_kind(e->art.kind)); }   // (and the Frizzle's two boxes: 9.828 each at 658 and 659 of sp_brave_pt_n2)   // (and the multi-hit weapons of wave PT1219 round 6: the second Air Shooter's hits stale alike, 2.785 at 587 and 590 of sp_rockman_r6_uair_bf)
bool ult_article_fixed_lag(const World *w, const Entity *e, s32 *lag)
{
    if (e->kind != SM_KIND_ARTICLE || !gshu_kind(e->art.kind) || ult_cart(e)->status < ULT_WS_SHUR_MAX_SHOT) return false;
    *lag = (s32)ult_vl(w, e, "param_shuriken", "shoot_hit_stop_frame") - 1;   // (claim ult.gekkouga.max-shuriken: hitlag_attacker 2 at every hit of sp_gekkouga_shuriken 620 .. 645, whatever the victim's own stop)
    return true;
}
bool ult_article_hits_owner(const Entity *art) { return water_kind(art->art.kind) || (art->art.kind == ULT_WK_KOOPAJR_MECHAKOOPA && ult_cart(art)->status == ULT_MK_BORN && ult_cart(art)->pkw[3]) /* (the Mechakoopa's blast in its holder's hand takes him: sp_koopajr_mk_hold 684) */ || (art->art.kind == ULT_WK_DUCKHUNT_CAN && ult_cart(art)->status == ULT_WS_DH_EXPLODE) || (art->art.kind == ULT_WK_SNAKE_C4 && ult_cart(art)->status == ULT_WS_C4_EXPLOSION) || (art->art.kind == ULT_WK_LINK_BOMB && ult_cart(art)->pkw[4] && ult_cart(art)->status == ULT_WS_BOMB_EXPLODE) || (ylb_kind(art->art.kind) && ult_cart(art)->status == ULT_WS_BOMB_EXPLODE) || (art->art.kind == ULT_WK_TOONLINK_BOMB && ult_cart(art)->status == ULT_WS_BOMB_EXPLODE && ult_cart(art)->prev_status == ULT_WS_BOMB_HOLD); }   // (Young Link's bomb goes off on its owner: sp_younglink_art 856)
static bool t3_cross(s32 kind);
bool ult_article_lr_speed(const Entity *art) { return t3_cross(art->art.kind) || shw_kind(art->art.kind) || (bn_kind(art->art.kind) && ult_cart(art)->status == 5); }   // (the thrown banana's game_Throw boxes: ATTACK_LR_CHECK_SPEED, sp_diddy_banana_trip 450)
bool ult_article_lr_pos(const Entity *art) { return (art->art.kind == ULT_WK_POPO_ICESHOT || art->art.kind == ULT_WK_ROCKMAN_AIRSHOOTER) && ult_cart(art)->speed[0] == 0.0F; }   // (47g: the Ice Shot's launch runs along its speed, away from its place when it has none: Nana's shot in START_FALL and a shot already removed, sp_popo_ice_hit 359 / 365; claim ult.popo.iceshot-lr)
bool ult_article_fist_stops_victim(const Entity *art) { return art->kind == SM_KIND_ARTICLE && (tmp_kind(art->art.kind) || dly_kind(art->art.kind) || art->art.kind == ULT_WK_INKLING_SPLASH); }   // (Terry's Burst asks for no hit lag and the victim still stops: sp_dolly_w47f_geyser 381, ult.dolly.burst; Inkling's Super Jump splash too, 4 for its 8.4: sp_inkling_ground 772, claim ult.r6.inkling-splash)
bool ult_article_hit_bare(const Entity *art) { return rgy_kind(art->art.kind) || bbul_kind(art->art.kind) || art->art.kind == ULT_WK_DH_GUNMAN_BULLET || art->art.kind == ULT_WK_MEWTWO_BINDBALL || art->art.kind == ULT_WK_ROCKMAN_ROCKBUSTER || art->art.kind == ULT_WK_ROCKMAN_CHARGESHOT || art->art.kind == ULT_WK_YOUNGLINK_BOWARROW || (art->art.kind == ULT_WK_REFLET_GIGAFIRE && ult_cart(art)->status == ULT_WS_GF_VANISH) || art->art.kind == ULT_WK_BRAVE_DEATHBALL || art->art.kind == ULT_WK_WIIFIT_SUN || art->art.kind == ULT_WK_TRAIL_ICE; }   // (Wii Fit's Sun Salutation shot is gone in its hit's record too: sp_wiifit_sun_hold 662, claim ult.wiifit.sun-shot)   // (the Deathball is gone in the record of its hit: sp_brave_m17 501 logs the damage alone, claim ult.brave.deathball-hit)
bool ult_article_shield_logged(const Entity *art) { return ew_kind(art->art.kind) || art->art.kind == ULT_WK_KOOPAJR_MECHAKOOPA /* (the Mechakoopa's shield contact is logged: sp_koopajr_mk_shield 453) */ || art->art.kind == ULT_WK_ELIGHT_BUNSHIN; }
bool ult_article_silent_zero(const Entity *art) { return art->art.kind == ULT_WK_SNAKE_TRENCHMORTAR_BULLET || art->art.kind == ULT_WK_MURABITO_WATER || art->art.kind == ULT_WK_PIKMIN || art->art.kind == ULT_WK_WIIFIT_SUN || art->art.kind == ULT_WK_REFLET_ELWIND || art->art.kind == ULT_WK_ROCKMAN_CRASHBOMB || art->art.kind == ULT_WK_SNAKE_NIKITA_MISSILE || art->art.kind == ULT_WK_EFLAME_ESWORD || art->art.kind == ULT_WK_BRAVE_SLEEP || art->art.kind == ULT_WK_BRAVE_EXPLOSION || art->art.kind == ULT_WK_ZELDA_PHANTOM || art->art.kind == ULT_WK_MARIO_PUMP_WATER || art->art.kind == ULT_WK_PZ_WATER; }   // (F.L.U.D.D.'s water pushes without a log, sp_mario_fludd_hitw 501; its flight's damage-0 hit is not logged: sp_snake_art 556; the flying sword's: sp_eflame_art; Snooze's: sp_brave_art 804; the Phantom's first frames: sp_zelda_ph_a26 372)
bool ult_article_lag_short(const Entity *art) { return ex_boom(art->art.kind) || art->art.kind == ULT_WK_PICKEL_BLAST; }   // (the TNT's blast too: the victim creeps through its stop, sp_pickel_steve_tntone_nair 472)
// (the riderless ride, ESCAPE, stops nobody but itself: Wario, off the bike since 390, has no hitlag at its hit of 419 in sp_wario_pt_bike_fwd, and 12 at its hit of 400 still in ESCAPE_START; claim ult.wario.bike-rehit-power)
// (Steve's up smash block: its rapid hits stop him a tick each, his swing waits with them; sp_pickel_steve_pt1231_usmash 421, 428, 435, 448)
bool ult_article_owner_lag(const Entity *art) { return art->art.kind == ULT_WK_PICKEL_STUFF || ult_pikmin_chain_owner_lag(art) || (mw_kind(art->art.kind) && art->art.kind != ULT_WK_PICKEL_PUSHOBJECT) || bunshin_kind(art->art.kind) || (bike_kind(art->art.kind) && !(art->art.kind == ULT_WK_WARIO_BIKE && ult_cart(art)->status == ULT_WS_BIKE_ESCAPE)) || (ex_boom(art->art.kind) && art->art.kind != ULT_WK_SHEIK_FUSIN); }

// --- spawning ----------------------------------------------------------------------------------------------

static void set_status(World *w, Entity *e, s32 status);
static void remove_weapon(World *w, Entity *e);
static bool olm_strikable(const World *w, const Entity *art, f32 *r);   // (Olimar's clinging Pikmin as a target: ult_ft_pikmin_art.inc, PT1219 round 4)
static void olm_strike_seg(const Entity *art, Vec3 *p0, Vec3 *p1);
static bool olm_struck(World *w, Entity *art, Entity *atk, u32 hbi);
static bool olm_struck_weapon(World *w, Entity *art, Entity *wp, u32 hbi);
static bool t3_released(const Entity *x);
static bool t3_cross(s32 kind);
static bool article_is(const World *w, const Entity *owner, const Entity *e, s32 article_id);
static bool single_held(const World *w, const Entity *owner, s32 article_id);
static void ball_shoot(World *w, Entity *owner, Entity *e);
static void ball_status(World *w, Entity *e, s32 status);
static void ball_fresh(World *w, Entity *e);
static void ball_hold_place(World *w, Entity *e);
static void lucario_hold_place(World *w, Entity *e, const Entity *own);
void ult_sx_fresh(World *w, Entity *e);
static void flash_status(World *w, Entity *e, s32 status);
static void tome_status(World *w, Entity *e, s32 status);
static void gordo_status(World *w, Entity *e, s32 status);
static void gordo_make(World *w, Entity *owner, Entity *e);
static void gordo_shoot(World *w, Entity *owner, Entity *e);
static void gordo_act(World *w, Entity *e);
static void gordo_move(World *w, Entity *e);
static void gordo_collide(World *w, Entity *e);
static void gordo_hit(World *w, Entity *e);
static void tome_make(World *w, Entity *owner, Entity *e);
static void tome_act(World *w, Entity *e);
static void tome_hit(World *w, Entity *e);
static void flash_act(World *w, Entity *e);
static void flash_collide(World *w, Entity *e);
static void flash_make(World *w, Entity *owner, Entity *e);
static void flash_power(World *w, Entity *e);
static void change_motion(World *w, Entity *e, const char *kind);
static void xart_status(World *w, Entity *e, s32 status);
static void palutena_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static bool t2_script_op(World *w, Entity *e, u32 op, u32 name, const u32 *args, u32 nargs, u32 *ret);
static void t2_place_hb(World *w, Entity *e, u32 slot, Vec3 *p);
static void t2_late(World *w, Entity *e);
static void hydrant_stand(World *w, Entity *e);
static void hydrant_shoot(World *w, Entity *e);
static void hydrant_unstand(World *w, Entity *e);
static void xart_act(World *w, Entity *e);
static void xart_move(World *w, Entity *e);
static void xart_collide(World *w, Entity *e);
static void xart_hit(World *w, Entity *e);
static void ball_recoil(World *w, Entity *e);
static void ball_lookback(Entity *e);
static void ball_act(World *w, Entity *e);
static void ball_collide(World *w, Entity *e);
static bool rhombus_touch(World *w, const Entity *e, f32 up, f32 down, f32 half, s32 side);

// ref: the entrance of Inkling (lua2cpp_inkling / main; the probe's items list): a weapon of kind INKLING_SQUID (0x187) from the entrance's first frame to its last, at the fighter's place,
// its motion frame counting with the entrance's; it shows for the first 16 frames (read off sp_inkling_roller and sp_inkling_splashbomb, which the probe that named the kind recorded)
// Pyra's sword is held from the first record and made anew when the old one is caught (claim ult.eflame.esword-have): the player's active Pyra keeps one
void ult_article_sword_frame(World *w, Entity *owner)
{
    // (Pyra only if she is the one the player picked: the one a swap from Mythra wakes holds no sword in the game's lists, sp_elight_art 638 .. 960; Mythra's is there from the first record
    // and from the swap's, sp_eflame_art 642)
    const char *n = ult_char(w, owner)->base.name;
    bool pyra = !strcmp(n, "eflame");
    if ((!pyra && strcmp(n, "elight")) || ult_cext(owner)->status < 0 || !player_is_active(w, owner) || (pyra && player_body_c(w, owner->fighter.port, 0) != owner)) return;
    for (s32 i = 0; i < w->nentities; i++) {   // (the held one, not a clone's)
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && ew_kind(o->art.kind) && world_entity((World *)w, o->art.spawner) == owner && !ult_cart(o)->ended && !ult_cart(o)->pkw[5]) return;
    }
    (void)ult_article_generate(w, owner, ULT_EFLAME_ARTICLE_ESWORD);
}

// GameModule.entry (live play): the entrance props of this fighter (claim ult.entry.props): Mario's pipe, Fox's Arwing, Peach's parasol ...
void ult_article_entry_props(World *w, Entity *owner)
{
    const char *n = ult_char(w, owner)->base.name;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEntry); i++)
        if (!strcmp(kWeaponsEntry[i].fighter, n) && !prp_has_agent(kWeaponsEntry[i].agent)) (void)ult_article_generate(w, owner, kWeaponsEntry[i].article_id);   // (the props the entrance's scripts make themselves: ult_article_props.inc)
}

// The agent names ("fox_arwing") of this fighter's entrance props, one per call by index, NULL past the last (the presentation asks for their models before the entrance).
const char *ult_article_entry_agent(const char *fighter, u32 i)
{
    for (u32 k = 0; k < SM_ARRAY_COUNT(kWeaponsEntry); k++)
        if (!strcmp(kWeaponsEntry[k].fighter, fighter) && i-- == 0) return kWeaponsEntry[k].agent;
    return NULL;
}

void ult_article_entry(World *w, Entity *owner)
{
    if (!strcmp(ult_char(w, owner)->base.name, "gamewatch")) { (void)gfd_entry(w, owner); return; }   // (his entrance's article, wave 33f)
    if (strcmp(ult_char(w, owner)->base.name, "inkling")) return;
    ult_iflag_set(ult_ext(owner), 0xE1, true);   // FIGHTER_INKLING_INSTANCE_WORK_ID_FLAG_CAN_SPECIAL_LW_BOMB: a Splat Bomb may be made while none exists (the game's C++ keeps it; claim ult.inkling.splatbomb)
    Entity *e = ult_article_generate(w, owner, ULT_INKLING_ARTICLE_SQUID);
    if (!e) return;
    UltArticle *a = ult_art(e);
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    a->pending = 0;
    a->fresh = 1;
    a->status = -1;
    a->motion = 0x7997fc339ULL;
    a->init_life = a->life = 0;
    a->pkw[0] = 1;   // (the entrance's: its own frame, visibility and end, below; the scripts' calls leave it alone)
}

// The owner's other live Illusion that is not a shadow (the shadow's path to follow); NULL when e is the first of the rush.
static const Entity *ill_first(const World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o != e && o->kind == SM_KIND_ARTICLE && o->art.kind == e->art.kind && o->art.spawner == e->art.spawner && !ult_cart(o)->ended && !ult_cart(o)->pkw[1]) return o;
    }
    return NULL;
}

// The held capsule's place (HAVED, the side taunt; claim ult.mariod.taunt-capsule): the owner's HaveL joint, exactly (all 77 records of the game's
// taunt_s to 1e-2; HaveR / HandL / HandR are 4 .. 11 off on average), z 0
static void cap_haved_place(World *w, Entity *e)
{
    Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    Vec3 hj = owner->posture.pos;
    (void)ult_joint_world(w, owner, H("havel"), &hj);
    e->posture.pos = v3(hj.x, hj.y, 0.0F);
}

// generate_article_enable makes nothing while the owner has one of that id, except the breaths: Charizard's Flamethrower keeps four in the air (sp_plizardon_art 359 .. 400)
bool ult_article_enable_many(const World *w, const Entity *owner, s32 article_id)
{
    const UltChar *c = ult_char(w, owner);
    if (article_id == ULT_MURABITO_ARTICLE_WATER && !strcmp(c->base.name, "murabito")) return true;   // (Timber's drops: one every water_interval while the last still falls, wave 35e)
    if (article_id == ULT_BUDDY_ARTICLE_BULLET && !strcmp(c->base.name, "buddy")) return true;
    if (article_id == ULT_MIIG_ARTICLE_MIIMISSILE && !strcmp(c->base.name, "miigunner"))   // (Gunner Missile's homing ones: up to param_miimissile max_req (2) at once; R7-U-MIIARTS2)
        return ult_article_count(w, owner, article_id) < (s32)ult_vl(w, owner, "param_miimissile", "max_req");
    if (article_id == ULT_SAMUS_ARTICLE_BOMB && !strcmp(c->base.name, "samus")) return true;   // (the morph ball's bombs: up to bomb_max_req at once, the status's own count gates them; sp_samus_bomb_jump 411)   // (Banjo's eggs and blaster shots: up to missile_num at once, gated by the status's own count)
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsBreath); i++)
        if (!strcmp(kWeaponsBreath[i].fighter, c->base.name) && kWeaponsBreath[i].article_id == article_id) return true;
    return false;
}

void (*ult_article_census_fn)(const World *w, const Entity *owner, s32 article_id, const Entity *made);

static Entity *article_generate(World *w, Entity *owner, s32 article_id);

// ArticleModule::generate_article(_enable) and the status code's generate: the owner's weapon of that id. The census hook (ultimatesim --census) is told
// every request, made or not (a weapon the sim has no def for makes nothing: PB-U-MODELS).
Entity *ult_article_generate(World *w, Entity *owner, s32 article_id)
{
    Entity *made = article_generate(w, owner, article_id);
    // a weapon made in a status that deals less damage alone takes the same share (Mr. Game & Watch's forward air out of a short hop: its bomb's burst deals 12 x 1.26 x
    // mini_jump_attack_mul 0.85 = 12.852, sp_gamewatch_pt_fair 368; the knockback keeps the move's damage as the fighter's own aerial does; claim ult.gamewatch.bomb-damage)
    if (made && made->kind == SM_KIND_ARTICLE && owner->kind == SM_KIND_FIGHTER && ult_cext(owner)->dmg_mul > 0.0F) ult_art(made)->dmg_mul = ult_cext(owner)->dmg_mul;
    if (ult_article_census_fn) ult_article_census_fn(w, owner, article_id, made);
    return made;
}

static Entity *article_generate(World *w, Entity *owner, s32 article_id)
{
    const UltChar *c = ult_char(w, owner);
    const UltChar *kd = ult_kirby_donor(w, owner);   // (Kirby with a copy ability makes the donor's articles: the ids are the donor's own, FIGHTER_<DONOR>_GENERATE_ARTICLE_*; claim ult.kirby.copy-articles)
    const char *fname = kd ? kd->base.name : c->base.name;
    if (!kd && !strcmp(c->base.name, "pickel") && article_id != ULT_PICKEL_ARTICLE_PUSHOBJECT && article_id >= 0) return ult_pkobj_generate(w, owner, article_id);   // (ult_pickel_obj.c; the throws' piston is a table weapon, ult_article_scripted.inc)
    const UltWeaponDef *d = NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeapons); i++)
        if (!strcmp(kWeapons[i].fighter, fname) && kWeapons[i].article_id == article_id) d = &kWeapons[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTier2); i++)
        if (!strcmp(kWeaponsTier2[i].fighter, fname) && kWeaponsTier2[i].article_id == article_id) d = &kWeaponsTier2[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTier3); i++)
        if (!strcmp(kWeaponsTier3[i].fighter, fname) && kWeaponsTier3[i].article_id == article_id) d = &kWeaponsTier3[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTier4); i++)
        if (!strcmp(kWeaponsTier4[i].fighter, fname) && kWeaponsTier4[i].article_id == article_id) d = &kWeaponsTier4[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsWiifit); i++)
        if (!strcmp(kWeaponsWiifit[i].fighter, fname) && kWeaponsWiifit[i].article_id == article_id) d = &kWeaponsWiifit[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsBreath); i++)
        if (!strcmp(kWeaponsBreath[i].fighter, fname) && kWeaponsBreath[i].article_id == article_id) d = &kWeaponsBreath[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsExplosion); i++)
        if (!strcmp(kWeaponsExplosion[i].fighter, fname) && kWeaponsExplosion[i].article_id == article_id) d = &kWeaponsExplosion[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRockman); i++)
        if (!strcmp(kWeaponsRockman[i].fighter, fname) && kWeaponsRockman[i].article_id == article_id) d = &kWeaponsRockman[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSzerosuit); i++)
        if (!strcmp(kWeaponsSzerosuit[i].fighter, fname) && kWeaponsSzerosuit[i].article_id == article_id) d = &kWeaponsSzerosuit[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsJackFire); i++)
        if (!strcmp(kWeaponsJackFire[i].fighter, fname) && kWeaponsJackFire[i].article_id == article_id) d = &kWeaponsJackFire[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPtrainer); i++)
        if (!strcmp(kWeaponsPtrainer[i].fighter, fname) && kWeaponsPtrainer[i].article_id == article_id) d = &kWeaponsPtrainer[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSnake); i++)
        if (!strcmp(kWeaponsSnake[i].fighter, fname) && kWeaponsSnake[i].article_id == article_id) d = &kWeaponsSnake[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsWario); i++)
        if (!strcmp(kWeaponsWario[i].fighter, fname) && kWeaponsWario[i].article_id == article_id) d = &kWeaponsWario[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEflame); i++)
        if (!strcmp(kWeaponsEflame[i].fighter, fname) && kWeaponsEflame[i].article_id == article_id) d = &kWeaponsEflame[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPopo); i++)
        if (!strcmp(kWeaponsPopo[i].fighter, fname) && kWeaponsPopo[i].article_id == article_id) d = &kWeaponsPopo[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsBrave); i++)
        if (!strcmp(kWeaponsBrave[i].fighter, fname) && kWeaponsBrave[i].article_id == article_id) d = &kWeaponsBrave[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPikachu); i++)
        if (!strcmp(kWeaponsPikachu[i].fighter, fname) && kWeaponsPikachu[i].article_id == article_id) d = &kWeaponsPikachu[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsKoopajr); i++)
        if (!strcmp(kWeaponsKoopajr[i].fighter, fname) && kWeaponsKoopajr[i].article_id == article_id) d = &kWeaponsKoopajr[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRosetta); i++)
        if (!strcmp(kWeaponsRosetta[i].fighter, fname) && kWeaponsRosetta[i].article_id == article_id) d = &kWeaponsRosetta[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMewtwo); i++)
        if (!strcmp(kWeaponsMewtwo[i].fighter, fname) && kWeaponsMewtwo[i].article_id == article_id) d = &kWeaponsMewtwo[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRockmanBuster); i++)
        if (!strcmp(kWeaponsRockmanBuster[i].fighter, fname) && kWeaponsRockmanBuster[i].article_id == article_id) d = &kWeaponsRockmanBuster[i];
    if (!d && !strcmp(fname, "reflet")) {   // Robin's Arcfire and Elwind: the ids are the lua constants' (wave 32g, ult_ft_reflet_art_defs.inc)
        bool gok, eok;
        u32 gid = ult_lua_cval("FIGHTER_REFLET_GENERATE_ARTICLE_GIGAFIRE", &gok), eid = ult_lua_cval("FIGHTER_REFLET_GENERATE_ARTICLE_ELWIND", &eok);
        if (gok && (s32)gid == article_id) d = &kWeaponsReflet[0];
        else if (eok && (s32)eid == article_id) d = &kWeaponsReflet[1];
    }
    if (!d && !strcmp(fname, "pikmin") && article_id == 0) d = &kWeaponsPikmin[0];   // (the Pluck's Pikmin, wave 34a)
    if (!d && !strcmp(fname, "gamewatch")) {   // the Chef's food: the id is the lua constant's (wave 33f, ult_ft_gamewatch_art_defs.inc)
        bool fok;
        u32 fid = ult_lua_cval("FIGHTER_GAMEWATCH_GENERATE_ARTICLE_FOOD", &fok);
        if (fok && (s32)fid == article_id) d = &kWeaponsGamewatch[0];
        u32 bid = ult_lua_cval("FIGHTER_GAMEWATCH_GENERATE_ARTICLE_BOMB", &fok);
        if (fok && (s32)bid == article_id) d = &kWeaponsGamewatch[2];
        u32 oid = ult_lua_cval("FIGHTER_GAMEWATCH_GENERATE_ARTICLE_OIL", &fok);
        if (fok && (s32)oid == article_id) d = &kWeaponsGamewatch[3];
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsKrool); i++)
        if (!strcmp(kWeaponsKrool[i].fighter, fname) && kWeaponsKrool[i].article_id == article_id) d = &kWeaponsKrool[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsThrowaway); i++)   // (R4-U-ITEMS: the items left behind, made by the sim's own ids)
        if (!strcmp(kWeaponsThrowaway[i].fighter, fname) && kWeaponsThrowaway[i].article_id == article_id) d = &kWeaponsThrowaway[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMechakoopa); i++)   // (R7-U-MECHAKOOPA: Bowser Jr.'s Mechakoopa)
        if (!strcmp(kWeaponsMechakoopa[i].fighter, fname) && kWeaponsMechakoopa[i].article_id == article_id) d = &kWeaponsMechakoopa[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsPacman); i++)
        if (!strcmp(kWeaponsPacman[i].fighter, fname) && kWeaponsPacman[i].article_id == article_id) d = &kWeaponsPacman[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsTantan); i++)   // (Min Min's arms: the rope makes its fist itself, ult_ft_tantan_art.inc)
        if (!strcmp(kWeaponsTantan[i].fighter, fname) && kWeaponsTantan[i].article_id == article_id && !tmp_kind(kWeaponsTantan[i].kind)) d = &kWeaponsTantan[i];
    if (d && tm_kind(d->kind) && (ult_cext(owner)->status < 481 || ult_cext(owner)->status > 497) && (ult_cext(owner)->status < 500 || ult_cext(owner)->status > 505)) d = NULL;   // (the arm attacks only: ATTACK_WAIT .. ATTACK_COMBO; the up special's springs and the catch's arms are not modelled, claim ult.tantan.arm-articles)
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsJack); i++)
        if (!strcmp(kWeaponsJack[i].fighter, fname) && kWeaponsJack[i].article_id == article_id) d = &kWeaponsJack[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsDuckhuntGunman); i++)
        if (!strcmp(kWeaponsDuckhuntGunman[i].fighter, fname) && kWeaponsDuckhuntGunman[i].article_id == article_id) d = &kWeaponsDuckhuntGunman[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsRobot); i++)
        if (!strcmp(kWeaponsRobot[i].fighter, fname) && kWeaponsRobot[i].article_id == article_id) d = &kWeaponsRobot[i];
    if (!d && !strcmp(fname, "gaogaen")) {   // Alolan Whip's rope: the id is the lua constant's (wave 36b, ult_ft_gaogaen_art.inc)
        bool rok;
        u32 rid = ult_lua_cval("FIGHTER_GAOGAEN_GENERATE_ARTICLE_ROPE", &rok);
        if (rok && (s32)rid == article_id) d = &kWeaponsGaogaen[0];
    }
    if (!d && !strcmp(fname, "demon")) {   // Kazuya's Devil Blaster: the id is the lua constant's (wave 37g, ult_ft_demon_art.inc)
        bool bok;
        u32 bid = ult_lua_cval("FIGHTER_DEMON_GENERATE_ARTICLE_BLASTER", &bok);
        if (bok && (s32)bid == article_id) d = &kWeaponsDemon[0];
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsDolly); i++)   // (Terry's Burst and Fire: wave 48a)
        if (!strcmp(kWeaponsDolly[i].fighter, fname) && kWeaponsDolly[i].article_id == article_id) d = &kWeaponsDolly[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsLink); i++)   // (Link's sword beam: wave 50c)
        if (!strcmp(kWeaponsLink[i].fighter, fname) && kWeaponsLink[i].article_id == article_id) d = &kWeaponsLink[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMii); i++)   // (the Miis' weapons: R6-U-MIIARTS, ult_ft_mii_art.inc)
        if (!strcmp(kWeaponsMii[i].fighter, fname) && kWeaponsMii[i].article_id == article_id) d = &kWeaponsMii[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMiiC); i++)
        if (!strcmp(kWeaponsMiiC[i].fighter, fname) && kWeaponsMiiC[i].article_id == article_id) d = &kWeaponsMiiC[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsMiiH); i++)
        if (!strcmp(kWeaponsMiiH[i].fighter, fname) && kWeaponsMiiH[i].article_id == article_id) d = &kWeaponsMiiH[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSimple); i++)   // (wave PT1219 round 6: ult_article_simple.inc)
        if (!strcmp(kWeaponsSimple[i].fighter, fname) && kWeaponsSimple[i].article_id == article_id) d = &kWeaponsSimple[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsEntry); i++)   // (the live entrance's props: ult_article_entry_props)
        if (!strcmp(kWeaponsEntry[i].fighter, fname) && kWeaponsEntry[i].article_id == article_id) d = &kWeaponsEntry[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeaponsSimon); i++)
        if (!strcmp(kWeaponsSimon[i].fighter, fname) && kWeaponsSimon[i].article_id == article_id) d = &kWeaponsSimon[i];
    if (!d && !strcmp(c->base.name, "kirby")) {   // Kirby's Final Cutter shot: the id is the lua constant's (wave 24a, ult_ft_kirby_art_defs.inc)
        bool kok;
        u32 kid = ult_lua_cval("FIGHTER_KIRBY_GENERATE_ARTICLE_FINALCUTTERSHOT", &kok);
        if (kok && (s32)kid == article_id) d = &kWeaponsKirby[0];
    }
    if (!d && !strcmp(c->base.name, "kirby") && article_id == ULT_KIRBY_ARTICLE_STAR) d = &kWeaponsKirby[1];   // (the star of the spit and the swallow: made by ult_special_star_shot, wave 27d)
    if (!d && !kd && !strcmp(fname, "trail")) d = trl_def(article_id);   // (Sora's Thunder and Blizzard: ult_ft_trail_art.inc)
    if (!d && !kd) d = prp_def(fname, article_id);   // (the props: ult_article_props.inc, PB-U-PROPS)
    if (g_ult_audit) {   // (the missing-request audit, ult_audit.h: "article:<FIGHTER>:<id>", named offline from the lua constants)
        const char *af;
        u64 actx;
        char an[64];
        ult_audit_who(w, owner, false, &af, &actx);
        snprintf(an, sizeof an, "article:%s:%d%s%s", fname, (int)article_id, d && d->agent ? ":" : "", d && d->agent ? d->agent : "");
        ult_audit_note(UA_ARTICLE, d ? UA_REALISED : UA_UNBOUND, af, actx, an, 0, "article");
    }
    if (!d) return NULL;
    if (shw_kind(d->kind) && !shw_allow) return NULL;   // (the held jab's whip is made by its change_status_exist only)
    if (bike_kind(d->kind) && !ult_lua_has(w, owner, ULT_WARIO_S_START)) return NULL;   // (the bike is the interpreter's: without it Wario has no START and no bike; wave 10)
    if (d->kind == ULT_WK_EFLAME_FIREPILLAR && !ult_article_exists(w, owner, ULT_EFLAME_ARTICLE_ESWORD)) return NULL;   // (no pillar from a Pyra that holds no sword: the body a swap brings in lists none, sp_elight_art 805, sp_elight_air; claim ult.eflame.firepillar)
    if (d->kind == ULT_WK_LINK_SWORDBEAM && ult_article_exists(w, owner, ULT_LINK_ARTICLE_LINKBOMB)) return NULL;   // (no beam from the smash while a Remote Bomb is in his hands: sp_link_bomb_hold 657, claim ult.w48f.link-swordbeam)
    if (prp_kind(d->kind) && ult_article_exists(w, owner, article_id)) return NULL;   // (the ArticleModule holds one prop of an id: a second generate, the landing's replay of the script, makes nothing; sp_diddy_air 380)
    if (t1_single(d->kind) && single_held(w, owner, article_id)) return NULL;   // (the ArticleModule holds one of these: a second generate makes nothing; wave 4)
    if (d->kind == ULT_WK_SONIC_GIMMICKJUMP)   // (the spring the new one replaces is gone in the same record, its place in the list taken by the new one: sp_sonic_pt_spring2 481; claim ult.sonic.spring-replace)
        for (s32 i = 0; i < w->nentities; i++)
            if (article_is(w, owner, &w->entities[i], article_id) && w->entities[i].art.kind == ULT_WK_SONIC_GIMMICKJUMP) remove_weapon(w, &w->entities[i]);
    if (d->kind == ULT_WK_DIDDY_BANANA && ult_article_exists(w, owner, article_id)) return NULL;
    if (mk_kind(d->kind) && ult_article_exists(w, owner, article_id)) return NULL;   // (one Mechakoopa at a time: Tier 4, the wiki's; ult_ft_koopajr_art_mechakoopa.inc)   // (special_lw_banana_num_max 1: no second banana while his first is out, sp_diddy_banana_place 480)
    if (d->kind == ULT_WK_DH_GUNMAN && ult_article_exists(w, owner, article_id)) return NULL;   // (one Gunman at a time: the air script asks again 12 records after the first, sp_duckhunt_gunair2 344; wave 35e)
    if (tdu_kind(d->kind) && ult_article_exists(w, owner, article_id)) return NULL;   // (one dummy: the script asks again a few records on)
    if (hyd_kind(d->kind) && ult_article_exists(w, owner, article_id)) return NULL;   // (one hydrant at a time: the landing's motion restarts the script, which asks again; claim ult.pacman.hydrant-one)
    if (squid_kind(d->kind) && ult_article_exists(w, owner, article_id)) return NULL;
    // Simon's and Richter's Cross: one at a time. The side special pressed again while a cross flies (or comes back) plays its motion and makes none: game_specials1's generate_article
    // is refused (sp_simon_pt1231_cross 401 and 581: the status runs, no second cross; ours had three out; claim ult.simon.article-caps)
    if ((d->kind == ULT_WK_SIMON_CROSS || d->kind == ULT_WK_RICHTER_CROSS) && ult_article_exists(w, owner, article_id)) return NULL;   // (one squid: her scripts' generate asks only while FLAG_EXIST_SQUID is off, and the up special's lua makes it at the start; claim ult.r7.inkling-squid)
    Entity *e = article_spawn(w, entity_game(w, owner), owner, d->kind, 0, d->flags);
    if (!e) return NULL;
    e->art.id = next_item_id(w);
    e->fighter.chr = owner->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    safepos_flag(a, d->name);
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    if (t1_kind(d->kind)) {
        t1_generate(w, owner, e, d);
    } else if (shot_kind(d->kind)) {
        // a bouncing shot (claim ult.article.bounce-shot): thrown from the right hand at param angle (degrees, down is negative) and speed, life frames
        f32 ang = ult_vl(w, owner, d->params, "angle") * (ULT_PI / 180.0F), sp = ult_vl(w, owner, d->params, "speed"), sn, cs;
        ult_sincos(ang, &sn, &cs);
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 1;
        a->born = w->tick;
        if (d->kind == ULT_WK_LUIGI_FIREBALL) a->pending = 0, a->fresh = 1;   // (listed from the record of the generate, as Wolf's laser; claim ult.luigi.fireball)
        a->air = owner->situation != SM_GROUND;
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->pkw[0] = 0;   // the bounces so far
        if (d->kind == ULT_WK_MARIOD_DRCAPSULE) a->power_mul = ult_char(w, owner)->adjust_attack, a->pm_status = 1;   // (the owner's param_adjust attack point: 1.176 for Dr. Mario; claim ult.adjust.points)
        if (d->kind == ULT_WK_MARIOD_DRCAPSULE && ult_cext(owner)->status == UST_APPEAL) {
            // the side taunt's capsule (game_appealsr / _appealsl: generate_article_enable on frame 0, remove_exist on 78) is HAVED, not thrown: listed in the record of the
            // generate, motion haved, speed 0, its life standing at 70, on Dr. Mario's hand (the fx sweep's game run of taunt_s, 5773 .. 5849; claim ult.mariod.taunt-capsule)
            a->pending = 0;
            a->speed[0] = a->speed[1] = 0.0F;
            set_status(w, e, ULT_WS_CAP_HAVED);
            cap_haved_place(w, e);
            return e;
        }
        set_status(w, e, ULT_WS_SHOT_REGULAR);
    } else if (smissile_kind(d->kind)) {
        // ref: param_supermissile: it leaves 9.9202 forward and 11.1753 up of the fighter (read off the trace) at (s_spd_x0 forward, s_spd_y0 down), slowing to a stop over s_acc_f frames
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * (d->kind == ULT_WK_SAMUSD_SUPERMISSILE ? 13.777F : 9.9202F), owner->posture.pos.y + (d->kind == ULT_WK_SAMUSD_SUPERMISSILE ? 11.0537F : 11.1753F), 0.0F);   // (Dark Samus: sp_samusd_art 501)
        a->pending = 0;
        a->fresh = 1;
        a->speed[0] = lr * ult_vl(w, owner, d->params, "s_spd_x0");
        a->speed[1] = -ult_vl(w, owner, d->params, "s_spd_y0");
        a->init_life = a->life = 0;   // (the probe's lifetime reads 0 all through)
        a->lerp = a->speed[0];        // (the start speeds, kept for the slowing)
        a->pkf[0] = a->speed[1];
        set_status(w, e, ULT_WS_MISSILE_READY);
    } else if (hmissile_kind(d->kind)) {
        // ref: lua2cpp_samus SPECIAL_S main (+0x1e780: generate_article_enable(MISSILE), then shoot_exist) and the missile's HOMING (main +0x2eab0: motion "homing", the life
        // counts down from h_life): made 10.3206 forward and 12.51806 up of the fighter on the ground (read off sp_samus_missile_n), 10.068 and 12.5123 in the air (sp_samus_missile_air; the arm cannon's place at frame 17 of the two motions), flying along its facing at h_spd; listed from the
        // record of the generate (the motion at frame 0), moving from the next
        a->air = owner->situation != SM_GROUND;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * (a->air ? 10.067977F : 10.3206F), owner->posture.pos.y + (a->air ? 12.5122707F : 12.51806F), 0.0F);
        if (d->kind == ULT_WK_MIIGUNNER_MIIMISSILE)   // (the Gunner's: from her gun, s3_ofs_x along it (param_special_s, Gunner Missile's row); no recording to fit as Samus's were)
            e->posture.pos = e->posture.pos_prev = miu_muzzle(w, owner, "haver", ult_vl(w, owner, "param_special_s", "s3_ofs_x"), 0.0F, NULL);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;   // (the probe's lifetime reads 0; the missile's own life is pkw[0])
        a->pkw[0] = (s32)ult_vl(w, owner, d->params, "h_life") - 2;   // (sp_samusd_air2: made at 848, burst at 966 with nothing in the way; the stage / hit ends of the older traces do not read it)
        a->pkw[2] = 0;                                             // (the updates so far)
        a->pkf[2] = ult_vl(w, owner, d->params, "h_spd");          // (the speed it flies at: slowed after h_homingf)
        a->pkf[0] = a->pkf[1] = lr < 0.0F ? 180.0F : 0.0F;   // the heading in degrees, and where it started (h_anglemax is the most it may turn from there)
        a->speed[0] = lr * ult_vl(w, owner, d->params, "h_spd");
        a->speed[1] = 0.0F;
        set_status(w, e, ULT_WS_HMISSILE_HOMING);
    } else if (cshot_kind(d->kind)) {
        // held on the gun while the charge builds (its place is the gun model's animation, not compared)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 0.9F, owner->posture.pos.y + 10.8F, 0.0F);
        if (d->kind == ULT_WK_MIIGUNNER_GUNNERCHARGE) e->posture.pos = e->posture.pos_prev = miu_muzzle(w, owner, "haver", 0.0F, 0.0F, NULL);   // (the Gunner's: on her gun hand)
        e->posture.facing = 0;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->motion = H("charge");
        a->status = ULT_WS_ARROW_HOLD;
    } else if (boom_kind(d->kind)) {
        // made in the hand by the motion's script (frame 5); held (HAVED) until its shoot, listed from the record of the generate, its place the hand's (the weapon's HAVED
        // animation is not imported: near the owner's front, not compared); it shows the other facing, as the held bomb does
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 10.0F, owner->posture.pos.y + 10.0F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        e->posture.facing = -owner->posture.facing;
        bool fl = false;
        (void)ult_wk_get_flag(ult_cext(owner), 0x2100000Du, &fl);   // FIGHTER_LINK_STATUS_BOOMERANG_FLAG_FLICK, set by SPECIAL_S's init
        a->pkw[2] = fl;
        if (fl) a->power_mul = ult_vl(w, owner, d->params, "flick_attack_mul");   // (FLY init: Attack.set_power_mul_status)
        ult_iflag_set(ult_ext(owner), 0xE0, true);   // FIGHTER_LINK_INSTANCE_WORK_ID_FLAG_BOOMERANG: out; SPECIAL_S's exit keeps the boomerang then (it removes it otherwise)
        set_status(w, e, ULT_WS_BOOM_HAVED);
    } else if (bomb_kind(d->kind)) {
        // ref: lua2cpp_link SPECIAL_LW main loop (+0x19870): the script's flag GENERATE_LINKBOMB makes it with generate_article_have_item; it is held in the hand (state 2, the item's
        // own animation, which is not imported: the place is near the owner's front and not compared) and listed from the record of the generate
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.0F, owner->posture.pos.y + 14.0F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->born = w->tick;   // (the Young Link bomb's clock, ult_article_tier4.inc)
        a->status = ULT_WS_BOMB_HOLD;
        a->motion = 0x66c767e32ULL;
        e->posture.facing = -owner->posture.facing;   // (the held item shows the other facing in the trace)
        e->situation = SM_AIR;
    } else if (blade_kind(d->kind)) {
        // held in the hand from the script's generate_article_enable (its place is the hand's animation, not compared); listed from the record of the generate
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.0F, owner->posture.pos.y + 8.0F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->status = ULT_WS_BLADE_HOLD;
        e->posture.facing = -owner->posture.facing;   // (the held item shows the other facing in the trace)
    } else if (bow_kind(d->kind)) {
        // held on the bow (its place is the bow model's animation, not imported: near the owner's front, not compared); joins on the record of the generate
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 13.0F, owner->posture.pos.y + 10.0F, 0.0F);
        e->posture.facing = arrow_kind(d->kind) ? 0 : owner->posture.facing;   // (Pit's held arrow shows no facing, Link's does)
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->motion = 0x5eed375b6ULL;   // (the held arrow's motion, read off the trace)
        a->status = ULT_WS_ARROW_HOLD;
    } else if (jolt_kind(d->kind)) {
        // ref: lua2cpp_pikachu pikachu_dengekidama (the ball, made 6.5 forward (param_special_n special_n_offset_*_x, times the fighter's scale) and 1 up of the fighter, falls
        // on the floor and makes the jolt where its rhombus (map_collision_dengekidama: 2 down) rests) and pikachu_dengeki REGULAR (main: motion "regular" at param_dengeki move_rate_,
        // life move_life_): it is listed from the record of the generate with its life two down (the trace: 82 of 84) and its motion at frame 0
        f32 x = owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", "special_n_offset_ground_x_") * ult_fp(w, owner, "scale"), fd = 0.0F;
        if (env_floor_below(w, (Vec2){ x, owner->posture.pos.y + 1.0F }, &fd) < 0) { a->ended = 1; return e; }   // (no floor to fall on: not traced)
        e->posture.pos = e->posture.pos_prev = v3(x, owner->posture.pos.y + 1.0F + fd + 2.0F + 0.01F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->rate = ult_vl(w, owner, "param_dengeki", "move_rate_");
        a->init_life = (s32)ult_vl(w, owner, "param_dengeki", "move_life_");
        a->life = a->init_life - 2;
        e->art.life = (f32)a->life;
        set_status(w, e, 0);
    } else if (egg_kind(d->kind)) {
        // ref: lua2cpp_buddy buddy_bullet FLY init (+0x31490: MISSILE type: speed = missile_speed along missile_angle, lr-signed x; accel (0, -missile_gravity), stable speed y missile_speed_y_max) and
        // FLY main (+0x30730: motion "missile", life missile_life); the fighter's special_n makes it missile_offset_x / _y from itself (sp_buddy_art: (26, 10.01) from (36, 0.01), facing left)
        // The blaster shot (Kazooie's Breegull Blaster, the fighter's SPECIAL_N_SHOOT statuses) is the same article of the bakyun type: its own speed / angle / gravity / life and offsets, the bound table
        // param_bound_bakyun (claim ult.buddy.bakyun; sp_buddy_egghit 392: 3.2 at 5 degrees, 14 forward and 7 up, 15 records). A bullet made while three are out is refused (missile_num: n_art_active_num)
        bool bk = ult_cext(owner)->status != UST_SPECIAL_N;
        f32 ang = ult_vl(w, owner, d->params, bk ? "bakyun_angle" : "missile_angle") * (ULT_PI / 180.0F), sp = ult_vl(w, owner, d->params, bk ? "bakyun_speed" : "missile_speed"), sn, cs;
        ult_sincos(ang, &sn, &cs);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", bk ? "bakyun_offset_x" : "missile_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", bk ? "bakyun_offset_y" : "missile_offset_y"), 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, bk ? "bakyun_life" : "missile_life");
        e->art.life = (f32)a->life;
        a->pkf[0] = 0.0F;   // the spin (degrees) and its rate
        a->pkf[1] = ult_vl(w, owner, d->params, bk ? "bakyun_init_angular_velocity" : "missile_init_angular_velocity");
        a->pkw[0] = 0;      // bounces so far
        a->pkw[1] = 0;      // a bounce to take on the next move: 1 length, 2 side
        a->pkw[2] = bk;     // the bakyun (blaster) type
        set_status(w, e, ULT_WS_EGG_FLY);
    } else if (fire_kind(d->kind)) {
        // ref: lua2cpp_edge edge_fire FLY_S / M / L main (+0x22b70 ..: life, motion special_n1 / 2 / 3, speed_x x lr, accel_x x lr, max_speed_x) by the fighter's SPECIAL_N_WORK_INT_CHARGE_KIND (S 1, M 2, L 3: set by
        // its game script before the generate at frame 20 / 7); made offset_x_ / offset_y_ from the fighter (sp_edge_art: (25, 13.01) from (36, 0.01))
        s32 kind = 1;
        (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &kind);
        if (kind < 1 || kind > 3) kind = 1;
        static const char *const lv[3] = { "s", "m", "l" };
        char k1[32], k2[32], k3[32], k4[32], k5[32], k6[32];
        snprintf(k1, sizeof k1, "offset_x_%s", lv[kind - 1]);
        snprintf(k2, sizeof k2, "offset_y_%s", lv[kind - 1]);
        snprintf(k3, sizeof k3, "life_%s", lv[kind - 1]);
        snprintf(k4, sizeof k4, "speed_x_%s", lv[kind - 1]);
        snprintf(k5, sizeof k5, "accel_x_%s", lv[kind - 1]);
        snprintf(k6, sizeof k6, "max_speed_x_%s", lv[kind - 1]);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", k1), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", k2), 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, k3);
        e->art.life = (f32)a->life;
        a->speed[0] = lr * ult_vl(w, owner, d->params, k4);
        a->speed[1] = 0.0F;
        a->pkf[0] = lr * ult_vl(w, owner, d->params, k5);   // the accel
        a->pkf[1] = ult_vl(w, owner, d->params, k6);        // the limit
        a->pkw[0] = kind - 1;
        a->air = owner->situation != SM_GROUND;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;   // (the flare and its burst are one use of the move: the burst's hit is not staled by the flare's; sp_edge_art 430)
        set_status(w, e, ULT_WS_FIRE_FLY_S + (kind - 1));
    } else if (wave_kind(d->kind)) {
        // ref: lua2cpp_cloud cloud_wave REGULAR main (+0x292c0: fn_29980(true) sets the ground energy to param_wave speed_ground x lr, motion "regular"; main +0x2b080: the life counts down from the
        // status frame 2) and the fighter's game script (generate_article at frame 12 / 7); made 12 forward of the fighter on the ground (sp_cloud_art: (24, 0.01) from (36, 0.01), facing left)
        a->air = owner->situation != SM_GROUND;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * (d->kind == ULT_WK_DOLLY_WAVE ? 11.0F : 12.0F), owner->posture.pos.y, 0.0F);
        if (d->kind == ULT_WK_CLOUD_WAVE && a->air) {   // the air Blade Beam stands shoot_y (2.0) over the fighter's place after this tick's move (sp_cloud_air 344: 12.311 + 0.32 + 2.0 = 14.631); claim ult.cloud.wave-air
            e->posture.pos.y += ult_gravity_next_step(w, owner) + ult_vl(w, owner, "param_special_n", "shoot_y");
            e->posture.pos_prev.y = e->posture.pos.y;
        }
        a->pending = 0;
        a->fresh = 1;
        if (d->kind == ULT_WK_DOLLY_WAVE) {
            // ref: lua2cpp_dolly dolly_wave NORMAL (main +0x35890: motion normal / normal_w, normal_air / normal_air_w by TYPE_AIR and the weapon's STRENGTH; exec +0x34ee0: the life counts down from the
            // status frame 2) and param_wave lifetime_<ground|air>_<w|s>, speed_<ground|air>_<w|s>; made 11 forward of Terry (sp_dolly_art: (25, 0.01) from (36, 0.01)); claim ult.dolly.wave-*
            s32 str = 1;   // (STRENGTH_W 1, S 0: the fighter's int, claim ult.dolly.strength)
            (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &str);
            a->pkw[0] = str == 1;   // (1 = the weak wave)
            char k1[32], k2[32];
            snprintf(k1, sizeof k1, "lifetime_%s_%c", a->air ? "air" : "ground", a->pkw[0] ? 'w' : 's');
            snprintf(k2, sizeof k2, "speed_%s_%c", a->air ? "air" : "ground", a->pkw[0] ? 'w' : 's');
            a->init_life = a->life = (s32)ult_vl(w, owner, d->params, k1);
            e->art.life = (f32)a->life;
            a->speed[0] = lr * ult_vl(w, owner, d->params, k2);
        } else {
        // the Limit Blade Beam: made under LIMIT_BREAK_SPECIAL the weapon's WEAPON_IW_INT_CUSTOMIZE_NO is 1 (the status change's set_custom 476 -> 1, ult_meters.c): its param_wave
        // reads take row 1 (life 47, speed 2.95) and its motions are the "_lb" ones (sp_cloud_limit_special 836; claim ult.cloud.limit-beam)
        a->pkw[2] = d->kind == ULT_WK_CLOUD_WAVE && ult_cloud_limit_special(owner);
        a->init_life = a->life = (s32)ult_vl_at(w, owner, d->params, (u32)a->pkw[2], "life");
        e->art.life = (f32)a->life;
        a->speed[0] = lr * ult_vl_at(w, owner, d->params, (u32)a->pkw[2], a->air ? "speed_air" : "speed_ground");
        }
        a->speed[1] = 0.0F;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        e->situation = a->air ? SM_AIR : SM_GROUND;
        set_status(w, e, ULT_WS_WAVE_REGULAR);
    } else if (hado_kind(d->kind)) {
        // ref: lua2cpp_ryu ryu_hadoken MOVE main (+0x4c460: motion move_<strength>, the life counts down in fn_4cc60) and the fighter's SPECIAL_N exec (fn_1be80: generate_article at the script's SHOOT flag);
        // made param_special_n shoot_x forward and shoot_y up of the fighter (sp_ryu_art: (17.2, 11.51) from (30.2, 0.01)); speed and life by the strength (the tap is W, 2)
        s32 str = 2;
        (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &str);
        // (S is 0: the status writes the strength from the special button's hold, ult_lua.c ryu_strength_hold; claim ult.ryu.strength-hold)
        if (str < 0 || str > 2) str = 2;
        static const char *const sk[3] = { "s", "m", "w" };
        char k1[24], k2[24];
        bool cok2 = false;   // (the half circle's Shakunetsu Hadoken, SPECIAL_N2_COMMAND: its own _sp speeds and lives; claim ult.ryu.shakunetsu)
        u32 sp_st = ult_lua_cval("FIGHTER_RYU_STATUS_KIND_SPECIAL_N2_COMMAND", &cok2);
        a->pkw[1] = cok2 && (u32)ult_cext(owner)->status == sp_st;
        snprintf(k1, sizeof k1, a->pkw[1] ? "speed_%s_sp" : "speed_%s", sk[str]);
        snprintf(k2, sizeof k2, a->pkw[1] ? "life_%s_sp" : "life_%s", sk[str]);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", "shoot_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_n", "shoot_y"), 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, k2);
        e->art.life = (f32)a->life;
        a->speed[0] = lr * ult_vl(w, owner, d->params, k1);
        a->speed[1] = 0.0F;
        a->pkw[0] = str;
        {   // the command Hadoken (236B: SPECIAL_N_COMMAND, 491) hits param_hadoken command_power_mul (1.2) harder: 11.34 -> 13.608, sp_ryu_cmd 410; claim ult.ryu.command-input
            bool cok = false;
            u32 cst = ult_lua_cval("FIGHTER_RYU_STATUS_KIND_SPECIAL_N_COMMAND", &cok);   // (Ken's statuses are Ryu's numbers)
            if (cok && !a->pkw[1] && (u32)ult_cext(owner)->status == cst) a->power_mul = ult_vl(w, owner, d->params, "command_power_mul"), a->pkw[2] = 1;   // (pkw[2]: WEAPON_RYU_HADOKEN_INSTANCE_WORK_ID_FLAG_COMMAND, ult_article_hand_work)
        }
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        if (a->pkw[1]) a->stale_fix = ult_stale_mul(w, e, (s32)(u32)H("special_n"), a->use);   // (the Shakunetsu's hits all take the queue's freshness of its making: 1.201 twice in sp_ryu_w47a_b41236 617, 619)
        set_status(w, e, ULT_WS_HADO_MOVE);
    } else if (pel_kind(d->kind)) {
        pel_make(w, owner, e, d);
    } else if (p31_kind(d->kind)) {
        p31_make(w, owner, e, d);
    } else if (gwat_kind(d->kind)) {
        gwat_make(w, owner, e, d);
    } else if (olm_kind(d->kind)) {
        olm_make(w, owner, e, d);
    } else if (gfd_kind(d->kind)) {
        gfd_make(w, owner, e, d);
    } else if (dhg_kind(d->kind)) {
        dhg_make(w, owner, e, d);
    } else if (rgy_kind(d->kind)) {
        rgy_make(w, owner, e, d);
    } else if (cr_kind(d->kind)) {
        cr_make(w, owner, e, d);
    } else if (ci_kind(d->kind)) {
        ci_make(w, owner, e, d);
    } else if (si_kind(d->kind)) {
        si_make(w, owner, e, d);
    } else if (mk_kind(d->kind)) {
        mk_make(w, owner, e, d);
    } else if (rp_kind(d->kind)) {
        rp_make(w, owner, e, d);
    } else if (thu_kind(d->kind)) {
        thu_make(w, owner, e, d);
    } else if (dy_kind(d->kind)) {
        dy_make(w, owner, e, d);
    } else if (rcl_kind(d->kind)) {
        rcl_make(w, owner, e, d);
    } else if (sbit_kind(d->kind)) {
        sbit_make(w, owner, e, d);
    } else if (miu_kind(d->kind)) {
        miu_make(w, owner, e, d);
    } else if (rg_kind(d->kind)) {
        rg_make(w, owner, e, d);
    } else if (trl_kind(d->kind)) {
        trl_make(w, owner, e, d);
    } else if (tm_kind(d->kind)) {
        tm_make(w, owner, e, d);
    } else if (gshu_kind(d->kind)) {
        // ref: lua2cpp_gekkouga gekkouga_shuriken START main (+0x35d60: motion start), HOLD (hold), SHOT (shot: the life counts down, the stage ends it), VANISH (vanish, speed_mul_on_vanish a tick, vanish_frame ticks);
        // made by game_specialn at the frame the motion makes it, on his hand joint havel (x y to 1e-4 every tick of START and HOLD, sp_gekkouga_art 351 .. 359; the z 1.8273 against his facing is a fit)
        Vec3 hj = owner->posture.pos;
        (void)ult_joint_world(w, owner, H("havel"), &hj);
        e->posture.pos = e->posture.pos_prev = v3(hj.x, hj.y, lr * 1.8273F);
        a->pending = 1;   // (made at 350, listed from 351)
        a->born = w->tick;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life_min");
        e->art.life = (f32)a->life;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, ULT_WS_SHUR_START);
    } else if (cbf_kind(d->kind) || cpun_kind(d->kind) || zdein_kind(d->kind)) {
        // ref: lua2cpp_captain SPECIAL_N main (Article.generate FALCONPUNCH, change_status_exist SPECIAL_N, change_motion special_n_l / _r ...) and the entrance's article: at his place, listed from the record
        // of the generate, its motion counting on with the fighter's (sp_captain_art 393 .. 455 and 4 .. 123)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        if (cpun_kind(d->kind)) {   // the Falcon Punch's copy stands where the motion started: the root motion's travel since frame 0 taken off (sp_captain_art 393: (36.0, 0.0103) while Captain is at 28.85)
            const UltExt *ox = ult_cext(owner);
            Vec3 t0 = ult_trans_at(w, owner, ox->motion, 0.0F);
            // (made in the tick his own box hits, the motion has crept into the stop already: the travel is the whole frame's, 7.1466 and not 6.9384, sp_captain_punch_hit 379)
            bool creeping = (f32)(s32)ox->frame != ox->frame;
            f32 tz = creeping ? ult_trans_at(w, owner, ox->motion, (f32)(s32)ox->frame + 1.0F).z : ox->trans.z;
            a->lerp = creeping ? (f32)(s32)ox->frame + 1.0F : ox->frame;   // (the motion's frame it counts from, ult_article_act)
            e->posture.pos.x -= lr * (tz - t0.z);
            e->posture.pos.z = 0.0F;   // (a weapon stands in the plane: the jostle's z on the fighter is not on the copy)
        }
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = zdein_kind(d->kind) ? (s32)ult_vl(w, owner, "param_dein", "life") : 0;
        a->air = owner->situation != SM_GROUND;
        e->situation = cpun_kind(d->kind) && !a->air ? SM_GROUND : SM_AIR;   // (the first record shows the floor, the rest the air)
        set_status(w, e, d->kind == ULT_WK_CAPTAIN_BLUEFALCON ? ULT_WS_CBF_ENTRY : 0);
    } else if (pal_kind(d->kind)) {
        palutena_make(w, owner, e, d);
    } else if (bbul_kind(d->kind)) {
        // ref: lua2cpp_bayonetta bayonetta_specialn_bullet MOVE main (+0x30ec0: motion move) / fn_31910 (the life counts down, the stage turns it to STAY) and the fighter's game_specialn (generate_article at the frames
        // 2 / 6 / 17 / 21, LEFT_FIRE off / on / off / on); made on her gun joint (havel, haver with LEFT_FIRE: sp_bayonetta_art 357 / 361 / 372 / 376, to 1e-4), flying at param_specialn_bullet speed (15) along
        // shoot_angle_h (6 degrees up the facing), life 10
        bool left = false;
        (void)ult_wk_get_flag(ult_cext(owner), 0x21000012u, &left);
        Vec3 jp = owner->posture.pos;
        // the foot variant of the arts (special_n_*_f: the guns on her heels) fires from the foot joints, the hand one from the hand joints (sp_bayonetta_hold 487: the second tap after the charge shots is special_n_fire_f,
        // the bullet at footl to 0.01; claim ult.bayonetta.foot-guns)
        bool foot = false;
        {
            const UltExt *ox = ult_cext(owner);
            u64 mk = ox->motion >= 0 ? ult_motion_def(w, owner, ox->motion)->kind : 0;
            foot = mk == H("special_n_fire_f") || mk == H("special_n_loop_f") || mk == H("special_n_start_f") || mk == H("special_n_charge_f") || mk == H("special_n_end_f");
        }
        (void)ult_joint_world(w, owner, H(foot ? (left ? "footr" : "footl") : (left ? "haver" : "havel")), &jp);
        f32 ang = ult_vl(w, owner, d->params, owner->situation == SM_GROUND ? "shoot_angle_h" : "shoot_angle_f") * (ULT_PI / 180.0F), sp = ult_vl(w, owner, d->params, "speed"), sn, cs;
        ult_sincos(ang, &sn, &cs);
        e->posture.pos = e->posture.pos_prev = jp;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        a->pkw[0] = ult_cext(owner)->status == 485 && ult_cext(owner)->prev_status == 484 ? 1 : 0;   // (a shot made by SPECIAL_N_FIRE 485 that SPECIAL_N_CHARGE 484 led to (the tap's goes 476 -> 485) is the charge bullet: MOVE plays move_charge_bullet, claim ult.bayonetta.charge-bullet)
        set_status(w, e, ULT_WS_BBUL_MOVE);
    } else if (key_kind(d->kind)) {
        fruit_generate(w, owner, e);   // (made in his hand; SPECIAL_N_SHOOT's throw event sends it: ult_ft_pacman_art_fruit.inc, claims ult.pacman.key-throw, ult.pacman.fruit-*)
    } else if (bbomb_kind(d->kind)) {
        // ref: param_special_lw (pos_offset_x / _y from the fighter, thrown at shoot_speed_<ground|air> along an angle drawn between shoot_angle_min_ and _max_, backwards: the trace has it
        // at (-58.89, 12.01) from (-67.89, 0.01) facing left, launched at (0.498, 1.092) = 1.2 at 65.5 degrees; a harness replays the traced launch: oracle item.launch), life param_buddybomb
        // life (135), the model turning angle_z_velocity (12) a frame
        bool air = owner->situation != SM_GROUND;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_lw", "pos_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_lw", "pos_offset_y"), 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;   // (the probe's lifetime reads 0)
        a->pkw[0] = 0;                // bounces so far
        a->pkw[1] = 0;                // a bound to take on the next move: 1 length, 2 side
        a->pkw[2] = (s32)ult_vl(w, e, d->params, "life");
        a->pkf[0] = 0.0F;             // the spin (degrees)
        f32 launch[2] = { 0.0F, 0.0F };
        if (oracle(w, owner, "item.launch", launch, sizeof launch)) {
            a->speed[0] = launch[0];
            a->speed[1] = launch[1];
        } else {
            f32 lo = ult_vl(w, owner, "param_special_lw", air ? "shoot_angle_min_air" : "shoot_angle_min_ground"), hi = ult_vl(w, owner, "param_special_lw", air ? "shoot_angle_max_air" : "shoot_angle_max_ground");
            f32 sp = ult_vl(w, owner, "param_special_lw", air ? "shoot_speed_air" : "shoot_speed_ground"), sn, cs;
            f32 ang = (lo + (hi - lo) * (f32)rng_gameplay(w, entity_index(w, owner), "ult.buddy.bomb-angle", 100) / 100.0F) * (ULT_PI / 180.0F);
            ult_sincos(ang, &sn, &cs);
            a->speed[0] = -lr * sp * cs;
            a->speed[1] = sp * sn;
        }
        e->posture.facing = -owner->posture.facing;   // (the trace shows it facing the way it flies)
        a->air = air;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, ULT_WS_BBOMB_FLY);
    } else if (dbl_kind(d->kind)) {
        dbl_make(w, owner, e, d);
    } else if (dly_kind(d->kind)) {
        dly_make(w, owner, e, d);
    } else if (flare1_kind(d->kind)) {
        // ref: lua2cpp_edge edge_flare1 FLY (motion "fly", life param_flare1 life, speed_x along the facing): made 10 forward and 10 up of the fighter by the side special's frame 8 (sp_edge_art 496:
        // (26, 10.01) from (36, 0.01), facing left), flying 5.601852 a frame (the param's 5.5 times 55 / 54: a fit, claim ult.edge.flare1-speed)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 10.0F, owner->posture.pos.y + 10.0F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;   // (the probe's lifetime reads 0; the flight's count is pkw[0])
        a->pkw[0] = (s32)ult_vl(w, owner, d->params, "life");
        // ref: lua2cpp_edge edge_flare1 FLY main: speed_x x lerp(1, speed_mul, RATIO); the damage takes lerp(1, power_mul, RATIO) (claim ult.edge.flare1-ratio). RATIO is the side special's
        // charge, the hold status's count (STATUS work int 0x11000005, kept into the shoot) over param_special_s hold_max (27): 1 / 27 tapped, 7 / 27 and 27 / 27 in the PT1230b recordings
        // (pt_edge_sflare_mid, _full: Fox takes 2.87 and 5.67, 1.5 x lerp(1, 3, RATIO) x 1.26)
        {
            s32 cnt = 1;
            (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &cnt);
            const f32 hm = ult_vl(w, owner, "param_special_s", "hold_max");
            const f32 r = hm > 0.0F ? (f32)cnt / hm : 1.0F / 27.0F;
            a->pkf[0] = r < 1.0F / 27.0F ? 1.0F / 27.0F : r > 1.0F ? 1.0F : r;
        }
        a->speed[0] = lr * ult_vl(w, owner, d->params, "speed_x") * (1.0F + (ult_vl(w, owner, d->params, "speed_mul") - 1.0F) * a->pkf[0]);
        a->power_mul = (1.0F - a->pkf[0]) + ult_vl(w, owner, d->params, "power_mul") * a->pkf[0];   // (the lerp as (1 - t) a + t b: Fox's 2.8700001 of sp_edge_sflare_mid)
        a->speed[1] = 0.0F;
        a->air = owner->situation != SM_GROUND;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, ULT_WS_FLARE1_FLY);
    } else if (flash_burst_kind(d->kind)) {
        if (d->kind == ULT_WK_LUCARIO_QIGONG) {
            // ref: lua2cpp_lucario game_specials (generate_article QIGONG at frame 24) and param_special_s offset_x / offset_y (offset_air_*): the burst stands there
            bool air = owner->situation != SM_GROUND;
            e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_s", air ? "offset_air_x" : "offset_x") * ult_fp(w, owner, "scale"), owner->posture.pos.y + ult_vl(w, owner, "param_special_s", air ? "offset_air_y" : "offset_y") * ult_fp(w, owner, "scale"), 0.0F);   // (times the fighter's scale 1.05: -26.2104, 7.3603 in sp_lucario_w43e_palmhit 350)
            a->pending = 0;
            a->fresh = 1;
            a->init_life = a->life = 0;
            a->air = air;
            e->situation = air ? SM_AIR : SM_GROUND;   // (the first record shows the floor)
            extern f32 ult_lucario_aurapower(const World *w, const Entity *owner);
            a->power_mul = ult_lucario_aurapower(w, owner) * ult_vl(w, owner, "param_qigong", "attack_mul");   // (the aura power x param_qigong attack_mul, as the sphere's: 9.879 on Fox at 0 %, sp_lucario_palmhit 350)
            a->pm_status = 2;
            a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
            set_status(w, e, 0);
            return e;
        }
        // the counter's burst: 14.5 forward and 10.5 up of the fighter (sp_edge_art 658: (21.5, 10.51) from (36, 0.01), facing left), its motion "attack" for 16 frames
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 14.5F, owner->posture.pos.y + 10.5F, 0.0F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->air = owner->situation != SM_GROUND;
        // the counter's hit version (FLASH_IW_FLAG_HIT, 0x20000006): the owner's SPECIAL_LW_HIT was entered with IS_HIT_SHIELD (0x21000011) and the absorbed damage in SHIELD_DAMAGE (0x1000008);
        // the weapon's ratio is that over param_flash shield_damage_charge_max (Fox's jab 1.89 / 18 = 0.105: boxes of 2.21 and size 17.13 between the script's 2 / 16.5 and 4 / 22.5; claim ult.edge.flash-hit)
        bool fhit = false;
        f32 fdmg = 0.0F;
        (void)ult_wk_get_flag(ult_cext(owner), 0x21000011u, &fhit);
        if (fhit) (void)ult_wk_get_float(ult_cext(owner), 0x01000008u, &fdmg);
        f32 fmax = ult_vl(w, owner, "param_flash", "shield_damage_charge_max");
        a->pkw[1] = fhit ? 1 : 0;
        a->lerp = fhit ? (fdmg / (fmax != 0.0F ? fmax : 0.1F) < 0.0F ? 0.0F : fdmg / (fmax != 0.0F ? fmax : 0.1F) > 1.0F ? 1.0F : fdmg / (fmax != 0.0F ? fmax : 0.1F)) : 0.0F;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, 0);
    } else if (bunshin_kind(d->kind)) {
        // ref: lua2cpp_elight elight_bunshin START (its motion special_s<N> by the fighter's SPECIAL_S_WORK_INT_BUNSHIN_NUM, special_air_s<N> in the air) and the fighter's game_specials (generate_article at
        // its frames 0, 4, 11, 18, 25, 32 with the count set before each): it is where the fighter stands after that tick's move (sp_elight_art 501: (31.261, 0.0103) at the fighter's place), facing the
        // same way, on the ground for its first record
        s32 n = 0;
        (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &n);
        if (n < 0 || n > 5) n = 0;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->situation = owner->situation == SM_GROUND ? SM_GROUND : SM_AIR;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->air = owner->situation != SM_GROUND;
        a->pkw[0] = n;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, ULT_WS_BUNSHIN_SLASH);
        ew_clone_sword(w, owner, e);   // (the clone's sword: made with it, listed with it, claim ult.elight.esword-clone)
    } else if (water_kind(d->kind)) {
        // made by the hydrant (hydrant_shoot places and aims it)
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, ULT_WS_WATER_MOVE);
    } else if (hyd_kind(d->kind)) {
        // the generate of SPECIAL_LW's frame 9: the hydrant is made on the fighter's place (sp_pacman_art 629: (36, 14.1703) from the same), falling at param_firehydrant fall_speed_y (the record of
        // the generate shows it, the first step comes with the next), life frames of life
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->speed[0] = 0.0F;
        a->speed[1] = -ult_vl(w, owner, d->params, "fall_speed_y");
        a->pkw[0] = -1;   // the runtime piece's slot once it stands, and its serial
        a->pkw[1] = 0;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        set_status(w, e, ULT_WS_HYD_FALL);
    } else if (illusion_kind(d->kind)) {
        // ref: lua2cpp_fox fox_illusion MOVE_GROUND / MOVE_AIR / STOP main (+0x274d0 ..: INT_LIFE = param_illusion life / life_stop, the motion move_ground / move_air / stop) and the
        // fighter's game_specialsstart (generate_article at frames 2 and 4). The first of a rush is a move, listed from the record of the generate on the owner's place; the second is the
        // STOP shadow, which replays the first's path two ticks late (read off sp_fox_ground; claim ult.fox.illusion)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->posture.facing = owner->posture.facing;   // (its hit sends the victim the way the rush goes: sp_falco_hit 338 launch x -0.1439; claim ult.falco.illusion)
        a->pending = 0;
        a->fresh = 1;
        a->air = owner->situation != SM_GROUND;
        bool shadow = ill_first(w, e) != NULL;
        a->init_life = a->life = (s32)ult_vl(w, owner, "param_illusion", "life");   // (the probe's lifetime reads param life all through, 6 for Fox, 11 for Falco; the count is pkw[0])
        e->art.life = (f32)a->life;
        a->pkw[0] = (s32)ult_vl(w, owner, "param_illusion", shadow ? "life_stop" : "life") - 1;
        a->pkw[1] = shadow;
        a->pkf[w->tick & 3] = owner->posture.pos.x;       // (its places by tick, for the shadow)
        a->pkf[4 + (w->tick & 3)] = owner->posture.pos.y;
        if (shadow) {
            const Entity *first = ill_first(w, e);
            if (first) e->posture.pos.x = e->posture.pos_prev.x = ult_cart(first)->pkf[(w->tick - 2) & 3], e->posture.pos.y = e->posture.pos_prev.y = ult_cart(first)->pkf[4 + ((w->tick - 2) & 3)];
        }
        set_status(w, e, shadow ? ULT_WS_ILL_STOP : a->air ? ULT_WS_ILL_AIR : ULT_WS_ILL_GROUND);
        e->situation = SM_GROUND;   // (the first record shows it on the ground, the rest in the air)
    } else if (needle_kind(d->kind)) {
        // ref: lua2cpp_sheik WEAPON_SHEIK_NEEDLE MOVE main +0x22F20 (life from param_needle, the "move" motion); it joins on the record of the generate (placed in
        // needle_place), flies at param_needle speed along its facing
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;   // (the throw's needles are one use of the move: they don't stale each other)
        a->air = owner->situation != SM_GROUND;
        a->speed[0] = lr * ult_vl(w, owner, d->params, "speed");
        a->speed[1] = 0.0F;
        if (a->air) {   // thrown in the air the needle flies param_special_n needle_angle (-35) degrees off the facing, down (sp_sheik_needle_air 541: -8.192, -5.736 = 10 at -35)
            f32 sn, cs;
            ult_sincos(ult_vl(w, owner, "param_special_n", "needle_angle") * 0.017453292F, &sn, &cs);
            a->speed[0] = lr * ult_vl(w, owner, d->params, "speed") * cs;
            a->speed[1] = ult_vl(w, owner, d->params, "speed") * sn;
        }
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        set_status(w, e, ULT_WS_NEEDLE_MOVE);
    } else if (ink_kind(d->kind)) {
        // ref: lua2cpp_inkling SPECIAL_N_SHOOT exec (+0x3620: STATUS_SPECIAL_N_WORK_INT_BULLET_NUM += 1, then Article.generate INKBULLET) and main's loop (the aim, the work float
        // STATUS_SPECIAL_N_WORK_FLOAT_SHOOT_DEGREE, shoot_angle at the start); the weapon's C++ gives it life min_life + (max_life - min_life) / (max_life_num - 1) a bullet up to max_life, flight at
        // default_speed along the aim, and the muzzle alternates between two places (read off sp_inkling_ink; claim ult.inkling.ink-bullet). It joins on the record of the generate
        s32 num = 1;
        f32 deg = ult_vl(w, owner, "param_special_n", "shoot_angle");
        (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &num);   // BULLET_NUM
        (void)ult_wk_get_float(ult_cext(owner), 0x01000007u, &deg);   // SHOOT_DEGREE
        if (num < 1) num = 1;
        s32 lmin = (s32)ult_vl(w, owner, d->params, "min_life"), lmax = (s32)ult_vl(w, owner, d->params, "max_life"), lnum = (s32)ult_vl(w, owner, d->params, "max_life_num");
        s32 step = lnum > 1 ? (lmax - lmin) / (lnum - 1) : 0, k = num - 1 < lnum - 1 ? num - 1 : lnum - 1;
        a->init_life = lmin + step * k;
        a->life = a->init_life - 1;   // (listed with one frame counted)
        e->art.life = (f32)a->life;
        a->pkw[0] = num - 1;
        a->pending = 0;
        a->fresh = 1;
        a->air = owner->situation != SM_GROUND;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;   // (one use of the move: the bullets of a burst don't stale each other)
        // ref: the weapon's C++: the last 24 shots' worth of ink (0.24 of the tank) weakens the bullet linearly, speed default_speed -> last_speed and attack default_attack -> last_attack with the
        // ink left after paying for it over that (read off sp_inkling_ink_empty: the 77th shot of 100 is the first under; claim ult.inkling.ink-low)
        f32 ink = 1.0e9F, ratio = 1.0F;
        if (ult_wk_get_float(ult_cext(owner), 0x52u, &ink)) {   // INSTANCE_WORK_ID_FLOAT_INK
            f32 lowmark = 0.24F * ult_vl(w, owner, "param_private", "ink_max");
            ink -= ult_vl(w, owner, "param_private", "sub_ink_special_n");   // (the shot's cost is paid after the bullet is made, in the same frame; the bullet takes the tank as it will stand)
            ratio = lowmark > 0.0F ? ink / lowmark : 1.0F;
            if (ratio > 1.0F) ratio = 1.0F;
            if (ratio < 0.0F) ratio = 0.0F;
        }
        a->lerp = ratio;
        f32 sn, cs, sp = ult_vl(w, owner, d->params, "last_speed") + (ult_vl(w, owner, d->params, "default_speed") - ult_vl(w, owner, d->params, "last_speed")) * ratio;
        ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn - ult_vl(w, owner, d->params, "accel_y");   // (the fall has acted once when it is listed)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->stale_fix = ult_stale_mul(w, e, (s32)(u32)H("special_n"), a->use);   // (its staleness is the owner's queue when it is made, not at the hit: ult.inkling.ink-stale)
        set_status(w, e, 0);
        a->frame = 1.0F;   // (the first record shows frame 1, and the script's wait(2) has run one of its frames: the second hitbox is on the record of frame 2)
        script_step(w, e, &e->scripts[0], a->rate, a->frame);
    } else if (roller_kind(d->kind)) {
        // ref: lua2cpp_inkling SPECIAL_S main (Article.generate ROLLER, then change_status START and the "start" motion): listed from the record of the generate, its place (its stale
        // spawn place, the trace's) not compared; its attacks and node places come from its motions (roller_place)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y, owner->posture.pos.z - 2.8537F);
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->motion = H("start");
        a->pkw[7] = (s32)w->tick;
        a->status = ULT_WS_ROLLER_START;
    } else if (rink_kind(d->kind)) {
        // ref: inkling_rollerink NORMAL (+0x3cff0: life param_rollerink life; the floor under it keeps it): where the wheel meets the floor, a collision circle of radius 1 over it
        f32 p[3], fd = 0.0F;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        if (ult_article_joint_pos(w, owner, ULT_INKLING_ARTICLE_ROLLER, H("roll"), p) && env_floor_below(w, (Vec2){ p[0], p[1] }, &fd) >= 0)
            e->posture.pos = e->posture.pos_prev = v3(p[0], p[1] + fd + 1.0F + 0.01F, 0.0F);
        e->situation = SM_GROUND;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        a->motion = H("normal");
        a->status = 0;
    } else if (sbomb_kind(d->kind)) {
        // ref: lua2cpp_inkling SPECIAL_LW main (Article.generate SPLASHBOMB once the ink is paid) and the weapon's HAVE (+0x3e830: motion "start", life up_life, hitboxes asleep): held in the
        // hand, listed from the record of the generate, its place the hand's animation (not compared); claim ult.inkling.splatbomb
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y, 0.4022F);
        a->pending = 0;
        a->fresh = 1;
        a->air = owner->situation != SM_GROUND;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "up_life");
        e->art.life = (f32)a->life;
        a->motion = H("start");
        ult_iflag_set(ult_ext(owner), 0xE1, false);   // (one at a time)
        set_status(w, e, ULT_WS_SB_HAVE);
    } else if (gordo_kind(d->kind)) {
        gordo_make(w, owner, e);
    } else if (tome_kind(d->kind)) {
        tome_make(w, owner, e);
    } else if (flash_kind(d->kind)) {
        flash_make(w, owner, e);
    } else if (ball_kind(d->kind)) {
        // ref: lua2cpp_mewtwo / lua2cpp_lucario START main (motion "start"): made in the hand by the script's generate_article and listed from that record at frame 0 (its place is the
        // hand's animation, not imported: not compared in the hold)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 4.6F, owner->posture.pos.y + 7.33F, 0.0F);   // (behind the fighter, read off the traces: Lucario's held sphere is 4.2 .. 4.9 back of him)
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->air = owner->situation != SM_GROUND;
        set_status(w, e, ULT_WS_BALL_START);
    } else if (bullet_kind(d->kind)) {
        // placed when it joins (bullet_place)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 1;
        a->born = w->tick;
        a->air = owner->situation != SM_GROUND;
        a->speed[0] = lr * ult_vl(w, owner, "param_special_n", "blaster_shoot_speed");
        a->speed[1] = 0.0F;
        a->init_life = a->life = (s32)ult_vl(w, owner, "param_blaster_bullet", "life");
        e->art.life = (f32)a->life;
        if (d->kind == ULT_WK_WOLF_BLASTER_BULLET) a->pending = 0, a->fresh = 1;   // (listed from the record of the generate, claim ult.wolf.bullet-join)
        if (d->kind == ULT_WK_FOX_BLASTER_BULLET && ult_cext(owner)->status == UST_THROW) a->pending = 0, a->fresh = 1, a->pkw[3] = 1, a->stale_fix = 1.05F;   // (Fox's down throw: listed from the record of the generate, claim ult.w48f.fox-dthrow-gun)
        set_status(w, e, ULT_WS_BULLET_FLY);
    } else if (squid_kind(d->kind)) {
        // ref: the squid (WEAPON_KIND_INKLING_SQUID): made by her up special's status code (SPECIAL_HI main: generate, change_motion hi_start, set_visibility_whole off) and by the
        // game scripts' squid sub-script (generate unless FLAG_EXIST_SQUID; change_motion to her motion, set_frame / set_rate to hers): listed from the record of the generate,
        // status NONE (-1), at her place, frame 0 (sp_inkling_ground 761, sp_inkling_air 1027, sp_inkling_m_grab_b 381 and 465; claim ult.r7.inkling-squid)
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->pending = 0;
        a->fresh = 1;
        a->init_life = a->life = 0;
        a->status = -1;
        a->motion = 0;
        a->pkw[7] = (s32)w->tick;
    } else if (prp_kind(d->kind)) {
        prp_make(w, owner, e, d);
    }
    return e;
}

// The held bomb's place: the owner's hand (HaveR), where the throw lets go of it (claim ult.inkling.splatbomb: read off sp_inkling_splashbomb's record of the throw)
static void sbomb_hand_place(World *w, Entity *owner, Entity *e)
{
    const UltChar *oc = ult_char(w, owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++)
        if (oc->bone_hash[b] == H("haver")) e->posture.pos = e->posture.pos_prev = v3(m[b].m[3][0], m[b].m[3][1], 0.0F);
}


// --- Inkling's Roller (claims ult.inkling.roller, ult.inkling.roller-ink) -------------------------------------------------------------------
// The Roller is a weapon whose model (fighter/inkling/model/roller: Have, Neck, Roll) plays the motions of the side special; its attacks are its motions' game scripts
// (agent inkling_roller), each a capsule on the Neck node. The node's place over a motion is sampled at load (ult_match.c wpath); relative to the fighter it is the pose less the
// motion's root move (the body's special_s_<motion> Trans, linear) and a fixed offset read off sp_inkling_roller. pkw[4]: the pose is the RUN's at the owner's frame (the walk that
// follows a run keeps it: the walk's own path is 1.4 off), pkw[5]: ticks since; pkw[6]: its attacks are off (the speed is under enable_attack_speed_x); pkw[7]: the tick a status or
// motion was changed (the frame that tick is the new one's 0).
static const f32 kRollerK[3] = { 0.178F, 0.118F, -0.062F };   // (the pose's offset from the fighter: forward, up, side)
static const f32 kRollerDrift[3][5] = {   // (the walk's drift from the carried run pose over the ticks since, a quartic in k fitted to sp_inkling_roller: forward, up, side)
    { -0.0056591F, 0.016284F, -0.0064541F, 0.00095479F, -3.3958e-5F },
    { -0.0083912F, 0.0320F, 0.0037772F, -0.00079094F, 4.0075e-5F },
    { -0.0019078F, 0.034414F, -0.012225F, 0.0014887F, -4.8947e-5F },
};

static Entity *roller_of(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (article_is(w, owner, &w->entities[i], ULT_INKLING_ARTICLE_ROLLER)) return &w->entities[i];
    return NULL;
}

// The body motion whose root move the roller's motion carries: special_s_<name> (special_air_s_<name> for air_<name>), the _no_ink variants the same
static f32 roller_trans_rate(const World *w, const Entity *owner, u64 motion)
{
    static const char *const kNames[] = { "start", "walk", "walk_turn", "dash", "run", "run_turn", "landing", "stop_wall", "end", "jump_end" };
    const UltChar *c = ult_char(w, owner);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kNames); i++) {
        char nm[48];
        for (int air = 0; air < 2; air++) {
            for (int ni = 0; ni < 2; ni++) {
                snprintf(nm, sizeof nm, "%s%s%s", air ? "air_" : "", kNames[i], ni ? "_no_ink" : "");
                if (H(nm) != motion) continue;
                snprintf(nm, sizeof nm, air ? "special_air_s_%s" : "special_s_%s", kNames[i]);
                const UltMotionDef *m = ult_motion_def(w, owner, ult_motion_index(c, H(nm)));
                return m && m->end > 0.0F ? m->trans_end[2] / m->end : 0.0F;
            }
        }
    }
    return 0.0F;
}

// The place of the Neck / Roll node (plus the script's offset) relative to the owner: forward along its facing, up, side (+ the model's x)
static bool roller_rel(World *w, const Entity *e, u64 bone, const Vec3 *off, f32 out[3])
{
    const UltArticle *a = ult_cart(e);
    const Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return false;
    const UltChar *c = ult_char(w, owner);
    u64 motion = a->motion;
    f32 frame = a->frame;
    if (a->pkw[4]) motion = H("run"), frame = ult_cext(owner)->frame;
    f32 len = 0.0F;
    if (!ult_wpath_motion(c, H("roller"), motion, NULL, NULL, &len) || len <= 0.0F) return false;
    f32 f = frame;
    while (f >= len) f -= len;
    f32 t[12];
    if (!ult_wpath_get(c, H("roller"), bone, motion, f, t)) return false;
    f32 o[3] = { off ? off->x : 0.0F, off ? off->y : 0.0F, off ? off->z : 0.0F }, p[3];
    for (int i = 0; i < 3; i++) p[i] = t[i] + t[3 + 3 * i] * o[0] + t[4 + 3 * i] * o[1] + t[5 + 3 * i] * o[2];
    out[0] = p[2] - roller_trans_rate(w, owner, motion) * f + kRollerK[0];
    out[1] = p[1] + kRollerK[1];
    out[2] = p[0] + kRollerK[2];
    if (a->pkw[4]) {
        f32 k = (f32)(a->pkw[5] < 15 ? a->pkw[5] : 15);
        for (int i = 0; i < 3; i++) out[i] += kRollerDrift[i][0] + k * (kRollerDrift[i][1] + k * (kRollerDrift[i][2] + k * (kRollerDrift[i][3] + k * kRollerDrift[i][4])));
    }
    return true;
}

static Vec3 roller_world(const Entity *owner, const f32 rel[3])
{
    f32 lr = (f32)owner->posture.facing;
    return v3(owner->posture.pos.x + lr * rel[0], owner->posture.pos.y + rel[1], owner->posture.pos.z - lr * rel[2]);
}

static void roller_place(World *w, Entity *e)
{
    const Entity *owner = world_entity(w, e->art.spawner);
    if (!owner) return;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        f32 r1[3], r2[3];
        if (!roller_rel(w, e, H("neck"), &hb->offset, r1)) continue;
        if (!roller_rel(w, e, H("neck"), &hb->offset2, r2)) memcpy(r2, r1, sizeof r2);
        Vec3 p1 = roller_world(owner, r1), p2 = roller_world(owner, r2);
        hb->pos = p1;
        hb->pos_prev = hb->shape == SM_SHAPE_CAPSULE ? p2 : p1;
        hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
    }
}

static void ball_change_status(World *w, Entity *owner, s32 article_id, s32 status);

// Inkling's squid of this owner (the entrance's too), NULL if none
static Entity *squid_of(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (squid_kind(w->entities[i].art.kind) && article_is(w, owner, &w->entities[i], ULT_INKLING_ARTICLE_SQUID)) return &w->entities[i];
    return NULL;
}

// The statuses the squid lives through: those whose game scripts drive it (DASH, RUN, the brakes and turns, the dash attack and grabs, the throws, the dodges,
// FALL_SPECIAL and its landing, the ink charge) and the up special's own. Leaving them takes it away in the record of the change, and FLAG_EXIST_SQUID with it,
// so the next script's sub-script makes a new one: the game's dash, run and brake keep one squid (id 1 in sp_inkling_m_*), the CATCH after the brake has none
// and the back throw makes the next (id 2, sp_inkling_m_grab_b 430, 465), the landing's end leaves none (sp_inkling_ground 893). The code that removes it is
// the game's C++, not read: this list is fitted to the traces (claim ult.r7.inkling-squid).
static bool squid_keeps(s32 st)
{
    switch (st) {
    case UST_DASH: case UST_TURN_DASH: case UST_RUN: case UST_TURN_RUN: case UST_RUN_BRAKE: case UST_TURN_RUN_BRAKE: case UST_ATTACK_DASH: case 0x39: case 0x3B: case UST_THROW:
    case UST_ESCAPE: case UST_ESCAPE_F: case UST_ESCAPE_B: case UST_ESCAPE_AIR: case UST_FALL_SPECIAL: case UST_LANDING_FALL_SPECIAL: case UST_ENTRY: case UST_REBIRTH:
    case UST_SPECIAL_HI: case 0x1EB: case 0x1EC: case 0x1ED: case 0x1EE: case 0x1F1: case 0x1F2: case 0x1F3:
        return true;
    default:
        return false;
    }
}
void ult_article_squid_status(World *w, Entity *owner, s32 status)
{
    if (owner->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, owner)->base.name, "inkling")) return;
    if (squid_keeps(status)) {   // (out of the up special's own statuses the squid's status is NONE: FALL 3 -> -1 at the landing's first record, sp_inkling_ground 853)
        Entity *q = status < 0x1EB || status > 0x1EE ? squid_of(w, owner) : NULL;
        if (q && !ult_art(q)->pkw[0] && ult_art(q)->status != -1) ult_art(q)->prev_status = ult_art(q)->status, ult_art(q)->status = -1, ult_art(q)->status_frame = 0;
        return;
    }
    ult_iflag_set(ult_ext(owner), 0xE2, false);   // FIGHTER_INKLING_INSTANCE_WORK_ID_FLAG_EXIST_SQUID
    Entity *q = squid_of(w, owner);
    if (q && !ult_art(q)->pkw[0]) remove_weapon(w, q);
}

void ult_article_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    if (shw_change_status(w, owner, article_id, status)) return;   // (Simon's and Richter's held jab, ult_ft_simon_art_whip.inc)
    if (yy_change_status(w, owner, article_id, status)) return;
    if (r6_change_status(w, owner, article_id, status)) return;   // (Banjo's pad, ult_article_simple.inc)
    if (mpw_change_status(w, owner, article_id, status)) return;
    if (prp_change_status(w, owner, article_id, status)) return;
    if (t1_change_status(w, owner, article_id, status)) return;
    if (miu_change_status(w, owner, article_id, status)) return;   // (Stealth Burst's bomb, ult_ft_mii_art.inc)
    if (article_id == ULT_JACK_ARTICLE_DOYLE && !strcmp(ult_char(w, owner)->base.name, "jack")) {   // (Joker's Arsene: LEAVE at the dismissal, the stances of the specials; ult_ft_jack_art.inc)
        for (s32 i = 0; i < w->nentities; i++)
            if (dy_kind(w->entities[i].art.kind) && article_is(w, owner, &w->entities[i], article_id) && ult_cart(&w->entities[i])->status != status) set_status(w, &w->entities[i], status);
        return;
    }
    ball_change_status(w, owner, article_id, status);   // (the charged balls' and the PK Flash's)
    if (article_id == ULT_GEK_ARTICLE_SHURIKEN && !strcmp(ult_char(w, owner)->base.name, "gekkouga")) {   // (ArticleModule::change_status: START -> HOLD)
        for (s32 i = 0; i < w->nentities; i++)
            if (gshu_kind(w->entities[i].art.kind) && article_is(w, owner, &w->entities[i], article_id) && ult_cart(&w->entities[i])->status != status) set_status(w, &w->entities[i], status);
        return;
    }
    Entity *sq = article_id == ULT_INKLING_ARTICLE_SQUID ? squid_of(w, owner) : NULL;
    if (sq) {   // (the up special's: JUMP 0, ROT 1, FALL 3, and NONE between; sp_inkling_ground 772, 786, 821)
        ult_art(sq)->prev_status = ult_art(sq)->status;
        ult_art(sq)->status = status;
        ult_art(sq)->status_frame = 0;
        return;
    }
    if (article_id != ULT_INKLING_ARTICLE_ROLLER) return;
    Entity *e = roller_of(w, owner);
    if (!e) return;
    UltArticle *a = ult_art(e);
    s32 was = a->status;
    a->prev_status = was;
    a->status = status;
    a->status_frame = 0;
    a->pkw[7] = (s32)w->tick;
    // the walk after a run goes on with the run's pose (ult.inkling.roller-walk-pose); any other change ends that
    if (status == ULT_WS_ROLLER_WALK && was == ULT_WS_ROLLER_RUN) a->pkw[4] = 1, a->pkw[5] = 0;
    else if (status != ULT_WS_ROLLER_WALK) a->pkw[4] = 0;
}

bool ult_article_chm_inherit;

void ult_article_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    Entity *sq = article_id == ULT_INKLING_ARTICLE_SQUID ? squid_of(w, owner) : NULL;
    if (sq) {   // (its motion from frame 0 at rate 1: the scripts' set_frame / set_rate and the landing's set_rate follow; no game script of its own)
        UltArticle *qa = ult_art(sq);
        if (qa->pkw[0]) return;   // (the entrance's keeps its own clock)
        qa->motion = motion;
        qa->frame = 0.0F;
        qa->rate = 1.0F;
        qa->pkw[7] = (s32)w->tick;
        // (the record of a change_motion reads it on the ground while she stands on it, the next records not: 381 / 391 / 404 of sp_inkling_m_ftilt, 761 and 853 of
        // sp_inkling_ground against her jump's 772 / 786; claim ult.r7.inkling-squid)
        sq->situation = owner->situation == SM_GROUND ? SM_GROUND : SM_AIR;
        sq->posture.pos.z = owner->posture.pos.z;
        return;
    }
    if (t1_change_motion(w, owner, article_id, motion)) return;
    if (r6_change_motion(w, owner, article_id, motion)) return;   // (Banjo's pad, ult_article_simple.inc)
    if (smt_change_motion(w, owner, article_id, motion)) return;
    if (prp_change_motion(w, owner, article_id, motion)) return;
    if (tdu_change_motion(w, owner, article_id, motion)) return;
    if (miu_change_motion(w, owner, article_id, motion)) return;   // (the Mii Gunner's throws' shots, ult_ft_mii_art.inc)
    if (article_id != ULT_INKLING_ARTICLE_ROLLER) return;
    Entity *e = roller_of(w, owner);
    if (!e) return;
    UltArticle *a = ult_art(e);
    u64 script = 0;
    if (!ult_wpath_motion(ult_char(w, owner), H("roller"), motion, &script, NULL, NULL)) return;
    hitbox_clear_all(&e->hit);
    a->pkw[4] = 0;
    a->pkw[6] = 0;
    a->pkw[7] = (s32)w->tick;
    a->rate = 1.0F;
    ult_article_motion(w, e, "inkling_roller", script);
    a->motion = motion;
}

u64 ult_article_motion_kind(const World *w, const Entity *owner, s32 article_id)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (article_is(w, owner, &w->entities[i], article_id) && article_id == ULT_INKLING_ARTICLE_ROLLER) return ult_cart(&w->entities[i])->motion;
    return 0x7fb997a80ull;
}

bool ult_article_joint_pos(const World *w, const Entity *owner, s32 article_id, u64 joint, f32 out[3])
{
    return ult_article_joint_pos_off(w, owner, article_id, joint, NULL, out);
}

bool ult_article_joint_pos_off(const World *w, const Entity *owner, s32 article_id, u64 joint, const f32 off[3], f32 out[3])
{
    if (article_id != ULT_INKLING_ARTICLE_ROLLER) return false;
    Entity *e = roller_of((World *)w, owner);
    if (!e) return false;
    f32 rel[3];
    const Vec3 o = off ? v3(off[0], off[1], off[2]) : v3(0.0F, 0.0F, 0.0F);
    if (!roller_rel((World *)w, e, joint, off ? &o : NULL, rel)) return false;
    Vec3 p = roller_world(owner, rel);
    out[0] = p.x, out[1] = p.y, out[2] = p.z;
    return true;
}

// The floor line under the wheel (within 10 down) takes ink (claim ult.inkling.roller-ink)
bool ult_article_paintable(World *w, const Entity *owner)
{
    f32 p[3], fd = 0.0F;
    if (!ult_article_joint_pos(w, owner, ULT_INKLING_ARTICLE_ROLLER, H("roll"), p)) return false;
    return env_floor_below(w, (Vec2){ p[0], p[1] }, &fd) >= 0 && fd >= -10.0F && fd <= 0.0F;
}

// ref: FighterSpecializer_Inkling::generate_rollerink: with the pool of the fighter's RollerInk articles one short of its size (11), the one with the least life goes; a new one is made where
// the wheel (the Roll node) is over the floor, listed from the record of the generate with param_rollerink's life
Entity *ult_article_rollerink(World *w, Entity *owner)
{
    s32 n = 0;
    Entity *old = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, ULT_INKLING_ARTICLE_ROLLERINK)) continue;
        n++;
        if (!old || ult_art(x)->life < ult_art(old)->life) old = x;
    }
    if (n >= 10 && old) remove_weapon(w, old);
    return ult_article_generate(w, owner, ULT_INKLING_ARTICLE_ROLLERINK);
}

// The shoot itself (claim ult.pit.arrow, ult.link.arrow, ult.samus.cshot): the held weapon is put where the bow's / the gun's joint is at the release (read off the traces: a
// weapon model's animation is not imported), given its speed, and appears on this record as it is, moving from the next.
static void do_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    if (sbomb_kind(e->art.kind)) {
        // ref: the script's ArticleModule::shoot at frame 12 of special_lw_min / _middle / _max: the weapon's THROWN (+0x3ef70) takes the charge rate (the fighter's charge frame over the
        // start motion's end frame) and the owner's hand place; the low throw (the charge not over charge_frame_to_low) has the down_life; claim ult.inkling.splatbomb
        f32 cf = 0.0F;
        s32 mx = 1;
        (void)ult_wk_get_float(ult_cext(owner), 0x01000007u, &cf);   // STATUS_SPECIAL_LW_WORK_FLOAT_CHARGE_FRAME
        (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &mx);     // STATUS_SPECIAL_LW_WORK_INT_MAX_CHARGE_FRAME
        a->pkf[0] = mx > 0 ? cf / (f32)mx : 0.0F;
        if (a->pkf[0] > 1.0F) a->pkf[0] = 1.0F;
        a->pkw[2] = cf <= ult_vl(w, owner, "param_special_lw", "charge_frame_to_low");   // DOWN_LIFE
        sbomb_hand_place(w, owner, e);
        a->fresh = 1;
        a->born = w->tick;
        set_status(w, e, ULT_WS_SB_THROWN);
        return;
    }
    if (boom_kind(e->art.kind)) {
        // ref: link_boomerang FLY init (+0x22d40): the energy's speed is flick_speed (a flicked throw) or speed along the angle, its accel against it (the angle from the stick's height:
        // not traced, 0 here); the weapon leaves 17.9357 forward and 8.8418 up of the owner (read off sp_link_boomerang / sp_toonlink_boomerang, a flicked throw), its life
        // flick_life or life; claim ult.link.boomerang
        const char *sp = a->pkw[2] ? "flick_speed" : "speed";
        a->pkf[0] = lr < 0.0F ? 180.0F : 0.0F;   // the heading (degrees)
        f32 v = ult_vl(w, owner, "param_boomerang", sp);
        a->speed[0] = lr * v;
        a->speed[1] = 0.0F;
        a->pkw[0] = (s32)ult_vl(w, owner, "param_boomerang", a->pkw[2] ? "flick_life" : "life");
        bool tl = e->art.kind == ULT_WK_TOONLINK_BOOMERANG;   // (Toon Link's: 11.83412 forward and 6.63589 up; Young Link's: 11.0727 and 7.4419, sp_younglink_art 507)
        bool yl = e->art.kind == ULT_WK_YOUNGLINK_BOOMERANG;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * (yl ? 11.0727F : tl ? 11.83412F : 17.935743F), owner->posture.pos.y + (yl ? 7.4419F : tl ? 6.635889F : 8.8418F), 0.0F);
        a->fresh = 1;
        a->born = w->tick;
        set_status(w, e, ULT_WS_BOOM_FLY);
        return;
    }
    if (cshot_kind(e->art.kind)) {
        // ref: lua2cpp_samus +0x6150 (the shoot's recoil reads WORK_INT_COUNT / cshot_charge_frame): the charge ratio sets the speed (min_speed .. max_speed), the hitbox lerp
        // and the scale; the shot starts 6.8387 forward and 10.3891 up of the fighter with its life already one down
        s32 cnt = 0;
        ult_wk_get_int(ult_cext(owner), 0x11000005u, &cnt);   // (STATUS_SPECIAL_N_WORK_INT_COUNT; the Gunner's STATUS_GUNNER_CHARGE_WORK_INT_COUNT is the same id)
        const bool gun = e->art.kind == ULT_WK_MIIGUNNER_GUNNERCHARGE;
        f32 t = (f32)cnt / ult_vl(w, owner, "param_special_n", gun ? "n1_cshot_charge_frame" : "cshot_charge_frame");
        if (t > 1.0F) t = 1.0F;
        if (t < 0.0F) t = 0.0F;
        a->lerp = t;
        const char *pg = gun ? "param_gunnercharge" : "param_cshot";
        f32 mn = ult_vl(w, owner, pg, "min_speed"), mx = ult_vl(w, owner, pg, "max_speed");
        a->speed[0] = lr * (mn + (mx - mn) * t);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.8387F, owner->posture.pos.y + 10.3891F, 0.0F);
        if (gun) {
            // ref: miigunner_gunnercharge SHOOT init (+0x3cf90): the speed lerped by IW_FLOAT_CHARGE along IW_FLOAT_SHOOT_ANGLE (param_gunnercharge angle 0), from the gun's muzzle
            // (the HaveR joint plus Laser Blaze's shoot offset along it: the charge's effect sits 7.98 out along the weapon's top; claim ult.mii.weapon-charge-blast)
            e->posture.pos = e->posture.pos_prev = miu_muzzle(w, owner, "haver", 7.98F, 0.0F, NULL);
        }
        a->life--;
        e->art.life = (f32)a->life;
        a->speed[1] = 0.0F;
    } else if (blade_kind(e->art.kind)) {
        // ref: lua2cpp_rockman / the item's own code (param_metalblade speed 1.9, flat): thrown from 9.6 forward and 5.99 up of the fighter, its hitbox on the item's node from the first record
        // (the trace: angle 70, kbg 50, bkb 20, damage 5, size 2, hitlag 0.5; its attacks do not stale), life one down; claim ult.rockman.blade
        a->speed[0] = lr * ult_vl(w, owner, "param_metalblade", "speed");
        a->speed[1] = 0.0F;
        {   // the throw's direction: SPECIAL_N's loop stores the stick in its first frames (work floats STICK_X / STICK_Y = 0x01000007 / 08) when it is past the 0.35 dead zone
            // (0.1225 squared), and the item flies along the stick snapped to eight directions (sp_rockman_bladedir: up (0, 1.9), down, forward-down (1.3435, 1.3435)); claim ult.rockman.blade-aim
            f32 sx = 0.0F, sy = 0.0F;
            (void)ult_wk_get_float(ult_cext(owner), 0x01000007u, &sx);
            (void)ult_wk_get_float(ult_cext(owner), 0x01000008u, &sy);
            if (sx * sx + sy * sy >= 0.1225F) {
                f32 ax = sx < 0.0F ? -sx : sx, ay = sy < 0.0F ? -sy : sy;
                f32 dx = sx < 0.0F ? -1.0F : 1.0F, dy = sy < 0.0F ? -1.0F : 1.0F;
                f32 sp = ult_vl(w, owner, "param_metalblade", "speed");
                if (ay < 0.41421356F * ax) dy = 0.0F;
                else if (ax < 0.41421356F * ay) dx = 0.0F;
                else dx *= 0.70710678F, dy *= 0.70710678F;
                a->speed[0] = dx * sp;
                a->speed[1] = dy * sp;
            }
        }
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 9.6F, owner->posture.pos.y - 0.0103F + 6.0F, 0.0F);
        a->life--;
        e->art.life = (f32)a->life;
        hitbox_activate(&e->hit, 0, 0);
        Hitbox *hb = &e->hit.hb[0];
        hb->bone = ULT_BONE_TOP;
        hb->damage = 5.0F, hb->angle = 70, hb->kbg = 50.0F, hb->bkb = 20.0F, hb->wkb = 0.0F, hb->radius = 2.0F;
        hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
        hb->shape = SM_SHAPE_SPHERE;
        hb->hitlag_mul = 0.5F, hb->sdi_mul = 1.0F;
        hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
        hb->move = -1;
        hb->instance = 0;
        a->hb_attr[0] = 88148215354ULL;
        a->no_stale = 1;
    } else if (larrow_kind(e->art.kind)) {
        // Link's: speed_min (a tap) at 2.5 degrees up (param_special_n bowarrow_angle; 2.6 -> (2.5975, 0.1134)), 10.773 forward and 9.7192 up of the fighter (Toon Link's: 5 degrees,
        // 11.883 forward and 7.2437 up, tap trace sp_toonlink_arrow)
        f32 sn, cs;
        // the charge (claim ult.link.arrow-charge): the bow's STATUS_BOW_WORK_FLOAT_CHARGE counts a frame per frame of the hold from the script's CHARGE flag, over bow_charge_max;
        // the arrow's speed and power are the lerp of speed_min .. speed_max / power_min .. power_max by it
        f32 ch = 0.0F, cmax = ult_vl(w, owner, "param_special_n", "bow_charge_max");
        (void)ult_wk_get_float(ult_cext(owner), 0x1000007u, &ch);
        f32 t = cmax > 0.0F ? ch / cmax : 0.0F;
        if (t > 1.0F) t = 1.0F;
        if (t < 0.0F) t = 0.0F;
        f32 sp = ult_vl(w, owner, "param_bowarrow", "speed_min") +
                 (ult_vl(w, owner, "param_bowarrow", "speed_max") - ult_vl(w, owner, "param_bowarrow", "speed_min")) * t;
        sp *= ult_vl(w, owner, "param_bowarrow", "init_spd_mul");
        a->lerp = t;
        {   // the angle: bowarrow_angle toward bowarrow_angle_charge_max by the charge
            f32 a0 = ult_vl(w, owner, "param_special_n", "bowarrow_angle"), a1 = ult_vl(w, owner, "param_special_n", "bowarrow_angle_charge_max");
            ult_sincos((a0 + (a1 - a0) * t) * (ULT_PI / 180.0F), &sn, &cs);
        }
        a->speed[0] = lr * sp * cs;
        a->speed[1] = sp * sn;
        if (e->art.kind == ULT_WK_TOONLINK_BOWARROW) e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 11.883F, owner->posture.pos.y + 7.2437F, 0.0F);
        else if (e->art.kind == ULT_WK_YOUNGLINK_BOWARROW) e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.2542F, owner->posture.pos.y + 8.5881F, 0.0F);   // (sp_younglink_art 354)
        else e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 10.773F, owner->posture.pos.y + 9.7192F, 0.0F);
    } else {
        // Palutena Bow's charge and aim (claim ult.pit.arrow-charge, sp_pit_aim / sp_pitb_aim): the hold counts the frames of status 481 in WORK_INT 0x11000005 (capped by the move's
        // charge_frame); the arrow adds speed_add / power_add per frame; a stick at or over up_stick_y at the release shoots it straight up (angle_up, speed_up), otherwise along the facing
        s32 ch = 0;
        (void)ult_wk_get_int(ult_cext(owner), 0x11000005u, &ch);
        s32 chmax = (s32)ult_vl(w, owner, "param_special_n", "charge_frame");
        if (chmax > 0 && ch > chmax) ch = chmax;
        if (ch < 0) ch = 0;
        a->pkf[0] = (f32)ch;
        // (the shot leaves the tick after the release; the recording aims up with the stick up through the release and let go of it in the shoot's tick: the stick of this tick or the one before)
        f32 sy = ult_cext(owner)->pad.stick[1] > ult_cext(owner)->pad.prev[1] ? ult_cext(owner)->pad.stick[1] : ult_cext(owner)->pad.prev[1];
        if (sy >= ult_vl(w, owner, "param_special_n", "up_stick_y")) {
            // the arrow leaves 3.0467 behind and 18.9677 over the fighter: the horizontal place turned 90 degrees about a pivot at (0.4855, 6.1175) of the fighter
            e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 3.0467F, owner->posture.pos.y + 18.9677F, 0.0F);
            f32 sp = ult_vl(w, owner, "param_bowarrow", "speed_up") + ult_vl(w, owner, "param_bowarrow", "speed_up_add") * (f32)ch;
            f32 sn, cs;
            ult_sincos(ult_vl(w, owner, "param_bowarrow", "angle_up") * (ULT_PI / 180.0F), &sn, &cs);
            a->speed[0] = lr * sp * cs;
            a->speed[1] = sp * sn;
        } else {
            e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 13.335812F, owner->posture.pos.y + 9.650165F, 0.0F);
            a->speed[0] = lr * (ult_vl(w, owner, "param_bowarrow", "speed") + ult_vl(w, owner, "param_bowarrow", "speed_add") * (f32)ch);
            a->speed[1] = 0.0F;
        }
    }
    a->fresh = 1;
    a->born = w->tick;
    set_status(w, e, blade_kind(e->art.kind) ? ULT_WS_BLADE_FLY : ULT_WS_ARROW_FLY);
    if (blade_kind(e->art.kind)) blade_fly_fx(w, e);
}

// PT1231b (claim ult.rockman.metalblade-fx): the Metal Blade's spinning rings, ROCKMAN_METALBLADE following its top at size 0.9, asked by its item code as it starts to
// fly, thrown by the special or as a held item (the fxsweep game log of rockman: req_follow port -1 at 2277 and 3485; ours made none, the playtest of 2026-12-31
// megaman-fox note at 3591)
static void blade_fly_fx(World *w, Entity *e)
{
    static const f32 z3[3] = { 0.0F, 0.0F, 0.0F };
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_hash40("rockman_metalblade"), ult_hash40("top"), z3, z3, 0.9F);
}

// --- the held item (ItemModule slot 0) -------------------------------------------------------------------------

// The held item if the handle still names one in the hand (pure: ult_item_held forgets a stale handle)
static Entity *item_held_peek(World *w, const Entity *owner)
{
    const UltExt *x = (const UltExt *)owner->game_ext;
    if (!x->holds_item) return NULL;
    Entity *it = world_entity(w, x->held_item);
    const bool crown = it && it->kind == SM_KIND_ARTICLE && (ci_kind(it->art.kind) || si_kind(it->art.kind));   // (and the items left behind, ult_article_throwaway.inc: HAVE 2 too)   // (K. Rool's crown item in a hand: its HAVE, ult_ft_krool_art.inc)
    if (!it || it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_ULTIMATE || ult_art(it)->ended || (crown && ult_art(it)->status != ULT_IS_CROWN_HAVE) ||
        (!crown && !(mk_kind(it->art.kind) && ult_art(it)->status == ULT_MK_HAVE && !ult_art(it)->pkw[2]) && (!(bomb_kind(it->art.kind) || it->art.kind == ULT_WK_SHEIK_BURSTGRENADE || p31_veg(it->art.kind) || hw_kind(it->art.kind) || blade_kind(it->art.kind) || it->art.kind == ULT_WK_DIDDY_BANANA) || ult_art(it)->status != ULT_WS_BOMB_HOLD)))   // (the blade: picked up, ult_article_pickup.inc)
        return NULL;
    return it;
}

Entity *ult_item_held_peek(World *w, const Entity *owner) { return item_held_peek(w, owner); }

Entity *ult_item_held(World *w, Entity *owner)
{
    Entity *it = item_held_peek(w, owner);
    if (!it) ult_ext(owner)->holds_item = 0;
    return it;
}

// Link's Remote Bomb (SPECIAL_LW_BLAST, claim ult.link.bomb-blast): the link event the status sends to the bomb makes it go off where it lies
bool ult_article_detonate(World *w, Entity *bomb)
{
    if (!bomb || bomb->kind != SM_KIND_ARTICLE || !bomb_kind(bomb->art.kind) || ult_art(bomb)->ended || ult_art(bomb)->status == ULT_WS_BOMB_EXPLODE) return false;
    // the event restarts the bomb's motion at 0 at twice the rate (sp_link_bomb_hold 761 .. 771: 0, 2, .. 20) and it goes off at 22 (state 7 from 772, two records)
    ult_art(bomb)->frame = 0.0F;
    ult_art(bomb)->pkw[4] = 1;
    return true;
}

// ref: ArticleModule::generate_article_have_item(boma, article, slot, hash): the article is made in the hand (only one of an id at a time)
// Young Link's and Toon Link's next bomb comes while the last one is thrown, lying or going off: only one in the hand holds it back (pt_younglink_bomb_up 697: the
// second bomb in the hand by the first lying on the floor; pt_younglink_bomb_count 427, pt_toonlink_bomb_count 427: by the first's blast). Ours waited for the last to be
// gone (ArticleModule::is_generatable and the make), so a bomb thrown up and lying took the next pull's bomb away (claim ult.younglink.bomb-count). Link's Remote Bomb stays
// one at a time (his down special sets it off). No cap past one in the hand is recorded.
bool ult_item_pull_blocked(World *w, Entity *owner, s32 article_id)
{
    const char *on = ult_char(w, owner)->base.name;
    const bool many = (article_id == ULT_YOUNGLINK_ARTICLE_BOMB && !strcmp(on, "younglink")) || (article_id == ULT_TOONLINK_ARTICLE_TOONLINKBOMB && !strcmp(on, "toonlink"));
    return many ? ult_item_held(w, owner) != NULL : ult_article_exists(w, owner, article_id);
}

Entity *ult_item_generate_have(World *w, Entity *owner, s32 article_id)
{
    if (ult_item_pull_blocked(w, owner, article_id)) return NULL;
    Entity *e = ult_article_generate(w, owner, article_id);
    if (!e) return NULL;
    UltExt *x = ult_ext(owner);
    x->held_item = entity_handle(w, e);
    x->holds_item = 1;
    return e;
}

// A picked-up Metal Blade thrown as an item (claim ult.rockman.blade-item-throw; sp_item_rockman_blade_pickup 511, _reach 481): it leaves from the script's offset at param_metalblade_other speed
// (2.3) along the throw's direction (forward for the tilt and the smash alike: the item flies straight), life param_metalblade_other life (40), motion "throw", and a weaker attack than the
// special's (the trace's hitbox: a sphere of 2, damage 3, angle 46, kbg 70, bkb 40, hitlag 1.0, the cutting element). The up / down / back throws are not recorded: along the stick, as the
// special's eight directions.
static void blade_item_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy)
{
    UltArticle *a = ult_art(e);
    const f32 lr = (f32)owner->posture.facing;
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    const u64 k = md ? md->kind : 0;
    f32 dx = lr, dy = 0.0F;
    if (k == H("item_light_throw_b") || k == H("item_light_throw_b4") || k == H("item_light_throw_air_b") || k == H("item_light_throw_air_b4")) dx = -lr;
    else if (k == H("item_light_throw_hi") || k == H("item_light_throw_hi4") || k == H("item_light_throw_air_hi") || k == H("item_light_throw_air_hi4")) dx = 0.0F, dy = 1.0F;
    else if (k == H("item_light_throw_lw") || k == H("item_light_throw_lw4") || k == H("item_light_throw_air_lw") || k == H("item_light_throw_air_lw4")) dx = 0.0F, dy = -1.0F;
    const f32 sp = ult_vl(w, e, "param_metalblade_other", "speed");
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);   // (the game's first record sweeps its box from the hand, sp_item_rockman_blade_reach 481: not modelled)
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    a->speed[0] = dx * sp;
    a->speed[1] = dy * sp;
    a->init_life = (s32)ult_vl(w, e, "param_metalblade_other", "life");
    a->life = a->init_life - 1;   // (listed 39 records: 481 .. 519 of sp_item_rockman_blade_reach; the special's throw takes the same one off)
    e->art.life = (f32)a->life;
    a->prev_status = a->status;
    a->status = ULT_WS_BLADE_FLY;
    a->status_frame = 0;
    a->motion = 0x54f934137ULL;   // throw
    a->frame = 0.0F;
    a->pkw[6] = 2;
    blade_fly_fx(w, e);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 3.0F, hb->angle = 46, hb->kbg = 70.0F, hb->bkb = 40.0F, hb->wkb = 0.0F, hb->radius = 2.0F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = 0;
    a->hb_attr[0] = 88148215354ULL;
    a->no_stale = 1;
    a->fresh = 1;
    a->born = w->tick;
    ult_ext(owner)->holds_item = 0;
}

// item.prc's item_throw_data row of the owner's motion (the throw's): the speed and angle the game puts in ITEM_FIGHTER_VAR_FLOAT_ITEM_THROW_SPEED / _ANGLE for the THROW_ITEM
// scripts (every fighter's game_itemlightthrow* passes them on; claim ult.item.throw-data). False when the motion is no throw of the table (the values are left as they were).
bool ult_item_throw_data(const World *w, const Entity *owner, f32 *speed, f32 *angle)
{
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    const UltChar *c = ult_char(w, owner);
    for (u32 i = 0; md && i < c->nitem_throw; i++)
        if (c->item_throw_motion[i] == md->kind) {
            *speed = c->item_throw_speed[i];
            *angle = c->item_throw_angle[i];
            return true;
        }
    return false;
}

// ref: ItemModule::throw_item (the game script's THROW_ITEM_OFFSET(ox, oy, angle, speed, power)): the item leaves from (ox forward, oy up) of the fighter's place at a throw angle
// and speed (claim ult.link.bomb-throw: the smash throw of the bomb is 11 degrees at 2.2801 x throw_item_speed_mul, read off sp_link_bomb; the other throws are not traced)
static bool item_throw(World *w, Entity *owner, f32 ox, f32 oy);
// The release's sound: se_item_item_throw, played by the item throw's status code on the release frame (the three Links' bombs, claim ult.link.bomb-throw-fx). The code is the
// common item throw's, so every held item's throw plays it, not only the bombs' (the player's peach note 3: no sound for any throw); claim ult.item.throw-se. The Z-drop
// (ult_item_drop) lets go without it. Presentation only (a cosmetic event).
bool ult_item_throw(World *w, Entity *owner, f32 ox, f32 oy)
{
    if (!ult_item_held(w, owner)) return false;
    const u64 sh = ult_h40("se_item_item_throw");
    u32 sev[USE_NARGS] = { (u32)sh, (u32)(sh >> 32), 0, 0, 0 };
    sim_emit(w, owner, ULT_EV_SE, sev, USE_NARGS);
    return item_throw(w, owner, ox, oy);
}

static bool item_throw(World *w, Entity *owner, f32 ox, f32 oy)
{
    Entity *e = ult_item_held(w, owner);
    if (!e) return false;
    UltArticle *a = ult_art(e);
    if (blade_kind(e->art.kind)) { blade_item_throw(w, owner, e, ox, oy); return true; }
    if (ci_kind(e->art.kind)) { ci_throw(w, owner, e, ox, oy); return true; }
    if (si_kind(e->art.kind)) { si_throw(w, owner, e, ox, oy); return true; }
    if (mk_kind(e->art.kind)) { mk_throw(w, owner, e, ox, oy); return true; }   // (Bowser Jr.'s Mechakoopa, ult_ft_koopajr_art_mechakoopa.inc)   // (the items left behind, ult_article_throwaway.inc)   // (K. Rool's crown, ult_ft_krool_art.inc)
    if (e->art.kind == ULT_WK_DIDDY_BANANA) {   // (the banana's throw: 12.8811 degrees at 2.64822 x throw_item_speed_mul for the forward smash throw, sp_diddy_banana_throw 627; the other throws are not recorded:
        // the same speed along the throw's direction; claim ult.diddy.banana-throw)
        const UltMotionDef *bmd = ult_motion_def(w, owner, ult_cext(owner)->motion);
        const u64 bk = bmd ? bmd->kind : 0;
        f32 bang = 12.881061F, bsn, bcs;
        if (bk == H("item_light_throw_b") || bk == H("item_light_throw_b4") || bk == H("item_light_throw_air_b") || bk == H("item_light_throw_air_b4")) bang = 180.0F - 12.881061F;
        else if (bk == H("item_light_throw_hi") || bk == H("item_light_throw_hi4") || bk == H("item_light_throw_air_hi") || bk == H("item_light_throw_air_hi4")) bang = 90.0F;
        else if (bk == H("item_light_throw_lw") || bk == H("item_light_throw_lw4") || bk == H("item_light_throw_air_lw") || bk == H("item_light_throw_air_lw4")) bang = 270.0F;
        ult_sincos(bang * (ULT_PI / 180.0F), &bsn, &bcs);
        const f32 bsp = 2.6482243F * ult_fp(w, owner, "throw_item_speed_mul"), blr = (f32)owner->posture.facing;
        bn_item_throw(w, owner, e, v3(owner->posture.pos.x + blr * ox, owner->posture.pos.y + oy, 0.0F), blr * bsp * bcs, bsp * bsn);
        return true;
    }
    // The throw's speed and angle are item.prc's item_throw_data row of the throw's motion (ult_item_throw_data: the up throws straight up, the down ones straight down, the
    // back ones along the facing the back throw turned to), scaled per axis by the item and by the thrower's throw_item_speed_mul. The scales are read off each item's traced
    // throws: Link's bomb 0.626401 both ways (his tilt 17 degrees at 1.62863, forward smash 11 at 2.2801, up smash 2.5679, down smash 2.89393 before throw_item_speed_mul, sp_link_bomb*,
    // sp_item_link_bomb_pickup: one scale for all four, to 1e-4); Toon Link's and Young Link's from their one traced forward smash throw (15.5192 degrees at 1.8171, 15.1081 at
    // 1.91862; claim ult.younglink.bomb-thrown). Before (the playtest 2026-12-30 daisy-fox notes 1 and 3) every throw that wasn't one of Link's four flew as the forward smash
    // throw, so the up and down throws in the air went forward. Claim ult.item.throw-data
    f32 lr = (f32)owner->posture.facing, sn, cs;
    bool tl = tbomb_kind(e->art.kind), yl = ylb_kind(e->art.kind);
    f32 kx = 0.626401F, ky = 0.626401F;
    if (tl || yl) {
        const f32 ang = yl ? 15.108115F : 15.519237F, base = yl ? 1.9186228F : 1.8171F;
        ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
        kx = base * cs / (3.64F * 0.98162718F);   // (the forward smash throw's row: 3.64 at 11 degrees, cos 11 / sin 11)
        ky = base * sn / (3.64F * 0.190809F);
    }
    f32 tsp = 3.64F, tang = 11.0F;
    (void)ult_item_throw_data(w, owner, &tsp, &tang);
    ult_sincos(tang * (ULT_PI / 180.0F), &sn, &cs);
    const f32 mul = ult_fp(w, owner, "throw_item_speed_mul");
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    e->posture.facing = owner->posture.facing;
    a->speed[0] = lr * tsp * cs * kx * mul;
    a->speed[1] = tsp * sn * ky * mul;
    if (sm_absf(a->speed[0]) < 1.0e-5F) a->speed[0] = 0.0F;   // (the straight throws: cos 90 is not 0 in f32)
    if (yl && ox == 0.0F && oy <= 0.0F) a->speed[0] = 0.0F, a->speed[1] = -2.3F, a->pkw[1] = 1;   // (the throw down, offset (0, 0) on the ground, (0, -2.3) in the air: it leaves straight down at 2.3, the 1 + 2.3 / 10 = 1.23 of its explosion on his own head, sp_younglink_bomb 626)
    if (p31_veg(e->art.kind)) ult_veg_launch(w, owner, e);   // (the Vegetable's speeds are its own, ult_ft_peach_art_veg.inc)
    // The release's own sound and effects (PB-E10-LINK, claim ult.link.bomb-throw-fx: the game's log of the three Links' bomb throws, sp_link_bomb 386, sp_link_bomb_up 390,
    // sp_link_bomb_hold 606; no script names them: the status code's): se_item_item_throw on every throw (ult_item_throw, for every item), and for a smash throw SYS_SMASH_FLASH on the hand (havel); the smoke on top by the throw (tilt SYS_H_SMOKE_A, forward smash SYS_H_SMOKE_B,
    // up smash SYS_V_SMOKE_B). Presentation only (cosmetic events).
    if (e->art.kind == ULT_WK_LINK_BOMB || tbomb_kind(e->art.kind) || ylb_kind(e->art.kind)) {
        const UltMotionDef *tmd = ult_motion_def(w, owner, ult_cext(owner)->motion);
        const bool tilt = tmd && tmd->kind == 0x128c67b93fULL;   // item_light_throw_f
        const bool up4 = tmd && tmd->kind == 0x1434afb6ddULL;    // item_light_throw_hi4
        ult_fxreq_emit(w, owner, UFX_REQ, UFX_F_FOLLOW, ult_h40(tilt ? "sys_h_smoke_a" : up4 ? "sys_v_smoke_b" : "sys_h_smoke_b"), ult_h40("top"), NULL, NULL, 1.0F);
        if (!tilt) ult_fxreq_emit(w, owner, UFX_REQ, UFX_F_FOLLOW, ult_h40("sys_smash_flash"), ult_h40("havel"), NULL, NULL, 1.0F);
    }
    a->frame = 0.0F;
    a->fresh = 1;
    a->pkw[3] = (s32)a->born;   // (the tick it was made: Young Link's bomb restarts its motion at the 66th record after it, thrown or held)
    a->born = w->tick;
    set_status(w, e, ULT_WS_BOMB_THROWN);
    ult_ext(owner)->holds_item = 0;
    return true;
}

// ref: sv_module_access::item(MA_MSC_CMD_ITEM_THROW_DROP_ITEM, ...) (sub_AIRChkDropItemImm of lua2cpp_common, the Z-drop): the held item is let go where it is, with no speed, and
// falls under its own gravity (item_zdrop_link 426: Link's bomb leaves the hand at (-14.48, 36.56) and falls 0.07 a tick more each record; claim ult.item.zdrop). Only the bombs
// are recorded; another held item is let go as its plain throw.
bool ult_item_drop(World *w, Entity *owner)
{
    Entity *e = ult_item_held(w, owner);
    if (!e) return false;
    // (Peach's and Daisy's Vegetable is let go the same way: pt_peach_item_z 431, state 5 at the hand's place, speeds 0, -0.085, -0.17 ..; it threw it forward before)
    if (!bomb_kind(e->art.kind) && !(p31_veg(e->art.kind))) return item_throw(w, owner, 0.0F, 0.0F);
    UltArticle *a = ult_art(e);
    if (p31_veg(e->art.kind)) a->pkw[6] = 0, a->pkf[1] = 0.0F, a->power_mul = 1.6674175F;   // (no spin; the tilt throw's power: the drop's own hit is not recorded)
    a->speed[0] = a->speed[1] = 0.0F;
    a->frame = 0.0F;
    a->fresh = 1;
    a->pkw[3] = (s32)a->born;
    a->born = w->tick;
    set_status(w, e, ULT_WS_BOMB_THROWN);
    ult_ext(owner)->holds_item = 0;
    return true;
}

// ArticleModule::shoot / shoot_exist
static bool prp_shoot(World *w, Entity *owner, s32 article_id);
void ult_article_shoot(World *w, Entity *owner, s32 article_id, bool delayed)
{
    if (prp_shoot(w, owner, article_id)) return;
    for (s32 i = 0; i < w->nentities; i++) {   // (Mr. Game & Watch's breath: WAIT -> FLY; Banjo's pad: START -> WAIT / FALL; ult_article_simple.inc)
        Entity *e = &w->entities[i];
        if (article_is(w, owner, e, article_id) && (e->art.kind == ULT_WK_GAMEWATCH_BREATH || e->art.kind == ULT_WK_BUDDY_PAD)) r6_shoot(w, owner, e);
    }
    for (s32 i = 0; i < w->nentities; i++) {   // (Diddy's banana in his hand goes back over his head: ult_ft_diddy_art_banana.inc)
        Entity *e = &w->entities[i];
        if (article_is(w, owner, e, article_id) && bn_kind(e->art.kind) && ult_art(e)->status == 2 && pk_holder(w, e) == owner) { bn_shoot(w, owner, e); return; }
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (article_is(w, owner, e, article_id) && miu_kind(e->art.kind)) { (void)miu_shoot(w, owner, e); continue; }   // (the Miis' held shuriken and Shot Put, ult_ft_mii_art.inc)
        if (article_is(w, owner, e, article_id) && lf_kind(e->art.kind)) { lf_shoot(w, e); continue; }   // (Mega Man's Leaf Shield flies off, wave 16c)
        if (article_is(w, owner, e, article_id) && t1_kind(e->art.kind)) { t1_shoot(w, owner, e); continue; }
        if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_GW_BOMB && !ult_cart(e)->ended && world_entity(w, e->art.spawner) == owner && article_id == 7) { gwb_shoot(w, owner, e); continue; }   // (Mr. Game & Watch's forward air bomb, ult_ft_gamewatch_art.inc)
        if (blade_kind(e->art.kind) && ult_art(e)->pkw[6]) continue;   // (a picked-up blade is an item in a hand, out of the ArticleModule)
        if (!article_is(w, owner, e, article_id) || !(held_kind(e->art.kind) || boom_kind(e->art.kind) || sbomb_kind(e->art.kind) || ball_kind(e->art.kind) || flash_kind(e->art.kind) || gordo_kind(e->art.kind) || gshu_kind(e->art.kind))) continue;
        UltArticle *a = ult_art(e);
        if (gshu_kind(e->art.kind)) {   // ArticleModule::shoot: SHOT from the place of the throw (a fit of sp_gekkouga_art 360: 13.786 forward and 5.191 up of him, z 0.582 against his facing), speed_min along the facing
            if (a->status == ULT_WS_SHUR_HOLD || a->status == ULT_WS_SHUR_START) {
                f32 slr = (f32)owner->posture.facing;
                e->posture.facing = owner->posture.facing;
                e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + slr * 13.7864F, owner->posture.pos.y + 5.1912F, owner->posture.pos.z + slr * 0.5821F);
                // the charge ratio (the fighter's FLOAT_SPECIAL_N_CHARGE_RATE, 0x4C) blends speed, life, scale and the script's two boxes between the tap (0) and the full charge (1): ult.gekkouga.shuriken-charge
                f32 ratio = 0.0F;
                (void)ult_wk_get_float(ult_cext(owner), 0x4Cu, &ratio);
                ratio = ratio < 0.0F ? 0.0F : ratio > 1.0F ? 1.0F : ratio;
                a->lerp = ratio;
                f32 smin = ult_vl(w, e, "param_shuriken", "speed_min"), smax = ult_vl(w, e, "param_shuriken", "speed_max");
                f32 lmin = ult_vl(w, e, "param_shuriken", "life_min"), lmax = ult_vl(w, e, "param_shuriken", "life_max");
                a->speed[0] = slr * (smin + (smax - smin) * ratio);
                a->speed[1] = 0.0F;
                a->init_life = a->life = (s32)(lmin + (lmax - lmin) * ratio);
                e->art.life = (f32)a->life;
                set_status(w, e, ULT_WS_SHUR_SHOT);
                a->fresh = 1;
                bool mok = false;
                u32 mst = ult_lua_cval("FIGHTER_GEKKOUGA_STATUS_KIND_SPECIAL_N_MAX_SHOT", &mok);
                if (mok && (u32)ult_cext(owner)->status == mst) {   // the full charge: MAX_SHOT, thrown from 14.2562 forward and 3.7736 up (one throw: sp_gekkouga_shuriken 620), at speed_max, life_max
                    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + slr * 14.2562F, owner->posture.pos.y + 3.7736F, owner->posture.pos.z + slr * 0.5821F);
                    a->speed[0] = slr * ult_vl(w, e, "param_shuriken", "speed_max");
                    a->init_life = a->life = (s32)ult_vl(w, e, "param_shuriken", "life_max");
                    e->art.life = (f32)a->life;
                    a->pkw[1] = 0;
                    a->pkw[2] = 0;
                    a->lerp = 1.0F;   // (the charge ratio: SET_LERP of the shot script takes the full-charge box)
                    set_status(w, e, ULT_WS_SHUR_MAX_SHOT);
                }
            }
            continue;
        }
        if (gordo_kind(e->art.kind)) {
            if (a->status == ULT_WS_GORDO_START) gordo_shoot(w, owner, e);
            continue;
        }
        if (flash_kind(e->art.kind)) {   // ArticleModule::shoot: the flash stops and waits to explode
            if (a->status == ULT_WS_FLASH_MOVE) set_status(w, e, ULT_WS_FLASH_TAME);
            continue;
        }
        if (ball_kind(e->art.kind)) {
            if (a->status == ULT_WS_BALL_START || a->status == ULT_WS_BALL_CHARGE) ball_shoot(w, owner, e);
            continue;
        }
        if (sbomb_kind(e->art.kind) ? a->status != ULT_WS_SB_HAVE : boom_kind(e->art.kind) ? a->status != ULT_WS_BOOM_HAVED : !hold_status(e->art.kind, a->status)) continue;
        if (delayed) a->shoot_next = 1;
        else do_shoot(w, owner, e);
    }
}

// The modelled articles of an owner by their FIGHTER_<KIND>_GENERATE_ARTICLE_* id.
static bool article_is(const World *w, const Entity *owner, const Entity *e, s32 article_id)
{
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->ended || world_entity((World *)w, e->art.spawner) != owner) return false;
    // Steve's objects are made in ult_pickel_obj.c and are not in the weapon table: their FIGHTER_PICKEL_GENERATE_ARTICLE_* ids by kind (ArticleModule::is_exist / remove_exist from the interpreted statuses)
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY) return article_id == ULT_PICKEL_ARTICLE_TROLLEY;
    if (e->art.kind == ULT_WK_PICKEL_FORGE) return article_id == ULT_PICKEL_ARTICLE_FORGE;
    if (e->art.kind == ULT_WK_PICKEL_MELT) return article_id == ULT_PICKEL_ARTICLE_MELT;
    if (e->art.kind == ULT_WK_PICKEL_FIRE) return article_id == ULT_PICKEL_ARTICLE_FIRE;
    if (e->art.kind == ULT_WK_PICKEL_STUFF) return article_id == ULT_PICKEL_ARTICLE_STUFF;
    const UltWeaponDef *d = weapon_def(e->art.kind);
    return d && d->article_id == article_id;
}

// FighterSpecializer_Reflet::get_active_thunder_num: the owner's bolts of Robin's thunder in flight of this magic kind (Thunder 0, Elthunder 1, Arcthunder 2; the status is the kind)
s32 ult_article_thunder_active(const World *w, const Entity *owner, s32 kind)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (article_is(w, owner, &w->entities[i], ULT_REFLET_ARTICLE_THUNDER) && tome_kind(w->entities[i].art.kind)) {
            s32 st = ult_cart(&w->entities[i])->status;
            if (kind == 3 ? st == ULT_WS_TOME_TRON0 || st == ULT_WS_TOME_TRON1 : st == kind) n++;   // (Thoron, magic kind 3, is the TRON statuses; status 3 is Arcthunder's spark)
        }
    return n;
}

void ult_article_tron_release(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (article_is(w, owner, e, ULT_REFLET_ARTICLE_THUNDER) && tome_kind(e->art.kind) && ult_cart(e)->status == ULT_WS_TOME_TRON0) set_status(w, e, ULT_WS_TOME_TRON1);
    }
}

// The weapons' own status code that sets UltArticle.visible each tick (Wario's bike, the hand-made rules) runs after this and keeps its say.
void ult_article_set_visibility(World *w, const Entity *owner, s32 article_id, bool on) { ult_article_set_visibility_th(w, owner, article_id, on, false); }

// delayed: during the entrance a prop shows the call a tick later (claim ult.props.follow-a)
// An entrance prop (ult_article_entry_defs.inc: a negative id, made by the match start) answers to its game id, FIGHTER_<OWNER>_GENERATE_ARTICLE_<NAME>, while
// its owner's entrance runs: the entrance's own scripts hide it and ask for it by that id (Donkey Kong's expression_entryl / _entryr hide the barrel at frame 45
// with IS_EXIST_ARTICLE + set_visibility_whole(DKBARREL, false); claim ult.entry.prop-game-id). Only the visibility and the exists check take it.
u32 ult_lua_cval(const char *name, bool *ok);
static bool entry_prop_is(const World *w, const Entity *owner, const Entity *e, s32 article_id)
{
    if (article_id < 0 || owner->kind != SM_KIND_FIGHTER || ult_cext(owner)->status != UST_ENTRY || !entp_kind(e->art.kind)) return false;
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->ended || world_entity((World *)w, e->art.spawner) != owner) return false;
    const UltWeaponDef *d = weapon_def(e->art.kind);
    const char *us = d && d->agent ? strchr(d->agent, '_') : NULL;
    if (!us) return false;
    char nm[96];
    u32 q = (u32)snprintf(nm, sizeof nm, "FIGHTER_");
    for (const char *c = d->agent; *c && q + 24 < sizeof nm; c++) {
        if (c == us) { q += (u32)snprintf(nm + q, sizeof nm - q, "_GENERATE_ARTICLE_"); continue; }
        nm[q++] = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
    }
    nm[q] = 0;
    bool ok = false;
    const u32 v = ult_lua_cval(nm, &ok);
    return ok && (s32)v == article_id;
}

void ult_article_set_visibility_th(World *w, const Entity *owner, s32 article_id, bool on, bool delayed)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!article_is(w, owner, e, article_id)) {
            if (!entry_prop_is(w, owner, e, article_id)) continue;
        }
        UltArticle *a = ult_art(e);
        if (delayed && prp_kind(e->art.kind) && a->born != w->tick) a->pkw[4] = on ? 2 : 1, a->pkw[5] = (s32)w->tick;
        else a->visible = on ? 1 : 0;
    }
}

// One of the single articles (t1_single) still in the ArticleModule: one its remove_exist ended this frame, or a spring the up special sent to REMOVE, has left it,
// so the generate that follows makes the next (Sonic's second Spring Jump with a spring out removes it and makes one under him: the player's sonic-fox note 2;
// claim ult.sonic.spring-replace)
static bool single_held(const World *w, const Entity *owner, s32 article_id)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (article_is(w, owner, &w->entities[i], article_id) && !ult_cart(&w->entities[i])->ended
            && !(w->entities[i].art.kind == ULT_WK_SONIC_GIMMICKJUMP && ult_cart(&w->entities[i])->status == 5)) return true;   // (a spring sent to REMOVE removes itself in that status's start)
    return false;
}

// Sonic's newest spring was made in the air (ult_article_tier1.inc: its squat ends in FALL); his SPECIAL_HI_JUMP off it rises at special_hi_jump_air_speed_y_mul of the speed
// (sp_sonic_w53d_spring_air 332: 7.79 = 8.2 x 0.95; claim ult.sonic.spring-fall)
bool ult_sonic_spring_air(const World *w, const Entity *owner)
{
    const Entity *o = owner_article((World *)w, owner, ULT_WK_SONIC_GIMMICKJUMP);
    return o && ult_cart(o)->pkw[1] != 0;
}

bool ult_article_exists(const World *w, const Entity *owner, s32 article_id)
{
    for (s32 i = 0; i < w->nentities; i++) {
        if (!article_is(w, owner, &w->entities[i], article_id)) {
            if (entry_prop_is(w, owner, &w->entities[i], article_id)) return true;
            continue;
        }
        if (flash_kind(w->entities[i].art.kind) && ult_cart(&w->entities[i])->status != ULT_WS_FLASH_MOVE) continue;   // (a flash that was let go has left the fighter's ArticleModule: Ness's hold ends: ult.flash.shot)
        if (w->entities[i].art.kind == ULT_WK_MARIO_PUMP) continue;   // (the pump is a prop: the interpreted FLUDD counts its own charge and does not ask it, ult.mario.fludd-charge)
        if (w->entities[i].art.kind == ULT_WK_ZELDA_DEIN && ult_cart(&w->entities[i])->status == 1 && ult_cart(&w->entities[i])->status_frame >= 1) continue;   // (a fire in TAME is gone from her ArticleModule: her held side special ends the record after it started, sp_zelda_dein_hold 401 / 402; claim ult.zelda.dein-tame-exist)
        if (lthun_kind(w->entities[i].art.kind) && ult_cart(&w->entities[i])->status == 1) continue;   // (a vanishing PK Thunder is gone from the ArticleModule: Ness's hold ends ten records after it touched the floor, sp_ness_thunder_self 409 / 419; ult.thunder.vanish)
        return true;
    }
    return false;
}

// The PK Thunder head the fighter is linked to (FIGHTER_LUCAS_LINK_NO_PK_THUNDER / FIGHTER_NESS_LINK_NO_PK_THUNDER, 0xC): the owner's head while it flies (MOVE); a vanishing head
// has left the link as it left the ArticleModule (ult_article_exists). The SPECIAL_HI_HOLD loop's self-hit test reads its place (claim ult.lucas.thunder2-link)
Entity *ult_article_pkthunder_link(const World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &((World *)w)->entities[i];
        if (!lthun_kind(e->art.kind) || !article_is(w, owner, e, ULT_LUCAS_ARTICLE_PK_THUNDER) || ult_cart(e)->status != 0) continue;
        return e;
    }
    return NULL;
}

s32 ult_article_count(const World *w, const Entity *owner, s32 article_id)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (article_is(w, owner, &w->entities[i], article_id)) n++;
    return n;
}

// FIGHTER_LINK_INSTANCE_WORK_ID_FLAG_BOOMERANG goes with the boomerang the moment it is taken away
static void boom_flag_clear(World *w, const Entity *e)
{
    if (!boom_kind(e->art.kind) && !sbomb_kind(e->art.kind)) return;
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    if (sbomb_kind(e->art.kind)) ult_iflag_set(ult_ext(own), 0xE1, true);   // FIGHTER_INKLING_INSTANCE_WORK_ID_FLAG_CAN_SPECIAL_LW_BOMB: the next bomb may be made once this is gone
    else ult_iflag_set(ult_ext(own), 0xE0, false);
}

void ult_article_remove(World *w, const Entity *owner, s32 article_id)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, article_id)) continue;
        // a shot weapon has left the fighter's ArticleModule (a stuck arrow outlives the bow's remove_exist, sp_toonlink_arrow)
        if (held_kind(x->art.kind) && !hold_status(x->art.kind, ult_art(x)->status)) continue;
        if (blade_kind(x->art.kind) && ult_art(x)->pkw[6]) continue;   // (a picked-up blade is out of it too)
        if (gshu_kind(x->art.kind) && ult_art(x)->status >= ULT_WS_SHUR_MAX_SHOT) continue;   // (the thrown full-charge shuriken has left it too: Greninja's MAX_SHOT ends at 656 while its vanish runs to 658, sp_gekkouga_shuriken)
        if (yeg_kind(x->art.kind) && ult_art(x)->status != 2) continue;   // (Yoshi's thrown egg and the stars are out of the ArticleModule: only the carried egg, HAVE 2, is removed with the move; ult_ft_yoshi_art.inc)
        if (hw_released(x)) continue;   // (the thrown Holy Water is an item out of the ArticleModule, ult_ft_simon_art.inc)
        if (t3_released(x)) continue;   // (the thrown axe / cross has left the ArticleModule too: the special's end removes the one still in the hand; sp_richter_away 543)
        if (flash_kind(x->art.kind) && ult_art(x)->status != ULT_WS_FLASH_MOVE) continue;
        if (vfp_kind(x->art.kind) && ult_art(x)->pkw[0] != 0) continue;   // (Villager's thrown flowerpot and dropped bowling ball have left it too: the smash's end, fx sweep murabito fsmash 1122)
        if (ball_kind(x->art.kind) && ult_art(x)->status >= ULT_WS_BALL_SHOOT) continue;   // (the shot Shadow Ball / Aura Sphere has left it too: SPECIAL_N_SHOOT's remove_exist at its end took Mewtwo's full ball 18 records into its 80-frame flight, gone before it reached Fox; sp_mewtwo_shadowball_far 511 .. 529, claim ult.ball.shot-released)
        if (tdu_kind(x->art.kind)) continue;   // (Pikachu's Quick Attack dummy outlives the start's remove_exist: it rides the caster for its 14 records, sp_pikachu_ground 775 .. 788)
        ult_art(x)->ended = 1;
        if (bunshin_kind(x->art.kind)) ew_clone_gone(w, x);
        boom_flag_clear(w, x);
        tm_up_gone(w, x);   // (Min Min's up special: the fists go with their rope, ult_ft_tantan_art_special_hi.inc)
    }
}

Entity *ult_article_shot(World *w, Entity *owner, const UltShot *d)
{
    u32 fl = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_STAGE_END | (d->pierce ? SM_ARTF_PIERCE : 0);
    Entity *e = article_spawn(w, entity_game(w, owner), owner, ULT_WK_TMPL_SHOT, 0, fl);
    if (!e) return NULL;
    e->art.id = next_item_id(w);
    e->fighter.chr = owner->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * d->ox, owner->posture.pos.y + d->oy, 0.0F);
    a->pending = 1;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    a->speed[0] = lr * d->vx;
    a->speed[1] = d->vy;
    a->grav = d->grav;
    a->init_life = a->life = d->life;
    e->art.life = (f32)a->life;
    a->motion = H("fly");
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->shape = SM_SHAPE_SPHERE;
    hb->damage = d->dmg;
    hb->angle = (s16)d->angle;
    hb->kbg = d->kbg;
    hb->bkb = d->bkb;
    hb->radius = d->size;
    hb->hitlag_mul = hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_REFLECTABLE;
    hb->move = (s32)(u32)ult_cext(owner)->motion;
    a->hb_attr[0] = H("collision_attr_normal");
    return e;
}

// The bullet's start (claim ult.fox.bullet-spawn): the blaster gun (the fox_blaster weapon) sits on the
// HaveR joint; the bullet leaves the gun param_special_n's shoot offset (blaster_shoot_x forward along
// the joint's z, blaster_shoot_y along its y; the air's in the air) in the joint's space, its scale
// included, at depth 0. The probe: the gun one record late on HaveR to 1e-5, the bullet |(6, 1.2)| x 1.08
// from it, turned by the hand's tilt. Taken as the bullet joins, after the fighter's move that frame (the
// probe: an air shot sits a frame's fall lower than the joint before it).
static void shot_place(World *w, Entity *e)
{
    // the shot appears on the HandL joint, exactly (sp_mario_neutral and sp_mariod_neutral: (27.607101, 6.924159) with Mario at x = 36 facing
    // left; the HaveR joint, where this used to put it, is 7.8 behind; claim ult.article.bounce-shot)
    Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    const UltChar *oc = ult_char(w, owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    Vec3 p = v3(owner->posture.pos.x + (f32)owner->posture.facing * 6.0F, owner->posture.pos.y + 8.0F, 0.0F);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
        if (oc->bone_hash[b] != H("handl")) continue;
        p = v3(m[b].m[3][0], m[b].m[3][1], 0.0F);
        break;
    }
    e->posture.pos = e->posture.pos_prev = p;
}

// The needle's start (claim ult.sheik.needle-spawn): the owner's "throw" joint (fixed through the throw: sp_sheik_needle's four needles stand at one x, 27.211 = the
// joint's), param_special_n needle_offset_x_g / _y_g along its facing and up, and a vertical spread of a quarter unit times -3 .. 3 (the game's random stream; the
// match's gameplay RNG stands in, divergence ult.sheik.needle-spread). In the air: the owner's place plus needle_offset_x_a / _y_a (unverified).
static void needle_place(World *w, Entity *e)
{
    Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    UltArticle *a = ult_art(e);
    const UltChar *oc = ult_char(w, owner);
    f32 lr = (f32)owner->posture.facing;
    f32 ox = ult_vl(w, owner, "param_special_n", a->air ? "needle_offset_x_a" : "needle_offset_x_g");
    f32 oy = ult_vl(w, owner, "param_special_n", a->air ? "needle_offset_y_a" : "needle_offset_y_g");
    Vec3 p = v3(owner->posture.pos.x + lr * ox - (a->air ? a->speed[0] : 0.0F), owner->posture.pos.y + oy, 0.0F);   // (in the air the first record stands one step behind the offset: x 34.192 for 26.0 and -8.192, sp_sheik_needle_air 541; claim ult.sheik.needle-air)
    if (!a->air) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = ult_pose_world(w, owner, m);
        for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
            if (oc->bone_hash[b] != H("throw")) continue;
            p = v3(m[b].m[3][0] + lr * ox, m[b].m[3][1] + oy, 0.0F);
            break;
        }
    }
    f32 fed = 0.0F;
    if (oracle(w, owner, "item.spawn_y", &fed, sizeof fed)) p.y = fed;   // (a harness replays the traced height: the game's draw is not reproducible)
    else p.y += 0.25F * ((f32)rng_gameplay(w, entity_index(w, owner), "ult.sheik.needle-y", 7) - 3.0F);
    e->posture.pos = e->posture.pos_prev = p;
}

// The ink's start (claim ult.inkling.ink-bullet): along the owner's facing, the muzzle alternates between 11.460468 and 9.408834 from the owner's place bullet by bullet (the gun
// model's animation; read off sp_inkling_ink to 1e-6), at a height the game draws at random (a harness replays the traced one: oracle item.spawn_y; the draw stands in as 6.0 .. 8.2
// over the owner, divergence ult.inkling.ink-spread).
static void ink_place(World *w, Entity *e)
{
    Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    f32 ox = (a->pkw[0] & 1) ? 9.408834F : 11.460468F;
    {   // (the place includes the frame's flight: a bullet weakened by the low tank (a->lerp < 1) has flown less of default_speed, along the aim: sp_inkling_ink_empty, 11.3359 for the 78th shot)
        f32 df = ult_vl(w, e, "param_inkbullet", "default_speed"), ls = ult_vl(w, e, "param_inkbullet", "last_speed"), sp = ls + (df - ls) * a->lerp;
        if (sp > 0.0F) ox -= (1.0F - a->lerp) * (df - ls) * sm_absf(a->speed[0]) / sp;
    }
    Vec3 p = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + 7.56F, 0.0F);
    f32 fed = 0.0F;
    if (oracle(w, owner, "item.spawn_y", &fed, sizeof fed)) p.y = fed;
    else p.y = owner->posture.pos.y + 6.0F + 0.1F * (f32)rng_gameplay(w, entity_index(w, owner), "ult.inkling.ink-y", 23);
    e->posture.pos = e->posture.pos_prev = p;
}

static void bullet_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    f32 sx = ult_vl(w, owner, "param_special_n", a->air ? "blaster_air_shoot_x" : "blaster_shoot_x");
    f32 sy = ult_vl(w, owner, "param_special_n", a->air ? "blaster_air_shoot_y" : "blaster_shoot_y");
    const UltChar *oc = ult_char(w, owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    Vec3 p = v3(owner->posture.pos.x + (f32)owner->posture.facing * sx, owner->posture.pos.y + sy, 0.0F);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
        if (oc->bone_hash[b] != H("haver")) continue;
        p = v3(m[b].m[3][0] + m[b].m[1][0] * sy + m[b].m[2][0] * sx, m[b].m[3][1] + m[b].m[1][1] * sy + m[b].m[2][1] * sx, 0.0F);
        if (a->pkw[3]) {   // Fox's down throw: the bullet flies from the hand through the muzzle, at the shoot speed (sp_fox_nrm_grab_d 597 / 600 / 603 to 1e-6; claim ult.w48f.fox-dthrow-gun)
            f32 dx = p.x - m[b].m[3][0], dy = p.y - m[b].m[3][1], dl = sm_sqrtf(dx * dx + dy * dy), sp = ult_vl(w, owner, "param_special_n", "blaster_shoot_speed");
            if (dl > 0.0F) {
                a->speed[0] = dx / dl * sp;
                a->speed[1] = dy / dl * sp;
                e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
            }
        }
        break;
    }
    e->posture.pos = e->posture.pos_prev = p;
}

// The held bomb's place (claim ult.link.bomb-hold): at the owner's HaveL joint with the item's own offset (0.962 along the joint's x, 1.18 along its z: the first dozen records of
// sp_link_bomb to 1e-3, and the depth equal to the joint's all through); the item's pull-out animation then moves it off that offset, which is not imported (the place is not compared)
static Entity *pk_holder(World *w, const Entity *it);
// A held item's place: its holder's hand (the bomb on Link's left hand, havel; a picked-up item on the holder's, claim ult.item.pickup-hold)
static void pk_hold_place(World *w, Entity *e, Entity *owner)
{
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    if (blade_kind(e->art.kind)) {
        Vec3 hj = owner->posture.pos;
        if (!ult_joint_world(w, owner, H("haver"), &hj)) (void)ult_joint_world(w, owner, H("havel"), &hj);
        e->posture.pos = hj;
        return;
    }
    const UltChar *oc = ult_char(w, owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, owner, m);
    // (Toon Link's and Young Link's bombs are in the right hand, HaveR, the one without the sword: sp_toonlink_bomb 340 .. 380 of the game, its place in front of
    // him, 33.2 against his 36 at 350; on HaveL it stood 4.3 behind him and the fuse's spark with it. PB-U-MODELS-A, claim ult.toonlink.bomb-hand)
    if (e->art.kind == ULT_WK_KOOPAJR_MECHAKOOPA) {   // (Bowser Jr.'s Mechakoopa: in the right hand, ult_ft_koopajr_art_mechakoopa.inc)
        Vec3 p = owner->posture.pos;
        if (ult_joint_world(w, owner, H("haver"), &p)) e->posture.pos = p;
        return;
    }
    const u64 hj = e->art.kind != ULT_WK_TOONLINK_BOMB && e->art.kind != ULT_WK_YOUNGLINK_BOMB ? H("havel") : H("haver");
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
        if (oc->bone_hash[b] != hj) continue;
        const f32 ox = 0.9623F, oz = 1.1801F;
        e->posture.pos = v3(m[b].m[3][0] + ox * m[b].m[0][0] + oz * m[b].m[2][0], m[b].m[3][1] + ox * m[b].m[0][1] + oz * m[b].m[2][1], m[b].m[3][2] + ox * m[b].m[0][2] + oz * m[b].m[2][2]);
        return;
    }
}

static void bomb_hold_place(World *w, Entity *e)
{
    Entity *h = pk_holder(w, e);
    pk_hold_place(w, e, h ? h : world_entity(w, e->art.spawner));
}

// --- statuses ----------------------------------------------------------------------------------------------

// A weapon's motion by its game script's hash40 (Steve's agents' scripts are unlabelled in the extract).
void ult_article_motion(World *w, Entity *e, const char *agent, u64 script)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    a->motion = script;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    u64 ag = ult_h40(agent);
    ScriptId s = 0;
    for (u32 i = 0; i < c->nascripts && !s; i++)
        if (c->ascripts[i].agent == ag && c->ascripts[i].name == script) s = c->ascripts[i].script;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);   // (a frame behind the fighters' clock, see ult_article_act)
    }
}

static void change_motion(World *w, Entity *e, const char *kind)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    a->motion = H(kind);
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    char name[64];
    snprintf(name, sizeof name, "game_%s", kind);
    ScriptId s = d ? ult_article_script(c, d->agent, name) : 0;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);   // (a frame behind the fighters' clock, see ult_article_act)
    }
}

static void set_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    a->prev_status = a->status;
    a->status = status;
    a->status_frame = 0;
    if (boom_kind(e->art.kind)) {
        if (status == ULT_WS_BOOM_HAVED) {
            hitbox_clear_all(&e->hit);
            change_motion(w, e, "haved");   // (the speed shown stays, the caught boomerang's vel is its last; so does its facing, the first HAVED's is made in generate)
        } else if (status == ULT_WS_BOOM_FLY) {
            change_motion(w, e, "fly");
        } else {   // TURN: the heading reverses, no accel (the speed stays), FOLLOW_FRAME frames of steering, TURN_DIST from 0 (TURN init, +0x236e0)
            a->pkf[0] = a->pkf[0] > 0.0F ? a->pkf[0] - 180.0F : a->pkf[0] + 180.0F;
            a->pkw[1] = (s32)ult_vl(w, e, "param_boomerang", "follow_frame");
            a->pkf[1] = 0.0F;
            change_motion(w, e, "turn");
        }
    } else if (bomb_kind(e->art.kind)) {
        a->pkw[0] = 0;
        // the explosion of a thrown Young Link bomb hits 1 + speed / 10 harder, the speed it had in flight (claim ult.younglink.bomb-thrown: 1.2035194 at (1.7782, 0.9899), sp_younglink_bomb 428; Toon Link's 1.46325
        // does not follow that rule at the speed the sim gives its fall and stays a constant)
        f32 spd = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
        bool flown = a->prev_status == ULT_WS_BOMB_THROWN && spd > 0.0F;
        if (status == ULT_WS_BOMB_EXPLODE && ylb_kind(e->art.kind)) {
            ylb_explode_init(w, e);
            if (flown) a->power_mul = 1.0F + spd / 10.0F;
        } else if (status == ULT_WS_BOMB_EXPLODE) {
            // ref: Toon Link's bomb at the floor (the trace sp_toonlink_bomb): the explosion is one record of a sphere of 12 (damage 4.2, angle 75, kbg 80, bkb 40, fire), the item gone the next;
            // the hit dealt 7.3748 = 4.2 x 1.2 x 1.46325 (the factor is unexplained, perhaps the throw's power; claim ult.toonlink.bomb-explosion)
            a->motion = 0x444e33ba2ULL;
            a->frame = 0.0F;
            a->speed[0] = a->speed[1] = 0.0F;
            // a new attack: the thrown bomb's hitbox (still on, group 0) would keep its records, so a fighter the throw hit was out of the blast's reach
            // (sp_link_bomb_hit_blast 448: the game's blast hits the Fox the throw hit at 417; the 2026-12-30 playtest; claim ult.link.bomb-blast-records)
            hitbox_clear_all(&e->hit);
            hitbox_activate(&e->hit, 0, 0);
            Hitbox *hb = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 4.2F, hb->angle = 75, hb->kbg = 80.0F, hb->bkb = 40.0F, hb->wkb = 0.0F, hb->radius = 12.0F;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
            hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
            hb->move = -1;
            hb->instance = 0;
            a->hb_attr[0] = H("collision_attr_fire");
            a->no_stale = 1;
            a->power_mul = a->prev_status == ULT_WS_BOMB_HOLD ? 1.0F : 1.4632535F;   // (held until it goes off: 5.04 = 4.2 x 1.2 on its owner, sp_toonlink_art 936; claim ult.toonlink.bomb-hold)
            if (!tbomb_kind(e->art.kind) && a->pkw[4]) {   // Link's own bomb set off by the Remote Bomb (claim ult.link.bomb-blast; sp_link_bomb_hold 772): a sphere of 14, damage 7, angle 52, kbg 115, bkb 60, power 1.0
                hb->damage = 7.0F, hb->angle = 52, hb->kbg = 115.0F, hb->bkb = 60.0F, hb->radius = 14.0F;
                hb->hitlag_mul = 0.8F;
                hb->flags |= ULT_HBF_LR_POS;   // (Link under the bomb is sent away from it whichever way he faces: sp_link_bomb_up 532)
                a->hb_attr[0] = 92925133491ULL;
                a->power_mul = 1.0F;
            }
        } else if (status == ULT_WS_BOMB_THROWN && (tbomb_kind(e->art.kind) || ylb_kind(e->art.kind))) {
            a->motion = 0x54f934137ULL;   // (the flight has no attack)
            e->situation = SM_AIR;
        } else if (status == ULT_WS_BOMB_THROWN) {
            // the thrown bomb's attack (the trace's hitbox: a sphere of size 2 on the item's node, 1.0 damage, angle 361, kbg 100, bkb 10, hitlag 0.6, normal element; the item's script
            // is not in the extraction, so the values are the trace's)
            a->motion = 0x54f934137ULL;
            hitbox_activate(&e->hit, 0, 0);
            Hitbox *hb = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 1.0F, hb->angle = 361, hb->kbg = 100.0F, hb->bkb = 10.0F, hb->wkb = 0.0F, hb->radius = 2.0F;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 0.6F, hb->sdi_mul = 1.0F;
            hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
            hb->move = -1;
            hb->instance = 0;
            a->hb_attr[0] = H("collision_attr_normal");
            // its power starts at 1.0 and loses a tenth at each bounce off the floor (claim ult.link.bomb-damage); no freshness bonus
            a->no_stale = 1;
            a->power_mul = 1.0F;
            e->situation = SM_AIR;
        } else if (status == ULT_WS_BOMB_LAND) {
            hitbox_clear_all(&e->hit);
            a->speed[0] = 0.0F;
            a->speed[1] = -0.07F;
            e->situation = SM_GROUND;
        }
    } else if (shot_kind(e->art.kind)) {
        // ref: lua2cpp_mario +0xBA10 (REGULAR pre: SITUATION_KIND_AIR, WEAPON_KINETIC_TYPE_NORMAL) and +0xB5B0 (main: the "regular" motion, then the loop);
        // lua2cpp_mariod drcapsule HAVED main (+0x8300): the "haved" motion (no game script: no hitbox)
        change_motion(w, e, e->art.kind == ULT_WK_MARIOD_DRCAPSULE && status == ULT_WS_CAP_HAVED ? "haved" : "regular");
    } else if (hmissile_kind(e->art.kind)) {
        if (status == ULT_WS_HMISSILE_HOMING) change_motion(w, e, "homing");
        else {   // H_BURST: no hitbox, no speed, its motion h_burst (the trace: 0x763f13073), gone the next record
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->motion = 0x763f13073ULL;
            a->frame = 0.0F;
        }
    } else if (smissile_kind(e->art.kind)) {
        change_motion(w, e, status == ULT_WS_MISSILE_READY ? "ready" : "straight");
    } else if (sbomb_kind(e->art.kind)) {
        // ref: lua2cpp_inkling inkling_splashbomb HAVE main (+0x3e830: "start", asleep), THROWN main (+0x3ef70) and EXPLODE main (+0x3f1d0: "explode"); claim ult.inkling.splatbomb
        const char *pm = "param_splashbomb";
        if (status == ULT_WS_SB_HAVE) {
            hitbox_clear_all(&e->hit);
            change_motion(w, e, "start");
        } else if (status == ULT_WS_SB_THROWN) {
            f32 t2 = a->pkf[0], deg = ult_vl(w, e, pm, "min_charge_angle") - (ult_vl(w, e, pm, "min_charge_angle") - ult_vl(w, e, pm, "max_charge_angle")) * t2, sn, cs;
            ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
            f32 is = ult_vl(w, e, pm, "init_speed"), lr = (f32)e->posture.facing;
            a->speed[0] = is * cs * lr * ((ult_vl(w, e, pm, "max_speed_x_mul") - ult_vl(w, e, pm, "min_speed_x_mul")) * t2 + ult_vl(w, e, pm, "min_speed_x_mul"));
            a->speed[1] = is * sn * ((ult_vl(w, e, pm, "max_speed_y_mul") - ult_vl(w, e, pm, "min_speed_y_mul")) * t2 + ult_vl(w, e, pm, "min_speed_y_mul"));
            a->pkw[0] = 0;   // BOUND_NUM
            a->pkw[1] = 0;   // flags: 1 EXPLODE, 2 LANDING
            a->init_life = a->life = (s32)ult_vl(w, e, pm, a->pkw[2] ? "down_life" : "up_life");
            e->art.life = (f32)a->life;
            a->pkf[1] = ult_vl(w, e, pm, "min_attack") + (ult_vl(w, e, pm, "max_attack") - ult_vl(w, e, pm, "min_attack")) * t2;   // FLOAT_ATTACK
            // (the blast takes the owner's queue as it is at the throw: the damage-0 box's touch on the way would stale it, 16.38 for the game's 18.9 in sp_inkling_r6_bombhold 383)
            a->stale_fix = 0.0F;
            a->stale_fix = ult_stale_mul(w, e, (s32)(u32)H("special_lw"), a->use);
            a->rate = (ult_vl(w, e, pm, "max_motion_speed_mul") - ult_vl(w, e, pm, "min_motion_speed_mul")) * t2 + ult_vl(w, e, pm, "min_motion_speed_mul");
            hitbox_clear_all(&e->hit);
            change_motion(w, e, "loop");
            a->frame = 0.0F;
        } else {   // EXPLODE: the energy keeps its last speed, no more accel
            a->pkf[3] = a->speed[0], a->pkf[4] = a->speed[1];
            a->rate = 1.0F;
            hitbox_clear_all(&e->hit);
            change_motion(w, e, "explode");
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = a->pkf[1];
        }
    } else if (blade_kind(e->art.kind)) {
        a->frame = 0.0F;   // (its motions are the item's; the trace's frame counts from the throw)
    } else if (held_kind(e->art.kind)) {
        if (status == ULT_WS_ARROW_FLY) change_motion(w, e, cshot_kind(e->art.kind) ? "shoot" : "fly");
        else if (status == ULT_WS_ARROW_HIT_STICK) {   // Link's arrow in the fighter it hit (claim ult.link.arrow-hit-stick): stick_fighter_life frames, no attack, its own motion
            hitbox_clear_all(&e->hit);
            a->init_life = a->life = (s32)ult_vl(w, e, "param_bowarrow", a->stick_head ? "stick_fighter_life_head" : "stick_fighter_life");
            e->art.life = (f32)a->life;
            a->speed[0] = a->speed[1] = 0.0F;
            a->motion = 0x9a2701f57ULL;
            a->frame = 0.0F;
        } else if (status == ULT_WS_ARROW_STAY) {   // Link's arrow stuck: life stay_life, its own motion (read off the trace), the attack goes a record later
            a->init_life = a->life = (s32)ult_vl(w, e, "param_bowarrow", "stay_life");
            e->art.life = (f32)a->life;
            a->motion = 0x54fbb2ad2ULL;
            a->frame = 0.0F;
        }
    } else if (needle_kind(e->art.kind)) {
        // ref: lua2cpp_sheik WEAPON_SHEIK_NEEDLE: MOVE +0x22F20 ("move"), JUMP +0x242C0 ("jump", life = param_needle stay_life), STAY +0x23BC0 ("stay", attached to the
        // stage, life = stay_life); the hop's and the stay's pre set WEAPON_KINETIC_TYPE_NORMAL / RESET
        const UltWeaponDef *d = weapon_def(e->art.kind);
        if (status == ULT_WS_NEEDLE_MOVE) {
            change_motion(w, e, "move");
        } else {
            hitbox_clear_all(&e->hit);
            a->init_life = a->life = (s32)ult_vl(w, e, d->params, "stay_life");
            e->art.life = (f32)a->life;
            if (status == ULT_WS_NEEDLE_JUMP) {
                change_motion(w, e, "jump");
            } else {
                a->speed[0] = a->speed[1] = 0.0F;
                change_motion(w, e, "stay");
            }
        }
    } else if (t1_kind(e->art.kind)) {
        t1_status(w, e, status);
    } else if (xart_kind(e->art.kind)) {
        xart_status(w, e, status);
    } else if (illusion_kind(e->art.kind)) {
        const UltChar *c = ult_char(w, e);
        const char *mot = status == ULT_WS_ILL_STOP ? "stop" : status == ULT_WS_ILL_AIR ? "move_air" : "move_ground";
        const char *scr = status == ULT_WS_ILL_STOP ? "game_stop" : status == ULT_WS_ILL_AIR ? "game_moveair" : "game_moveground";
        a->motion = H(mot);
        a->frame = 0.0F;
        memset(&e->scripts[0], 0, sizeof e->scripts[0]);
        ScriptId s = ult_article_script(c, e->art.kind == ULT_WK_FALCO_ILLUSION ? "falco_illusion" : "fox_illusion", scr);
        if (s) {
            script_start(&e->scripts[0], s, a->rate, 0.0F, false);
            script_step(w, e, &e->scripts[0], a->rate, -a->rate);
        }
    } else if (jolt_kind(e->art.kind)) {
        change_motion(w, e, "regular");
    } else if (gordo_kind(e->art.kind)) {
        gordo_status(w, e, status);
    } else if (tome_kind(e->art.kind)) {
        tome_status(w, e, status);
    } else if (flash_kind(e->art.kind)) {
        flash_status(w, e, status);
    } else if (ball_kind(e->art.kind)) {
        ball_status(w, e, status);
    } else if (ink_kind(e->art.kind)) {
        change_motion(w, e, "fly");
    } else if (bullet_kind(e->art.kind)) {
        if (status == ULT_WS_BULLET_FLY && a->pkw[3]) {   // the throw's bullet plays its own motion and script (0xc1a29cbaf; the game's three variants of the script differ in their sound only; the traced element is this one's, a fresh hit's 1.05 every time, never staled: 2.52 each time)
            ult_article_motion(w, e, "fox_blaster_bullet", 0x0f92a7b0b3ULL);
            a->motion = 0xc1a29cbafULL;
        } else if (status == ULT_WS_BULLET_FLY) {
            change_motion(w, e, "fly");
        } else if (status == ULT_WS_BULLET_STAY) {
            // ref: lua2cpp_fox +0xE00 (STAY main): hidden, the "stay" motion, attacks cleared;
            // +0x19E0 (STAY pre): WEAPON_KINETIC_TYPE_RESET (it stops)
            a->visible = 0;
            a->speed[0] = a->speed[1] = 0.0F;
            hitbox_clear_all(&e->hit);
            change_motion(w, e, "stay");
        }
    }
}

static void gordo_release(World *w, Entity *e);

static void remove_weapon(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_DEDEDE_GORDO && !ult_art(e)->ended) gordo_release(w, e);
    // (a hit this frame still names the weapon in the log: the late phase removes it)
    ult_art(e)->ended = 1;
    if (bunshin_kind(e->art.kind)) ew_clone_gone(w, e);
    if (hyd_kind(e->art.kind) && ult_art(e)->status != 3) hydrant_unstand(w, e);   // (the life's end leaves the floor to the piece rules: ult_article_piece_step)
    boom_flag_clear(w, e);
}

// --- the charged balls (Mewtwo's Shadow Ball, Lucario's Aura Sphere; claims ult.ball.*) --------------------------------------------------------------------------------------------
// ref: lua2cpp_mewtwo mewtwo_shadowball / lua2cpp_lucario lucario_auraball: START (motion "start"), CHARGE (exec counts WEAPON_..._INT_CHARGE_FRAME to the fighter's max_charge_frame, then the
// motion "charge" gives way to "charge_max"), SHOOT (init: flicker counter = cnt, angle = pi / 2, speed = spd, accel = 0, scale = (0.5 + r / 2) x 0.7 x (flicker_scale_min + (max - min) r) for the
// charge ratio r; exec: every cnt frames the angle takes a random step of pi / 4 x (2 u - 1) and the speed turns round (accel = -speed / (cnt / 2)), the flicker offset adds cos / sin x speed x
// scale, and the place is the kinetic path (min_speed + (max_speed - min_speed) r along the facing) plus the flicker offset), the life counting down from the second frame.
// The flicker state runs one update ahead (UltArticle.bl_next, so the oracle reads the record it is for) and is shown from bl.
#define BL_CF(a) ((a)->pkw[0])      // CHARGE_FRAME
#define BL_MAXCF(a) ((a)->pkw[1])   // PARAM_MAX_CHARGE_FRAME (the fighter's param_special_n max_charge_frame)
#define BL_SCL(a) ((a)->pkf[3])     // FLICKER_SCALE
#define BL_KIN(a) ((a)->grav)       // the kinetic speed along the facing (signed)

static f32 ball_rate(const UltArticle *a)
{
    f32 r = BL_MAXCF(a) > 0 ? (f32)BL_CF(a) / (f32)BL_MAXCF(a) : 0.0F;
    return r > 1.0F ? 1.0F : r;
}

// A ball's motion and its game script (the script of "charge_max" is game_chargemax).
static void ball_motion(World *w, Entity *e, const char *kind, const char *script)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    a->motion = H(kind);
    a->frame = 0.0F;
    hitbox_clear_all(&e->hit);
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = d ? ult_article_script(c, d->agent, script) : 0;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

// Lucario's aura power (claim ult.ball.aurapower): the weapon's power multiplier is the owner's aura x param_auraball attack_mul. The aura rises from min_aurapower at min_damage to 1 at
// basis_damage and on to max_aurapower at max_damage (read at 0% only: 0.66 x 0.69). The stock term (claim ult.lucario.aura-stock): x a lerp from 1 by the fighter information's
// standing h (+0x370, ult_info_standing) toward param_aurapower handi_min (1.8) at h = -1 behind and toward handi_max (0.66) at h = +1 ahead, then x mul and clamped to
// [bottom 0.6, cap 1.8]. Measured: stock_lucario_aura 0.66 -> 0.792 at h = -0.25 and 0.924 at -0.5, and 0.6737 at -0.026 on the way (x 1 - 0.8 h); the wiki's 0.915 / 0.83 one / two
// stocks ahead are 1 - 0.34 h. main+0xC5E550 / +0xC5E6F0 divide by 1 + 0.5 min(h, 1) instead, but neither ran in the recording (a breakpoint at +0xC5E680, ticks 800 .. 803):
// the writer the game uses is not found.
static f32 ball_aura(World *w, const Entity *owner)
{
    f32 mn = ult_vl(w, owner, "param_aurapower", "min_aurapower"), mx = ult_vl(w, owner, "param_aurapower", "max_aurapower");
    f32 d0 = ult_vl(w, owner, "param_aurapower", "min_damage"), db = ult_vl(w, owner, "param_aurapower", "basis_damage"), d1 = ult_vl(w, owner, "param_aurapower", "max_damage");
    f32 d = owner->fighter.percent, ap;
    if (d < d0) d = d0;
    if (d > d1) d = d1;
    if (d <= db) ap = db > d0 ? mn + (1.0F - mn) * (d - d0) / (db - d0) : mn;
    else ap = d1 > db ? 1.0F + (mx - 1.0F) * (d - db) / (d1 - db) : mx;
    f32 h = ult_info_standing(w, owner);
    if (h < 0.0F) ap *= 1.0F + (ult_vl(w, owner, "param_aurapower", "handi_min") - 1.0F) * -h;
    else if (h > 0.0F) ap *= 1.0F + (ult_vl(w, owner, "param_aurapower", "handi_max") - 1.0F) * h;
    ap *= ult_vl(w, owner, "param_aurapower", "mul");
    f32 lo = ult_vl(w, owner, "param_aurapower", "bottom"), hi = ult_vl(w, owner, "param_aurapower", "cap");
    if (ap > hi) ap = hi;
    if (ap < lo) ap = lo;
    return ap;
}

// Lucario's aura power for the attack code (ult_damage.c ult_attack_power: every attack of his is multiplied by it; claim ult.lucario.aura-power) and for the work float his Extreme Speed reads
f32 ult_lucario_aurapower(const World *w, const Entity *owner) { return ball_aura((World *)w, owner); }

// SHOOT exec and the kinetic step, once: the flicker state advanced to the update of record `tick`
static void ball_step(World *w, Entity *e, UltBallSt *s, u32 tick)
{
    UltArticle *a = ult_art(e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    s32 cnt = (s32)ult_vl(w, e, d->params, "cnt");
    bool turn = ++s->cntr >= cnt;
    if (turn) {
        s->cntr = 0;
        s->acc = -s->spd / ((f32)cnt * 0.5F);
    }
    s->spd += s->acc;
    if (turn) {
        // the step of the angle is the game's random draw (sv_math::randf, not reproducible from the probe's state: claim ult.ball.flicker-draw): a harness replays the angle the traced
        // path shows; live play draws
        UltBallFeed fd = { .id = e->art.id, .tick = tick, .mul = s->spd * BL_SCL(a), .kin = BL_KIN(a), .angle = 0.0F };
        if (oracle(w, e, "ball.angle", &fd, sizeof fd)) s->ang = fd.angle;
        else s->ang += ULT_PI * 0.25F * ((f32)rng_gameplay(w, e->art.spawner, "ult.ball.flicker", 1024) / 512.0F - 1.0F);
    }
    f32 sn, cs;
    ult_sincos(s->ang, &sn, &cs);
    s->fx += cs * s->spd * BL_SCL(a);
    s->fy += sn * s->spd * BL_SCL(a);
    s->px += BL_KIN(a);
}

static void ball_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    Entity *owner = world_entity(w, e->art.spawner);
    bool lucario = e->art.kind == ULT_WK_LUCARIO_AURABALL;
    if (status == ULT_WS_BALL_START) {
        ball_motion(w, e, "start", "game_start");
    } else if (status == ULT_WS_BALL_CHARGE) {
        BL_MAXCF(a) = (s32)ult_vl(w, e, "param_special_n", "max_charge_frame");
        if (BL_CF(a) < BL_MAXCF(a)) BL_CF(a)++;   // (the exec of the tick the status begins counts: the shoot's ratio of the mid charge, 31 of 120 in sp_mewtwo_shadowball_mid)
        bool mx = BL_CF(a) >= BL_MAXCF(a);
        ball_motion(w, e, mx ? "charge_max" : "charge", mx ? "game_chargemax" : "game_charge");
    } else if (status == ULT_WS_BALL_SHOOT) {
        // ref: SHOOT init / main: the flicker's start, the life from param (the trace: 80 and 60), the lerp ratio of the hitboxes by the charge, the kinetic speed by the charge
        f32 r = ball_rate(a);
        UltBallSt *s = &a->bl;
        memset(s, 0, sizeof *s);
        s->cntr = (s32)ult_vl(w, e, d->params, "cnt");
        s->ang = ULT_PI * 0.5F;
        s->spd = ult_vl(w, e, d->params, "spd");
        f32 smin = ult_vl(w, e, d->params, "flicker_scale_min"), smax = ult_vl(w, e, d->params, "flicker_scale_max");
        BL_SCL(a) = (0.5F + r * 0.5F) * (0.7F + 1.9F * 0.0F) * (smin + (smax - smin) * r);
        s->px = e->posture.pos.x, s->py = e->posture.pos.y;
        BL_KIN(a) = (f32)e->posture.facing * (ult_vl(w, e, d->params, "min_speed") + (ult_vl(w, e, d->params, "max_speed") - ult_vl(w, e, d->params, "min_speed")) * r);
        a->bl_next = *s;
        ball_step(w, e, &a->bl_next, w->tick + 1);   // (the update ahead)
        a->init_life = a->life = (s32)ult_vl(w, e, d->params, "life");
        e->art.life = (f32)a->life;
        a->lerp = r;
        a->speed[0] = a->speed[1] = 0.0F;   // (the probe reads the ball's velocity as 0)
        if (lucario && owner && owner->kind == SM_KIND_FIGHTER) a->power_mul = ball_aura(w, owner) * ult_vl(w, e, d->params, "attack_mul"), a->pm_status = 2;
        ball_motion(w, e, "shoot", "game_shoot");
    } else {   // HIT_GROUND (Mewtwo's, untraced): the motion "hit_ground", gone a frame later; its explosion hitbox is not modelled
        hitbox_clear_all(&e->hit);
        a->motion = H("hit_ground");
        a->frame = 0.0F;
    }
}

// ArticleModule::shoot of a held ball (the fighter's SPECIAL_N_SHOOT script): the SHOOT status, from where the hand holds it (read off the traces: a hand joint's place, not imported)
// ball_shoot_* are the ground shot's offsets from the fighter's place; the air shot's are untraced.
static void ball_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    bool lucario = e->art.kind == ULT_WK_LUCARIO_AURABALL;
    e->posture.facing = owner->posture.facing;
    f32 ox = lucario ? 13.046387F : 1.92843F, oy = lucario ? 6.260294F : 7.867679F;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    a->fresh = 1;
    a->born = w->tick;
    set_status(w, e, ULT_WS_BALL_SHOOT);
    a->pkw[3] = 1;   // (the recoil lands in the weapon's own update of this tick, after the fighter has moved: ball_recoil)
}

// The charge ratio of Lucario's held or just-shot Aura Sphere (ult_game.c: his SPECIAL_N_SHOOT's status float 0x1000007, claim ult.lucario.se-aura), -1 none
f32 ult_lucario_ball_charge(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_LUCARIO_AURABALL || world_entity(w, e->art.spawner) != owner) continue;
        return ball_rate(ult_art(e));
    }
    return -1.0F;
}

static void ball_recoil(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *owner = world_entity(w, e->art.spawner);
    a->pkw[3] = 0;
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    f32 lr = (f32)owner->posture.facing;
    {   // the fighter's recoil (claim ult.ball.recoil): the stop energy is given recoil_min .. recoil_max (the air's: recoil_air_*) by the charge, backwards, and brakes by ground_brake
        // (twice that for a recoil over the walk speed, Mewtwo's full charge); the C++ does it as the weapon is let go, on the same record
        bool ground = owner->situation == SM_GROUND;
        f32 r = ball_rate(a);
        f32 lo = ult_vl(w, owner, "param_special_n", ground ? "recoil_min" : "recoil_air_min"), hi = ult_vl(w, owner, "param_special_n", ground ? "recoil_max" : "recoil_air_max");
        f32 recoil_v = lo + (hi - lo) * r;
        ult_energy_reset(w, owner, ULT_KE_STOP, ground ? 0 : 7, -lr * recoil_v, 0.0F);
        UltEnergy *en = &ult_ext(owner)->en[ULT_KE_STOP];
        if (ground && recoil_v > ult_fp(w, owner, "walk_speed_max")) en->brake[0] *= 2.0F;   // (a recoil over the walk speed brakes at twice: 1.4 at 0.232 a frame, 0.51 / 0.71 / 1.05 at 0.116)
        else if (!ground) en->brake[0] = ult_vl(w, owner, "param_special_n", "brake_air");
    }
}

// The record of a ball's shoot shows it from where the hand is once the fighter has moved that tick (the owner's move is after the script's op): placed again here
static void ball_fresh(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *owner = world_entity(w, e->art.spawner);
    if (a->status < ULT_WS_BALL_SHOOT && ball_kind(e->art.kind)) {   // (the record of the make: the held ball at its clip's frame 0)
        ball_hold_place(w, e);
        e->posture.pos_prev = e->posture.pos;
        return;
    }
    if (a->status != ULT_WS_BALL_SHOOT || !owner || owner->kind != SM_KIND_FIGHTER) return;
    f32 lr = (f32)owner->posture.facing;
    bool lucario = e->art.kind == ULT_WK_LUCARIO_AURABALL;
    f32 ox = lucario ? 13.046387F : 1.92843F, oy = lucario ? 6.260294F : 7.867679F;
    Vec3 np = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    f32 dx = np.x - e->posture.pos.x, dy = np.y - e->posture.pos.y;
    e->posture.pos = e->posture.pos_prev = np;
    a->bl.px += dx, a->bl.py += dy, a->bl_next.px += dx, a->bl_next.py += dy;
}

// The drawn scale of a charged ball (ult_vfx.c derive_art_birth: Lucario's ball is its effect): held, lerp(charge_min_scale, charge_max_scale) by the charge; shot, its reach
f32 ult_article_ball_scale(World *w, const Entity *e)
{
    if (e->art.kind == ULT_WK_PACKUN_POISONBREATH) return ult_cart(e)->pkf[6] > 0.0F ? ult_cart(e)->pkf[6] : 1.0F;   // (Piranha Plant's poison cloud: its model scale, ult_article_simple.inc PB_SCALE)
    if (!ball_kind(e->art.kind)) return 1.0F;
    const UltArticle *a = ult_cart(e);
    if (a->status == ULT_WS_BALL_SHOOT) return ult_article_ball_reach(w, e);
    const char *pg = e->art.kind == ULT_WK_LUCARIO_AURABALL ? "param_auraball" : "param_shadowball";
    const f32 lo = ult_vl(w, e, pg, "charge_min_scale"), hi = ult_vl(w, e, pg, "charge_max_scale");
    if (e->art.kind == ULT_WK_MEWTWO_SHADOWBALL) {   // (Mewtwo's held ball in the shot's units, over original_size: 0.8 .. 2.4, the shot's own scale at the same charge)
        const f32 os = ult_vl(w, e, pg, "original_size");
        return os > 0.0F ? (lo + (hi - lo) * ball_rate(a)) / os : 1.0F;
    }
    return lo + (hi - lo) * ball_rate(a);
}

f32 ult_article_ball_reach(World *w, const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    if (a->status != ULT_WS_BALL_SHOOT) return 1.0F;
    f32 t = a->lerp;
    if (e->art.kind == ULT_WK_MEWTWO_SHADOWBALL) {   // charge_min_scale .. charge_max_scale (4 .. 12) over original_size (5): 0.8 .. 2.4 (the fit of five shots: sp_mewtwo_shadowball, _mid, _c1, _c2)
        f32 lo = ult_vl(w, e, "param_shadowball", "charge_min_scale"), hi = ult_vl(w, e, "param_shadowball", "charge_max_scale"), os = ult_vl(w, e, "param_shadowball", "original_size");
        return os > 0.0F ? (lo + (hi - lo) * t) / os : 1.0F;
    }
    f32 lo = ult_vl(w, e, "param_auraball", "charge_min_scale"), hi = ult_vl(w, e, "param_auraball", "charge_max_scale");   // Lucario's: 1 .. 2 (only the full charge is bounded: 3.19 < reach < 5.8)
    return lo + (hi - lo) * t;
}

static void ball_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!article_is(w, owner, e, article_id) || !(ball_kind(e->art.kind) || flash_kind(e->art.kind))) continue;
        UltArticle *a = ult_art(e);
        if (a->status == status) continue;
        set_status(w, e, status);
        a->fresh = 1;   // (the weapon's own update of this tick is over: it shows the new status's frame 0)
    }
}

static void ball_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const f32 f0 = a->frame;
    a->frame += a->rate;
    if (a->status == ULT_WS_BALL_CHARGE) {
        if (a->motion == H("charge") && BL_CF(a) >= BL_MAXCF(a)) {   // main loop (reads the count the last exec left)
            ball_motion(w, e, "charge_max", "game_chargemax");
            return;
        }
        if (BL_CF(a) < BL_MAXCF(a)) BL_CF(a)++;   // CHARGE exec
    } else if (a->status == ULT_WS_BALL_HIT_GROUND) {
        if (a->status_frame > 0) remove_weapon(w, e);
        return;
    } else if (a->status == ULT_WS_BALL_SHOOT) {
        // exec: the flicker and the kinetic step (taken a record ahead, see above); the place is the kinetic path plus the flicker offset
        a->bl = a->bl_next;
        ball_step(w, e, &a->bl_next, w->tick + 1);
        e->posture.pos.x = a->bl.px + a->bl.fx;
        e->posture.pos.y = a->bl.py + a->bl.fy;
        e->kin.ch[KIN_SELF] = v3(BL_KIN(a), 0.0F, 0.0F);
        // main loop: the life counts down from the second frame of the motion (it goes at 0)
        if ((e->art.kind == ULT_WK_LUCARIO_AURABALL ? a->frame : f0) >= 1.0F) {   // (Lucario's counts in the main loop after the motion's step, Mewtwo's in the sub status before it: a frame apart in the traces)
            a->life--;
            e->art.life = (f32)a->life;
            if (a->life <= 0) { remove_weapon(w, e); return; }
        }
    }
    script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
}

// Shown places of hitboxes that swept to the update ahead (Gordo's) come back in the late phase
static void ball_lookback(Entity *e)
{
    UltArticle *a = ult_art(e);
    for (u32 i = 0; i < 4; i++) {
        if (!(a->bl_back >> i & 1u)) continue;
        e->hit.hb[i].pos = a->bl_save[i][0], e->hit.hb[i].pos_prev = a->bl_save[i][1];
    }
    a->bl_back = 0;
}

// Mewtwo's SHOOT main loop ends in HIT_GROUND where its circle (map_collision_shadowball radius 2) touches the stage (untraced); Lucario's looks at the walls (untraced, not modelled).
// The held Shadow Ball rides the owner's havel joint (claim ult.mewtwo.ball-hold). Its own clip offsets it from the hand: START (11 frames) brings it in from 4.7 behind the fighter, CHARGE
// holds it about 0.3 in front of and 0.95 under the joint (bobbing by 0.45 with a period of about 6 frames, not modelled). The offsets are read off sp_mewtwo_shadowball_c3 (no weapon skeleton in the extract).
// Lucario's held Aura Sphere (claim ult.lucario.ball-hold): START (8 frames) carries it from behind him to in front of his hands, CHARGE (84 frames) and CHARGE_MAX move it out along
// a smooth path, offsets from the fighter's place (forward, up) read off sp_lucario_aurasphere / _c3 (the clip's own offset from the hand joint, which bobs where the ball does not).
static void lucario_hold_place(World *w, Entity *e, const Entity *own)
{
    static const f32 kStartX[9] = { -1.591F, -1.591F, -1.266F, -0.595F, 0.295F, 1.136F, 2.119F, 3.217F, 4.221F };
    static const f32 kStartY[9] = { 8.921F, 8.921F, 8.517F, 8.381F, 8.322F, 8.040F, 7.871F, 7.605F, 7.330F };
    static const f32 kChX[15] = { 4.630F, 4.767F, 4.942F, 5.117F, 5.306F, 5.489F, 5.682F, 5.883F, 6.061F, 6.238F, 6.395F, 6.555F, 6.685F, 6.808F, 6.906F };   // (every 6 frames from 1)
    static const f32 kChY[15] = { 7.310F, 7.370F, 7.440F, 7.506F, 7.603F, 7.683F, 7.754F, 7.837F, 7.926F, 8.025F, 8.209F, 8.293F, 8.436F, 8.630F, 8.517F };
    static const f32 kMxX[5] = { 6.972F, 6.916F, 6.567F, 6.208F, 6.207F };   // (CHARGE_MAX every 12 frames; its y bobs about 8.2 and is held there)
    (void)w;
    UltArticle *a = ult_art(e);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    f32 lr = (f32)own->posture.facing, dx, dy, f = a->frame;
    if (own->sm.id == 483 && own->sm.frame > 0 && a->status != ULT_WS_BALL_START) {   // the throw (SPECIAL_N_SHOOT, 8 frames): from its second frame the hands draw back, the ball with them until it is let go at the last
        static const f32 kTx[8] = { 6.948F, 5.947F, 5.994F, 5.825F, 5.038F, 4.693F, 4.321F, 4.135F };
        static const f32 kTy[8] = { 8.599F, 8.782F, 8.726F, 8.567F, 8.099F, 7.865F, 7.577F, 7.448F };
        u32 n = own->sm.frame > 7 ? 7 : own->sm.frame;
        dx = kTx[n], dy = kTy[n];
    } else if (a->status == ULT_WS_BALL_START) {
        if (f < 0.0F) f = 0.0F;
        if (f > 8.0F) f = 8.0F;
        s32 i = (s32)f;
        f32 t = f - (f32)i;
        s32 j = i < 8 ? i + 1 : 8;
        dx = kStartX[i] + (kStartX[j] - kStartX[i]) * t, dy = kStartY[i] + (kStartY[j] - kStartY[i]) * t;
    } else if (a->motion == H("charge_max")) {
        if (f < 0.0F) f = 0.0F;
        f32 u = f / 12.0F;
        if (u > 3.999F) u = 3.999F;
        s32 i = (s32)u;
        dx = kMxX[i] + (kMxX[i + 1] - kMxX[i]) * (u - (f32)i), dy = 8.2F;
    } else if (f < 1.0F) {   // (CHARGE's first frame: the START clip's last place 4.221, 7.330 to the first of the table)
        if (f < 0.0F) f = 0.0F;
        dx = kStartX[8] + (kChX[0] - kStartX[8]) * f, dy = kStartY[8] + (kChY[0] - kStartY[8]) * f;
    } else {
        f32 u = (f - 1.0F) / 6.0F;
        if (u < 0.0F) u = 0.0F;
        if (u > 13.999F) u = 13.999F;
        s32 i = (s32)u;
        f32 t = u - (f32)i;
        dx = kChX[i] + (kChX[i + 1] - kChX[i]) * t, dy = kChY[i] + (kChY[i + 1] - kChY[i]) * t;
    }
    e->posture.pos.x = own->posture.pos.x - lr * dx;   // (the engine's facing is -1 for a fighter turned toward +x in this game's trace convention)
    e->posture.pos.y = own->posture.pos.y + dy;
}

static void ball_hold_place(World *w, Entity *e)
{
    static const f32 kStart[12] = { 4.317F, 4.745F, 4.968F, 4.469F, 3.495F, 2.13F, 1.159F, 0.807F, 0.482F, 0.215F, 0.017F, -0.109F };   // (behind the fighter, by frame; dy follows below)
    static const f32 kStartY[12] = { -1.60F, -0.86F, -0.439F, -0.428F, -0.379F, -0.761F, -1.119F, -1.236F, -1.106F, -0.966F, -0.842F, -0.753F };
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    Vec3 hj;
    if (e->art.kind == ULT_WK_LUCARIO_AURABALL) { lucario_hold_place(w, e, own); return; }
    if (!own || own->kind != SM_KIND_FIGHTER || !ult_joint_world(w, own, H("havel"), &hj)) return;
    f32 lr = (f32)own->posture.facing, dx, dy;
    if (a->status == ULT_WS_BALL_START) {
        s32 f =(s32)(a->frame + 0.5F);
        if (f < 0) f = 0;
        if (f > 11) f = 11;
        dx = -lr * kStart[f], dy = kStartY[f];
    } else {
        f32 n = a->frame + (a->motion == H("charge_max") ? (f32)BL_MAXCF(a) : 0.0F);   // (the charge clip's frame; the tail clip continues the count)
        f32 p = (n - 8.0F) / 6.2F;
        p -= (f32)(s32)p;
        if (p < 0.0F) p += 1.0F;
        dx = lr * 0.3F, dy = -0.8F - 0.0115F * n + 0.43F * (1.0F - 4.0F * (p < 0.5F ? p : 1.0F - p));   // (a triangle for the bob; the drift is the ball growing about its pivot)
    }
    e->posture.pos.x = hj.x + dx;
    e->posture.pos.y = hj.y + dy;
}

static void ball_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status < ULT_WS_BALL_SHOOT && e->art.kind == ULT_WK_MEWTWO_SHADOWBALL) { ball_hold_place(w, e); return; }
    if (a->status < ULT_WS_BALL_SHOOT && e->art.kind == ULT_WK_LUCARIO_AURABALL) { ball_hold_place(w, e); return; }
    if (a->status != ULT_WS_BALL_SHOOT || e->art.kind != ULT_WK_MEWTWO_SHADOWBALL) return;
    f32 r = ult_vl(w, e, "map_collision_shadowball", "radius");
    if (rhombus_touch(w, e, r, -r, r, 0)) {
        a->touched = 1;
        e->art.outcome |= SM_AOUT_STAGE;
        set_status(w, e, ULT_WS_BALL_HIT_GROUND);
    }
}

// --- Ness's PK Flash (claims ult.flash.*; sp_ness_pkflash) -------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_ness pk_flash (0xc24d4e44e): MOVE (gravity accel_y to speed_max_y down, accel_x by the stick while |stick| > 0.2, the count of frames grows the power and the size; a touch of the
// stage ends it as NO_BANG unless the button is held), TAME (bang_time frames), BANG (the hitbox of game_bang for 5 frames, its power int(power_min + power_mul x count) set from the loop),
// NO_BANG (life 20). The fighter's SPECIAL_N makes it (Article.generate, listed on the record of the generate with one update of its energy) and Article.shoot (the button let go) sends it to TAME.
#define FL_COUNT(a) ((a)->pkf[0])   // PK_FLASH_IW_FLOAT_COUNT
#define FL_MAX(a) ((a)->pkw[1])     // PK_FLASH_IW_FLAG_MAX (0x20000006): MOVE's exec found the count at param count
// Lucas's PK Freeze runs the same statuses (lua2cpp_lucas pk_freeze MOVE / TAME / BANG / NO_BANG) with its own param_pkfreeze group (claims ult.lucas.freeze-*; sp_lucas_art)
static const char *fl_grp(const Entity *e) { return e->art.kind == ULT_WK_LUCAS_PK_FREEZE ? "param_pkfreeze" : "param_pkflash"; }
static const char *fl_map(const Entity *e) { return e->art.kind == ULT_WK_LUCAS_PK_FREEZE ? "map_collision_pkfreeze" : "map_collision_pkflash"; }

static void flash_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == ULT_WS_FLASH_MOVE) {
        change_motion(w, e, "move");
    } else if (status == ULT_WS_FLASH_TAME) {
        a->speed[0] = a->speed[1] = 0.0F;   // MOVE end: WEAPON_KT_RESET
        a->pkw[0] = (s32)ult_vl(w, e, fl_grp(e), "bang_time");
        change_motion(w, e, "tame");
    } else if (status == ULT_WS_FLASH_BANG) {
        a->speed[0] = a->speed[1] = 0.0F;
        change_motion(w, e, "bang");   // game_bang: the hitbox for 5 frames
    } else {   // NO_BANG: gone in 20 frames, no attack
        a->speed[0] = a->speed[1] = 0.0F;
        hitbox_clear_all(&e->hit);
        a->init_life = a->life = 20;
        change_motion(w, e, "no_bang");
    }
}

static void flash_make(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing, sn, cs;
    // made 1.0033 forward and 11.1197 up of the fighter (read off the trace: a hand joint's place), flying at param_pkflash speed up param angle ... : 75 degrees from the facing (the trace's
    // first velocity (-0.427, 1.5557) is speed x (cos 75, sin 75) less one frame of the fall); listed from the record of the generate with that one update's fall and count
    bool lucas = e->art.kind == ULT_WK_LUCAS_PK_FREEZE;   // (his: 0.244 forward and 12.917 up, sp_lucas_art 357; the launch is 90 + param angle degrees from the facing, 70 for him and 75 for Ness)
    e->posture.pos = e->posture.pos_prev = lucas ? v3(owner->posture.pos.x + lr * 0.244F, owner->posture.pos.y + 12.917F, 0.0F) : v3(owner->posture.pos.x + lr * 1.0033F, owner->posture.pos.y + (owner->situation == SM_GROUND ? 11.1197F : 10.7325F), 0.0F);   // (in the air the hand's joint is 0.3872 lower: sp_ness_air 339, a fit of one point, claim ult.flash.air-offset)
    if (!strcmp(ult_char(w, owner)->base.name, "kirby"))   // (Ness's copy: made 0.5329 behind and 6.8598 up of Kirby on the ground, 6.9108 in the air; sp_kirby_copy_ness 553 / 614 / 773; claim ult.kirby.copy-flash)
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 0.532944F, owner->posture.pos.y + (owner->situation == SM_GROUND ? 6.859777F : 6.910778F), 0.0F);
    ult_sincos((lucas ? 90.0F + ult_vl(w, owner, fl_grp(e), "angle") : 75.0F) * (ULT_PI / 180.0F), &sn, &cs);
    f32 sp = ult_vl(w, owner, fl_grp(e), "speed");
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn - ult_vl(w, owner, fl_grp(e), "accel_y");
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    FL_COUNT(a) = 1.0F;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_FLASH_MOVE);
    a->frame = 1.0F;   // (the first record shows frame 1)
}

static void flash_power(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 pw = (f32)(s32)(ult_vl(w, e, fl_grp(e), "power_min") + ult_vl(w, e, fl_grp(e), "power_mul") * FL_COUNT(a));
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = pw;
}

static void flash_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->frame += a->rate;
    if (a->status == ULT_WS_FLASH_MOVE) {
        // exec: the count (to param count), the stick's accel in the air, the fall
        f32 cmax = ult_vl(w, e, fl_grp(e), "count");
        if (FL_COUNT(a) + 1.0F > cmax) FL_MAX(a) = 1;   // (PK_FLASH_IW_FLAG_MAX: the count at its cap; the burst's effect script reads it)
        FL_COUNT(a) = FL_COUNT(a) + 1.0F > cmax ? cmax : FL_COUNT(a) + 1.0F;
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) {
            f32 sx = ult_ext(own)->pad.stick[0];
            if (sm_absf(sx) > 0.2F) {   // the stick's accel, to speed_max_x (sp_ness_pkflash_ctl: stick left, -0.427 -> -0.85)
                f32 mx = ult_vl(w, e, fl_grp(e), "speed_max_x");
                a->speed[0] += sx * ult_vl(w, e, fl_grp(e), "accel_x");
                if (a->speed[0] > mx) a->speed[0] = mx;
                if (a->speed[0] < -mx) a->speed[0] = -mx;
            }
        }
        a->speed[1] -= ult_vl(w, e, fl_grp(e), "accel_y");
        f32 my = ult_vl(w, e, fl_grp(e), "speed_max_y");
        if (a->speed[1] < -my) a->speed[1] = -my;
    } else if (a->status == ULT_WS_FLASH_TAME) {
        if (--a->pkw[0] <= 1) { set_status(w, e, ULT_WS_FLASH_BANG); flash_power(w, e); return; }   // (bang_time 15: the BANG record is the 14th after TAME's first; Lucas's bang_time 6: 376 .. 380, sp_lucas_art; claim ult.flash.tame)   // (bang_time 15: the BANG record is the 14th after TAME's first; claim ult.flash.tame)
    } else if (a->status == ULT_WS_FLASH_BANG) {
        // loop: the hitbox's power int(power_min + power_mul x count) once it is there
        script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
        flash_power(w, e);
        if (a->frame >= (e->art.kind == ULT_WK_LUCAS_PK_FREEZE ? 4.0F : 5.0F)) remove_weapon(w, e);   // (game_bang's frame(5), his frame(4))   // (the script's frame(5): clear_all and the removal event)
        return;
    } else {   // NO_BANG
        if (--a->life <= 0) { remove_weapon(w, e); return; }
    }
    script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
}

static void flash_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_FLASH_MOVE) return;
    f32 r = ult_vl(w, e, fl_map(e), "radius");
    if (rhombus_touch(w, e, r, -r, r, 0)) {   // MOVE's loop: a touch of the stage ends it as NO_BANG (untraced; the held button's grace is not modelled)
        a->touched = 1;
        e->art.outcome |= SM_AOUT_STAGE;
        set_status(w, e, ULT_WS_FLASH_NO_BANG);
    }
}

// --- Robin's thunder (claims ult.tome.*; sp_reflet_thunder) --------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_reflet reflet_thunder (SHOOT0 / SHOOT1 / SHOOT2 for Thunder, Elthunder, Arcthunder by the fighter's IW_INT_SPECIAL_N_THUNDER_KIND at the generate; GIGA_SPARK): the bolt flies
// along the facing at param_thunder special_n_thunder_speed / el_thunder_speed (Arcthunder: from giga_thunder_initial by giga_thunder_acceleration a frame to full_speed), its life
// counting down (it goes at 0 or where its collision touches the stage); Arcthunder's bolt that hits turns into the spark where it is (life giga_thunder_ground_stay, the hitboxes of
// game_gigaspark). Thoron (kind 3; claim ult.tome.thoron, sp_reflet_pt_thoron): TRON0 while she holds the shot (her SPECIAL_N_TRON_HOLD, 0x1E6), the beam's head running out at
// special_n_tron_speed a frame from where it was made while its tail stays there; the one game_tron0 box (2.6, rehit 4, it pierces) is the capsule from the tail to the head. When she
// lets go (TRON_END) it is TRON1: the tail follows the head at the same speed, special_n_tron_life frames. The head is the node; it goes at the blast line. TRON_VANISH is not modelled.
// The bolt appears 10.657 forward and 11.2193 up of the fighter at z -0.3932 (read off the trace: the tome's place); Thoron's beam 7.404 forward, 12.228 up, z -0.2117.
#define TM_ARTICLE_THUNDER 2
#define TM_KIND_WORK 0x100000BFu   // FIGHTER_REFLET_INSTANCE_WORK_ID_INT_SPECIAL_N_THUNDER_KIND

static void tome_make(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    s32 kind = 0;
    (void)ult_wk_get_int(ult_cext(owner), TM_KIND_WORK, &kind);
    if (kind < 0 || kind > 3) kind = 0;   // (3: Thoron, formerly taken as Thunder: the playtest's stored full charge hit for 6.9 in all)
    e->posture.pos = e->posture.pos_prev = kind == 3 ? v3(owner->posture.pos.x + lr * 7.40403F, owner->posture.pos.y + 12.22784F, -0.2117297F)
                                                     : v3(owner->posture.pos.x + lr * 10.6572F, owner->posture.pos.y + 11.2193F, -0.3932F);
    a->pkf[0] = e->posture.pos.x;   // (Thoron: the tail, where the beam was made)
    a->pending = 0;
    a->fresh = 1;
    e->situation = SM_AIR;
    a->air = owner->situation != SM_GROUND;
    // one use of the move for all its hits, its staleness the owner's queue when it was made (the bolt's 7.56 and the spark's 3.024 are both 1.05 x 1.2 x the hitbox's damage: ult.tome.stale)
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->stale_fix = ult_stale_mul(w, e, (s32)(u32)H("special_n"), a->use);
    set_status(w, e, kind == 3 ? ULT_WS_TOME_TRON0 : kind);
    (void)lr;
}

static void tome_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    static const char *const kMot[4] = { "shoot0", "shoot1", "shoot2", "giga_spark" }, *const kScr[4] = { "game_shoot0", "game_shoot1", "game_shoot2", "game_gigaspark" };
    if (status == ULT_WS_TOME_SPARK) {
        a->speed[0] = a->speed[1] = 0.0F;
        a->init_life = a->life = (s32)ult_vl(w, e, "param_thunder", "special_n_giga_thunder_ground_stay");
        e->art.life = (f32)a->life;
        ball_motion(w, e, kMot[3], kScr[3]);
        return;
    }
    if (status == ULT_WS_TOME_TRON0) {   // no speed shown and no life while she holds it (the trace's 0, 0); the head moves at special_n_tron_speed (tome_act)
        a->speed[0] = a->speed[1] = 0.0F;
        a->init_life = a->life = 0;
        e->art.life = 0.0F;
        ball_motion(w, e, "tron0", "game_tron0");
        return;
    }
    if (status == ULT_WS_TOME_TRON1) {   // the same motion and box (no script of its own): the life starts, the speed shows
        a->speed[0] = lr * ult_vl(w, e, "param_thunder", "special_n_tron_speed");
        a->init_life = a->life = (s32)ult_vl(w, e, "param_thunder", "special_n_tron_life");
        e->art.life = (f32)a->life;
        return;
    }
    if (status < 0 || status > 2) return;
    static const char *const kSpd[3] = { "special_n_thunder_speed", "special_n_el_thunder_speed", "special_n_giga_thunder_initial" };
    static const char *const kLife[3] = { "special_n_thunder_life", "special_n_el_thunder_life", "special_n_giga_thunder_life" };
    a->speed[0] = lr * ult_vl(w, e, "param_thunder", kSpd[status]);
    a->speed[1] = 0.0F;
    a->init_life = a->life = (s32)ult_vl(w, e, "param_thunder", kLife[status]);
    e->art.life = (f32)a->life;
    ball_motion(w, e, kMot[status], kScr[status]);
}

static void tome_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->frame += a->rate;
    if (a->status == ULT_WS_TOME_SPARK) {
        hitbox_tick_records(&e->hit);   // (the spark's rehit rate: hitbox 1 and 2 hit again every 4 ticks, sp_reflet_thunder 476, 480, 484, 488; claim ult.tome.spark-rehit)
        if (--a->life <= 0) { remove_weapon(w, e); return; }   // GIGA_SPARK exec
    } else if (a->status == ULT_WS_TOME_TRON0 || a->status == ULT_WS_TOME_TRON1) {
        hitbox_tick_records(&e->hit);   // (rehit 4: Fox is hit at 502, 506 .. 522 of sp_reflet_pt_thoron, six times for 19.66)
        if (a->status == ULT_WS_TOME_TRON0) {   // (she lets go in ult_article_tron_release; one without her, a hold she lost, goes too)
            const Entity *own = world_entity(w, e->art.spawner);
            if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != 0x1E6) set_status(w, e, ULT_WS_TOME_TRON1);
            else e->posture.pos.x += (f32)e->posture.facing * ult_vl(w, e, "param_thunder", "special_n_tron_speed");
        } else {
            if (a->status_frame > 0) a->pkf[0] += a->speed[0];   // (the tail moves from TRON1's second record: 517)
            if (--a->life <= 0) { remove_weapon(w, e); return; }
        }
    } else {
        if (a->status == ULT_WS_TOME_SHOOT2) {   // the speed grows to full
            f32 sp = ult_vl(w, e, "param_thunder", "special_n_giga_thunder_acceleration") * (f32)a->status_frame + ult_vl(w, e, "param_thunder", "special_n_giga_thunder_initial");
            f32 mx = ult_vl(w, e, "param_thunder", "special_n_giga_thunder_full_speed");
            a->speed[0] = (f32)e->posture.facing * (sp > mx ? mx : sp);
        }
        if (--a->life <= 0) { remove_weapon(w, e); return; }   // SHOOT exec (the stage's touch is in ult_article_collide)
    }
    script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
}

// The bolt of Arcthunder that hits becomes the spark where it is, in the same update (the others pierce)
static void tome_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_TOME_SPARK) return;   // (the spark's hits go on)
    if (a->status == ULT_WS_TOME_TRON0 || a->status == ULT_WS_TOME_TRON1) return;   // (Thoron pierces: param is_penetration)
    if (a->status != ULT_WS_TOME_SHOOT2) {   // Thunder's and Elthunder's bolts are gone at the tick of the hit (sp_reflet_thunder_lv)
        a->ended = 1;
        return;
    }
    set_status(w, e, ULT_WS_TOME_SPARK);
    ult_article_place(w, e);   // (the spark's hitboxes are on the record of the hit)
}

// --- King Dedede's Gordo (claims ult.gordo.*; sp_dedede_gordo) ------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_dedede dedede_gordo (START, THROW, HOP, DEAD ...; the kinetic types WEAPON_KT_DEDEDE_GORDO_* are main's, so the rules below are read off the trace): held in the hand from the
// side special's generate (START, the hand's animation: not imported, not compared), let go by the status code's shoot_exist at start_speed_x (x 1.25 for a smash input) along
// throw_angle, then a ballistic flight (accel_y 0.15 to speed_y_max 3, air_brake_speed_x 0.01) spinning about its centre (10 degrees a frame losing 0.02 each, claim ult.gordo.spin); its
// hitboxes ride that spin (the spikes are the script's diagonal capsules, the body a sphere 6.615 above the node). The corners of the 2.7 square (map_coll_data_gordo) bounce it off the
// floor (x 0.95, y 1.15 of the speed after the fall; one frame of attacker hitlag), a hit stops it for the hit's frames, then HOP (hop_speed away from the victim, hop_life frames) until
// it lands (DEAD, gone two frames later); it goes under the stage's blast line.
#define GD_THETA(a) ((a)->pkf[0])    // the spin angle (degrees)
#define GD_CLOCK(a) ((a)->pkf[1])    // the throw motion's frame (the script's clock), not the status's shown frame
#define GD_K(a) ((a)->pkw[0])        // spin ticks so far
#define GD_BOUNDS(a) ((a)->pkw[1])   // bounces so far
#define GD_HIT(a) ((a)->pkw[2])      // the hit's lag is over: HOP next
#define GD_DEAD(a) ((a)->pkw[3])     // DEAD_REMOVE_COUNT
#define GD_CENTER 6.615F             // the body's centre above the node
#define GD_REACH 7.2325F             // the ground contact's reach along the first spike's axis (45 degrees + the spin) either way from the centre: fit to seven bounces (claim ult.gordo.contact)
#define GD_MARGIN 0.010259508F

// The lowest point of the Gordo's ground shape relative to its node: the node itself (a body the spin leaves be) or a tip of the first spike's axis, 6.615 + / - 7.2325 sin(45 + spin)
static f32 gordo_lowest(const UltArticle *a, f32 *cx)
{
    f32 sn, cs;
    ult_sincos((GD_THETA(a) + 45.0F) * (ULT_PI / 180.0F), &sn, &cs);
    f32 tip = GD_CENTER - GD_REACH * sm_absf(sn);
    if (tip >= 0.0F) {
        if (cx) *cx = 0.0F;
        return 0.0F;
    }
    if (cx) *cx = sn > 0.0F ? -GD_REACH * cs : GD_REACH * cs;
    return tip;
}

// The Gordo's spin for the presentation (PT-U-MISC1, claim ult.gordo.spin-draw): its angle (degrees, counter-clockwise in the x-y plane) and the height of the centre it
// turns about. False while it is held (START): the hand's pose holds it.
bool ult_gordo_spin(const Entity *e, f32 *deg, f32 *center_y)
{
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_DEDEDE_GORDO) return false;
    const UltArticle *a = ult_cart(e);
    if (a->status == ULT_WS_GORDO_START) return false;
    *deg = GD_THETA(a);
    *center_y = GD_CENTER;
    return true;
}

// A Gordo gone: the owner's count of Gordos out (IW_INT_GORDO_THROW_NUM, which its side special raises as it makes one) goes down, so it can make the next
static void gordo_release(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    s32 n = 0;
    if (own && own->kind == SM_KIND_FIGHTER && ult_wk_get_int(ult_cext(own), 0x100000BEu, &n) && n > 0) (void)ult_wk_set_int(ult_ext(own), 0x100000BEu, n - 1);
}

static void gordo_motion(World *w, Entity *e, const char *kind)
{
    char scr[64], *o = scr + snprintf(scr, sizeof scr, "game_specials");
    for (const char *p = kind; *p && o < scr + sizeof scr - 1; p++)
        if (*p != '_') *o++ = *p;
    *o = 0;
    ball_motion(w, e, kind, scr);
}

static void gordo_make(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 5.942F, owner->posture.pos.y + 6.654F, 0.0F);   // (the hand: not compared)
    a->pending = 0;
    a->fresh = 1;
    e->situation = SM_GROUND;   // (the first record shows it on the ground, the next in the air)
    e->posture.facing = 0;
    a->pkw[5] = ult_cext(owner)->pad.smash_s_life != 0;   // the side special pressed with a flick (the smash throw), taken as the Gordo is made (claim ult.gordo.throw)
    a->pkf[2] = ult_cext(owner)->pad.stick[1];             // the stick's height then: the throw angle
    a->init_life = a->life = (s32)ult_vl(w, owner, "param_gordo", "life");
    e->art.life = (f32)a->life;
    set_status(w, e, ULT_WS_GORDO_START);
}

// Held (START), the Gordo rides King Dedede's Throw joint: its node is the joint's place less -6.4256 along the joint's y axis and 0.2222 along its z (the joint's frame,
// scale included), so the ball's centre sits on the joint and the toss lifts it to y 20 and drops it in front of the hammer (sp_dedede_gordo 322 .. 348 within 1.5, most
// within 0.3; before PT1228 it stayed where it was made, PT1228 Dedede note 3; claim ult.gordo.held-throw-joint). The offset is kept for the draw (ult_gordo_held).
#define GD_HELD_X(a) ((a)->pkf[4])
#define GD_HELD_Y(a) ((a)->pkf[5])
static void gordo_held_place(World *w, Entity *e, const Entity *own)
{
    const UltChar *oc = ult_char(w, own);
    Mat43 m[SM_MAX_BONES];
    const u32 nb = ult_pose_world(w, own, m);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
        if (oc->bone_hash[b] != H("throw")) continue;
        UltArticle *a = ult_art(e);
        GD_HELD_X(a) = -6.4256F * m[b].m[1][0] + 0.2222F * m[b].m[2][0];
        GD_HELD_Y(a) = -6.4256F * m[b].m[1][1] + 0.2222F * m[b].m[2][1];
        e->posture.pos = v3(m[b].m[3][0] + GD_HELD_X(a), m[b].m[3][1] + GD_HELD_Y(a), 0.0F);
        return;
    }
}

bool ult_gordo_held(const Entity *e, f32 off[2])
{
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_DEDEDE_GORDO) return false;
    const UltArticle *a = ult_cart(e);
    if (a->status != ULT_WS_GORDO_START || (GD_HELD_X(a) == 0.0F && GD_HELD_Y(a) == 0.0F)) return false;
    off[0] = GD_HELD_X(a), off[1] = GD_HELD_Y(a);
    return true;
}

static void gordo_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    if (status == ULT_WS_GORDO_START) {
        gordo_motion(w, e, "start");
        a->speed[0] = a->speed[1] = 0.0F;
    } else if (status == ULT_WS_GORDO_THROW) {
        e->situation = SM_AIR;
        gordo_motion(w, e, "throw");
        GD_CLOCK(a) = 0.0F;
    } else if (status == ULT_WS_GORDO_HOP) {
        hitbox_clear_all(&e->hit);   // (HOP's init_settings keeps no attack; the throw script's later frames bring them back)
        f32 away = a->pkf[3] != 0.0F ? a->pkf[3] : -lr;   // it hops away from what it hit (the side of the hit's victim), turning to face that way
        e->posture.facing = (s32)away;
        a->speed[0] = away * ult_vl(w, e, "param_gordo", "hop_speed_x");
        a->speed[1] = ult_vl(w, e, "param_gordo", "hop_speed_y");
        a->init_life = a->life = (s32)ult_vl(w, e, "param_gordo", "hop_life");
        e->art.life = (f32)a->life;
        // (the motion goes on: the shown frame is the throw's plus one, wrapped at 24)
        GD_BOUNDS(a) = 1;
    } else {   // DEAD
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->motion = H("dead");   // (Motion.change inherits the frame: the throw's, which goes on one more)
        GD_DEAD(a) = 2;
    }
}

// ArticleModule::shoot_exist on the held Gordo: let go at start_speed_x (smash x 1.25) along throw_angle, 20.9 forward and 7.5997 up of the fighter (the trace)
static void gordo_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing, sn, cs;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 20.9F, owner->posture.pos.y + 7.5997F, 0.0F);
    f32 sp = ult_vl(w, owner, "param_special_s", "start_speed_x");
    if (a->pkw[5]) sp *= ult_vl(w, owner, "param_special_s", "smash_start_speed_mul_x");
    // the angle: throw_angle at a neutral stick, toward throw_angle_max (up) or throw_angle_min (down) by a curve of the stick's height, read off six throws (claim ult.gordo.angle): the fraction
    // at 0.258 / 0.375 / 0.492 is 0.592 / 0.756 / 0.869, nothing for a stick inside the dead zone (0.2)
    f32 ang = ult_vl(w, owner, "param_special_s", "throw_angle"), sy = a->pkf[2], ay = sm_absf(sy), g = 0.0F;
    static const f32 kY[6] = { 0.2F, 0.2583F, 0.375F, 0.4917F, 0.65F, 1.0F }, kG[6] = { 0.0F, 0.592F, 0.7559F, 0.8686F, 1.0F, 1.0F };
    if (ay > 0.2F) {
        g = 1.0F;
        for (int k = 0; k < 5; k++)
            if (ay <= kY[k + 1]) { g = kG[k] + (kG[k + 1] - kG[k]) * (ay - kY[k]) / (kY[k + 1] - kY[k]); break; }
    }
    ang += (ult_vl(w, owner, "param_special_s", sy > 0.0F ? "throw_angle_max" : "throw_angle_min") - ang) * g;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    a->speed[0] = lr * sp * cs;
    a->speed[1] = sp * sn;
    a->life -= 2;   // (the trace lists it with 128 of 130)
    e->art.life = (f32)a->life;
    GD_THETA(a) = 0.0F;
    GD_K(a) = 0;
    GD_BOUNDS(a) = 0;
    GD_HIT(a) = 0;
    a->fresh = 1;
    a->born = w->tick;
    set_status(w, e, ULT_WS_GORDO_THROW);
}

static void gordo_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)e->posture.facing;
    e->situation = SM_AIR;
    if (a->status == ULT_WS_GORDO_START) {
        // a Gordo still in the hand when King Dedede leaves the side special unthrown (a hit, a grab) goes with the status: no lua of either side removes it (the
        // owner's SPECIAL_S end is empty, START's loop only follows the owner's situation), so the rule is the main executable's, not read; kept, it hung in the
        // air where the hand had been for the match (the fuzzer's obj_stuck / obj_long_lived 173). Claim ult.gordo.held-cut
        const Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != UST_SPECIAL_S) { remove_weapon(w, e); return; }
        gordo_held_place(w, e, own);
        a->frame += a->rate;
        script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
        return;
    }
    if (a->status == ULT_WS_GORDO_DEAD) {
        a->hitlag = 0;
        if (a->life <= 0) { remove_weapon(w, e); return; }   // (a weapon whose life is out goes at its next update: the life-out DEAD is one record)
        if (--GD_DEAD(a) < 0) remove_weapon(w, e);   // (DEAD_REMOVE_COUNT 2: three updates; its motion is held at frame 9)
        return;
    }
    // THROW and HOP: the frame, the spin, the fall, the brake, the life
    a->frame += a->rate;
    GD_CLOCK(a) += 1.0F;
    bool resume = GD_HIT(a) != 0;   // the hit's lag is over: this update is the throw's last, and HOP follows it (its spin does not step)
    bool turns = false;   // the hop will spin the other way
    if (resume) {
        GD_HIT(a) = 0;
        a->pkw[4] = 1;
        turns = a->pkf[3] != 0.0F && (s32)a->pkf[3] != e->posture.facing;
    }
    if (!turns) {   // (the update before a hop that turns the spin round takes no step of it; one that goes on the same way takes it without counting it: sp_dedede_gordo against sp_dedede_gordo_angle at 864)
        if (!resume) GD_K(a)++;
        f32 om = 10.0F - 0.02F * (f32)GD_K(a);
        f32 dir = lr;   // (counter-clockwise when thrown to the left; HOP faces the other way, so it turns the other way)
        GD_THETA(a) += -dir * om;
    }
    f32 g = ult_vl(w, e, "param_gordo", "accel_y"), my = ult_vl(w, e, "param_gordo", "speed_y_max");
    a->speed[1] -= g;
    if (a->speed[1] < -my) a->speed[1] = -my;
    f32 br = ult_vl(w, e, "param_gordo", "air_brake_speed_x"), stable = ult_vl(w, e, "param_gordo", "air_stable_speed_x");   // (the brake stops at air_stable_speed_x)
    if (a->speed[0] > stable) a->speed[0] = a->speed[0] - br < stable ? stable : a->speed[0] - br;
    else if (a->speed[0] < -stable) a->speed[0] = a->speed[0] + br > -stable ? -stable : a->speed[0] + br;
    if (--a->life <= 0) a->pkw[6] = 1;   // the life out: REMOVE, and DEAD after this update's move (its three records, then gone)
    e->art.life = (f32)a->life;
    if (a->frame >= 24.0F) a->frame -= 24.0F;   // (the motion loops at 24; the script's clock goes on)
    script_step(w, e, &e->scripts[0], 1.0F, GD_CLOCK(a) - 1.0F);
}

static void gordo_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_GORDO_THROW && a->status != ULT_WS_GORDO_HOP) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void gordo_flags(World *w, Entity *e);

static void gordo_contact(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Stage *st = world_stage(w);
    if (st && e->posture.pos.y < st->blast.bottom) { remove_weapon(w, e); return; }
    f32 cx = 0.0F, low = gordo_lowest(a, &cx);
    f32 fd = 0.0F, y0 = e->posture.pos.y + low + 10.0F;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x + cx, y0 }, &fd) < 0) return;
    f32 floor_y = y0 + fd;
    if (e->posture.pos.y + low >= floor_y + GD_MARGIN || a->speed[1] > 0.0F) return;
    e->posture.pos.y = floor_y + GD_MARGIN - low;
    if (a->status == ULT_WS_GORDO_HOP) {   // HOP: the one bound it has is its landing
        e->posture.pos.y = floor_y + GD_MARGIN;
        set_status(w, e, ULT_WS_GORDO_DEAD);
        e->situation = SM_GROUND;
        a->hitlag = 1;   // (the landing's frame of lag, as a bounce's)
        return;
    }
    a->speed[0] *= ult_vl(w, e, "param_gordo", "speed_x_mul");
    a->speed[1] = -a->speed[1] * ult_vl(w, e, "param_gordo", "speed_y_mul");
    a->hitlag = 1;   // (the bounce's one frame of lag)
    a->touched = 1;
    GD_BOUNDS(a)++;
    e->situation = SM_GROUND;
}

// The update's turns that follow its move and contact: the life out (REMOVE: DEAD), the update after a hit (HOP)
static void gordo_flags(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->pkw[6]) {
        a->pkw[6] = 0;
        a->life = 0;
        e->art.life = 0.0F;
        set_status(w, e, ULT_WS_GORDO_DEAD);
        return;
    }
    if (a->pkw[4]) {   // the update after a hit turned into HOP: its speed and life replace the throw's
        a->pkw[4] = 0;
        set_status(w, e, ULT_WS_GORDO_HOP);
        a->life--;
        e->art.life = (f32)a->life;
    }
}

static void gordo_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if ((a->status != ULT_WS_GORDO_THROW && a->status != ULT_WS_GORDO_HOP) || a->frozen) return;
    gordo_contact(w, e);
    if (a->ended || a->hitlag > 0 || a->status == ULT_WS_GORDO_DEAD) return;   // (a bounce, a landing or a removal: its flags wait)
    gordo_flags(w, e);
}

// The hit: the lag of the victim's hitstop, then HOP
static void gordo_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities) a->pkf[3] = e->posture.pos.x >= w->entities[a->hit_victim].posture.pos.x ? 1.0F : -1.0F;
    if (a->status == ULT_WS_GORDO_THROW) GD_HIT(a) = 1;
}

// --- phases ------------------------------------------------------------------------------------------------

void ult_article_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    e->posture.pos_prev = e->posture.pos;
    memset(a->rec_new, 0, sizeof a->rec_new);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->touched = 0;
    if (a->ended) return;
    if (ult_absorber_step(w, e)) return;   // (eaten by an absorber: it circles the magnet, wave 21f)
    if (ult_pkobj_kind(e->art.kind)) { ult_pkobj_act(w, e); return; }
    // made during its fighter's frame, a weapon joins the next frame (claim ult.fox.bullet-spawn: the probe
    // lists it from the record after the game script's generate_article), where it was made, its life
    // and motion frame untouched; it moves and ages from the frame after
    if (a->pending) {
        if (w->tick == a->born) return;   // (the fighter made it earlier in this frame's act)
        a->pending = 0;
        a->fresh = 1;
        return;
    }
    if (a->shoot_next) {   // the owner's status code ordered the shoot on its last update (Link): the weapon takes it now
        a->shoot_next = 0;
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER && hold_status(e->art.kind, a->status)) do_shoot(w, own, e);
        return;
    }
    if (a->fresh) return;
    // an attacker hitlag (a needle's hit; the trace counts it down from the hit's value to 0 and the weapon moves the frame after): nothing advances
    a->frozen = 0;
    if (a->hitlag > 0 && !(gordo_kind(e->art.kind) && a->status == ULT_WS_GORDO_DEAD)) {   // (Gordo's landing shows a frame of lag without stopping)
        a->hitlag--;
        a->frozen = 1;
        if (e->art.kind == ULT_WK_SHEIK_BURSTGRENADE && a->status == 5) (void)bg_fuse(w, e, true);   // (the Burst Grenade's fuse runs through its own stop: sp_sheik_bomb_hit 371)
        if (gshu_kind(e->art.kind) && a->status == ULT_WS_SHUR_MAX_SHOT && a->pkw[2]) set_status(w, e, ULT_WS_SHUR_MAX_VANISH);   // (the last hit's stop: the vanish box is made at the start of the next tick and hits in it, sp_gekkouga_shuriken 645)
        if (e->art.kind == ULT_WK_WIIFIT_BALL) a->life--;   // (the Header ball's life runs through its stops: sp_wiifit_header_up 715, claim ult.wiifit.ball-life)
        return;
    }
    if (((needle_kind(e->art.kind) && a->status == ULT_WS_NEEDLE_STAY) || (larrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_STAY)) && e->situation != SM_GROUND) e->situation = SM_GROUND;   // (on the stage from the frame after it lands)
    if (bunshin_kind(e->art.kind)) {   // the clone stands still through its fighter's hit stop (its slash's frame 4 shows for the stop's frames longer: sp_elight_art 512 .. 515)
        const Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER && ult_cext(own)->stopped && ult_cext(own)->stopped_by_hit) { a->frozen = 1; return; }
    }
    a->status_frame++;
    if (squid_kind(e->art.kind) && a->pkw[0]) {   // the entrance's: its motion counts with it, it shows for 16 frames, and it goes when the entrance does (claim ult.inkling.squid-entry)
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != UST_ENTRY || ult_cext(own)->motion_ended) { remove_weapon(w, e); return; }   // (the fighters' act ran: the entrance's motion has ended, its status changes later this frame)
        a->frame += a->rate;
        a->visible = a->frame < 16.0F;
        return;
    }
    if (squid_kind(e->art.kind)) {   // the up special's and the scripts' squid: at her place, its motion's frame counting by its rate (claim ult.r7.inkling-squid)
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
        if (a->pkw[7] == (s32)w->tick) return;   // (its motion changed this frame: its frame 0)
        e->situation = SM_AIR;
        // her hit stop holds it (frame 20 of the up throw through the throw's 10, sp_inkling_m_grab_u 485 .. 495; the dash attack's hit, m_dashatk 411 ..), and its first step after
        // is her step out of it, what her motion crept in the stop left out: 20 -> 20.7728 for her 20.2273 -> 21 (pkf[7]: her frame in the stop's last record, pkw[6]: in a stop)
        if (ult_cext(own)->stopped) {
            a->pkw[6] = 1, a->pkf[7] = ult_cext(own)->frame;
            return;
        }
        if (a->pkw[6] && ult_cext(own)->frame > a->pkf[7]) a->frame += ult_cext(own)->frame - a->pkf[7] - a->rate;
        a->pkw[6] = 0;
        a->frame += a->rate;
        a->rate = ult_cext(own)->rate;   // (the next step is hers as this record has it: the run's squid steps 1.0 (the sub-script's set_rate), then 1.097 a frame, sp_inkling_m_grab_b 391 .. 393)
        f32 len = 0.0F;
        u32 fl = 0;
        bool got = ult_wpath_motion(ult_char(w, own), H("squid"), a->motion, NULL, &fl, &len);
        if (got && len > 0.0F && a->frame >= len) a->frame = (fl & 2) ? a->frame - len : len;   // (hi_fall loops: frame 19 -> 3 at 840 .. 844 of sp_inkling_ground)
        return;
    }
    if (rink_kind(e->art.kind)) {   // the ink on the floor: its life runs down (claim ult.inkling.roller-ink)
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) remove_weapon(w, e);
        return;
    }
    if (roller_kind(e->art.kind)) {   // claim ult.inkling.roller
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
        a->frozen = 0;
        if (ult_cext(own)->stopped && ult_cext(own)->stopped_by_hit) { a->frozen = 1; return; }   // (its rider's hit stop: the Roller stands still with it; its own hitlag reads 0)
        if (a->pkw[7] == (s32)w->tick) return;   // (a status or motion of the fighter's changed it this frame: its frame 0)
        f32 was = a->frame, len = 0.0F;
        u32 fl = 0;
        a->frame += a->rate;
        (void)ult_wpath_motion(ult_char(w, own), H("roller"), a->motion, NULL, &fl, &len);
        if (len > 0.0F && a->frame >= len) {
            if (a->status == ULT_WS_ROLLER_END) { remove_weapon(w, e); return; }   // (END's loop: the motion is over)
            if (fl & 2) a->frame -= len;
            else a->frame = len;
        }
        if (a->pkw[4]) a->pkw[5]++;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (sbomb_kind(e->art.kind)) {   // claim ult.inkling.splatbomb
        f32 was = a->frame;
        a->frame += a->rate;
        if (a->status == ULT_WS_SB_HAVE) return;   // (held: its motion plays, its life waits)
        if (a->status == ULT_WS_SB_THROWN) {
            a->life--;   // (the weapon's life counts down every frame, past 0 until the status changes)
            e->art.life = (f32)a->life;
            if (a->frame >= 60.0F) a->frame -= 60.0F;   // (the loop motion is 60 frames long: read off the trace)
            else if (a->frame < 0.0F) a->frame += 60.0F;
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        if (a->status == ULT_WS_SB_EXPLODE) {
            // ref: EXPLODE's loop (+0x3fa80): the attack takes FLOAT_ATTACK each frame; from its second frame the weapon ends with the script's attack (clear_all), or after 20 frames
            bool on = false;
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = a->pkf[1], on = true;
            if ((a->status_frame >= 2 && !on) || a->status_frame > 20) remove_weapon(w, e);
        }
        return;
    }
    if (t1_kind(e->art.kind)) { t1_act(w, e); return; }
    if (xart_kind(e->art.kind)) { xart_act(w, e); return; }
    if (illusion_kind(e->art.kind)) {
        // ref: fn_27e30 (the loop: INT_LIFE counts down, below 0 the weapon is told to die): the first follows the owner's place as it stood when this frame began; the shadow plays the
        // first's path two ticks late (claim ult.fox.illusion)
        f32 was = a->frame;
        a->frame += a->rate;
        e->situation = SM_AIR;
        if (a->pkw[1]) {
            const Entity *first = ill_first(w, e);
            if (first) e->posture.pos.x = ult_cart(first)->pkf[(w->tick - 2) & 3], e->posture.pos.y = ult_cart(first)->pkf[4 + ((w->tick - 2) & 3)];
        } else {
            Entity *own = world_entity(w, e->art.spawner);
            if (!own || own->kind != SM_KIND_FIGHTER) { remove_weapon(w, e); return; }
            e->posture.pos.x = own->posture.pos.x, e->posture.pos.y = own->posture.pos.y;
            a->pkf[w->tick & 3] = e->posture.pos.x;
            a->pkf[4 + (w->tick & 3)] = e->posture.pos.y;
        }
        if (--a->pkw[0] <= 0) { remove_weapon(w, e); return; }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (ball_kind(e->art.kind)) { ball_act(w, e); return; }
    if (flash_kind(e->art.kind)) { flash_act(w, e); return; }
    if (tome_kind(e->art.kind)) { tome_act(w, e); return; }
    if (gordo_kind(e->art.kind)) { gordo_act(w, e); return; }
    if (boom_kind(e->art.kind)) {
        a->frame += a->rate;
        if (a->status == ULT_WS_BOOM_HAVED) {
            // ref: HAVED exec (+0x21270): once the founder's motion is none of special_s1 / special_s2 (and the air ones) the boomerang takes itself away
            Entity *own = world_entity(w, e->art.spawner);
            if (own && own->kind == SM_KIND_FIGHTER) {
                const UltMotionDef *m = ult_motion_def(w, own, ult_cext(own)->motion);
                u64 k = m ? m->kind : 0;
                if (k != H("special_s1") && k != H("special_s2") && k != H("special_air_s1") && k != H("special_air_s2")) remove_weapon(w, e);
            }
            return;
        }
        if (--a->pkw[0] <= 0) { remove_weapon(w, e); return; }   // (the life: FLY's and TURN's substatus)
        script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
        return;
    }
    if (hmissile_kind(e->art.kind)) {
        if (a->status == ULT_WS_HMISSILE_BURST) {   // (the record of its hit shows the burst; it is gone the next)
            remove_weapon(w, e);
            return;
        }
        a->frame += a->rate;
        if (a->frame >= 28.0F) a->frame -= 28.0F;   // (the homing motion loops at 28)
        script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
        return;
    }
    if ((ylb_kind(e->art.kind) || (tbomb_kind(e->art.kind) && a->status == ULT_WS_BOMB_HOLD)) && ylb_act(w, e)) return;   // (Toon Link's held bomb: ult.toonlink.bomb-hold)
    if (bomb_kind(e->art.kind) && a->status == ULT_WS_BOMB_EXPLODE) {   // (the record of the explosion is its only one; the Remote Bomb's blast shows a second: sp_link_bomb_hold 773)
        if (a->pkw[4] == 2) { a->pkw[4] = 0; a->frame = 1.0F; a->speed[0] = a->speed[1] = 0.0F; return; }
        remove_weapon(w, e);
        return;
    }
    if (bomb_kind(e->art.kind) && a->pkw[4] && !ylb_kind(e->art.kind)) {   // a bomb the Remote Bomb set off: its fuse runs twice as fast from 0 (ult_article_detonate; claim ult.link.bomb-blast)
        a->frame += 2.0F;
        if (a->frame >= 22.0F) { set_status(w, e, ULT_WS_BOMB_EXPLODE); a->frame = 0.0F; a->pkw[4] = 2; }
        return;
    }
    if (bomb_kind(e->art.kind)) {   // its motion plays all the while (the trace's anim_frame counts on from the throw, through the rest); no life runs out within the traces (linkbomb_limit_frame 1800)
        // at linkbomb_limit_frame after the generate it goes off by itself, held, thrown or at rest, with the Remote Bomb's blast (Young Link's holds the same rule,
        // ult_article_tier4.inc ylb_act). Without it a bomb left on the stage lay there for the match (the fuzzer's obj_long_lived / obj_stuck). Claim ult.link.bomb-limit
        const u32 made = a->status == ULT_WS_BOMB_HOLD ? a->born : (u32)a->pkw[3];   // (the throw keeps the tick it was made in pkw[3]: sp_link_bomb_limit, made 317, thrown 387, blast 2116)
        if (e->art.kind == ULT_WK_LINK_BOMB && (s32)(w->tick - made) >= (s32)ult_vl(w, e, "param_linkbomb", "linkbomb_limit_frame") - 1) {
            a->pkw[4] = 1;
            set_status(w, e, ULT_WS_BOMB_EXPLODE);
            a->frame = 0.0F;
            a->pkw[4] = 2;
            return;
        }
        a->frame += a->rate;
        return;
    }
    if (blade_kind(e->art.kind) && (a->status == ULT_WS_BLADE_STICK || a->status == ULT_WS_BLADE_LOST || a->pkw[6] >= 3)) {
        // stuck in the floor: stick_life records, the last one LOST, then gone (sp_rockman_bladedir 780 / 939 / 940); its owner's next special sends it to LOST seven records on (ult_blade_recall, 621 / 628)
        if (a->status == ULT_WS_BLADE_LOST) { remove_weapon(w, e); return; }
        a->frame += a->rate;   // (its stick motion plays: anim_frame 0, 1, ... 158)
        if (a->pkw[6] == 3 && --a->pkw[5] > 0) return;
        if (a->pkw[6] == 3 || --a->life <= 1) { a->pkw[6] = 0; set_status(w, e, ULT_WS_BLADE_LOST); e->situation = SM_AIR; }   // (LOST reads off the ground: 628)
        e->art.life = 0.0F;
        return;
    }
    if (held_kind(e->art.kind) && hold_status(e->art.kind, a->status)) {   // held on the bow: its motion plays, its life waits
        a->frame += a->rate;
        return;
    }
    if (e->art.kind == ULT_WK_MARIOD_DRCAPSULE && a->status == ULT_WS_CAP_HAVED) {
        // HAVED's main loop does nothing and its pre resets the kinetics: the motion plays on the hand, the life stands (claim ult.mariod.taunt-capsule). The
        // script's remove_exist on frame 78 ends it; a taunt left early leaves nothing in the hand (the game's own rule for that is not read: a guess)
        const Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != UST_APPEAL) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        cap_haved_place(w, e);
        return;
    }
    // ref: lua2cpp_fox +0x12B0 (FLY's substatus): the life counts down; at 0 the weapon goes
    // (notify_event_msc_cmd 0x199c462b5d)
    if (smissile_kind(e->art.kind)) {
        // the speeds follow the frame in the status: READY slows linearly to 0 at s_acc_f, STRAIGHT gains s_acc_x a frame along the heading s_rot degrees up, to s_spd_x_max
        if (a->status == ULT_WS_MISSILE_EXPLODE) {   // (the record of its hit shows the explosion; it is gone the next)
            remove_weapon(w, e);
            return;
        }
        a->frame += a->rate;
        f32 af = ult_vl(w, e, "param_supermissile", "s_acc_f");
        if (a->status == ULT_WS_MISSILE_READY) {
            if ((f32)a->status_frame >= af) {
                set_status(w, e, ULT_WS_MISSILE_STRAIGHT);
                a->speed[0] = a->speed[1] = 0.0F;
                a->fresh = 0;
                a->hitlag = 0;
                return;
            }
            f32 k = 1.0F - (f32)a->status_frame / af;
            a->speed[0] = a->lerp * k;
            a->speed[1] = a->pkf[0] * k;
        } else {
            if (a->frame >= 28.0F) a->frame -= 28.0F;   // (the straight motion loops at 28)
            f32 sp = ult_vl(w, e, "param_supermissile", "s_acc_x") * (f32)a->status_frame, mx = ult_vl(w, e, "param_supermissile", "s_spd_x_max"), sn, cs;
            if (sp > mx) sp = mx;
            ult_sincos(ult_vl(w, e, "param_supermissile", "s_rot") * (ULT_PI / 180.0F), &sn, &cs);
            a->speed[0] = (f32)e->posture.facing * sp * cs;
            a->speed[1] = sp * sn;
        }
        script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
        return;
    }
    if (ink_kind(e->art.kind) && a->touched_hit) { remove_weapon(w, e); return; }
    a->life--;
    e->art.life = (f32)a->life;
    if (a->life <= 0 && !jolt_kind(e->art.kind)) {   // (the jolt goes when it lands with its life out: ult_article_collide)
        remove_weapon(w, e);
        return;
    }
    // the motion and its game script
    a->frame += a->rate;
    {
        const UltWeaponDef *wd = weapon_def(e->art.kind);
        if (wd && wd->loop > 0.0F && a->frame >= wd->loop) a->frame -= wd->loop;   // (sp_luigi_neutral: anim_frame 11 then 0)
    }
    // (a weapon's game script runs a frame behind the fighters': Mario's fireball changes its hitbox on the record whose anim_frame is the script's frame(5.0),
    // where a fighter's act shows one frame before; claim ult.article.script-clock)
    script_step(w, e, &e->scripts[0], a->rate, a->frame - a->rate);
}

// The homing missile's steering (claim ult.samus.missile-homing): each frame, toward the nearest fighter's first hurtbox's far end point (its capsule's b end, on the pose of this
// frame: sp_samus_missile_n's 40 turn decisions fit it in 39 and a fixed point on the dummy in 26), the heading turns by h_angle degrees when the bearing is more than
// h_angleplay off, at most h_anglemax from where it started; it flies at h_spd along the heading.
static void hmissile_steer(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    Entity *tg = NULL;
    f32 best = 1e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f == own || f->game != SM_GAME_ULTIMATE) continue;
        f32 d = sm_absf(f->posture.pos.x - e->posture.pos.x) + sm_absf(f->posture.pos.y - e->posture.pos.y);
        if (d < best) best = d, tg = f;
    }
    Vec3 t;
    if (tg && a->pkw[2] < (s32)ult_vl(w, e, hm_pg(e), "h_homingf") + 1 && ult_hurt_end_point(w, tg, 0, &t)) {   // (h_homingf: the updates it steers for; untraced in a hit)
        f32 th = ult_atan2(t.y - e->posture.pos.y, t.x - e->posture.pos.x) * (180.0F / ULT_PI);
        f32 diff = th - a->pkf[0];
        while (diff > 180.0F) diff -= 360.0F;
        while (diff <= -180.0F) diff += 360.0F;
        // (a target outside the cone of h_anglemax round the launch heading is not homed on: Fox behind the air Missile, sp_samusd_air2 848, flies straight; claim ult.samus.missile-cone)
        f32 off = th - a->pkf[1];
        while (off > 180.0F) off -= 360.0F;
        while (off <= -180.0F) off += 360.0F;
        if (sm_absf(diff) > ult_vl(w, e, hm_pg(e), "h_angleplay") && sm_absf(off) <= ult_vl(w, e, hm_pg(e), "h_anglemax")) {
            f32 h = a->pkf[0] + (diff > 0.0F ? 1.0F : -1.0F) * ult_vl(w, e, hm_pg(e), "h_angle");
            f32 dev = h - a->pkf[1];
            while (dev > 180.0F) dev -= 360.0F;
            while (dev <= -180.0F) dev += 360.0F;
            if (sm_absf(dev) <= ult_vl(w, e, hm_pg(e), "h_anglemax")) {
                a->pkf[0] = h;
                if (a->pkf[0] > 180.0F) a->pkf[0] -= 360.0F;
                if (a->pkf[0] <= -180.0F) a->pkf[0] += 360.0F;
            }
        }
    }
    f32 sn, cs;
    ult_sincos(a->pkf[0] * (ULT_PI / 180.0F), &sn, &cs);
    // after h_homingf + 2 updates the homing is over and the speed falls by h_spdmul a tick while it is above h_spdmin (it stops slowing on the first step that goes under it: 1.15 x 0.95^n down
    // to 0.3916 at 955, sp_samusd_air2 935 .. 965; claim ult.samus.missile-slow)
    f32 sp = a->pkf[2];
    if (++a->pkw[2] >= (s32)ult_vl(w, e, hm_pg(e), "h_homingf") + 2 && sp > ult_vl(w, e, hm_pg(e), "h_spdmin")) sp *= ult_vl(w, e, hm_pg(e), "h_spdmul");
    a->pkf[2] = sp;
    a->speed[0] = sp * cs;
    a->speed[1] = sp * sn;
}

// The boomerang's frame (claim ult.link.boomerang): FLY slows along its heading by accel a frame; TURN (TURN exec, +0x21480) steers the heading at the owner's waist by at most
// turn_angle degrees while FOLLOW_FRAME lasts (it ends at turn_follow_dist x 10 flown), and the speed grows by accel up to speed_max x speed_mul
static void boom_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 acc = ult_vl(w, e, "param_boomerang", "accel"), sn, cs;
    if (a->status == ULT_WS_BOOM_FLY) {
        f32 sp = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]) - acc;
        if (sp < 0.0F) sp = 0.0F;
        ult_sincos(a->pkf[0] * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = cs * sp;
        a->speed[1] = sn * sp;
    } else if (a->status == ULT_WS_BOOM_TURN) {
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER && a->pkw[1] > 0) {
            const UltChar *oc = ult_char(w, own);
            Mat43 m[SM_MAX_BONES];
            u32 nb = ult_pose_world(w, own, m);
            for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
                if (oc->bone_hash[b] != H("waist")) continue;
                f32 th = ult_atan2(m[b].m[3][1] - e->posture.pos.y, m[b].m[3][0] - e->posture.pos.x) * (180.0F / ULT_PI);
                f32 d = th - a->pkf[0];
                while (d > 180.0F) d -= 360.0F;
                while (d <= -180.0F) d += 360.0F;
                f32 tl = ult_vl(w, e, "param_boomerang", "turn_angle");
                if (d > tl) d = tl;
                if (d < -tl) d = -tl;
                a->pkf[0] += d;
                break;
            }
            a->pkw[1]--;
        }
        f32 sp = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]) + acc, mx = ult_vl(w, e, "param_boomerang", "speed_max") * ult_vl(w, e, "param_boomerang", "speed_mul");
        if (sp > mx) sp = mx;
        ult_sincos(a->pkf[0] * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = cs * sp;
        a->speed[1] = sn * sp;
        a->pkf[1] += sp;
        if (ult_vl(w, e, "param_boomerang", "turn_follow_dist") * 10.0F <= a->pkf[1]) a->pkw[1] = 0;
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void article_move(World *w, Entity *e);

// The weapon's move, then the turn its own code gives its model (Posture rot z; ult_art_turn.c)
void ult_article_move(World *w, Entity *e)
{
    const f32 x0 = e->posture.pos.x;
    article_move(w, e);
    const UltArticle *a = ult_cart(e);
    if (!a->ended && !a->pending && !a->frozen) ult_art_turn_step(w, e, e->posture.pos.x - x0);
}

static void article_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (ball_kind(e->art.kind) && a->pkw[3] && !a->ended) ball_recoil(w, e);   // (after the fighters have moved)
    if (e->art.kind == ULT_WK_MARIOD_DRCAPSULE && a->status == ULT_WS_CAP_HAVED) return;   // (held: WEAPON_KINETIC_TYPE_RESET)
    if (boom_kind(e->art.kind) && !a->ended && !a->fresh && !a->pending && !a->frozen) {
        if (a->status != ULT_WS_BOOM_HAVED) boom_move(w, e);
        return;
    }
    if (sbomb_kind(e->art.kind) && !a->ended && !a->fresh && !a->pending && !a->frozen) {
        // ref: THROWN's kinetic energy (+0x3ef70: accel (0, -accel_y), limit (100, 100); the loop limits the fall to max_speed_y): the speed gains the accel, then moves it; EXPLODE
        // keeps the speed it had (claim ult.inkling.splatbomb)
        if (a->status == ULT_WS_SB_THROWN && (a->pkw[1] & 2)) {   // (landed: no fall, and the blast keeps the 0 it had, sp_inkling_r6_bombhold 828)
            a->speed[0] = a->speed[1] = 0.0F;
        } else if (a->status == ULT_WS_SB_THROWN) {
            f32 lim = a->speed[1] <= 0.0F ? ult_vl(w, e, "param_splashbomb", "max_speed_y") : 100.0F;
            a->speed[1] -= ult_vl(w, e, "param_splashbomb", "accel_y");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
        } else if (a->status != ULT_WS_SB_EXPLODE) {
            return;
        }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (hmissile_kind(e->art.kind) && !a->ended && !a->fresh && !a->pending && !a->frozen) {
        if (a->status != ULT_WS_HMISSILE_HOMING) return;
        hmissile_steer(w, e);
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }

    if (a->ended || a->fresh || a->pending || a->frozen) return;
    if (blade_kind(e->art.kind) && a->pkw[6] == 1 && a->status == ULT_WS_BLADE_HOLD) {   // a picked-up blade rides its holder's hand; lost when the holder is hit (as the bomb: divergence ult.item.drop)
        Entity *own = pk_holder(w, e);
        s32 st = own ? ult_cext(own)->status : UST_DEAD;
        if ((st >= UST_DAMAGE && st <= UST_DAMAGE_FALL) || st == UST_DEAD || st == UST_STANDBY || st == UST_REBIRTH) {
            if (own) ult_ext(own)->holds_item = 0;
            remove_weapon(w, e);
            return;
        }
        pk_hold_place(w, e, own);
        return;
    }
    if (blade_kind(e->art.kind) && (a->status == ULT_WS_BLADE_STICK || a->status == ULT_WS_BLADE_LOST)) return;
    if (ult_pkobj_kind(e->art.kind)) { ult_pkobj_move(w, e); return; }
    if (t1_kind(e->art.kind)) { t1_move(w, e); return; }
    if (xart_kind(e->art.kind)) { xart_move(w, e); return; }
    if (gordo_kind(e->art.kind)) { gordo_move(w, e); return; }
    if (bomb_kind(e->art.kind)) {
        // the thrown bomb (claim ult.link.bomb-flight): gravity 0.07 a frame, the air slowing the sideways speed by 0.01 to nothing; a bounce found last frame hands its speed on first; the
        // landing takes two frames (a stop, then the rest state with a frame of the fall's 0.07)
        if (a->status == ULT_WS_BOMB_HOLD) {
            // (a held item is lost when its holder is hit or leaves the stage: untraced, the bomb simply goes; divergence ult.item.drop)
            Entity *own = pk_holder(w, e);
            if (!own) own = world_entity(w, e->art.spawner);
            if (own && own->kind == SM_KIND_FIGHTER) {
                s32 st = ult_cext(own)->status;
                if ((st >= UST_DAMAGE && st <= UST_DAMAGE_FALL) || st == UST_DEAD || st == UST_STANDBY || st == UST_REBIRTH) {
                    remove_weapon(w, e);
                    ult_ext(own)->holds_item = 0;
                    return;
                }
            }
            bomb_hold_place(w, e);
            return;
        }
        if (a->pkw[0] == 2) { a->speed[0] = a->speed[1] = 0.0F; e->situation = SM_AIR; a->pkw[0] = 3; return; }
        if (a->pkw[0] == 3) { set_status(w, e, ULT_WS_BOMB_LAND); a->pkw[0] = 4; return; }
        if (a->pkw[0] == 4) { a->speed[0] = a->speed[1] = 0.0F; return; }
        if (a->pkw[0] == 1) { a->speed[0] = a->pkf[0]; a->speed[1] = a->pkf[1]; a->pkw[0] = 0; }
        if (a->status == ULT_WS_BOMB_EXPLODE) return;
        if (tbomb_kind(e->art.kind) || ylb_kind(e->art.kind)) {
            a->speed[1] -= 0.049F;   // (Toon Link's: a gentler fall and no air drag, sp_toonlink_bomb: vy 0.4716, 0.4226 ..., vx -1.6983 all through)
            if (ylb_kind(e->art.kind) && a->speed[1] < -2.3F) a->speed[1] = -2.3F;   // (Young Link's falls no faster than Link's: -2.3 from 713 of pt_younglink_bomb_up, thrown straight up; claim ult.link.bomb-fall-limit)
        } else {
            a->speed[1] -= 0.07F;
            if (a->speed[1] < -2.3F) a->speed[1] = -2.3F;   // (the fall speed limit of the thrown bomb: -2.3 from 462 of sp_link_bomb_up, the bomb thrown straight up; claim ult.link.bomb-fall-limit)
            a->speed[0] = a->speed[0] > 0.01F ? a->speed[0] - 0.01F : a->speed[0] < -0.01F ? a->speed[0] + 0.01F : 0.0F;
        }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (e->art.kind == ULT_WK_TMPL_SHOT) a->speed[1] -= a->grav;
    if (shot_kind(e->art.kind)) {
        // the fall: gravity_accel a frame. (gravity_acl_max is not a limit on the speed: Dr. Mario's capsule, 1.0 there, falls past -1.45 in sp_mariod_neutral,
        // -0.1 a frame to the floor; claim ult.article.bounce-shot)
        const UltWeaponDef *d = weapon_def(e->art.kind);
        a->speed[1] -= ult_vl(w, e, d->params, "gravity_accel");
        // a bouncing shot that falls under the blast zone's floor is gone on that very move (Dr. Mario's capsule thrown from the right edge: listed to y -138.07, gone at -143.5 with 6 ticks
        // of life left; sp_mariod_down_edge 479; claim ult.article.shot-blast-bottom)
        const Stage *bst = world_stage(w);
        if (bst && e->posture.pos.y + a->speed[1] < bst->blast.bottom) { remove_weapon(w, e); return; }
    }
    if (larrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_FLY) {   // (accel_y toward accel_y_charge_max by the charge)
        f32 ay = ult_vl(w, e, "param_bowarrow", "accel_y"), ay1 = ult_vl(w, e, "param_bowarrow", "accel_y_charge_max");
        a->speed[1] -= ay + (ay1 - ay) * a->lerp;
    }
    if (arrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_FLY && !a->fresh && (a->speed[0] != 0.0F || a->speed[1] != 0.0F)) {
        // the owner steers the flying arrow: its direction turns by param_bowarrow control_angle x the stick's height of the tick before, a tick, the speed kept (Pit 4 degrees, Dark Pit 0.6;
        // sp_pit_steer 362 .. 391: 1.9667 degrees a tick at the stick 0.4917; claim ult.pit.arrow-steer)
        const Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) {
            f32 dl = ult_vl(w, e, "param_bowarrow", "control_angle") * ult_cext(own)->pad.stick[1] * (ULT_PI / 180.0F);
            if (dl != 0.0F) {
                f32 sn, cs, lr = (f32)e->posture.facing, fx = lr * a->speed[0];
                ult_sincos(dl, &sn, &cs);
                a->speed[0] = lr * (fx * cs - a->speed[1] * sn);
                a->speed[1] = fx * sn + a->speed[1] * cs;
            }
        }
    }
    if (ink_kind(e->art.kind)) {   // the fall accel_y a frame, at most max_speed_y down (FLY's loop sets the stable and limit speed when it falls; claim ult.inkling.ink-bullet)
        a->speed[1] -= ult_vl(w, e, "param_inkbullet", "accel_y");
        f32 my = ult_vl(w, e, "param_inkbullet", "max_speed_y");
        if (a->speed[1] < -my) a->speed[1] = -my;
    }
    if (needle_kind(e->art.kind) && a->status == ULT_WS_NEEDLE_JUMP) a->speed[1] -= 0.14F;   // (the hop's gravity, sp_sheik_needle: 2.4, 2.26, 2.12 ...; claim ult.sheik.needle-hop)
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// GroundModule::is_touch on the weapon's rhombus (vl.prc map_collision_blaster_bullet: up, down,
// half_width): does a stage line cross it? The FLY loop's first 6 frames look only the way it flies
// (the lua passes a side mask by its facing); from then on, all round.
static bool seg_cross(f32 ax, f32 ay, f32 bx, f32 by, f32 cx, f32 cy, f32 dx, f32 dy)
{
    f32 d1 = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    f32 d2 = (bx - ax) * (dy - ay) - (by - ay) * (dx - ax);
    f32 d3 = (dx - cx) * (ay - cy) - (dy - cy) * (ax - cx);
    f32 d4 = (dx - cx) * (by - cy) - (dy - cy) * (bx - cx);
    return ((d1 > 0.0F) != (d2 > 0.0F)) && ((d3 > 0.0F) != (d4 > 0.0F));
}

static bool rhombus_touch(World *w, const Entity *e, f32 up, f32 down, f32 half, s32 side)
{
    const Stage *st0 = world_stage(w);
    if (!st0) return false;
    Stage live = world_stage_view(w);   // the runtime pieces as they are now (sm_piece.h)
    f32 px = e->posture.pos.x, py = e->posture.pos.y;
    // the rhombus: top, right, bottom, left
    f32 rx[4] = { px, px + half, px, px - half }, ry[4] = { py + up, py, py + down, py };
    for (s32 i = 0; i < st0->nlines; i++) {
        const Stage *st = st0;
        if (!stage_line_own(st0, i)) {
            if (!stage_line_on(&live, i)) continue;
            st = &live;
        }
        const StageLine *ln = &st->lines[i];
        for (s32 k = 0; k + 1 < ln->nverts; k++) {
            Vec2 a = stage_line_vert(st, i, k), b = stage_line_vert(st, i, k + 1);
            if (side && ((side > 0 && a.x < px && b.x < px) || (side < 0 && a.x > px && b.x > px))) continue;
            for (int q = 0; q < 4; q++)
                if (seg_cross(a.x, a.y, b.x, b.y, rx[q], ry[q], rx[(q + 1) & 3], ry[(q + 1) & 3])) return true;
        }
    }
    return false;
}

// ref: the Roller's attacks need the fighter's speed (the work float its status code keeps after this frame's main) over param_special_s enable_attack_speed_x and hit harder with it, up to
// attack_mul_on_max_speed_x at the run's top speed (read off sp_inkling_roller: x 1.78667 at 1.744; the attacks are gone from 0.7872 and come back with the speed); claim ult.inkling.roller
static void roller_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->fresh = 0;
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || a->frozen) return;
    f32 sx = 0.0F;
    (void)ult_wk_get_float(ult_cext(own), 0x01000007u, &sx);   // STATUS_SPECIAL_S_WORK_FLOAT_SPEED_X
    f32 en = ult_vl(w, own, "param_special_s", "enable_attack_speed_x"), mx = ult_vl(w, own, "param_special_s", "attack_mul_on_max_speed_x"), top = ult_vl(w, own, "param_special_s", "max_run_speed_x_on_ground");
    if (sx < en) {
        hitbox_clear_all(&e->hit);
        a->pkw[6] = 1;
    } else if (a->pkw[6]) {
        a->pkw[6] = 0;
        u64 script = 0;
        if (ult_wpath_motion(ult_char(w, own), H("roller"), a->motion, &script, NULL, NULL)) {
            f32 keep = a->frame;
            ult_article_motion(w, e, "inkling_roller", script);
            a->frame = keep;
            script_step(w, e, &e->scripts[0], a->rate, keep - a->rate);
        }
    }
    f32 mul = top > en ? 1.0F + (mx - 1.0F) * (sx - en) / (top - en) : 1.0F;
    a->power_mul = mul < 1.0F ? 1.0F : mul > mx ? mx : mul;
}

// ref: lua2cpp_inkling inkling_splashbomb THROWN's main loop (+0x41090): the life's end raises FLAG_EXPLODE (the next frame's loop changes to EXPLODE); a fall onto the floor (the circle of
// map_collision_splashbomb: radius 1.5, resting on the 0.01 ground margin) reflects the speed (x speed_x_mul_after_bound, y speed_y_mul_after_bound, at least min_speed_y_after_bound) when it
// is over no_bound_speed, the motion's rate turning by motion_speed_mul_after_bound; slower, it lands (unverified: the traces bounce once). Claim ult.inkling.splatbomb
static void sbomb_loop(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const char *pm = "param_splashbomb";
    if (a->pkw[1] & 1) { set_status(w, e, ULT_WS_SB_EXPLODE); return; }
    f32 fd = 0.0F;
    bool touch = false;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 3.0F }, &fd) >= 0) {
        f32 rest = e->posture.pos.y + 3.0F + fd + 1.5F + 0.01F;
        if (e->posture.pos.y < rest) { e->posture.pos.y = rest; touch = true; }
    }
    e->situation = SM_AIR;
    if (a->life <= 0) { a->pkw[1] |= 1; return; }
    // game_loop's SEARCH (radius 1.8, HIT_STATUS_MASK_NI) finding a fighter other than its owner raises FLAG_EXPLODE: the next frame's loop explodes (sp_inkling_r6_bombhold: EXPLODE's record
    // at 383, the blast's 18.9 there; the damage-0 box of radius 3 touched Fox two records earlier, at 381, and does not set it off; claim ult.inkling.splatbomb-touch)
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE || f == world_entity(w, e->art.spawner) || !ult_cext(f)->in_play) continue;
        for (u32 k = 0; k < f->hit.body.nhurt && k < SM_HURTBOXES; k++) {
            const Hurtbox *hu = &f->hit.hurt[k];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state >= SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(e->posture.pos, e->posture.pos, 1.8F, hu->wa, hu->wb, hu->radius)) {   // (it stops where it found him: 382's record holds 381's place, speed 0)
                a->pkw[1] |= 1;
                a->speed[0] = a->speed[1] = 0.0F;
                return;
            }
        }
    }
    if (a->pkw[1] & 2) { a->speed[0] = a->speed[1] = 0.0F; e->situation = SM_GROUND; return; }   // landed (it stays on the ground: sp_inkling_r6_bombhold 811 on)
    if (!touch || a->speed[1] >= 0.0F) return;
    f32 vx = a->speed[0], vy = a->speed[1], len = sm_sqrtf(vx * vx + vy * vy), nb = ult_vl(w, e, pm, "no_bound_speed");
    if (!(nb < len)) {   // too slow to bound: it lands
        a->pkw[1] |= 2;
        a->speed[0] = a->speed[1] = 0.0F;
        e->situation = SM_GROUND;
        return;
    }
    f32 rx = vx, ry = -vy;   // (the reflection about the floor's normal (0, 1))
    f32 ny = ry * ult_vl(w, e, pm, "speed_y_mul_after_bound"), my = ult_vl(w, e, pm, "min_speed_y_after_bound");
    if (ny < my) ny = my;
    a->speed[0] = rx * ult_vl(w, e, pm, "speed_x_mul_after_bound");
    a->speed[1] = ny;
    f32 l200 = 1.0F;
    if (vx > 0.0F ? rx < 0.0F : (vx < 0.0F && rx > 0.0F)) l200 = -1.0F;
    a->rate = a->rate * ult_vl(w, e, pm, "motion_speed_mul_after_bound") * l200;
    a->pkw[0]++;
    {   // (THROWN's loop plays se_inkling_special_l02 on each bound: sp_inkling_splashbomb 397 / 637, sp_inkling_bomb_hit 443 / 637; PB-U-WLUA, an emit only)
        u64 h = ult_h40("se_inkling_special_l02");
        u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
        sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
    }
}

// linkbomb_is_explode_when_hit_fighter: a thrown Toon Link / Young Link bomb goes off when a fighter's hurtbox comes within 5.5 of its centre (a sphere against the hurtbox capsules: the gap was 6.49 at 427
// and 4.88 at 428 of sp_younglink_bomb; one thrown straight down at his feet explodes in its own record, so there is no arming delay; claim ult.younglink.bomb-thrown). True when it went off.
static bool bomb_proximity(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!(tbomb_kind(e->art.kind) || ylb_kind(e->art.kind)) || a->status != ULT_WS_BOMB_THROWN || a->frozen) return false;
    if (ult_vl(w, e, ylb_kind(e->art.kind) ? "param_linkbomb" : "param_toonlinkbomb", ylb_kind(e->art.kind) ? "linkbomb_is_explode_when_hit_fighter" : "toonlinkbomb_is_explode_when_hit_fighter") == 0.0F) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE || !ult_cext(f)->in_play || ult_body_status(f) >= 2) continue;
        if (f == world_entity(w, e->art.spawner) && !a->pkw[1] && w->tick - a->born < 5) continue;   // (its owner's hand is in reach of a bomb thrown forward: he counts five ticks later, at once for the one dropped at his feet)
        for (u32 k = 0; k < f->hit.body.nhurt && k < SM_HURTBOXES; k++) {
            const Hurtbox *hu = &f->hit.hurt[k];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state >= SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(e->posture.pos, e->posture.pos, 5.5F, hu->wa, hu->wb, hu->radius)) {
                f32 fd = 0.0F, rest;   // (its fall that tick may have sunk it into the floor as well: it stands on it, sp_younglink_bomb 428 at 1.66)
                if (a->speed[1] <= 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 3.0F }, &fd) >= 0 &&
                    e->posture.pos.y < (rest = e->posture.pos.y + 3.0F + fd + ult_vl(w, e, ylb_kind(e->art.kind) ? "param_linkbomb" : "param_toonlinkbomb", ylb_kind(e->art.kind) ? "linkbomb_scale_mul" : "toonlinkbomb_scale_mul") * 1.65F + 0.01F))
                    e->posture.pos.y = rest;
                set_status(w, e, ULT_WS_BOMB_EXPLODE);
                return true;
            }
        }
    }
    return false;
}

void ult_article_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended || a->pending) return;
    if (e->art.kind == ULT_WK_GW_OIL) { a->fresh = 0; return; }
    if (e->art.kind == ULT_WK_MURABITO_HELMET) {   // (R10-U-CHARS: on the head joint after the fighter's move from its first record, ult_article_tier1.inc mhelmet_place)
        a->fresh = 0;
        mhelmet_place(w, e);
        return;
    }   // (Oil Panic's oil rides its thrower, no ground of its own: ult_ft_gamewatch_art.inc)
    if (ult_pkobj_kind(e->art.kind)) { ult_pkobj_collide(w, e); return; }
    if (roller_kind(e->art.kind)) { roller_collide(w, e); return; }
    if (e->art.kind == ULT_WK_MARIOD_DRCAPSULE && a->status == ULT_WS_CAP_HAVED) return;   // (held: SITUATION_KIND_NONE, GROUND_CORRECT_KIND_NONE)
    if (a->fresh) {
        a->fresh = 0;
        if (jolt_kind(e->art.kind)) return;   // (placed where the ball made it)
        if (bullet_kind(e->art.kind)) bullet_place(w, e);
        else if (needle_kind(e->art.kind)) needle_place(w, e);
        else if (ink_kind(e->art.kind)) ink_place(w, e);
        else if (shot_kind(e->art.kind)) shot_place(w, e);
        else if (gwat_kind(e->art.kind)) gwat_fresh(w, e);
        else if ((tbomb_kind(e->art.kind) || ylb_kind(e->art.kind)) && bomb_proximity(w, e)) return;   // (thrown at a fighter's feet: it goes off in its own record)
        else if (ball_kind(e->art.kind)) ball_fresh(w, e);
        else if (sbomb_kind(e->art.kind) && a->status == ULT_WS_SB_THROWN) {   // (the first record of the thrown bomb: her hand after her move of that tick, an air throw's
            Entity *own = world_entity(w, e->art.spawner);                       // fall in it: sp_inkling_air 824, 1.18 under the hand of the throw's call; claim ult.r10.splatbomb-release)
            if (own && own->kind == SM_KIND_FIGHTER) sbomb_hand_place(w, own, e);
        }
        else if (gshu_kind(e->art.kind) && a->status < ULT_WS_SHUR_SHOT) {   // (the first record of the shuriken on his hand: the pose of that tick)
            Entity *own = world_entity(w, e->art.spawner);
            Vec3 hj = e->posture.pos;
            if (own && ult_joint_world(w, own, H("havel"), &hj)) e->posture.pos.x = e->posture.pos_prev.x = hj.x, e->posture.pos.y = e->posture.pos_prev.y = hj.y;
            if (own) e->posture.pos.z = e->posture.pos_prev.z = own->posture.pos.z + 1.8273F * (f32)own->posture.facing;   // (the owner's z of that tick rides in: a dash's jostle z, sp_gekkouga_charge 337: 0.2 - 1.8273)
        }
        else if (e->art.kind == ULT_WK_SIMON_AXE || e->art.kind == ULT_WK_RICHTER_AXE || e->art.kind == ULT_WK_SIMON_CROSS || e->art.kind == ULT_WK_RICHTER_CROSS) ult_sx_fresh(w, e);
        else if (olm_kind(e->art.kind) && a->status == ULT_PK_FLY) olm_collide(w, e);   // (a Pikmin thrown at a foe within its search sphere clings in the record of the release: sp_pikmin_colors 865, ult.pikmin.search)
        else if (pel_kind(e->art.kind)) pel_collide(w, e);   // (the pellet rides the owner of that tick: ult_ft_pacman_art.inc)
        else if (prp_kind(e->art.kind)) prp_collide(w, e);   // (a prop's record of the generate shows the owner's pose of that tick)
        else if (hyd_kind(e->art.kind) || bunshin_kind(e->art.kind)) {   // the record of the generate shows it on the owner's place after that tick's move (sp_pacman_art 629, sp_elight_art 501)
            const Entity *own = world_entity(w, e->art.spawner);
            if (own) e->posture.pos = e->posture.pos_prev = own->posture.pos;
        }
        // (Link's bomb thrown down at his feet meets the floor in its own record: shown at its rest height with the throw's speed, bouncing from the next; sp_item_link_bomb_pickup 406)
        if (!(e->art.kind == ULT_WK_LINK_BOMB && a->status == ULT_WS_BOMB_THROWN && a->speed[1] < 0.0F)) return;
    }
    if (t1_kind(e->art.kind)) { t1_collide(w, e); return; }
    if (xart_kind(e->art.kind)) { xart_collide(w, e); return; }
    if (sbomb_kind(e->art.kind)) {
        if (a->status == ULT_WS_SB_THROWN && !a->frozen) sbomb_loop(w, e);
        return;
    }
    if (ball_kind(e->art.kind)) { ball_collide(w, e); return; }
    if (flash_kind(e->art.kind)) { flash_collide(w, e); return; }
    if (gordo_kind(e->art.kind)) { gordo_collide(w, e); return; }
    if (boom_kind(e->art.kind)) {
        if (a->status == ULT_WS_BOOM_FLY && !a->frozen) {
            // ref: FLY main loop (+0x27750): at or under speed_min x speed_mul, or after its hit once the stop is over (the weapon does not pierce), it turns back
            f32 sp = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
            if (a->touched_hit || !(sp > ult_vl(w, e, "param_boomerang", "speed_min") * ult_vl(w, e, "param_boomerang", "speed_mul"))) set_status(w, e, ULT_WS_BOOM_TURN);
        } else if (a->status == ULT_WS_BOOM_TURN && !a->frozen) {
            // ref: TURN main loop (+0x261f0): within 9 of the owner's link node (its waist) the owner is told (SEND_EVENT_PARENTS 0x170db96f9c) and the boomerang is HAVED
            // again; past turn_dist (turn_dist_flick when flicked) x 10 flown it goes. The owner takes the catch (SPECIAL_S2) from a plain stand
            Entity *own = world_entity(w, e->art.spawner);
            f32 lim = ult_vl(w, e, "param_boomerang", a->pkw[2] ? "turn_dist_flick" : "turn_dist") * 10.0F;
            bool caught = false;
            if (own && own->kind == SM_KIND_FIGHTER) {
                const UltChar *oc = ult_char(w, own);
                Mat43 m[SM_MAX_BONES];
                u32 nb = ult_pose_world(w, own, m);
                for (u32 b = 0; b < nb && b < oc->skel.njoints; b++) {
                    if (oc->bone_hash[b] != H("waist")) continue;
                    f32 dx = m[b].m[3][0] - e->posture.pos.x, dy = m[b].m[3][1] - e->posture.pos.y;
                    caught = sm_sqrtf(dx * dx + dy * dy) <= 9.0F;
                    break;
                }
            }
            if (caught && ult_cext(own)->status != UST_WAIT && ult_cext(own)->status != ULT_LINK_STATUS_SPECIAL_S2) {
                remove_weapon(w, e);   // (the owner is busy and takes no catch: the boomerang that reached him is gone at once, sp_younglink_boomhit 368; claim ult.younglink.boomerang-busy)
            } else if (caught) {
                hitbox_clear_all(&e->hit);
                set_status(w, e, ULT_WS_BOOM_HAVED);
                if (ult_cext(own)->status == UST_WAIT) ult_change_status(w, own, ULT_LINK_STATUS_SPECIAL_S2);
            } else if (a->pkf[1] >= lim) {
                remove_weapon(w, e);
            }
        }
        return;
    }
    if (hmissile_kind(e->art.kind)) {
        // ref: HOMING's main loop (+0x2eef0): the stage under it (Ground.is_touch on map_collision_missile's rhombus) or its life out bursts it
        if (a->status != ULT_WS_HMISSILE_HOMING || a->frozen) return;
        const char *mc = e->art.kind == ULT_WK_MIIGUNNER_MIIMISSILE ? "map_collision_miimissile" : "map_collision_missile";
        f32 up = ult_vl(w, e, mc, "up"), down = ult_vl(w, e, mc, "down"), half = ult_vl(w, e, mc, "half_width");
        if (--a->pkw[0] <= 0 || rhombus_touch(w, e, up, down, half, 0)) {
            if (a->pkw[0] > 0) { a->touched = 1; e->art.outcome |= SM_AOUT_STAGE; }
            set_status(w, e, ULT_WS_HMISSILE_BURST);
        }
        return;
    }
    if (blade_kind(e->art.kind)) {
        // a blade flying down into the floor sticks there (claim ult.rockman.blade-stick): it stops 1.81 over the floor (1.8102595 over FD's 0.0002595) on the record it would pass it, with no speed
        // and no attack, its motion "stick"; the thrown one at any angle (sp_rockman_bladedir 499 straight down, 780 forward-down)
        if (a->status != ULT_WS_BLADE_FLY || a->frozen || a->fresh || a->speed[1] >= 0.0F) return;
        f32 fd = 0.0F;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 3.0F }, &fd) < 0) return;
        f32 rest = e->posture.pos.y + 3.0F + fd + 1.81F;
        if (e->posture.pos.y >= rest) return;
        e->posture.pos.y = rest;
        a->speed[0] = a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        e->situation = SM_GROUND;
        hitbox_clear_all(&e->hit);
        set_status(w, e, ULT_WS_BLADE_STICK);
        a->motion = 0x54fbb2ad2ULL;   // stick
        a->frame = 0.0F;
        a->pkw[6] = 0;
        a->init_life = a->life = (s32)ult_vl(w, e, "param_metalblade", "stick_life");
        e->art.life = 0.0F;
        a->touched = 1;
        return;
    }
    if (bomb_kind(e->art.kind)) {
        if (bomb_proximity(w, e)) return;
        // the floor under the bomb (claim ult.link.bomb-flight): its collision radius is 1.65 x linkbomb_scale_mul (the rest height read off the trace: 2.2377595 over a floor at 0.0002595
        // with the 0.01 ground margin); a descending bomb that sinks below that rests on it this record, and next frame leaves with 0.9 of its sideways speed and 0.7 of its fall reversed
        // (linkbomb_landing_speed: a bounce of less than 0.5 lands it instead)
        if (a->status != ULT_WS_BOMB_THROWN || a->pkw[0] != 0 || a->frozen || a->speed[1] > 0.0F) return;
        f32 fd = 0.0F, r = ult_vl(w, e, tbomb_kind(e->art.kind) ? "param_toonlinkbomb" : "param_linkbomb", tbomb_kind(e->art.kind) ? "toonlinkbomb_scale_mul" : "linkbomb_scale_mul") * 1.65F;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 3.0F }, &fd) < 0) return;
        f32 rest = e->posture.pos.y + 3.0F + fd + r + 0.01F;
        if (e->posture.pos.y >= rest) return;
        e->posture.pos.y = rest;
        if (e->art.kind == ULT_WK_LINK_BOMB) {   // (each touch plays se_link_special_l04: the game's log of sp_link_bomb_up 473 / 518; claim ult.link.bomb-bound)
            u64 h = ult_h40("se_link_special_l04");
            u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
            sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
        }
        if (tbomb_kind(e->art.kind) || ylb_kind(e->art.kind)) {   // it explodes where it first touches the floor, this record (state 7 with its hitbox), and is gone the next
            set_status(w, e, ULT_WS_BOMB_EXPLODE);
            return;
        }
        f32 up = sm_absf(a->speed[1]) * 0.7F;
        // three regimes of the fall speed at the touch, read off four landings (claim ult.link.bomb-landing): under linkbomb_landing_speed (0.5) it lands in the record of the touch (sp_link_bomb_hit 518
        // at 0.444, sp_link_bomb_hold 713 at 0.468); from there to about 0.6 it rests a record and lands (sp_link_bomb 488 at 0.538, with the old pkw delay); faster it bounces to 0.7 of the speed
        // (sp_link_bomb_hit 505: 0.666 -> 0.466, 0.396 after the tick's gravity). The upper limit is a guess between 0.538 and 0.666
        f32 fall = sm_absf(a->speed[1]);
        if (fall < ult_vl(w, e, "param_linkbomb", "linkbomb_landing_speed")) {
            e->situation = SM_GROUND;
            set_status(w, e, ULT_WS_BOMB_LAND);
            a->speed[1] = -fall;   // (the landed bomb shows the touch's fall speed in its first record, -0.4439 in sp_link_bomb_hit 518, and stands from the next)
            a->pkw[0] = 4;
        } else if (fall < 0.6F) {
            a->pkw[0] = 2;
            e->situation = SM_GROUND;
        } else {
            a->pkw[0] = 1;
            a->pkf[0] = a->speed[0] * 0.9F;
            a->pkf[1] = up;
            // each bounce takes a tenth off the thrown bomb's attack power: 1.0 before any (sp_link_bomb_hit 417: 1.2 = 1.0 x 1.2 1v1), 0.9 after one (sp_link_bomb 413: 1.08),
            // 0.81 after two (sp_link_bomb_limit 447: 0.972); the sideways speed at the hit does not matter (claim ult.link.bomb-damage)
            a->power_mul *= 0.9F;
        }
        return;
    }
    if (shot_kind(e->art.kind)) {
        // the floor under the shot's circle (map_collision_*: radius 1): a bounce back up (|vy| · bound_ref_speed_mul within bounded_speed_y_min / _max); a
        // wall, or one bounce too many, ends it (bound_count_max)
        const UltWeaponDef *d = weapon_def(e->art.kind);
        e->situation = SM_AIR;   // (on the ground for the record of a bounce only)
        // the collision circle: map_collision_*'s radius (1), three times that for Dr. Mario's capsule (it bounces with its centre 3.01 over the floor in
        // sp_mariod_neutral; the capsule weapon's scale is not read from anywhere yet: claim ult.article.bounce-shot)
        const f32 rad = (e->art.kind == ULT_WK_MARIOD_DRCAPSULE ? 3.0F : 1.0F);
        bool touch = rhombus_touch(w, e, rad, -rad, rad, 0), wall = false;
        {   // resting on the floor counts as touching (sp_mario_neutral's second bounce: the shot arrives at exactly floor + 1.01 and bounces on that record)
            f32 fd0 = 0.0F;
            if (!touch && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fd0) >= 0 && -fd0 >= 0.0F && -fd0 - rad - 0.01F <= 0.001F) touch = true;
        }
        if (touch) {   // (the same place at the height it came from: touching there too is a wall, else the floor)
            Vec3 now = e->posture.pos;
            e->posture.pos.y = e->posture.pos_prev.y;
            wall = rhombus_touch(w, e, rad, -rad, rad, 0);
            e->posture.pos = now;
        }
        if (touch && !wall && a->speed[1] <= 0.0F) {
            f32 vy = sm_absf(a->speed[1]) * ult_vl(w, e, d->params, "bound_ref_speed_mul");
            f32 lo = ult_vl(w, e, d->params, "bounded_speed_y_min"), hi = ult_vl(w, e, d->params, "bounded_speed_y_max");
            a->speed[1] = vy < lo ? lo : vy > hi ? hi : vy;
            // the shot keeps its move along the floor and rests on it, its circle's radius (1) and the 0.01 ground margin above (sp_mario_neutral: (15.198524, 1.0102595) with ground
            // true on that record, the floor at 0.0102595 and the speed the bounce gave already on it; claim ult.article.bounce-shot)
            f32 fd = 0.0F;
            f32 fp = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fd) >= 0) {
                e->posture.pos.y = e->posture.pos.y + fd + rad + 0.01F;   // (fd is negative: the floor's height less the shot's; 0.01: the ground margin fighters stand on too)
                e->situation = SM_GROUND;
            } else if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fp) >= 0) {
                // (a fast fall, a reflected fireball's 1.74, ends below the surface: the place is the move's along the floor, resting on it; sp_mario_fire_reflect 399)
                e->posture.pos.y = e->posture.pos_prev.y + fp + rad + 0.01F;
                e->situation = SM_GROUND;
            } else {
                e->posture.pos = e->posture.pos_prev;
            }
            if (++a->pkw[0] > (s32)ult_vl(w, e, d->params, "bound_count_max")) remove_weapon(w, e);
        } else if (touch && wall) {
            a->touched = 1;
            e->art.outcome |= SM_AOUT_STAGE;
            remove_weapon(w, e);
        }
        return;
    }
    if (jolt_kind(e->art.kind)) {
        // ref: pikachu_dengeki map_correction: from motion frame 1 on (and before ATK_CLR_FRAME, 24) a touch of the floor by the weapon's rhombus (map_collision_dengeki, 0.1 round the
        // Sphere node) puts the weapon where the node is, its height over the floor kept, and the motion back to frame 0; with its life out it goes there instead (claim ult.pikachu.jolt)
        f32 node[3];
        e->situation = SM_AIR;   // (on the ground for the record of a landing only)
        if (a->frame > 1.0F && a->frame < 24.0F && ult_wpath_at(ult_char(w, e), "dengeki", e->art.kind == ULT_WK_PICHU_DENGEKI ? a->frame + 0.001F : a->frame, node)) {   // (Pichu's frames count by 1.4 a tick: the tenth sum is 13.999998, the game's is 14)
            if (e->art.kind == ULT_WK_PICHU_DENGEKI) node[0] *= 0.69231F, node[1] *= 0.69231F, node[2] *= 0.69231F;   // (the scaled model of Pichu's jolt, as in its hitboxes below)
            f32 lr = (f32)e->posture.facing, nx = e->posture.pos.x + lr * node[2], ny = e->posture.pos.y + node[1], fd = 0.0F, fd0 = 0.0F;
            f32 down = ult_vl(w, e, "map_collision_dengeki", "down");   // (negative)
            bool pichu = e->art.kind == ULT_WK_PICHU_DENGEKI;   // (Pichu's jolt lands when its hop's frame 14 is reached, whatever the node's height: sp_pichu_art 368, 378, 388 ..; claim ult.pichu.jolt)
            if (env_floor_below(w, (Vec2){ nx, ny + 2.0F }, &fd) >= 0 && (pichu ? a->frame >= 13.999F : ny + down <= ny + 2.0F + fd + 0.01F)) {
                if (a->life <= 0) { remove_weapon(w, e); return; }
                if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 2.0F }, &fd0) >= 0)
                    e->posture.pos.y = (ny + 2.0F + fd) + (e->posture.pos.y - (e->posture.pos.y + 2.0F + fd0));   // (its height over the floor kept)
                e->posture.pos.x = nx;
                a->frame = 0.0F;
                e->situation = SM_GROUND;
            }
        }
        // a hop that found no floor (the ball past a floor's end: the game's jolt runs down the stage's side, not modelled, divergence ult.pikachu.jolt-edge) stood
        // where it was for good, the life never ending it (the fuzzer's obj_stuck 77): with its life out and the hop's landing window over it goes
        if (a->life <= 0 && a->frame >= 24.0F) { remove_weapon(w, e); return; }
        return;
    }
    if (e->art.kind == ULT_WK_TMPL_SHOT && rhombus_touch(w, e, 1.5F, -1.5F, 1.5F, 0)) {
        a->touched = 1;
        e->art.outcome |= SM_AOUT_STAGE;
        remove_weapon(w, e);
        return;
    }
    if (ink_kind(e->art.kind) && !a->frozen) {
        // ref: inkbullet FLY's loop: the stage under (or beside) it ends it (HIT, which removes it in its first update; the rhombus is map_collision_inkbullet's)
        if (rhombus_touch(w, e, ult_vl(w, e, "map_collision_inkbullet", "up"), ult_vl(w, e, "map_collision_inkbullet", "down"), ult_vl(w, e, "map_collision_inkbullet", "half_width"), 0)) {
            a->touched = 1;
            e->art.outcome |= SM_AOUT_STAGE;
            remove_weapon(w, e);
        }
        return;
    }
    if (needle_kind(e->art.kind) && !a->frozen) {
        if (a->status == ULT_WS_NEEDLE_JUMP) {
            // the hop ends on the floor (claim ult.sheik.needle-land): the step that would cross 0.09 under the floor stops on that height, x along the step
            f32 fd = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y + 2.0F }, &fd) >= 0) {   // (the step may start under the floor's own height: it looks from above)
                f32 yt = e->posture.pos_prev.y + 2.0F + fd - 0.09F;
                if (e->posture.pos.y <= yt && e->posture.pos_prev.y > yt) {
                    f32 t = (e->posture.pos_prev.y - yt) / (e->posture.pos_prev.y - e->posture.pos.y);
                    e->posture.pos.x = e->posture.pos_prev.x + (e->posture.pos.x - e->posture.pos_prev.x) * t;
                    e->posture.pos.y = yt;
                    a->touched = 1;
                    set_status(w, e, ULT_WS_NEEDLE_STAY);
                }
            }
        } else if (a->status == ULT_WS_NEEDLE_MOVE) {
            // a needle thrown down in the air sticks where its step would cross the floor, as the hop's end does: 0.09 under the line, x along the step, STAY (sp_sheik_needle_air 546; claim ult.sheik.needle-air)
            f32 fd = 0.0F;
            if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y + 2.0F }, &fd) >= 0) {
                f32 yt = e->posture.pos_prev.y + 2.0F + fd - 0.09F;
                if (e->posture.pos.y <= yt && e->posture.pos_prev.y > yt) {
                    // (x: sqrt 2 times the height dropped along the step's side -- a fit to the two landings of sp_sheik_needle_air 546 / 548, 1.4143 and 1.4137 for the 1.4281 of the flight's slope)
                    e->posture.pos.x = e->posture.pos_prev.x + (e->posture.pos.x < e->posture.pos_prev.x ? -1.0F : 1.0F) * (e->posture.pos_prev.y - yt) * 1.41421356F;
                    e->posture.pos.y = yt;
                    a->touched = 1;
                    a->speed[0] = a->speed[1] = 0.0F;
                    e->art.outcome |= SM_AOUT_STAGE;
                    set_status(w, e, ULT_WS_NEEDLE_STAY);
                    return;
                }
            }
            // (untraced: a needle that reaches the stage sticks in it; its rhombus is map_collision_needle's)
            f32 up = ult_vl(w, e, "map_collision_needle", "up"), down = ult_vl(w, e, "map_collision_needle", "down"), half = ult_vl(w, e, "map_collision_needle", "half_width");
            if (rhombus_touch(w, e, up, down, half, 0)) {
                a->touched = 1;
                e->art.outcome |= SM_AOUT_STAGE;
                set_status(w, e, ULT_WS_NEEDLE_STAY);
            }
        }
        return;
    }
    if (larrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_FLY && !a->frozen) {
        // the arrow sticks where its step would cross the floor: 0.11 over the line (the rhombus's bottom 0.1 and the floor margin 0.01), x along the step, STAY (claim ult.link.arrow)
        f32 fd = 0.0F;
        if (env_floor_below(w, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y + 2.0F }, &fd) >= 0) {
            f32 yt = e->posture.pos_prev.y + 2.0F + fd + 0.11F;
            if (e->posture.pos.y <= yt && e->posture.pos_prev.y > yt) {
                f32 t = (e->posture.pos_prev.y - yt) / (e->posture.pos_prev.y - e->posture.pos.y);
                {   // (the stay motion's hitbox node: 4 along the flight direction from where it stuck, on that record only)
                    // (the direction is the velocity before this step's fall: the previous step's)
                    f32 ay = ult_vl(w, e, "param_bowarrow", "accel_y"), ay1 = ult_vl(w, e, "param_bowarrow", "accel_y_charge_max");
                    f32 dx = a->speed[0], dy = a->speed[1] + ay + (ay1 - ay) * a->lerp, l = sm_sqrtf(dx * dx + dy * dy);
                    a->over_hit = l > 0.0F, a->over_pos[0] = l > 0.0F ? dx / l : 0.0F, a->over_pos[1] = l > 0.0F ? dy / l : 0.0F;
                }
                e->posture.pos.x = e->posture.pos_prev.x + (e->posture.pos.x - e->posture.pos_prev.x) * t;
                e->posture.pos.y = yt;
                a->touched = 1;
                a->speed[0] = a->speed[1] = 0.0F;
                set_status(w, e, ULT_WS_ARROW_STAY);
            }
        }
        return;
    }
    if (larrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_STAY) {
        if (e->art.kind == ULT_WK_YOUNGLINK_BOWARROW || e->art.kind == ULT_WK_TOONLINK_BOWARROW) {   // (Toon Link's too: it stands 118 records on the floor, sp_toonlink_away 404 .. 521; claim ult.toonlink.arrow-stay. Young Link's stays stay_life 50 records: the life counts it down, the generic act removes it; sp_younglink_away 382 .. 431; Link's and Toon Link's go after three, whatever their stay_life says)
            if (a->status_frame >= 1) hitbox_clear_all(&e->hit);
        }
        else if (a->status_frame >= 3) remove_weapon(w, e);   // (gone three records after it stuck, both arrows of the trace; why is not known)
        else if (a->status_frame >= 1) hitbox_clear_all(&e->hit);
        return;
    }
    if (held_kind(e->art.kind) && !blade_kind(e->art.kind) && a->status == ULT_WS_ARROW_FLY) {
        // (untraced: the shot ends on the stage; its rhombus is map_collision_bowarrow's / _cshot's)
        const char *mc = arrow_kind(e->art.kind) ? "map_collision_bowarrow" : e->art.kind == ULT_WK_MIIGUNNER_GUNNERCHARGE ? "map_collision_gunnercharge" : "map_collision_cshot";
        f32 up = ult_vl(w, e, mc, "up"), down = ult_vl(w, e, mc, "down"), half = ult_vl(w, e, mc, "half_width");
        if (rhombus_touch(w, e, up, down, half, 0)) {
            a->touched = 1;
            e->art.outcome |= SM_AOUT_STAGE;
            remove_weapon(w, e);
        }
        return;
    }
    if (bullet_kind(e->art.kind) && a->status == ULT_WS_BULLET_FLY) {
        // ref: lua2cpp_fox +0x1480 (FLY's main loop)
        f32 up = ult_vl(w, e, "map_collision_blaster_bullet", "up");
        f32 down = ult_vl(w, e, "map_collision_blaster_bullet", "down");
        f32 half = ult_vl(w, e, "map_collision_blaster_bullet", "half_width");
        s32 side = a->status_frame <= 6 ? e->posture.facing : 0;
        if (rhombus_touch(w, e, up, down, half, side)) {
            a->touched = 1;
            e->art.outcome |= SM_AOUT_STAGE;
            set_status(w, e, ULT_WS_BULLET_STAY);
        }
    }
}

// The "top" node of a weapon: its position, the model turned so that a hitbox offset's z runs
// against the flight (the probe: game_fly's ATTACK at z 0.8 sits 0.8 behind the bullet), and a
// capsule's second end on its first (the probe reads both ends at one point: the laser's hitbox is its
// length scaled to nothing; claim ult.fox.bullet-hitbox).
void ult_article_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended || a->pending || (a->frozen && !gshu_kind(e->art.kind))) return;   // (the shuriken's vanish box is made in a stop and stands at the record)
    if (e->art.kind == ULT_WK_MASTER_ARROW2 && a->status == 3 && w->tick == a->born) {   // (the ray's boxes stand at the origin in the record it is made in and hit in the next: sp_master_ncharge 435 / 436, claim ult.master.arrow2-search)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].pos = e->hit.hb[i].pos_prev = v3(0.0F, 0.0F, 0.0F), e->hit.hb[i].state = SM_HB_FIRST;
        return;
    }
    if (squid_kind(e->art.kind) && !a->pkw[0]) {   // (Inkling's squid stands at her place as her step left it, the record's: sp_inkling_ground 774 .. 852; claim ult.r7.inkling-squid)
        const Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) e->posture.pos_prev = e->posture.pos, e->posture.pos = v3(own->posture.pos.x, own->posture.pos.y, e->posture.pos.z), e->posture.facing = own->posture.facing;   // (z: her depth at its last change_motion, kept: 0.5 through the brake while hers falls to 0, sp_inkling_m_air_n 437 ..)
        // (its Trans joint is held at her place: a motion that walks the squid's root forward (the run's, 1.79 .. 23.65 in z over frames 1 .. 13) leaves the squid that far behind her,
        // x her scale (1.03): x - lr x 1.03 x trans, sp_inkling_m_ftilt 392 .. 403 to 1e-4; the other motions' root stands still; claim ult.r7.inkling-squid)
        f32 m[12];
        if (own && own->kind == SM_KIND_FIGHTER && ult_wpath_get(ult_char(w, own), H("squid"), H("trans"), a->motion, a->frame, m)) {
            const f32 k = ult_fp(w, own, "scale");
            Vec3 tj = own->posture.pos;
            const bool hers_still = !ult_joint_world(w, own, H("trans"), &tj) || (sm_absf(tj.x - own->posture.pos.x) < 1e-4F && sm_absf(tj.y - own->posture.pos.y) < 1e-4F);
            if (hers_still) {   // (her own Trans moving as its does (the back throw's, the squid's motion being hers) holds it at her place: sp_inkling_m_grab_b 479 .. 490)
                e->posture.pos.x -= (f32)own->posture.facing * k * m[2];
                e->posture.pos.y -= k * m[1];
            }
        }
        return;
    }
    if (yeg_kind(e->art.kind)) yeg_place(w, e);
    if (dly_kind(e->art.kind)) dly_place(w, e);   // (Terry's Burst: the place the game's step of the owner gives it, wave 48a)
    if (ci_kind(e->art.kind)) { ci_place(w, e); return; }
    if (si_kind(e->art.kind)) { si_place(w, e); return; }   // (the thrown crown item's box turns with it)
    if (mk_kind(e->art.kind)) { mk_place(w, e); return; }
    if (e->art.kind == ULT_WK_KROOL_BACKPACK) { kbp_place(w, e); return; }   // (K. Rool's Propellerpack: its box on WingL1, ult_ft_krool_art.inc)
    if (cr_kind(e->art.kind)) { cr_place(w, e); return; }   // (the Crownerang's box rides the crown model: wave 34d)
    if (ew_kind(e->art.kind)) { ew_place(w, e); return; }   // (Pyra's sword: wave 10)
    if (mw_kind(e->art.kind)) { mw_place(w, e); return; }   // (Byleth's axe: its boxes ride the model's HaveR bone, wave 37d)
    if (dhg_kind(e->art.kind)) { dhg_place(w, e); return; }   // (the Gunman's shot: wave 34e)
    if (rgy_kind(e->art.kind)) { rgy_place(w, e); return; }   // (R.O.B.'s Gyro: wave 35d)
    if (e->art.kind == ULT_WK_ZELDA_PHANTOM) { zp_place(w, e); return; }   // (Zelda's Phantom: wave 17c)
    if (hw_kind(e->art.kind)) { hw_place(w, e); return; }   // (Holy Water: wave 34c)
    if (shw_kind(e->art.kind)) { shw_place(w, e); return; }   // (the held jab's whip)
    if (wt_kind(e->art.kind) && wt_tree(e->art.kind)) { wt_place(w, e); return; }   // (Timber's tree: its boxes ride the model's root, wave 35e)
    if (vfw_kind(e->art.kind)) { vfw_place(w, e); return; }
    if (hs_kind(e->art.kind) && hs_place(w, e)) return;   // (the Frizzle's boxes on its orbiting joints)
    if (r6_kind(e->art.kind) && r6_place(w, e)) return;   // (Woosh's tornado: its boxes on the turning joint, ult_article_simple.inc)   // (Villager's firework: its boxes ride the tumbling node, wave 53b)
    if (e->art.kind == ULT_WK_MURABITO_SEED) vfw_seed_place(w, e);   // (Timber's seed rides the fighter's model for its eleven records, wave 53b)
    if (roller_kind(e->art.kind)) { roller_place(w, e); return; }   // (a frozen weapon's hitboxes keep their places: pos_prev stays the step's start)
    f32 lr = (f32)e->posture.facing;
    Vec2 at = { e->posture.pos.x, e->posture.pos.y };
    if (a->over_hit) at.x += 4.0F * a->over_pos[0], at.y += 4.0F * a->over_pos[1], a->over_hit = 0;   // (the record it stuck: ult.link.arrow-stuck-node)
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (e->art.kind == ULT_WK_LINK_SWORDBEAM && hb->state == SM_HB_NEW && a->pkf[4] > 0.0F) hb->damage = a->pkf[4];   // (the smash's charge: set_power lerp(min_power, max_power), claim ult.w51b.beam-charge)
        if (tm_kind(e->art.kind) && !tms_kind_(e->art.kind) && tm_place_hb(w, e, hb)) continue;   // (wave 34b: on the fist model's cakram1 node)
        if (bike_kind(e->art.kind)) { bike_place_hb(w, e, hb); continue; }   // (wave 10: on the bike model's hip joint)
        // (the node's z: against the flight for the blasters' bullets, along it for the arrow; claim ult.pit.arrow)
        f32 zs = e->art.kind == ULT_WK_PICKEL_TROLLEY ? (ult_pkobj_ridden(e) ? -1.0F : 0.0F)   // (Steve's cart: the hitbox sits at its x, claim ult.pickel.cart-hitbox)
                 : bow_kind(e->art.kind) || lfire_kind(e->art.kind) || t1_zs_along(e->art.kind) || tome_kind(e->art.kind) || wave_kind(e->art.kind) || hado_kind(e->art.kind) || bunshin_kind(e->art.kind) || flare1_kind(e->art.kind) || hf_kind(e->art.kind) || cb_kind(e->art.kind) || e->art.kind == ULT_WK_EFLAME_FIREPILLAR || e->art.kind == ULT_WK_MEWTWO_BINDBALL || e->art.kind == ULT_WK_LUCARIO_QIGONG || dly_kind(e->art.kind) || e->art.kind == ULT_WK_LINK_SWORDBEAM || e->art.kind == ULT_WK_SNAKE_TRENCHMORTAR_BULLET || e->art.kind == ULT_WK_GAMEWATCH_BREATH || e->art.kind == ULT_WK_BUDDY_PAD ? -1.0F : 1.0F;   // (the fire pillar's z runs along the facing too, claim ult.eflame.firepillar; Terry's Burst likewise, ult.dolly.burst)
        if (jolt_kind(e->art.kind)) {   // (on the Sphere node of its model: its z runs along the facing, y up; claim ult.article.node-path)
            f32 node[3] = { 0, 0, 0 };
            (void)ult_wpath_at(ult_char(w, e), "dengeki", a->frame, node);
            if (e->art.kind == ULT_WK_PICHU_DENGEKI) node[0] *= 0.69231F, node[1] *= 0.69231F, node[2] *= 0.69231F;   // (Pichu's jolt is Pikachu's model scaled: 0.69231 from the first records of sp_pichu_art, its cause not found; claim ult.pichu.jolt)
            Vec3 pj = v3(e->posture.pos.x + lr * node[2], e->posture.pos.y + node[1], e->posture.pos.z + node[0]);
            if (hb->state == SM_HB_NEW) {
                hb->pos = hb->pos_prev = pj;
                hb->state = SM_HB_FIRST;
            } else {
                hb->pos_prev = hb->pos;
                hb->pos = pj;
                hb->state = SM_HB_SWEPT;
            }
            continue;
        }
        if (gordo_kind(e->art.kind)) {   // the spikes' capsules and the body's sphere turn about the centre 6.615 above the node (the model faces the camera: the node's x is the world's)
            f32 sn, cs;
            ult_sincos(ult_cart(e)->pkf[0] * (ULT_PI / 180.0F), &sn, &cs);
            Vec3 c0 = v3(at.x + hb->offset.x * cs - (hb->offset.y + 6.615F) * sn + 0.0F, at.y + hb->offset.x * sn + (hb->offset.y + 6.615F) * cs, e->posture.pos.z);
            (void)c0;
            f32 ox = hb->offset.x, oy = hb->offset.y;
            Vec3 pg = v3(at.x + ox * cs - oy * sn, at.y + 6.615F + ox * sn + oy * cs, e->posture.pos.z);
            if (hb->shape == SM_SHAPE_CAPSULE) {
                f32 qx = hb->offset2.x, qy = hb->offset2.y;
                hb->pos = pg;
                hb->pos_prev = v3(at.x + qx * cs - qy * sn, at.y + 6.615F + qx * sn + qy * cs, e->posture.pos.z);
                hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
            } else if (hb->state == SM_HB_NEW) {
                hb->pos = hb->pos_prev = pg;
                hb->state = SM_HB_FIRST;
            } else {
                hb->pos_prev = hb->pos;
                hb->pos = pg;
                hb->state = SM_HB_SWEPT;
            }
            continue;
        }
        Vec3 p = v3(at.x - zs * lr * hb->offset.z, at.y + hb->offset.y, e->posture.pos.z + lr * hb->offset.x);
        if (arrow_kind(e->art.kind) && ult_cart(e)->speed[1] != 0.0F) {   // a Palutena Bow arrow shot upward: the node's z runs along the flight, so the box sits behind the arrow down the line (sp_pit_aim 393)
            f32 sx = ult_cart(e)->speed[0], sy = ult_cart(e)->speed[1], sl = sm_sqrtf(sx * sx + sy * sy);
            p = v3(at.x + sx / sl * hb->offset.z, at.y + hb->offset.y + sy / sl * hb->offset.z, e->posture.pos.z + lr * hb->offset.x);
        }
        if (bullet_kind(e->art.kind) && a->pkw[3] && (a->speed[0] != 0.0F || a->speed[1] != 0.0F)) {   // (the throw's bullet: the node's z runs against the flight, along the aim)
            f32 vl = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
            p = v3(at.x - a->speed[0] / vl * hb->offset.z, at.y + hb->offset.y - a->speed[1] / vl * hb->offset.z, e->posture.pos.z + lr * hb->offset.x);
        }
        if (e->art.kind == ULT_WK_LINK_SWORDBEAM) p = v3(at.x + lr * a->pkf[2] * hb->offset.z, at.y + a->pkf[2] * hb->offset.y, p.z);   // (the beam's node scales the script's offsets by its model scale, claim ult.w48f.link-swordbeam)
        if (e->art.kind == ULT_WK_PICKEL_FORGE) p.y += ult_pkforge_node_dy(e);   // (the anvil's rise: ult_pickel_obj.c)
        if (e->art.kind == ULT_WK_PICKEL_FIRE) p.x = at.x + (at.x - p.x);   // (the flame's node faces against its flight: the script's z runs the other way, box 0 ahead of the flame, sp_pickel_steve_tnt_fire 482; claim ult.pickel.fire-box-side)
        if (e->art.kind == ULT_WK_PICKEL_BLAST) p = v3(at.x + hb->offset.x, at.y + hb->offset.y, e->posture.pos.z);   // (the TNT's blast: world offsets, ult_pickel_obj.c blast)
        if (olm_kind(e->art.kind)) p = olm_hb_place(w, e, hb, p);   // (Olimar's Pikmin: the smash's boxes ride a bone of the model, ult_ft_pikmin_art.inc)
        if (gwat_kind(e->art.kind)) p = gwat_hb_place(e, hb);   // (the water's node points down: the script's z runs down the column)
        f32 gsc = 1.0F;
        if (gshu_kind(e->art.kind)) {   // the shuriken's node runs along its flight (x forward) and its model scale (scale_min .. scale_max by the charge ratio) scales the script's offsets: 3.0 -> 3.6 at the full charge (sp_gekkouga_shuriken 620)
            gsc = ult_vl(w, e, "param_shuriken", "scale_min") + (ult_vl(w, e, "param_shuriken", "scale_max") - ult_vl(w, e, "param_shuriken", "scale_min")) * a->lerp;
            p = v3(at.x + lr * gsc * hb->offset.x, at.y + gsc * hb->offset.y, e->posture.pos.z + lr * gsc * hb->offset.z);
        }
        if (e->art.kind == ULT_WK_LUCARIO_QIGONG) p = v3(at.x - zs * lr * hb->offset.z * 0.7393F, at.y + hb->offset.y * 0.7393F, e->posture.pos.z);   // (the script's offsets reach 0.7393 of their length: 2.957 for z 4, 1.479 for 2, sp_lucario_w43e_palmhit 350; the cause is not found, claim ult.lucario.qigong)
        t2_place_hb(w, e, i, &p);   // (wave 5: the hitboxes that ride a path, ult_article_tier2.inc)
        if (lfire_kind(e->art.kind) && a->status == 1) p = v3(at.x + a->pkf[0] * (p.x - at.x), at.y + a->pkf[0] * (p.y - at.y), e->posture.pos.z + a->pkf[0] * (p.z - e->posture.pos.z));   // (the pillar's scale shrinks its offsets, sp_lucas_hit 352)
        if (ink_kind(e->art.kind)) {
            // the node turns with the flight (FLY's loop sets the rotation from the speed): the script's z 5 runs along the velocity of the record (claim ult.inkling.ink-bullet; sp_inkling_ink, to 1e-6)
            f32 vl = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
            f32 ux = vl > 0.0F ? a->speed[0] / vl : lr, uy = vl > 0.0F ? a->speed[1] / vl : 0.0F;
            p = v3(at.x + ux * hb->offset.z, at.y + uy * hb->offset.z, e->posture.pos.z + lr * hb->offset.x);
        }
        if (e->art.kind == ULT_WK_REFLET_ELWIND) {   // the node runs along the flight: the script's z along the velocity, its y up (claim ult.reflet.elwind-box; sp_reflet_wind_hit 352, as the ink bullet)
            f32 vl = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
            f32 ux = vl > 0.0F ? a->speed[0] / vl : 0.0F, uy = vl > 0.0F ? a->speed[1] / vl : 0.0F;
            p = v3(at.x + ux * hb->offset.z, at.y + uy * hb->offset.z + hb->offset.y, e->posture.pos.z + lr * hb->offset.x);
        }
        if (e->art.kind == ULT_WK_MARIOD_DRCAPSULE) {
            // the capsule spins, its hitbox on the arm 1.7 above the centre turning 22.092 degrees a frame (counter-clockwise when thrown left; sp_mariod_neutral:
            // every record's offset from the centre has length 1.7 and the angle advances 22.092 each; the other way for a throw to the right is a guess;
            // claim ult.article.bounce-shot)
            f32 al = -lr * 22.092F * (ULT_PI / 180.0F) * a->frame, dx = -lr * hb->offset.z, dy = hb->offset.y, sn, cs;
            ult_sincos(al, &sn, &cs);
            p = v3(e->posture.pos.x + dx * cs - dy * sn, e->posture.pos.y + dx * sn + dy * cs, p.z);
        }
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = hb->pos_prev = p;
            if (e->art.kind == ULT_WK_PICKEL_BLAST) hb->pos_prev = v3(at.x + hb->offset2.x, at.y + hb->offset2.y, e->posture.pos.z);
            if (e->art.kind == ULT_WK_LINK_SWORDBEAM) hb->pos_prev = v3(at.x + lr * a->pkf[2] * hb->offset2.z, at.y + a->pkf[2] * hb->offset2.y, p.z);
            if (gshu_kind(e->art.kind)) hb->pos_prev = v3(at.x + lr * gsc * hb->offset2.x, at.y + gsc * hb->offset2.y, e->posture.pos.z + lr * gsc * hb->offset2.z);
            if (ic_kind(e->art.kind) || tome_kind(e->art.kind) || hado_kind(e->art.kind) || wave_kind(e->art.kind) || bunshin_kind(e->art.kind) || flare1_kind(e->art.kind) || trl_kind(e->art.kind) || hf_kind(e->art.kind) || e->art.kind == ULT_WK_PICKEL_STUFF) hb->pos_prev = v3(at.x - zs * lr * hb->offset2.z, at.y + hb->offset2.y, e->posture.pos.z + lr * hb->offset2.x);   // (the capsule's other end)
            if (ic_kind(e->art.kind)) ic_tilt(e, &hb->pos), ic_tilt(e, &hb->pos_prev);   // (the Ice Shot leans forward in the air, claim ult.popo.iceshot-tilt)
            if (e->art.kind == ULT_WK_MASTER_ARROW2 && a->status == 3) {   // (Failnaught's full charge: the ray's capsules run from the node to the length the search found, claim ult.master.arrow2-search)
                hb->offset2.z = a->lerp;
                hb->pos_prev = v3(at.x - zs * lr * a->lerp, at.y + hb->offset2.y, e->posture.pos.z + lr * hb->offset2.x);
            }
            if (sc_kind(e->art.kind)) sc_end2(e, hb, &hb->pos_prev);   // (the Cypher's capsule, wave 11c)
            if (lf_kind(e->art.kind)) lf_end2(w, e, i, &hb->pos_prev);   // (the Leaf Shield's capsules, wave 16c)
            if (pn_kind(e->art.kind)) pn_end2(e, &hb->pos_prev);   // (the peanut's capsule: the two ends of the turning arm, wave 7)
            if (t3_cross(e->art.kind)) hb->pos_prev = v3(2.0F * e->posture.pos.x - p.x, 2.0F * e->posture.pos.y - p.y, p.z);   // (the cross's arm: its capsule runs through the centre to the opposite end)
            if (e->art.kind == ULT_WK_MARIOD_DRCAPSULE) {
                // the capsule's other end is the arm's opposite (the script's offsets (0, 1.7, 0) and (0, -1.7, 0)); the segment between is what hits (claim ult.mariod.capsule-power)
                f32 al2 = -lr * 22.092F * (ULT_PI / 180.0F) * a->frame, dx2 = -lr * hb->offset2.z, dy2 = hb->offset2.y, sn2, cs2;
                ult_sincos(al2, &sn2, &cs2);
                hb->pos_prev = v3(e->posture.pos.x + dx2 * cs2 - dy2 * sn2, e->posture.pos.y + dx2 * sn2 + dy2 * cs2, p.z);
            }
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
            continue;
        }
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            safepos_spawn_prev(w, e, hb);   // (the first record of a weapon that enables the safe position sweeps from the founder's rhombus centre, claim ult.w52b.spawn-pos-prev)
            if (e->art.kind == ULT_WK_PICKEL_FIRE) {   // (the flame is made at Steve's hand and set 14 ahead on the floor in the same record: its boxes sweep from the hand, 3.16 ahead of him and 4.9 / 4.7 up, which is
                const Entity *fo = world_entity(w, e->art.spawner);   // what the first box names against a Fox 7 units short of the flame, sp_pickel_steve_tnt_fire 482; claim ult.pickel.fire-box-side)
                if (fo) hb->pos_prev = v3(fo->posture.pos.x + (f32)fo->posture.facing * (i == 0 ? 3.158F : 3.127F), fo->posture.pos.y + (i == 0 ? 4.893F : 4.729F), i == 0 ? 0.0395F : 0.0521F);
            }
            hb->state = e->art.kind == ULT_WK_PICKEL_FIRE ? SM_HB_SWEPT : SM_HB_FIRST;   // (the flame's first record is swept from the hand)
        } else {
            hb->pos_prev = sbomb_kind(e->art.kind) ? p : e->art.kind == ULT_WK_PICKEL_FIRE && a->frame < 1.0F ? hb->pos_prev : hb->pos;   // (the bomb's records show no sweep: pos_prev is pos; the flame's boxes keep the first record's sweep from the hand)
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
    if (tome_kind(e->art.kind) && (a->status == ULT_WS_TOME_TRON0 || a->status == ULT_WS_TOME_TRON1)) {
        // Thoron's box is the beam: the capsule from the tail (pos) to the head (pos_prev), as the game's record shows them (claim ult.tome.thoron)
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
            hb->shape = SM_SHAPE_CAPSULE;
            hb->pos = v3(a->pkf[0], e->posture.pos.y, e->posture.pos.z);
            hb->pos_prev = e->posture.pos;
        }
    }
    if (gwat_kind(e->art.kind) || gfd_kind(e->art.kind)) gwat_lookback(e);   // (its hit comes a record after the geometry, ult_ft_gekkouga_art.inc)
    if (e->art.kind == ULT_WK_MARIO_PUMP_WATER) mwat_sweep(e);   // (its first box sweeps from the nozzle, ult_ft_mario_art_pump.inc)
    if (e->art.kind == ULT_WK_PZ_WATER) pz_sweep(e);
    if (e->art.kind == ULT_WK_NESS_PK_FIRE && a->status == 0) nfire_lookback(e);   // (and PK Fire's spark, ult_ft_ness_art_pkfire.inc)
    // (the Hadoken's one-step lookahead of wave 2 (sp_ryu_art 411: the capsule's front 0.0155 short of the hurtbox in the record) is gone: with the hurtbox radius 1 + 1/128 larger in ult_hit.c every
    // Hadoken hit of Ryu and Ken meets the dummy at the record the trace shows, M and S speeds included, sp_ryu_hadohit / sp_ryu_strength; claim ult.ryu.hadoken-reach)
    if ((e->art.kind == ULT_WK_SNAKE_NIKITA_MISSILE && a->status == ULT_WS_NMIS_FLY) && !a->touched_hit) {   // (Snake's Nikita missile too: it bursts on the record the step ahead touches, sp_snake_art 557; claim ult.snake.nikita-ahead)
        for (u32 i = 0; i < 4; i++) {
            Hitbox *hb = &e->hit.hb[i];
            a->bl_save[i][0] = hb->pos, a->bl_save[i][1] = hb->pos_prev;
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
            hb->pos.x += a->speed[0], hb->pos.y += a->speed[1];
            if (hb->shape == SM_SHAPE_CAPSULE) hb->pos_prev.x += a->speed[0], hb->pos_prev.y += a->speed[1];
            a->bl_back |= 1u << i;
        }
    }
}

// --- detection ---------------------------------------------------------------------------------------------

Entity *ult_article_credit_fighter(World *w, const Entity *e)
{
    s32 f = article_credit(w, entity_index(w, e));
    return f >= 0 && f < w->nentities && w->entities[f].kind == SM_KIND_FIGHTER ? &w->entities[f] : NULL;
}

static void hb_segment(const Hitbox *hb, Vec3 *a, Vec3 *b)
{
    *a = hb->state == SM_HB_FIRST && hb->shape != SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
    *b = hb->pos;
}

void ult_article_detect_reflect(World *w, Entity *vic)
{
    const Reflector *r = &vic->hit.reflect;
    if (!(r->mode & SM_RFL_REFLECT)) return;
    s8 vi = (s8)entity_index(w, vic);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->ended || ult_cart(e)->pending) continue;
        if (article_credit(w, i) == vi) continue;   // (its own)
        for (u32 k = 0; k < SM_HITBOXES; k++) {
            Hitbox *hb = &e->hit.hb[k];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || !hitbox_may_hit(hb, vi)) continue;
            Vec3 a0, a1;
            hb_segment(hb, &a0, &a1);
            if (!hit_test_capsules(a0, a1, hb->radius, r->pos, r->pos, r->radius)) continue;
            if (!article_reflect(w, e, k, vic)) continue;
            hitbox_record_group(&e->hit, hb->group, vi, SM_REC_REFLECT, 0, SM_HIT_RECORDS);
            HitEvent *ev = hitlog_add(w, SM_HEV_REFLECT, (s8)i, vi);
            if (ev) {
                ev->hitbox = (s8)k;
                ev->game[ULT_EV_ITEM] = (s32)e->art.id + 1;
            }
            // the reflector's side: FIGHTER_FOX_STATUS_KIND_SPECIAL_LW_HIT (ult_ft_fox.c)
            ult_special_reflected(w, vic, e);
            break;
        }
    }
}

// ArticleRules.reflect: the reflect is recorded (article_reflect: Article.by, the multipliers); the late
// phase applies it.
static void rules_reflect(World *w, Entity *a, u32 hb, Entity *by, const ReflectParams *p)
{
    (void)w, (void)a, (void)hb, (void)by, (void)p;
}

void ult_article_clank(World *w, Entity *a, u32 hb, Entity *other, u32 ohb)
{
    UltArticle *x = ult_art(a);
    x->clank_other = (s8)entity_index(w, other);
    x->clank_power = other->hit.hb[ohb % SM_HITBOXES].damage;
    a->art.outcome |= SM_AOUT_CLANK;
    hitbox_record_group(&a->hit, a->hit.hb[hb % SM_HITBOXES].group, (s8)entity_index(w, other), SM_REC_CLANK, 0,
                        SM_HIT_RECORDS);
}

static void rules_clank(World *w, Entity *a, u32 hb, Entity *other, u32 ohb) { ult_article_clank(w, a, hb, other, ohb); }

// Projectile against projectile: two weapons of different owners whose hitboxes meet both stop
// (claim ult.fox.bullet-clank).
static void meet(World *w, Entity *a, u32 ha, Entity *b, u32 hb)
{
    ult_article_clank(w, a, ha, b, hb);
    ult_article_clank(w, b, hb, a, ha);
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, (s8)entity_index(w, a), (s8)entity_index(w, b));
    if (ev) {
        ev->hitbox = (s8)ha;
        ev->other = (s8)hb;
        ev->game[ULT_EV_ITEM] = (s32)a->art.id + 1;
    }
}

static bool may_meet(World *w, const Entity *a, u32 ha, const Entity *b, u32 hb)
{
    (void)w;
    return a->game == SM_GAME_ULTIMATE && b->game == SM_GAME_ULTIMATE && !ult_cart(a)->ended && !ult_cart(b)->ended &&
           !ult_cart(a)->pending && !ult_cart(b)->pending && (a->art.flags & SM_ARTF_CLANK_ARTICLE) &&
           (b->art.flags & SM_ARTF_CLANK_ARTICLE) && (a->hit.hb[ha].flags & SM_HBF_CLANK) && (b->hit.hb[hb].flags & SM_HBF_CLANK);
}

static bool test_meet(World *w, const Entity *a, u32 ha, const Entity *b, u32 hb)
{
    (void)w;
    const Hitbox *x = &a->hit.hb[ha], *y = &b->hit.hb[hb];
    Vec3 a0, a1, b0, b1;
    hb_segment(x, &a0, &a1);
    hb_segment(y, &b0, &b1);
    return hitbox_may_hit(x, (s8)entity_index(w, b)) && hit_test_capsules(a0, a1, x->radius, b0, b1, y->radius);
}

void ult_article_detect_articles(World *w)
{
    static const ArticleMeetPolicy kPolicy = { may_meet, test_meet, meet };
    article_detect_articles(w, &kPolicy);
}

// A weapon removed: its looping sounds end with it (a USTOP_LOOPS stop; Link's bomb's fuse hiss, se_link_special_l02, played on after the explosion: the owner's playtest
// note of 2026-11-21, claim ult.audio.weapon-loop-end), then the entity goes. The one-shots it played (the explosion's l03) play out.
static void art_despawn(World *w, Entity *e)
{
    ult_sound_weapon(w, e);   // (its sound script's commands of this tick come before the removal's stop)
    u32 ev[3] = { 0, 0, USTOP_LOOPS };
    sim_emit(w, e, ULT_EV_SE_STOP, ev, 3);
    world_despawn(w, e);
}

static void rules_destroy(World *w, Entity *a) { art_despawn(w, a); }

const ArticleRules kUltArticleRules = {
    .destroy = rules_destroy,
    .reflect = rules_reflect,
    .absorb = ult_absorber_rule,
    .clank = rules_clank,
};

// --- late: the outcomes --------------------------------------------------------------------------------------

// A reflect (the weapon's side; claim ult.fox.bullet-reflect): it turns round, its speed takes the
// reflector's speed multiplier and its attack power (AttackModule's power multiplier, not the hitbox's
// damage: the probe's hitbox keeps game_fly's 2, then 1.4) the attack multiplier (param_reflector), its
// life starts again (init_life · life_mul), its hits now score for the reflector (article_take_reflect),
// and its hitboxes forget what they hit.
static void take_reflect(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *by = world_entity(w, e->art.by);
    // (another game's reflector stands in its own units: sm_xhit.h)
    f32 bx = by ? (by->game == e->game ? by->posture.pos.x : by->posture.pos.x * xg_unit_ratio(w, by, e)) : 0.0F;
    f32 dir = by && bx > e->posture.pos.x ? -1.0F : 1.0F;
    // (a shot that has passed the reflector's centre still goes back the way it came: Falco's laser at x 40 over his 36, sp_falco_reflector 519 -> -9.1; claim ult.falco.reflect-reverse)
    // (another game's reflector too: Brawl's Wolf sent Fox's laser on past him)
    if (by && a->speed[0] != 0.0F) dir = a->speed[0] > 0.0F ? -1.0F : 1.0F;
    f32 sp = sm_absf(a->speed[0]) * e->art.speed_mul;
    a->speed[0] = dir * sp;
    // a bouncing shot turns round whole: its rise or fall reverses and takes the multiplier too (Mario's fireball at 1.1 up, -1.54 after; sp_mario_fire_reflect 396, claim ult.article.bounce-reflect)
    if (shot_kind(e->art.kind)) a->speed[1] = -a->speed[1] * e->art.speed_mul;
    a->speed_mul *= e->art.speed_mul;
    e->posture.facing = dir < 0.0F ? -1 : 1;
    a->power_mul *= e->art.dmg_mul;
    a->reflected = 1;
    // (the reflector's life multiplier: an Ultimate fighter's param_reflector)
    f32 life_mul = by && by->kind == SM_KIND_FIGHTER && by->game == SM_GAME_ULTIMATE ? ult_vl(w, by, "param_reflector", "life_mul") : 1.0F;
    if (by && (ult_jack_guard(w, by) || ult_jack_reflecting(w, by))) life_mul = ult_vl_at(w, by, "param_special_lw", 1, "reflector_life_mul");   // (Makarakarn: the customize row 1, 0.7; claim ult.jack.guard-reflect)
    a->life = (s32)((f32)a->init_life * (life_mul > 0.0F ? life_mul : 1.0F));
    e->art.life = (f32)a->life;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) hitbox_clear_records(&e->hit.hb[i]);
    article_take_reflect(w, e);
}

// A needle's hit (claim ult.sheik.needle-hop): it stops for the hit's attacker hitlag (the victim's stop less the frame it was made on); the match's first needle
// hit sends it up and on (JUMP: the hop's speed forward 0.6, up 2.4, made at once), later ones set its life to 0 and it goes when the stop ends.
static void needle_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
    if (ult_world(w)->needle_hits++ == 0) {
        set_status(w, e, ULT_WS_NEEDLE_JUMP);
        a->speed[0] = (f32)e->posture.facing * 0.6F;
        a->speed[1] = 2.4F;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
    } else {
        a->life = 0;
        e->art.life = 0.0F;
    }
}

// A thrown bomb's hit on a fighter (claim ult.link.bomb-hit; sp_link_bomb): it stops for the attacker hitlag like a needle, and bounces off: its sideways speed turns round at a fifth, its
// vertical one becomes 1.0 + a fifth of it (the record of the hit shows the new speed with the place unmoved). linkbomb_is_explode_when_hit_fighter is 0.
static void bomb_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_BOMB_THROWN) return;
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
    a->speed[0] = -0.2F * a->speed[0];
    a->speed[1] = 1.0F + 0.2F * a->speed[1];
    a->pkw[0] = 0;
}

// ref: the Roller's hit (claim ult.inkling.roller): the Roller and its rider stop for the victim's hit stop less one (sp_inkling_roller: 9 ticks, both frozen), and the rider's speed (the
// status code's SPEED_X) takes param_special_s speed_x_mul_on_hit; the Roller goes on through (it does not end on a hit)
static void roller_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    UltExt *x = ult_ext(own);
    if (lag > x->stop_hit) {
        x->stop_hit = lag;
        x->stop_hit_total = 0;
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    x->jostle_ignore = (s32)ult_cp(w, own, "hit_stop_invalid_jostle_frame");   // (a fighter's own hit clears its jostle for these frames too)
    f32 sx = 0.0F;
    if (ult_wk_get_float(x, 0x01000007u, &sx)) (void)ult_wk_set_float(x, 0x01000007u, sx * ult_vl(w, own, "param_special_s", "speed_x_mul_on_hit"));
}

void ult_article_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->notest = 0;
    // a move cut by this tick's hit takes its held Gordo (ult.gordo.held-cut) or Pac-Man's pellet (ult.pacman.pellet-cut) away in the record of the hit (sp_dedede_gordo_cut 302,
    // sp_pacman_pellet_cut 319): the status change comes after the articles' own phases, so it is read here
    if (!a->ended && ((gordo_kind(e->art.kind) && a->status == ULT_WS_GORDO_START) || pel_kind(e->art.kind))) {
        const Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || (gordo_kind(e->art.kind) ? ult_cext(own)->status != UST_SPECIAL_S : !pel_owner_on(own))) remove_weapon(w, e);
    }
    if (smb_kind(e->art.kind)) smb_late(w, e);   // (wave 50c: the shell's status changes after the tick's hits, ult_ft_snake_art_mortar.inc)
    if (dy_kind(e->art.kind)) { dy_late(w, e); if (!a->ended) return; }   // (Joker's Arsene mirrors the fighter at the end of the tick, after the hits: ult_ft_jack_art.inc)
    if (p31_kind(e->art.kind)) p31_late(w, e);
    if (mk_kind(e->art.kind)) mk_late(w, e);   // (the clinging Mechakoopa rides its fighter's joint, ult_ft_koopajr_art_mechakoopa.inc)
    if (dh_kind(e->art.kind) && !a->ended) dh_late(w, e);
    if (key_kind(e->art.kind) && !a->ended) fruit_late(w, e);   // (Pac-Man's held fruit rides his hand and cycles, ult_ft_pacman_art_fruit.inc)   // (Duck Hunt's held can / clay ride the owner as this tick's pose stands, ult_ft_duckhunt_art.inc)
    if (e->art.kind == ULT_WK_SHIZUE_FISHINGROD && !a->ended && !a->pending) wr_place(w, e);   // (the rod rides the hand joint as the owner's pose of this tick stands, wave 36a)
    t2_late(w, e);
    if (gordo_kind(e->art.kind) || (hado_kind(e->art.kind) && e->art.kind != ULT_WK_KEN_HADOKEN) || e->art.kind == ULT_WK_SNAKE_NIKITA_MISSILE || gwat_kind(e->art.kind) || gfd_kind(e->art.kind) || e->art.kind == ULT_WK_NESS_PK_FIRE || e->art.kind == ULT_WK_MURABITO_TREE) ball_lookback(e);
    if (!a->ended && ult_pkobj_kind(e->art.kind)) {
        ult_pkobj_late(w, e);
        e->art.outcome = 0;
        if (a->ended) art_despawn(w, e);
        return;
    }
    if (!a->ended) {
        u32 out = e->art.outcome;
        if (out & SM_AOUT_REFLECT) take_reflect(w, e);
        else if (out & SM_AOUT_ABSORB) ult_absorber_take(w, e);
        else if ((out & (SM_AOUT_HIT | SM_AOUT_SHIELD)) && t1_kind(e->art.kind)) t1_hit(w, e);
        else if ((out & (SM_AOUT_HIT | SM_AOUT_SHIELD)) && (xart_kind(e->art.kind))) xart_hit(w, e);
        else if ((out & SM_AOUT_HIT) && tome_kind(e->art.kind)) tome_hit(w, e);
        else if ((out & SM_AOUT_HIT) && gordo_kind(e->art.kind)) gordo_hit(w, e);
        else if ((out & SM_AOUT_HIT) && needle_kind(e->art.kind)) needle_hit(w, e);
        else if ((out & SM_AOUT_HIT) && roller_kind(e->art.kind)) roller_hit(w, e);
        else if ((out & SM_AOUT_HIT) && bomb_kind(e->art.kind)) bomb_hit(w, e);
        else if ((out & SM_AOUT_HIT) && ink_kind(e->art.kind)) a->touched_hit = 1;   // FLY sees IW_FLAG_HIT and changes to HIT, which removes it: listed as it was on the record of the hit, gone the next
        else if ((out & SM_AOUT_SHIELD) && boom_kind(e->art.kind)) {   // a shield stops it for the formula's frames (the box's damage, no shield factor) and it turns back as after a hit (sp_toonlink_w55c_boom_shield 350; claim ult.w55c.boom-shield)
            if (a->shield_victim >= 0 && a->shield_victim < w->nentities && w->entities[a->shield_victim].kind == SM_KIND_FIGHTER) {
                const Hitbox *hb = &e->hit.hb[0];
                a->hitlag = ult_hitstop_frames(w, &w->entities[a->shield_victim], hb->damage * ult_damage_taken_mul(w), hb->hitlag_mul) - 1;
                if (a->hitlag < 0) a->hitlag = 0;
            }
            if (a->status == ULT_WS_BOOM_FLY) a->touched_hit = 1;
        }
        else if ((out & SM_AOUT_HIT) && boom_kind(e->art.kind)) {   // it stops for the hit's frames like a needle; FLY turns back once they are over (it does not pierce: is_penetration 0)
            s32 lag = 0;
            if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER) {
                const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
                if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
                else if (ult_body_status(&w->entities[a->hit_victim]) == 1) {   // an invincible body (a revived fighter's timed invincibility): the contact stops the boomerang for the hit's frames and does nothing else (claim ult.hit.invincible-connect; sp_toonlink_away 578: 7)
                    const Hitbox *hb = &e->hit.hb[0];
                    lag = ult_hitstop_frames(w, &w->entities[a->hit_victim], hb->damage * ult_damage_taken_mul(w), hb->hitlag_mul) - 1;
                    if (lag < 0) lag = 0;
                }
            }
            a->hitlag = lag;
            if (a->status == ULT_WS_BOOM_FLY) a->touched_hit = 1;
        }
        else if ((out & SM_AOUT_HIT) && e->art.kind == ULT_WK_YOUNGLINK_BOWARROW && a->status == ULT_WS_ARROW_FLY) a->ended = 1;   // (Young Link's arrow does not stick: it is gone at the hit, sp_younglink_art 376)
        else if ((out & SM_AOUT_HIT) && larrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_FLY) {
            // (a hit on a head hurtbox: STICK_HEAD, the shorter stay stick_fighter_life_head; claim ult.link.arrow-hit-stick)
            a->stick_head = 0;
            if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
                const UltChar *vc = ult_char(w, &w->entities[a->hit_victim]);
                if (a->hit_hurt >= 0 && (u32)a->hit_hurt < vc->nhurt) a->stick_head = vc->hurt[a->hit_hurt].part == ULT_HPART_HEAD;
            }
            set_status(w, e, ULT_WS_ARROW_HIT_STICK);
        }
        else if ((out & SM_AOUT_HIT) && hmissile_kind(e->art.kind)) set_status(w, e, ULT_WS_HMISSILE_BURST);
        else if ((out & SM_AOUT_HIT) && smissile_kind(e->art.kind)) {   // it explodes: no hitbox, no speed, its motion 0x70628f847, gone the next record (claim ult.samus.supermissile)
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->status = ULT_WS_MISSILE_EXPLODE;
            a->status_frame = 0;
            a->motion = 0x70628f847ULL;
            a->frame = 0.0F;
        }
        // a hit (not piercing), a shield or a clank ends it
        else if ((out & SM_AOUT_HIT) && !(e->art.flags & SM_ARTF_PIERCE)) a->ended = 1;
        else if (out & (SM_AOUT_SHIELD | SM_AOUT_CLANK | SM_AOUT_ABSORB)) a->ended = 1;   // (absorbed: another game's absorber)
    }
    e->art.outcome = 0;
    if (a->ended && boom_kind(e->art.kind)) {
        Entity *own = world_entity(w, e->art.spawner);
        if (own && own->kind == SM_KIND_FIGHTER) ult_iflag_set(ult_ext(own), 0xE0, false);
    }
    // Villager's falling bowling ball (FALL, pkw[0] 1) too: off the edge it was kept for its whole 120-frame life far under the stage, and his next forward smashes made none (the player's
    // villager-fox note 5; no recording of the game's ball past the line: claim ult.murabito.ball-blast, Tier 4)
    if ((arrow_kind(e->art.kind) && a->status == ULT_WS_ARROW_FLY) || (tome_kind(e->art.kind) && a->status >= ULT_WS_TOME_TRON0) || (e->art.kind == ULT_WK_MURABITO_BOWLINGBALL && a->pkw[0] == 1)) {   // (Thoron's beam too, by its head: sp_reflet_pt_thoron 531 -237.4 listed, 532 gone)   // Pit's arrow shot straight up is gone once it is past the stage's blast zone (claim ult.pit.arrow-blast, sp_pit_aim 423: y 179.35 lives, 184.88 gone)
        const Stage *bst = world_stage(w);
        if (bst && (e->posture.pos.y > bst->blast.top || e->posture.pos.y < bst->blast.bottom || e->posture.pos.x < bst->blast.left || e->posture.pos.x > bst->blast.right)) a->ended = 1;
    }
    // any other weapon far past the blast zone is gone (the game's own dead-area rule is not read; the recordings keep weapons past the lines a while -- PK Thunder 8 over the top for 6
    // records, the balloons up to 115 over it, Pyra's sword 8 under for 62 -- so only one 150 out is taken): the bombs, Diddy's peanuts, the missiles, Pikachu's Thunder fell or flew on for
    // good, hundreds to thousands of units out (the fuzzer's obj_off_blast rows, PB-W-I2; claim ult.article.blast-gone). Wario's bike keeps its own rule (ult_ft_wario_art.inc)
    if (!bike_kind(e->art.kind)) {
        const Stage *bst = world_stage(w);
        // (Duck Hunt's can falls to rest on the stage's far underside, 136 under the lower line, inside that margin, and lay there for good, thousands of ticks: it goes at the line itself, the fuzzer's obj_off_blast rows, PB-FUZZ-FIX; claim ult.article.blast-gone)
        const f32 m = e->art.kind == ULT_WK_DUCKHUNT_CAN ? 0.0F : 150.0F;
        if (bst && (e->posture.pos.y > bst->blast.top + m || e->posture.pos.y < bst->blast.bottom - m || e->posture.pos.x < bst->blast.left - m || e->posture.pos.x > bst->blast.right + m)) a->ended = 1;
    }
    ult_sound_native_late(w, e);   // (the weapon's own sounds, round 31a)
    if (a->ended) art_despawn(w, e);
}


// --- Buddy's egg and Sephiroth's flare (2026-10-29; research/ultimate/status_interpreter.md 18b) ------------------------------------------------------------------------------------------

// The standing hydrant's floor: a runtime piece (sm_piece.h) with a top and no walls, 13.01 high from the floor, as wide as the hydrant's collision rhombus (param map_collision_firehydrant
// half_width 4): sp_pacman_art 648, Pac-Man falls onto it and stands at 13.0203 (the fighters' resting height over a top at 13.01)
static void hydrant_stand(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = (Vec2){ e->posture.pos.x, e->posture.pos.y - 0.010259508F };
    d.size = (Vec2){ 8.0F, 13.01F };
    d.flags = 0;
    d.kind = ULT_WK_PACMAN_HYDRANT;
    s32 slot = piece_spawn(w, entity_index(w, e), SM_GAME_ULTIMATE, &d);
    if (slot < 0) return;
    a->pkw[0] = slot;
    a->pkw[1] = (s32)piece_at(w, slot)->serial;
}

// The hydrant's shot: up, 14 over its node, when a fighter stands in the column above it (within 80 of height: up_shoot_ratio), else out to both sides, 5 off and 7.5 up
// (sp_pacman_art 726: Pac-Man on top, one jet up; 846: he is 84 up, two jets out). The aim rule is a guess from those two shots (claim ult.pacman.hydrant-aim, unverified)
static bool hydrant_aim(World *w, Entity *e)
{
    bool up = false;
    f32 reach = ult_vl(w, e, "param_firehydrant", "up_shoot_ratio");
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || !ult_cext(f)->in_play) continue;
        f32 dx = f->posture.pos.x - e->posture.pos.x, dy = f->posture.pos.y - e->posture.pos.y;
        if (dx > -4.0F && dx < 4.0F && dy > 0.0F && dy < reach) up = true;
    }
    return up;
}

static void hydrant_shoot(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    // the direction was decided shoot_decide_frame (30) frames before the shot (sp_pacman_art 846: Pac-Man was 83 up at 816, so two jets out although he bounced to 49 up by 846; claim ult.pacman.hydrant-aim)
    bool up = ult_art(e)->pkw[4] != 0;
    s32 shots = up ? 1 : 2;
    for (s32 k = 0; k < shots; k++) {
        Entity *wt = ult_article_generate(w, own, ULT_PACMAN_ARTICLE_WATER);
        if (!wt) continue;
        UltArticle *wa = ult_art(wt);
        f32 sp = ult_vl(w, e, "param_firehydrantwater", "speed");
        wa->pkw[0] = up;
        if (up) {
            wt->posture.pos = wt->posture.pos_prev = v3(e->posture.pos.x, e->posture.pos.y + 14.0F, 0.0F);
            wa->speed[0] = 0.0F, wa->speed[1] = sp;
            wt->posture.facing = e->posture.facing;
        } else {
            f32 side = k ? 1.0F : -1.0F;
            wt->posture.pos = wt->posture.pos_prev = v3(e->posture.pos.x + side * 5.0F, e->posture.pos.y + 7.5F, 0.0F);
            wa->speed[0] = side * sp, wa->speed[1] = 0.0F;
            wt->posture.facing = (s8)side;
        }
        set_status(w, wt, ULT_WS_WATER_MOVE);
    }
}

static void hydrant_unstand(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->pkw[0] < 0) return;
    Piece *p = piece_at(w, a->pkw[0]);
    if (p && (s32)p->serial == a->pkw[1]) piece_destroy(w, a->pkw[0]);
    a->pkw[0] = -1;
}

// The piece rules' step (the pieces of Ultimate share one rules table, ult_pickel_obj.c): a hydrant's floor goes with the hydrant
void ult_article_piece_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    Entity *o = p->owner >= 0 && p->owner < w->nentities ? &w->entities[p->owner] : NULL;
    if (o && o->link.serial != p->owner_serial) o = NULL;
    if (!o || o->kind != SM_KIND_ARTICLE || !hyd_kind(o->art.kind) || ult_art(o)->ended) {
        if (p->words[0]++ >= 1u) piece_destroy(w, slot);   // (one more step as a floor once the hydrant is gone: the fighter on it falls a record after, sp_pacman_airhit 740; claim ult.pacman.hydrant-end)
    }
}

// A weapon's motion by name with its game script by name (the extraction drops the underscores: motion "special_n1" runs "game_specialn1")
static void xart_motion(World *w, Entity *e, const char *motion, const char *script)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    a->motion = H(motion);
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = d ? ult_article_script(c, d->agent, script) : 0;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

// The egg's collision shape: a rhombus turning with its model, half-diagonals read off the three bounces of sp_buddy_egg_away (a 2.0954 along the length, b 1.2005 across: the floor touches
// its lowest vertex, so it rests at floor + max(a |sin t|, b |cos t|); claim ult.buddy.egg-shape)
static f32 egg_reach(f32 deg)
{
    f32 sn, cs;
    ult_sincos(deg * (ULT_PI / 180.0F), &sn, &cs);
    sn = sn < 0.0F ? -sn : sn;
    cs = cs < 0.0F ? -cs : cs;
    f32 r1 = 2.0954F * sn, r2 = 1.2005F * cs;
    return r1 > r2 ? r1 : r2;
}

#include "ult_ft_gekkouga_art.inc"
#include "ult_ft_pikachu_art.inc"
#include "ult_ft_koopajr_art.inc"
#include "ult_ft_mewtwo_art.inc"
#include "ult_ft_rockman_art_buster.inc"
#include "ult_ft_link_art.inc"
#include "ult_ft_snake_art_mortar.inc"
#include "ult_ft_mii_art.inc"
#include "ult_article_simple.inc"   // (wave PT1219 round 6: the audit's missing weapons, r6_*)
#include "ult_ft_edge_art.inc"
#include "ult_ft_rosetta_art.inc"
#include "ult_ft_reflet_art.inc"
#include "ult_ft_trail_art.inc"
#include "ult_ft_tantan_art.inc"
#include "ult_ft_tantan_art_grab.inc"
#include "ult_ft_tantan_art_special_hi.inc"
#include "ult_ft_jack_art.inc"
#include "ult_ft_murabito_art_pocket.inc"
#include "ult_ft_ness_art_pkfire.inc"
#include "ult_ft_mario_art_pump.inc"
#include "ult_ft_yoshi_art.inc"
#include "ult_ft_peach_art.inc"
#include "ult_ft_pacman_art.inc"
#include "ult_ft_gamewatch_art.inc"
#include "ult_ft_duckhunt_art_gunman.inc"
#include "ult_ft_robot_art.inc"
#include "ult_ft_gaogaen_art.inc"
#include "ult_ft_pikmin_art.inc"
#include "ult_ft_pikmin_art_chain.inc"
#include "ult_ft_pikmin_art_follow.inc"
#include "ult_ft_demon_art.inc"
#include "ult_ft_dolly_art.inc"
#include "ult_ft_krool_art.inc"

static void xart_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (prp_kind(e->art.kind)) { prp_status(w, e, status); return; }
    if (pel_kind(e->art.kind)) { pel_status(w, e, status); return; }
    if (p31_kind(e->art.kind)) { p31_status(w, e, status); return; }
    if (gwat_kind(e->art.kind)) { gwat_status(w, e, status); return; }
    if (gfd_kind(e->art.kind)) { gfd_status(w, e, status); return; }
    if (dhg_kind(e->art.kind)) { dhg_status(w, e, status); return; }
    if (rgy_kind(e->art.kind)) { rgy_status(w, e, status); return; }
    if (olm_kind(e->art.kind)) { olm_status(w, e, status); return; }
    if (ci_kind(e->art.kind) || si_kind(e->art.kind) || mk_kind(e->art.kind)) return;   // (the crown item and the items left behind set their statuses themselves)
    if (cr_kind(e->art.kind)) { cr_status(w, e, status); return; }
    if (rp_kind(e->art.kind)) { rp_status(w, e, status); return; }
    if (thu_kind(e->art.kind)) { thu_status(w, e, status); return; }
    if (rcl_kind(e->art.kind)) { rcl_status(w, e, status); return; }
    if (sbit_kind(e->art.kind)) { sbit_status(w, e, status); return; }
    if (miu_kind(e->art.kind)) { miu_status(w, e, status); return; }
    if (rg_kind(e->art.kind)) { rg_status(w, e, status); return; }
    if (trl_kind(e->art.kind)) { trl_status(w, e, status); return; }
    if (tm_kind(e->art.kind)) { tm_status(w, e, status); return; }
    if (dy_kind(e->art.kind)) { dy_status(w, e, status); return; }
    if (gshu_kind(e->art.kind)) {
        // (claim ult.vfx.hand-weapon-requests: the effects its own code asks for, which no effect script names: the small ball GEKKOUGA_MIZUSYURIKEN_S on its top joint
        // turned Rx(180) as it is made (sp_gekkouga_shuriken 336 / 430 / 570), and MAX_VANISH main's gekkouga_water_impact2 at its place, size 1.4 (644))
        if (status == ULT_WS_SHUR_START) {
            xart_motion(w, e, "start", "game_start");
            ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, 0x1767e4bb35ull, 0x031ed91fcaull, NULL, (const f32[3]){ 180.0F, 0.0F, 0.0F }, 1.0F);
        }
        else if (status == ULT_WS_SHUR_HOLD) xart_motion(w, e, "hold", "game_hold");
        else if (status == ULT_WS_SHUR_SHOT) xart_motion(w, e, "shot", "game_shot");
        else if (status == ULT_WS_SHUR_MAX_SHOT) xart_motion(w, e, "max_shot", "game_maxshot");
        else if (status == ULT_WS_SHUR_MAX_VANISH) {
            hitbox_clear_all(&e->hit);
            a->pkw[0] = 0;
            xart_motion(w, e, "max_vanish", "game_maxvanish");
            const f32 vp[3] = { e->posture.pos.x, e->posture.pos.y, e->posture.pos.z };
            ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, 0x163465225full, 0, vp, NULL, 1.4F);
        }
        else {   // VANISH: no hitbox, the count of ticks starts
            hitbox_clear_all(&e->hit);
            a->pkw[0] = 0;
            a->motion = H("vanish");
            a->frame = 0.0F;
        }
        return;
    }
    if (cbf_kind(e->art.kind) || cpun_kind(e->art.kind) || zdein_kind(e->art.kind)) {
        a->motion = zdein_kind(e->art.kind) ? 0 : entp_kind(e->art.kind) ? (e->art.kind == ULT_WK_MARIOD_CAPSULEBLOCK ? 0x52b219d70ULL : e->posture.facing < 0 ? 0x7997fc339ULL : 0x76370fe5aULL) : cbf_kind(e->art.kind) ? 0x7997fc339ULL : 0xb9bdab986ULL;   // (entry_l; special_n_l: the status code's change_motion replaces it)
        a->frame = 0.0F;
        return;
    }
    if (pal_kind(e->art.kind)) {
        if (pfla_kind(e->art.kind)) {
            if (status == ULT_WS_FLAME_CHECK) xart_motion(w, e, "check", "game_check");
            else if (status == ULT_WS_FLAME_EXPLODE) xart_motion(w, e, "explode", "game_explode");
            else xart_motion(w, e, "miss", "game_miss");
        } else if (pbul_kind(e->art.kind)) {
            xart_motion(w, e, "shot", "game_shot");
        } else {
            xart_motion(w, e, pret_kind(e->art.kind) ? "stay" : "wait", pret_kind(e->art.kind) ? "game_stay" : "game_wait");
        }
        return;
    }
    if (bbul_kind(e->art.kind)) {
        if (status == ULT_WS_BBUL_MOVE) {
            if (a->pkw[0]) xart_motion(w, e, "move_charge_bullet", "game_movechargebullet");
            else xart_motion(w, e, "move", "game_move");
        } else {   // STAY (untraced)
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->motion = H("stay");
            a->frame = 0.0F;
        }
        return;
    }
    if (hado_kind(e->art.kind)) {
        static const char *const mo[3] = { "move_s", "move_m", "move_w" }, *const sc[3] = { "game_moves", "game_movem", "game_movew" };
        static const char *const mos[3] = { "movesp_s", "movesp_m", "movesp_w" }, *const scs[3] = { "game_movesps", "game_movespm", "game_movespw" };
        if (a->pkw[1]) xart_motion(w, e, mos[a->pkw[0]], scs[a->pkw[0]]);
        else
        xart_motion(w, e, mo[a->pkw[0]], sc[a->pkw[0]]);
        return;
    }
    if (wave_kind(e->art.kind)) {
        if (status == ULT_WS_WAVE_REGULAR) {
            if (e->art.kind == ULT_WK_DOLLY_WAVE) {
                static const char *const mo[4] = { "normal", "normal_w", "normal_air", "normal_air_w" }, *const sc[4] = { "game_normal", "game_normalw", "game_normalair", "game_normalairw" };
                xart_motion(w, e, mo[(a->air ? 2 : 0) + a->pkw[0]], sc[(a->air ? 2 : 0) + a->pkw[0]]);
            } else if (a->pkw[2])   // (the Limit beam: the weapon's motions are asked + "_lb" as the fighter's are, regular_lb's script: power 6 / size 5.5 on other joints' offsets)
                xart_motion(w, e, a->air ? "regular_air_lb" : "regular_lb", a->air ? "game_regularair_lb" : "game_regular_lb");
            else
            xart_motion(w, e, a->air ? "regular_air" : "regular", a->air ? "game_regularair" : "game_regular");
        } else {   // HIT (+0x29460: the energy stopped, motion "hit" / "hit_air"; its main ends it at the next update)
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            if (e->art.kind == ULT_WK_CLOUD_WAVE && a->pkw[2]) {   // (the burst keeps the beam's situation: on the floor in sp_cloud_limit_special 852 .. 880)   // (the Limit beam's burst: hit_lb's script, a 2.0 pulling box from frame 0 and a 3.0 one at 28, cleared at 30; claim ult.cloud.limit-beam)
                xart_motion(w, e, a->air ? "hit_air_lb" : "hit_lb", a->air ? "game_hitair_lb" : "game_hit_lb");
                return;
            }
            e->situation = SM_AIR;   // (HIT's pre: init_settings SIT_AIR)
            a->motion = H(a->air ? "hit_air" : "hit");
            a->frame = 0.0F;
        }
        return;
    }
    if (key_kind(e->art.kind)) { fruit_status(w, e, status); return; }
    if (bbomb_kind(e->art.kind)) {
        if (status == ULT_WS_BBOMB_FLY) {
            // the item's own attack (the trace's values): a sphere of 1.4 on the node, 0.1 damage, angle 45
            a->motion = 0x54f934137ULL;
            a->frame = 0.0F;
            hitbox_clear_all(&e->hit);
            hitbox_activate(&e->hit, 0, 0);
            Hitbox *hb = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 0.1F, hb->angle = 45, hb->kbg = 100.0F, hb->bkb = 0.0F, hb->wkb = 30.0F, hb->radius = 1.4F;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 0.0F, hb->sdi_mul = 1.0F;
            hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
            hb->move = (s32)(u32)H("special_lw");
            hb->instance = a->use;
            a->hb_attr[0] = H("collision_attr_normal");
        } else {   // EXPLODE: the burst (sphere of 9.8, 8 damage at 72 degrees, fire), the egg hidden, gone two records later
            a->motion = 0x444e33ba2ULL;
            a->frame = 0.0F;
            a->speed[0] = a->speed[1] = 0.0F;
            a->visible = 0;
            hitbox_clear_all(&e->hit);
            hitbox_activate(&e->hit, 0, 0);
            Hitbox *hb = &e->hit.hb[0];
            hb->bone = ULT_BONE_TOP;
            hb->damage = 8.0F, hb->angle = 72, hb->kbg = 46.0F, hb->bkb = 72.0F, hb->wkb = 0.0F, hb->radius = 9.8F;
            hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
            hb->shape = SM_SHAPE_SPHERE;
            hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
            hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
            hb->move = (s32)(u32)H("special_lw");
            hb->instance = a->use;
            a->hb_attr[0] = H("collision_attr_fire");
        }
        return;
    }
    if (dbl_kind(e->art.kind)) { dbl_motion(w, e, status); return; }
    if (dly_kind(e->art.kind)) { dly_motion(w, e, status); return; }
    if (flare1_kind(e->art.kind)) {   // FLY: the flame's hitboxes (its game script, at once); END: no hitbox, its end script (a frame later the weapon goes)
        if (status == ULT_WS_FLARE1_FLY) {
            xart_motion(w, e, "fly", "game_fly");
        } else {
            // a flame that hurt a fighter ends in its motion "hit" (whose effect script detaches the beam and starts EDGE_SHADOWFLARE_BEAM_HIT), one that ran out in "end"
            // (sp_edge_scin_hit 344: motion 0x35ad22641; game_hit and game_end are the same script; claim ult.edge.flare1-hit-motion)
            hitbox_clear_all(&e->hit);
            bool hurt = a->touched_hit;
            xart_motion(w, e, hurt ? "hit" : "end", hurt ? "game_hit" : "game_end");
        }
        return;
    }
    if (e->art.kind == ULT_WK_LUCARIO_QIGONG) {   // (lua2cpp_lucario lucario_qigong SHOOT main: motion "shoot")
        xart_motion(w, e, "shoot", "game_shoot");
        return;
    }
    if (flash_burst_kind(e->art.kind)) {
        xart_motion(w, e, "attack", "game_attack");
        return;
    }
    if (bunshin_kind(e->art.kind)) {   // the slash's motion and its game script (the hitboxes at its frame 4 .. 5, the clone gone from sight at 9)
        char mot[40], scr[40];
        snprintf(mot, sizeof mot, a->air ? "special_air_s%d" : "special_s%d", a->pkw[0]);
        snprintf(scr, sizeof scr, a->air ? "game_specialairs%d" : "game_specials%d", a->pkw[0]);
        hitbox_clear_all(&e->hit);
        a->visible = 1;
        xart_motion(w, e, mot, scr);
        return;
    }
    if (water_kind(e->art.kind)) {   // MOVE: the water's motion (0x89c94b442 up, 0x57044fcbe out to the sides); its attack comes with the first update (water_arm)
        a->motion = a->pkw[0] ? 0x89c94b442ULL : 0x57044fcbeULL;
        hitbox_clear_all(&e->hit);
        return;
    }
    if (hyd_kind(e->art.kind)) {
        // FALL (motion 0x4fb50df0c): a capsule from 6 to 2 up of the node, 5 round, 9 damage at 60 degrees (the item's own script); STAND (0x47dee83e5, from the landing): the same
        // capsule from 6 to 4.5 as a body with no attack (damage 0, angle 361, collision_attr_search); the hydrant is a floor then (a runtime piece, claim ult.pacman.hydrant-floor)
        bool fall = status == ULT_WS_HYD_FALL;
        a->motion = fall ? 0x4fb50df0cULL : 0x47dee83e5ULL;
        hitbox_clear_all(&e->hit);
        hitbox_activate(&e->hit, 0, 0);
        Hitbox *hb = &e->hit.hb[0];
        hb->bone = ULT_BONE_TOP;
        hb->damage = fall ? 9.0F : 0.0F;
        hb->angle = fall ? 60 : 361;
        hb->kbg = fall ? 80.0F : 0.0F;
        hb->bkb = fall ? 60.0F : 0.0F;
        hb->wkb = 0.0F;
        hb->radius = 5.0F;
        hb->offset = v3(0.0F, 6.0F, 0.0F);
        hb->offset2 = v3(0.0F, fall ? 2.0F : 4.5F, 0.0F);
        hb->shape = SM_SHAPE_CAPSULE;
        hb->hitlag_mul = 1.0F, hb->sdi_mul = 1.0F;
        hb->flags = fall ? SM_HBF_GROUND | SM_HBF_AIR : 0u;   // (the standing box is a search box: it hits nothing, Fox 11 away in sp_pacman_hydrant 648; claim ult.pacman.hydrant-search)
        hb->move = (s32)(u32)H("special_lw");
        hb->instance = a->use;
        a->hb_attr[0] = H(fall ? "collision_attr_normal" : "collision_attr_search");
        if (!fall) {
            a->speed[0] = a->speed[1] = 0.0F;
            e->situation = SM_GROUND;
            hydrant_stand(w, e);
        }
        return;
    }
    if (egg_kind(e->art.kind)) {
        if (status == ULT_WS_EGG_FLY) {
            if (a->pkw[2]) xart_motion(w, e, "bakyun", "game_bakyun");
            else xart_motion(w, e, "missile", "game_missile");
        } else {   // EXPLODE (+0x30f70: motion "missile_explode", the energy off): no hitbox, hidden, gone the next record
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->visible = 0;
            a->motion = H(a->pkw[2] ? "bakyun_explode" : "missile_explode");
            a->frame = 0.0F;
        }
        return;
    }
    // the flare: FLY_x keeps the motion special_n<level>, BURST_x stops it and plays burst_<level> (+0x23da0: not collidable, speed / accel / limit 0)
    static const char *const fly[3] = { "special_n1", "special_n2", "special_n3" }, *const flyscr[3] = { "game_specialn1", "game_specialn2", "game_specialn3" };
    static const char *const burst[3] = { "burst_s", "burst_m", "burst_l" }, *const burstscr[3] = { "game_bursts", "game_burstm", "game_burstl" };
    if (status <= 2) {
        xart_motion(w, e, fly[status], flyscr[status]);
    } else {
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->pkf[0] = 0.0F;
        xart_motion(w, e, burst[status - 3], burstscr[status - 3]);
    }
}

// The water's attack (the item's own script, the trace's values): a sphere of 4 on the node with no damage, flinchless, that sets the launch of whoever it touches: angle 90 / wkb 43 for the
// jet that goes up, angle 361 / wkb 37 for the two that go out. It is there from the record after the generate (sp_pacman_art 727).
static void water_arm(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    bool up = a->pkw[0] != 0;
    hitbox_clear_all(&e->hit);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->damage = 0.0F;
    hb->angle = up ? 90 : 361;
    hb->kbg = 130.0F;
    hb->bkb = 0.0F;
    hb->wkb = up ? 43.0F : 37.0F;
    hb->radius = 4.0F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 0.0F, hb->sdi_mul = 1.0F;
    // (ULT_HBF_NO_HITSET: the ATTACK's disable_hitlag (its 27th argument) is true in the water's game script, so its hits ask no hit set (claim ult.vfx.no-hitlag-no-set):
    // the game's log has none on Pac-Man riding the jet, sp_pacman_art 732 .. 759, where ours drew a small normal set every record. MU-FXB, presentation-only bit)
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_FLINCHLESS | ULT_HBF_NO_HITSET;
    hb->rehit = 1;
    hb->move = (s32)(u32)H("special_lw");
    hb->instance = a->use;
    a->hb_attr[0] = H("collision_attr_water");
}

static void xart_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (prp_kind(e->art.kind)) { prp_act(w, e); return; }
    if (pel_kind(e->art.kind)) { pel_act(w, e); return; }
    if (p31_kind(e->art.kind)) { p31_act(w, e); return; }
    if (gwat_kind(e->art.kind)) { gwat_act(w, e); return; }
    if (gfd_kind(e->art.kind)) { gfd_act(w, e); return; }
    if (dhg_kind(e->art.kind)) { dhg_act(w, e); return; }
    if (rgy_kind(e->art.kind)) { rgy_act(w, e); return; }
    if (olm_kind(e->art.kind)) { olm_act(w, e); return; }
    if (ci_kind(e->art.kind)) { ci_act(w, e); return; }
    if (si_kind(e->art.kind)) { si_act(w, e); return; }
    if (mk_kind(e->art.kind)) { mk_act(w, e); return; }
    if (cr_kind(e->art.kind)) { cr_act(w, e); return; }
    if (rp_kind(e->art.kind)) { rp_act(w, e); return; }
    if (thu_kind(e->art.kind)) { thu_act(w, e); return; }
    if (rcl_kind(e->art.kind)) { rcl_act(w, e); return; }
    if (sbit_kind(e->art.kind)) { sbit_act(w, e); return; }
    if (miu_kind(e->art.kind)) { miu_act(w, e); return; }
    if (rg_kind(e->art.kind)) { rg_act(w, e); return; }
    if (trl_kind(e->art.kind)) { trl_act(w, e); return; }
    if (tm_kind(e->art.kind)) { tm_act(w, e); return; }
    if (dy_kind(e->art.kind)) { dy_act(w, e); return; }
    if (gshu_kind(e->art.kind)) {
        Entity *own = world_entity(w, e->art.spawner);
        if (a->touched_hit) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        if (a->status == ULT_WS_SHUR_START || a->status == ULT_WS_SHUR_HOLD) {   // (on the hand: its place is taken in the collide phase, after his status's main has changed the pose)
            (void)own;
            script_step(w, e, &e->scripts[0], a->rate, was);
            return;
        }
        if (a->status == ULT_WS_SHUR_SHOT || a->status == ULT_WS_SHUR_MAX_SHOT) {
            a->life--;
            e->art.life = (f32)a->life;
            if (a->status == ULT_WS_SHUR_MAX_SHOT) hitbox_tick_records(&e->hit);   // (ATTACK's rehit 4)
        } else {   // VANISH: speed_mul_on_vanish a tick, vanish_frame ticks
            f32 m = ult_vl(w, e, "param_shuriken", "speed_mul_on_vanish");
            a->speed[0] *= m, a->speed[1] *= m;
            if (++a->pkw[0] >= (s32)ult_vl(w, e, "param_shuriken", "vanish_frame")) { remove_weapon(w, e); return; }
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (cbf_kind(e->art.kind)) {   // the entrance's: gone when the entrance's motion ends
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != UST_ENTRY || ult_cext(own)->motion_ended) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        return;
    }
    if (cpun_kind(e->art.kind)) {
        // its motion counts with the fighter's, creeping through his stop (sp_captain_punch_hit 380: 0.0083 a tick while he is in the hit stop)
        Entity *own = world_entity(w, e->art.spawner);
        const UltExt *ox = own && own->kind == SM_KIND_FIGHTER ? ult_cext(own) : NULL;
        if (ox && ox->frame >= a->lerp) a->frame = ox->frame - a->lerp;   // (a->lerp: the fighter's frame at the generate)
        else a->frame += a->rate;
        e->situation = SM_AIR;
        return;
    }
    if (zdein_kind(e->art.kind)) {   // Din's Fire: out for its life's ticks
        a->frame += a->rate;
        if (--a->life <= 0) remove_weapon(w, e);
        return;
    }
    if (pal_kind(e->art.kind)) {
        if (pfla_kind(e->art.kind)) hitbox_tick_records(&e->hit);   // (ATTACK's rehit rate 5: a record lapses after that many updates)
        a->frame += a->rate;
        if (pret_kind(e->art.kind)) {   // STAY: 58 updates, then gone (sp_palutena_art 348 .. 405)
            a->pkw[0]--;
        } else if (pres_kind(e->art.kind)) {
            a->life--;
            e->art.life = (f32)a->life;
            e->situation = SM_AIR;
        } else if (pbul_kind(e->art.kind)) {
            a->life--;
            e->art.life = (f32)a->life;
        } else {   // the flame: CHECK lasts the update it is made in; EXPLODE counts its life down
            if (a->status == ULT_WS_FLAME_CHECK) {   // (CHECK main shifts to EXPLODE in its first update: the new motion's script has taken its first step)
                set_status(w, e, ULT_WS_FLAME_EXPLODE);
                a->life--;
                e->art.life = (f32)a->life;
                return;
            } else {
                a->life--;
                e->art.life = (f32)a->life;
            }
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (bbul_kind(e->art.kind)) {
        if (a->touched_hit) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        if (a->status == ULT_WS_BBUL_MOVE) {
            a->life--;
            e->art.life = (f32)a->life;
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (hado_kind(e->art.kind)) {
        if (a->touched_hit) { remove_weapon(w, e); return; }   // (fn_4cc60: the hit ends it at the update after)
        if (a->pkw[1]) {   // (the Shakunetsu: ATTACK's rehit rate and the last hit's motion, claim ult.ryu.shakunetsu)
            hitbox_tick_records(&e->hit);
            if (a->pkw[3]) {   // (fn_4cc60: LAST_HIT changes the motion to movesp_<strength>_last, whose script clears the boxes and makes the closing one at frame 3)
                static const char *const mol[3] = { "movesp_s_last", "movesp_m_last", "movesp_w_last" }, *const scl[3] = { "game_movesps_last", "game_movespm_last", "game_movespw_last" };
                a->pkw[3] = 0;
                a->pkw[4] = 1;
                xart_motion(w, e, mol[a->pkw[0]], scl[a->pkw[0]]);
                a->life--;   // (the motion starts at its frame 0 in this update, the next one steps it: the closing hit at frame 3 is three updates later)
                e->art.life = (f32)a->life;
                return;
            }
        }
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (wave_kind(e->art.kind)) {
        if (a->status == ULT_WS_WAVE_HIT && e->art.kind == ULT_WK_CLOUD_WAVE && a->pkw[2]) {   // (HIT's loop with a customize no: it goes once its box 0 is gone, +0x29740)
            bool any = false;
            for (u32 i = 0; i < SM_HITBOXES; i++) any |= e->hit.hb[i].state != SM_HB_OFF;
            if (!any) { remove_weapon(w, e); return; }
            hitbox_tick_records(&e->hit);   // (hit_lb's ATTACK rehit 6: the pull hits Fox again every 6 frames, sp_cloud_limit_special 852, 858, 864 ..)
            a->frame += a->rate;
            script_step(w, e, &e->scripts[0], a->rate, was);
            return;
        }
        if (a->status == ULT_WS_WAVE_HIT) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        if (a->frame > 1.0F) {   // (main +0x2b080: the life counts down once the status frame is past 1)
            a->life--;
            e->art.life = (f32)a->life;
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (bbomb_kind(e->art.kind)) {
        a->frame += a->rate;
        if (a->status == ULT_WS_BBOMB_EXPLODE) {
            if (a->frame >= 2.0F) remove_weapon(w, e);
            return;
        }
        a->pkw[2]--;
        a->pkf[0] += ult_vl(w, e, "param_buddybomb", "length_angle_z_velocity");   // (the same 12 for the side)
        return;
    }
    if (dbl_kind(e->art.kind)) { dbl_act(w, e, was); return; }
    if (dly_kind(e->art.kind)) { dly_act(w, e, was); return; }
    if (flare1_kind(e->art.kind)) {
        if (a->status == ULT_WS_FLARE1_END) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        a->pkw[0]--;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (flash_burst_kind(e->art.kind)) {   // the burst stands 16 frames (the bigger attack at the last, frame 15)
        if (e->art.kind == ULT_WK_LUCARIO_QIGONG) e->situation = SM_AIR;   // (listed on the floor in its first record only)
        hitbox_tick_records(&e->hit);   // (ATTACK's rehit rate 5: Octaslash's burst hits the same fighter again every 5 ticks, sp_edge_octa_hit 366 .. 391; claim ult.edge.flash-rehit)
        a->frame += a->rate;
        if (a->frame >= (e->art.kind == ULT_WK_LUCARIO_QIGONG ? 10.0F : 16.0F)) { remove_weapon(w, e); return; }   // (the Force Palm burst: game_shoot's notify_event_msc_cmd 0x199c462b5d at its frame 11)
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (bunshin_kind(e->art.kind)) {   // its slash plays to the end of its animation and holds there (read off the trace: 1, 10, 9, 9, 9 frames; the last is not reached before the fighter's move ends)
        static const f32 kEnd[6] = { 1.0F, 10.0F, 9.0F, 9.0F, 9.0F, 12.0F };
        e->situation = SM_AIR;   // (the first record shows it on the ground)
        if (a->frame < kEnd[a->pkw[0]]) a->frame += a->rate;
        if (a->frame > kEnd[a->pkw[0]]) a->frame = kEnd[a->pkw[0]];
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (water_kind(e->art.kind)) {   // the motion runs on, the life counts down to its end
        if (a->frame == 0.0F) water_arm(w, e);
        else hitbox_tick_records(&e->hit);   // (its attack hits again every frame: rehit 1)
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) remove_weapon(w, e);
        return;
    }
    if (hyd_kind(e->art.kind)) {   // the motion runs to its frame 39 and holds; the life counts down (the trace: 400 from the generate, one a record)
        if (a->status == ULT_WS_HYD_STAND) {   // the water: first_shoot_frame frames after it lands, then every shoot_frame, max_shoot_num times (claim ult.pacman.hydrant-shoot)
            a->pkw[2]++;
            s32 n = a->pkw[3], first = (s32)ult_vl(w, e, "param_firehydrant", "first_shoot_frame"), every = (s32)ult_vl(w, e, "param_firehydrant", "shoot_frame");
            if (n < (s32)ult_vl(w, e, "param_firehydrant", "max_shoot_num") && a->pkw[2] == first + n * every - (s32)ult_vl(w, e, "param_firehydrant", "shoot_decide_frame")) a->pkw[4] = hydrant_aim(w, e);
            if (n < (s32)ult_vl(w, e, "param_firehydrant", "max_shoot_num") && a->pkw[2] == first + n * every) {
                a->pkw[3]++;
                hydrant_shoot(w, e);
            }
        }
        if (a->frame < 39.0F) a->frame += a->rate;
        if (a->frame > 39.0F) a->frame = 39.0F;
        if (a->status == 3) { remove_weapon(w, e); return; }   // (the end: one record in state 3 with the life at 0, then gone and the floor with it; claim ult.pacman.hydrant-end)
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { set_status(w, e, 3); a->frame = 0.0F; }
        return;
    }
    if (key_kind(e->art.kind)) {
        if (a->status == ULT_WS_KEY_END) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        return;
    }
    if (egg_kind(e->art.kind)) {
        if (a->status == ULT_WS_EGG_EXPLODE) { remove_weapon(w, e); return; }
        a->frame += a->rate;
        a->life--;
        e->art.life = (f32)a->life;
        a->pkf[0] += a->pkf[1];   // the spin
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    a->frame += a->rate;
    if (a->status >= ULT_WS_FIRE_BURST_S) hitbox_tick_records(&e->hit);   // (ATTACK's rehit rate 3 of the bigger bursts: the same boxes hit again every 3 ticks, sp_edge_flare_charge 427 .. 436; claim ult.edge.fire-burst-end)
    if (a->status >= ULT_WS_FIRE_BURST_S) {   // the burst's script ends it at its frame 6 / 20 / 45 (S / M / L: notify_event_msc_cmd 0x199c462b5d, game_bursts / burstm / burstl; claim ult.edge.fire-burst-end); the life stays
        if (a->frame >= (a->status == ULT_WS_FIRE_BURST_S ? 6.0F : a->status == ULT_WS_FIRE_BURST_S + 1 ? 20.0F : 45.0F)) { remove_weapon(w, e); return; }
        // Gigaflare's burst lays EDGE_FIRE3_SMOKE on the floor under it at its frame 23 of ours (the weapon's status code: EffectModule::req_attach_ground, port -1 in
        // sp_edge_flare_charge 759 at (-0.22, 0.13), the burst at (-0.2, 13); claim ult.edge.fire3-smoke). A cosmetic event only.
        if (a->status == ULT_WS_FIRE_BURST_S + 2 && a->frame >= 23.0F && a->frame - a->rate < 23.0F) {
            f32 fd = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fd) >= 0) {
                const f32 gp[3] = { e->posture.pos.x, e->posture.pos.y + fd + 0.12F, 0.0F };
                ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, 0x10eb389f5aull, 0, gp, NULL, 1.0F);
            }
        }
    } else {
        a->life--;   // (FLY's exec: dec_int WEAPON_INSTANCE_WORK_ID_INT_LIFE)
        e->art.life = (f32)a->life;
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void xart_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (prp_kind(e->art.kind)) return;   // (a prop follows its owner: prp_act)
    if (pel_kind(e->art.kind)) { pel_move(w, e); return; }
    if (p31_kind(e->art.kind)) { p31_move(w, e); return; }
    if (gwat_kind(e->art.kind)) { gwat_move(w, e); return; }
    if (gfd_kind(e->art.kind)) { gfd_move(w, e); return; }
    if (dhg_kind(e->art.kind)) { dhg_move(w, e); return; }
    if (rgy_kind(e->art.kind)) { rgy_move(w, e); return; }
    if (olm_kind(e->art.kind)) { olm_move(w, e); return; }
    if (ci_kind(e->art.kind)) { ci_move(w, e); return; }
    if (si_kind(e->art.kind)) { si_move(w, e); return; }
    if (mk_kind(e->art.kind)) { mk_move(w, e); return; }
    if (cr_kind(e->art.kind)) { cr_move(w, e); return; }
    if (rp_kind(e->art.kind)) { rp_move(w, e); return; }
    if (thu_kind(e->art.kind)) { thu_move(w, e); return; }
    if (rcl_kind(e->art.kind)) { rcl_move(w, e); return; }
    if (sbit_kind(e->art.kind)) { sbit_move(w, e); return; }
    if (miu_kind(e->art.kind)) { miu_move(w, e); return; }
    if (rg_kind(e->art.kind)) { rg_move(w, e); return; }
    if (trl_kind(e->art.kind)) { trl_move(w, e); return; }
    if (tm_kind(e->art.kind)) { tm_move(w, e); return; }
    if (dy_kind(e->art.kind)) { dy_move(w, e); return; }
    if (gshu_kind(e->art.kind)) {
        if (a->status < ULT_WS_SHUR_SHOT || a->touched_hit) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (bbomb_kind(e->art.kind)) {
        if (a->status != ULT_WS_BBOMB_FLY) return;
        const char *pm = "param_buddybomb";
        bool bounced = a->pkw[0] > 0;
        if (a->pkw[1]) {   // the bound the contact asked for (the egg's rule on this table's numbers: reflect, |v| x mul clamped; claim ult.buddy.bomb-bound)
            bool len = a->pkw[1] == 1;
            f32 vx = a->speed[0], vy = a->speed[1];
            f32 ax = vx < 0.0F ? -vx : vx, ay = vy < 0.0F ? -vy : vy;
            f32 nx = ax * ult_vl(w, e, pm, len ? "length_bound_speed_x_mul" : "side_bound_speed_x_mul"), ny = ay * ult_vl(w, e, pm, len ? "length_bound_speed_y_mul" : "side_bound_speed_y_mul");
            f32 xlo = ult_vl(w, e, pm, len ? "length_bounded_speed_x_min" : "side_bounded_speed_x_min"), xhi = ult_vl(w, e, pm, len ? "length_bounded_speed_x_max" : "side_bounded_speed_x_max");
            f32 ylo = ult_vl(w, e, pm, len ? "length_bounded_speed_y_min" : "side_bounded_speed_y_min"), yhi = ult_vl(w, e, pm, len ? "length_bounded_speed_y_max" : "side_bounded_speed_y_max");
            nx = nx < xlo ? xlo : nx > xhi ? xhi : nx;
            ny = ny < ylo ? ylo : ny > yhi ? yhi : ny;
            a->speed[0] = vx < 0.0F ? -nx : nx;
            a->speed[1] = ny;
            a->pkw[1] = 0;
            a->pkw[0]++;
            bounced = true;
        }
        // the throw's gravity (special_lw_gravity) until the first bound, the bounds' (length_ / side_gravity) after; the x speed wears off by 0.0025 a frame (fitted)
        f32 g = bounced ? ult_vl(w, e, pm, "length_gravity") : ult_vl(w, e, pm, "special_lw_gravity");
        f32 my = bounced ? ult_vl(w, e, pm, "length_speed_y_max") : ult_vl(w, e, pm, "special_lw_speed_y_max");
        a->speed[1] -= g;
        if (a->speed[1] < -my) a->speed[1] = -my;
        if (a->speed[0] > 0.0025F) a->speed[0] -= 0.0025F;
        else if (a->speed[0] < -0.0025F) a->speed[0] += 0.0025F;
        else a->speed[0] = 0.0F;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (cbf_kind(e->art.kind) || cpun_kind(e->art.kind) || zdein_kind(e->art.kind)) return;
    if (pal_kind(e->art.kind)) {
        if (!pbul_kind(e->art.kind)) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (bbul_kind(e->art.kind)) {
        if (a->status != ULT_WS_BBUL_MOVE) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (hado_kind(e->art.kind)) {
        if (a->touched_hit) return;
        e->posture.pos.x += a->speed[0];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    if (bunshin_kind(e->art.kind) || flash_burst_kind(e->art.kind)) return;   // (it stays where it was made)
    if (dbl_kind(e->art.kind)) { dbl_move(w, e); return; }
    if (dly_kind(e->art.kind)) { dly_move(w, e); return; }
    if (flare1_kind(e->art.kind)) {   // the flame flies at its speed until its life is over
        e->posture.pos.x += a->speed[0];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    if (wave_kind(e->art.kind)) {
        if (a->status != ULT_WS_WAVE_REGULAR) return;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        if (e->art.kind == ULT_WK_CLOUD_WAVE && !a->air && a->speed[0] != 0.0F) {   // a beam that runs off the stage's edge turns into the air beam (sp_cloud_limit_hit 634: ground false, speed_air, the air script's 0.8 damage); claim ult.cloud.wave-edge
            f32 fd = 0.0F;
            if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) < 0) {
                a->air = 1;
                e->situation = SM_AIR;
                a->speed[0] = (a->speed[0] < 0.0F ? -1.0F : 1.0F) * ult_vl_at(w, e, "param_wave", (u32)a->pkw[2], "speed_air");
                e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
                for (u32 i = 0; i < SM_HITBOXES; i++)   // (the motion and its script go on: the power of the boxes falls to 0.8 of itself)
                    if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage *= 0.8F;
            }
        }
        return;
    }
    if (water_kind(e->art.kind)) {   // it travels at param speed along its aim
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (hyd_kind(e->art.kind)) {   // FALL: fall_accel_y a frame to fall_max_speed_y (the record shows the speed it moved by)
        if (a->status != ULT_WS_HYD_FALL) return;
        a->speed[1] -= ult_vl(w, e, "param_firehydrant", "fall_accel_y");
        f32 mx = ult_vl(w, e, "param_firehydrant", "fall_max_speed_y");
        if (a->speed[1] < -mx) a->speed[1] = -mx;
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        return;
    }
    if (key_kind(e->art.kind)) { fruit_move(w, e); return; }
    if (egg_kind(e->art.kind)) {
        if (a->status != ULT_WS_EGG_FLY) return;
        const char *pm = a->pkw[2] ? "param_bound_bakyun" : "param_bound_missile";
        if (a->pkw[1]) {
            // the bound the contact asked for (BUDDYBOMB calc_bound_speed, main+0x1659920: reflect, then |v| x mul clamped to [min, max] by the length / side kind; claim ult.buddy.egg-bound)
            bool len = a->pkw[1] == 1;
            f32 vx = a->speed[0], vy = a->speed[1];
            f32 ax = vx < 0.0F ? -vx : vx, ay = vy < 0.0F ? -vy : vy;
            f32 nx = ax * ult_vl(w, e, pm, len ? "length_bound_speed_x_mul" : "side_bound_speed_x_mul"), ny = ay * ult_vl(w, e, pm, len ? "length_bound_speed_y_mul" : "side_bound_speed_y_mul");
            f32 xlo = ult_vl(w, e, pm, len ? "length_bounded_speed_x_min" : "side_bounded_speed_x_min"), xhi = ult_vl(w, e, pm, len ? "length_bounded_speed_x_max" : "side_bounded_speed_x_max");
            f32 ylo = ult_vl(w, e, pm, len ? "length_bounded_speed_y_min" : "side_bounded_speed_y_min"), yhi = ult_vl(w, e, pm, len ? "length_bounded_speed_y_max" : "side_bounded_speed_y_max");
            nx = nx < xlo ? xlo : nx > xhi ? xhi : nx;
            ny = ny < ylo ? ylo : ny > yhi ? yhi : ny;
            a->speed[0] = vx < 0.0F ? -nx : nx;
            a->speed[1] = ny;
            a->pkw[1] = 0;
            a->pkw[0]++;
        }
        a->speed[1] -= ult_vl(w, e, "param_bullet", a->pkw[2] ? "bakyun_gravity" : "missile_gravity");
        f32 my = ult_vl(w, e, "param_bullet", a->pkw[2] ? "bakyun_speed_y_max" : "missile_speed_y_max");
        if (a->speed[1] < -my) a->speed[1] = -my;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (a->status >= ULT_WS_FIRE_BURST_S) return;
    // the flare's energy: speed grows by the accel to the limit
    f32 v = a->speed[0] + a->pkf[0], lim = a->pkf[1];
    if (v > lim) v = lim;
    if (v < -lim) v = -lim;
    a->speed[0] = v;
    e->posture.pos.x += v;
    e->kin.ch[KIN_SELF] = v3(v, 0.0F, 0.0F);
}

static void xart_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (prp_kind(e->art.kind)) { prp_collide(w, e); return; }
    if (rgy_kind(e->art.kind)) return;   // (R.O.B.'s Gyro and holder: their moves are the status's; the Edge fire fall-through below must not see them, ult_ft_robot_art.inc)
    if (cr_kind(e->art.kind) || ci_kind(e->art.kind) || si_kind(e->art.kind) || mk_kind(e->art.kind) || rp_kind(e->art.kind)) return;   // (the Crownerang's moves are its status's, ult_ft_krool_art.inc; the Whip's rope has none, ult_ft_gaogaen_art.inc)
    if (pel_kind(e->art.kind)) { pel_collide(w, e); return; }
    if (p31_kind(e->art.kind)) { p31_collide(w, e); return; }
    if (olm_kind(e->art.kind)) { olm_collide(w, e); return; }
    if (gshu_kind(e->art.kind)) {
        if (a->status == ULT_WS_SHUR_SHOT && a->life <= 0) set_status(w, e, ULT_WS_SHUR_VANISH);   // (SHOT's life out: the vanish)
        if (a->status == ULT_WS_SHUR_MAX_SHOT && (a->life <= 0 || a->pkw[2])) set_status(w, e, ULT_WS_SHUR_MAX_VANISH);   // (the life out, or vanish_hit_count hits)
        if (a->status < ULT_WS_SHUR_SHOT) {   // START and HOLD ride the hand (havel) as the pose stands after his main (sp_gekkouga_art 355: the pose of his motion change, the third sample of the tick)
            Entity *shown = world_entity(w, e->art.spawner);
            Vec3 hj = e->posture.pos;
            if (shown && ult_joint_world(w, shown, H("havel"), &hj)) e->posture.pos.x = hj.x, e->posture.pos.y = hj.y;
        }
        return;
    }
    if (thu_kind(e->art.kind)) { thu_collide(w, e); return; }
    if (rcl_kind(e->art.kind)) { rcl_collide(w, e); return; }
    if (sbit_kind(e->art.kind)) { sbit_collide(w, e); return; }
    if (miu_kind(e->art.kind)) { miu_collide(w, e); return; }
    if (rg_kind(e->art.kind)) { rg_collide(w, e); return; }
    if (trl_kind(e->art.kind)) { trl_collide(w, e); return; }
    if (tm_kind(e->art.kind)) { tm_collide(w, e); return; }
    if (dy_kind(e->art.kind)) { dy_collide(w, e); return; }
    if (cbf_kind(e->art.kind) || cpun_kind(e->art.kind) || zdein_kind(e->art.kind)) return;
    if (pal_kind(e->art.kind)) {
        if (pret_kind(e->art.kind) ? a->pkw[0] <= 0 : a->life <= 0) a->ended = 1;   // (the life out)
        return;
    }
    if (bbul_kind(e->art.kind)) {
        if (a->status == ULT_WS_BBUL_MOVE && a->life <= 0) a->ended = 1;   // (fn_31910: the life out ends it)
        return;
    }
    if (hado_kind(e->art.kind)) {
        if (a->life <= 0 && !a->touched_hit) a->ended = 1;   // (fn_4cc60: the life out ends it)
        return;
    }
    if (wave_kind(e->art.kind)) {
        if (a->status == ULT_WS_WAVE_REGULAR && a->life <= 0) a->ended = 1;   // (main +0x2b080: the life out ends it)
        return;
    }
    if (bunshin_kind(e->art.kind) || flash_burst_kind(e->art.kind)) return;
    if (bbomb_kind(e->art.kind)) {
        if (a->status != ULT_WS_BBOMB_FLY) return;
        // a circle of 2.5 on the floor under it (the trace: the contact records stand at floor + 2.5 whatever the spin); the bound is length when the spin (mod 180) is under length_range_angle
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + fd + 0.01F;   // (env_floor_below measures to the line, 0.000259508 over the trace's zero; a fighter rests 0.01 over it)
            if (e->posture.pos.y - 2.5F < floor_y - 0.0005F) {   // (a skin: a record 2e-5 under the floor's height is not a contact yet, sp_buddy_art 753)
                e->posture.pos.y = floor_y + 2.5F;
                f32 sp = a->pkf[0] - 180.0F * (f32)(s32)(a->pkf[0] / 180.0F);
                a->pkw[1] = sp < ult_vl(w, e, "param_buddybomb", "length_range_angle") ? 1 : 2;
            }
        }
        if (a->pkw[2] <= 1) set_status(w, e, ULT_WS_BBOMB_EXPLODE);   // (its life: 135 records from the throw, the burst at the 134th)
        return;
    }
    if (dbl_kind(e->art.kind)) { dbl_collide(w, e); return; }
    if (dly_kind(e->art.kind)) { dly_collide(w, e); return; }
    if (flare1_kind(e->art.kind)) {   // the life over, or a hit or a shield the record before: its end
        if (a->status == ULT_WS_FLARE1_FLY && (a->pkw[0] <= 0 || a->touched_hit)) set_status(w, e, ULT_WS_FLARE1_END);
        return;
    }
    if (hyd_kind(e->art.kind)) {   // it lands on the floor under it (the fighters' resting height) and stands
        if (a->status != ULT_WS_HYD_FALL) return;
        e->situation = SM_AIR;
        f32 fd = 0.0F;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y + 0.5F }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + 0.5F + fd + 0.01F;
            if (e->posture.pos.y <= floor_y) {
                e->posture.pos.y = floor_y;
                a->speed[0] = a->speed[1] = 0.0F;
                set_status(w, e, ULT_WS_HYD_STAND);
            }
        }
        return;
    }
    if (key_kind(e->art.kind)) {   // it flies its param life (the key 38 records: out at 530 from 492 in sp_pacman_art; the orange 48, the melon 120, the Galaxian 130)
        if (a->status == ULT_WS_KEY_FLY && a->frame >= (f32)a->init_life) set_status(w, e, ULT_WS_KEY_END);
        return;
    }
    if (egg_kind(e->art.kind)) {
        if (a->status != ULT_WS_EGG_FLY) return;
        e->situation = SM_AIR;
        // the spin's rhombus against the floor under it: it comes to rest on its lowest vertex, and the contact is the record's (ground, the speed it fell with); the next move bounds
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + fd, r = egg_reach(a->pkf[0]);
            if (e->posture.pos.y - r < floor_y) {
                e->posture.pos.y = floor_y + r;
                e->situation = SM_GROUND;
                // length (the long axis near the floor's normal: within range / 4 = 22.5 degrees; sp_buddy_egg_away 376: 6 degrees; 440: 32 degrees, a side bound) or side
                f32 sn, cs;
                ult_sincos(a->pkf[0] * (ULT_PI / 180.0F), &sn, &cs);
                sn = sn < 0.0F ? -sn : sn;
                bool len = sn > 0.9239F;   // cos 22.5 degrees
                a->pkw[1] = len ? 1 : 2;
                a->pkf[1] = ult_vl(w, e, "param_bullet", a->pkw[2] ? (len ? "bakyun_length_angular_velocity" : "bakyun_side_angular_velocity") : (len ? "missile_lengh_angular_velocity" : "missile_side_angular_velocity"));
            }
        }
        if (a->life <= 0) set_status(w, e, ULT_WS_EGG_EXPLODE);
        return;
    }
    if (a->status >= ULT_WS_FIRE_BURST_S) return;
    if (a->touched_hit || a->life <= 0) set_status(w, e, ULT_WS_FIRE_BURST_S + a->pkw[0]);   // (fn_248d0: INT_LIFE > 0 else the burst; the charged Flare L, life 47, bursts on its 48th record: sp_edge_flare_charge 737; claim ult.edge.fire-life)
}

// A hit (or a shield) ends the egg at once; the flare bursts on the record after (its FLY sees the infliction)
static void xart_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (prp_kind(e->art.kind)) return;
    if (rgy_kind(e->art.kind)) return;   // (R.O.B.'s Gyro rolls on through its hit: wave 35d)
    if (p31_kind(e->art.kind)) { if (p31_spore(e->art.kind)) a->ended = 1; else if (p31_veg(e->art.kind)) p31_veg_hit(w, e); return; }   // (the spore ends on its hit; the Vegetable rebounds)
    if (gwat_kind(e->art.kind)) { a->ended = 1; return; }   // (a hit on a fighter ends it in that tick)
    if (dhg_kind(e->art.kind)) { dhg_hit(w, e); return; }   // (the Gunman's shot ends on its hit, ult_ft_duckhunt_art_gunman.inc)
    if (olm_kind(e->art.kind)) { olm_hit(w, e); return; }
    if (e->art.kind == ULT_WK_GW_BOMB) return;   // (the explosion goes on through its hits)
    if (gfd_kind(e->art.kind)) { if (a->status == ULT_WS_FOOD_MOVE) set_status(w, e, ULT_WS_FOOD_STOP); return; }   // (a hit on a fighter: the food stops, ult_ft_gamewatch_art.inc)
    if (ci_kind(e->art.kind)) { ci_hit(w, e); return; }
    if (si_kind(e->art.kind)) { si_hit(w, e); return; }   // (the thrown crown item turns back on its hit, ult_ft_krool_art.inc)
    if (mk_kind(e->art.kind)) { mk_hit(w, e); return; }
    if (cr_kind(e->art.kind)) return;   // (the Crownerang goes on through its hits: the same hitbox hits again on the way back, ult_ft_krool_art.inc)
    if (thu_kind(e->art.kind)) return;   // (a bolt goes on through its hits)
    if (rcl_kind(e->art.kind)) { rcl_hit(w, e); return; }
    if (sbit_kind(e->art.kind)) { sbit_hit(w, e); return; }
    if (miu_kind(e->art.kind)) { miu_hit(w, e); return; }
    if (rg_kind(e->art.kind)) { rg_hit(w, e); return; }
    if (trl_kind(e->art.kind)) { trl_hit(w, e); return; }
    if (tm_kind(e->art.kind)) { tm_hit(w, e); return; }
    if (dy_kind(e->art.kind)) { dy_hit(w, e); return; }
    if (gshu_kind(e->art.kind)) {
        if (a->status == ULT_WS_SHUR_SHOT && ult_vl(w, e, "param_shuriken", "is_penetration") == 0.0F) a->ended = 1;
        if (a->status >= ULT_WS_SHUR_MAX_SHOT) {   // every hit stops it shoot_hit_stop_frame - 1 ticks; the vanish_hit_count'th hit ends the flight
            s32 lag = 0;
            if (ult_article_fixed_lag(w, e, &lag)) a->hitlag = lag;
            if (a->status == ULT_WS_SHUR_MAX_SHOT && ++a->pkw[1] >= (s32)ult_vl(w, e, "param_shuriken", "vanish_hit_count")) a->pkw[2] = 1;
        }
        return;
    }   // (a hit ends it in that tick: is_penetration 0)
    if (cbf_kind(e->art.kind) || cpun_kind(e->art.kind) || zdein_kind(e->art.kind)) return;
    if (pbul_kind(e->art.kind)) { a->ended = 1; return; }   // (a hit ends the bullet at once)
    if (pfla_kind(e->art.kind)) return;                    // (the flame goes on through its hits)
    if (bbul_kind(e->art.kind)) { a->ended = 1; return; }   // (Bayonetta's shot is gone in the record of its hit and the hit logs the damage alone: sp_bayonetta_hold 417, claim ult.bayonetta.bullet-hit)
    if (hado_kind(e->art.kind)) {
        if (a->pkw[1]) {   // (the Shakunetsu: the first hit slows it to hit_speed_mul, it goes on through max_hit_num - 1 hits and the last one's motion makes the closing hit)
            s32 mx = (s32)ult_vl(w, e, "param_hadoken", "max_hit_num");
            if (++a->pkw[2] == 1) a->speed[0] *= ult_vl(w, e, "param_hadoken", "hit_speed_mul");
            if (a->pkw[4] || a->pkw[2] >= mx) a->touched_hit = 1;
            else if (a->pkw[2] >= mx - 1) a->pkw[3] = 1;
            return;
        }
        a->touched_hit = 1;
        return;
    }
    if (wave_kind(e->art.kind)) {
        if (a->status == ULT_WS_WAVE_REGULAR) set_status(w, e, ULT_WS_WAVE_HIT);
        return;
    }
    if (water_kind(e->art.kind) || hyd_kind(e->art.kind) || bunshin_kind(e->art.kind) || flash_burst_kind(e->art.kind)) return;   // (they go on through what they touch)
    // (the Rear Egg bursts on its contact: the touch of its 1.4 sphere on a fighter's body, even an invincible one, is its last FLY record and the next is EXPLODE (sp_buddy_air 1117 / 1118:
    // Fox revived and invincible, the egg 7.3 from him, 13 records before its life's end). Before, it hit for 0.1 and flew on (the playtest PT1221, banjo 4). Claim ult.buddy.bomb-contact)
    if (bbomb_kind(e->art.kind)) { if (a->status == ULT_WS_BBOMB_FLY) a->pkw[2] = 1; return; }
    if (dbl_kind(e->art.kind)) return;   // (the Devil Blaster goes on through its hits)
    if (dly_kind(e->art.kind)) { dly_hit(w, e); return; }   // (Terry's Burst stays where it is, and slows on its hit: wave 48a)
    if (flare1_kind(e->art.kind)) { a->touched_hit = 1; f2_flare_hit(w, e); return; }   // (a Flare that hurt a fighter makes Flare 2's dummy: ult_ft_edge_art.inc)
    if (key_kind(e->art.kind)) {   // (a shield or a clank stops a fruit; a hit on a fighter: fruit_hit, claim ult.pacman.fruit-hit)
        if (e->art.outcome & SM_AOUT_SHIELD) a->ended = 1;
        else fruit_hit(w, e);
        return;
    }
    if (egg_kind(e->art.kind)) {
        if (a->status == ULT_WS_EGG_FLY) set_status(w, e, ULT_WS_EGG_EXPLODE);
        return;
    }
    if (a->status < ULT_WS_FIRE_BURST_S) a->touched_hit = 1;
}

#include "ult_ft_pacman_art_fruit.inc"

void ult_article_pacman_throw(World *w, Entity *owner)
{
    const UltChar *c = ult_char(w, owner);
    if (strcmp(c->base.name, "pacman")) return;
    fruit_throw(w, owner);
}

// --- game scripts ------------------------------------------------------------------------------------------

u32 ult_article_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    UltArticle *a = ult_art(e);
    u32 name = nargs > 0 ? args[0] : 0;
    // FT_MOTION_RATE(agent, r) in a weapon's game script: its motion plays r times as long (Young Link's arrow: 1.25, anim_frame 0.8 a tick; claim ult.weapon.motion-rate)
    if (op == ULT_SOP_MOTION && name == crc("macros::FT_MOTION_RATE") && rate_scaled_kind(e->art.kind)) {
        f32 r = ult_arg_num(args, nargs, 1);
        if (r > 0.0F) a->rate = 1.0F / r;
        return SM_SOP_NEXT;
    }
    {
        u32 r5 = SM_SOP_NEXT;
        if (t2_script_op(w, e, op, name, args, nargs, &r5)) return r5;   // (wave 5: ult_article_tier2.inc)
        if (olm_kind(e->art.kind) && olc_script_op(w, e, op, name, args, nargs, &r5)) return r5;   // (wave 36e: the Chain's catch boxes)
        if (trl_script_op(w, e, op, name, args, nargs, &r5)) return r5;   // (wave 35a: Sora's Blizzard shard, ult_ft_trail_art.inc)
        // the Roller's end motions (end, air_end, jump_end, ... : her SPECIAL_S_END / _JUMP_END set them, fn_1cfc0) send notify_event_msc_cmd 0x199c462b5d at
        // their frame 16 / 19 and the Roller is gone on that record, before her status ends (sp_inkling_roller_air 577, sp_inkling_air 800; claim ult.r10.roller-end-notify)
        if (roller_kind(e->art.kind) && op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && ult_arg_word(args, nargs, 1) == 0x9c462b5du) {
            remove_weapon(w, e);
            return SM_SOP_NEXT;
        }
    }
    if (op == ULT_SOP_HITBOX && name == crc("macros::ATTACK")) {
        ult_attack_op(w, e, args, nargs, a->hb_attr, (s32)(u32)H(miu_kind(e->art.kind) ? miu_stale_move(e) : r6_kind(e->art.kind) ? r6_stale_move(e->art.kind) : sling_kind(e->art.kind) ? (a->pkw[0] ? "attack_air_b" : "attack_air_f") : illusion_kind(e->art.kind) || cr_kind(e->art.kind) || boom_kind(e->art.kind) || t3_cross(e->art.kind) || cb_kind(e->art.kind) ? "special_s" : e->art.kind == ULT_WK_KAMUI_SPEARHAND ? (a->motion == H("attack_s4_s") ? "attack_s4" : "special_s") : e->art.kind == ULT_WK_NESS_YOYO_HEAD ? (a->motion == H("attack_hi4") || a->motion == H("attack_hi4_hold") ? "attack_hi4" : "attack_lw4") : (e->art.kind == ULT_WK_MURABITO_FLOWERPOT || e->art.kind == ULT_WK_SHIZUE_POT) ? "attack_dash" : e->art.kind == ULT_WK_MURABITO_BOWLINGBALL ? "attack_s4" : e->art.kind == ULT_WK_PICKEL_PUSHOBJECT ? (a->motion == H("throw_hi") ? "throw_hi" : "throw_f") : e->art.kind == ULT_WK_BAYO_WWLEG ? "attack_lw4" : e->art.kind == ULT_WK_BAYO_WWARM ? (a->motion == H("attack_hi4") ? "attack_hi4" : "attack_s4") : lf_kind(e->art.kind) || mw_kind(e->art.kind) ? "special_lw" : "special_n"), a->use, true);   // (the staleness identity is the fighter's move: the boomerang is the side special, not the neutral one's arrow; claim ult.weapon.stale-move)
        // the arrow's attack takes its power from param_bowarrow (the script's 1.0 is a placeholder; the charge's power_add is not traced)
        if (bow_kind(e->art.kind))
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].state != SM_HB_SWEPT)
                    e->hit.hb[i].damage = arrow_kind(e->art.kind) ? ult_vl(w, e, "param_bowarrow", "power") + ult_vl(w, e, "param_bowarrow", "power_add") * ult_cart(e)->pkf[0]
                                                                  : (f32)(s32)(ult_vl(w, e, "param_bowarrow", "power_min") + (ult_vl(w, e, "param_bowarrow", "power_max") - ult_vl(w, e, "param_bowarrow", "power_min")) * ult_cart(e)->lerp);   // (WORK_INT_ATTACK_POWER: a whole number)
        // the ink's attack takes its power from param_inkbullet (the script's 0.0 is a placeholder the weapon's code overwrites: the trace's hitbox shows 0.3 from the first record)
        if (ink_kind(e->art.kind))
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF)
                    e->hit.hb[i].damage = ult_vl(w, e, "param_inkbullet", "last_attack") + (ult_vl(w, e, "param_inkbullet", "default_attack") - ult_vl(w, e, "param_inkbullet", "last_attack")) * a->lerp;
        // the wave's ATTACK sets the 27th argument (disable_hitlag): the weapon takes no hitlag of its own, the victim still stops (sp_cloud_art 385: Fox's hitlag 4; claim ult.cloud.wave-hitlag)
        // (Failnaught's ray likewise: the victim stops 19 ticks for the 36.5 % of sp_master_ncharge 436; claim ult.master.arrow2-search)
        // (Zap's spark likewise: Fox stands in the electric stop 8 ticks for its 11.34, sp_brave_pt_s2 322 .. 329; claim ult.brave.spark-stop)
        if (wave_kind(e->art.kind) || e->art.kind == ULT_WK_MASTER_ARROW2 || e->art.kind == ULT_WK_BRAVE_SPARK)
            for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].flags &= ~(u32)SM_HBF_NO_HITLAG;
        // a kind that meets no hitbox (its flags lack SM_ARTF_CLANK_*) has no clanking hitboxes
        if (!(e->art.flags & (SM_ARTF_CLANK_FIGHTER | SM_ARTF_CLANK_ARTICLE)))
            for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].flags &= ~(u32)(SM_HBF_CLANK | SM_HBF_REBOUND);
        return SM_SOP_NEXT;
    }
    // attack!(self, MA_MSC_CMD_ATTACK_SET_LERP (0x272F), a, b): hitbox a takes the values between a and b by the charge (claim ult.samus.cshot); b is only the far end
    if (op == ULT_SOP_HITBOX_MOD && name == crc("attack!") && ult_arg_word(args, nargs, 1) == 0x272Fu) {
        u32 ia = ult_arg_word(args, nargs, 2), ib = ult_arg_word(args, nargs, 3);
        if (ia < SM_HITBOXES && ib < SM_HITBOXES && e->hit.hb[ia].state != SM_HB_OFF && e->hit.hb[ib].state != SM_HB_OFF) {
            Hitbox *x = &e->hit.hb[ia], *y = &e->hit.hb[ib];
            f32 t = a->lerp;
            if (e->art.kind == ULT_WK_PACKUN_POISONBREATH && a->status == 1 && ia == 0) t = 0.0F;   // (the poison breath's SHOOT shows box 0 at its own 1.2 and box 2 lerped (0.6267 at 2 / 75):
            // sp_packun_s_breath 424 .. 509, Fox's 1.512 = 1.2 x 1.26 at 461; why the first pair is not blended there is not read)
            x->damage = (1.0F - t) * x->damage + t * y->damage;   // (the game's form: 0.6266667 for 0.6 .. 1.6 at 2 / 75, sp_packun_s_breath 403; as Edge's flare, claim ult.edge.flare1-ratio)
            x->radius = x->radius + (y->radius - x->radius) * t;
            x->kbg = (f32)(s32)(x->kbg + (y->kbg - x->kbg) * t);   // (whole numbers: 42 .. 50 at 0.4196 gives 45; the knockback of sp_samus_cshot)
            x->bkb = (f32)(s32)(x->bkb + (y->bkb - x->bkb) * t);
            // (the charged balls' hitboxes differ in angle: 361 -> 47. A special angle is not blended: 361 up to a ratio of 0.425, 47 from 0.7167; the nearer end is taken; ult.ball.lerp)
            if (x->angle > 360 || y->angle > 360) x->angle = t >= 0.5F ? y->angle : x->angle;
            else x->angle = (s16)(x->angle + (s32)((f32)(y->angle - x->angle) * t));
            if (gshu_kind(e->art.kind)) {   // Greninja's shuriken: the same charge ratio blends the rest of the box (claim ult.gekkouga.max-shuriken)
                const Hitbox *n = t >= 0.5F ? y : x;
                Vec3 o2 = x->shape == SM_SHAPE_CAPSULE && y->shape == SM_SHAPE_CAPSULE ? v3(x->offset2.x + (y->offset2.x - x->offset2.x) * t, x->offset2.y + (y->offset2.y - x->offset2.y) * t, x->offset2.z + (y->offset2.z - x->offset2.z) * t) : n->offset2;
                x->offset = v3(x->offset.x + (y->offset.x - x->offset.x) * t, x->offset.y + (y->offset.y - x->offset.y) * t, x->offset.z + (y->offset.z - x->offset.z) * t);
                x->offset2 = o2;
                x->shape = n->shape;
                x->wkb = n->wkb, x->hitlag_mul = n->hitlag_mul, x->sdi_mul = n->sdi_mul, x->rehit = n->rehit, x->flags = n->flags;
                x->shield_damage = n->shield_damage, x->trip = n->trip;
            }
            y->state = SM_HB_OFF;
        }
        return SM_SOP_NEXT;
    }
    // AttackModule::set_ink_value(self, id, ink) in the Roller's scripts (its boxes 0 and 1 the same: 40 .. 120 by motion): the ink its hit leaves on the fighter (the probe's
    // InkPaintModule::ink of Fox: 0 -> 60 at sp_inkling_roller's run hit, 366; claim ult.inkling.roller-ink-hit). Kept in pkw[3] in tenths for the motion's boxes
    // (Inkling's Super Jump splash the same: 50, then 40 on both boxes; claim ult.r6.inkling-splash)
    if ((roller_kind(e->art.kind) || e->art.kind == ULT_WK_INKLING_SPLASH) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_ink_value")) {
        const f32 v = ult_arg_num(args, nargs, 2) * 10.0F + 0.5F;
        a->pkw[3] = (s32)(v < 0.0F ? 0.0F : v);
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_poison_param")) {
        // (self, id, frames, interval, damage, bool): the damage over time a curse_poison box leaves on its victim (jack.acmd: jack_fire 361 / 45 / 1.0, jack_fire2 321 / 40 / 1.5;
        // every id of a script takes the same values, so one set per weapon; claim ult.jack.curse)
        const f32 fr = ult_arg_num(args, nargs, 2), iv = ult_arg_num(args, nargs, 3);
        a->poison_frames = (s16)(fr < 0.0F ? 0.0F : fr > 32000.0F ? 32000.0F : fr);
        a->poison_int = (u8)(iv < 1.0F ? 1.0F : iv > 255.0F ? 255.0F : iv);
        a->poison_dmg = ult_arg_num(args, nargs, 4);
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("macros::ATK_POWER")) {
        // ATK_POWER(self, id, power): AttackModule::set_power
        u32 id = ult_arg_word(args, nargs, 1);
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].damage = ult_arg_num(args, nargs, 2);
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_lr_check_front_lr")) {
        // (self, id): the box meets only a fighter facing this weapon's lr (Mewtwo's Disable; ult_hit.h ULT_HBF_FRONT_LR, claim ult.hit.front-lr)
        u32 id = ult_arg_word(args, nargs, 1);
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].flags |= ULT_HBF_FRONT_LR;
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_size")) {
        // AttackModule::set_size(self, id, size): the hitbox's radius (the Splat Bomb's blast grows 10, 12, 14)
        u32 id = ult_arg_word(args, nargs, 1);
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].radius = ult_arg_num(args, nargs, 2);
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear_all")) {
        hitbox_clear_all(&e->hit);
        return SM_SOP_NEXT;
    }
    if (dbl_kind(e->art.kind) && op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear")) {   // (the Devil Blaster's frame 1 takes the big box off: sp_demon_nhit 368)
        u32 id = ult_arg_word(args, nargs, 1);
        if (id < SM_HITBOXES) e->hit.hb[id].state = SM_HB_OFF;
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_IF && nargs >= 3 && (name == crc("WorkModule::get_int64") || name == crc("WorkModule::get_int"))) {
        // a weapon's instance int (Link's arrow: INSTANCE_WORK_ID_INT_SHOOT_NUM, the arrows already shot by this use): none is kept, they read 0 (claim ult.link.arrow)
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, npairs = (nargs - 3) / 2;
        s32 v = 0, rhs = npairs >= 2 ? (s32)args[3 + 2 * (npairs - 1) + 1] : 0;
        if (npairs >= 3 && ((e->art.kind >= 0x1F5 && e->art.kind <= 0x1FE) || (e->art.kind >= 0x25F && e->art.kind <= 0x262))) {   // (Hero's weapons read their INT_LIFE: Kaswoosh's last hit at life 2,
            // sp_brave_pt_hi 599; the args: self, the id's pair, the literal's; claim ult.brave.tornado-finish)
            static u32 k_life;
            bool ok = true;
            if (!k_life) k_life = ult_lua_cval("WEAPON_INSTANCE_WORK_ID_INT_LIFE", &ok);
            if (ok && k_life && args[6] == k_life) v = a->life;
        }
        bool t = cmp == ULT_CMP_NONE ? v != 0 : cmp == ULT_CMP_EQ ? v == rhs : cmp == ULT_CMP_NE ? v != rhs : cmp == ULT_CMP_LT ? v < rhs : cmp == ULT_CMP_LE ? v <= rhs
                 : cmp == ULT_CMP_GT ? v > rhs : v >= rhs;
        if (flags & 1) t = !t;
        return t || args[1] == ULT_NO_TARGET ? SM_SOP_NEXT : args[1];
    }
    if (op == ULT_SOP_IF && nargs >= 3 && name == crc("WorkModule::is_flag")) {
        // a weapon's instance flags (the flash's FLAG_HIT: set when its counter was hit): none is kept, they read false (claim ult.edge.flash-flag)
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, npairs = (nargs - 3) / 2;
        bool rhs = npairs >= 2 ? args[3 + 2 * (npairs - 1) + 1] != 0 : false;
        bool val = flash_burst_kind(e->art.kind) && a->pkw[1] != 0;   // (the flash's FLAG_HIT: ult.edge.flash-hit)
        bool t = cmp == ULT_CMP_NONE ? val : cmp == ULT_CMP_EQ ? rhs == val : cmp == ULT_CMP_NE ? rhs != val : false;
        if (e->art.kind == ULT_WK_SNAKE_C4 && npairs >= 2) {   // C4's INSTANCE_WORK_ID_FLAG_GROUND (args: the literal's pair, then the flag id's): on while it rests on the floor, and its blast's box lasts one frame longer then (claim ult.snake.c4-explosion)
            bool gok;
            u32 gid = ult_lua_cval("WEAPON_SNAKE_C4_INSTANCE_WORK_ID_FLAG_GROUND", &gok);
            if (gok && args[6] == gid) {
                bool have = ult_cart(e)->pkw[6] != 0, lit = args[4] != 0;
                t = cmp == ULT_CMP_EQ ? have == lit : cmp == ULT_CMP_NE ? have != lit : have;
            }
        }
        if (tm_kind(e->art.kind) && npairs >= 2) {   // Min Min's fists and ring: their instance flags (AIR, BOUND, IS_AIR, IS_LONG; ult_ft_tantan_art.inc)
            bool have = false, lit = args[4] != 0;
            if (tm_flag(e, args[6], &have)) t = cmp == ULT_CMP_EQ ? have == lit : cmp == ULT_CMP_NE ? have != lit : have;
        }
        if (flags & 1) t = !t;
        return t || args[1] == ULT_NO_TARGET ? SM_SOP_NEXT : args[1];
    }
    if (op == ULT_SOP_IF) return nargs > 1 && args[1] != ULT_NO_TARGET ? args[1] : SM_SOP_NEXT;
    return SM_SOP_NEXT;
}

// --- trace ---------------------------------------------------------------------------------------------------

static const char *status_name(s32 kind, s32 st)
{
    if (kind == ULT_WK_MARIOD_DRCAPSULE && st == ULT_WS_CAP_HAVED) return "HAVED";
    if (shot_kind(kind)) return "REGULAR";
    if (bullet_kind(kind)) return st == ULT_WS_BULLET_FLY ? "FLY" : st == ULT_WS_BULLET_STAY ? "STAY" : NULL;
    if (kind == ULT_WK_PICKEL_TROLLEY) return st == 0 ? "START" : "DRIVE";
    if (kind == ULT_WK_PICKEL_FORGE) return st == 0 ? "FALL" : "WAIT";
    return NULL;
}

static s32 port_of_entity(const World *w, s32 i)
{
    return i >= 0 && i < w->nentities && w->entities[i].kind == SM_KIND_FIGHTER ? w->entities[i].fighter.port : -1;
}

void ult_trace_items(const World *w, FILE *o)
{
    // spawn order: by id
    s32 order[SM_MAX_ENTITIES];
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->pending || (e->art.kind == ULT_WK_MEWTWO_BINDBALL && ult_cart(e)->pkw[0])) continue;
        if (e->art.kind == ULT_WK_PICKEL_STUFF) continue;   // (the up smash's magma block is not in the game's item list: sp_pickel_steve_pt1231_usmash 408 .. 430)
        if (e->art.kind == ULT_WK_PICKEL_BLAST && ult_cart(e)->life <= 0) continue;   // (the TNT's blast after its boxes: only its smoke, ult_pickel_obj.c)   // (Disable's ball made on the floor is never listed: claim ult.mewtwo.disable-ball)
        s32 k = n++;
        while (k > 0 && w->entities[order[k - 1]].art.id > e->art.id) {
            order[k] = order[k - 1];
            k--;
        }
        order[k] = i;
    }
    bool luma = ult_tico_listed(w);   // (Rosalina's Luma is an item of the game's trace, id 1000, listed first: ult_tico.c)
    if (!n && !luma) return;
    fputs(",\"items\":[", o);
    if (luma) ult_tico_trace_row(w, o);
    for (s32 q = 0; q < n; q++) {
        const Entity *e = &w->entities[order[q]];
        const UltArticle *a = ult_cart(e);
        const UltWeaponDef *d = weapon_def(e->art.kind);
        char b0[32];
        fprintf(o, "%s{\"id\":%u,\"kind\":%d", q || luma ? "," : "", e->art.id, e->art.kind & 0xFFFF);
        if (d) fprintf(o, ",\"kind_name\":\"%s\"", d->name);
        s32 own_port = port_of_entity(w, e->art.credit);
        s32 shown_state = e->art.kind == ULT_WK_PICKEL_FIRE ? -1 : a->status;   // (the flame's status is never set: -1, sp_pickel_steve_tnt_fire 482)
        if (own_port < 0) fprintf(o, ",\"owner\":18446744073709551615,\"state\":%d", shown_state);   // (the probe's invalid owner id)
        else fprintf(o, ",\"owner\":%d,\"state\":%d", own_port, shown_state);
        const char *sn = status_name(e->art.kind, a->status);
        if (sn) fprintf(o, ",\"state_name\":\"%s\"", sn);
        fprintf(o, ",\"anim_frame\":%s", ult_f32s(e->art.kind == ULT_WK_PICKEL_TROLLEY || e->art.kind == ULT_WK_PICKEL_FORGE ? ult_pkobj_anim_frame(e) : (e->art.kind == ULT_WK_TANTAN_PUNCH1 || e->art.kind == ULT_WK_TANTAN_PUNCH2) && (a->pkw[0] == 4 || a->pkw[0] == 3 || a->pkw[0] == 6) && a->frame > 10.0F ? 10.0F : a->frame, b0, sizeof b0));   // (Steve's cart plays no motion until it hits: ult.pickel.cart-hitlag)
        // (the exploding Remote Bomb (burst, state 7) reads not on the ground in the game even where it lies on the floor, sp_link_bomb_hold 772; claim ult.link.bomb-blast)
        fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"vel\":[%.9g,%.9g,0.0],\"facing\":%d,\"ground\":%s,\"lifetime\":%d,\"hitlag\":%d",
                e->posture.pos.x, e->posture.pos.y, e->posture.pos.z, a->speed[0], a->speed[1], e->posture.facing,
                e->situation == SM_GROUND && !(e->art.kind == ULT_WK_LINK_BOMB && a->status == 7) ? "true" : "false", item_kind(e->art.kind) || e->art.kind == ULT_WK_SHEIK_FUSIN ? 0 : a->life, a->hitlag);   // (an item has no weapon life: the probe reads 0)
        fputs(",\"hitboxes\":[", o);
        int k = 0;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
            char b1[32];
            fprintf(o, "%s{\"id\":%u,\"group\":%u,\"bone\":%llu", k++ ? "," : "", i, hb->group, (unsigned long long)(wt_tree(e->art.kind) ? H("tree") : H("top")));
            fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g]", hb->pos.x, hb->pos.y, hb->pos.z);
            Vec3 pp = hb->shape == SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
            if (tome_kind(e->art.kind) && a->status >= ULT_WS_TOME_TRON0) pp = hb->pos_prev;   // (Thoron's record shows the beam's head there)
            if (e->art.kind == ULT_WK_YOSHI_TAMAGO && a->status == 0) pp = e->posture.pos;   // (the thrown egg's record shows its node's origin as the box's other end, ult_ft_yoshi_art.inc)
            fprintf(o, ",\"pos_prev\":[%.9g,%.9g,%.9g]", pp.x, pp.y, pp.z);
            fprintf(o, ",\"size\":%s,\"damage\":%s,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,\"wkb\":%d,\"element\":%llu",
                    ult_f32s(hb->radius, b0, sizeof b0), ult_f32s(bn_kind(e->art.kind) ? 0.0F : hb->damage, b1, sizeof b1), hb->angle, (s32)hb->kbg,
                    (s32)hb->bkb, (s32)hb->wkb, (unsigned long long)a->hb_attr[i]);
            fputs(",\"hit\":[", o);
            int m = 0;
            for (u32 r = 0; r < SM_HIT_RECORDS; r++)
                if (hb->rec[r].victim >= 0 && (hb->rec[r].flags & ~SM_REC_CLANK) && !wt_tree(e->art.kind) &&   // (the falling tree's boxes list no victim: sp_murabito_chopfox 661)
                    !(hb->rec[r].victim < 8 && (a->rec_new[i] >> hb->rec[r].victim & 1)))
                    fprintf(o, "%s%d", m++ ? "," : "", port_of_entity(w, hb->rec[r].victim));
            fputs("]}", o);
        }
        fprintf(o, "],\"x\":{\"ultimate\":{\"motion\":\"0x%llx\",\"init_life\":%d,\"visible\":%s}}}", (unsigned long long)a->motion,
                a->init_life, a->visible ? "true" : "false");
    }
    fputc(']', o);
}

#include "ult_ft_szerosuit_art.inc"
#include "ult_ft_kirby_art.inc"
#include "ult_article_tier1.inc"
#include "ult_article_tier3.inc"
#include "ult_article_tier4.inc"
#include "ult_ft_wiifit_art.inc"
#include "ult_ft_wario_art.inc"
#include "ult_ft_eflame_art.inc"
#include "ult_ft_popo_art.inc"
#include "ult_article_tier2.inc"
#include "ult_ft_packun_art.inc"
#include "ult_article_scripted.inc"
#include "ult_article_safe_pos.inc"
#include "ult_article_props.inc"
// ref: lua2cpp_rockman SPECIAL_N with ArticleModule::is_exist(METALBLADE): LinkModule::send_event_nodes(1, 0x273692b070) tells the blade out to go; the one stuck in the floor shows
// LOST seven records after the event and is gone the next, and the special makes no new one (sp_rockman_bladedir 621 / 628 / 629; claim ult.rockman.blade-stick)
void ult_blade_recall(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || !blade_kind(o->art.kind) || o->art.spawner != entity_handle(w, owner) || ult_art(o)->ended) continue;
        if (ult_art(o)->status == ULT_WS_BLADE_STICK && ult_art(o)->pkw[6] != 3) ult_art(o)->pkw[6] = 3, ult_art(o)->pkw[5] = 7;
    }
}

#include "ult_article_pickup.inc"
#include "ult_article_throwaway.inc"
#include "ult_ft_koopajr_art_mechakoopa.inc"

// ref: WEAPON_RYU_HADOKEN_INSTANCE_WORK_ID_* (lua_const; Ken's agent reads Ryu's ids): FLAG_COMMAND 0x20000006 (the command Hadoken: its effect script follows
// RYU_HADOKEN_BULLET2, effect_move_*), INT_TYPE 0x1000000A (TYPE_SYAKUNETU 1), INT_STRENGTH 0x1000000B. WEAPON_SAMUS_CSHOT_INSTANCE_WORK_ID_FLOAT_CHARGE 3 (sound_shoot
// picks its label by it). The hand ports keep these in fields: the scripts (ult_sound.c weapon_op, ult_vfx.c's conditions) read them here. Claim ult.vfx.weapon-hand-work.
bool ult_article_hand_work(const Entity *e, u32 id, u32 *v)
{
    const UltArticle *a = ult_cart(e);
    if (a->wk.n) return false;
    if ((e->art.kind == 0x25 || e->art.kind == 0x2E) && id == 3) { memcpy(v, &a->lerp, 4); return true; }   // (WEAPON_KIND_SAMUS_CSHOT, _SAMUSD_CSHOT)
    if (flash_kind(e->art.kind)) {   // PK Flash / PK Freeze: FLAG_MAX (the burst's effect script picks _bomb_max with it) and FLOAT_COUNT (its sound script's size)
        if (id == 0x20000006u) { *v = FL_MAX(a) != 0; return true; }
        if (id == 3u) { memcpy(v, &FL_COUNT(a), 4); return true; }
    }
    if (hado_kind(e->art.kind)) {
        if (id == 0x20000006u) { *v = a->pkw[2] != 0; return true; }
        if (id == 0x1000000Au) { *v = a->pkw[1] != 0; return true; }
        if (id == 0x1000000Bu) { *v = (u32)a->pkw[0]; return true; }
    }
    return false;
}
