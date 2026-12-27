// ult_lua_wpn.c — the natives a weapon agent's lua calls (research/ultimate/status_interpreter.md section 26a).
//
// A weapon's statuses are lua of its own agent (Wario's bike: "wario_wariobike"), run by ult_lua.c's weapon entry points on the article; the natives they call are the same lua_bind
// functions the fighters' statuses call, now on the weapon's module accessor. The interpreter binds these over the fighter's for a weapon agent's VM (ult_lua.c find_native), so a
// native not listed here that needs a fighter faults with "native needs a fighter" and says what the weapon still lacks. Each native works on the article's own state (UltArticle: its
// status, motion, work variables, speed) and asks the article model (ult_article.h "weapon agents": the kinetic types, the ground, the rider) for what the game's C++ does around it.
//
// ref: lua_bind::WorkModule / StatusModule / KineticModule / GroundModule / MotionModule / PostureModule / LinkModule on a weapon (app::Weapon's module accessor).
#include "ult_lua.h"
#include "ult_article.h"
#include "ult_article_tier1.h"
#include "ult_ft_wiifit_art.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua_int.h"
#include "ult_math.h"

#include <stdio.h>
#include <string.h>

#define ART(vm) (CX(vm)->art)
#define NEED_ART(vm) do { if (!ART(vm)) return a64_fault((vm), "weapon native needs a weapon"); } while (0)
#define A(vm) (ult_art(ART(vm)))

extern f32 ult_param_hash_def(const World *w, const Entity *e, u64 group, u64 name, f32 absent);
extern f32 ult_param_hash(const World *w, const Entity *e, u64 group, u64 name);

// --- the work variables ----------------------------------------------------------------------------------------------------------------

u32 ult_wpn_get(const UltArticle *a, u32 id)
{
    for (u32 i = 0; i < a->wk.n; i++)
        if (a->wk.id[i] == id) return a->wk.v[i];
    return 0;
}

void ult_wpn_set(UltArticle *a, u32 id, u32 v)
{
    for (u32 i = 0; i < a->wk.n; i++)
        if (a->wk.id[i] == id) { a->wk.v[i] = v; return; }
    if (a->wk.n >= ULT_WWK_N) return;   // (a full table drops the write: the bike writes six)
    a->wk.id[a->wk.n] = id;
    a->wk.v[a->wk.n++] = v;
}

// The status's work (the 0x11xxxxxx ints, 0x01xxxxxx floats and 0x21xxxxxx flags) is cleared on a status change unless the new status's init_settings kept it (WEAPON_KEEP_ALL_*: a nonzero mask keeps).
void ult_wpn_status_work(UltArticle *a, bool keep)
{
    if (keep) return;
    u32 k = 0;
    for (u32 i = 0; i < a->wk.n; i++) {
        u32 cls = a->wk.id[i] >> 24;
        if (cls == 0x11 || cls == 0x01 || cls == 0x21) continue;
        a->wk.id[k] = a->wk.id[i], a->wk.v[k] = a->wk.v[i], k++;
    }
    a->wk.n = (u8)k;
}

