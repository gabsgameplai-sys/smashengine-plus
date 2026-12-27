// ult_ft_pikmin_art.h — Olimar's Pikmin (WEAPON_KIND_PIKMIN_PIKMIN 0x9d, article FIGHTER_PIKMIN_GENERATE_ARTICLE_PIKMIN 0; claims ult.pikmin.*).
#pragma once
enum { ULT_WK_PIKMIN = 157 };
// WEAPON_PIKMIN_PIKMIN_STATUS_KIND_*
enum {
    ULT_PK_WAIT = 0, ULT_PK_TURN = 1, ULT_PK_TURN_WAIT = 2, ULT_PK_PULL_START = 3, ULT_PK_PULL = 4, ULT_PK_PULL_LAND = 5, ULT_PK_FOLLOW = 6, ULT_PK_APPROACH = 7, ULT_PK_AIR_FOLLOW = 8,
    ULT_PK_LANDING = 9, ULT_PK_ATTACK_AIR = 14, ULT_PK_LW4_START = 18, ULT_PK_LW4 = 19, ULT_PK_HI4_START = 28, ULT_PK_HI4 = 29, ULT_PK_HI4_LANDING = 30, ULT_PK_FALL = 10, ULT_PK_JUMP = 12, ULT_PK_ATTACK_S4_START = 15, ULT_PK_ATTACK_S4 = 16, ULT_PK_ATTACK_S4_LAND = 17,
    ULT_PK_DEATH = 31, ULT_PK_HOLD = 20, ULT_PK_FLY = 21, ULT_PK_FLY_LAND = 22, ULT_PK_CLING = 23, ULT_PK_CLING_REMOVE = 25, ULT_PK_RESPOND = 26, ULT_PK_COMP = 27,
    ULT_PK_WING_IN = 52, ULT_PK_WING = 53, ULT_PK_WING_OUT = 54   // (wave 51h: the winged Pikmin of the up special, ult.pikmin.wing-*)
};
// Olimar's side (natives of ult_lua_nat.c)
void ult_pikmin_hold(World *w, Entity *owner);       // FighterSpecializer_Pikmin::hold_pikmin: the next Pikmin of the party goes to his hand
void ult_pikmin_throw(World *w, Entity *owner);      // the THROW flag of his SPECIAL_S: it leaves the hand
void ult_pikmin_release(World *w, Entity *owner);    // his SPECIAL_S ends with a Pikmin still held
bool ult_pikmin_party_full(const World *w, const Entity *owner);
void ult_pikmin_status_entered(World *w, Entity *owner, s32 status);   // Olimar's status change: his Pikmin follow on the same record (wave 51h)
void ult_pikmin_shoot_smash(World *w, Entity *owner);   // the up / down smash statuses' shoot call (wave 51h)
void ult_pikmin_link(World *w, Entity *owner, int which);   // sort_pikmin_no_change_status (0), reduce_pikmin_all (1), liberty_pikmin_all (2): wave 51h
// a clinging Pikmin's box (the hit stop of its damage is shorter for the victim; claim ult.pikmin.cling-stop)
bool ult_pikmin_cling_box(const Entity *e);
// the move a Pikmin's hit enters in Olimar's staleness queue (its status's: special_s, attack_s4_s, attack_hi4, attack_lw4, the aerial's), 0 for none (PT1219 round 4, claim ult.pikmin.stale)
s32 ult_pikmin_stale_move(const Entity *e);
s32 ult_pikmin_cling_stop_dec(const World *w, const Entity *e);
s32 ult_pikmin_cling_victim_stop(const World *w, const Entity *e, s32 n);
void ult_pikmin_shoot_s4(World *w, Entity *owner);   // the forward smash's SHOOT_PIKMIN flag
enum { ULT_PIKMIN_SPECIAL_S_STATUS = 0x1DD };       // FIGHTER_PIKMIN_STATUS_KIND_SPECIAL_S (477)
