// ult_edge_owa.c — Sephiroth's One-Winged Angel (PB-U-OWA; claims ult.edge.owa-*).
//
// The form is FighterSpecializer_Edge's C++ (no lua or ACMD writes FIGHTER_EDGE_INSTANCE_WORK_ID_FLAG_ONE_WINGED_ACTIVATED). Each frame the specializer's step
// (main+0x9DB070, the fighter vtable slot 13) works out two numbers in the fighter's instance floats:
//   THRESHOLD_ACTIVATE_POINT (0x4F) = param_one_winged activate_point_init (80), plus the handicap row of param_one_winged_activate_point (0 at handicap 0), plus, by
//     how his "score" (damage + param_one_winged stock_activate_point 110 x the stocks he has lost) stands against his opponents' mean score: ahead,
//     lerp(0x13bf8cc716 10, 0x138381f84f 20, r); behind, lerp(0x1488d13d50 -15, 0x14b4dc0209 -30, r); r = clamp((|difference| - DAMAGE_DIFF_MIN) / (MAX - MIN), 0, 1),
//     MIN / MAX (0x53 / 0x54) interpolated in param_one_winged_init_stock_damage by the match's stock count (in a timed match its minutes);
//   ACTIVATE_POINT (0x50) = his damage.
// The wing comes when the threshold is at most both activate_point_upper_limit (999) and the point, outside DEAD / STANDBY / ENTRY / ROULETTE, once per stock (the end
// raises ONE_WINGED_END_ACTIVATE, which only the rebirth's reset clears). Then: jump_count_max + jump_add_count (1), ATTACK_POWER_MUL (0x56) = attack_power_mul (1.3),
// the "light weight" table of fighter_param multipliers (set_one_winged_light_weight_data: walk / run / air speeds and accelerations, air_accel_y 1.03 ...), the wing's
// visibility set to wing_normal, se 0x11cbadf7c5 and the effect script 0x103dc9da0f (the start burst); while it stands, the flare effect script 0x106ad49d7f
// (EDGE_ONEWINGED_FLARE x7 and the feather on the wing's joints) is asked once (FLARE_EFFECT_ON). It ends when the threshold passes the upper limit or the
// DEACTIVATE_POINT (0x52) reaches THRESHOLD_DEACTIVATE_POINT (0x51, the handicap row of param_one_winged_deactivate_point: 90): the point grows by what he deals
// x param_one_winged_deactivate_point_damage_mul by his number of opponents (0.3 for one; vtable slot 38) and deactivate_point_kill (50) a KO (slot 100, not
// modelled: no KO credit in the sim), and drops by 0x1da9d06c6d (0.2) x a value of slot 72 (read as the damage he takes; claim ult.edge.owa-deactivate).
// ref: main+0x9DB070 (the step), +0x9DF0A0 (the score), +0x9DAE60 (the handicap rows), +0x9DA390 (the match's stock count / minutes), +0x9DA970 (the reset),
//      +0x9DE2B0 (the wing's states), +0x9DFAE0 / +0x9E0890 / +0x9E07F0 (the deactivate point), FighterSpecializer_Edge::set_one_winged_light_weight_data (+0x9DEA20)
// Not modelled (divergence ult.edge.owa-rules): the stamina rules (IS_RULE_HP), the last 20 % of a timed match (param 0x1aacedc1bc / 0x1579d6ba67), teams, the
// handicap, the wing's motion layers (the start blend and the 70-frame flicker partial "wing").
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_edge_owa.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "ult_work.h"

