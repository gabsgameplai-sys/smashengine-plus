// ult_shf.c — Ultimate's half of the shared fighter code (ult_shf.h): the module calls the shared code makes,
// on Ultimate's own state, as the port before it made them (ult_ft_fox.c's history), and the driver.
//
// Where Ultimate's module doesn't model something yet the op says so and does nothing: the CAT2 stick escapes
// and the neutral special's B-reverse (its pad has no CAT2 commands: research/ultimate/divergences.toml
// ult.shf.pad-cat2), the gun article (not simulated), the reflector's attack event (notify_event_msc_cmd
// 0x2ad70b3640: what it does is unread). The ground correction kind is the engine's own per status
// (ult_special_cliff_stop), so `correct` does nothing either.
#include "ult_shf.h"

#include <string.h>

#include "ult_hit.h"
#include "ult_status.h"
#include "ult_work.h"

static s32 sit_of(Situation s) { return s == SM_GROUND ? SHF_SIT_GROUND : s == SM_LEDGE ? 1 : SHF_SIT_AIR; }

static s32 op_situation(ShfCtx *c) { return sit_of(c->e->situation); }
static s32 op_prev_situation(ShfCtx *c) { return sit_of((Situation)ult_cext(c->e)->prev_sit); }
static bool op_is_changing(ShfCtx *c) { return ult_cext(c->e)->status_frame == 0; }
static bool op_is_stop(ShfCtx *c) { return ult_cext(c->e)->stopped != 0; }
static f32 op_status_frame(ShfCtx *c) { return (f32)ult_cext(c->e)->status_frame; }

// change_status(kind, clear_buffer): processed after this main (ult_status.c)
static void op_change_status(ShfCtx *c, s32 status, bool clear)
{
    ult_ext(c->e)->next_status = status;
    if (clear) ult_pad_clear_commands(c->e);
}

// The shared statuses' pre: StatusModule::init_settings(SITUATION_KIND_NONE, FIGHTER_KINETIC_TYPE_UNIQ,
// GROUND_CORRECT_KIND_KEEP, ...); its keep masks are ult_special_keep's (ult_game.c applies them at the change).
static void op_init_settings(ShfCtx *c, s32 status)
{
    (void)status;
    ult_change_kinetic(c->w, c->e, 53);   // FIGHTER_KINETIC_TYPE_UNIQ
}

// Work ids: 0x21000000 | n status flag n, 0x20000000 | n instance flag n, 0x11000000 | n status int n.
static bool op_flag(ShfCtx *c, u32 id)
{
    const UltExt *x = ult_cext(c->e);
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x21 && k < 32) return ult_sflag(x, (int)k);
    if ((id >> 24) == 0x20 && k < 256) return ult_iflag(x, (int)k);
    return false;
}

static void op_flag_set(ShfCtx *c, u32 id, bool on)
{
    UltExt *x = ult_ext(c->e);
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x21 && k < 32) ult_sflag_set(x, (int)k, on);
    else if ((id >> 24) == 0x20 && k < 256) ult_iflag_set(x, (int)k, on);
}

static s32 op_int_get(ShfCtx *c, u32 id)
{
    u32 k = id & 0xFFFFFF;
    return (id >> 24) == 0x11 && k < 16 ? ult_cext(c->e)->si[k] : 0;
}

static void op_int_set(ShfCtx *c, u32 id, s32 v)
{
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x11 && k < 16) ult_ext(c->e)->si[k] = v;
}

// Terms: the engine's ULT_TERM_* bits stand for the game's term ids.
static bool op_term(ShfCtx *c, u32 id) { return ult_term_get(ult_cext(c->e), id); }
static void op_term_set(ShfCtx *c, u32 id, bool on)
{
    UltExt *x = ult_ext(c->e);
    if (!on || !ult_term_script_blocked(x, id)) ult_term_set(x, id, on);   // (a forbidden term stays off: ult.dash.no-run)
}

// A parameter by name: group "common" (common.prc), "fighter" (fighter_param), else a vl.prc list's first row.
static f32 op_param(ShfCtx *c, const ShfParam *p)
{
    if (!p->group || !p->name) return 0.0F;
    if (!strcmp(p->group, "common")) return ult_cp(c->w, c->e, p->name);
    if (!strcmp(p->group, "fighter")) return ult_fp(c->w, c->e, p->name);
    return ult_vl(c->w, c->e, p->group, p->name);
}

static bool op_motion_end(ShfCtx *c) { return ult_cext(c->e)->motion_ended != 0; }
static f32 op_motion_frame(ShfCtx *c) { return ult_cext(c->e)->frame; }