// --- the weapon work-value table (PB-U-WLUA) --------------------------------------------------------------------------------------------
// A hand-ported weapon runs none of its agent's lua, so the work its status code keeps is not there; the conditions of the code's effect and sound requests (the
// presentation's rows, ult_vfx_wfx.inc; the sound thread's ifs, ult_sound.c) read it from here. Each row names a work constant of the agent and the field of the hand
// port that holds the same value. Claim ult.wpn.work-table (each row: the lua that writes the work, the port's field that tracks it).
enum { HW_PKW0 = 1, HW_LERP, HW_TOUCHED, HW_TOUCHED_HIT, HW_BREATH_CHARGE, HW_SUN_CHARGE };
static const struct { s32 kind; const char *name; u8 src; } kHandWork[] = {
    // Samus's and Dark Samus's charge shot: FLOAT_CHARGE = its charge ratio (sound_shoot's n02 .. n05; PB-U-WSND)
    { ULT_WK_SAMUS_CSHOT, "WEAPON_SAMUS_CSHOT_INSTANCE_WORK_ID_FLOAT_CHARGE", HW_LERP },
    { ULT_WK_SAMUSD_CSHOT, "WEAPON_SAMUS_CSHOT_INSTANCE_WORK_ID_FLOAT_CHARGE", HW_LERP },
    // the Mii Gunner's Charge Blast: the same (its sound_shoot's four sounds by FLOAT_CHARGE; R6-U-MIIARTS, claim ult.mii.weapon-fx)
    { ULT_WK_MIIGUNNER_GUNNERCHARGE, "WEAPON_MIIGUNNER_GUNNERCHARGE_INSTANCE_WORK_ID_FLOAT_CHARGE", HW_LERP },
    // ... and Stealth Burst's blast: FLOAT_RATE, how far the bomb grew (its COUNT over param count, 0 .. 1; its sound_move picks one of three by it). R7-U-MIIARTS2
    { ULT_WK_MIIGUNNER_STEALTHBOMB_S, "WEAPON_MIIGUNNER_STEALTHBOMB_S_INSTANCE_WORK_ID_FLOAT_RATE", HW_LERP },
    // Ridley's breath: INT_BOUND_NUM, raised by FLY's loop on each floor bounce (ult_article_tier1.inc counts them in pkw[0])
    { ULT_WK_RIDLEY_BREATH, "WEAPON_RIDLEY_BREATH_INSTANCE_WORK_ID_INT_BOUND_NUM", HW_PKW0 },
    // ... and FLOAT_CHARGE_RATE, the fighter's charge count over max_charge_frame (not clamped), which the port keeps as its power multiplier 1 + (max_attack_mul - 1) x rate
    // (its sound script plays se_ridley_special_n03 at a rate of 1 or more, else n02)
    { ULT_WK_RIDLEY_BREATH, "WEAPON_RIDLEY_BREATH_INSTANCE_WORK_ID_FLOAT_CHARGE_RATE", HW_BREATH_CHARGE },
    // Wii Fit Trainer's sun: FLOAT_CHARGE_LEVEL_RATIO, the hold's age over its 85 frames, 1 for a stored full charge (the port's WS_SHOT_AGE / WS_AGE; its shot's sound
    // script plays se_wiifit_special_n04 at 1, else n03)
    { ULT_WK_WIIFIT_SUN, "WEAPON_WIIFIT_SUNBULLET_INSTANCE_WORK_ID_FLOAT_CHARGE_LEVEL_RATIO", HW_SUN_CHARGE },
    // the ink bullet: FLAG_HIT (its hit, set by the C++; the port's touched_hit) and FLAG_HIT_WALL (FLY's loop on the stage's touch; the port's touched)
    { ULT_WK_INKLING_INKBULLET, "WEAPON_INKLING_INKBULLET_INSTANCE_WORK_ID_FLAG_HIT", HW_TOUCHED_HIT },
    { ULT_WK_INKLING_INKBULLET, "WEAPON_INKLING_INKBULLET_INSTANCE_WORK_ID_FLAG_HIT_WALL", HW_TOUCHED },
    // the Splat Bomb: INT_BOUND_NUM, raised by THROWN's loop on each bound (ult_article.c sbomb_loop counts them in pkw[0])
    { ULT_WK_INKLING_SPLASHBOMB, "WEAPON_INKLING_SPLASHBOMB_INSTANCE_WORK_ID_INT_BOUND_NUM", HW_PKW0 },
};
#define HW_N (sizeof kHandWork / sizeof *kHandWork)

u32 ult_lua_cval(const char *name, bool *ok);

