#!/usr/bin/env python3
"""Ask a MIPS-targeted clang for SSB64 struct layouts and symbol addresses, and emit a C header.

Offsets come from compiling the decomp's own headers for big-endian o32 MIPS, the same
layout rules IDO uses. Addresses come from the ELF of a matching decomp build. Nothing is
typed in by hand, so the probe can't drift from the decomp.

    tools/ssb64_layout.py > probes/n64/ssb64_layout.h
"""
import os
import re
import subprocess
import sys
import tempfile

DECOMP = os.path.expanduser(os.environ.get("SSB64_DECOMP", "~/decomps/ssb64"))
ELF = os.path.expanduser(os.environ.get("SSB64_ELF", "~/ssb-decomp-re/build/smashbrothers.us.elf"))
LLVM = "/opt/homebrew/opt/llvm/bin"

CLANG = [f"{LLVM}/clang", "-target", "mips-unknown-none-elf", "-mabi=32", "-march=mips3", "-EB", "-w",
         "-I", f"{DECOMP}/include", "-I", f"{DECOMP}/src",
         "-DF3DEX_GBI_2", "-D_MIPS_SZLONG=32", "-DNDEBUG", "-D_FINALROM", "-DREGION_US",
         "-DNON_MATCHING", "-D_LANGUAGE_C"]

HEADERS = ["ft/fighter.h", "wp/weapon.h", "it/item.h", "sys/controller.h", "sc/scene.h", "gr/ground.h"]

