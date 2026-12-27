// sm4sh_shf.c — Smash 4's half of the shared fighter code (engine/games/shared/shf.h; research/crossgame.md
// §16): its ops are the MSC's own natives (sm4sh_msc_sys) and common-library scripts, called with the
// arguments the fighter's bytecode passes them, and its definitions are each fighter's data as the bytecode
// names it (status kinds, motion kinds, work ids, the vl columns of its parameters).
//
// How it runs (sm4sh_msc.h "the shared code"): the MSC runtime stays — the common library's status shift,
// control and system callbacks call a status's table lines and keep the globals they read — and a call of
// one of the fighter's scripts listed here runs the shared function instead. So the frame, the status
// changes and every native are exactly the bytecode's; only the fighter's own scripts are replaced. A file
// whose scripts aren't the ones listed keeps its bytecode, and SM4SH_MSC_BYTECODE=1 keeps every
// file on it (the oracle).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shf_fox.h"
#include "sm_assets.h"
#include "sm4sh_fighters.h"
#include "sm4sh_msc.h"
#include "sm_devenv.h"

static f32 asf(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// The MSC globals the fighter scripts read (the common library keeps them: claim sm4sh.msc.globals).
enum {
    G_STATUS = 4,       // the status now
    G_FRAME = 9,        // the status frame (f32; creeps in a stop)
    G_SUBSTATUS = 16,   // the status's substatus (a script the control callback runs)
    G_SIT = 18,         // the situation (0 ground, 1 ledge, 2 air), and last frame's (19)
    G_SIT_PREV = 19,
    G_MOTION_FRAME = 20,// the motion's frame (f32), latched by the control callback and the motion changes
    G_CMD0 = 24,        // the command flags, category 0 and 1 (ControlModule's, latched by the control callback)
    G_CMD1 = 31,
    G_TRIG = 38,        // the trigger buffer (1 attack, 4 special, 0x10 jump, ...)
    G_STICK_X = 48,     // the stick's x
};
// The common library's scripts the fighters call (the same index in every fighter file: SM4SH_MSC_COMMON).
enum { S_CHANGE_STATUS = 16, S_MOTION = 22, S_MOTION_INHERIT = 23, S_MOTION_KEEP_RATE = 24, S_GROUND = 39,
       S_AIR = 49, S_SPECIAL_N_PRE = 71, S_MAIN_SHIFT = 78 };

#define SM4SH_SHF_ROLES 8          // a fighter's shared statuses (roles)

// What a listed script is: a status function of the shared code, for one status role (or, -1, the status
// running now: the reflector's init and exec lines serve all four of its statuses).
enum { K_PRE, K_INIT, K_EXEC, K_MAIN, K_LOOP, K_SUB, K_END };
typedef struct Sm4shShfScript {
    u16 script;                     // index in the file's script table
    u8 kind;                        // K_*
    s8 role;
} Sm4shShfScript;

// A fighter's status line the shared code takes over: (status, line, script) as the file's tables give them.
typedef struct Sm4shShfLine {
    u16 status, script;
    u8 line;
} Sm4shShfLine;

typedef struct Sm4shShfFighter {
    const char *name;
    const ShfFighter *code;         // the shared code (shf.h)
    const void *def;                // and its definition for Smash 4 (ShfFoxDef, ...)
    const Sm4shShfScript *scripts;
    u32 nscripts;
    const Sm4shShfLine *lines;      // the attach check: these table lines ...
    u32 nlines;
    u16 first, last;                // ... and the bytecode of scripts first..last hashes to `hash`
    u64 hash;
    // the per-status pre settings (StatusModule::init_settings and set_fighter_status_data, as the scripts pass
    // them) and the scripts its mains hand over to (main_shift), by role
    u32 init_settings[SM4SH_SHF_ROLES][10];
    u32 status_data[SM4SH_SHF_ROLES][10];
    u16 loop_script[SM4SH_SHF_ROLES];
    u16 sub_script[SM4SH_SHF_ROLES];   // the substatus a main registers (0 none)
    s32 attack_clear_sel, reflector_attack_sel;
} Sm4shShfFighter;

// --- Fox -------------------------------------------------------------------------------------------------------

static const ShfFoxDef kFoxDef = {
    .status = { 0x152, 0x155, 0x15A, 0x15B, 0x15C },
    .st_wait = 0x0, .st_fall = 0xE, .st_escape = 0x1F, .st_escape_f = 0x20, .st_escape_b = 0x21,
    .motion = {
        [SHF_FOX_M_N_START] = { { 0x213, 0x213 }, { 0x21F, 0x21F } },
        [SHF_FOX_M_N_LOOP] = { { 0x217, 0x217 }, { 0x223, 0x223 } },
        [SHF_FOX_M_N_END] = { { 0x21B, 0x21B }, { 0x227, 0x227 } },
        [SHF_FOX_M_LW_START] = { { 0x25F, 0x263 }, { 0x27F, 0x283 } },
        [SHF_FOX_M_LW_LOOP] = { { 0x267, 0x26B }, { 0x287, 0x28B } },
        [SHF_FOX_M_LW_HIT] = { { 0x26F, 0x273 }, { 0x28F, 0x293 } },
        [SHF_FOX_M_LW_END] = { { 0x277, 0x27B }, { 0x297, 0x29B } },
    },
    .kinetic_ground_stop = 6, .kinetic_air_stop = 0xA,
    .bl_continue = 0x2100000D, .bl_loop_accept = 0x2100000E, .bl_loop = 0x2100000F,
    .bl_step = 0x11000002, .bl_step_prev = 0x11000003,
    .term_fall = 0x1E000002,
    .article_blaster = 0,
    .rf_continue = 0x2100000D, .rf_hit_to_restart = 0x2100000F, .rf_set_attack = 0x21000010,
    .rf_stop_y_frame = 0x11000004,
    .rf_landing = 0,          // (no such rule in Smash 4)
    .term_rf_wait = 0x1E00009A, .term_rf_fall = 0x1E00009B,
    .rf_end_cancel = false,   // (SpecialLwEnd's loop has no cancel check)
    // the running special's vl row (group 12 + 3 for the down special): float columns 1, 2, 4; int columns 0, 5;
    // fighter_param_common float 6 (turn_stick_x, -0.25)
    .air_start_x_mul = { 0x08000001, NULL, NULL },
    .air_stop_y_frame = { 0x18000000, NULL, NULL },
    .air_accel_y = { 0x08000002, NULL, NULL },
    .init_keep_frame = { 0x08000004, NULL, NULL },
    .attack_frame = { 0x18000005, NULL, NULL },
    .turn_stick_x = { 0x02000006, NULL, NULL },
    .fighter_air_accel_y = { 0, NULL, NULL },
};

// fox.mscsb (1.1.7): its SpecialN (0x152) and SpecialLw (0x155, 0x15A Loop, 0x15B Hit, 0x15C End) scripts.
// (The helpers they call, 2330..2331, 2334..2338, 2342, 2347, 2352, 2357, are reached only through these.)
static const Sm4shShfScript kFoxScripts[] = {
    { 2328, K_PRE, SHF_FOX_N }, { 2329, K_MAIN, SHF_FOX_N }, { 2332, K_SUB, SHF_FOX_N }, { 2333, K_LOOP, SHF_FOX_N },
    { 2339, K_END, SHF_FOX_N },
    { 2340, K_PRE, SHF_FOX_LW }, { 2341, K_MAIN, SHF_FOX_LW }, { 2343, K_LOOP, SHF_FOX_LW }, { 2344, K_END, SHF_FOX_LW },
    { 2345, K_PRE, SHF_FOX_LW_LOOP }, { 2346, K_MAIN, SHF_FOX_LW_LOOP }, { 2348, K_LOOP, SHF_FOX_LW_LOOP },
    { 2349, K_END, SHF_FOX_LW_LOOP },
    { 2350, K_PRE, SHF_FOX_LW_HIT }, { 2351, K_MAIN, SHF_FOX_LW_HIT }, { 2353, K_LOOP, SHF_FOX_LW_HIT },
    { 2354, K_END, SHF_FOX_LW_HIT },
    { 2355, K_PRE, SHF_FOX_LW_END }, { 2356, K_MAIN, SHF_FOX_LW_END }, { 2358, K_LOOP, SHF_FOX_LW_END },
    { 2359, K_END, SHF_FOX_LW_END },
    { 2360, K_INIT, -1 }, { 2361, K_EXEC, -1 },
};

static const Sm4shShfLine kFoxLines[] = {
    { 0x152, 2328, 0 }, { 0x152, 2329, 1 }, { 0x152, 2339, 2 },
    { 0x155, 2340, 0 }, { 0x155, 2341, 1 }, { 0x155, 2344, 2 }, { 0x155, 2360, 3 }, { 0x155, 2361, 4 },
    { 0x15A, 2345, 0 }, { 0x15A, 2346, 1 }, { 0x15A, 2349, 2 }, { 0x15A, 2360, 3 }, { 0x15A, 2361, 4 },
    { 0x15B, 2350, 0 }, { 0x15B, 2351, 1 }, { 0x15B, 2354, 2 }, { 0x15B, 2360, 3 }, { 0x15B, 2361, 4 },
    { 0x15C, 2355, 0 }, { 0x15C, 2356, 1 }, { 0x15C, 2359, 2 }, { 0x15C, 2360, 3 }, { 0x15C, 2361, 4 },
};

static const Sm4shShfFighter kFighters[] = {
    { "fox", &kShfFox, &kFoxDef, kFoxScripts, SM_ARRAY_COUNT(kFoxScripts), kFoxLines, SM_ARRAY_COUNT(kFoxLines), 2328, 2361,
      0xE878B88528DE5D85ull,
      // sys 0x18 selector 5, init_settings(situation (none), kinetic type (UNIQ), ground correct (KEEP), cliff check,
      // jostle, keep flags, ints, floats, ?): the reflector's follow-ups keep HIT_TO_RESTART, SET_ATTACK, STOP_Y_FRAME
      .init_settings = {
          { 5, 0xFFFFFFFFu, 0x32, 7, 0, 1, 0, 0, 0, 0 },
          { 5, 0xFFFFFFFFu, 0x32, 7, 0, 1, 0, 0, 0, 0 },
          { 5, 0xFFFFFFFFu, 0x32, 7, 0, 1, 0x18000, 0x10, 0, 0 },
          { 5, 0xFFFFFFFFu, 0x32, 7, 0, 1, 0x18000, 0x10, 0, 0 },
          { 5, 0xFFFFFFFFu, 0x32, 7, 0, 1, 0x18000, 0x10, 0, 0 },
      },
      .status_data = {
          { 0x2713, 0, 1, 0, 0, 0, 0x11192, 0x1000, 0x80, 0x1000 },
          { 0x2713, 0, 1, 0, 0, 0, 0x1432, 0, 0x400, 0x1000 },
          { 0x2713, 0, 1, 0, 0, 0, 0x431, 0, 0x400, 0x1000 },
          { 0x2713, 0, 1, 0, 0, 0, 0x431, 0, 0x400, 0 },
          { 0x2713, 0, 1, 0, 0, 0, 0x431, 0, 0x400, 0 },
      },
      .loop_script = { 2333, 2343, 2348, 2353, 2358 },
      .sub_script = { 2332, 0, 0, 0, 0 },
      .attack_clear_sel = 0x2719, .reflector_attack_sel = 0x3EA },
};

// --- the ops: natives and common scripts ------------------------------------------------------------------------

static Sm4shMscCtx *mc(ShfCtx *c) { return (Sm4shMscCtx *)c->game; }

// A native, as the bytecode calls it (the args' first is the selector); in --msc-trace's format too (pc 0: a
// call from the shared code).
static u32 sys(ShfCtx *c, u32 id, u32 n, ...)
{
    u32 a[16];
    va_list ap;
    va_start(ap, n);
    for (u32 k = 0; k < n && k < 16; k++) a[k] = va_arg(ap, u32);
    va_end(ap);
    Sm4shMscCtx *m = mc(c);
    u32 r = sm4sh_msc_sys(m, id, a, n);
    if (g_sm4sh_msc_trace && m->w) {
        fprintf(g_sm4sh_msc_trace, "%u %d %s 0 %x:", m->w->tick, entity_index(m->w, m->e), m->f->name, id);
        for (u32 k = 0; k < n; k++) fprintf(g_sm4sh_msc_trace, " %x", a[k]);
        fprintf(g_sm4sh_msc_trace, " -> %x\n", r);
    }
    return r;
}

static u32 glob(ShfCtx *c, u32 g) { return mc(c)->s->glob[g]; }
static u32 script_off(ShfCtx *c, u32 idx) { return idx < mc(c)->f->nscripts ? mc(c)->f->script[idx] : 0; }
static u32 call(ShfCtx *c, u32 idx, const u32 *args, u32 n) { return sm4sh_msc_call(mc(c), script_off(c, idx), args, n); }
static const Sm4shShfFighter *fighter(ShfCtx *c) { return mc(c)->f->shf; }

static s32 op_situation(ShfCtx *c) { return (s32)glob(c, G_SIT); }
static s32 op_prev_situation(ShfCtx *c) { return (s32)glob(c, G_SIT_PREV); }
static bool op_is_changing(ShfCtx *c) { return sys(c, 0x18, 1, 6) != 0; }
static bool op_is_stop(ShfCtx *c) { return sys(c, 0x30, 1, 1) != 0; }
static f32 op_status_frame(ShfCtx *c) { return asf(glob(c, G_FRAME)); }

static void op_change_status(ShfCtx *c, s32 status, bool clear)
{
    u32 a[2] = { (u32)status, clear ? 1u : 0u };
    call(c, S_CHANGE_STATUS, a, 2);
}

static void op_init_settings(ShfCtx *c, s32 status)
{
    const Sm4shShfFighter *F = fighter(c);
    s32 role = F->code->role(c->def, status);
    if (role < 0) return;
    const u32 *a = F->init_settings[role], *b = F->status_data[role];
    sys(c, 0x18, 10, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]);
    sys(c, 0x18, 10, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9]);
}