enum {
    EF_IS_RULE_HP = 0x200000E1, EF_ACTIVATED = 0x200000E2, EF_END_ACTIVATE = 0x200000E3, EF_HAIR_OFF_REQ = 0x200000E4, EF_HAIR_OFF_CHANGED = 0x200000E5,
    EF_JUMP_PLUS = 0x200000E6, EF_RESULT_ON = 0x200000E7, EF_CANNOT_JUMP_PLUS = 0x200000E8, EF_JUMP_PLUS_ON = 0x200000E9, EF_FLARE_ON = 0x200000EA,
    EF_FLICKER_ON = 0x200000EB, EF_WING_OFF_REQ = 0x200000EC, EF_SUDDEN_DEATH = 0x200000EE, IWF_LIGHT_WEIGHT = 0x20000058,
    EFL_THRESHOLD_ACT = 0x4F, EFL_ACT_POINT = 0x50, EFL_THRESHOLD_DEACT = 0x51, EFL_DEACT_POINT = 0x52, EFL_DIFF_MIN = 0x53, EFL_DIFF_MAX = 0x54, EFL_POWER_MUL = 0x56,
    EI_JUMP_MAX_SAVE = 0x100000BF, EI_INIT_STOCK = 0x100000C0, EI_INIT_MINUTES = 0x100000C1, EI_HAIR = 0x100000C3, EI_BLEND_FRAME = 0x100000C4, EI_BLEND_STATE = 0x100000C5,
    EI_WING_DELETE_FRAME = 0x100000C6, EI_WING_STATE = 0x100000C7, EI_FLICKER_FRAME = 0x100000C8, EI_UPDATE = 0x100000C9,
    EI_GO_AGE = 0x100000CC,   // (the engine's own: past INT_TERM)
    UST_ROULETTE = 0x18D, UST_ROULETTE_FURAFURA = 0x18E,
};
#define ULT_KIND_EDGE 79   // kUltKindNames[79]
#define SE_ACTIVATE 0x11cbadf7c5ull
#define SE_DEACTIVATE 0x1255cf3a20ull
#define SND_SCRIPT_ACTIVATE 0xf18547f57ull     // the sound script the step calls at the start (ANIMCMD_SOUND)
#define FX_SCRIPT_ACTIVATE 0x103dc9da0full     // the start burst (ANIMCMD_EFFECT: req_screen and EFFECT_FOLLOW of 0x14c39809d2 on the hip)

static bool flag(const UltExt *x, u32 id) { bool b = false; return ult_wk_get_flag(x, id, &b) && b; }
static f32 flt(const UltExt *x, u32 id) { f32 v = 0.0F; (void)ult_wk_get_float(x, id, &v); return v; }
static s32 wint(const UltExt *x, u32 id) { s32 v = 0; (void)ult_wk_get_int(x, id, &v); return v; }
static f32 owp(const World *w, const Entity *e, const char *name) { return ult_vl(w, e, "param_one_winged", name); }

bool ult_edge_owa_is(const World *w, const Entity *e)
{
    return e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && ult_char(w, e)->base.kind == ULT_KIND_EDGE;
}

bool ult_edge_owa_on(const World *w, const Entity *e)
{
    return ult_edge_owa_is(w, e) && flag(ult_cext(e), EF_ACTIVATED);
}

// A list of {key, value} rows of vl.prc read as a piecewise-linear table at `at` (the rows' keys ascend; below the first, the first row; past the last, 0 as the game's
// loop leaves it). ref: main+0x9DAE60 (the handicap rows), +0x9DA970 (the stock rows: two values)
static f32 vl_lerp(const World *w, const Entity *e, const char *list, u32 n, const char *key, const char *val, f32 at)
{
    f32 k0 = ult_vl_at(w, e, list, 0, key);
    if (at <= k0) return ult_vl_at(w, e, list, 0, val);
    for (u32 i = 1; i < n; i++) {
        f32 k1 = ult_vl_at(w, e, list, i, key);
        if (at <= k1) {
            f32 t = (at - k0) / (k1 - k0);
            return ult_vl_at(w, e, list, i, val) * t + ult_vl_at(w, e, list, i - 1, val) * (1.0F - t);
        }
        k0 = k1;
    }
    return 0.0F;
}