# (macro name, C integer constant expression). Offsets, sizes and enum values alike.
QUERIES = [
    # FTStruct (src/ft/fttypes.h)
    ("FT_SIZE", "sizeof(FTStruct)"),
    ("FT_FKIND", "offsetof(FTStruct, fkind)"),
    ("FT_PLAYER", "offsetof(FTStruct, player)"),
    ("FT_STATUS_TOTAL_TICS", "offsetof(FTStruct, status_total_tics)"),
    ("FT_STATUS_ID", "offsetof(FTStruct, status_id)"),
    ("FT_MOTION_ID", "offsetof(FTStruct, motion_id)"),
    ("FT_PERCENT_DAMAGE", "offsetof(FTStruct, percent_damage)"),
    ("FT_HITLAG_TICS", "offsetof(FTStruct, hitlag_tics)"),
    ("FT_LR", "offsetof(FTStruct, lr)"),
    ("FT_VEL_AIR", "offsetof(FTStruct, physics.vel_air)"),
    ("FT_VEL_DAMAGE_AIR", "offsetof(FTStruct, physics.vel_damage_air)"),
    ("FT_VEL_GROUND", "offsetof(FTStruct, physics.vel_ground)"),
    ("FT_VEL_DAMAGE_GROUND", "offsetof(FTStruct, physics.vel_damage_ground)"),
    ("FT_FLOOR_LINE_ID", "offsetof(FTStruct, coll_data.floor_line_id)"),
    ("FT_JUMPS_USED", "offsetof(FTStruct, jumps_used)"),
    ("FT_GA", "offsetof(FTStruct, ga)"),
    ("FT_PL_BUTTON_HOLD", "offsetof(FTStruct, input.pl.button_hold)"),
    ("FT_PL_STICK_RANGE", "offsetof(FTStruct, input.pl.stick_range)"),
    ("FT_TAP_STICK_X", "offsetof(FTStruct, tap_stick_x)"),
    ("FT_VEL_JOSTLE_X", "offsetof(FTStruct, physics.vel_jostle_x)"),
    ("FT_VEL_JOSTLE_Z", "offsetof(FTStruct, physics.vel_jostle_z)"),
    ("FT_MAP_COLL", "offsetof(FTStruct, coll_data.map_coll)"),
    ("FT_HITSTUN_TICS", "offsetof(FTStruct, status_vars.common.damage.hitstun_tics)"),
    # Hits (probes/TRACE.md §2.1)
    ("FT_PLAYER_NUM", "offsetof(FTStruct, player_num)"),
    ("FT_HANDICAP", "offsetof(FTStruct, handicap)"),
    ("FT_SHIELD_HEALTH", "offsetof(FTStruct, shield_health)"),
    ("FT_ATTACK_COLLS", "offsetof(FTStruct, attack_colls)"),
    ("FT_MOTION_ATTACK_ID", "offsetof(FTStruct, motion_attack_id)"),
    ("FT_MOTION_COUNT", "offsetof(FTStruct, motion_count)"),
    ("FT_INVINCIBLE_TICS", "offsetof(FTStruct, invincible_tics)"),
    ("FT_INTANGIBLE_TICS", "offsetof(FTStruct, intangible_tics)"),
    ("FT_SPECIAL_HITSTATUS", "offsetof(FTStruct, special_hitstatus)"),
    ("FT_STAR_INVINCIBLE_TICS", "offsetof(FTStruct, star_invincible_tics)"),
    ("FT_STAR_HITSTATUS", "offsetof(FTStruct, star_hitstatus)"),
    ("FT_HITSTATUS", "offsetof(FTStruct, hitstatus)"),
    ("FT_DAMAGE_COLLS", "offsetof(FTStruct, damage_colls)"),
    ("FT_DAMAGE_COLLS_NUM", "sizeof(((FTStruct *)0)->damage_colls) / sizeof(FTDamageColl)"),
    ("FT_HITLAG_MUL", "offsetof(FTStruct, hitlag_mul)"),
    ("FT_ATTACK_DAMAGE", "offsetof(FTStruct, attack_damage)"),
    ("FT_ATTACK_SHIELD_PUSH", "offsetof(FTStruct, attack_shield_push)"),
    ("FT_ATTACK_REBOUND", "offsetof(FTStruct, attack_rebound)"),
    ("FT_SHIELD_DAMAGE", "offsetof(FTStruct, shield_damage)"),
    ("FT_SHIELD_DAMAGE_TOTAL", "offsetof(FTStruct, shield_damage_total)"),
    ("FT_DAMAGE_LAG", "offsetof(FTStruct, damage_lag)"),
    ("FT_DAMAGE_KNOCKBACK", "offsetof(FTStruct, damage_knockback)"),
    ("FT_DAMAGE_QUEUE", "offsetof(FTStruct, damage_queue)"),
    ("FT_DAMAGE_ANGLE", "offsetof(FTStruct, damage_angle)"),
    ("FT_DAMAGE_ELEMENT", "offsetof(FTStruct, damage_element)"),
    ("FT_DAMAGE_LR", "offsetof(FTStruct, damage_lr)"),
    ("FT_DAMAGE_PLAYER", "offsetof(FTStruct, damage_player)"),
    ("FT_DAMAGE_KIND", "offsetof(FTStruct, damage_kind)"),
    ("FT_DAMAGE_MUL", "offsetof(FTStruct, damage_mul)"),
    ("FT_KNOCKBACK_RESIST_PASSIVE", "offsetof(FTStruct, knockback_resist_passive)"),
    ("FT_KNOCKBACK_RESIST_STATUS", "offsetof(FTStruct, knockback_resist_status)"),
    ("FT_CATCH_GOBJ", "offsetof(FTStruct, catch_gobj)"),
    ("FT_CAPTURE_GOBJ", "offsetof(FTStruct, capture_gobj)"),
    ("FT_JOINTS", "offsetof(FTStruct, joints)"),
    ("FT_ATTR", "offsetof(FTStruct, attr)"),
    ("FTATTR_WEIGHT", "offsetof(FTAttributes, weight)"),
    ("K_JOINT_YROTN", "nFTPartsJointYRotN"),
    ("FTATK_SIZE", "sizeof(FTAttackColl)"),
    ("FTATK_NUM", "sizeof(((FTStruct *)0)->attack_colls) / sizeof(FTAttackColl)"),
    ("FTATK_STATE", "offsetof(FTAttackColl, attack_state)"),
    ("FTATK_GROUP_ID", "offsetof(FTAttackColl, group_id)"),
    ("FTATK_JOINT_ID", "offsetof(FTAttackColl, joint_id)"),
    ("FTATK_DAMAGE", "offsetof(FTAttackColl, damage)"),
    ("FTATK_ELEMENT", "offsetof(FTAttackColl, element)"),
    ("FTATK_OFFSET", "offsetof(FTAttackColl, offset)"),
    ("FTATK_SIZE_F", "offsetof(FTAttackColl, size)"),
    ("FTATK_ANGLE", "offsetof(FTAttackColl, angle)"),
    ("FTATK_KB_SCALE", "offsetof(FTAttackColl, knockback_scale)"),
    ("FTATK_KB_WEIGHT", "offsetof(FTAttackColl, knockback_weight)"),
    ("FTATK_KB_BASE", "offsetof(FTAttackColl, knockback_base)"),
    ("FTATK_SHIELD_DAMAGE", "offsetof(FTAttackColl, shield_damage)"),
    ("FTATK_MOTION_COUNT", "offsetof(FTAttackColl, motion_count)"),
    ("FTATK_POS_CURR", "offsetof(FTAttackColl, pos_curr)"),
    ("FTATK_POS_PREV", "offsetof(FTAttackColl, pos_prev)"),
    ("FTATK_RECORDS", "offsetof(FTAttackColl, attack_records)"),
    ("FTATK_RECORDS_NUM", "GMATTACKREC_NUM_MAX"),
    ("GMATKREC_SIZE", "sizeof(GMAttackRecord)"),
    ("GMATKREC_VICTIM_GOBJ", "offsetof(GMAttackRecord, victim_gobj)"),
    ("GMATKREC_FLAGS", "offsetof(GMAttackRecord, victim_flags)"),
    ("K_ATTACK_STATE_OFF", "nGMAttackStateOff"),
    ("FTDMG_SIZE", "sizeof(FTDamageColl)"),
    ("FTDMG_HITSTATUS", "offsetof(FTDamageColl, hitstatus)"),
    ("FTDMG_JOINT_ID", "offsetof(FTDamageColl, joint_id)"),
    ("FTDMG_JOINT", "offsetof(FTDamageColl, joint)"),
    ("FTDMG_PLACEMENT", "offsetof(FTDamageColl, placement)"),
    ("FTDMG_IS_GRABBABLE", "offsetof(FTDamageColl, is_grabbable)"),
    ("FTDMG_OFFSET", "offsetof(FTDamageColl, offset)"),
    ("FTDMG_SIZE_V", "offsetof(FTDamageColl, size)"),
    ("K_HITSTATUS_NONE", "nGMHitStatusNone"),
    ("K_HITSTATUS_NORMAL", "nGMHitStatusNormal"),
    ("K_HITSTATUS_INVINCIBLE", "nGMHitStatusInvincible"),
    ("K_HITSTATUS_INTANGIBLE", "nGMHitStatusIntangible"),
    ("FTPARTS_MTX_TRANSLATE", "offsetof(FTParts, mtx_translate)"),
    ("FTPARTS_MTX_VALID", "offsetof(FTParts, unk_dobjtrans_0x5)"),
    ("DOBJ_USER_DATA", "offsetof(DObj, user_data)"),
    ("DOBJ_SCALE", "offsetof(DObj, scale.vec.f)"),
    ("MPOBJCOLL_TOP", "offsetof(MPObjectColl, top)"),
    ("MPOBJCOLL_CENTER", "offsetof(MPObjectColl, center)"),
    ("MPOBJCOLL_BOTTOM", "offsetof(MPObjectColl, bottom)"),
    ("MPOBJCOLL_WIDTH", "offsetof(MPObjectColl, width)"),
    ("DOBJ_ANIM_SPEED", "offsetof(DObj, anim_speed)"),
    ("K_STATUS_SPECIAL_START", "nFTCommonStatusSpecialStart"),
    # Weapons (projectiles; src/wp/wptypes.h) and the fighters' reflector (probes/TRACE.md §2.2)
    ("FT_SPECIAL_COLL", "offsetof(FTStruct, special_coll)"),
    ("FT_REFLECT_DAMAGE", "offsetof(FTStruct, reflect_damage)"),
    ("FTSPC_KIND", "offsetof(FTSpecialColl, kind)"),
    ("FTSPC_JOINT_ID", "offsetof(FTSpecialColl, joint_id)"),
    ("FTSPC_OFFSET", "offsetof(FTSpecialColl, offset)"),
    ("FTSPC_SIZE", "offsetof(FTSpecialColl, size)"),
    ("FTSPC_DAMAGE_RESIST", "offsetof(FTSpecialColl, damage_resist)"),
    ("WP_WEAPON_GOBJ", "offsetof(WPStruct, weapon_gobj)"),
    ("WP_OWNER_GOBJ", "offsetof(WPStruct, owner_gobj)"),
    ("WP_KIND", "offsetof(WPStruct, kind)"),
    ("WP_PLAYER", "offsetof(WPStruct, player)"),
    ("WP_LR", "offsetof(WPStruct, lr)"),
    ("WP_VEL_GROUND", "offsetof(WPStruct, physics.vel_ground)"),
    ("WP_VEL_AIR", "offsetof(WPStruct, physics.vel_air)"),
    ("WP_FLOOR_LINE_ID", "offsetof(WPStruct, coll_data.floor_line_id)"),
    ("WP_GA", "offsetof(WPStruct, ga)"),
    ("WP_ATTACK_COLL", "offsetof(WPStruct, attack_coll)"),
    ("WP_HIT_NORMAL_DAMAGE", "offsetof(WPStruct, hit_normal_damage)"),
    ("WP_HIT_REFRESH_DAMAGE", "offsetof(WPStruct, hit_refresh_damage)"),
    ("WP_HIT_ATTACK_DAMAGE", "offsetof(WPStruct, hit_attack_damage)"),
    ("WP_HIT_SHIELD_DAMAGE", "offsetof(WPStruct, hit_shield_damage)"),
    ("WP_REFLECT_GOBJ", "offsetof(WPStruct, reflect_gobj)"),
    ("WP_ABSORB_GOBJ", "offsetof(WPStruct, absorb_gobj)"),
    ("WP_GROUP_ID", "offsetof(WPStruct, group_id)"),
    ("WP_LIFETIME", "offsetof(WPStruct, lifetime)"),
    ("WPATK_STATE", "offsetof(WPAttackColl, attack_state)"),
    ("WPATK_DAMAGE", "offsetof(WPAttackColl, damage)"),
    ("WPATK_STALE", "offsetof(WPAttackColl, stale)"),
    ("WPATK_ELEMENT", "offsetof(WPAttackColl, element)"),
    ("WPATK_OFFSETS", "offsetof(WPAttackColl, offsets)"),
    ("WPATK_SIZE_F", "offsetof(WPAttackColl, size)"),
    ("WPATK_ANGLE", "offsetof(WPAttackColl, angle)"),
    ("WPATK_KB_SCALE", "offsetof(WPAttackColl, knockback_scale)"),
    ("WPATK_KB_WEIGHT", "offsetof(WPAttackColl, knockback_weight)"),
    ("WPATK_KB_BASE", "offsetof(WPAttackColl, knockback_base)"),
    ("WPATK_SHIELD_DAMAGE", "offsetof(WPAttackColl, shield_damage)"),
    ("WPATK_PRIORITY", "offsetof(WPAttackColl, priority)"),
    ("WPATK_INTERACT_MASK", "offsetof(WPAttackColl, interact_mask)"),
    ("WPATK_MOTION_COUNT", "offsetof(WPAttackColl, motion_count)"),
    ("WPATK_ATTACK_COUNT", "offsetof(WPAttackColl, attack_count)"),
    ("WPATK_ATTACK_POS", "offsetof(WPAttackColl, attack_pos)"),
    ("WPATK_RECORDS", "offsetof(WPAttackColl, attack_records)"),
    ("WPATKPOS_SIZE", "sizeof(WPAttackPos)"),
    ("WPATKPOS_CURR", "offsetof(WPAttackPos, pos_curr)"),
    ("WPATKPOS_PREV", "offsetof(WPAttackPos, pos_prev)"),
    # Items made by fighters (src/it/ittypes.h; Ness's PK Fire pillar): the item link is dumped with the weapons
    ("IT_ITEM_GOBJ", "offsetof(ITStruct, item_gobj)"),
    ("IT_OWNER_GOBJ", "offsetof(ITStruct, owner_gobj)"),
    ("IT_KIND", "offsetof(ITStruct, kind)"),
    ("IT_PLAYER", "offsetof(ITStruct, player)"),
    ("IT_LR", "offsetof(ITStruct, lr)"),
    ("IT_VEL_GROUND", "offsetof(ITStruct, physics.vel_ground)"),
    ("IT_VEL_AIR", "offsetof(ITStruct, physics.vel_air)"),
    ("IT_FLOOR_LINE_ID", "offsetof(ITStruct, coll_data.floor_line_id)"),
    ("IT_GA", "offsetof(ITStruct, ga)"),
    ("IT_ATTACK_COLL", "offsetof(ITStruct, attack_coll)"),
    ("IT_LIFETIME", "offsetof(ITStruct, lifetime)"),
    ("IT_HITLAG_TICS", "offsetof(ITStruct, hitlag_tics)"),
    # the common items (the spawner's and containers' trace, probes/TRACE.md §2.2)
    ("IT_PERCENT_DAMAGE", "offsetof(ITStruct, percent_damage)"),
    ("IT_MULTI", "offsetof(ITStruct, multi)"),
    ("IT_PROC_UPDATE", "offsetof(ITStruct, proc_update)"),
    ("IT_PROC_MAP", "offsetof(ITStruct, proc_map)"),
    ("IT_ITEM_VARS", "offsetof(ITStruct, item_vars)"),
    ("IT_DAMAGE_COLL", "offsetof(ITStruct, damage_coll)"),
    ("ITDMG_HITSTATUS", "offsetof(ITDamageColl, hitstatus)"),
    ("ITAPPEAR_SPAWN_WAIT", "offsetof(ITAppearActor, spawn_wait)"),
    ("ITATK_STATE", "offsetof(ITAttackColl, attack_state)"),
    ("ITATK_DAMAGE", "offsetof(ITAttackColl, damage)"),
    ("ITATK_THROW_MUL", "offsetof(ITAttackColl, throw_mul)"),
    ("ITATK_STALE", "offsetof(ITAttackColl, stale)"),
    ("ITATK_ELEMENT", "offsetof(ITAttackColl, element)"),
    ("ITATK_OFFSETS", "offsetof(ITAttackColl, offsets)"),
    ("ITATK_SIZE_F", "offsetof(ITAttackColl, size)"),
    ("ITATK_ANGLE", "offsetof(ITAttackColl, angle)"),
    ("ITATK_KB_SCALE", "offsetof(ITAttackColl, knockback_scale)"),
    ("ITATK_KB_WEIGHT", "offsetof(ITAttackColl, knockback_weight)"),
    ("ITATK_KB_BASE", "offsetof(ITAttackColl, knockback_base)"),
    ("ITATK_SHIELD_DAMAGE", "offsetof(ITAttackColl, shield_damage)"),
    ("ITATK_PRIORITY", "offsetof(ITAttackColl, priority)"),
    ("ITATK_INTERACT_MASK", "offsetof(ITAttackColl, interact_mask)"),
    ("ITATK_MOTION_COUNT", "offsetof(ITAttackColl, motion_count)"),
    ("ITATK_ATTACK_COUNT", "offsetof(ITAttackColl, attack_count)"),
    ("ITATK_ATTACK_POS", "offsetof(ITAttackColl, attack_pos)"),
    ("ITATK_RECORDS", "offsetof(ITAttackColl, attack_records)"),
    ("ITATKPOS_SIZE", "sizeof(ITAttackPos)"),
    ("ITATKPOS_CURR", "offsetof(ITAttackPos, pos_curr)"),
    ("ITATKPOS_PREV", "offsetof(ITAttackPos, pos_prev)"),
    ("K_LINK_ITEM", "nGCCommonLinkIDItem"),
    ("K_ITKIND_NESS_PKFIRE", "nITKindNessPKFire"),
    ("K_ITKIND_LINK_BOMB", "nITKindLinkBomb"),
    ("K_LINK_WEAPON", "nGCCommonLinkIDWeapon"),
    ("K_PLAYERS_MAX", "GMCOMMON_PLAYERS_MAX"),
    ("DOBJ_ROTATE", "offsetof(DObj, rotate.vec.f)"),
    ("DOBJ_CHILD", "offsetof(DObj, child)"),
    # GObj / DObj (src/sys/objtypes.h)
    ("GOBJ_LINK_NEXT", "offsetof(GObj, link_next)"),
    ("GOBJ_OBJ", "offsetof(GObj, obj)"),
    ("GOBJ_ANIM_FRAME", "offsetof(GObj, anim_frame)"),
    ("GOBJ_USER_DATA", "offsetof(GObj, user_data)"),
    ("DOBJ_TRANSLATE", "offsetof(DObj, translate.vec.f)"),
    # The battle camera (src/sys/objtypes.h CObj; src/gm/gmcamera.c gGMCameraGObj)
    ("COBJ_VIEWPORT", "offsetof(CObj, viewport)"),
    ("COBJ_PERSP_FOVY", "offsetof(CObj, projection.persp.fovy)"),
    ("COBJ_PERSP_ASPECT", "offsetof(CObj, projection.persp.aspect)"),
    ("COBJ_PERSP_NEAR", "offsetof(CObj, projection.persp.near)"),
    ("COBJ_PERSP_FAR", "offsetof(CObj, projection.persp.far)"),
    ("COBJ_EYE", "offsetof(CObj, vec.eye)"),
    ("COBJ_AT", "offsetof(CObj, vec.at)"),
    ("COBJ_UP", "offsetof(CObj, vec.up)"),
    # Controller (src/sys/controller.h)
    ("SYCONTROLLER_SIZE", "sizeof(SYController)"),
    ("SYCONTROLLER_BUTTON_HOLD", "offsetof(SYController, button_hold)"),
    ("SYCONTROLLER_BUTTON_TAP", "offsetof(SYController, button_tap)"),
    ("SYCONTROLLER_BUTTON_UPDATE", "offsetof(SYController, button_update)"),
    ("SYCONTROLLER_BUTTON_RELEASE", "offsetof(SYController, button_release)"),
    ("SYCONTROLLER_STICK_RANGE", "offsetof(SYController, stick_range)"),
    # Scene / battle state (src/sc/sctypes.h)
    ("SCDATA_SCENE_CURR", "offsetof(SCCommonData, scene_curr)"),
    ("SCDATA_SCENE_PREV", "offsetof(SCCommonData, scene_prev)"),
    ("SCDATA_GKIND", "offsetof(SCCommonData, gkind)"),
    ("BS_GKIND", "offsetof(SCBattleState, gkind)"),
    ("BS_GAME_RULES", "offsetof(SCBattleState, game_rules)"),
    ("BS_PL_COUNT", "offsetof(SCBattleState, pl_count)"),
    ("BS_CP_COUNT", "offsetof(SCBattleState, cp_count)"),
    ("BS_TIME_LIMIT", "offsetof(SCBattleState, time_limit)"),
    ("BS_STOCKS", "offsetof(SCBattleState, stocks)"),
    ("BS_ITEM_TOGGLES", "offsetof(SCBattleState, item_toggles)"),
    ("BS_GAME_STATUS", "offsetof(SCBattleState, game_status)"),
    ("BS_TIME_PASSED", "offsetof(SCBattleState, time_passed)"),
    ("BS_ITEM_APPEARANCE_RATE", "offsetof(SCBattleState, item_appearance_rate)"),
    ("BS_PLAYERS", "offsetof(SCBattleState, players)"),
    ("SCPLAYER_SIZE", "sizeof(SCPlayerData)"),
    ("SCPLAYER_LEVEL", "offsetof(SCPlayerData, level)"),
    ("SCPLAYER_HANDICAP", "offsetof(SCPlayerData, handicap)"),
    ("SCPLAYER_PKIND", "offsetof(SCPlayerData, pkind)"),
    ("SCPLAYER_FKIND", "offsetof(SCPlayerData, fkind)"),
    ("SCPLAYER_TEAM", "offsetof(SCPlayerData, team)"),
    ("SCPLAYER_PLAYER", "offsetof(SCPlayerData, player)"),
    ("SCPLAYER_COSTUME", "offsetof(SCPlayerData, costume)"),
    ("SCPLAYER_SHADE", "offsetof(SCPlayerData, shade)"),
    ("SCPLAYER_COLOR", "offsetof(SCPlayerData, color)"),
    ("SCPLAYER_TAG", "offsetof(SCPlayerData, tag)"),
    ("SCPLAYER_IS_SINGLE_STOCKICON", "offsetof(SCPlayerData, is_single_stockicon)"),
    ("SCPLAYER_FIGHTER_GOBJ", "offsetof(SCPlayerData, fighter_gobj)"),
    ("SCPLAYER_STOCK_DAMAGE_ALL", "offsetof(SCPlayerData, stock_damage_all)"),
    ("SCPLAYER_STOCK_COUNT", "offsetof(SCPlayerData, stock_count)"),
    ("SCPLAYER_STALE_ID", "offsetof(SCPlayerData, stale_id)"),
    ("SCPLAYER_STALE_INFO", "offsetof(SCPlayerData, stale_info)"),
    ("SCPLAYER_STALE_NUM", "sizeof(((SCPlayerData *)0)->stale_info) / sizeof(((SCPlayerData *)0)->stale_info[0])"),
    ("SCPLAYER_STALE_SIZE", "sizeof(((SCPlayerData *)0)->stale_info[0])"),
    # Enum values
    ("K_SCENE_VSBATTLE", "nSCKindVSBattle"),
    ("K_SCENE_VSRESULTS", "nSCKindVSResults"),
    ("K_STATUS_GO", "nSCBattleGameStatusGo"),
    ("K_PKIND_MAN", "nFTPlayerKindMan"),
    ("K_PKIND_NOT", "nFTPlayerKindNot"),
    ("K_PKIND_COM", "nFTPlayerKindCom"),
    ("K_GAMERULE_TIME", "SCBATTLE_GAMERULE_TIME"),
    ("K_GAMERULE_STOCK", "SCBATTLE_GAMERULE_STOCK"),
    ("K_TIMELIMIT_INFINITE", "SCBATTLE_TIMELIMIT_INFINITE"),
    ("K_GR_LAST", "nGRKindLast"),
    ("K_GR_PUPUPU", "nGRKindPupupu"),
    ("K_GR_CASTLE", "nGRKindCastle"),
    ("K_FT_MARIO", "nFTKindMario"),
    ("K_FT_FOX", "nFTKindFox"),
    ("K_FT_DONKEY", "nFTKindDonkey"),
    ("K_FT_SAMUS", "nFTKindSamus"),
    ("K_FT_LUIGI", "nFTKindLuigi"),
    ("K_FT_LINK", "nFTKindLink"),
    ("K_FT_YOSHI", "nFTKindYoshi"),
    ("K_FT_CAPTAIN", "nFTKindCaptain"),
    ("K_FT_KIRBY", "nFTKindKirby"),
    ("K_FT_PIKACHU", "nFTKindPikachu"),
    ("K_FT_PURIN", "nFTKindPurin"),
    ("K_FT_NESS", "nFTKindNess"),
]

