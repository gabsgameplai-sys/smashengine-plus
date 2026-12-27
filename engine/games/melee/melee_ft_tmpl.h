// melee_ft_tmpl.h — approximate special moves from templates (data/fighters.toml `specials =
// "approximate"`): not trace-checked, only smoke-tested (engine/games/melee/tests/specials.c).
//
// A fighter here is a list of its special motion states as the decomp's state table has them
// (ref: melee src/melee/ft/kinds/ftXx/ftxx.c: ftXx_Init_MotionStateTable, its msid, submotion and
// move id), each played by one generic set of callbacks and a few parameters: how it moves, how it
// ends, what it becomes on the ground or in the air, what it fires. The patterns the decomp's
// fighters share (ref: ftmariospecialhi.c, ftmariospecialn.c, ...):
//   - the script's cmd_vars[0] makes a move interruptible (the *_IASA callbacks' ftCo_Wait_IASA);
//   - the script's throw_flags bit 0 fires the move's article (ftMr_SpecialN_ItemFireSpawn);
//   - a recovery rises on its animation's TransN (ft_80085154), lands only while falling and ends
//     in FallSpecial (ftCo_80096900) with its landing lag;
//   - a charge or hold loops its animation while B is held (Samus's, DK's, Pikachu's loops).
// Where an animation has no root motion the row's velocity stands in for it. What each move
// leaves out is in research/melee/divergences.toml (melee.specials.approximate).
#pragma once
#include "melee_specials.h"

enum {                     // MtState.phys: how the state moves
    MTP_NORMAL,            // ground: TransN or traction; air: TransN or gravity and drift
    MTP_RISE,              // a recovery: TransN, else (vx, vy) held for the state (gravity off)
    MTP_DASH,              // (vx, 0) along the facing, grounded or airborne (no gravity)
    MTP_HOVER,             // air: gravity and drift at a quarter (a stall), ground as NORMAL
    MTP_AIM,               // a recovery aimed by the stick at the state's start, speed vy (vx: none)
    MTP_DROP,              // (vx, vy) held for the state whatever the animation (a stomp, a dive)
};
enum {                     // MtState.end: the animation's end
    MTE_IDLE,              // Wait on the ground, Fall in the air
    MTE_HELPLESS,          // FallSpecial in the air (lag), Wait on the ground
    MTE_NEXT,              // state `next` (its ground/air counterpart as the fighter is)
    MTE_HOLD,              // loop while B is held, up to `hold` frames, then `next`
};
enum {                     // MtState.flags
    MTF_IASA = 1 << 0,     // cmd_vars[0] lets Wait's / Fall's inputs interrupt
    MTF_RELEASE = 1 << 1,  // (MTE_HOLD) letting go of B goes to `next` at once
    MTF_NOLAND = 1 << 2,   // no landing while the state lasts (stays airborne)
    MTF_LEDGE = 1 << 3,    // catches ledges while falling (recoveries)
    MTF_VEL = 1 << 4,      // (MTP_RISE) the row's velocity even where the animation has TransN
};

typedef struct MtState {
    s16 ms, sm;            // the motion state (ftXx_MS_*) and its submotion (ftXx_SM_*)
    const char *name;
    u8 move;               // FtMoveId (18 SpecialN .. 21 SpecialLw)
    u8 phys, end, flags;
    s16 alt;               // the same move in the other situation (0: none): landing / running off
    s16 next;              // MTE_NEXT / MTE_HOLD: the state after
    s16 land;              // the state a landing starts (0: the landing rules in melee_ft_tmpl.c)
    f32 vx, vy;            // MTP_RISE / MTP_DASH / MTP_AIM velocities
    f32 lag;               // landing lag of a helpless landing (0: 30)
    u16 hold;              // MTE_HOLD: frames at most; otherwise a length that ends the state early (0: its animation's)
    s16 proj;              // ItemKind fired on throw_flags bit 0 (0: none)
} MtState;

typedef struct MtProj {    // a straight (or falling) article, its hitboxes from its state 0 script
    s16 kind;              // ItemKind
    s16 article;           // ftData.x48_items index
    f32 x, y;              // spawn offset from the fighter (x along the facing)
    f32 vx, vy, grav;      // velocity (vx along the facing), gravity per frame
    f32 life;              // frames
    u8 bounce;             // bounces off floors instead of ending there
    u8 stay;               // stays at the fighter's side (Mario's cape, a bomb that doesn't move)
    u8 state;              // the item state it flies in (its hitboxes' script)
    u8 _pad;
} MtProj;

typedef struct MtFighter {
    s32 kind;
    s16 entry[8];          // SpecialN, S, Hi, Lw, AirN, AirS, AirHi, AirLw: the first state (0 none)
    const MtState *st;
    s32 nst;
    const MtProj *proj;
    s32 nproj;
    const MeleeSpecials *base;   // the fighter's own row this extends (jumps, transformations), or NULL
} MtFighter;

// The fighter's template row (NULL: none), built on first use from its MtFighter.
const MeleeSpecials *melee_tmpl_specials(s32 kind);
// The fighters with template rows (melee_ft_tmpl_rows.c), terminated by a NULL.
extern const MtFighter *const kMtFighters[];