// The players' standing the step reads (the match's entries): the active bodies of the other ports. The stock rules' counts when they run; without them (the trace
// harness: the game's own match is timed, 2:30) no stock is lost and the KO / fall counts of the timed score are not kept (0).
static bool entry_body(const Entity *o)
{
    return o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE && o->fighter.role == 0;
}
static f32 score(const World *w, const Entity *e, const Entity *o)
{
    // ref: main+0x9DF0A0: damage + (sudden_death_)stock_activate_point x (the stocks lost; in a timed match falls - KOs)
    s32 lost = 0;
    if (w->rules.enabled) {
        s32 p = o->fighter.port;
        lost = p >= 0 && p < SM_MAX_PORTS ? (s32)w->rules.kos[p] : 0;
    }
    return o->fighter.percent + owp(w, e, "stock_activate_point") * (f32)lost;
}

// ref: main+0x9DA390 / +0x9DA970: INIT_STOCK (the match's stock count, -1 timed), INIT_MINUTES (a timed match's minutes, at least 1), DAMAGE_DIFF_MIN / _MAX from
// param_one_winged_init_stock_damage by either
static void diff_range(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 stock = -1, minutes = -1;
    if (w->rules.enabled) {
        s32 p = e->fighter.port;
        if (p >= 0 && p < SM_MAX_PORTS) stock = (s32)w->rules.stocks[p] + (s32)w->rules.kos[p];
    } else {
        minutes = 2;   // (the recordings' rule set: 2:30, floor(9000 / 3600))
    }
    (void)ult_wk_set_int(x, EI_INIT_STOCK, stock);
    (void)ult_wk_set_int(x, EI_INIT_MINUTES, minutes);
    f32 at = (f32)(stock != -1 ? stock : minutes);
    (void)ult_wk_set_float(x, EFL_DIFF_MIN, vl_lerp(w, e, "param_one_winged_init_stock_damage", 6, "stock", "damage_min", at));
    (void)ult_wk_set_float(x, EFL_DIFF_MAX, vl_lerp(w, e, "param_one_winged_init_stock_damage", 6, "stock", "damage_max", at));
}

// The wing's and the hair's picks outlive status changes: the wing set's reset option is wing_normal, and with the pick made as a plain set_int64 every status
// change put the sets back to them (ult_change_status's status default), so Sephiroth wore the wing from his first status change of the match (the playtest of 2026-12-21,
// sephiroth-fox 1: out by the walk at 422) where the game shows it only in the form. The specializer's pick is kept as the sets' status default too (claim
// ult.edge.owa-wing-vis).
static void set_vis(World *w, Entity *e, const char *set, const char *option)
{
    ult_vis_status_default(w, e, ult_hash40(set), ult_hash40(option), false);
}

// ref: main+0x9DA970 (the vtable slot 7: the fighter's start and its rebirth): everything off, the wing hidden, the hair plain
void ult_edge_owa_reset(World *w, Entity *e)
{
    if (!ult_edge_owa_is(w, e)) return;
    UltExt *x = ult_ext(e);
    static const u32 kOff[] = { EF_ACTIVATED, EF_END_ACTIVATE, EF_HAIR_OFF_REQ, EF_HAIR_OFF_CHANGED, EF_JUMP_PLUS, EF_RESULT_ON, EF_CANNOT_JUMP_PLUS, EF_JUMP_PLUS_ON,
                                EF_FLARE_ON, EF_FLICKER_ON, EF_WING_OFF_REQ, EF_SUDDEN_DEATH, IWF_LIGHT_WEIGHT };
    for (u32 i = 0; i < sizeof kOff / sizeof *kOff; i++) (void)ult_wk_set_flag(x, kOff[i], false);
    (void)ult_wk_set_int(x, EI_BLEND_FRAME, 0);
    (void)ult_wk_set_int(x, EI_BLEND_STATE, -1);
    (void)ult_wk_set_int(x, EI_WING_DELETE_FRAME, 0);
    (void)ult_wk_set_int(x, EI_WING_STATE, -1);
    (void)ult_wk_set_int(x, EI_FLICKER_FRAME, 0);
    (void)ult_wk_set_int(x, EI_UPDATE, 0);
    (void)ult_wk_set_int(x, EI_HAIR, 0);
    set_vis(w, e, "hair", "hair_none");
    set_vis(w, e, "wing", "wing_hide");
    (void)ult_wk_set_float(x, EFL_POWER_MUL, 1.0F);
    (void)ult_wk_set_float(x, EFL_DEACT_POINT, 0.0F);
    (void)ult_wk_set_float(x, EFL_ACT_POINT, 0.0F);
    diff_range(w, e);
}