# Symbols the probe needs; addresses come from the ELF.
SYMBOLS = ["gcRunAll", "scManagerRunLoop", "gSCManagerSceneData", "gSCManagerTransferBattleState",
           "gSCManagerBattleState", "gSYControllerDevices", "gGCCommonLinks", "sSYUtilsRandomSeed",
           "gMPCollisionUpdateTic", "dFTManagerDefaultFighterDesc", "scVSBattleStartBattle", "ftCommonAppearSetStatus",
           # Final Destination's wallpaper calls into the 1P game overlay (src/gr/grwallpaper.c)
           "grWallpaperMakeDecideKind", "sc1PGameBossInitWallpaper",
           "syUtilsRandUShort", "syUtilsRandFloat", "syUtilsRandIntRange",
           # hit detection and resolution (src/ft/ftmain.c, src/ft/ftcommon/ftcommondamage.c)
           "ftMainUpdateDamageStatFighter", "ftMainUpdateShieldStatFighter", "ftMainUpdateAttackStatFighter",
           "ftMainUpdateCatchStatFighter", "ftMainProcParams", "ftCommonDamageInitDamageVars",
           "ftCommonDamageGotoDamageStatus",
           # weapons (src/wp/wpmanager.c, src/wp/wpprocess.c, the fighter side in src/ft/ftmain.c)
           "wpManagerMakeWeapon", "ftMainUpdateDamageStatWeapon", "ftMainUpdateShieldStatWeapon",
           "ftMainUpdateReflectorStatWeapon", "ftMainUpdateAbsorbStatWeapon", "ftMainUpdateAttackStatWeapon",
           "wpProcessUpdateAttackStatWeapon",
           # items (src/it/itmanager.c; the fighter side in src/ft/ftmain.c): Ness's PK Fire pillar
           "itManagerMakeItem", "ftMainUpdateDamageStatItem", "ftMainUpdateShieldStatItem", "ftMainUpdateReflectorStatItem",
           # the random spawner's wait (src/it/itmanager.c)
           "gITManagerAppearActor",
           # the match-wide motion counter (move instances for staleness; ref: ftparam.c ftParamGetMotionCount)
           "gFTManagerMotionCount",
           # the battle camera (src/gm/gmcamera.c)
           "gGMCameraGObj",
           # the frame buffers (src/sys/scheduler.c): which tick a presented frame shows (m64probe --frames)
           "gSYSchedulerNextFramebuffer", "gSYSchedulerCurrentFramebuffer"]

