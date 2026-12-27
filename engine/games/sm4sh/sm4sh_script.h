// sm4sh_script.h — Smash 4 ACMD move scripts as core scripts (ARCHITECTURE §2.5).
//
// Files (claim sm4sh.fmt.acmd; tier 3: SALT Scripting/AnimCMD/ACMDFile.cs): per fighter
// script/animcmd/body/{game,effect,sound,expression}.bin, one per category. "ACMD", u32 version
// (2; byte 4 = 0 big-endian Wii U, 2 little-endian 3DS), u32 script count, u32 command count,
// then (u32 hash, u32 offset) per script. A script's hash is its motion's mtable hash (CRC-32 of
// the lowercased motion name). A script is a run of commands {u32 opcode (CRC-32 of the command
// name), params...} whose size comes from the dictionary (gen/sm4sh_acmd.h), ended by
// Script_End (0x5766F889). Only `game` affects the sim; the rest are cosmetic.
//
// Translation (following brawl_script / melee_script):
//   ACMD                                     IR
//   FRAME n (float)                          SOP_WAIT_ABS n-1   (claim sm4sh.acmd.frame-one-based:
//                                            FRAME n runs on motion frame n-1, 0-based; Dash's
//                                            FRAME 11 STRANS_ON(10) -> Run on dash frame 10, the
//                                            probe's 10-tick dash)
//   WAIT n (float)                           SOP_WAIT_REL n
//   Set_Loop n / the Goto that closes it     SOP_LOOP_BEGIN (n < 0 -> 0, forever) / SOP_LOOP_END
//                                            (every Goto seen targets the command after a
//                                            Set_Loop; any other Goto becomes SOP_GOTO)
//   Loop_Rest                                SOP_WAIT_LOOP (wait for the animation to wrap; claim
//                                            sm4sh.acmd.loop-rest)
//   CALL hash / JUMP hash                    SOP_CALL / SOP_GOTO to that script of the same file,
//                                            else of the category's common file, translated in
//                                            place (claim sm4sh.acmd.call-jump: looping motions end
//                                            "Loop_Rest; JUMP(own hash)"); a target in neither
//                                            stays a raw SOP_GAME OTHER
//   Script_End                               SOP_RETURN (ends the thread when nothing called it)
//   True/False/Is_Bool/Is_Not_Bool off       SOP_GAME SM4SH_SOP_IF, a2 = where to go when the
//                                            test fails (the command + off words: the start of
//                                            the else block when an Else closes the then block)
//   Else off                                 SOP_GOTO past the else block (Else + off words); only
//                                            reached by falling out of the then block
//   anything else                            SOP_GAME SM4SH_SOP_<class>
//
// SOP_GAME layout (as brawl): a0 SM4SH_SOP_*, a1 the opcode, a2 branch target (IR word index,
// SM4SH_NO_TARGET if none), then the command's parameters as stored (raw 32-bit words; their
// types are the dictionary's fmt). The TEST ops (IS_FLAG, IS_RANDOM, compares) set the condition
// the next IF reads: the module keeps it (semantics per SALT; claim sm4sh.acmd.conditions).
// A hitbox or throw command (classes HITBOX and GRAB) has no branch: its a2 is where it came from, file << 31 | byte offset in that
// file (file 0 the fighter's or weapon's own, 1 the common one), which names its arguments for lab mode (sm4sh_tune.c).
#pragma once
#include <stdio.h>

#include "sm_script.h"

#define SM4SH_NO_TARGET 0xFFFFFFFFu

