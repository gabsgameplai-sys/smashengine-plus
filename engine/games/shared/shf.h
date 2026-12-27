// shf.h — fighter behaviour shared by the games of one lineage (Smash 4 and Ultimate so far), written
// once and run by each game through its own module (research/crossgame.md §16, docs/PORTING.md §6).
//
// Smash 4's status code (MSC bytecode) and Ultimate's (lua compiled into lua2cpp_<fighter>.nro) are the
// same programs over the same module API: StatusModule, WorkModule, MotionModule, KineticModule,
// GroundModule, ControlModule, PostureModule. What differs between the games is data (status and motion
// kinds, work-variable ids, parameter values and where they sit in the game's files) and a few genuinely
// different rules. So a special is written here once, as the status functions both games have (pre,
// init, exec, main, its loop, end), against ShfOps: the module calls, which each game implements on its
// own state (Smash 4: its MSC natives and common library, sm4sh_shf.c; Ultimate: its module code,
// ult_shf.c). The per-game data is a definition table the game module fills (e.g. ShfFoxDef), read
// from the game's own files where the game keeps it there. A rule only one game has is data too (a work
// id of 0: the game has no such variable) or an op the other game makes a no-op, never a branch on the game.
//
// Nothing here touches World or Entity: every read and write goes through the ops, so the code holds no
// state of its own (sim state stays in each game's entity extension) and needs nothing for rollback.
// Sim math: f32, -ffp-contract=off, no libm (DESIGN §2).
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct Entity Entity;
typedef struct ShfCtx ShfCtx;

// A parameter: where the game keeps it. Each game's ops read their own half (Smash 4: `id`, the MSC's
// work-id form of a parameter, e.g. 0x08000004 the running special's float column 4; Ultimate: `group`
// and `name` in the fighter's vl.prc, or group "common" for common.prc and "fighter" for fighter_param).
typedef struct ShfParam {
    u32 id;
    const char *group, *name;
} ShfParam;

// Logical names for the module-level things the shared code asks for; each game's ops map them.
enum { SHF_SIT_GROUND = 0, SHF_SIT_AIR = 2 };   // (the games' SITUATION_KIND numbers; ledge is 1)
enum {   // MotionModule changes
    SHF_MOTION_NEW,              // change_motion(kind, 0, 1)
    SHF_MOTION_INHERIT,          // change_motion_inherit_frame(kind): this frame, rate 1
    SHF_MOTION_INHERIT_KEEP_RATE,// change_motion_inherit_frame_keep_rate(kind)
    SHF_MOTION_TURN,             // the reflector's turn: inherit the frame, rate 1, blend 4 (a facing change follows)
};
enum { SHF_KE_STOP, SHF_KE_GRAVITY, SHF_KE_CONTROL, SHF_KE_MOTION };   // kinetic energies
enum {   // GroundModule::correct kinds
    SHF_CORRECT_GROUND, SHF_CORRECT_CLIFF_STOP, SHF_CORRECT_CLIFF_STOP_ATTACK, SHF_CORRECT_AIR,
};
enum {   // ControlModule reads
    SHF_PAD_SPECIAL_TRIGGER,     // FIGHTER_PAD_FLAG_SPECIAL_TRIGGER (a new special press this frame)
    SHF_PAD_SPECIAL_OFF,         // check_button_off(CONTROL_PAD_BUTTON_SPECIAL)
    SHF_PAD_STICK_ESCAPE,        // FIGHTER_PAD_CMD_CAT2_FLAG_STICK_ESCAPE (Smash 4: cat 1 0x10000)
    SHF_PAD_STICK_ESCAPE_F,      // ..._F (0x4000)
    SHF_PAD_STICK_ESCAPE_B,      // ..._B (0x8000)
};

