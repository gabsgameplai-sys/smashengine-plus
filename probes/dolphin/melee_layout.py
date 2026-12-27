#!/usr/bin/env python3
"""Ask a PowerPC-targeted clang for Melee (GALE01 rev 2) struct layouts, enums and symbol
addresses, and emit the C header the Dolphin probe uses.

Offsets come from compiling the decomp's own headers for 32-bit big-endian PowerPC (the
decomp's own lint target, --target=ppc32-none-eabi). Addresses and sizes come from the
decomp's symbol map (config/GALE01/symbols.txt). Names come from the decomp's enums. Nothing
is typed in by hand, so the probe can't drift from the decomp.

    probes/dolphin/melee_layout.py > probes/dolphin/melee_layout.h
"""
import os
import re
import subprocess
import sys
import tempfile

DECOMP = os.path.expanduser(os.environ.get("MELEE_DECOMP", "~/decomps/melee"))
LLVM = "/opt/homebrew/opt/llvm/bin"
CLANG = [f"{LLVM}/clang", "-xc", "-std=c99", "-nostdinc", "-fno-builtin", "--target=ppc32-none-eabi",
         "-DLINT", "-fno-short-enums", "-w", "-Isrc", "-isystem", "src/MSL", "-isystem", "libs/dolphin/include",
         "-isystem", "libs/dolphin/src"]

HEADERS = ["melee/ft/types.h", "melee/ft/forward.h", "melee/mn/types.h", "melee/pl/player.h", "melee/pl/forward.h",
           "melee/gm/types.h", "melee/gm/forward.h", "melee/gr/forward.h", "melee/lb/types.h",
           "sysdolphin/baselib/controller.h", "sysdolphin/baselib/gobj.h", "dolphin/pad.h",
           "melee/ft/kinds/ftCommon/forward.h", "melee/ft/kinds/ftCommon/types.h", "melee/ft/ftparts.h",
           "melee/pl/types.h", "melee/it/forward.h", "melee/it/types.h", "melee/it/itCharItems.h",
           "melee/it/itCommonItems.h", "melee/cm/types.h", "melee/gr/types.h", "sysdolphin/baselib/axdriver.h"]