# Functions whose returns the probe breaks on: every `jr $ra` inside the function, from the ELF's
# disassembly. Emitted as SYM_<fn>_RET<i> and SYM_<fn>_NRET.
RETURNS = ["ftMainProcParams", "ftCommonDamageInitDamageVars", "wpManagerMakeWeapon", "itManagerMakeItem"]

# Bitfields: (macro prefix, struct, field). Emitted as <prefix>_BYTE and <prefix>_MASK for a
# big-endian byte read, from clang's record layout (allocation order is MSB-first on MIPS BE).
BITFIELDS = [("FT_IS_FASTFALL", "FTStruct", "is_fastfall"), ("FT_IS_HITSTUN", "FTStruct", "is_hitstun"),
             ("FT_IS_SHIELD", "FTStruct", "is_shield"), ("FT_IS_CATCHSTATUS", "FTStruct", "is_catchstatus"),
             ("FT_IS_ATTACK_ACTIVE", "FTStruct", "is_attack_active"),
             ("FT_IS_KNOCKBACK_PAUSED", "FTStruct", "is_knockback_paused"),
             ("FT_IS_GHOST", "FTStruct", "is_ghost"),
             ("FTATK_IS_HIT_AIR", "FTAttackColl", "is_hit_air"), ("FTATK_IS_HIT_GROUND", "FTAttackColl", "is_hit_ground"),
             ("FTATK_CAN_REBOUND", "FTAttackColl", "can_rebound"), ("FTATK_IS_SCALE_POS", "FTAttackColl", "is_scale_pos"),
             ("FTATK_MOTION_ATTACK_ID", "FTAttackColl", "motion_attack_id"),
             ("GMHITFLAGS_HURT", "GMHitFlags", "is_interact_hurt"), ("GMHITFLAGS_SHIELD", "GMHitFlags", "is_interact_shield"),
             ("GMHITFLAGS_REFLECT", "GMHitFlags", "is_interact_reflect"),
             ("GMHITFLAGS_ABSORB", "GMHitFlags", "is_interact_absorb"),
             ("GMHITFLAGS_GROUP", "GMHitFlags", "group_id"), ("GMHITFLAGS_REHIT", "GMHitFlags", "timer_rehit"),
             ("FTDESC_IS_SKIP_ENTRY", "FTDesc", "is_skip_entry"),
             ("FT_IS_REFLECT", "FTStruct", "is_reflect"), ("FT_REFLECT_LR", "FTStruct", "reflect_lr"),
             ("FT_IS_ABSORB", "FTStruct", "is_absorb"),
             ("WP_IS_HITLAG_VICTIM", "WPStruct", "is_hitlag_victim"), ("WP_IS_HITLAG_WEAPON", "WPStruct", "is_hitlag_weapon"),
             ("WP_IS_STATIC_DAMAGE", "WPStruct", "is_static_damage"),
             ("WPATK_CAN_SETOFF", "WPAttackColl", "can_setoff"), ("WPATK_CAN_REHIT_FIGHTER", "WPAttackColl", "can_rehit_fighter"),
             ("WPATK_CAN_HOP", "WPAttackColl", "can_hop"), ("WPATK_CAN_REFLECT", "WPAttackColl", "can_reflect"),
             ("WPATK_CAN_ABSORB", "WPAttackColl", "can_absorb"), ("WPATK_CAN_SHIELD", "WPAttackColl", "can_shield"),
             ("WPATK_MOTION_ATTACK_ID", "WPAttackColl", "motion_attack_id"),
             ("ITATK_CAN_SETOFF", "ITAttackColl", "can_setoff"), ("ITATK_CAN_REHIT_FIGHTER", "ITAttackColl", "can_rehit_fighter"),
             ("ITATK_CAN_HOP", "ITAttackColl", "can_hop"), ("ITATK_CAN_REFLECT", "ITAttackColl", "can_reflect"),
             ("ITATK_CAN_SHIELD", "ITAttackColl", "can_shield"),
             ("ITATK_MOTION_ATTACK_ID", "ITAttackColl", "motion_attack_id"),
             ("IT_IS_ALLOW_PICKUP", "ITStruct", "is_allow_pickup"), ("IT_IS_HOLD", "ITStruct", "is_hold"),
             ("IT_TIMES_LANDED", "ITStruct", "times_landed"), ("IT_TIMES_THROWN", "ITStruct", "times_thrown"),
             ("IT_PICKUP_WAIT", "ITStruct", "pickup_wait")]

