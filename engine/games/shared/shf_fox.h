// shf_fox.h — Fox's blaster (neutral special) and reflector (down special), shared by Smash 4 and
// Ultimate (shf.h). The logic is Smash 4's MSC (fox.mscsb scripts 2328..2361, 1.1.7), which Ultimate's
// lua2cpp_fox.nro (13.0.2) repeats call for call; research/crossgame.md §16 has the side-by-side.
// Each game fills a ShfFoxDef from its own data (sm4sh_shf.c, ult_shf.c) and calls the status functions
// from its own status dispatch.
#pragma once
#include "shf.h"

// The statuses, by role (index of ShfFoxDef.status).
enum { SHF_FOX_N, SHF_FOX_LW, SHF_FOX_LW_LOOP, SHF_FOX_LW_HIT, SHF_FOX_LW_END, SHF_FOX_NSTATUS };
// The motions, by role (index of ShfFoxDef.motion).
enum {
    SHF_FOX_M_N_START, SHF_FOX_M_N_LOOP, SHF_FOX_M_N_END,   // (in step order: FIGHTER_FOX_BLASTER_STEP_*)
    SHF_FOX_M_LW_START, SHF_FOX_M_LW_LOOP, SHF_FOX_M_LW_HIT, SHF_FOX_M_LW_END,
    SHF_FOX_NMOTION
};
// FIGHTER_FOX_BLASTER_STEP_* (both games)
enum { SHF_FOX_STEP_START, SHF_FOX_STEP_SHOT, SHF_FOX_STEP_END };

typedef struct ShfFoxDef {
    s32 status[SHF_FOX_NSTATUS];
    s32 st_wait, st_fall, st_escape, st_escape_f, st_escape_b;
    // motion kinds: [role][0 ground, 1 air][0 facing right, 1 facing left] (a game without left-facing motions
    // repeats the right one; the blaster's are the same both ways)
    u64 motion[SHF_FOX_NMOTION][2][2];
    s32 kinetic_ground_stop, kinetic_air_stop;
    // the blaster's status work (FIGHTER_FOX_BLASTER_STATUS_WORK_ID_*) and term
    u32 bl_continue, bl_loop_accept, bl_loop, bl_step, bl_step_prev;
    u32 term_fall;                 // FIGHTER_STATUS_TRANSITION_TERM_ID_FALL
    s32 article_blaster;           // the gun article the end removes (FIGHTER_FOX_GENERATE_ARTICLE_BLASTER)
    // the reflector's (FIGHTER_FOX_REFLECTOR_STATUS_WORK_ID_*, its terms)
    u32 rf_continue, rf_hit_to_restart, rf_set_attack, rf_stop_y_frame;
    u32 rf_landing;                // instance flag: the last reflector ended in the air (0: the game has no such rule)
    u32 term_rf_wait, term_rf_fall;
    bool rf_end_cancel;            // the reflector's end checks its cancel window (the transition groups)
    u8 _pad[3];
    // parameters (the reflector's: param_special_lw; the turn: common; the fighter's own fall acceleration)
    ShfParam air_start_x_mul, air_stop_y_frame, air_accel_y, init_keep_frame, attack_frame;
    ShfParam turn_stick_x, fighter_air_accel_y;
} ShfFoxDef;

// The role of a status (SHF_FOX_*), -1 when it isn't one of these.
s32 shf_fox_role(const ShfFoxDef *d, s32 status);

// The status functions (c->def is the game's ShfFoxDef). pre: its settings; init (the reflector's): set-up
// before the main; exec: each frame before the motion advances; main: the first frame's set-up, which hands
// over to the loop (ShfOps.main_shift); loop: each frame after the move; substatus (the blaster's): the
// per-frame input check; end: leaving it.
void shf_fox_pre(ShfCtx *c, s32 role);
void shf_fox_init(ShfCtx *c, s32 role);
void shf_fox_exec(ShfCtx *c, s32 role);
void shf_fox_main(ShfCtx *c, s32 role);
void shf_fox_loop(ShfCtx *c, s32 role);
void shf_fox_substatus(ShfCtx *c, s32 role);
void shf_fox_end(ShfCtx *c, s32 role);

// The status functions as a ShfFighter (what the games' drivers call).
extern const ShfFighter kShfFox;
