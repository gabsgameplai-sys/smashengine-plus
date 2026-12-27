#!/usr/bin/env python3
"""Emit the C header the Dolphin probe uses for Super Smash Bros. Brawl (RSBE01 rev 2, NTSC-U 1.02).

There is no Brawl decomp, so this pulls from the community references cited in
research/survey/brawl.md, never from hand-typed addresses:
  - function addresses and sizes: the Brawl function map (FaultyPine/Brawlback BrawlFuncMap.map,
    names from the .map files on the Korean disc)
  - global variables: BrawlHeaders' RSBE01.lst (Sammi-Husky/BrawlHeaders)
  - names: enums in BrawlHeaders (ftKind, gmCharacterKind, srStageKind, Fighter::Status::Kind)
Structure offsets BrawlHeaders doesn't pin down (or that clang lays out differently from MWCC, see
BrawlHeaders' README on multiple inheritance) are in OFFSETS below. Each one was read off the
game's own accessor for that field (disassembled from a RAM dump of this revision) and cross-checked
against live memory; the evidence is in the comment next to it.

    probes/dolphin/brawl_layout.py > probes/dolphin/brawl_layout.h
"""
import os
import re
import sys

REFS = os.path.expanduser(os.environ.get("BRAWL_REFS", "~/decomps/brawl_refs"))
MAP = f"{REFS}/BrawlFuncMap.map"
BH = f"{REFS}/BrawlHeaders"
INC = f"{BH}/Brawl/Include"

# (macro, "function/[class]/file" prefix as the map spells it)
FUNCTIONS = [
    ("GF_SCENE_SET_NEXT_SCENE", "setNextScene/[gfSceneManager]/gf_scene.o"),
    ("GF_SCENE_SET_NEXT_SEQUENCE", "setNextSequence/[gfSceneManager]/gf_scene.o"),
    ("GF_SCENE_PROCESS", "process/[gfSceneManager]/gf_scene.o"),
    ("SQ_VS_MELEE_SET_NEXT", "setNext/[sqVsMelee]/sq_vs_melee.o"),
    ("SQ_VS_MELEE_SETUP_MELEE", "setupMelee/[sqVsMelee]/sq_vs_melee.o"),
    ("GF_PAD_UPDATE_GAME", "updateGame/[gfPadSystem]/gf_pad.o"),
    ("GF_PAD_UPDATE_LOW_GC", "updateLowGC/[gfPadSystem]/gf_pad.o"),
    ("GF_PAD_QUEUE_POP", "pop/[gfPadStatusQueue]/gf_pad_queue.o"),
    ("PAD_READ", "PADRead/Pad.o"),
    ("FT_NOTIFY_CHANGE_STATUS", "notifyEventChangeStatus/[Fighter]/fighter.o"),
    ("MT_RAND_GENERATE", "generate/[mtRand]/mt_prng.o"),
    ("MT_RAND_RANDF", "randf/[mtRand]/mt_prng.o"),
    ("MT_RANDF", "randf/mt_prng.o"),
    ("MT_RANDAF", "randaf/mt_prng.o"),
    ("MT_RANDI", "randi/mt_prng.o"),
    # getSpeed of each kinetic-energy class whose speed layout the probe knows (see OFFSETS)
    ("KE_NORMAL_GET_SPEED", "getSpeed/[soKineticEnergyNormal]/so_kinetic_energy_normal"),
    ("KE_GRAVITY_GET_SPEED", "getSpeed/[ftKineticEnergyGravity]/ft_kinetic_energy_gravi"),
    ("KE_GROUND_MOVEMENT_GET_SPEED", "getSpeed/[soKineticEnergyGroundMovement]/so_kinetic_energ"),
    ("KE_JOSTLE_GET_SPEED", "getSpeed/[soKineticEnergyJostle]/so_kinetic_energy_jostle"),
    # hits: hooked at entry; the arguments used are described where brawl_probe.c reads them
    ("DMG_NOTIFY_HIT", "notifyEventCollisionHit/[soDamageModuleImpl]/so_damage_mo"),
    ("DMG_SETUP_STATUS_NORMAL", "setupDamageStatusNormal/[soDamageTransactorActor]/so_dama"),
    ("FT_NOTIFY_SHIELD", "notifyEventCollisionShield/[Fighter]/fighter.o"),
    ("ATK_CHECK_REBOUND", "checkRebound/[soCollisionAttackModuleImpl]/so_collision_a"),
    ("CATCH_NOTIFY_CATCH", "notifyEventCollisionCatch/[soCatchModuleImpl]/so_catch_mo"),
    ("STOP_SET_HIT_STOP_FRAME", "setHitStopFrame/[soStopModuleImpl]/so_stop_module_impl.o"),
    ("DAMAGE_FLY_CORRECT_VECTOR", "correctDamageVector/[ftStatusUniqProcessDamageFly]/ft_sta"),
    # the fighters' attack-part array class (its vtable's size slot), to check the layout below applies
    ("ATK_PARTS5_SIZE", "size/[soArrayVector<21soCollisionAttackPart,5>]/em_unreso"),
    # articles (Weapon, a StageObject with the same module accesser): hooked at entry, r3 = the weapon
    ("WN_ACTIVATE", "activate/[Weapon]/weapon.o"),
    ("WN_DEACTIVATE", "deactivate/[Weapon]/weapon.o"),
    ("WN_REFLECT", "reflect/[Weapon]/weapon.o"),
    # items (BaseItem, a StageObject too; Snake's grenade): hooked at entry, r3 = the item
    ("BI_ACTIVATE", "activate/[BaseItem]/item.o"),
    ("BI_DEACTIVATE", "deactivate/[BaseItem]/item.o"),
    # r3 = the reflecting Fighter; called (through the fighter's own override) before Weapon::reflect
    ("FT_NOTIFY_REFLECTOR", "notifyEventCollisionReflector/[Fighter]/fighter.o"),
]