# Status-name tables: (C array name, enum prefix, header relative to src/). Names are the enum
# identifiers minus the prefix, indexed by their evaluated value.
NAME_TABLES = [("kSSB64CommonStatusNames", "nFTCommonStatus", "ft/ftdef.h")]


def evaluate(exprs):
    """Evaluate integer constant expressions via deliberately failing static asserts."""
    src = "".join(f'#include <{h}>\n' for h in HEADERS) + "#include <stddef.h>\n"
    src += "".join(f"_Static_assert(({e}) == -12345, \"q{i}\");\n" for i, e in enumerate(exprs))
    with tempfile.TemporaryDirectory() as tmp:
        c = os.path.join(tmp, "q.c")
        open(c, "w").write(src)
        pre = subprocess.run(CLANG + ["-E", c], capture_output=True, text=True, cwd=DECOMP).stdout
        # IDO accepts extern arrays of not-yet-complete struct types; clang rejects them. They
        # never affect layout, so drop them.
        pre = "\n".join(l for l in pre.splitlines()
                        if not re.match(r"^extern (FTStatusDesc|FTMotionDesc) ", l))
        i = os.path.join(tmp, "q.i")
        open(i, "w").write(pre)
        diag = subprocess.run(CLANG + ["-fsyntax-only", "-ferror-limit=0", "-x", "c", i],
                              capture_output=True, text=True).stderr
    vals = {}
    # clang: error: static assertion failed due to requirement '... == -12345': q3
    #        note: expression evaluates to '1234 == -12345'
    pending = None
    for line in diag.splitlines():
        m = re.search(r"static assertion failed .*: q(\d+)$", line)
        if m:
            pending = int(m.group(1))
            # a literal (e.g. a macro) is shown in the requirement itself, with no note
            lit = re.search(r"requirement '\(?(-?\d+)\)? == -12345'", line)
            if lit:
                vals[pending] = int(lit.group(1))
                pending = None
            continue
        m = re.search(r"note: expression evaluates to '(\d+) == -12345'", line)
        if m and pending is not None:
            vals[pending] = int(m.group(1))
            pending = None
    missing = [exprs[k] for k in range(len(exprs)) if k not in vals]
    if missing:
        errs = [l for l in diag.splitlines() if "error" in l and "static assertion" not in l][:10]
        sys.exit("could not evaluate: " + ", ".join(missing) + "\n" + "\n".join(errs))
    return [vals[k] for k in range(len(exprs))]