// ref: main+0x9DE2B0: the wing's states (EI_WING_STATE: 0 show, 1 shown, 2 hidden by request, 3 the end asked, 4 its delete count) and the flare effect's request
static void wing_step(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 st = wint(x, EI_WING_STATE);
    switch (st) {
    case 0:
        set_vis(w, e, "wing", "wing_normal");
        (void)ult_wk_set_int(x, EI_WING_STATE, 1);
        break;
    case 3:
        (void)ult_wk_set_int(x, EI_WING_DELETE_FRAME, (s32)owp(w, e, "deactivate_wing_delete_frame"));
        (void)ult_wk_set_int(x, EI_WING_STATE, 4);
        break;
    case 4:
        if (wint(x, EI_WING_DELETE_FRAME) <= 0) {
            set_vis(w, e, "wing", "wing_hide");
            (void)ult_wk_set_int(x, EI_WING_STATE, -1);
            (void)ult_wk_set_int(x, EI_FLICKER_FRAME, 0);
            (void)ult_wk_set_flag(x, EF_FLICKER_ON, false);
        } else if (!x->stopped) {
            (void)ult_wk_set_int(x, EI_WING_DELETE_FRAME, wint(x, EI_WING_DELETE_FRAME) - 1);
        }
        break;
    default:
        break;
    }
    // the flare effect (the effect scripts 0x106ad49d7f on, 0x1507232964 off): its flag says it is lit; the presentation runs the scripts on its edges (ult_vfx.c)
    st = wint(x, EI_WING_STATE);
    bool lit = flag(x, EF_FLARE_ON), want = st >= 0 && st < 2;
    if (lit != want) (void)ult_wk_set_flag(x, EF_FLARE_ON, want);
    // the hair (main+0x9DE890): hair_wing_on while the form stands
    s32 hair = flag(x, EF_ACTIVATED) ? 1 : 0;
    if (wint(x, EI_HAIR) != hair) {
        (void)ult_wk_set_int(x, EI_HAIR, hair);
        set_vis(w, e, "hair", hair ? "hair_wing_on" : "hair_none");
    }
}

static void activate(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, EF_ACTIVATED, true);
    (void)ult_wk_set_float(x, EFL_ACT_POINT, 0.0F);
    (void)ult_wk_set_int(x, EI_JUMP_MAX_SAVE, x->jump_count_max);
    x->jump_count_max += (s32)owp(w, e, "jump_add_count");
    (void)ult_wk_set_float(x, EFL_POWER_MUL, owp(w, e, "attack_power_mul"));
    (void)ult_wk_set_flag(x, EF_JUMP_PLUS, false);   // (set_one_winged_light_weight_data(fighter, false): the table without the jump's height)
    (void)ult_wk_set_flag(x, IWF_LIGHT_WEIGHT, true);
    (void)ult_wk_set_int(x, EI_BLEND_STATE, 0);
    (void)ult_wk_set_int(x, EI_WING_STATE, 0);
    wing_step(w, e);
    u32 ev[USE_NARGS] = { (u32)SE_ACTIVATE, (u32)(SE_ACTIVATE >> 32) & 0xFF, USE_F_LUA, 0, 0 };
    sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
    ult_call_script_single_cat(w, e, ULT_CAT_SOUND, SND_SCRIPT_ACTIVATE);
    ult_call_script_single_cat(w, e, ULT_CAT_EFFECT, FX_SCRIPT_ACTIVATE);
}