static bool op_flag(ShfCtx *c, u32 id) { return id && sys(c, 0x16, 2, 0x10u, id) != 0; }
static void op_flag_set(ShfCtx *c, u32 id, bool on) { if (id) sys(c, 0x16, 2, on ? 0x2710u : 0x2711u, id); }
static s32 op_int_get(ShfCtx *c, u32 id) { return id ? (s32)sys(c, 0x16, 2, 6u, id) : 0; }
static void op_int_set(ShfCtx *c, u32 id, s32 v) { if (id) sys(c, 0x16, 3, 7u, (u32)v, id); }
static bool op_term(ShfCtx *c, u32 id) { return id && sys(c, 0x16, 2, 0x15u, id) != 0; }
static void op_term_set(ShfCtx *c, u32 id, bool on) { if (id) sys(c, 0x16, 2, on ? 0x16u : 0x17u, id); }

// A parameter by its work-id form: 0x10..0x1F int kinds through WorkModule's int read, the rest float.
static f32 op_param(ShfCtx *c, const ShfParam *p)
{
    if (!p->id) return 0.0F;
    u32 kind = p->id >> 24;
    if (kind >= 0x10 && kind <= 0x1F) return (f32)(s32)sys(c, 0x16, 2, 6u, p->id);
    return asf(sys(c, 0x17, 2, 0u, p->id));
}