def bitfields():
    src = "".join(f"#include <{h}>\n" for h in HEADERS)
    types = sorted({t for _, t, _ in BITFIELDS})
    src += "".join(f"int q{i} = sizeof({t});\n" for i, t in enumerate(types))
    with tempfile.TemporaryDirectory() as tmp:
        c = os.path.join(tmp, "q.c")
        open(c, "w").write(src)
        pre = subprocess.run(CLANG + ["-E", c], capture_output=True, text=True, cwd=DECOMP).stdout
        pre = "\n".join(l for l in pre.splitlines() if not re.match(r"^extern (FTStatusDesc|FTMotionDesc) ", l))
        i = os.path.join(tmp, "q.i")
        open(i, "w").write(pre)
        dump = subprocess.run(CLANG + ["-fsyntax-only", "-Xclang", "-fdump-record-layouts", "-x", "c", i],
                              capture_output=True, text=True).stdout
    out = []
    for prefix, t, field in BITFIELDS:
        block = dump.split(f"| struct {t}\n", 1)[1].split("[sizeof=", 1)[0]
        # top-level member lines have exactly three spaces after the bar
        m = re.search(r"^\s*(\d+):(\d+)-(\d+) \|   \w+ " + field + r"$", block, re.M)
        if not m:
            sys.exit(f"bitfield {t}.{field} not found")
        byte, b0, b1 = int(m.group(1)), int(m.group(2)), int(m.group(3))
        width = b1 - b0 + 1
        byte, b0 = byte + b0 // 8, b0 % 8
        if b0 + width > 8:
            # spans bytes: read the aligned big-endian u32 holding it (MSB-first allocation)
            word = byte & ~3
            start = (byte - word) * 8 + b0
            if start + width > 32:
                sys.exit(f"bitfield {t}.{field} spans words; extend the generator")
            out.append((prefix, word, None, 32 - start - width, (1 << width) - 1))
            continue
        mask = ((1 << width) - 1) << (8 - b0 - width)
        out.append((prefix, byte, mask, None, None))
    return out


