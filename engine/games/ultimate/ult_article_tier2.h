// ult_article_tier2.h — research/ultimate/status_interpreter.md section 21a; the code is ult_article_tier2.inc, included by ult_article.c: the kinds
// (WEAPON_KIND_*) and the FIGHTER_<KIND>_GENERATE_ARTICLE_* ids that make them. Included at the end of ult_article.h.
#pragma once

// Terry (dolly): the Power Wave (WAVE: NORMAL 0, HIT 1), a twin of Cloud's Blade Beam (the same flow, its own motions normal / normal_w and normal_air / normal_air_w)
enum { ULT_WK_DOLLY_WAVE = 0x208, ULT_DOLLY_ARTICLE_WAVE = 0 };

// Sora (trail): Fire (FLY 0, BURST 1); the other spells are Cloud (2), Ice (3), Beam (4), Hole (5), Box (6), Flower (7), the lock-on cursor (0)
enum { ULT_WK_TRAIL_FIRE = 0x25F, ULT_TRAIL_ARTICLE_FIRE = 1 };

// Snake: the Nikita launcher's missile (WEAPON_KIND_SNAKE_NIKITA_MISSILE 0x195: FLY 0, STOP_FALL 1, EXPLOSION 2), made when the fighter sets the launcher's SHOOT flag (the launcher itself, 0x194, article 5, is a prop
// that is not modelled); ULT_SNAKE_ARTICLE_NIKITA_MISSILE is a private id for the table
enum { ULT_WK_SNAKE_NIKITA_MISSILE = 0x195, ULT_SNAKE_ARTICLE_NIKITA = 5, ULT_SNAKE_ARTICLE_NIKITA_MISSILE = 0x7F95, ULT_WS_NMIS_FLY = 0, ULT_WS_NMIS_EXPLOSION = 2 };
// ArticleModule::set_flag(self, article, bool, flag) from a game script: the flags of the fighter's articles that make a wave 5 weapon (Snake's launcher: SHOOT)
void ult_article_set_flag(World *w, Entity *owner, s32 article_id, bool on, u32 flag);

// Pac-Man: the trampoline of the up special (WEAPON_KIND_PACMAN_TRAMPOLINE 0x13F, FIGHTER_PACMAN_GENERATE_ARTICLE_TRAMPOLINE 1): the bounce animation START (1 in the trace), then the wait (2)
enum { ULT_WK_PACMAN_TRAMPOLINE = 0x13F, ULT_PACMAN_ARTICLE_TRAMPOLINE = 1, ULT_WS_TRAMP_START = 1, ULT_WS_TRAMP_WAIT = 2, ULT_WS_TRAMP_BREAK = 3 };

// Lucas: PK Freeze (MOVE 0, TAME 1, BANG 2, NO_BANG 3: Ness's PK Flash's statuses and flow, in ult_article.c), PK Fire (SHOOT, PILLAR), PK Thunder
enum { ULT_WK_LUCAS_PK_FREEZE = 0x161, ULT_WK_LUCAS_PK_FIRE = 0x162, ULT_WK_LUCAS_PK_THUNDER = 0x163, ULT_WK_LUCAS_DOSEITABLE = 0x167, ULT_LUCAS_ARTICLE_DOSEITABLE = 6, ULT_LUCAS_ARTICLE_PK_FREEZE = 0, ULT_LUCAS_ARTICLE_PK_FIRE = 1, ULT_LUCAS_ARTICLE_PK_THUNDER = 2 };
// Ness (wave 27b, status_interpreter.md 43b): PK Fire (WEAPON_KIND_NESS_PK_FIRE 0x60, article 1) and PK Thunder (0x61, article 2) run on Lucas's models (the same statuses and params)
enum { ULT_WK_NESS_PK_FIRE = 0x60, ULT_WK_NESS_PK_THUNDER = 0x61, ULT_NESS_ARTICLE_PK_FIRE = 1, ULT_NESS_ARTICLE_PK_THUNDER = 2 };
// Ness's yo-yo head (WEAPON_KIND_NESS_YOYO_HEAD 0x66, FIGHTER_NESS_GENERATE_ARTICLE_YOYO_HEAD 7): the up / down smash's boxes are its own (ult_article_scripted.inc, claim ult.ness.yoyo-hit)
enum { ULT_WK_NESS_YOYO_HEAD = 0x66, ULT_NESS_ARTICLE_YOYO_HEAD = 7 };
void ult_ness_yoyo_generate(World *w, Entity *owner);

// Piranha Plant (packun): the spike ball Ptooie spits (WEAPON_KIND_PACKUN_SPIKEBALL 0x1E8, FIGHTER_PACKUN_GENERATE_ARTICLE_SPIKEBALL 0; claims ult.packun.ball-*): START 0 rides the plant, LOOP 1 rises
// over it while the button is held, WAIT 2 falls until the plant catches it (or, the plant in SPECIAL_N_SHOOT, to its mouth), SHOOT 4 flies off blown, HOP 6 bounces on the floor. The status
// code asks about it through four natives.
enum { ULT_WK_PACKUN_SPIKEBALL = 0x1E8, ULT_PACKUN_ARTICLE_SPIKEBALL = 0, ULT_WS_PBALL_START = 0, ULT_WS_PBALL_LOOP = 1, ULT_WS_PBALL_WAIT = 2, ULT_WS_PBALL_SHOOT = 4, ULT_WS_PBALL_HOP = 6 };
bool ult_article_packun_ball_alive(World *w, Entity *owner);
bool ult_article_packun_ball_pos(World *w, Entity *owner, Vec2 *out);
bool ult_article_packun_ball_linked(World *w, Entity *owner);
void ult_article_packun_ball_event(World *w, Entity *owner, s32 status);

// Mario (wave 27b, status_interpreter.md 43b): F.L.U.D.D.'s pump (WEAPON_KIND_MARIO_PUMP 0x17, FIGHTER_MARIO_GENERATE_ARTICLE_PUMP 2: WAIT 0, SHOOT 1) and its water (WEAPON_KIND_MARIO_PUMP_WATER 0x18:
// REGULAR 0, CLASH 1); the water's article id is a private one for the table (the pump makes it)
enum { ULT_WK_MARIO_PUMP = 0x17, ULT_WK_MARIO_PUMP_WATER = 0x18, ULT_MARIO_ARTICLE_PUMP = 2, ULT_MARIO_ARTICLE_PUMP_WATER = 0x7F18 };

// Yoshi (wave 28a, status_interpreter.md 44a): the egg (WEAPON_KIND_YOSHI_TAMAGO 0x39: THROWED 0, BURST 1, HAVE 2); its article id is a private one for the table. The fighter's move script flags
// EGG_APPEAR / EGG_SHOOT (0x2100000C / 0x2100000D of Egg Throw) make and throw it
enum { ULT_WK_YOSHI_TAMAGO = 0x39, ULT_YOSHI_ARTICLE_TAMAGO = 1, ULT_WK_YOSHI_STAR = 0x38, ULT_YOSHI_ARTICLE_STAR = 0 };   // (FIGHTER_YOSHI_GENERATE_ARTICLE_*: the Yoshi Bomb's stars are WEAPON_KIND_YOSHI_STAR, MOVE 0)
void ult_yoshi_egg_appear(World *w, Entity *owner);
void ult_yoshi_egg_shoot(World *w, Entity *owner);