static bool op_motion_end(ShfCtx *c) { return sys(c, 0x12, 1, 0x2712u) != 0; }
// (the motion frame the control callback latched this frame, G20: what the loops read; the turn's motion change
// reads MotionModule's own, op_change_motion)
static f32 op_motion_frame(ShfCtx *c) { return asf(glob(c, G_MOTION_FRAME)); }

static void op_change_motion(ShfCtx *c, u64 kind, s32 mode)
{
    u32 k = (u32)kind;
    switch (mode) {
    case SHF_MOTION_NEW: {
        u32 a[3] = { k, 0u, asu(1.0F) };
        call(c, S_MOTION, a, 3);
        break;
    }
    case SHF_MOTION_INHERIT: call(c, S_MOTION_INHERIT, &k, 1); break;
    case SHF_MOTION_INHERIT_KEEP_RATE: call(c, S_MOTION_KEEP_RATE, &k, 1); break;
    case SHF_MOTION_TURN: {
        // (the custom variant's motion offset, instance int 0x4B, as the script adds it)
        u32 v = sys(c, 0x16, 2, 6u, 0x1000004Bu);
        u32 f = sys(c, 0x13, 1, 1u);
        sys(c, 0x12, 5, 3u, k + v, f, asu(1.0F), asu(4.0F));
        break;
    }
    }
}