def name_tables():
    tables = []
    for arr, prefix, header in NAME_TABLES:
        text = open(os.path.join(DECOMP, "src", header)).read()
        names = sorted(set(re.findall(r"\b(" + prefix + r"\w+)\b", text)))
        vals = evaluate(names)
        by_val = {}
        for n, v in zip(names, vals):
            short = n[len(prefix):]
            # skip range markers like ...Start/End aliases when a real name shares the value
            if v not in by_val or by_val[v].endswith(("Start", "End")):
                by_val[v] = short
        tables.append((arr, by_val))
    return tables


def returns(names, syms):
    """Addresses of every `jr $ra` in each function, from the ELF's disassembly."""
    out = subprocess.run([f"{LLVM}/llvm-nm", "-S", ELF], capture_output=True, text=True, check=True).stdout
    sizes = {p[3]: int(p[1], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 4}
    res = {}
    for n in names:
        start = syms[n]
        dis = subprocess.run([f"{LLVM}/llvm-objdump", "-d", f"--start-address=0x{start:x}",
                              f"--stop-address=0x{start + sizes[n]:x}", ELF],
                             capture_output=True, text=True, check=True).stdout
        res[n] = [int(m.group(1), 16) for m in re.finditer(r"^\s*([0-9a-f]{8}):.*\tjr\t\$ra$", dis, re.M)]
        if not res[n]:
            sys.exit(f"no jr $ra in {n}")
    return res


def symbols(names):
    out = subprocess.run([f"{LLVM}/llvm-nm", ELF], capture_output=True, text=True, check=True).stdout
    table = {parts[2]: int(parts[0], 16) for parts in (l.split() for l in out.splitlines()) if len(parts) == 3}
    missing = [n for n in names if n not in table]
    if missing:
        sys.exit("symbols not in ELF: " + ", ".join(missing))
    return {n: table[n] for n in names}


def main():
    syms = SYMBOLS + sys.argv[1:]
    names, exprs = zip(*QUERIES)
    vals = evaluate(list(exprs))
    print("// Generated by tools/ssb64_layout.py from the SSB64 decomp. Do not edit.")
    print("#pragma once")
    for n, e, v in zip(names, exprs, vals):
        print(f"#define {n:<24} 0x{v:04X} // {e}")
    addrs = symbols(syms)
    for n, a in addrs.items():
        print(f"#define SYM_{n:<32} 0x{a:08X}u")
    for n, rets in returns(RETURNS, addrs).items():
        for i, a in enumerate(rets):
            print(f"#define SYM_{n + '_RET' + str(i):<32} 0x{a:08X}u")
        print(f"#define SYM_{n + '_NRET':<32} {len(rets)}")
    for prefix, byte, mask, shift, wmask in bitfields():
        if mask is None:
            print(f"#define {prefix}_WORD 0x{byte:04X}")
            print(f"#define {prefix}_SHIFT {shift}")
            print(f"#define {prefix}_WMASK 0x{wmask:X}")
            continue
        print(f"#define {prefix}_BYTE 0x{byte:04X}")
        print(f"#define {prefix}_MASK 0x{mask:02X}")
    for arr, by_val in name_tables():
        n = max(by_val) + 1
        print(f"static const char *const {arr}[{n}] = {{")
        for v in range(n):
            print(f'    "{by_val.get(v, "")}",')
        print("};")


if __name__ == "__main__":
    main()