# (macro, C integer constant expression)
QUERIES = [
    # HSD_SM (sysdolphin/baselib/axdriver.h): one AX driver virtual voice
    ("SM_NEXT", "offsetof(HSD_SM, next)"),
    ("SM_FLAGS", "offsetof(HSD_SM, flags)"),
    ("SM_VID", "offsetof(HSD_SM, unk)"),
    ("SM_SOUND_ID", "offsetof(HSD_SM, x16)"),
    ("SM_TRACK", "offsetof(HSD_SM, track)"),
    ("SM_STATE_MASK_HI", "(int)(SMSTATE_MASK >> 16)"),
    # Fighter (melee/ft/types.h)
    ("FT_SIZE", "sizeof(Fighter)"),
    ("FT_KIND", "offsetof(Fighter, kind)"),
    ("FT_PLAYER_IDX", "offsetof(Fighter, player_idx)"),
    ("FT_MOTION_ID", "offsetof(Fighter, motion_id)"),
    ("FT_ANIM_ID", "offsetof(Fighter, anim_id)"),
    ("FT_FACING_DIR", "offsetof(Fighter, facing_dir)"),
    ("FT_SELF_ACCEL", "offsetof(Fighter, x74_self_accel)"),
    ("FT_SELF_VEL", "offsetof(Fighter, self_vel)"),
    ("FT_KB_VEL", "offsetof(Fighter, x8c_kb_vel)"),
    ("FT_ATK_SHIELD_KB", "offsetof(Fighter, x98_atk_shield_kb)"),
    ("FT_XA4_UNK_VEL", "offsetof(Fighter, xA4_unk_vel)"),
    ("FT_CUR_POS", "offsetof(Fighter, cur_pos)"),
    ("FT_XD4_UNK_VEL", "offsetof(Fighter, xD4_unk_vel)"),
    ("FT_GROUND_OR_AIR", "offsetof(Fighter, ground_or_air)"),
    ("FT_GROUND_ACCEL_1", "offsetof(Fighter, xE4_ground_accel_1)"),
    ("FT_GROUND_ACCEL_2", "offsetof(Fighter, xE8_ground_accel_2)"),
    ("FT_GR_VEL", "offsetof(Fighter, gr_vel)"),
    ("FT_GROUND_KB_VEL", "offsetof(Fighter, xF0_ground_kb_vel)"),
    ("FT_GROUND_ATK_SHIELD_KB_VEL", "offsetof(Fighter, xF4_ground_attacker_shield_kb_vel)"),
    ("FT_NUDGE_VEL", "offsetof(Fighter, xF8_playerNudgeVel)"),
    ("FT_LSTICK", "offsetof(Fighter, input.lstick)"),
    ("FT_CSTICK", "offsetof(Fighter, input.cstick)"),
    ("FT_TRIGGERS", "offsetof(Fighter, input.triggers)"),
    ("FT_HELD_BUTTONS", "offsetof(Fighter, input.held_buttons)"),
    ("FT_COLL_ECB", "offsetof(Fighter, coll_data.ecb)"),
    ("FT_COLL_ENV_FLAGS", "offsetof(Fighter, coll_data.env_flags)"),
    ("FT_COLL_FLOOR_INDEX", "offsetof(Fighter, coll_data.floor.index)"),
    # the playtest's place (melee_probe.c place_fighter): the collision's copies of the position, the input callback
    ("FT_COLL_CUR_POS", "offsetof(Fighter, coll_data.cur_pos)"),
    ("FT_COLL_PREV_POS", "offsetof(Fighter, coll_data.prev_pos)"),
    ("FT_COLL_LAST_POS", "offsetof(Fighter, coll_data.last_pos)"),
    ("FT_COLL_FACING", "offsetof(Fighter, coll_data.facing_dir)"),
    ("FT_INPUT_CB", "offsetof(Fighter, input_cb)"),
    ("FT_ECB_LOCK", "offsetof(Fighter, ecb_lock)"),
    ("FT_CUR_ANIM_FRAME", "offsetof(Fighter, cur_anim_frame)"),
    ("FT_FRAME_SPEED_MUL", "offsetof(Fighter, frame_speed_mul)"),
    ("FT_PERCENT", "offsetof(Fighter, dmg.x1830_percent)"),
    ("FT_HITLAG_FRAMES", "offsetof(Fighter, dmg.x195c_hitlag_frames)"),
    ("FT_JUMPS_USED", "offsetof(Fighter, x1968_jumpsUsed)"),
    ("FT_WALLJUMP_USED", "offsetof(Fighter, x1969_walljumpUsed)"),
    ("FT_SHIELD_HEALTH", "offsetof(Fighter, shield_health)"),
    ("FT_MV_DAMAGE_HITSTUN", "offsetof(Fighter, mv.co.damage.x0)"),
    ("FT_MV_ITEMTHROW_X8", "offsetof(Fighter, mv.co.itemthrow4.x8)"),   # the hand's place last frame (ftCo_80095EFC)
    ("FT_CMD_TIMER", "offsetof(Fighter, cmd_timer)"),
    ("FT_CO_ATTRS", "offsetof(Fighter, co_attrs)"),
    # ftCo_DatAttrs: movement attributes, printed with -v for checking traces against them
    ("ATTR_WALK_MAX_VEL", "offsetof(ftCo_DatAttrs, walk_max_vel)"),
    ("ATTR_GROUND_FRICTION", "offsetof(ftCo_DatAttrs, ground_friction)"),
    ("ATTR_DASH_INITIAL_VELOCITY", "offsetof(ftCo_DatAttrs, dash_initial_velocity)"),
    ("ATTR_DASH_MAX_VELOCITY", "offsetof(ftCo_DatAttrs, dash_max_velocity)"),
    ("ATTR_JUMP_STARTUP_TIME", "offsetof(ftCo_DatAttrs, jump_startup_time)"),
    ("ATTR_JUMP_V_INITIAL_VELOCITY", "offsetof(ftCo_DatAttrs, jump_v_initial_velocity)"),
    ("ATTR_HOP_V_INITIAL_VELOCITY", "offsetof(ftCo_DatAttrs, hop_v_initial_velocity)"),
    ("ATTR_AIR_JUMP_V_MULTIPLIER", "offsetof(ftCo_DatAttrs, air_jump_v_multiplier)"),
    ("ATTR_GRAVITY", "offsetof(ftCo_DatAttrs, gravity)"),
    ("ATTR_TERMINAL_VELOCITY", "offsetof(ftCo_DatAttrs, terminal_velocity)"),
    ("ATTR_AIR_DRIFT_MAX", "offsetof(ftCo_DatAttrs, air_drift_max)"),
    ("ATTR_FAST_FALL_VELOCITY", "offsetof(ftCo_DatAttrs, fast_fall_velocity)"),
    ("FTECB_TOP", "offsetof(ftECB, top)"),
    ("FTECB_BOTTOM", "offsetof(ftECB, bottom)"),
    ("FTECB_RIGHT", "offsetof(ftECB, right)"),
    ("FTECB_LEFT", "offsetof(ftECB, left)"),
    # Hits (probes/TRACE.md 2.1). Fighter hit/hurt state: melee/ft/types.h, lb/types.h
    ("FT_HITBOXES", "offsetof(Fighter, x914)"),
    ("FT_HURT_LEN", "offsetof(Fighter, hurt_capsules_len)"),
    ("FT_HURT", "offsetof(Fighter, hurt_capsules)"),
    ("FT_PARTS", "offsetof(Fighter, parts)"),
    ("FT_GOBJ", "offsetof(Fighter, gobj)"),
    ("FT_BODY_STATE", "offsetof(Fighter, x1988)"),        # subaction body state (ftColl_8007B62C)
    ("FT_BODY_TIMED", "offsetof(Fighter, x198C)"),        # timed state (ftColl_8007B760/B7A4/B6EC)
    ("FT_INTANGIBLE_TIMER", "offsetof(Fighter, x1990)"),  # ftColl_8007B760
    ("FT_INVINCIBLE_TIMER", "offsetof(Fighter, x1994)"),  # ftColl_8007B7A4
    ("FT_LIGHTSHIELD", "offsetof(Fighter, lightshield_amount)"),
    ("FT_SHIELD_DMG_TAKEN", "offsetof(Fighter, x19A0_shieldDamageTaken)"),
    ("FT_SHIELD_HIT_DMG", "offsetof(Fighter, x19A4)"),
    ("FT_SHIELD_POS", "offsetof(Fighter, shield_hit.pos)"),
    ("FT_SHIELD_SIZE", "offsetof(Fighter, shield_hit.size)"),
    ("FT_ITEM_GOBJ", "offsetof(Fighter, item_gobj)"),   # the held item (ftpickupitem_800948A8)
    ("FT_ATTACK_ID", "offsetof(Fighter, x2068_attackID)"),
    ("FT_ATTACK_INSTANCE", "offsetof(Fighter, x206C_attack_instance)"),
    ("FT_VICTIM_GOBJ", "offsetof(Fighter, victim_gobj)"),
    ("FT_UNK_GOBJ", "offsetof(Fighter, unk_gobj)"),
    ("FT_HITLAG_MUL", "offsetof(Fighter, x1960_vibrateMult)"),
    # dmg: the damage-in-progress block (ftColl_8007A06C output, Fighter_procCollResolve)
    ("FT_DMG_BEHAVIOR", "offsetof(Fighter, dmg.x182c_behavior)"),
    ("FT_DMG_PERCENT_TEMP", "offsetof(Fighter, dmg.x1838_percentTemp)"),
    ("FT_DMG_APPLIED", "offsetof(Fighter, dmg.x183C_applied)"),
    ("FT_DMG_DIR", "offsetof(Fighter, dmg.facing_dir_1)"),
    ("FT_DMG_KB_ANGLE", "offsetof(Fighter, dmg.x1848_kb_angle)"),
    ("FT_DMG_HURT_HEIGHT", "offsetof(Fighter, dmg.x184c_damaged_hurtbox)"),
    ("FT_DMG_KB_APPLIED", "offsetof(Fighter, dmg.kb_applied)"),
    ("FT_DMG_COLLPOS", "offsetof(Fighter, dmg.x1854_collpos)"),
    ("FT_DMG_ELEMENT", "offsetof(Fighter, dmg.x1860_element)"),
    ("FT_DMG_SOURCE", "offsetof(Fighter, dmg.x1868_source)"),
    ("FT_DMG_KB_MAGNITUDE", "offsetof(Fighter, dmg.x18A4_knockbackMagnitude)"),
    ("FT_DMG_SOURCE_PLY", "offsetof(Fighter, dmg.x18c4_source_ply)"),
    ("FT_DMG_CLANK_DMG", "offsetof(Fighter, dmg.int_value)"),
    ("FT_DMG_REBOUND", "offsetof(Fighter, dmg.x191C)"),
    ("FT_DMG_DEALT", "offsetof(Fighter, dmg.x1914)"),
    ("FT_DMG_SHIELD_ATK", "offsetof(Fighter, dmg.x1924)"),
    ("FT_ATTR_WEIGHT", "offsetof(Fighter, co_attrs.weight)"),
    ("HIT_SIZE", "sizeof(HitCapsule)"),
    ("HIT_STATE", "offsetof(HitCapsule, state)"),
    ("HIT_GROUP", "offsetof(HitCapsule, x4)"),
    ("HIT_UNSTALED", "offsetof(HitCapsule, unk_count)"),
    ("HIT_DAMAGE", "offsetof(HitCapsule, damage)"),
    ("HIT_OFFSET", "offsetof(HitCapsule, b_offset)"),
    ("HIT_SCALE", "offsetof(HitCapsule, scale)"),
    ("HIT_KB_ANGLE", "offsetof(HitCapsule, kb_angle)"),
    ("HIT_KBG", "offsetof(HitCapsule, x24)"),
    ("HIT_WKB", "offsetof(HitCapsule, x28)"),
    ("HIT_BKB", "offsetof(HitCapsule, x2C)"),
    ("HIT_ELEMENT", "offsetof(HitCapsule, element)"),
    ("HIT_SHIELD_DMG", "offsetof(HitCapsule, x34)"),
    ("HIT_SFX_SEVERITY", "offsetof(HitCapsule, sfx_severity)"),
    ("HIT_SFX_KIND", "offsetof(HitCapsule, sfx_kind)"),
    ("HIT_JOBJ", "offsetof(HitCapsule, jobj)"),
    ("HIT_POS", "offsetof(HitCapsule, x4C)"),
    ("HIT_POS_PREV", "offsetof(HitCapsule, x58)"),
    ("HIT_COLL_POS", "offsetof(HitCapsule, hurt_coll_pos)"),
    ("HIT_COLL_DIST", "offsetof(HitCapsule, coll_distance)"),
    ("HIT_VICTIMS", "offsetof(HitCapsule, victims_1)"),
    ("HIT_NVICTIMS", "sizeof(((HitCapsule*)0)->victims_1) / sizeof(HitVictim)"),
    ("HITVICTIM_SIZE", "sizeof(HitVictim)"),
    ("FHURT_SIZE", "sizeof(FighterHurtCapsule)"),
    ("FHURT_HEIGHT", "offsetof(FighterHurtCapsule, height)"),
    ("FHURT_GRABBABLE", "offsetof(FighterHurtCapsule, is_grabbable)"),
    ("HURT_STATE", "offsetof(HurtCapsule, state)"),
    ("HURT_SCALE", "offsetof(HurtCapsule, scale)"),
    ("HURT_A_POS", "offsetof(HurtCapsule, a_pos)"),
    ("HURT_B_POS", "offsetof(HurtCapsule, b_pos)"),
    ("HURT_BONE_IDX", "offsetof(HurtCapsule, bone_idx)"),
    ("FTBONE_SIZE", "sizeof(struct FighterBone)"),
    ("K_MAX_FT_PARTS", "MAX_FT_PARTS"),
    ("K_HIT_DISABLED", "HitCapsule_Disabled"),
    ("K_HURT_ENABLED", "HurtCapsule_Enabled"),
    ("K_HURT_DISABLED", "HurtCapsule_Disabled"),
    ("K_HURT_INTANGIBLE", "HurtCapsule_Intangible"),
    ("K_ELEMENT_CATCH", "HitElement_Catch"),
    # Per-player staleness queue (pl/types.h StaleMoveTable; ft_0881.c:ft_80089118)
    ("PLAYER_STALE", "offsetof(StaticPlayer, stale_moves)"),
    ("PLAYER_TRANSFORMED", "offsetof(StaticPlayer, transformed)"),
    ("PLAYER_STAMINAS", "offsetof(StaticPlayer, staminas)"),
    ("STALE_INDEX", "offsetof(StaleMoveTable, current_index)"),
    ("STALE_MOVES", "offsetof(StaleMoveTable, StaleMoves)"),
    ("STALE_NMOVES", "sizeof(((StaleMoveTable*)0)->StaleMoves) / sizeof(((StaleMoveTable*)0)->StaleMoves[0])"),
    # ftCommonData (PlCo.dat) constants the hit formulas use, printed with -v
    ("CD_KB_XF4", "offsetof(ftCommonData, xF4)"), ("CD_KB_XF8", "offsetof(ftCommonData, xF8)"),
    ("CD_KB_X110", "offsetof(ftCommonData, x110)"), ("CD_KB_X114", "offsetof(ftCommonData, x114)"),
    ("CD_KB_X118", "offsetof(ftCommonData, x118)"), ("CD_KB_X11C", "offsetof(ftCommonData, x11C)"),
    ("CD_KB_X120", "offsetof(ftCommonData, x120)"), ("CD_KB_MAX", "offsetof(ftCommonData, x108)"),
    ("CD_KB_SPEED", "offsetof(ftCommonData, x100)"), ("CD_HITSTUN_MUL", "offsetof(ftCommonData, x154)"),
    ("CD_DI_DEGREES", "offsetof(ftCommonData, x1A8)"), ("CD_ASDI_MUL", "offsetof(ftCommonData, x4BC)"),
    ("CD_SDI_MUL", "offsetof(ftCommonData, sdi_pos_scale)"), ("CD_PHANTOM_DIST", "offsetof(ftCommonData, x7A8)"),
    ("CD_CLANK_RANGE", "offsetof(ftCommonData, x3CC)"), ("CD_KB_SQUAT_MUL", "offsetof(ftCommonData, kb_squat_mul)"),
    # Items (melee/it/types.h): Melee's projectiles and articles (probes/TRACE.md §2.2)
    ("K_PLINK_ITEM", "HSD_GOBJ_PLINK_ITEM"),
    ("GOBJ_NEXT", "offsetof(HSD_GObj, next)"),
    ("IT_KIND", "offsetof(Item, kind)"),
    ("IT_SERIAL", "offsetof(Item, x1C)"),                 # it_804D6D10++ at spawn (Item_80267AA8)
    ("IT_MSID", "offsetof(Item, msid)"),
    ("IT_FACING", "offsetof(Item, facing_dir)"),
    ("IT_VEL", "offsetof(Item, x40_vel)"),
    ("IT_POS", "offsetof(Item, pos)"),
    ("IT_GA", "offsetof(Item, ground_or_air)"),
    ("IT_OWNER", "offsetof(Item, owner)"),
    ("IT_ANIM_FRAME", "offsetof(Item, x5CC_currentAnimFrame)"),
    ("IT_HITBOXES", "offsetof(Item, x5D4_hitboxes)"),
    ("IT_HITBOX_SIZE", "sizeof(ItemHitbox)"),
    ("IT_HITLAG", "offsetof(Item, xCBC_hitlagFrames)"),
    ("IT_LIFETIME", "offsetof(Item, xD44_lifeTimer)"),
    ("IT_DMG_DEALT", "offsetof(Item, xC34_damageDealt)"),
    ("IT_DMG_TAKEN", "offsetof(Item, xC9C)"),
    ("IT_VARS", "offsetof(Item, xDD4_itemVar)"),
    ("IT_REFLECT_GOBJ", "offsetof(Item, xC64_reflectGObj)"),
    ("IT_CMD_VAR0", "offsetof(Item, xDAC_itcmd_var0)"),
    ("FT_REFLECT_HIT", "offsetof(Fighter, reflect_hit)"),
    ("FT_REFLECT_DIR", "offsetof(Fighter, ReflectAttr.x1A2C_reflectHitDirection)"),
    ("HITRES_POS", "offsetof(HitResult, pos)"),
    ("HITRES_SIZE", "offsetof(HitResult, size)"),
    ("K_GA_GROUND", "GA_Ground"),
    ("K_FTCO_MS_COUNT", "ftCo_MS_Count"),
    # HSD_GObj (sysdolphin/baselib/gobj.h)
    ("GOBJ_USER_DATA", "offsetof(HSD_GObj, user_data)"),
    # StaticPlayer (melee/pl/player.h)
    ("PLAYER_SIZE", "sizeof(StaticPlayer)"),
    ("PLAYER_ENTITY", "offsetof(StaticPlayer, player_entity)"),
    ("PLAYER_CPU_LEVEL", "offsetof(StaticPlayer, cpu_level)"),   # Player_SetPlayerAndEntityCpuLevel
    ("PLAYER_CPU_TYPE", "offsetof(StaticPlayer, cpu_type)"),     # Player_SetPlayerAndEntityCpuType
    # The fighter's CPU (struct CpuFighter, Fighter.cpu: ftCo_800A101C sets it up, ftCo_800B2AFC acts by its kind)
    ("FT_CPU_KIND", "offsetof(Fighter, cpu.kind)"),
    ("FT_CPU_LEVEL", "offsetof(Fighter, cpu.level)"),
    ("FT_CPU_BUTTONS", "offsetof(Fighter, cpu.buttons)"),
    ("FT_CPU_LSTICK", "offsetof(Fighter, cpu.lstick)"),
    ("FT_CPU_CSTICK", "offsetof(Fighter, cpu.cstick)"),
    ("FT_CPU_LTRIGGER", "offsetof(Fighter, cpu.ltrigger)"),
    ("FT_CPU_RTRIGGER", "offsetof(Fighter, cpu.rtrigger)"),
    ("FT_CPU_CMD_DURATION", "offsetof(Fighter, cpu.command_duration)"),
    ("FT_CPU_CSP", "offsetof(Fighter, cpu.csP)"),
    ("FT_CPU_BUFFER", "offsetof(Fighter, cpu.buffer)"),
    ("FT_CPU_WRITE_POS", "offsetof(Fighter, cpu.write_pos)"),
    ("K_CPUKIND_STOP", "CpuKind_0"),     # training mode's CPU start (gmtrainingmode.c) and pause (gm_1884.c)
    ("K_CPUKIND_VS", "CpuKind_4"),       # a VS CPU (gmvsmode.c, gm_1601.c, player.c's default)
    ("K_FT_KIND_NANA", "Ft_Kind_Nana"),  # Nana keeps her own CPU kind (ftCo_800A101C)
    ("K_PL_MAX_SUB_FIGHTERS", "PL_MAX_SUB_FIGHTERS"),
    # Match setup (melee/mn/types.h)
    ("SMD_SIZE", "sizeof(StartMeleeData)"),
    ("SMD_PLAYERS", "offsetof(StartMeleeData, players)"),
    ("RULES_ITEM_FREQ", "offsetof(StartMeleeRules, item_freq)"),
    ("RULES_STKIND", "offsetof(StartMeleeRules, stkind)"),
    ("RULES_ITEM_MASK", "offsetof(StartMeleeRules, x20)"),
    ("RULES_TIME_LIMIT", "offsetof(StartMeleeRules, time_limit)"),
    ("PID_SIZE", "sizeof(PlayerInitData)"),
    ("PID_CKIND", "offsetof(PlayerInitData, ckind)"),
    ("PID_SLOT_TYPE", "offsetof(PlayerInitData, slot_type)"),
    ("PID_STOCKS", "offsetof(PlayerInitData, stocks)"),
    ("PID_COLOR", "offsetof(PlayerInitData, color)"),
    ("PID_SLOT", "offsetof(PlayerInitData, slot)"),
    ("PID_SPAWN_POS", "offsetof(PlayerInitData, spawn_pos)"),
    ("PID_TEAM", "offsetof(PlayerInitData, team)"),
    ("PID_CPU_LEVEL", "offsetof(PlayerInitData, cpu_level)"),
    ("PID_CPU_KIND", "offsetof(PlayerInitData, cpu_kind)"),
    ("K_GM_MAX_PLAYERS", "GM_MAX_PLAYERS"),
    ("K_GM_DEBUG_VS", "GM_DEBUG_VS"),
    ("K_MATCHKIND_STOCK", "MatchKind_Stock"),
    ("K_PKIND_HUMAN", "Gm_PKind_Human"),
    ("K_PKIND_CPU", "Gm_PKind_Cpu"),
    ("K_PKIND_NA", "Gm_PKind_NA"),
    # VS scene state (melee/gm/types.h)
    ("VSS_UNK_0", "offsetof(VsSceneState, unk_0)"),
    ("VSS_FRAME_COUNT", "offsetof(VsSceneState, frame_count)"),
    ("VSS_MATCH_OVER", "offsetof(VsSceneState, match_over)"),
    # Pads (sysdolphin/baselib/controller.h, dolphin/pad.h)
    ("PADLIB_QREAD", "offsetof(PadLibData, qread)"),
    ("PADLIB_QCOUNT", "offsetof(PadLibData, qcount)"),
    ("PADLIB_QUEUE", "offsetof(PadLibData, queue)"),
    ("PADDATA_SIZE", "sizeof(HSD_PadData)"),
    ("PADSTATUS_SIZE", "sizeof(PADStatus)"),
    ("PADSTATUS_BUTTON", "offsetof(PADStatus, button)"),
    ("PADSTATUS_STICK_X", "offsetof(PADStatus, stickX)"),
    ("PADSTATUS_STICK_Y", "offsetof(PADStatus, stickY)"),
    ("PADSTATUS_SUBSTICK_X", "offsetof(PADStatus, substickX)"),
    ("PADSTATUS_SUBSTICK_Y", "offsetof(PADStatus, substickY)"),
    ("PADSTATUS_TRIGGER_L", "offsetof(PADStatus, triggerLeft)"),
    ("PADSTATUS_TRIGGER_R", "offsetof(PADStatus, triggerRight)"),
    ("PADSTATUS_ANALOG_A", "offsetof(PADStatus, analogA)"),
    ("PADSTATUS_ANALOG_B", "offsetof(PADStatus, analogB)"),
    ("PADSTATUS_ERR", "offsetof(PADStatus, err)"),
    ("K_PAD_A", "PAD_BUTTON_A"), ("K_PAD_B", "PAD_BUTTON_B"), ("K_PAD_X", "PAD_BUTTON_X"),
    ("K_PAD_Y", "PAD_BUTTON_Y"), ("K_PAD_START", "PAD_BUTTON_START"), ("K_PAD_Z", "PAD_TRIGGER_Z"),
    ("K_PAD_R", "PAD_TRIGGER_R"), ("K_PAD_L", "PAD_TRIGGER_L"), ("K_PAD_DUP", "PAD_BUTTON_UP"),
    ("K_PAD_DDOWN", "PAD_BUTTON_DOWN"), ("K_PAD_DLEFT", "PAD_BUTTON_LEFT"), ("K_PAD_DRIGHT", "PAD_BUTTON_RIGHT"),
    # Stage collision (melee/mp/types.h: the runtime joints and vertices mpLib moves; probes/TRACE.md
    # x.melee.stage) and the stages' own logic state (melee/gr/types.h Ground.u)
    ("MCD_JOINT_COUNT", "offsetof(MapCollData, joint_count)"),
    ("MJ_VTX_START", "offsetof(MapJoint, vtx_start)"),
    ("MJ_VTX_COUNT", "offsetof(MapJoint, vtx_count)"),
    ("CJ_SIZE", "sizeof(CollJoint)"),
    ("CJ_INNER", "offsetof(CollJoint, inner)"),
    ("CJ_FLAGS", "offsetof(CollJoint, flags)"),
    ("CJ_JOBJ", "offsetof(CollJoint, x20)"),
    ("CV_SIZE", "sizeof(CollVtx)"),
    ("CV_POS", "offsetof(CollVtx, pos)"),
    ("GOBJ_HSD_OBJ", "offsetof(HSD_GObj, hsd_obj)"),
    ("JOBJ_AOBJ", "offsetof(HSD_JObj, aobj)"),
    ("JOBJ_FLAGS_OFF", "offsetof(HSD_JObj, flags)"),
    ("JOBJ_CHILD", "offsetof(HSD_JObj, child)"),
    ("JOBJ_MTX", "offsetof(HSD_JObj, mtx)"),
    ("AOBJ_CURR_FRAME", "offsetof(HSD_AObj, curr_frame)"),
    ("GR_MAP_ID", "offsetof(Ground, map_id)"),
    ("GR_IZ3_STATE", "offsetof(Ground, u.izumi3.xC4)"),
    ("GR_IZ3_TIMER", "offsetof(Ground, u.izumi3.xC6)"),
    ("GR_IZ3_JOINT", "offsetof(Ground, u.izumi3.xC8)"),
    ("GR_IZ3_HEIGHT", "offsetof(Ground, u.izumi3.xD0)"),
    ("GR_IZ3_TARGET", "offsetof(Ground, u.izumi3.xD4)"),
    ("GR_PS_TIMER", "offsetof(Ground, u.stadium.xD8)"),
    ("GR_PS_STATE", "offsetof(Ground, u.stadium.xDC)"),
    ("GR_PS_KIND", "offsetof(Ground, u.stadium.xDE)"),
    ("GR_PS_PREV", "offsetof(Ground, u.stadium.xE0)"),
    ("GR_PS_PREV2", "offsetof(Ground, u.stadium.xE2)"),
    ("GR_RANDALL_TIMER", "offsetof(Ground, u.randall.timer)"),
    # The match camera (melee/cm/types.h: struct Camera, CmSubject) and the stage's camera info
    # (melee/gr/types.h: StageInfo.cam_info, blast_zone), probes/TRACE.md §2.4
    ("CAM_MODE", "offsetof(Camera, mode)"),
    ("CAM_INTEREST", "offsetof(Camera, transform.interest)"),
    ("CAM_TARGET_INTEREST", "offsetof(Camera, transform.target_interest)"),
    ("CAM_POSITION", "offsetof(Camera, transform.position)"),
    ("CAM_TARGET_POSITION", "offsetof(Camera, transform.target_position)"),
    ("CAM_FOV", "offsetof(Camera, transform.fov)"),
    ("CAM_TARGET_FOV", "offsetof(Camera, transform.target_fov)"),
    ("CAM_TRANSLATION", "offsetof(Camera, translation)"),
    ("CMSUB_PREV", "offsetof(CmSubject, prev)"),
    ("CMSUB_STATE", "offsetof(CmSubject, state)"),
    ("CMSUB_POS", "offsetof(CmSubject, pos)"),
    ("CMSUB_EXT", "offsetof(CmSubject, ext)"),
    ("CMSUB_TARGET_EXT", "offsetof(CmSubject, target_ext)"),
    ("FT_CAMERA_BOX", "offsetof(Fighter, x890_cameraBox)"),
    ("STINFO_CAM_INFO", "offsetof(StageInfo, cam_info)"),
    ("STINFO_CAM_INFO_SIZE", "sizeof(StageCameraInfo)"),
    ("STINFO_BLAST", "offsetof(StageInfo, blast_zone)"),
    ("STINFO_FLOOR", "offsetof(StageInfo, x724)"),
]
# The stage's headers (evaluated with the rest: QUERIES above name their types)
HEADERS += ["melee/mp/types.h", "melee/gr/types.h", "sysdolphin/baselib/jobj.h", "sysdolphin/baselib/aobj.h"]