static u32 hand_id(u32 k)
{
    static u32 id[HW_N];
    static bool done[HW_N];
    if (!done[k]) {
        bool ok = false;
        u32 v = ult_lua_cval(kHandWork[k].name, &ok);
        id[k] = ok ? v : 0xFFFFFFFFu;
        done[k] = ok;   // (the constants load with the game data: unknown until then, asked again)
    }
    return id[k];
}

bool ult_wpn_work(const World *w, const Entity *art, u32 id, u32 *v)
{
    if (!art || art->kind != SM_KIND_ARTICLE) return false;
    const UltArticle *a = ult_cart(art);
    switch (id) {
    case ULT_AWK_TOUCH: *v = a->touched != 0; return true;
    case ULT_AWK_HIT: *v = a->hit_victim >= 0 || a->shield_victim >= 0 || a->clank_other >= 0; return true;
    case ULT_AWK_STATUS_FRAME: *v = a->status_frame; return true;
    default: break;
    }
    if (a->wk.n) {   // (an interpreted weapon: its own work)
        *v = ult_wpn_get(a, id);
        return true;
    }
    static u32 k_life, k_init;
    if (!k_life) {
        bool ok = false;
        k_life = ult_lua_cval("WEAPON_INSTANCE_WORK_ID_INT_LIFE", &ok);
        k_init = ult_lua_cval("WEAPON_INSTANCE_WORK_ID_INT_INIT_LIFE", NULL);
        if (!ok) k_life = 0;
    }
    if (k_life && id == k_life) { *v = (u32)a->life; return true; }
    if (k_life && id == k_init) { *v = (u32)a->init_life; return true; }
    for (u32 k = 0; k < HW_N; k++) {
        if (kHandWork[k].kind != art->art.kind || hand_id(k) != id) continue;
        switch (kHandWork[k].src) {
        case HW_PKW0: *v = (u32)a->pkw[0]; return true;
        case HW_LERP: memcpy(v, &a->lerp, 4); return true;
        case HW_TOUCHED: *v = a->touched != 0; return true;
        case HW_TOUCHED_HIT: *v = a->touched_hit != 0; return true;
        case HW_BREATH_CHARGE: {
            const f32 m = ult_vl(w, art, "param_breath", "max_attack_mul") - 1.0F, r = m > 0.0F ? (a->power_mul - 1.0F) / m : 0.0F;
            memcpy(v, &r, 4);
            return true;
        }
        case HW_SUN_CHARGE: {   // (pkw[1]: the hold's age when it was fired, -1 a stored full charge; pkw[0] its age while held: ult_ft_wiifit_art.inc WS_SHOT_AGE / WS_AGE)
            const s32 age = a->status == 1 ? a->pkw[0] : a->pkw[1];
            f32 r = age < 0 ? 1.0F : (f32)age / 85.0F;
            if (r > 1.0F) r = 1.0F;
            memcpy(v, &r, 4);
            return true;
        }
        default: return false;
        }
    }
    return false;
}