typedef struct ShfOps {
    // StatusModule
    s32 (*situation)(ShfCtx *c);              // SHF_SIT_*
    s32 (*prev_situation)(ShfCtx *c);         // the situation the status's last frame had
    bool (*is_changing)(ShfCtx *c);           // the status's first main (or a change already asked for)
    bool (*is_stop)(ShfCtx *c);               // StopModule::is_stop (hitlag)
    f32 (*status_frame)(ShfCtx *c);
    void (*change_status)(ShfCtx *c, s32 status, bool clear_buffer);
    void (*init_settings)(ShfCtx *c, s32 status);   // a status's pre: the game's own settings (its keep masks, kinetic type)
    // WorkModule: the game's own work ids (0: the game has no such variable; reads give 0/false, writes nothing)
    bool (*flag)(ShfCtx *c, u32 id);
    void (*flag_set)(ShfCtx *c, u32 id, bool on);
    s32 (*int_get)(ShfCtx *c, u32 id);
    void (*int_set)(ShfCtx *c, u32 id, s32 v);
    bool (*term)(ShfCtx *c, u32 id);          // transition terms
    void (*term_set)(ShfCtx *c, u32 id, bool on);
    f32 (*param)(ShfCtx *c, const ShfParam *p);
    // MotionModule
    bool (*motion_end)(ShfCtx *c);
    f32 (*motion_frame)(ShfCtx *c);
    void (*change_motion)(ShfCtx *c, u64 kind, s32 mode);
    // KineticModule
    void (*change_kinetic)(ShfCtx *c, s32 type);
    f32 (*sum_speed_x)(ShfCtx *c);
    void (*energy_enable)(ShfCtx *c, s32 energy, bool on);
    void (*energy_clear_unable)(ShfCtx *c, s32 energy);   // KineticUtility::clear_unable_energy
    void (*energy_speed)(ShfCtx *c, s32 energy, f32 x, f32 y);   // (gravity: y only)
    void (*energy_accel)(ShfCtx *c, s32 energy, f32 x, f32 y);
    // GroundModule
    void (*correct)(ShfCtx *c, s32 kind);
    // ControlModule
    bool (*pad)(ShfCtx *c, s32 what);         // SHF_PAD_*
    f32 (*stick_x)(ShfCtx *c);
    void (*clear_command)(ShfCtx *c);
    void (*reset_flick)(ShfCtx *c);
    // PostureModule
    f32 (*lr)(ShfCtx *c);
    void (*set_lr)(ShfCtx *c, f32 lr);        // (and the model's rotation with it)
    // The game's common library: routines every fighter's statuses call
    bool (*cancel_groups)(ShfCtx *c);         // past the motion's cancel frame: the ground / air transition groups (true: changed)
    bool (*jump_check)(ShfCtx *c);            // a grounded jump-squat cancel the status allows (true: changed)
    void (*jump_cancel_on)(ShfCtx *c);        // the status allows that cancel (Ultimate: its CONT_JUMP_SQUAT terms)
    void (*special_n_pre)(ShfCtx *c);         // the neutral specials' common pre (the air B-reverse)
    void (*main_shift)(ShfCtx *c, s32 role);  // a main hands over to its loop (Smash 4: script_78 and the loop's script)
    void (*set_substatus)(ShfCtx *c, s32 role);   // a status registers its per-frame substatus
    // ArticleModule, AttackModule, ReflectorModule, the fighter's own
    void (*article_remove)(ShfCtx *c, s32 article);   // if it exists
    void (*attack_clear)(ShfCtx *c);
    void (*reflector_on)(ShfCtx *c);          // the fighter's reflector (its shape and multipliers are the game's data)
    void (*reflector_attack)(ShfCtx *c);      // the reflector's attack event (Smash 4: the SpecialLwAttack script)
} ShfOps;

struct ShfCtx {
    const ShfOps *op;
    World *w;
    Entity *e;
    void *game;                  // the game's own context for its ops (Smash 4: the MSC call's Sm4shMscCtx)
    const void *def;             // the special's per-game definition (ShfFoxDef, ...)
};

// A fighter's shared specials: its status functions (each game calls them from its own status dispatch, with
// c->def the game's definition for this fighter). pre: the status's settings; init: set-up before the main;
// exec: each frame before the motion advances; main: the first frame's set-up, which hands over to the loop
// (ShfOps.main_shift); loop: each frame after the move; substatus: a per-frame check a main registered; end:
// leaving the status. `role` is the fighter's own index of the status (role(def, status), -1: not one of its).
typedef struct ShfFighter {
    const char *name;
    s32 (*role)(const void *def, s32 status);
    void (*pre)(ShfCtx *c, s32 role);
    void (*init)(ShfCtx *c, s32 role);
    void (*exec)(ShfCtx *c, s32 role);
    void (*main)(ShfCtx *c, s32 role);
    void (*loop)(ShfCtx *c, s32 role);
    void (*substatus)(ShfCtx *c, s32 role);
    void (*end)(ShfCtx *c, s32 role);
} ShfFighter;
