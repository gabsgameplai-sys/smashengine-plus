// ult_ft_duckhunt_art_gunman.h — Duck Hunt's Wild Gunman (WEAPON_KIND_DUCKHUNT_GUNMAN 286 = 0x11E, article FIGHTER_DUCKHUNT_GENERATE_ARTICLE_GUNMAN 0) and the shot he fires
// (0x11F = 287, made by the Gunman himself; claims ult.duckhunt.gunman-*).
#pragma once
enum { ULT_WK_DH_GUNMAN = 286, ULT_WK_DH_GUNMAN_BULLET = 287, ULT_DUCKHUNT_ARTICLE_GUNMAN = 0, ULT_WS_GUNMAN_READY = 0, ULT_WS_GUNMAN_SHOOT = 1, ULT_WS_GUNMAN_DEAD = 2 };
// The Gunman's kind (WORK_ID_KIND 0 .. 4: hige, noppo, kurofuku, sonburero, boss) for the draw layer (PB-U-GLOW), -1 for any other article
s32 ult_dhg_kind(const Entity *e);