static void deactivate(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, EF_ACTIVATED, false);
    (void)ult_wk_set_float(x, EFL_DEACT_POINT, 0.0F);
    x->jump_count_max = wint(x, EI_JUMP_MAX_SAVE);
    (void)ult_wk_set_float(x, EFL_POWER_MUL, 1.0F);
    (void)ult_wk_set_flag(x, IWF_LIGHT_WEIGHT, false);
    (void)ult_wk_set_flag(x, EF_JUMP_PLUS, false);
    (void)ult_wk_set_int(x, EI_WING_STATE, 3);
    wing_step(w, e);
    u32 ev[USE_NARGS] = { (u32)SE_DEACTIVATE, (u32)(SE_DEACTIVATE >> 32) & 0xFF, USE_F_LUA, 0, 0 };
    sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
    (void)ult_wk_set_int(x, EI_BLEND_FRAME, 0);
    (void)ult_wk_set_int(x, EI_BLEND_STATE, -1);
    (void)ult_wk_set_flag(x, EF_END_ACTIVATE, true);
}

// ref: main+0x9DB070, the specializer's step (each frame of a Sephiroth)
void ult_edge_owa_frame(World *w, Entity *e)
{
    if (!ult_edge_owa_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status == UST_STANDBY || x->status == UST_REBIRTH) {   // (the reset of a new stock: vtable slot 7)
        if (flag(x, EF_ACTIVATED) || flag(x, EF_END_ACTIVATE)) {
            x->jump_count_max = (s32)ult_fp(w, e, "jump_count_max");
            ult_edge_owa_reset(w, e);
        }
        return;
    }
    const bool on = flag(x, EF_ACTIVATED);
    // the threshold: the initial point and the handicap row (0 at handicap 0), then the standing against the opponents while the form is off
    f32 thr = owp(w, e, "activate_point_init") + vl_lerp(w, e, "param_one_winged_activate_point", 9, "handicap", "point", 0.0F);
    (void)ult_wk_set_float(x, EFL_THRESHOLD_DEACT, vl_lerp(w, e, "param_one_winged_deactivate_point", 9, "handicap", "point", 0.0F));
    if (!on) {
        f32 own = score(w, e, e), sum = 0.0F;
        s32 n = 0;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *o = &w->entities[i];
            if (o == e || !entry_body(o) || o->fighter.port == e->fighter.port) continue;
            if (w->rules.enabled && o->fighter.port >= 0 && o->fighter.port < SM_MAX_PORTS && w->rules.out[o->fighter.port]) continue;
            sum += score(w, e, o);
            n++;
        }
        if (n > 0) {
            f32 avg = sum / (f32)n, d = own - avg;
            f32 lo = flt(x, EFL_DIFF_MIN), hi = flt(x, EFL_DIFF_MAX);
            f32 r = (sm_absf(own - avg) - lo) / (hi - lo);
            r = r < 0.0F ? 0.0F : r > 1.0F ? 1.0F : r;
            if (d < 0.0F) thr += (1.0F - r) * owp(w, e, "0x13bf8cc716") + owp(w, e, "0x138381f84f") * r;          // (ahead: a higher threshold)
            else if (d > 0.0F) thr += (1.0F - r) * owp(w, e, "0x1488d13d50") + owp(w, e, "0x14b4dc0209") * r;     // (behind: a lower one)
        }
        (void)ult_wk_set_float(x, EFL_ACT_POINT, e->fighter.percent);
    }
    (void)ult_wk_set_float(x, EFL_THRESHOLD_ACT, thr);
    wing_step(w, e);
    // the checks: from the battle's start (a global the step reads, [g+0xD2]: the wing of sp_edge_owa_fx comes at 219, GO + 2 by the 0x8000 control bit of 217), outside
    // the dead / standby / entry statuses, once a stock. With a countdown the tick is the World's; without one (the trace harness feeds the control: the human port's from
    // GO + 1) the second tick of control. EI_GO_AGE is the engine's own counter in an instance int past Sephiroth's (INT_TERM 0x100000CB).
    s32 age = wint(x, EI_GO_AGE);
    if (x->input_enabled && age < 2) (void)ult_wk_set_int(x, EI_GO_AGE, ++age);
    bool started = w->go_tick ? w->tick >= w->go_tick + 2u : age >= 2;
    if (!started || x->status == UST_DEAD || x->status == UST_ENTRY || flag(x, EF_END_ACTIVATE) || flag(x, EF_RESULT_ON)) return;
    const f32 limit = owp(w, e, "activate_point_upper_limit");
    const bool roulette = x->status == UST_ROULETTE || x->status == UST_ROULETTE_FURAFURA;
    if (!on) {
        if (!roulette && !flag(x, EF_WING_OFF_REQ) && wint(x, EI_WING_STATE) != 2 && thr <= limit && thr <= flt(x, EFL_ACT_POINT)) activate(w, e);
    } else if (thr > limit || roulette || flt(x, EFL_THRESHOLD_DEACT) <= flt(x, EFL_DEACT_POINT)) {
        deactivate(w, e);
    }
}

