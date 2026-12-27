// ult_motion.h — a fighter's motion list (fighter/<name>/motion/body/c00/motion_list.bin).
//
// Format (claim ult.fmt.motion-list; tier 3: ultimate-research/motion_lib src/disasm.rs):
// little-endian. u64 hash40("motion"), u64 hash40 of the motion folder
// ("fighter/fox/motion/body/c00"), u64 count, then per motion:
//   u64 motion kind (hash40 of the motion's name, e.g. "wait", "jump_f_mini"), u64 game script (hash40,
//   "game_wait1"), u16 flags, u8 blend frames, u8 animation count (<= 3), u32 size,
//   count x u64 animation file name (hash40, "a00wait1.nuanmb"), count x u8, pad to 4,
//   size/8 x u64 other script names (effect_/sound_/expression_...), and if size % 8 == 4 an
//   "extra" block {u8 xlu_start, u8 xlu_end, u8 cancel_frame, u8 no_stop_intp}.
// Flags (motion_lib names, claim ult.motion.flags): 0x1 turn, 0x2 loop, 0x4 move, 0x8 fix_trans,
// 0x10 fix_rot, 0x20 fix_scale, higher bits unnamed. `loop` loops the clip; `turn`, and 0x400 in its
// place on the turn / turn_run / escape_f of fighters that don't mirror, place the motion at the
// facing it turns from (claim ult.anim.turn-motion).
// The motion kind hash is what the game's MotionModule takes (Hash40::new("wait")); its
// script names come from the file, so no motion-name -> script-name rule is assumed.
#pragma once
#include "ult_hash.h"

#define ULT_MAX_ANIMS 3
#define ULT_MAX_SCRIPTS 8

enum {
    ULT_MF_TURN = 1 << 0, ULT_MF_LOOP = 1 << 1, ULT_MF_MOVE = 1 << 2,
    ULT_MF_FIX_TRANS = 1 << 3, ULT_MF_FIX_ROT = 1 << 4, ULT_MF_FIX_SCALE = 1 << 5,
    ULT_MF_TURN_ROT = 1 << 10,   // unnamed (our name)
};

typedef struct UltMotion {
    u64 kind;                        // hash40 of the motion name
    u64 game_script;
    u16 flags;                       // ULT_MF_*
    u8 blend_frames, nanims;
    u64 anim[ULT_MAX_ANIMS];         // animation file names (hash40)
    u8 anim_unk[ULT_MAX_ANIMS];
    u8 nscripts;
    u64 script[ULT_MAX_SCRIPTS];     // effect/sound/expression script names
    bool have_extra;
    u8 xlu_start, xlu_end, cancel_frame;
    bool no_stop_intp;
} UltMotion;

typedef struct UltMotionList {
    u64 folder;                      // hash40 of the motion folder path
    u32 n;
    UltMotion *m;
} UltMotionList;

bool ult_motion_list_parse(const u8 *d, u32 size, UltMotionList *out, char *err, size_t errlen);
void ult_motion_list_free(UltMotionList *ml);