# Functions and objects from config/GALE01/symbols.txt. Functions also get _SIZE.
SYMBOLS = ["ftCo_Fall_Enter", "ft_8008A2BC", "ftColl_80076ED8", "ftColl_8007699C", "ftColl_80076CBC", "ftColl_80078A2C",
           "Fighter_procCollResolve", "ftCo_8008DCE0", "ftCo_Damage_CalcAngle", "ftCo_Damage_OnExitHitlag",
           "ftCo_Damage_OnEveryHitlag", "p_ftCommonData",
           "runGameMode", "gm_801A4BD4", "HSD_PadRenewMasterStatus", "Fighter_ChangeMotionState",
           "HSD_Rand", "HSD_Randf", "HSD_Randi", "HSD_RandSeedPtr", "gmVsMelee_StartData", "player_slots",
           "HSD_PadLibData", "controller", "HSD_PadGameStatus", "OSDisableInterrupts",
           # items (probes/TRACE.md §2.2): the GObj lists, and an item hitbox meeting a fighter's
           # hurtbox (80077C60), shield (80077688), reflector (80077464) or hitbox (80077970)
           "HSD_GObjPLinkHead", "ftColl_80077C60", "ftColl_80077688", "ftColl_80077464", "ftColl_80077970",
           # held items: the drop and throw (Item_8026AC74 / 8026AD20), logged to the probe log
           "Item_8026AC74", "Item_8026AD20",
           # an absorber taking an item (ftColl_8007925C: it_8026FAC4 with mode 6)
           "it_8026FAC4",
           # the random item spawner (itspawn.c: RandomItemSpawner, its frame countdown x0)
           "it_804A0E30",
           # stage collision (x.melee.stage): the loaded MapCollData, its runtime joints and vertices
           "mpLib_804D64B4", "groundCollJoint", "groundCollVtx",
           # the match camera (cm/camera.c game_camera, the CmSubject list's tail) and the stage info
           "game_camera", "cm_804D6468", "stage_info",
           # sound (probes/TRACE.md §2.5): the AX driver's entry points, the active voice list, and the
           # fighter-side callers that name a sound's owner (their r3 is the Fighter* or its GObj)
           "HSD_AudioSFXStartParam", "HSD_AudioSFXKeyOff", "HSD_AudioSFXKeyOffTrack", "HSD_AudioSFXKeyOffAll",
           "lbAudioAx_80024B94", "AXDriver_804D7794", "ft_PlaySFX", "ft_800881D8", "ft_80088328", "ft_80088478",
           "ft_80088510", "ft_800885A8", "ft_80088640", "ftCo_800886D8", "ft_800889F4", "ftColl_80078384",
           "ftColl_800784B4", "lbAudioAx_800263E8",
           # effect requests (logged to the probe log: "fx sync|async id ..."): efSync_Spawn(id, gobj, ...),
           # efAsync_Spawn(gobj, queue, kind, id, jobj, ...)
           "efSync_Spawn", "efAsync_Spawn",
           # frame capture: the EFB->XFB copy that ends each rendered frame (HSD_VICopyEFB2XFBPtr)
           "GXCopyDisp"]