static int n_w_is_flag(UltVm *vm)
{
    NEED_ART(vm);
    vm->x[0] = ult_wpn_get(A(vm), (u32)vm->x[1]) != 0;
    return 0;
}
static int n_w_on_flag(UltVm *vm) { NEED_ART(vm); ult_wpn_set(A(vm), (u32)vm->x[1], 1); return 0; }
static int n_w_off_flag(UltVm *vm) { NEED_ART(vm); ult_wpn_set(A(vm), (u32)vm->x[1], 0); return 0; }
static int n_w_set_flag(UltVm *vm) { NEED_ART(vm); ult_wpn_set(A(vm), (u32)vm->x[2], (vm->x[1] & 1) != 0); return 0; }   // (boma, bool, id)
static int n_w_get_int(UltVm *vm) { NEED_ART(vm); vm->x[0] = (u64)(s64)(s32)ult_wpn_get(A(vm), (u32)vm->x[1]); return 0; }
static int n_w_set_int(UltVm *vm) { NEED_ART(vm); ult_wpn_set(A(vm), (u32)vm->x[2], (u32)vm->x[1]); return 0; }   // (boma, value, id)
static int n_w_inc_int(UltVm *vm)
{
    NEED_ART(vm);
    s32 v = (s32)ult_wpn_get(A(vm), (u32)vm->x[1]) + 1;
    ult_wpn_set(A(vm), (u32)vm->x[1], (u32)v);
    vm->x[0] = (u64)(s64)v;
    return 0;
}
static int n_w_dec_int(UltVm *vm)
{
    NEED_ART(vm);
    s32 v = (s32)ult_wpn_get(A(vm), (u32)vm->x[1]) - 1;
    ult_wpn_set(A(vm), (u32)vm->x[1], (u32)v);
    vm->x[0] = (u64)(s64)v;
    return 0;
}
static int n_w_get_float(UltVm *vm)
{
    NEED_ART(vm);
    u32 b = ult_wpn_get(A(vm), (u32)vm->x[1]);
    f32 f;
    memcpy(&f, &b, 4);
    a64_retf(vm, f);
    return 0;
}
static int n_w_set_float(UltVm *vm)   // (boma, float in s0, id)
{
    NEED_ART(vm);
    u32 b;
    memcpy(&b, &vm->v[0].f[0], 4);
    ult_wpn_set(A(vm), (u32)vm->x[1], b);
    return 0;
}
// ref: WorkModule::get_int64 / set_int64: the 64-bit ints are the target object's id and hit slots (the bike's capture: untraced); one 32-bit cell here
static int n_w_get_int64(UltVm *vm) { NEED_ART(vm); vm->x[0] = (u64)ult_wpn_get(A(vm), (u32)vm->x[1]); return 0; }
static int n_w_set_int64(UltVm *vm) { NEED_ART(vm); ult_wpn_set(A(vm), (u32)vm->x[2], (u32)vm->x[1]); return 0; }
// ref: WorkModule::get_param_float / int(boma, group hash, name hash): vl.prc of the weapon's character (param_wariobike)
static int n_w_get_param_float(UltVm *vm)
{
    NEED_ART(vm);
    a64_retf(vm, ult_param_hash_def(CX(vm)->w, ART(vm), vm->x[1], vm->x[2], 1.0F));
    return 0;
}
static int n_w_get_param_int(UltVm *vm)
{
    NEED_ART(vm);
    vm->x[0] = (u64)(s64)(s32)ult_param_hash(CX(vm)->w, ART(vm), vm->x[1], vm->x[2]);
    return 0;
}

// --- StatusModule ----------------------------------------------------------------------------------------------------------------------

static s32 sit_lua(const Entity *e) { return e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2; }
static int n_s_situation_kind(UltVm *vm) { NEED_ART(vm); vm->x[0] = (u64)(s64)sit_lua(ART(vm)); return 0; }
// ref: StatusModule::init_settings(situation, kinetic, ground_correct, cliff_check, jostle, keep_flag, keep_int, keep_float, arg10) on a weapon: the keep masks go to the pod (ult_lua_wpn_pre
// reads them); the kinetic type is asked of the model (KT_NONE is WEAPON_KINETIC_TYPE_NONE 0xFFFFFFFF)
static int n_s_init_settings(UltVm *vm)
{
    NEED_ART(vm);
    LuaCtx *c = CX(vm);
    c->pod->keep_flags = (u32)vm->x[6];
    c->pod->keep_ints = (u32)vm->x[7];
    c->pod->keep_floats = a64_rd32(vm, vm->sp);
    s32 kt = (s32)vm->x[2];
    if (kt >= 0) ult_wpn_kinetic_change(c->w, c->art, kt);
    s32 gc = (s32)vm->x[3];
    if (gc >= 0 && gc != 8) ult_wpn_ground_correct(c->w, c->art, gc);
    return 0;
}
static int n_s_is_changing(UltVm *vm) { NEED_ART(vm); vm->x[0] = A(vm)->status_frame == 0; return 0; }   // (the status's first main)
// ref: L2CFighterBase::change_status(L2CValue status, L2CValue clear_buffer) on a weapon agent: the article takes the status after the loop that asked
static int n_change_status(UltVm *vm)
{
    NEED_ART(vm);
    UltLuaVal st = rdv(vm, vm->x[1]);
    A(vm)->next_status = (s32)as_int(st);
    return 0;
}