static void op_change_motion(ShfCtx *c, u64 kind, s32 mode)
{
    UltExt *x = ult_ext(c->e);
    switch (mode) {
    case SHF_MOTION_NEW: ult_change_motion(c->w, c->e, kind, 0.0F, 1.0F); break;
    case SHF_MOTION_INHERIT:
    case SHF_MOTION_TURN:   // (change_motion_inherit_frame: rate 1; the turn's blend of 4 frames isn't modelled)
        ult_change_motion(c->w, c->e, kind, x->frame, 1.0F);
        break;
    case SHF_MOTION_INHERIT_KEEP_RATE: {
        f32 f = x->frame, r = x->rate;
        ult_change_motion(c->w, c->e, kind, f, r);
        x->motion_changed = 0;   // (the inherited frame advances this tick)
        break;
    }
    }
}

static void op_change_kinetic(ShfCtx *c, s32 type) { ult_change_kinetic(c->w, c->e, type); }

static f32 op_sum_speed_x(ShfCtx *c)
{
    f32 s[2];
    ult_sum_speed(c->e, s);
    return s[0];
}

static s32 energy_id(s32 en)
{
    switch (en) {
    case SHF_KE_STOP: return ULT_KE_STOP;
    case SHF_KE_GRAVITY: return ULT_KE_GRAVITY;
    case SHF_KE_CONTROL: return ULT_KE_CONTROL;
    default: return ULT_KE_MOTION;
    }
}

static void op_energy_enable(ShfCtx *c, s32 en, bool on) { ult_energy_enable(c->e, energy_id(en), on); }

// KineticUtility::clear_unable_energy: off, its speed cleared
static void op_energy_clear_unable(ShfCtx *c, s32 en)
{
    s32 id = energy_id(en);
    ult_energy_enable(c->e, id, false);
    UltEnergy *g = &ult_ext(c->e)->en[id];
    g->speed[0] = g->speed[1] = 0.0F;
}

// set_speed: the stop energy as a reset with that x speed (ult_stop_reset); gravity its y
static void op_energy_speed(ShfCtx *c, s32 en, f32 sx, f32 sy)
{
    if (en == SHF_KE_STOP) {
        ult_stop_reset(c->w, c->e, 0, sx);
        return;
    }
    UltEnergy *g = &ult_ext(c->e)->en[energy_id(en)];
    if (en != SHF_KE_GRAVITY) g->speed[0] = sx;
    g->speed[1] = sy;
}

static void op_energy_accel(ShfCtx *c, s32 en, f32 ax, f32 ay)
{
    UltEnergy *g = &ult_ext(c->e)->en[energy_id(en)];
    if (en != SHF_KE_GRAVITY) g->accel[0] = ax;
    g->accel[1] = ay;
}

static void op_correct(ShfCtx *c, s32 kind) { (void)c, (void)kind; }

static bool op_pad(ShfCtx *c, s32 what)
{
    const UltExt *x = ult_cext(c->e);
    switch (what) {
    case SHF_PAD_SPECIAL_TRIGGER: return (x->pad.trigger & 0x2) != 0;   // FIGHTER_PAD_FLAG_SPECIAL_TRIGGER
    case SHF_PAD_SPECIAL_OFF: return !(x->pad.button & 0x2);
    default: return false;   // (the CAT2 stick escapes aren't modelled)
    }
}

static f32 op_stick_x(ShfCtx *c) { return ult_cext(c->e)->pad.stick[0]; }
static void op_clear_command(ShfCtx *c) { ult_pad_clear_commands(c->e); }
static void op_reset_flick(ShfCtx *c)
{
    UltExt *x = ult_ext(c->e);
    x->pad.flick[0] = x->pad.flick[1] = 254;
}
static f32 op_lr(ShfCtx *c) { return (f32)c->e->posture.facing; }
static void op_set_lr(ShfCtx *c, f32 lr) { c->e->posture.facing = lr < 0.0F ? -1 : 1; }

// is_enable_cancel, then sub_wait_ground_check_common and sub_air_check_fall_common (each its own situation's:
// ult_air_checks is the air statuses' and doesn't look at the situation itself)
static bool op_cancel_groups(ShfCtx *c)
{
    if (!ult_cancel_enabled(c->w, c->e)) return false;
    if (c->e->situation == SM_GROUND) return ult_ground_checks(c->w, c->e);
    return ult_air_checks(c->w, c->e);
}

// sub_transition_group_check_ground_jump behind the status's CONT_JUMP_SQUAT terms
static bool op_jump_check(ShfCtx *c)
{
    const UltExt *x = ult_cext(c->e);
    if (c->e->situation != SM_GROUND || !ult_term_cont_jump(x)) return false;
    return ult_ground_jump(c->w, c->e);
}