# Bitfields: (macro prefix, struct, field) -> <prefix>_BYTE / <prefix>_MASK for a byte access.
BITFIELDS = [("RULES_MATCH_KIND", "StartMeleeRules", "match_kind"),
             ("RULES_TIMER_ENABLED", "StartMeleeRules", "timer_enabled"),
             ("RULES_IS_STOCK", "StartMeleeRules", "is_stock"),
             ("PID_ENTRY", "PlayerInitData", "xC_b1"),          # entrance animation (gmvs.c:fn_8016D8AC)
             ("PID_RUMBLE", "PlayerInitData", "rumble_enabled"),
             ("FT_HITSTUN_FLAG", "Fighter", "x221C_b6"),        # ftLib_IsInHitstun
             ("FT_FALL_FAST", "Fighter", "fall_fast"),
             ("FT_ALLOW_INTERRUPT", "Fighter", "allow_interrupt"),
             ("FT_IN_HITLAG", "Fighter", "x2219_b5"),           # fighter.c:Fighter_procHitlag
             ("FT_IS_SUB_FIGHTER", "Fighter", "is_sub_fighter"),
             ("FT_IS_SLEEPING", "Fighter", "is_sleeping"),      # the inactive half of Zelda / Sheik
             ("FT_INPUT_DISABLED", "Fighter", "input_disabled"),  # cleared at GO (ftLib_EnableAllInput)
             ("FT_SHIELD_ON", "Fighter", "x221A_b7"),           # shield up (Fighter_procCollResolve)
             ("FT_ALLOW_SDI", "Fighter", "allow_sdi"),
             ("FT_HIT_IMMUNE", "Fighter", "x221D_b6"),           # ftColl_GetHitStatus: counts as 1
             ("FT_HURT_CHANGED", "Fighter", "x221A_b5"),         # some hurt capsule not Enabled
             ("FT_REFLECTING", "Fighter", "reflecting"),          # ftColl_CreateReflectHit
             ("HIT_CLANK", "HitCapsule", "x40_b0"),              # ftAction_8007121C: create_hitbox_3.clank
             ("HIT_REBOUND", "HitCapsule", "x40_b1"),            # .rebound
             ("HIT_AIR", "HitCapsule", "x40_b2"),                # .hit_aerial
             ("HIT_GROUND", "HitCapsule", "x40_b3")]             # .hit_grounded