// --- KineticModule ---------------------------------------------------------------------------------------------------------------------

static int n_k_change_kinetic(UltVm *vm) { NEED_ART(vm); ult_wpn_kinetic_change(CX(vm)->w, ART(vm), (s32)vm->x[1]); return 0; }
static int n_k_sum_speed_x(UltVm *vm) { NEED_ART(vm); a64_retf(vm, A(vm)->speed[0]); return 0; }
static int n_k_sum_speed_y(UltVm *vm) { NEED_ART(vm); a64_retf(vm, A(vm)->speed[1]); return 0; }
static int n_k_clear_speed_all(UltVm *vm) { NEED_ART(vm); A(vm)->speed[0] = A(vm)->speed[1] = 0.0F; return 0; }
// sv_kinetic_energy::get_speed_x / y / set_speed (the lua stack: energy id, [x, y]): the weapon's one moving energy (RESERVE_ID_NORMAL 0) is the article's speed
static int n_sv_ke_get(UltVm *vm, int axis)
{
    NEED_ART(vm);
    LuaCtx *c = CX(vm);
    f32 v = A(vm)->speed[axis];
    c->nls = 0;
    c->ls[c->nls++] = (UltLuaVal){ L2C_NUM, 0, raw_f(v) };
    vm->x[0] = 1;
    a64_retf(vm, v);
    return 0;
}
static int n_sv_ke_get_speed_x(UltVm *vm) { return n_sv_ke_get(vm, 0); }
static int n_sv_ke_get_speed_y(UltVm *vm) { return n_sv_ke_get(vm, 1); }
static int n_sv_ke_set_speed(UltVm *vm)
{
    NEED_ART(vm);
    LuaCtx *c = CX(vm);
    A(vm)->speed[0] = as_num(sv_arg(c, 2));
    A(vm)->speed[1] = as_num(sv_arg(c, 3));
    return 0;
}

// --- GroundModule ----------------------------------------------------------------------------------------------------------------------

static int n_g_correct(UltVm *vm) { NEED_ART(vm); ult_wpn_ground_correct(CX(vm)->w, ART(vm), (s32)vm->x[1]); return 0; }
static int n_g_is_touch(UltVm *vm) { NEED_ART(vm); vm->x[0] = ult_wpn_ground_touch(CX(vm)->w, ART(vm), (u32)vm->x[1]); return 0; }

// --- MotionModule ----------------------------------------------------------------------------------------------------------------------

static int n_m_change_motion(UltVm *vm)   // (boma, hash, start_frame in s0, rate in s1, ...)
{
    NEED_ART(vm);
    ult_wpn_motion(CX(vm)->w, ART(vm), vm->x[1] & 0xFFFFFFFFFFull, vm->v[0].f[0], vm->v[1].f[0], false);
    return 0;
}
static int n_m_change_motion_inherit(UltVm *vm)   // (boma, hash, frame, rate, blend): this frame, the given rate
{
    NEED_ART(vm);
    ult_wpn_motion(CX(vm)->w, ART(vm), vm->x[1] & 0xFFFFFFFFFFull, A(vm)->frame, vm->v[1].f[0], true);
    return 0;
}
static int n_m_is_end(UltVm *vm) { NEED_ART(vm); vm->x[0] = A(vm)->wpn_b[0] != 0; return 0; }   // (the model sets wpn_b[0] when the motion's last frame is passed)
static int n_m_frame(UltVm *vm) { NEED_ART(vm); a64_retf(vm, A(vm)->frame); return 0; }
static int n_m_motion_kind(UltVm *vm) { NEED_ART(vm); vm->x[0] = A(vm)->motion; return 0; }
static int n_m_set_rate(UltVm *vm) { NEED_ART(vm); ult_wpn_set_rate(CX(vm)->w, ART(vm), vm->v[0].f[0]); return 0; }

