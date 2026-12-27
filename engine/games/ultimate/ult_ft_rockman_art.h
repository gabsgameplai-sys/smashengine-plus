// ult_ft_rockman_art.h — wave 15c of the weapons (research/ultimate/status_interpreter.md section 31c; the code is ult_ft_rockman_art.inc, included by ult_article_tier4.inc). Included at the end of ult_article.h.
#pragma once

// Mega Man's Rush Coil (WEAPON_KIND_ROCKMAN_RUSHCOIL 0x147; FIGHTER_ROCKMAN_GENERATE_ARTICLE_RUSHCOIL 2): WAIT 0, COIL_SQUAT 3, COIL 4, REMOVE 5. Made on the floor under him by SPECIAL_HI (the squat), springs
// for 22 records, waits, bounces a falling fighter (the fighter's status 208) and lives param_rushcoil life (120) records
// Sheik's Burst Grenade (ITEM_KIND_EXPLOSIONBOMB 0x82; FIGHTER_SHEIK_GENERATE_ARTICLE_EXPLOSIONBOMB 4; wave 17c): HAVED 2, THROWN 5, BURST 7
enum { ULT_WK_SHEIK_BURSTGRENADE = 0x82, ULT_SHEIK_ARTICLE_BURSTGRENADE = 4 };
// Zelda's Phantom (WEAPON_KIND_ZELDA_PHANTOM 0x71; FIGHTER_ZELDA_GENERATE_ARTICLE_PHANTOM 2; wave 17c): ATTACK 1, END 2, BUILD 3
enum { ULT_WK_ZELDA_PHANTOM = 0x71, ULT_ZELDA_ARTICLE_PHANTOM = 2 };
enum { ULT_WK_ROCKMAN_CRASHBOMB = 0x146, ULT_ROCKMAN_ARTICLE_CRASHBOMB = 1, ULT_WK_ROCKMAN_LEAFSHIELD = 0x148, ULT_ROCKMAN_ARTICLE_LEAFSHIELD = 3, ULT_WK_ROCKMAN_RUSHCOIL = 0x147, ULT_ROCKMAN_ARTICLE_RUSHCOIL = 2, ULT_WS_RC_WAIT = 0, ULT_WS_RC_SQUAT = 3, ULT_WS_RC_COIL = 4, ULT_WS_RC_REMOVE = 5 };

// The fighter's common status GIMMICK_SPRING_JUMP (208), native (lua2cpp_common registers nothing of it): the spring jump the Rush Coil and Sonic's spring give a fighter who falls onto them
enum { ULT_ST_SPRING_JUMP = 208, ULT_ST_TRAMP_HOLD = 207 };   // (207 on its own: Pac-Man's trampoline's third contact, claim ult.pacman.trampoline-third; otherwise it is only the prev_state of 208)

// Starts the spring jump of `f` from the spring `art` (ult_ft_rockman_art.inc, ult_status.c)
void ult_spring_bounce(World *w, Entity *f, Vec3 spring, f32 offset_y);

// ult_kinetic.c: the plain gravity energy at a vertical speed (the spring jump's)
void ult_spring_energies(World *w, Entity *e, f32 vy);