# FighterKind -> the character directory whose MotionState enum names its states. Clones use
# their parent's enum (their C code does: ftFalco uses ftFx_MS_*, ftGanon ftCa_MS_*, ...).
KIND_TABLE_DIR = {
    "Mario": "ftMario", "Fox": "ftFox", "Captain": "ftCaptain", "Donkey": "ftDonkey", "Kirby": "ftKirby",
    "Koopa": "ftKoopa", "Link": "ftLink", "Seak": "ftSeak", "Ness": "ftNess", "Peach": "ftPeach",
    "Popo": "ftPopo", "Nana": "ftPopo", "Pikachu": "ftPikachu", "Samus": "ftSamus", "Yoshi": "ftYoshi",
    "Purin": "ftPurin", "Mewtwo": "ftMewtwo", "Luigi": "ftLuigi", "Mars": "ftMars", "Zelda": "ftZelda",
    "CLink": "ftLink", "DrMario": "ftMario", "Falco": "ftFox", "Pichu": "ftPikachu",
    "GameWatch": "ftGameWatch", "Ganon": "ftCaptain", "Emblem": "ftMars", "MasterH": "ftMasterHand",
    "CrezyH": "ftCrazyHand", "GKoops": "ftKoopa", "Sandbag": "ftSandbag",
}