// --- PostureModule ---------------------------------------------------------------------------------------------------------------------

static int n_p_lr(UltVm *vm) { NEED_ART(vm); a64_retf(vm, (f32)ART(vm)->posture.facing); return 0; }
static int n_p_reverse_lr(UltVm *vm) { NEED_ART(vm); ART(vm)->posture.facing = -ART(vm)->posture.facing; return 0; }
static int n_p_pos_z(UltVm *vm) { NEED_ART(vm); a64_retf(vm, ART(vm)->posture.pos.z); return 0; }

// --- LinkModule, StopModule, and the modules a weapon only notifies -------------------------------------------------------------------------

// ref: LinkModule::send_event_parents(boma, link no, event hash): the weapon tells its fighter (a model hook)
static int n_link_send_parents(UltVm *vm) { NEED_ART(vm); ult_wpn_link_event(CX(vm)->w, ART(vm), (s32)vm->x[1], vm->x[2] & 0xFFFFFFFFFFull); return 0; }
static int n_stop_is_stop(UltVm *vm) { NEED_ART(vm); vm->x[0] = A(vm)->frozen != 0 || A(vm)->hitlag > 0; return 0; }
static int n_attack_set_power_mul(UltVm *vm) { NEED_ART(vm); A(vm)->power_mul = vm->v[0].f[0]; return 0; }
static int n_nop(UltVm *vm) { (void)vm; return 0; }
// ref: VisibilityModule::set_whole(boma, bool) on a weapon: its whole model shown or hidden (Lucas's Rope Snake rope, Ivysaur's vine, Wario's bike; the presentation reads
// UltArticle.visible; claim ult.article.visibility-whole)
static int n_vis_set_whole(UltVm *vm) { NEED_ART(vm); A(vm)->visible = (vm->x[1] & 1u) != 0; return 0; }
static int n_zero(UltVm *vm) { vm->x[0] = 0; return 0; }
bool ult_lua_wpn_is_nop(A64Native fn) { return fn == n_nop || fn == n_zero; }   // (the missing-request audit, ult_lua_audit_native)
// The rider's controls (check_button_on, stick_y ...): the owner fighter's, run through the fighter's own native
static int n_c_button_on(UltVm *vm) { return ult_lua_as_owner(vm, "_ZN3app8lua_bind35ControlModule__check_button_on_implEPNS_26BattleObjectModuleAccessorEi"); }
static int n_c_button_off(UltVm *vm) { return ult_lua_as_owner(vm, "_ZN3app8lua_bind36ControlModule__check_button_off_implEPNS_26BattleObjectModuleAccessorEi"); }
static int n_c_stick_y(UltVm *vm) { return ult_lua_as_owner(vm, "_ZN3app8lua_bind31ControlModule__get_stick_y_implEPNS_26BattleObjectModuleAccessorE"); }