static void op_jump_cancel_on(ShfCtx *c) { ult_term_set(ult_ext(c->e), ULT_TERM_CONT_JUMP, true); ult_term_set(ult_ext(c->e), ULT_TERM_CONT_JUMP_BUTTON, true); }
static void op_special_n_pre(ShfCtx *c) { (void)c; }   // (FIGHTER_PAD_CMD_CAT2_FLAG_SPECIAL_N_REVERSE_LR isn't modelled)
static void op_main_shift(ShfCtx *c, s32 role) { (void)c, (void)role; }
static void op_set_substatus(ShfCtx *c, s32 role) { (void)c, (void)role; }
static void op_article_remove(ShfCtx *c, s32 article) { (void)c, (void)article; }   // (the gun isn't simulated)
static void op_attack_clear(ShfCtx *c) { ult_hit_clear_attacks(c->e); }

// The reflector (ReflectorModule, FIGHTER_REFLECTOR_GROUP_EXTEND): param_reflector's size, attack / speed
// multipliers and limit, on the model's top node at Fox's fitted height (claim ult.fox.reflector-shape).
static void op_reflector_on(ShfCtx *c)
{
    World *w = c->w;
    Entity *e = c->e;
    Reflector *r = &e->hit.reflect;
    f32 scale = ult_fp(w, e, "scale");
    // (Palutena's Reflect Barrier is the body table, size 11.5; the staff's param_reflector is 3.8: claim ult.hit.reflector-body)
    const char *tab = ult_vl(w, e, "param_reflector_body", "size") > 0.0F ? "param_reflector_body" : "param_reflector";
    r->mode = (u8)((r->mode & SM_RFL_ABSORB) | SM_RFL_REFLECT);   // (an absorber on at the same time keeps its bit: Game & Watch's Oil Panic)
    r->keep_owner = 0;
    r->bone = ULT_BONE_TOP;
    // (Game & Watch's table names its size radius and has offsets: node top (0, 5, 8); Fox's has neither, his fitted height stays)
    f32 oy = ult_vl(w, e, tab, "offset_y"), oz = ult_vl(w, e, tab, "offset_z");
    r->offset = v3(0.0F, oy > 0.0F ? oy : 6.5F, oz);
    // (a table whose node is a joint, Zelda's hip: the sphere on it with the table's offsets; on "top" at Fox's height Nayru's Love reflected a record late, sp_zelda_nayru_reflect 316;
    // PB-X-ULTSIM, claim ult.zelda.reflector-hip)
    if (!strcmp(tab, "param_reflector") && ult_char(w, e)->reflector_node > 0) r->bone = (s16)(ult_char(w, e)->reflector_node - 1), r->offset = v3(ult_vl(w, e, tab, "offset_x"), oy, oz);
    r->radius = (ult_vl(w, e, tab, "size") > 0.0F ? ult_vl(w, e, tab, "size") : ult_vl(w, e, tab, "radius")) * scale;
    r->dmg_mul = ult_reflector_attack_mul(w, e, tab);   // (Zelda's: param_special_n, claim ult.zelda.nayru-reflect-power)
    r->speed_mul = ult_vl(w, e, tab, "speed_mul");
    r->max_damage = (s32)ult_vl(w, e, tab, "limit");
    r->pos = v3(e->posture.pos.x + (f32)e->posture.facing * oz * scale, e->posture.pos.y + r->offset.y * scale, 0.0F);
}

static void op_reflector_attack(ShfCtx *c) { (void)c; }

const ShfOps kUltShfOps = {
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

// --- the driver ----------------------------------------------------------------------------------------------

static ShfCtx ctx(World *w, Entity *e, const void *def) { return (ShfCtx){ .op = &kUltShfOps, .w = w, .e = e, .game = NULL, .def = def }; }

bool ult_shf_enter(World *w, Entity *e, const ShfFighter *f, const void *def, s32 status)
{
    s32 role = f->role(def, status);
    if (role < 0) return false;
    ShfCtx c = ctx(w, e, def);
    f->pre(&c, role);
    f->init(&c, role);
    f->main(&c, role);
    return true;
}

bool ult_shf_exec(World *w, Entity *e, const ShfFighter *f, const void *def)
{
    s32 role = f->role(def, ult_cext(e)->status);
    if (role < 0) return false;
    ShfCtx c = ctx(w, e, def);
    f->exec(&c, role);
    f->substatus(&c, role);
    return true;
}

bool ult_shf_main(World *w, Entity *e, const ShfFighter *f, const void *def)
{
    s32 role = f->role(def, ult_cext(e)->status);
    if (role < 0) return false;
    ShfCtx c = ctx(w, e, def);
    f->loop(&c, role);
    return true;
}

void ult_shf_exit(World *w, Entity *e, const ShfFighter *f, const void *def, s32 status)
{
    s32 role = f->role(def, status);
    if (role < 0) return;
    ShfCtx c = ctx(w, e, def);
    f->end(&c, role);
}