static void op_change_kinetic(ShfCtx *c, s32 type) { sys(c, 0x10, 2, 0u, (u32)type); }
static f32 op_sum_speed_x(ShfCtx *c) { return asf(sys(c, 0x11, 2, 0u, 1u)); }

static u32 energy_id(s32 en)
{
    switch (en) {
    case SHF_KE_STOP: return S4_KE_STOP;
    case SHF_KE_GRAVITY: return S4_KE_GRAVITY;
    case SHF_KE_CONTROL: return S4_KE_CONTROL;
    default: return S4_KE_MOTION;
    }
}

static void op_energy_enable(ShfCtx *c, s32 en, bool on) { sys(c, 0x10, 2, on ? 0xBu : 0xCu, energy_id(en)); }
// sys 0x35 selector 1: KineticUtility::clear_unable_energy (the reflector's init calls it with CONTROL and MOTION;
// bound as nothing, as the bytecode's call: the main's kinetic type sets those energies right after)
static void op_energy_clear_unable(ShfCtx *c, s32 en) { sys(c, 0x35, 2, 1u, energy_id(en)); }

// set_speed / set_accel: gravity takes its one value (y), the others x and y
static void energy_set(ShfCtx *c, u32 sel, s32 en, f32 x, f32 y)
{
    if (en == SHF_KE_GRAVITY) sys(c, 0x10, 3, sel, energy_id(en), asu(y));
    else sys(c, 0x10, 4, sel, energy_id(en), asu(x), asu(y));
}
static void op_energy_speed(ShfCtx *c, s32 en, f32 x, f32 y) { energy_set(c, 0x11, en, x, y); }
static void op_energy_accel(ShfCtx *c, s32 en, f32 x, f32 y) { energy_set(c, 0xF, en, x, y); }