enum {
    SM4SH_SOP_COSMETIC = 0,   // effects, sound, rumble, camera, visibility, slope/foot IK
    SM4SH_SOP_OTHER,          // NOP and unnamed opcodes (raw)
    SM4SH_SOP_IF,             // True/False/Is_Bool/Is_Not_Bool: a2 = false target
    SM4SH_SOP_COND_MARKER,    // IF/ELSE/ENDIF/SWITCH/CASE... one-word markers (raw)
    SM4SH_SOP_LOOP_REST,      // WAIT_LOOP_CLR
    SM4SH_SOP_TEST,           // IS_FLAG, IS_RANDOM, IS_EXIST_ARTICLE, *_Compare
    SM4SH_SOP_MOTION,         // Set_Frame_Speed (motion rate), Set_Frame_Duration, MOT_CHANGE...
    SM4SH_SOP_HITBOX,         // Hitbox, Special_Hitbox, Extended_*, Collateral_*
    SM4SH_SOP_HITBOX_MOD,     // Remove_(All_)Hitbox(es), Change_Hitbox_*, Move_Hitbox, ATK_*
    SM4SH_SOP_GRAB,           // Grab_Collision*, Throw_Specifier/Applier
    SM4SH_SOP_HURTBOX,        // Body_Collision, Set_Bone_Intangibility, Undo_Bone_Collision
    SM4SH_SOP_DAMAGE,         // Set_Armor, SHIELD_ON/OFF, REFLECTOR, Search_Collision
    SM4SH_SOP_TRANSITION,     // STRANS_ON/OFF/GROUP_ON, ENABLE_CANCEL
    SM4SH_SOP_VARIABLE,       // ON_FLAG/OFF_FLAG/SET_INT/SET_FLOAT/ADD_*
    SM4SH_SOP_KINETIC,        // Add_Momentum, Set_Kinetic_Handler, Disallow_*_Movement, SET_AIR
    SM4SH_SOP_GROUND,         // IGNORE_BOX2D_*, ledgegrab, MODIFY_RHOMBUS*, GROUND_SHAPE_FLAG
    SM4SH_SOP_FIGHTER,        // Reverse_Direction, START_CHARGE, SA_SET, time manipulation...
    SM4SH_SOP_ARTICLE,        // GENERATE_ARTICLE, Fire_Weapon, Set_*_Article_Action...
    SM4SH_SOP_ITEM,           // item commands
    SM4SH_SOP_FLOW,           // (dictionary class only: flow commands never reach SOP_GAME)
    SM4SH_SOP_COUNT
};
// Dictionary class names (gen/sm4sh_acmd.h) are the op ids.
#define SM4SH_CLS_COSMETIC SM4SH_SOP_COSMETIC
#define SM4SH_CLS_OTHER SM4SH_SOP_OTHER
#define SM4SH_CLS_COND_MARKER SM4SH_SOP_COND_MARKER
#define SM4SH_CLS_LOOP_REST SM4SH_SOP_LOOP_REST
#define SM4SH_CLS_TEST SM4SH_SOP_TEST
#define SM4SH_CLS_MOTION SM4SH_SOP_MOTION
#define SM4SH_CLS_HITBOX SM4SH_SOP_HITBOX
#define SM4SH_CLS_HITBOX_MOD SM4SH_SOP_HITBOX_MOD
#define SM4SH_CLS_GRAB SM4SH_SOP_GRAB
#define SM4SH_CLS_HURTBOX SM4SH_SOP_HURTBOX
#define SM4SH_CLS_DAMAGE SM4SH_SOP_DAMAGE
#define SM4SH_CLS_TRANSITION SM4SH_SOP_TRANSITION
#define SM4SH_CLS_VARIABLE SM4SH_SOP_VARIABLE
#define SM4SH_CLS_KINETIC SM4SH_SOP_KINETIC
#define SM4SH_CLS_GROUND SM4SH_SOP_GROUND
#define SM4SH_CLS_FIGHTER SM4SH_SOP_FIGHTER
#define SM4SH_CLS_ARTICLE SM4SH_SOP_ARTICLE
#define SM4SH_CLS_ITEM SM4SH_SOP_ITEM
#define SM4SH_CLS_FLOW SM4SH_SOP_FLOW

typedef struct Sm4shAcmdFile {
    const u8 *d;
    u32 size, nscripts, ncommands;
    const u8 *table;     // nscripts x (hash, offset)
    bool little;         // 3DS files (not translated: Wii U only)
} Sm4shAcmdFile;

bool sm4sh_acmd_open(const u8 *d, u32 size, Sm4shAcmdFile *out);
// Byte offset of a script by hash, 0 if absent.
u32 sm4sh_acmd_find(const Sm4shAcmdFile *f, u32 hash);
u32 sm4sh_acmd_hash_at(const Sm4shAcmdFile *f, u32 i);

typedef struct Sm4shScriptDiag {
    u32 commands;
    u32 unknown;         // opcode not in the dictionary (the script is cut there)
    u32 truncated;       // ran past the file
    u32 bad_targets;     // branch offsets that don't land on a command of the script
    u32 goto_plain;      // Gotos that don't close a Set_Loop
    u32 calls, jumps, calls_unresolved;
    u32 common_calls;    // resolved into the common file
    u32 unbalanced;      // loop ends without a Set_Loop
    u32 op_count[SM4SH_SOP_COUNT];
    u32 first_unknown;
} Sm4shScriptDiag;

// Translate the script `hash` of file f (and every script it CALLs or JUMPs to: in f, else in
// `common`, fighter/common/script/animcmd/<category>.bin, which may be NULL). NULL if f has no
// such script. name is kept by pointer.
const Script *sm4sh_script_translate(const Sm4shAcmdFile *f, const Sm4shAcmdFile *common, u32 hash, const char *name,
                                     Sm4shScriptDiag *diag);
void sm4sh_script_free(const Script *s);

const char *sm4sh_acmd_name(u32 opcode);
const char *sm4sh_sop_name(u32 op);
void sm4sh_script_dump(FILE *out, const Script *s);
