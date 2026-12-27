// brawl_ai.h — the pieces of Brawl's CPU that Nana's controller uses (brawl_ai_nana.c: aiInput::child_update; brawl_ai_act.c: aiAct, the
// script interpreter, and aiParam's act selection). Internal to those two files.
#pragma once
#include "brawl_game.h"
#include "sm_world.h"

// aiStat+0x50 flags read here
// (4: on the floor, read as not in the air; 0x8000: not in play, a KO'd fighter waiting to come back)
enum { AIF_AIR = 1, AIF_NOFLOOR = 2, AIF_GROUND = 4, AIF_OUT = 0x8000, AIF_WALL_L = 0x8000000, AIF_WALL_R = 0x10000000 };
// the floor block's flags (aiMgr's block +0x40): a floor (2), the ledges at its left / right end (0x40 / 0x80)
enum { AIB_FLOOR = 2, AIB_CLIFF_L = 0x40, AIB_CLIFF_R = 0x80 };

// The AI's picture of one fighter (aiStat, rebuilt from the sim each AI frame: aiStat::update 0x809129A8)
typedef struct AiS {
    f32 x, y, z, s, lr, vx, vy;  // +0x5c place, +0x68 scale, +0xa0 facing, +0x80 its move since the last frame
    u32 fl;         // +0x50: AIF_*
    u32 f58;        // +0x58: the character's special flags (bit 0)
    u8 kind;        // +0x1ba: the status's AI kind (tbl_80b8a2fc)
    u8 rel;         // +0xc0: 0 on the floor of its block, 1 over one in the air, 2 off every floor (the nearest block)
    s32 floor;      // +0xbc: the floor block (its first line; -1 none) and its ends (+0x18 .. +0x24) and flags (+0x40)
    f32 fl_l, fl_r, fl_ly, fl_ry;
    u32 bfl;
    s32 st;         // +0xb4: the status
    s32 ckind;      // +0xac: the ftKind
    s32 jumps;      // +0xa8: the jumps left
    f32 dmg, h;     // +0xc4 the damage, +0xa4 the height (the ground module's up and down points)
    u32 tr;         // +0x54: the transition flags (bit g: the status's interrupt group g is on)
    Entity *e;
} AiS;

void brawl_ai_fill(World *w, Entity *e, AiS *a);
bool brawl_ai_over_ground(const AiS *a);   // aiStat::chk_over_ground (0x80915F7C)

// The act mode (124): an act picked by aiParam::select_action(0) and run by aiAct::update. *ax / *ay the stick (-1..1), *buttons the pad's.
// False when the AI data is not loaded.
bool brawl_ai_act_mode(World *w, Entity *b, const AiS *S, const AiS *T, f32 *ax, f32 *ay, u32 *buttons);
// aiAct::act_change(0): no act (the mode's change resets it)
void brawl_ai_act_reset(BrawlAiAct *a);
// Nana's whole CPU (aiInput::update with her aiInput+0x3c bit 3 set: Popo held or KO'd; the child-off rule is brawl_ai_nana.c's): the mode change to 1 / 2,
// md_attack, target_check, select_action(1) and the acts and commands they pick, run by the same interpreter. *ax / *ay the stick, *buttons the pad's.
// False when the AI data is not loaded.
bool brawl_ai_cpu(World *w, Entity *b, const AiS *S, f32 *ax, f32 *ay, u32 *buttons);
// aiInput::change_md for the whole CPU's modes (1 attack, 2 defend; 0 none; 121 back to the child's copy)
void brawl_ai_cpu_change_md(World *w, Entity *b, const AiS *S, u8 md);