static void op_correct(ShfCtx *c, s32 kind)
{
    // GROUND_CORRECT_KIND_*: 1 GROUND, 2 GROUND_CLIFF_STOP, 9 GROUND_CLIFF_STOP_ATTACK, 5 AIR
    static const u32 kKind[] = { 1, 2, 9, 5 };
    sys(c, 0x1A, 2, 0x2710u, kKind[kind & 3]);
}

static bool op_pad(ShfCtx *c, s32 what)
{
    switch (what) {
    case SHF_PAD_SPECIAL_TRIGGER: return (glob(c, G_TRIG) & 0x4) != 0;
    case SHF_PAD_SPECIAL_OFF: return sys(c, 0x0E, 2, 0x2713u, 1u) != 0;
    case SHF_PAD_STICK_ESCAPE: return (glob(c, G_CMD1) & 0x10000) != 0;
    case SHF_PAD_STICK_ESCAPE_F: return (glob(c, G_CMD1) & 0x4000) != 0;
    case SHF_PAD_STICK_ESCAPE_B: return (glob(c, G_CMD1) & 0x8000) != 0;
    default: return false;
    }
}

static f32 op_stick_x(ShfCtx *c) { return asf(glob(c, G_STICK_X)); }
static void op_clear_command(ShfCtx *c) { sys(c, 0x0E, 1, 0xDu); }
static void op_reset_flick(ShfCtx *c) { sys(c, 0x0E, 1, 0x2719u); sys(c, 0x0E, 1, 0x271Au); }
static f32 op_lr(ShfCtx *c) { return asf(sys(c, 0x15, 1, 0u)); }
static void op_set_lr(ShfCtx *c, f32 lr) { sys(c, 0x14, 2, 0u, asu(lr)); sys(c, 0x14, 1, 2u); }