static const UltLuaNative kWpn[] = {
    { "_ZN3app8lua_bind24WorkModule__is_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_is_flag },
    { "_ZN3app8lua_bind24WorkModule__on_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_on_flag },
    { "_ZN3app8lua_bind25WorkModule__off_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_off_flag },
    { "_ZN3app8lua_bind25WorkModule__set_flag_implEPNS_26BattleObjectModuleAccessorEbi", n_w_set_flag },
    { "_ZN3app8lua_bind24WorkModule__get_int_implEPNS_26BattleObjectModuleAccessorEi", n_w_get_int },
    { "_ZN3app8lua_bind24WorkModule__set_int_implEPNS_26BattleObjectModuleAccessorEii", n_w_set_int },
    { "_ZN3app8lua_bind24WorkModule__inc_int_implEPNS_26BattleObjectModuleAccessorEi", n_w_inc_int },
    { "_ZN3app8lua_bind24WorkModule__dec_int_implEPNS_26BattleObjectModuleAccessorEi", n_w_dec_int },
    { "_ZN3app8lua_bind26WorkModule__get_float_implEPNS_26BattleObjectModuleAccessorEi", n_w_get_float },
    { "_ZN3app8lua_bind26WorkModule__set_float_implEPNS_26BattleObjectModuleAccessorEfi", n_w_set_float },
    { "_ZN3app8lua_bind26WorkModule__get_int64_implEPNS_26BattleObjectModuleAccessorEi", n_w_get_int64 },
    { "_ZN3app8lua_bind26WorkModule__set_int64_implEPNS_26BattleObjectModuleAccessorEli", n_w_set_int64 },
    { "_ZN3app8lua_bind32WorkModule__get_param_float_implEPNS_26BattleObjectModuleAccessorEmm", n_w_get_param_float },
    { "_ZN3app8lua_bind30WorkModule__get_param_int_implEPNS_26BattleObjectModuleAccessorEmm", n_w_get_param_int },
    { "_ZN3app8lua_bind33StatusModule__situation_kind_implEPNS_26BattleObjectModuleAccessorE", n_s_situation_kind },
    { "_ZN3app8lua_bind32StatusModule__init_settings_implEPNS_26BattleObjectModuleAccessorENS_13SituationKindEijNS_20GroundCliffCheckKindEbiiii", n_s_init_settings },
    { "_ZN3app8lua_bind30StatusModule__is_changing_implEPNS_26BattleObjectModuleAccessorE", n_s_is_changing },
    { "_ZN7lua2cpp14L2CFighterBase13change_statusEN3lib8L2CValueES2_", n_change_status },
    { "_ZN3app8lua_bind34KineticModule__change_kinetic_implEPNS_26BattleObjectModuleAccessorEi", n_k_change_kinetic },
    { "_ZN3app8lua_bind35KineticModule__get_sum_speed_x_implEPNS_26BattleObjectModuleAccessorEi", n_k_sum_speed_x },
    { "_ZN3app8lua_bind35KineticModule__get_sum_speed_y_implEPNS_26BattleObjectModuleAccessorEi", n_k_sum_speed_y },
    { "_ZN3app8lua_bind35KineticModule__clear_speed_all_implEPNS_26BattleObjectModuleAccessorE", n_k_clear_speed_all },
    { "_ZN3app8lua_bind33KineticModule__enable_energy_implEPNS_26BattleObjectModuleAccessorEi", n_nop },
    { "_ZN3app8lua_bind33KineticModule__unable_energy_implEPNS_26BattleObjectModuleAccessorEi", n_nop },
    { "_ZN3app14KineticUtility19clear_unable_energyEiRNS_26BattleObjectModuleAccessorE", n_nop },
    { "_ZN3app17sv_kinetic_energy11get_speed_xEP9lua_State", n_sv_ke_get_speed_x },
    { "_ZN3app17sv_kinetic_energy11get_speed_yEP9lua_State", n_sv_ke_get_speed_y },
    { "_ZN3app17sv_kinetic_energy9set_speedEP9lua_State", n_sv_ke_set_speed },
    { "_ZN3app17sv_kinetic_energy12reset_energyEP9lua_State", n_nop },
    { "_ZN3app17sv_kinetic_energy9set_brakeEP9lua_State", n_nop },
    { "_ZN3app17sv_kinetic_energy15set_limit_speedEP9lua_State", n_nop },
    { "_ZN3app8lua_bind26GroundModule__correct_implEPNS_26BattleObjectModuleAccessorENS_17GroundCorrectKindE", n_g_correct },
    { "_ZN3app8lua_bind27GroundModule__is_touch_implEPNS_26BattleObjectModuleAccessorEj", n_g_is_touch },
    { "_ZN3app8lua_bind32MotionModule__change_motion_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Effbfbb", n_m_change_motion },
    { "_ZN3app8lua_bind46MotionModule__change_motion_inherit_frame_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efffbb", n_m_change_motion_inherit },
    { "_ZN3app8lua_bind25MotionModule__is_end_implEPNS_26BattleObjectModuleAccessorE", n_m_is_end },
    { "_ZN3app8lua_bind24MotionModule__frame_implEPNS_26BattleObjectModuleAccessorE", n_m_frame },
    { "_ZN3app8lua_bind30MotionModule__motion_kind_implEPNS_26BattleObjectModuleAccessorE", n_m_motion_kind },
    { "_ZN3app8lua_bind27MotionModule__set_rate_implEPNS_26BattleObjectModuleAccessorEf", n_m_set_rate },
    { "_ZN3app8lua_bind30MotionModule__set_reverse_implEPNS_26BattleObjectModuleAccessorEb", n_nop },
    { "_ZN3app8lua_bind22PostureModule__lr_implEPNS_26BattleObjectModuleAccessorE", n_p_lr },
    { "_ZN3app8lua_bind30PostureModule__reverse_lr_implEPNS_26BattleObjectModuleAccessorE", n_p_reverse_lr },
    { "_ZN3app8lua_bind25PostureModule__pos_z_implEPNS_26BattleObjectModuleAccessorE", n_p_pos_z },
    { "_ZN3app8lua_bind35PostureModule__update_rot_y_lr_implEPNS_26BattleObjectModuleAccessorE", n_nop },
    { "_ZN3app8lua_bind35LinkModule__send_event_parents_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40E", n_link_send_parents },
    { "_ZN3app8lua_bind24StopModule__is_stop_implEPNS_26BattleObjectModuleAccessorE", n_stop_is_stop },
    { "_ZN3app8lua_bind32AttackModule__set_power_mul_implEPNS_26BattleObjectModuleAccessorEf", n_attack_set_power_mul },
    { "_ZN3app8lua_bind30AttackModule__set_no_team_implEPNS_26BattleObjectModuleAccessorEb", n_nop },
    { "_ZN3app8lua_bind28AttackModule__clear_all_implEPNS_26BattleObjectModuleAccessorE", n_nop },
    { "_ZN3app8lua_bind25SoundModule__stop_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ej", n_nop },
    { "_ZN3app8lua_bind28SoundModule__is_playing_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_zero },
    { "_ZN3app8lua_bind25SoundModule__play_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EbbbbNS_11SoundModule8enSETypeE", n_nop },
    { "_ZN3app8lua_bind32VisibilityModule__set_whole_implEPNS_26BattleObjectModuleAccessorEb", n_vis_set_whole },
    { "_ZN3app8lua_bind25HitModule__set_whole_implEPNS_26BattleObjectModuleAccessorENS_9HitStatusEi", n_nop },
    { "_ZN3app8lua_bind26AreaModule__set_whole_implEPNS_26BattleObjectModuleAccessorEb", n_nop },
    { "_ZN3app16sv_module_access6effectEP9lua_State", n_nop },
    { "_ZN3app16sv_module_access4linkEP9lua_State", n_nop },
    { "_ZN3app8lua_bind35ControlModule__check_button_on_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_on },
    { "_ZN3app8lua_bind36ControlModule__check_button_off_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_off },
    { "_ZN3app8lua_bind31ControlModule__get_stick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_stick_y },
};

const UltLuaNative *ult_lua_wpn_table(size_t *n)
{
    *n = sizeof kWpn / sizeof kWpn[0];
    return kWpn;
}