// A hit landed: what Sephiroth deals with the form on raises its end point (vtable slot 38: x the damage_mul row of his opponent count), what he takes lowers it
// (slot 72, 0x1da9d06c6d 0.2 of it; claim ult.edge.owa-deactivate)
void ult_edge_owa_hit(World *w, Entity *victim, Entity *attacker, f32 dealt, f32 taken)
{
    if (attacker && ult_edge_owa_on(w, attacker) && attacker != victim) {
        s32 n = 0;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *o = &w->entities[i];
            if (o != attacker && entry_body(o) && o->fighter.port != attacker->fighter.port) n++;
        }
        f32 rate = 0.0F;
        for (u32 r = 0; r < 7; r++)
            if ((s32)ult_vl_at(w, attacker, "param_one_winged_deactivate_point_damage_mul", r, "num") == n) { rate = ult_vl_at(w, attacker, "param_one_winged_deactivate_point_damage_mul", r, "rate"); break; }
        UltExt *x = ult_ext(attacker);
        (void)ult_wk_set_float(x, EFL_DEACT_POINT, flt(x, EFL_DEACT_POINT) + dealt * rate);
    }
    if (ult_edge_owa_on(w, victim)) {
        UltExt *x = ult_ext(victim);
        (void)ult_wk_set_float(x, EFL_DEACT_POINT, flt(x, EFL_DEACT_POINT) - owp(w, victim, "0x1da9d06c6d") * taken);
    }
}

// His attacks' power with the form on (ATTACK_POWER_MUL: every attack_power_mul_param category, his weapons' too), 1 otherwise
f32 ult_edge_owa_power(const World *w, const Entity *e)
{
    return ult_edge_owa_on(w, e) ? flt(ult_cext(e), EFL_POWER_MUL) : 1.0F;
}

// The light weight table (set_one_winged_light_weight_data): the factor on the fighter_param `h` while the form stands. The game's table lists walk_accel_mul
// twice (main+0x9DEC38 / +0x9DEC40, both x walk_accel_mul 1.15) and both rows apply: 1.3225 on it (claim ult.edge.owa-light-weight).
f32 ult_edge_owa_fp_mul(const World *w, const Entity *e, u64 h)
{
    static u64 hk[14];
    static const char *const kFp[14] = { "walk_accel_mul", "walk_accel_add", "walk_speed_max", "ground_brake", "dash_speed", "run_accel_mul", "run_accel_add",
                                         "run_speed_max", "air_accel_x_mul", "air_accel_x_add", "air_speed_x_stable", "air_brake_x", "air_accel_y", "air_speed_y_stable" };
    static const char *const kMul[14] = { "walk_accel_mul", "walk_accel_add", "walk_speed_max_mul", "walk_brake_mul", "dash_speed_mul", "run_accel_mul", "run_accel_add",
                                          "run_speed_max_mul", "air_accel_x_mul", "air_accel_x_add", "air_speed_x_stable_mul", "air_brake_x_mul", "air_accel_y_mul",
                                          "air_speed_y_stable_mul" };
    if (!hk[0])
        for (u32 i = 0; i < 14; i++) hk[i] = ult_hash40(kFp[i]);
    if (!flag(ult_cext(e), IWF_LIGHT_WEIGHT)) return 1.0F;
    for (u32 i = 0; i < 14; i++)
        if (hk[i] == h) {
            f32 m = owp(w, e, kMul[i]);
            return i == 0 ? m * m : m;   // (walk_accel_mul's two rows both apply: sp_edge_owa_move 302, 0.075037 = 0.08 x 1.15 x 1.15 x 0.4918 + 0.02 x 1.15)
        }
    return 1.0F;
}