// The cancel window's transition groups (script_39, the ground's, then script_49, the air's: run natively,
// sm4sh_msc_native), behind CancelModule::is_enable_cancel.
static bool op_cancel_groups(ShfCtx *c)
{
    if (sys(c, 0x23, 1, 0x2713u) != 1) return false;
    return call(c, S_GROUND, NULL, 0) != 0 || call(c, S_AIR, NULL, 0) != 0;
}

// SpecialLwHit's jump out (script_2353): the jump trigger, or the jump command with the stick jump on, on the
// ground: JumpSquat, the buffer cleared.
static bool op_jump_check(ShfCtx *c)
{
    if (op_situation(c) != SHF_SIT_GROUND) return false;
    bool go = (glob(c, G_TRIG) & 0x10) != 0;
    if (!go && (glob(c, G_CMD0) & 0x100000) && sys(c, 0x0E, 1, 0x271Cu)) go = true;
    if (!go) return false;
    op_change_status(c, 0xA, true);
    return true;
}

static void op_jump_cancel_on(ShfCtx *c) { (void)c; }   // (Smash 4's check above needs no term)
static void op_special_n_pre(ShfCtx *c) { call(c, S_SPECIAL_N_PRE, NULL, 0); }

static void op_main_shift(ShfCtx *c, s32 role)
{
    u32 loop = script_off(c, fighter(c)->loop_script[role]);
    call(c, S_MAIN_SHIFT, &loop, 1);
}

static void op_set_substatus(ShfCtx *c, s32 role)
{
    u16 s = fighter(c)->sub_script[role];
    if (s) mc(c)->s->glob[G_SUBSTATUS] = script_off(c, s);
}

static void op_article_remove(ShfCtx *c, s32 article)
{
    if (article < 0) return;
    if (sys(c, 0x20, 2, 0x2717u, (u32)article)) sys(c, 0x20, 2, 0x2711u, (u32)article);
}

static void op_attack_clear(ShfCtx *c) { sys(c, 0x2E, 1, (u32)fighter(c)->attack_clear_sel); }
static void op_reflector_on(ShfCtx *c) { sys(c, 0x36, 5, 0u, 3u, 0u, 1u, 3u); }
static void op_reflector_attack(ShfCtx *c) { sys(c, 0x21, 1, (u32)fighter(c)->reflector_attack_sel); }

