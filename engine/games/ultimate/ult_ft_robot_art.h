// ult_ft_robot_art.h — R.O.B.'s Gyro (WEAPON_KIND_ROBOT_GYRO 0xB7 = 183, article FIGHTER_ROBOT_GENERATE_ARTICLE_GYRO 0) and its holder (WEAPON_KIND_ROBOT_GYROHOLDER
// 0xB8 = 184, article 1); claims ult.robot.gyro-*, research/ultimate/status_interpreter.md section 51d.
#pragma once
enum { ULT_WK_ROBOT_GYRO = 183, ULT_WK_ROBOT_GYROHOLDER = 184, ULT_ROBOT_ARTICLE_GYRO = 0, ULT_ROBOT_ARTICLE_GYROHOLDER = 1 };
void ult_robgyro_fighter_status(World *w, Entity *owner, s32 status);   // R.O.B.'s statuses move the Gyro and its holder (ult_ft_robot_art.inc)
void ult_robgyro_throw(World *w, Entity *owner);                        // sv_item::create_item_init_normal_safe_pos(ITEM_KIND_ROBOTGYRO ...): the Gyro leaves the arm