// The extra jump's launch (set_one_winged_light_weight_data(fighter, true) from JUMP_AERIAL's pre at the last jump): jump_aerial_speed_y x
// (g / 2 + sqrt(2 m h / g) g) / (g / 2 + sqrt(2 h / g) g), h = jump_aerial_y, g = air_accel_y (as the table then reads it, 1.03 x), m = jump_height_mul: 2.764 x 0.92352 =
// 2.5525 (sp_edge_owa_move 480, 663). The next jump's first air jump has the plain 2.764 (611): the landing clears JUMP_PLUS (ult_edge_owa_status_change); the factor is
// also taken for the last air jump only (as the pre sees it, before the jump is counted: jump_count == jump_count_max - 1; the flag is set only by the interpreted pre;
// claim ult.edge.owa-jump).
f32 ult_edge_owa_jump_mul(const World *w, const Entity *e)
{
    if (!ult_edge_owa_on(w, e) || !flag(ult_cext(e), EF_JUMP_PLUS) || ult_cext(e)->jump_count + 1 < ult_cext(e)->jump_count_max) return 1.0F;
    f32 g = ult_fp(w, e, "air_accel_y"), h = ult_fp(w, e, "jump_aerial_y"), m = owp(w, e, "jump_height_mul");
    f32 a = g * 0.5F + sm_sqrtf((h + h) / g) * g, b = g * 0.5F + sm_sqrtf((m * h + m * h) / g) * g;
    return a > 0.0F ? b / a : 1.0F;
}

// FighterSpecializer_Edge::set_one_winged_light_weight_data(fighter, jump): JUMP_PLUS = jump, the table (re)installed
void ult_edge_owa_set_light_weight(World *w, Entity *e, bool jump)
{
    if (!ult_edge_owa_is(w, e)) return;
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, EF_JUMP_PLUS, jump);
    (void)ult_wk_set_flag(x, IWF_LIGHT_WEIGHT, true);
}

// The fighter vtable's slot 43 (main+0x9E0210), run as the new status begins: in any status but JUMP_AERIAL it lowers ONE_WINGED_CANNOT_JUMP_PLUS and _JUMP_PLUS_ON,
// and on the ground with the wing and JUMP_PLUS on it puts the table back without the jump (set_one_winged_light_weight_data(fighter, false)). The lua's own writers
// are JUMP_AERIAL's pre (CANNOT on before a jump that is not the last), the jump_aerial_front / _back game scripts (off at frame 30) and the loop (JUMP_PLUS_ON with the
// terms); its fn_2770 shuts CONT_JUMP_AERIAL / _BUTTON while CANNOT stands. So an air attack (or a fall) out of an early air jump has the extra jump: at the back air's
// cancel in sp_edge_owa_move 663 (claim ult.edge.owa-status-change).
void ult_edge_owa_status_change(World *w, Entity *e)
{
    if (!ult_edge_owa_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status == UST_JUMP_AERIAL) return;
    if (flag(x, EF_ACTIVATED) && flag(x, EF_JUMP_PLUS) && e->situation == SM_GROUND) ult_edge_owa_set_light_weight(w, e, false);
    (void)ult_wk_set_flag(x, EF_CANNOT_JUMP_PLUS, false);
    (void)ult_wk_set_flag(x, EF_JUMP_PLUS_ON, false);
}