static const ShfOps kOps = {
    .situation = op_situation, .prev_situation = op_prev_situation, .is_changing = op_is_changing,
    .is_stop = op_is_stop, .status_frame = op_status_frame, .change_status = op_change_status,
    .init_settings = op_init_settings,
    .flag = op_flag, .flag_set = op_flag_set, .int_get = op_int_get, .int_set = op_int_set, .term = op_term,
    .term_set = op_term_set, .param = op_param,
    .motion_end = op_motion_end, .motion_frame = op_motion_frame, .change_motion = op_change_motion,
    .change_kinetic = op_change_kinetic, .sum_speed_x = op_sum_speed_x, .energy_enable = op_energy_enable,
    .energy_clear_unable = op_energy_clear_unable, .energy_speed = op_energy_speed, .energy_accel = op_energy_accel,
    .correct = op_correct,
    .pad = op_pad, .stick_x = op_stick_x, .clear_command = op_clear_command, .reset_flick = op_reset_flick,
    .lr = op_lr, .set_lr = op_set_lr,
    .cancel_groups = op_cancel_groups, .jump_check = op_jump_check, .jump_cancel_on = op_jump_cancel_on,
    .special_n_pre = op_special_n_pre, .main_shift = op_main_shift, .set_substatus = op_set_substatus,
    .article_remove = op_article_remove, .attack_clear = op_attack_clear, .reflector_on = op_reflector_on,
    .reflector_attack = op_reflector_attack,
};

// --- attaching and dispatch -----------------------------------------------------------------------------------

void sm4sh_shf_attach(Sm4shMscFile *f, const char *name, s32 category)
{
    f->shf = NULL;
    f->nshf = 0;
    if (category != 0 || !name) return;
    const char *env = sm_dev_env(SM_DEV_SM4SH_MSC_BYTECODE);
    if (env && *env && strcmp(env, "0")) return;
    const Sm4shShfFighter *F = NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kFighters); i++)
        if (!strcmp(kFighters[i].name, name)) F = &kFighters[i];
    if (!F || F->nscripts > SM4SH_SHF_MAX || F->last >= f->nscripts || F->last + 1u > f->nscripts) return;
    // the file must be the one the shared code was written from: its status lines, and its scripts' bytes
    for (u32 i = 0; i < F->nlines; i++)
        if (sm4sh_msc_line(f, F->lines[i].status, F->lines[i].line) != f->script[F->lines[i].script]) return;
    u32 lo = f->script[F->first], hi = F->last + 1u < f->nscripts ? f->script[F->last + 1u] : f->ncode;
    if (lo >= hi || hi > f->ncode) return;
    u64 h = sm_hash64(f->code + lo, hi - lo, 0);
    if (h != F->hash) {
        return;
    }
    for (u32 i = 0; i < F->nscripts; i++) {
        f->shf_fn[i] = f->script[F->scripts[i].script];
        f->shf_entry[i] = (u8)i;
    }
    f->nshf = (u8)F->nscripts;
    f->shf = F;
}

bool sm4sh_shf_call(Sm4shMscCtx *mctx, u32 fn, u32 *ret)
{
    const Sm4shMscFile *f = mctx->f;
    const Sm4shShfFighter *F = f->shf;
    if (!F || !mctx->e || mctx->e->kind != SM_KIND_FIGHTER) return false;
    s32 k = -1;
    for (u32 i = 0; i < f->nshf; i++)
        if (f->shf_fn[i] == fn) k = f->shf_entry[i];
    if (k < 0) return false;
    const Sm4shShfScript *s = &F->scripts[k];
    ShfCtx c = { .op = &kOps, .w = mctx->w, .e = mctx->e, .game = mctx, .def = F->def };
    const ShfFighter *code = F->code;
    s32 role = s->role >= 0 ? s->role : code->role(F->def, (s32)mctx->s->glob[G_STATUS]);
    *ret = 0;   // (a pre's result: 0, as the scripts return)
    if (role < 0) return true;
    switch (s->kind) {
    case K_PRE: code->pre(&c, role); break;
    case K_INIT: code->init(&c, role); break;
    case K_EXEC: code->exec(&c, role); break;
    case K_MAIN: code->main(&c, role); break;
    case K_LOOP: code->loop(&c, role); break;
    case K_SUB: code->substatus(&c, role); break;
    case K_END: code->end(&c, role); break;
    }
    return true;
}