# Globals from RSBE01.lst: (macro, name). Module-relative entries ("27,6,2E68") are emitted as
# module id / section / offset for the probe to resolve against the loaded REL.
GLOBALS = [("G_GAME_GLOBAL", "g_GameGlobal"), ("G_MT_RAND", "g_mtRand"), ("G_FT_MANAGER", "g_ftManager")]

OFFSETS = [
    # --- scene system (BrawlHeaders gf/gf_scene.h has the class; these are what the code uses) ---
    ("SCENE_MGR_CURRENT_SCENE", 0x4, "gfSceneManager.m_currentScene (header)"),
    ("SCENE_MGR_SCENES", 0x18, "gfSceneManager.m_scenes[100] (header)"),
    ("SCENE_MGR_SEQUENCES", 0x1A8, "gfSceneManager.m_sequences[50] (header)"),
    ("SCENE_MGR_SCENE_COUNT", 0x270, "gfSceneManager.m_sceneCount (header; setNextScene: lwz r29,624(r3))"),
    ("SCENE_MGR_SEQUENCE_COUNT", 0x274, "gfSceneManager.m_sequenceCount (header)"),
    ("SCENE_MGR_RESULT", 0x284, "scene result; scBoot::process stores 0 here before ending, sqVsMelee::setNext reads it"),
    ("SCENE_MGR_STEP", 0x288, "process step; gfSceneManager::process: 1 = running, 2 = exit current scene"),
    ("SCENE_MGR_SDA_OFFSET", -17344, "gfSceneManager::getInstance: lwz r3,-17344(r13)"),
    ("SQ_STATE", 0x8, "sqVsMelee::setNext: lwz r0,8(r15) is the state-machine switch"),
    ("SQ_SCENE_MGR", 0x14, "sqVsMelee::setNext: lwz r3,20(r15) before setNextScene"),
    ("GG_MODE_MELEE", 0x8, "GameGlobal.m_modeMelee (header)"),
    ("GG_SEL_CHAR", 0x10, "GameGlobal.m_selCharData (header; gmInitGlobalModeMelee lwz r27,16)"),
    ("GG_SEL_STAGE", 0x14, "GameGlobal.m_selStageData (header; setupMelee lwz r26,20)"),
    ("GG_APP_DATA", 0x0, "GameGlobal.m_appData (header)"),
    ("APP_GAME_FRAME", 0x4, "GameGlobal::getGameFrame: integer part lwz r3,4(appData)"),
    ("SEL_CHAR_PLAYERS", 0xB8, "gmSelCharData.m_playersInitData (header; setupMelee reads +184)"),
    ("PLAYER_INIT_SIZE", 0x5C, "sizeof(gmPlayerInitData) (header; setupMelee stride 92)"),
    ("PID_KIND", 0x0, "gmPlayerInitData.m_characterKind"),
    ("PID_STATE", 0x1, "gmPlayerInitData.m_state (3 = no player: setupMelee skips it)"),
    ("PID_STOCK", 0x4, "gmPlayerInitData.m_stockCount"),
    ("PID_COLOR_FILE", 0x5, "gmPlayerInitData.m_colorFileNo (setupMelee reads sel+189)"),
    ("PID_CONTROLLER", 0x7, "gmPlayerInitData.m_controllerNo = pad + 1, 0 = none: scMelee::startPatch copies it to +0x3D,"),
    ("PID_PAD_PLUS_ONE", 0x3D, "  and stSetBottonConfig passes (+0x3D) - 1 to ipPadConfig::setButtonConfig (none if +7 is 0)"),
    ("PID_TEAM", 0xB, "gmPlayerInitData.m_teamNo (setupMelee reads sel+195)"),
    ("PID_CPU_RANK", 0x1F, "gmPlayerInitData.m_cpuRank (header): the CPU level, 1-9 (m_state 1 = CPU, emu_match.sh play mode)"),
    ("SEL_STAGE_KIND", 0x22, "gmSelStageData.m_stageKind (header; setupMelee lhz 34(r26))"),
    ("MODE_MELEE_INIT", 0x8, "gmGlobalModeMelee.m_meleeInitData (header)"),
    ("MODE_MELEE_PLAYERS", 0x98, "gmGlobalModeMelee.m_playersInitData (header; setupMelee writes +152)"),
    ("MID_RULE_BYTE", 0x1, "gmMeleeInitData: m_gameRule:3 is the top 3 bits of byte 1 (gmSetRuleToGlobalModeMelee rlwinm 27,29,31 on +9)"),
    ("MID_ITEM_FREQ", 0xE, "gmMeleeInitData.m_itemFrequency (header)"),
    ("MID_ITEM_SWITCH", 0x28, "gmMeleeInitData.m_itSwitch, 16 bytes (header)"),
    ("MID_TIME_LIMIT_FRAMES", 0x18, "gmMeleeInitData.m_timeLimitFrames (header)"),
    # --- pads ---
    ("PAD_SYS_RAW", 0x40, "gfPadSystem raw pads (updateLow: addi r26,r25,64 passed to updateLowGC)"),
    ("PAD_STATUS_SIZE", 0x40, "sizeof(gfPadStatus) (header)"),
    ("PAD_ROWS", 8, "updateGame loops 8 pads per queue row"),
    ("PADST_BUTTONS", 0x0, "gfPadStatus.m_buttonsCurrentFrame (updateLowGC stores PADStatus.button here and at +4)"),
    ("PADST_BUTTONS2", 0x4, "gfPadStatus.m_buttonsCurrentFrame2 (gfPadStatus::update reads the new buttons here)"),
    ("PADST_STICK_X", 0x30, "gfPadStatus.m_stickX (updateLowGC copies PADStatus bytes 2..7 to +48..+53)"),
    ("PADST_STICK_Y", 0x31, ""), ("PADST_SUBSTICK_X", 0x32, ""), ("PADST_SUBSTICK_Y", 0x33, ""),
    ("PADST_TRIGGER_L", 0x34, ""), ("PADST_TRIGGER_R", 0x35, ""),
    ("PADST_ANALOG_B", 0x36, "updateLowGC copies PADStatus.analogB (byte 9) here"),
    ("PADST_ERR", 0x38, "gfPadStatus.m_error"),
    ("PADST_TYPE", 0x3C, "gfPadStatus.m_controllerType (0 = GameCube)"),
    ("UPDATE_GAME_POP_BUF", 0x48, "updateGame: pop(queue, r1+72)"),
    ("PADREAD_BUF", 0x8, "updateLowGC: PADRead(r1+8), 12-byte PADStatus x4"),
    # --- fighters ---
    ("FTM_ENTRY_MANAGER", 0x154, "ftManager.m_entryManager (header + ftManager::getFighter lwz r3,340(r3))"),
    ("ENTRY_MGR_ENTRIES", 0x0, "ftEntryManager.m_entries (live memory: array pointer, then count 9)"),
    ("ENTRY_MGR_COUNT", 0x4, ""),
    ("ENTRY_SIZE", 0x244, "sizeof(ftEntry) (header)"),
    ("ENTRY_ACTIVE_INSTANCE", 0xA, "ftEntry.m_activeInstanceIndex (ftManager::getFighter lbz r0,10(r3))"),
    ("ENTRY_OWNER", 0x28, "ftEntry.m_owner (header)"),
    ("ENTRY_INSTANCES", 0x30, "ftEntry.m_instances[4] {ftKind, Fighter*} (getFighter lwz r3,52(r3+8*i))"),
    ("ENTRY_PLAYER_NO", 0x58, "ftEntry.m_playerNo (header)"),
    ("OWNER_DATA", 0x0, "ftOwner.m_data (ftOwner::getDamage lwz r3,0(r3))"),
    ("OWNER_DATA_DAMAGE", 0x24, "ftOwner::getDamage: lfs f1,36(data)"),
    ("SO_MODULE_ACCESSER", 0x60, "StageObject.m_moduleAccesser (header; live: points back to the Fighter at +8)"),
    ("MA_ENUMERATION", 0xD8, "soModuleAccesser.m_enumerationStart (header comment +0xD8; clang says 0xDC, wrong)"),
    ("MOD_MOTION", 2 * 4, "soModuleEnumeration slots (BRE module table: 2 Motion, 3 Posture, 4 Ground, 5 Situation,"),
    ("MOD_POSTURE", 3 * 4, "  14 Damage, 17 Stop, 23 Controller, 25 WorkManage, 28 Status, 31 Kinetic)"),
    ("MOD_GROUND", 4 * 4, ""), ("MOD_SITUATION", 5 * 4, ""), ("MOD_STOP", 17 * 4, ""),
    ("MOD_CONTROLLER", 23 * 4, ""), ("MOD_WORK", 25 * 4, ""), ("MOD_STATUS", 28 * 4, ""), ("MOD_KINETIC", 31 * 4, ""),
    ("POSTURE_POS", 0xC, "soPostureModuleSimple.m_pos (header, after vtable+soNullable+accesser; live: spawn x=+-60)"),
    ("POSTURE_PREV_POS", 0x18, "soPostureModuleSimple.m_prevPos"),
    ("POSTURE_LR", 0x40, "soPostureModuleSimple.m_lr (live: +-1.0)"),
    ("FT_CONTROLLER_CURRENT", 0x14C, "ftControllerModuleImpl::getStickX/getButton: lwz r3,332(r3) is the controller they ask"),
    ("FT_CONTROLLER_REVERSE_X", 0x160, "ftControllerModuleImpl::getStickX negates the stick when this word is nonzero"),
    ("CONTROLLER_STICK", 0x8, "soControllerImpl::getStickX/getStickY (vtable +76/+80 of that controller): lfs f1,8 / 12(r3)"),
    ("CONTROLLER_BUTTON", 0x44, "soControllerImpl::getButton (vtable +156): lwz r3,68(r3)"),
    ("STATUS_KIND", 0x34, "soStatusModuleImpl::getStatusKind: lwz r3,52(r3)"),
    ("MOTION_FRAME", 0x40, "soMotionModuleImpl::getFrame: lfs f1,64(r3)"),
    ("MOTION_RATE", 0x4C, "soMotionModuleImpl::getRate: lfs f1,76(r3)"),
    ("MOTION_KIND", 0x58, "soMotionModuleImpl::getKind: lwz r3,88(r3)"),
    ("SITUATION_KIND", 0x2C, "soSituationModuleImpl::getKind: lwz r3,44(r3)"),
    ("STOP_HIT_STOP_REAL_FRAME", 0x10, "soStopModuleImpl::getHitStopRealFrame: lwz r3,16(r3)"),
    ("WORK_GENERAL_WORKS", 0x1C, "soWorkManageModuleImpl::getInt: lwz r3,28(r3 + 4*(id>>28))"),
    ("GENERAL_WORK_INTS", 0xC, "soGeneralWorkSimple::getIntWork: lwz r3,12(r3)"),
    ("GENERAL_WORK_FLOATS", 0x14, "soGeneralWorkSimple float array (live: Float_Guard_Shield = 50.0)"),
    ("WORK_INT_JUMP_COUNT", 0x10000001, "Fighter::Instance::Work::Int_Jump_Count (BrawlHeaders ft/fighter.h)"),
    ("WORK_INT_DAMAGE_REACTION_FRAME", 0x10000038, "Fighter::Instance::Work::Int_Damage_Reaction_Frame"),
    ("WORK_INT_CLIFF_NO_CATCH_FRAME", 0x10000002, "Fighter::Instance::Work::Int_Cliff_No_Catch_Frame (the regrab lockout)"),
    ("WORK_FLOAT_GUARD_SHIELD", 0x11000003, "Fighter::Instance::Work::Float_Guard_Shield"),
    ("GROUND_SHAPES", 0x28, "soGroundModuleImpl::getRhombus: lwz r3,40(r3) is the shape array"),
    ("SHAPE_ARRAY_FIRST", 0xC, "soArrayVector<soGroundShapeImpl,1>::atFastAbstractSub: element i = array + 12 + 68*i"),
    ("SHAPE_SAVE_POS", 0x8, "soGroundShapeImpl.m_savePos (header; live: equals the fighter's x)"),
    ("SHAPE_OFFSET", 0x10, "soGroundShapeImpl.m_offset (header)"),
    ("SHAPE_24", 0x18, "soGroundShapeImpl.m_24 / m_28 (header names them nothing; see brawl_probe.c)"),
    ("KINETIC_ENERGIES", 0x14, "soKineticModuleImpl.m_kineticEnergyInstanceManager (getEnergy lwz r3,20(r3))"),
    ("KE_UNITS", 0x1C, "instance manager: {energy*, id, attribute} units of 12 bytes from +28 (live memory)"),
    ("KE_UNIT_SIZE", 0xC, ""),
    ("KE_COUNT", 8, "Fighter::Kinetic::Energy::Id: Motion Gravity Control Stop Damage Env_Wind Ground_Movement Jostle"),
    ("KE_ENABLE_BYTE", 0x5, "getSumSpeed skips an energy unless bit 0x80 of byte 5 is set (soEnable)"),
    ("KE_NORMAL_SPEED", 0x8, "soKineticEnergyNormal::getSpeed returns (+8, +12); so does the damage energy's"),
    ("KE_GRAVITY_SPEED_Y", 0xC, "ftKineticEnergyGravity::getSpeed returns (0, +12)"),
    ("KE_GROUND_MOVEMENT_SPEED", 0x10, "soKineticEnergyGroundMovement::getSpeed returns (+16, +20)"),
    # --- hits ---
    ("MOD_ATTACK", 7 * 4, "soModuleEnumeration: 7 CollisionAttack, 8 CollisionHit, 14 Damage, 15 Catch, 17 Stop"),
    ("MOD_HIT", 8 * 4, ""), ("MOD_DAMAGE", 14 * 4, ""), ("MOD_CATCH", 15 * 4, ""),
    ("ATK_PARTS", 0x30, "soCollisionAttackModuleImpl: getGroup/getSize: lwz r3,48(r3) is the part array"),
    ("ARRAY_RING_WORD", 0x8, "soArrayVector: top index = bits 31..28 (getTopIndex: lwz 8(r3); srawi 28)"),
    ("ARRAY_ELEMS", 0xC, "soArrayVector<T,N>::atFastAbstractSub: element i = array + 12 + sizeof(T)*((top + i) mod N)"),
    ("ATK_PARTS_CAP", 5, "soArrayVector<soCollisionAttackPart,5>::capacity: li r3,5"),
    ("ATK_PART_SIZE", 0x90, "sizeof(soCollisionAttackPart) (atFastAbstractSub: mulli 144; header)"),
    ("ATK_PART_STATUS", 0x0, "soCollisionAttackPart.m_status (header: 0 inactive, 1 set, 2 active; live: 2 on active frames)"),
    ("ATK_PART_DATA", 0x4, "soCollisionAttackPart.m_attackData (getSize: lfs 20(elem) = data + 0x10, m_size)"),
    ("ATK_PART_GROUP", 0x88, "soCollisionAttackPart.m_groupIndex (getGroup: lwz 136(elem))"),
    # soCollisionAttackData (header, 64 bytes; bitfields MSB-first, checked on a Marth jab: node 65, all
    # categories, situation 3, all parts, attribute 2 = cutup, sound cutup, setOff 3 = clank, shieldable,
    # direct, region 10 = sword)
    ("AD_POWER", 0x0, "m_power (int)"), ("AD_OFFSET", 0x4, "m_offsetPos"), ("AD_SIZE", 0x10, "m_size"),
    ("AD_VECTOR", 0x14, "m_vector (angle; 361.. specials)"), ("AD_KBG", 0x18, "m_reactionEffect"),
    ("AD_FKB", 0x1C, "m_reactionFix"), ("AD_BKB", 0x20, "m_reactionAdd"), ("AD_TRIP", 0x24, "m_slipChance"),
    ("AD_HITLAG_MUL", 0x28, "m_hitStopFrame"), ("AD_SDI_MUL", 0x2C, "m_hitStopDelay"),
    ("AD_BITS0", 0x30, "node:9 category:10 situation:3 targetLr:1 part:4 attribute:5"),
    ("AD_BITS1", 0x34, "soundLevel:2 soundAttribute:5 setOff:2 noScale:1 shieldable:1 reflectable:1 absorbable:1 subShield:9 _:10"),
    ("AD_BITS2", 0x38, "serialHitFrame:16 direct:1 invalidInvincible:1 invalidXlu:1 lrCheck:3 catch:1 noTeam:1 noHitStop:1 noEffect:1 noTransaction:1 region:5"),
    ("HIT_GROUPS", 0x58, "soCollisionHitModuleImpl: getInvincibleFrameGlobal: lwz r3,88(r3) is the hit-group array"),
    ("HIT_GROUP_SIZE", 0x38, "sizeof(soCollisionHitGroup) (header 56)"),
    ("HG_WHOLE", 0x1C, "soCollisionHitGroup.m_whole (header; getTotalStatus = max(m_whole, m_global))"),
    ("HG_GLOBAL", 0x20, "soCollisionHitGroup.m_global (header; getGlobal: lwz 32(r3))"),
    ("HIT_PARTS", 0x30, "soCollisionHitModuleImpl: getStatus passes lwz 48(module) to soCollisionHitGroup::getPartStatus"),
    ("HIT_PART_SIZE", 0x68, "sizeof(soCollisionHitPart) (header)"),
    ("HP_STATUS", 0x0, "soCollisionHitPart.m_status (getPartStatus: lwz 0(elem))"),
    ("HP_START", 0x8, "soCollisionHitPart.m_hitData.m_startOffsetPos (header)"),
    ("HP_END", 0x14, "soCollisionHitData.m_endOffsetPos (header)"),
    ("HP_SIZE", 0x20, "soCollisionHitData.m_size (header)"),
    ("HP_BITS", 0x24, "soCollisionHitData: nodeIndex:9 part:2 height:2 _:2 shapeType:1 _:16 (header)"),
    ("HG_XLU_FRAME", 0x24, "soCollisionHitGroup.m_xluFrameGlobal (header)"),
    ("HG_INVINCIBLE_FRAME", 0x28, "soCollisionHitGroup.m_invincibleFrameGlobal (getInvincibleFrameGlobal: lwz 40(group))"),
    ("DAMAGE_ARRAY", 0x40, "soDamageModuleImpl::getDamage: lwz r3,64(r3) is the soDamage array, at(i), lfs f1,0"),
    ("SO_DAMAGE_DAMAGE", 0x0, "soDamage.m_damage (header; live: the victim's percent after a hit, 14.7)"),
    ("DAMAGE_LOG", 0xBC, "soDamageModuleActor::getDamageLog: addi r3,r3,188 (soDamageLog, header, 0x48 bytes)"),
    ("DL_REACTION", 0x0, "soDamageLog.m_reaction (knockback)"), ("DL_LEVEL", 0x4, "m_level"), ("DL_HEIGHT", 0x8, "m_height"),
    ("DL_SPEED", 0xC, "m_speed (launch speed x, y)"), ("DL_ANGLE", 0x14, "m_angle"), ("DL_LR", 0x18, "m_lr"),
    ("DL_FRAME", 0x1C, "m_frame (hitstun)"), ("DL_HIT_STOP_FRAME", 0x20, "m_hitStopFrame"),
    ("DL_ATTRIBUTE", 0x24, "m_attribute"), ("DL_DAMAGE_ADD", 0x28, "m_damageAdd"),
    ("DL_ATTACKER_TASK", 0x3C, "m_attackerTaskId"),
    ("TASK_ID", 0x28, "gfTask.m_taskId (header; live: equals the damage log's attacker task id)"),
    ("CLOG_TASK_ID", 0xC, "soCollisionLog.m_taskId: the other party's task"),
    ("CLOG_POS", 0x10, "soCollisionLog.m_pos"),
    ("CLOG_COLLISION_INDEX", 0x24, "soCollisionLog.m_collsionIndex (u8)"),
    ("CLOG_DAMAGE_INDEX", 0x25, "soCollisionLog.m_damageIndex (u8)"),
    # World shapes. soCollisionAttackModuleImpl::getCenterPos(index): part = parts[index]; then
    # soCollision::getCollision(module + 0x68, part.m_groupIndex, index): the soCollision's group array
    # (+8, soArrayVector of 0x78-byte soCollisionGroup), group g, ut::List_GetNth(group + 0x1C, index);
    # the result's getCenterPos. soCollisionHitModuleImpl::getCenterPos does the same from module + 0x38
    # (soCollisionHitGroup::getCenterPos). The list's objects are clSphere / clCapsule
    # (clSphere::update, clCapsule::update: +0 first centre, +0xC radius, +0x34 second centre;
    # clCapsule::getCenterPos = the midpoint). Live: an attack sphere holds this tick's centre at +0 and
    # last tick's at +0x34 (the swept pair; equal on its first frame and during hitlag), and the contact
    # point it last hit at +0x10 (= the collision log's m_pos); a hurt capsule holds the two world ends,
    # computed from the bone matrix at +0x40 (3x4) and the part's bone-local start/end.
    ("ATK_COLLISION", 0x68, "soCollisionAttackModuleImpl: getCenterPos passes addi r3,r30,104 to soCollision::getCollision"),
    ("HIT_COLLISION", 0x38, "soCollisionHitModuleImpl: getCenterPos passes addi r5,r30,56 to soCollisionHitGroup::getCenterPos"),
    ("MOD_CATCHCOLL", 12 * 4, "soModuleEnumeration slot 12: CollisionCatch (the grabber's catch boxes)"),
    ("CATCH_COLLISION", 0xC0, "soCollisionCatchModuleImpl.m_collision: update passes addi r3,r3,192 to soCollision::initCheck"),
    ("COLL_GROUPS", 0x8, "soCollision.m_collisionGroupArray (getCollision: lwz r3,8(r3), then at(group))"),
    ("COLL_GROUP_SIZE", 0x78, "sizeof(soCollisionGroup) (header 120)"),
    ("COLL_GROUP_LIST", 0x1C, "getCollision: addi r3,r3,28 passed to nw4r::ut::List_GetNth"),
    ("UT_LIST_COUNT", 0x8, "nw4r::ut::List {head, tail, u16 numObjects, u16 offset}"),
    ("UT_LIST_OFFSET", 0xA, "offset of each object's ut::Link {prev, next}"),
    ("CL_POS", 0x0, "clSphere/clCapsule: first centre (update stores its 2nd argument here)"),
    ("CL_RADIUS", 0xC, "clSphere/clCapsule: radius (update stores f1 here)"),
    ("CL_POS2", 0x34, "clSphere/clCapsule: second centre (update stores its 3rd argument here)"),
    # --- reflectors (soCollisionShieldModuleImpl, BrawlHeaders so/collision/so_collision_shield_module_impl.h;
    # the reflector module is enumeration slot 10). Its soCollision (+0x28) holds one clSphere per part in
    # the soCollision group the part's shield group names (Fox: one sphere in group 2, 8.5 on TransN).
    # soCollisionShieldPart::update (0x807511DC) sets its clSphere's byte +0x24 to 1 when the part is on
    # (part status +0x5C nonzero: the sphere is moved to it this frame), else to 0.
    ("MOD_REFLECTOR", 10 * 4, "soModuleEnumeration: 9 CollisionShield, 10 CollisionReflector, 11 CollisionAbsorber"),
    ("SHIELD_COLLISION", 0x28, "soCollisionShieldModuleImpl.m_collision (header; update passes addi r4,r3,40)"),
    ("CL_ACTIVE", 0x24, "clSphere: 1 while its shield part is on (soCollisionShieldPart::update: stb 36(r5))"),
    ("CL_SCALE", 0x48, "clSphere: the node's scale the radius is multiplied by (live: Fox 1.08, -1.08 facing left)"),
    ("CL_SVEC", 0x70, "clCapsule: the scale vector, the bone matrix's column lengths (clCapsule::update via 0x8003E6DC)"),
    # --- articles (Weapon; BrawlHeaders wn/weapon.h) ---
    ("MOD_TEAM", 6 * 4, "soModuleEnumeration slot 6: team (Weapon::reflectSettingTeam sets it from the reflector's)"),
    ("TEAM_OWNER_TASK", 0x30, "the team module's owner task id (live: a weapon's is its fighter's task, 0x76 -> 0x83 when the"
                              " other Fox reflects it; -1 on fighters)"),
    ("WN_KIND", 0xB8, "the weapon kind (Weapon::deactivate: lwz r3,184(r30) passed to wnInfo::isFinal; live: 31 bullet, 30 gun)"),
    ("BI_KIND", 0x8C0, "BaseItem.m_itKind (BaseItem::getItKind: lwz r3,2240(r3); structs.toml via tools/brawl_lift.py)"),
    ("WN_ARTICLE_ID", 0xC0, "Weapon::getArticleId: lwz r3,192(r3) (the owner's article index: Fox 0 gun, 1 bullet)"),
    ("WORK_INT_WN_FOUNDER", 0x10000000, "Weapon::Instance::Work::Int_Activate_Founder_Id (getFounderTaskId reads it)"),
    ("WORK_INT_WN_INIT_LIFE", 0x10000003, "Weapon::Instance::Work::Int_Init_Life"),
    ("WORK_INT_WN_LIFE", 0x10000004, "Weapon::Instance::Work::Int_Life"),
    ("ATK_PARTS_VT_SIZE", 0x14, "soArrayVector vtable: size() (live: Fox's bullet's part array is <soCollisionAttackPart,4>)"),
]