def run_clang(src, extra):
    with tempfile.TemporaryDirectory() as tmp:
        c = os.path.join(tmp, "q.c")
        open(c, "w").write(src)
        return subprocess.run(CLANG + extra + [c], capture_output=True, text=True, cwd=DECOMP)


def evaluate(exprs, headers=HEADERS):
    """Evaluate integer constant expressions via deliberately failing static asserts."""
    src = "".join(f"#include <{h}>\n" for h in headers) + "#include <stddef.h>\n"
    src += "".join(f"_Static_assert(({e}) == -12345, \"q{i}\");\n" for i, e in enumerate(exprs))
    diag = run_clang(src, ["-fsyntax-only", "-ferror-limit=0"]).stderr
    vals, pending = {}, None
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
        m = re.search(r"note: expression evaluates to '(-?\d+) == -12345'", line)
        if m and pending is not None:
            vals[pending] = int(m.group(1))
            pending = None
    missing = [exprs[k] for k in range(len(exprs)) if k not in vals]
    if missing:
        errs = [l for l in diag.splitlines() if "error" in l and "static assertion" not in l][:10]
        sys.exit("could not evaluate: " + ", ".join(missing[:20]) + "\n" + "\n".join(errs))
    return [vals[k] for k in range(len(exprs))]


def bitfields():
    types = sorted({t for _, t, _ in BITFIELDS})
    src = "".join(f"#include <{h}>\n" for h in HEADERS)
    src += "".join(f"int q{i} = sizeof({t});\n" for i, t in enumerate(types))
    dump = run_clang(src, ["-fsyntax-only", "-Xclang", "-fdump-record-layouts"]).stdout
    out = []
    for prefix, t, field in BITFIELDS:
        block = re.split(r"\| struct " + t + r"\n", dump, maxsplit=1)[1].split("[sizeof=", 1)[0]
        # Bitfield lines: "  8732:6-6 |   u16 x221C_b6". Nested members are indented further, so
        # accept any indentation but require the exact field name.
        m = re.search(r"^\s*(\d+):(\d+)-(\d+) \|\s+[\w ]+? " + field + r"$", block, re.M)
        if not m:
            sys.exit(f"bitfield {t}.{field} not found")
        byte, b0, b1 = int(m.group(1)), int(m.group(2)), int(m.group(3))
        byte += b0 // 8
        b1 -= (b0 // 8) * 8
        b0 %= 8
        if b1 > 7:
            sys.exit(f"bitfield {t}.{field} spans bytes; extend the generator")
        width = b1 - b0 + 1
        # PowerPC is big-endian: bitfields are allocated from the byte's MSB.
        mask = ((1 << width) - 1) << (8 - b0 - width)
        out.append((prefix, byte, mask, b0, width, t, field))
    return out


def enum_names(path, enum_re, prefix_re):
    # comments first: the item enum's doxygen groups ("/// @}") hold braces
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", open(path).read(), flags=re.S)
    m = re.search(r"typedef enum " + enum_re + r"\s*\{(.*?)\}", text, re.S)
    if not m:
        sys.exit(f"enum {enum_re} not found in {path}")
    body = re.sub(r"//[^\n]*|/\*.*?\*/", "", m.group(1), flags=re.S)
    return [n for n in re.findall(r"^\s*(" + prefix_re + r")\b", body, re.M)]


def value_table(names, strip, headers, lo=None):
    vals = evaluate(names, headers)
    by_val = {}
    for n, v in zip(names, vals):
        short = n[len(strip):] if strip else n
        if short.endswith("Count") or short in ("None", "Max") or v < 0:
            continue
        if lo is not None and v < lo:
            continue
        by_val.setdefault(v, short)
    return by_val


def symbols(names):
    table = {}
    for line in open(os.path.join(DECOMP, "config/GALE01/symbols.txt")):
        m = re.match(r"^(\S+) = \S+:0x([0-9A-Fa-f]+); // (.*)$", line)
        if not m:
            continue
        size = re.search(r"size:0x([0-9A-Fa-f]+)", m.group(3))
        table.setdefault(m.group(1), []).append((int(m.group(2), 16), int(size.group(1), 16) if size else 0))
    out = {}
    for n in names:
        if len(table.get(n, [])) != 1:
            sys.exit(f"symbol {n}: {len(table.get(n, []))} definitions in symbols.txt")
        out[n] = table[n][0]
    return out


def c_table(name, by_val, n=None):
    n = n if n is not None else (max(by_val) + 1 if by_val else 0)
    lines = [f"static const char *const {name}[{n}] = {{"]
    lines += [f'    "{by_val.get(v, "")}",' for v in range(n)]
    lines.append("};")
    return "\n".join(lines)


def main():
    names, exprs = zip(*QUERIES)
    vals = evaluate(list(exprs))
    consts = dict(zip(names, vals))
    print("// Generated by probes/dolphin/melee_layout.py from the Melee decomp. Do not edit.")
    print("#pragma once")
    for n, e, v in zip(names, exprs, vals):
        print(f"#define {n:<28} 0x{v & 0xFFFFFFFF:04X} // {e}")
    for n, (addr, size) in symbols(SYMBOLS).items():
        print(f"#define SYM_{n:<30} 0x{addr:08X}u")
        if size:
            print(f"#define SYM_{n + '_SIZE':<30} 0x{size:X}u")
    for prefix, byte, mask, b0, width, t, field in bitfields():
        print(f"#define {prefix}_BYTE 0x{byte:04X} // {t}.{field}")
        print(f"#define {prefix}_MASK 0x{mask:02X}")

    src = os.path.join(DECOMP, "src")
    # Character / stage / fighter-kind names, lowercased, from the game's own enums.
    ck = value_table(enum_names(f"{src}/melee/ft/forward.h", "CharacterKind", r"CKind_\w+"), "CKind_", HEADERS)
    ck = {v: s.lower() for v, s in ck.items() if v < evaluate(["CKind_Playable_Count"])[0]}
    print(c_table("kMeleeCharacterKindNames", ck))
    fk_all = value_table(enum_names(f"{src}/melee/ft/forward.h", "FighterKind", r"Ft_Kind_\w+"), "Ft_Kind_", HEADERS)
    print(c_table("kMeleeFighterKindNames", {v: s.lower() for v, s in fk_all.items()}))
    ik = value_table(enum_names(f"{src}/melee/it/forward.h", "ItemKind", r"It_P?Kind_\w+"), "", HEADERS)
    print(c_table("kMeleeItemKindNames", {v: re.sub(r"^It_P?Kind_", "", s).lower() for v, s in ik.items()}))
    st = value_table(enum_names(f"{src}/melee/gr/forward.h", "StKind", r"St_Kind_\w+"), "St_Kind_", HEADERS)
    st = {v: s.lower() for v, s in st.items() if v <= evaluate(["St_Kind_Last"])[0] and v >= 2}
    print(c_table("kMeleeStageKindNames", st))

    # Motion state names: common, then one table per character enum.
    co = value_table(enum_names(f"{src}/melee/ft/kinds/ftCommon/forward.h", r"ftCommon_MotionState", r"ftCo_MS_\w+"),
                     "ftCo_MS_", HEADERS)
    print(c_table("kMeleeCommonMotionNames", co, consts["K_FTCO_MS_COUNT"]))
    tables = {}
    for kind, d in sorted(set((k, d) for k, d in KIND_TABLE_DIR.items())):
        if d in tables:
            continue
        path = f"{src}/melee/ft/kinds/{d}/forward.h"
        m = re.search(r"typedef enum (\w+_MotionState)", open(path).read())
        names_ = enum_names(path, m.group(1), r"ft\w\w_MS_\w+")
        strip = re.match(r"(ft\w\w_MS_)", names_[0]).group(1)
        hdr = HEADERS + [f"melee/ft/kinds/{d}/forward.h"]
        by_val = value_table(names_, strip, hdr, lo=consts["K_FTCO_MS_COUNT"])
        base = consts["K_FTCO_MS_COUNT"]
        tables[d] = (f"kMelee{d[2:]}MotionNames", {v - base: s for v, s in by_val.items()})
    for d, (arr, by_val) in sorted(tables.items()):
        print(c_table(arr, by_val))
    fk_rev = {s: v for v, s in fk_all.items()}
    print("static const struct { const char *const *names; int count; } "
          f"kMeleeKindMotionNames[{max(fk_all) + 1}] = {{")
    for v in range(max(fk_all) + 1):
        kind = fk_all.get(v)
        d = KIND_TABLE_DIR.get(kind)
        if d:
            arr, by_val = tables[d]
            print(f"    {{ {arr}, {max(by_val) + 1 if by_val else 0} }}, // {kind}")
        else:
            print(f"    {{ 0, 0 }}, // {kind}")
    print("};")


if __name__ == "__main__":
    main()