KINETIC_NAMES = ["motion", "gravity", "control", "stop", "damage", "env_wind", "ground_movement", "jostle"]


def load_map():
    out = {}
    for line in open(MAP):
        p = line.split()
        if len(p) >= 5 and re.match(r"^[0-9a-f]{8}$", p[0]):
            out.setdefault(p[4], []).append((int(p[0], 16), int(p[1], 16)))
    return out


def load_lst():
    out = {}
    for line in open(f"{BH}/RSBE01.lst"):
        m = re.match(r"^\s*([0-9A-Fa-f,]+):\s*(\w+)", line)
        if m:
            out[m.group(2)] = m.group(1)
    return out


def enum_values(path, enum_re):
    """Parse `enum X { A = 0x1, B, ... }` (explicit or implicit values) into [(name, value)]."""
    text = open(path).read()
    m = re.search(r"enum " + enum_re + r"\s*\{(.*?)\}", text, re.S)
    if not m:
        sys.exit(f"enum {enum_re} not in {path}")
    body = re.sub(r"//[^\n]*|/\*.*?\*/", "", m.group(1), flags=re.S)
    out, v = [], -1
    for item in body.split(","):
        item = item.strip()
        if not item:
            continue
        name, _, val = item.partition("=")
        name = name.strip()
        v = int(val.strip(), 0) if val.strip() else v + 1
        out.append((name, v))
    return out


def c_table(name, by_val):
    n = max(by_val) + 1
    lines = [f"static const char *const {name}[{n}] = {{"]
    lines += [f'    "{by_val.get(v, "")}",' for v in range(n)]
    return "\n".join(lines + ["};"])


def c_alias_table(name, pairs):
    lines = [f"static const brawl_alias {name}[] = {{"]
    lines += [f'    {{ "{n}", {v} }},' for n, v in pairs]
    return "\n".join(lines + ["    { 0, -1 },", "};"])


def main():
    fmap, lst = load_map(), load_lst()
    print("// Generated by probes/dolphin/brawl_layout.py (Brawl function map, BrawlHeaders). Do not edit.")
    print("#pragma once")
    print("typedef struct { const char *name; int value; } brawl_alias;")
    for macro, name in FUNCTIONS:
        hits = fmap.get(name, [])
        if len(hits) != 1:
            sys.exit(f"{name}: {len(hits)} entries in the map")
        a, s = hits[0]
        print(f"#define {macro:<32} 0x{a:08X}u // {name}")
        print(f"#define {macro + '_SIZE':<32} 0x{s:X}u")
    for macro, name in GLOBALS:
        v = lst.get(name)
        if v is None:
            sys.exit(f"{name} not in RSBE01.lst")
        if "," in v:
            mod, sec, off = v.split(",")
            print(f"#define {macro}_MODULE {int(mod)} // RSBE01.lst: {name} = {v}")
            print(f"#define {macro}_SECTION {int(sec)}")
            print(f"#define {macro}_OFFSET 0x{int(off, 16):X}u")
        else:
            print(f"#define {macro:<32} 0x{int(v, 16):08X}u // RSBE01.lst: {name}")
    for macro, v, why in OFFSETS:
        print(f"#define {macro:<32} {v:#x}{'' if v >= 0 else ''} // {why}" if v >= 0 else f"#define {macro:<32} ({v}) // {why}")
    print("static const char *const kBrawlKineticNames[8] = { " + ", ".join(f'"{n}"' for n in KINETIC_NAMES) + " };")

    # Names. Canonical = the last alias the header lists for a value (BrawlHeaders puts the game's
    # internal name last: Fighter_DonkeyKong/Fighter_Donkey, FinalDestination/Final).
    def canon(pairs, prefix):
        by_val = {}
        for n, v in pairs:
            by_val[v] = n[len(prefix):].lower() if n.startswith(prefix) else n.lower()
        return by_val
    ft = [(n, v) for n, v in enum_values(f"{INC}/ft/ft_entry.h", "ftKind") if n != "Fighter_Count"]
    print(c_table("kBrawlFtKindNames", canon(ft, "Fighter_")))
    ck = [(n, v) for n, v in enum_values(f"{INC}/gm/gm_lib.h", "gmCharacterKind") if v < 0x3E]
    print(c_alias_table("kBrawlCharacterKinds", [(n[len("Character_"):].lower(), v) for n, v in ck]))
    st = enum_values(f"{INC}/gm/gm_lib.h", "srStageKind")
    print(c_alias_table("kBrawlStageKinds", [(n.lower(), v) for n, v in st]))
    print(c_table("kBrawlStageNames", canon(st, "")))
    text = open(f"{INC}/ft/fighter.h").read()
    status = re.search(r"struct Status \{\s*enum Kind \{(.*?)\};", text, re.S).group(1)
    pairs = [(n, int(v, 0)) for n, v in re.findall(r"^\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", status, re.M)]
    by_val = {}
    for n, v in pairs:
        by_val.setdefault(v, n)
    print(c_table("kBrawlStatusNames", by_val))
    # Weapon kinds, from the class-info templates in the map (wnClassInfoImpl<kind, wnName, ...>):
    # "wnFoxBlasterBullet" -> "fox_blaster_bullet". Only kinds with such an entry are named.
    wk = {}
    for name in fmap:
        m = re.match(r"createArray/\[wnClassInfoImpl<(\d+),\d+wn(\w+?)(?:,|>)", name)
        if m:
            wk[int(m.group(1))] = re.sub(r"(?<!^)(?=[A-Z])", "_", m.group(2)).lower()
    print(c_table("kBrawlWeaponKindNames", wk))


if __name__ == "__main__":
    main()
