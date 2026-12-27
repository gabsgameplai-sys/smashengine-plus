// ult_slow_dodge.c — wave 37f rules that live in the game's C++ beside the status code (research/ultimate/status_interpreter.md section 53f).
#include <stdio.h>
#include <string.h>

#include "ult_article.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_hash.h"
#include "ult_work.h"
#include "ult_fxreq.h"
#include "ult_sound.h"
#include "sm_slow.h"
#include "sm_xhit.h"

// A hit a slow-time dodge takes instead of a damage (Bayonetta's Bat Within, Mythra's Foresight): she takes half of it as a bare hit (the log has the hit with no attacker, hitbox or
// hurtbox, and no damage event; the probe marks it no-reaction), nobody stops, and the contact opens the jostle's ignore window on both sides (the pushes stay 0: sp_bayonetta_wtdodge 352,
// sp_elight_fs_spot4 351: Fox's jab 1.8 x 1.2 / 2 = 1.134 in both)
static void slowdodge_take(World *w, Entity *e, Entity *atk, f32 taken, s8 ev_atk)
{
    UltExt *x = ult_ext(e);
    f32 half = taken * 0.5F;
    e->fighter.percent += half;
    HitEvent *nev = NULL;
    for (u32 i = 0; i < w->hitlog.n && !nev; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].attacker == ev_atk && w->hitlog.ev[i].victim == (s8)entity_index(w, e)) nev = &w->hitlog.ev[i];
    if (!nev) nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
    if (nev) {
        nev->attacker = -1;
        nev->hitbox = -1;
        nev->other = -1;
        nev->damage = half;
        nev->source = SM_HSRC_THROW;
    }
    x->jostle_ignore = (s32)ult_cp(w, e, "hit_stop_invalid_jostle_frame");
    // (another game's attacker has no Ultimate extension or parameters: its game keeps its own jostle; FUZZ-FIX-B, Melee Mario on Bayonetta's dodge)
    if (atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE) ult_ext(atk)->jostle_ignore = (s32)ult_cp(w, atk, "hit_stop_invalid_jostle_frame");
}

// The fighter a slow-time dodge slows for a hit by `atk`: the attacker itself, or a weapon's owner within `dist` of her (param batwithin_slow_distance / foresight_target_slow_distance 60;
// ref: main+0x825080 and main+0xA2CBF0 read them for a weapon's owner; unrecorded, the far laser of sp_bayonetta_wtlaser354 slows nobody)
static Entity *slow_target(World *w, const Entity *e, Entity *atk, f32 dist)
{
    if (atk->kind == SM_KIND_FIGHTER) return atk;
    Entity *own = atk->kind == SM_KIND_ARTICLE ? (Entity *)world_entity(w, atk->art.spawner) : NULL;
    if (!own || own->kind != SM_KIND_FIGHTER || own == e) return NULL;
    f32 dx = own->posture.pos.x - e->posture.pos.x, dy = own->posture.pos.y - e->posture.pos.y;
    return dx * dx + dy * dy <= dist * dist ? own : NULL;
}

// Bayonetta's Bat Within by a dodge (claim ult.bayonetta.dodge-bat; sp_bayonetta_wtdodge / _wtdodge2): a hit that meets her in a dodge (ESCAPE, ESCAPE_F, ESCAPE_B, ESCAPE_AIR) before the
// dodge's intangible frames is not a damage (slowdodge_take): she enters BATWITHIN (482; the interpreted status plays escape_batwithin, intangible), while the attacker creeps at
// 1/batwithin_slow_rate (6) for batwithin_slow_time (25) frames, whatever its percent (ref: main+0x8248a0 passes them to main+0x825080 without the percent term; sp_bayonetta_wtx_dodgepct:
// Fox at 100% creeps 25 ticks as at 0%; claim ult.bayonetta.witch-time-duration). Returns true when the hit was taken that way (the caller returns).
bool ult_bayo_batwithin_hit(World *w, Entity *e, Entity *atk, f32 taken, s8 ev_atk)
{
    UltExt *x = ult_ext(e);
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "bayonetta")) return false;
    if (x->status != UST_ESCAPE && x->status != UST_ESCAPE_F && x->status != UST_ESCAPE_B && x->status != UST_ESCAPE_AIR) return false;
    bool ok;
    u32 bw = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_KIND_BATWITHIN", &ok);
    if (!ok || !ult_lua_has(w, e, (s32)bw)) return false;
    slowdodge_take(w, e, atk, taken, ev_atk);
    // a weapon that met her so flies on (it stays out of the hit's outcome) at 0.7 of its power from the next record: Fox's laser 2.0 -> 1.4 and on to its range's end (sp_bayonetta_wtlaser354 358 .. 371; claim ult.bayonetta.dodge-bat-article)
    if (atk->kind == SM_KIND_ARTICLE && atk->game == SM_GAME_ULTIMATE) {
        atk->art.outcome &= (u8)~SM_AOUT_HIT;
        ult_art(atk)->hit_victim = -1;
        ult_art(atk)->power_mul *= 0.7F;
    }
    Entity *tgt = slow_target(w, e, atk, ult_vl(w, e, "param_private", "batwithin_slow_distance"));
    if (tgt) ult_slow_set(w, tgt, (s32)ult_vl(w, e, "param_private", "batwithin_slow_rate"), (s32)ult_vl(w, e, "param_private", "batwithin_slow_time"));
    ult_change_status(w, e, (s32)bw);
    x->no_jostle = 1;   // BATWITHIN's init_settings passes jostle 0 (the lifted pre); the pushes stay 0 to the status' end (sp_bayonetta_wtdodge 380 .. 395)
    return true;
}

// Bayonetta's Witch Time by the stance (down B, SPECIAL_LW 479; claim ult.bayonetta.witch-search): the stance's game script raises SPECIAL_LW_FLAG_WITCH_TIME at frame 8 and a SEARCH box
// (kind ATTACK, size 11.5 at (-2, 10) from the origin) until frame 28. An enemy attack box (a fighter's or a weapon's) that comes within the search's sphere activates it, on the record
// the box first stands: she is intangible for 60 more ticks (the timed XLU, shown as body.timed 2 from the activation record to 61 records later), and everybody the box belongs to
// creeps at 1/8 for the slow time's frames (90 at the first use and 0%: wt_success) while she creeps at 1/8 for the first 22 (sp_bayonetta_wt40_smash 364 .. 454, _dsmash, _air; a weapon\'s box slows nobody).
#define WT_SEARCH_R 11.5F
#define WT_SEARCH_DX (-2.0F)
#define WT_SEARCH_DY 10.0F
#define WT_XLU_TICKS 61

static bool wt_ids(u32 *xlu, u32 *flag)
{
    static u32 s_xlu, s_flag;
    static bool s_init, s_ok;
    if (!s_init) {
        bool a, b;
        s_xlu = ult_lua_cval("FIGHTER_BAYONETTA_INSTANCE_WORK_ID_INT_WITCH_TIME_XLU_FRAME", &a);
        s_flag = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_WORK_ID_SPECIAL_LW_FLAG_WITCH_TIME", &b);
        s_ok = a && b;
        s_init = true;
    }
    *xlu = s_xlu;
    *flag = s_flag;
    return s_ok;
}

// Witch Time's slow time (claim ult.bayonetta.witch-time-duration). Her instance float SPECIAL_LW_SLOW_TIME (0x4E) starts at param_special_lw base_slow_frame_max (90; ref: main+0x822DF0);
// the stance's init (interpreted: the lifted SPECIAL_LW init) copies it to the status float WITCH_TIME_SLOW_TIME and takes base_slow_frame_used_cost (60) off it, down to
// base_slow_frame_min (22); a success takes base_slow_frame_success_cost (40) more, down to the same floor (ref: main+0x826BB8). Each frame outside the stance and while no Witch Time of hers
// runs (instance flag WITCH_TIME, 0x200000E7) it grows by recover_slow_frame (0.04) up to the max (ref: main+0x8237D4 .. 0x823860). The slow on the attacker is
// min(int(base x slow_frame_mul + percent x damage_slow_rate_frame), slow_frame_max) frames at 1/slow_rate, the base the status float (less 0x1f3421e7d7 = 30, floored at 22, for a weapon's
// box; ref: main+0x826270 .. 0x826394, main+0x825618 .. 0x825650: the attacker's percent). sp_bayonetta_wtx_pct: Fox at 100% creeps 120 ticks; sp_bayonetta_wtx_stale: the second use 23.
#define WT_IW_SLOW_TIME 0x4Eu
#define WT_IW_FRAME 0x4Du       // FLOAT_WITCH_TIME_FRAME: the longest slow of this Witch Time
#define WT_IW_CUR_FRAME 0x4Cu   // FLOAT_WITCH_TIME_CUR_FRAME: the frames since it began
#define WT_IW_FLAG 0x200000E7u  // FLAG_WITCH_TIME: on from a success until WITCH_TIME_FRAME frames have run

static f32 wt_p(const World *w, const Entity *e, const char *name) { return ult_vl(w, e, "param_special_lw", name); }

// --- Witch Time's effects and sounds (claim ult.bayonetta.witch-time-fx) ---------------------------------------------------------------------------------------------------------------
// Her C++ asks them, not her scripts (the Eden effect and sound logs of sp_bayonetta_wt40_smash, _air, _pct, _wtx_stale). On the success's record T: on the attacker's bust, follow
// bayonetta_witchtime_slow (size the attacker's effect_scale: Fox 0.9) and bayonetta_witchtime_clock (size 1); on her top at (0, 12, 0), follow bayonetta_witchtime_slow, _start and
// _clock; her sounds se_bayonetta_special_l01, _l02 and the voice vc_bayonetta_special_l04 (_l03 when the attacker is in the air: _wt40_air 371). At T + 31 her slow and clock end and
// bayonetta_witchtime_end follows her top at (0, 12, 0); at T + the slow's length + 2 the attacker's two end and she plays se_bayonetta_special_l04 (455 for 90 frames, 485 for
// Fox at 100% and 120, 542 for 23; an attacker's end before T + 31 ends hers then too). The screen's darkening is the presentation's (ult_bayo_witch_screen).
// A fighter of another game has no Ultimate joints or package: its two are asked on her at its body's middle, in her units, moved there each record
// (divergence ult.bayonetta.witch-time-fx-xgame). Work ints of the sim's own (Bayonetta's lua ids end at 0x100000E8):
#define WTFX_T_ID 0x100000E9u     // the success's record + 1 (0: none)
#define WTFX_VIC_ID 0x100000EAu   // the attacker it slowed: entity index + 1 (0: none, a weapon's)
#define WTFX_LEN_ID 0x100000EBu   // the attacker's slow, frames
#define WTFX_DONE_ID 0x100000ECu  // which ends were asked: 1 hers, 2 the attacker's
#define WTFX_SELF_END 31
#define WTFX_VIC_END 2

static u32 wtfx_handle(u32 t, u32 k) { return 0x40000000u | (t & 0xFFFFFu) << 3 | k; }

// A request with the requester's own handle for it (UFX_F_TAG) and, for the attacker's, Bayonetta's package (UFX_F_PKG)
static void wtfx_req(World *w, const Entity *on, u32 flags, const char *eff, const char *joint, Vec3 off, f32 scale, u32 handle, s32 pkg_kind)
{
    u32 ev[UFX_NARGS + 2];
    memset(ev, 0, sizeof ev);
    const u64 h = ult_hash40(eff), j = joint ? ult_hash40(joint) : 0;
    ev[0] = UFX_REQ | (flags | UFX_F_TAG | (pkg_kind >= 0 ? UFX_F_PKG : 0)) << 8;
    ev[1] = (u32)h, ev[2] = (u32)(h >> 32) & 0xFF, ev[3] = (u32)j, ev[4] = (u32)(j >> 32) & 0xFF;
    memcpy(&ev[5], &off.x, 4), memcpy(&ev[6], &off.y, 4), memcpy(&ev[7], &off.z, 4), memcpy(&ev[11], &scale, 4);
    ev[UFX_NARGS] = handle, ev[UFX_NARGS + 1] = (u32)pkg_kind;
    sim_emit(w, on, ULT_EV_FX, ev, pkg_kind >= 0 ? UFX_NARGS + 2 : UFX_NARGS + 1);
}

static void wtfx_handle_op(World *w, const Entity *on, u32 op, u32 handle, Vec3 v)
{
    u32 ev[UFX_NARGS];
    memset(ev, 0, sizeof ev);
    ev[0] = op, ev[1] = handle;
    memcpy(&ev[5], &v.x, 4), memcpy(&ev[6], &v.y, 4), memcpy(&ev[7], &v.z, 4);
    sim_emit(w, on, ULT_EV_FX, ev, UFX_NARGS);
}

static void wtfx_se(World *w, const Entity *on, const char *label, bool stop)
{
    const u64 h = ult_hash40(label);
    u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
    sim_emit(w, on, stop ? ULT_EV_SE_STOP : ULT_EV_SE, ev, stop ? 3 : USE_NARGS);
}

// A foreign fighter's middle (its live hurtboxes, else 8 of its units over its place), in `to`'s units
static Vec3 wtfx_middle(const World *w, const Entity *v, const Entity *to)
{
    Vec3 c = v3(0.0F, 0.0F, 0.0F);
    u32 n = 0;
    for (u32 i = 0; i < v->hit.body.nhurt && i < SM_HURTBOXES; i++) {
        if (v->hit.hurt[i].state == SM_HURT_NONE) continue;
        c.x += v->hit.hurt[i].pos.x, c.y += v->hit.hurt[i].pos.y, n++;
    }
    if (n) c.x /= (f32)n, c.y /= (f32)n;
    else c = v3(v->posture.pos.x, v->posture.pos.y + 8.0F, 0.0F);
    const f32 k = xg_unit_ratio(w, v, to);
    return v3(c.x * k, c.y * k, 0.0F);
}

static const Entity *wtfx_victim(const World *w, const UltExt *x)
{
    s32 vi = 0;
    if (!ult_wk_get_int(x, WTFX_VIC_ID, &vi) || vi <= 0 || vi > w->nentities) return NULL;
    const Entity *v = &w->entities[vi - 1];
    return v->kind == SM_KIND_FIGHTER ? v : NULL;
}

static void wtfx_end_self(World *w, Entity *e, UltExt *x, u32 t0)
{
    const Vec3 z = v3(0.0F, 0.0F, 0.0F);
    wtfx_handle_op(w, e, UFX_KILL_HANDLE, wtfx_handle(t0, 3), z);
    wtfx_handle_op(w, e, UFX_KILL_HANDLE, wtfx_handle(t0, 5), z);
    wtfx_req(w, e, UFX_F_FOLLOW, "bayonetta_witchtime_end", "top", v3(0.0F, 12.0F, 0.0F), 1.0F, wtfx_handle(t0, 6), -1);
    s32 d = 0;
    (void)ult_wk_get_int(x, WTFX_DONE_ID, &d);
    (void)ult_wk_set_int(x, WTFX_DONE_ID, d | 1);
}

static void wtfx_end_victim(World *w, Entity *e, UltExt *x, u32 t0)
{
    const Entity *v = wtfx_victim(w, x);
    const Vec3 z = v3(0.0F, 0.0F, 0.0F);
    if (v) {
        const Entity *on = v->game == SM_GAME_ULTIMATE ? v : e;
        wtfx_handle_op(w, on, UFX_KILL_HANDLE | UFX_F_SOFT << 8, wtfx_handle(t0, 1), z);   // (its flames already out burn down: 458 in the Eden frames)
        wtfx_handle_op(w, on, UFX_KILL_HANDLE, wtfx_handle(t0, 2), z);
    }
    wtfx_se(w, e, "se_bayonetta_special_l02", true);   // (the clock's tone ends with the slow)
    wtfx_se(w, e, "se_bayonetta_special_l04", false);
    s32 d = 0;
    (void)ult_wk_get_int(x, WTFX_DONE_ID, &d);
    (void)ult_wk_set_int(x, WTFX_DONE_ID, d | 2);
}

static void wtfx_start(World *w, Entity *e, const Entity *atk, s32 len)
{
    UltExt *x = ult_ext(e);
    s32 t1 = 0, d = 3;
    if (ult_wk_get_int(x, WTFX_T_ID, &t1) && t1 > 0) {   // (a new success while the last one's run: its ends first)
        (void)ult_wk_get_int(x, WTFX_DONE_ID, &d);
        if (!(d & 2)) wtfx_end_victim(w, e, x, (u32)t1 - 1u);
        if (!(d & 1)) wtfx_end_self(w, e, x, (u32)t1 - 1u);
    }
    const u32 t0 = (u32)w->tick;
    (void)ult_wk_set_int(x, WTFX_T_ID, (s32)t0 + 1);
    (void)ult_wk_set_int(x, WTFX_VIC_ID, atk ? entity_index(w, atk) + 1 : 0);
    (void)ult_wk_set_int(x, WTFX_LEN_ID, len);
    (void)ult_wk_set_int(x, WTFX_DONE_ID, atk ? 0 : 2);
    const Vec3 z = v3(0.0F, 0.0F, 0.0F), top = v3(0.0F, 12.0F, 0.0F);
    const s32 kind = ult_char(w, e)->base.kind;
    if (atk && atk->game == SM_GAME_ULTIMATE) {
        f32 sc = ult_fp_raw(w, atk, "effect_scale");
        if (!(sc > 0.0F)) sc = 1.0F;
        wtfx_req(w, atk, UFX_F_FOLLOW, "bayonetta_witchtime_slow", "bust", z, sc, wtfx_handle(t0, 1), kind);
        wtfx_req(w, atk, UFX_F_FOLLOW, "bayonetta_witchtime_clock", "bust", z, 1.0F, wtfx_handle(t0, 2), kind);
    } else if (atk) {
        const Vec3 m = wtfx_middle(w, atk, e);
        wtfx_req(w, e, UFX_F_WORLD, "bayonetta_witchtime_slow", NULL, m, 1.0F, wtfx_handle(t0, 1), -1);
        wtfx_req(w, e, UFX_F_WORLD, "bayonetta_witchtime_clock", NULL, m, 1.0F, wtfx_handle(t0, 2), -1);
    }
    wtfx_req(w, e, UFX_F_FOLLOW, "bayonetta_witchtime_slow", "top", top, 1.0F, wtfx_handle(t0, 3), -1);
    wtfx_req(w, e, UFX_F_FOLLOW, "bayonetta_witchtime_start", "top", top, 1.0F, wtfx_handle(t0, 4), -1);
    wtfx_req(w, e, UFX_F_FOLLOW, "bayonetta_witchtime_clock", "top", top, 1.0F, wtfx_handle(t0, 5), -1);
    wtfx_se(w, e, "se_bayonetta_special_l01", false);
    wtfx_se(w, e, "se_bayonetta_special_l02", false);
    wtfx_se(w, e, atk && atk->situation == SM_AIR ? "vc_bayonetta_special_l03" : "vc_bayonetta_special_l04", false);
}

// Each record of hers: the ends by their records, a foreign attacker's two moved to it
static void wtfx_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 t1 = 0, d = 3, len = 0;
    if (!ult_wk_get_int(x, WTFX_T_ID, &t1) || t1 <= 0 || !ult_wk_get_int(x, WTFX_DONE_ID, &d) || d == 3) return;
    (void)ult_wk_get_int(x, WTFX_LEN_ID, &len);
    const u32 t0 = (u32)t1 - 1u;
    const s32 age = (s32)(w->tick - t0);
    const bool vic_end = !(d & 2) && age >= len + WTFX_VIC_END;
    if (vic_end) wtfx_end_victim(w, e, x, t0);
    if (!(d & 1) && (age >= WTFX_SELF_END || vic_end)) wtfx_end_self(w, e, x, t0);
    const Entity *v = wtfx_victim(w, x);
    if (!vic_end && !(d & 2) && v && v->game != SM_GAME_ULTIMATE) {
        const Vec3 m = wtfx_middle(w, v, e);
        wtfx_handle_op(w, e, UFX_SET_POS, wtfx_handle(t0, 1), m);
        wtfx_handle_op(w, e, UFX_SET_POS, wtfx_handle(t0, 2), m);
    }
}

// The screen's darkening (presentation): 0 .. 1, its 4-frame fades (param_special_lw screen_effect_fade_frame) from the success's next record to the attacker's end
// (the Eden frames of sp_bayonetta_wt40_smash: the stage and background darken from 364 to 368 and light again from 456)
f32 ult_bayo_witch_screen(const World *w)
{
    f32 best = 0.0F;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || strcmp(ult_char(w, e)->base.name, "bayonetta")) continue;
        const UltExt *x = ult_cext(e);
        s32 t1 = 0, len = 0, vi = 0;
        if (!ult_wk_get_int(x, WTFX_T_ID, &t1) || t1 <= 0 || !ult_wk_get_int(x, WTFX_VIC_ID, &vi) || vi <= 0) continue;
        (void)ult_wk_get_int(x, WTFX_LEN_ID, &len);
        f32 fade = wt_p(w, e, "screen_effect_fade_frame");
        if (!(fade > 0.0F)) fade = 4.0F;
        const f32 age = (f32)(s64)(w->tick - ((u64)t1 - 1u));
        f32 a = age / fade;
        if (a > 1.0F) a = 1.0F;
        const f32 out = ((f32)(len + WTFX_VIC_END) + fade - age) / fade;
        if (out < a) a = out;
        if (a > best) best = a;
    }
    return best;
}

void ult_bayo_witch_frame(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "bayonetta")) return;
    UltExt *x = ult_ext(e);
    const f32 mx = wt_p(w, e, "base_slow_frame_max");
    f32 st = 0.0F;
    if (!ult_wk_written(x, WT_IW_SLOW_TIME)) (void)ult_wk_set_float(x, WT_IW_SLOW_TIME, mx);   // (the fighter's start)
    bool on = false;
    if (ult_wk_get_flag(x, WT_IW_FLAG, &on) && on) {
        f32 cur = 0.0F, fr = 0.0F;
        (void)ult_wk_get_float(x, WT_IW_CUR_FRAME, &cur);
        (void)ult_wk_get_float(x, WT_IW_FRAME, &fr);
        cur += 1.0F;
        (void)ult_wk_set_float(x, WT_IW_CUR_FRAME, cur);
        if (cur >= fr) (void)ult_wk_set_flag(x, WT_IW_FLAG, false);
        return;
    }
    if (x->status == UST_SPECIAL_LW || !ult_wk_get_float(x, WT_IW_SLOW_TIME, &st) || st >= mx) return;
    st += wt_p(w, e, "recover_slow_frame");
    (void)ult_wk_set_float(x, WT_IW_SLOW_TIME, st > mx ? mx : st);
}

// The stance's success: the slow time's cost, and the slow's length on a fighter with that percent (0 for none)
static s32 wt_success(World *w, Entity *e, const Entity *tgt, bool weapon)
{
    UltExt *x = ult_ext(e);
    bool ok;
    f32 base = 0.0F, st = 0.0F;
    const u32 sw = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_WORK_ID_SPECIAL_LW_FLOAT_WITCH_TIME_SLOW_TIME", &ok);
    if (!ok || !ult_wk_get_float(x, sw, &base)) base = wt_p(w, e, "base_slow_frame_max");
    const f32 lo = wt_p(w, e, "base_slow_frame_min");
    if (weapon) {
        base -= (f32)(s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), 0x1f3421e7d7ull);
        if (base < lo) base = lo;
    }
    (void)ult_wk_get_float(x, WT_IW_SLOW_TIME, &st);
    st -= wt_p(w, e, "base_slow_frame_success_cost");
    (void)ult_wk_set_float(x, WT_IW_SLOW_TIME, st < lo ? lo : st);
    if (!tgt) return 0;
    const s32 b = (s32)(base * wt_p(w, e, "slow_frame_mul"));
    const s32 len = (s32)(tgt->fighter.percent * wt_p(w, e, "damage_slow_rate_frame") + (f32)b);
    const s32 mx = (s32)wt_p(w, e, "slow_frame_max");
    return len < mx ? len : mx;
}

bool ult_bayo_witch_xlu(const World *w, const Entity *e)
{
    u32 xi, fl;
    s32 left = 0;
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "bayonetta") || !wt_ids(&xi, &fl)) return false;
    return ult_wk_get_int(ult_cext(e), xi, &left) && left > 0;
}

void ult_bayo_witch_search(World *w, Entity *e)
{
    ult_elight_foresight_frame(w, e);
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "bayonetta")) return;
    ult_bayo_witch_frame(w, e);
    wtfx_tick(w, e);
    UltExt *x = ult_ext(e);
    u32 s_xlu, s_flag;
    if (!wt_ids(&s_xlu, &s_flag)) return;
    s32 left = 0;
    if (ult_wk_get_int(x, s_xlu, &left) && left > 0) {   // (the timed XLU runs out 61 records after the activation)
        if (--left == 0) e->hit.body.timed = SM_HURT_NORMAL;
        (void)ult_wk_set_int(x, s_xlu, left);
        return;
    }
    bool on = false;
    if (x->status != UST_SPECIAL_LW || !ult_wk_get_flag(x, s_flag, &on) || !on) return;
    Vec3 c = v3(e->posture.pos.x + WT_SEARCH_DX, e->posture.pos.y + WT_SEARCH_DY, 0.0F);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        // A fighter of another game (cross-game play): its live boxes as the boundary describes them meet the sphere; it creeps by its World's wait between its frames
        // (Fighter.xslow, world_step), at the same rate and length (claim ult.bayonetta.witch-time-xgame)
        if (o != e && o->game != SM_GAME_ULTIMATE && o->kind == SM_KIND_FIGHTER && entity_live(o) && o->fighter.port != e->fighter.port &&
            xg_meets_sphere(w, o, e, c, WT_SEARCH_R)) {
            (void)ult_wk_set_int(x, s_xlu, WT_XLU_TICKS);
            e->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);
            ult_slow_set(w, e, (s32)wt_p(w, e, "slow_rate"), (s32)wt_p(w, e, "self_slow_frame"));
            const s32 len = wt_success(w, e, o, false);
            sm_slow_set(&((Entity *)o)->fighter.xslow, (u8)wt_p(w, e, "slow_rate"), len);
            wtfx_start(w, e, o, len);
            (void)ult_wk_set_float(x, WT_IW_FRAME, (f32)len);
            (void)ult_wk_set_float(x, WT_IW_CUR_FRAME, 0.0F);
            (void)ult_wk_set_flag(x, WT_IW_FLAG, len > 0);
            return;
        }
        if (o == e || o->game != SM_GAME_ULTIMATE || (o->kind != SM_KIND_FIGHTER && o->kind != SM_KIND_ARTICLE)) continue;
        const Entity *own = o->kind == SM_KIND_ARTICLE ? world_entity(w, o->art.spawner) : o;
        if (!own || own == e || own->kind != SM_KIND_FIGHTER || own->fighter.port == e->fighter.port) continue;
        for (u32 h = 0; h < SM_HITBOXES; h++) {
            const Hitbox *hb = &o->hit.hb[h];
            if (hb->state == SM_HB_OFF) continue;
            f32 dx = hb->pos.x - c.x, dy = hb->pos.y - c.y;
            f32 r = WT_SEARCH_R + hb->radius;
            if (dx * dx + dy * dy > r * r) continue;
            // the activation record
            (void)ult_wk_set_int(x, s_xlu, WT_XLU_TICKS);
            e->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);
            ult_slow_set(w, e, (s32)wt_p(w, e, "slow_rate"), (s32)wt_p(w, e, "self_slow_frame"));
            s32 len = 0;
            if (o->kind == SM_KIND_ARTICLE) {   // a weapon: nobody creeps (Fox goes on), the weapon shows her as its owner and carries 0.7 of its power (Fox's laser 2.0 -> 1.4, sp_bayonetta_wt40_laser 357 .. 359)
                Entity *ao = (Entity *)o;
                ao->art.credit = entity_handle(w, e);
                ult_art(ao)->power_mul *= 0.7F;
                (void)wt_success(w, e, NULL, true);
                wtfx_start(w, e, NULL, 0);   // (her own effects and sounds: tier 4, no weapon success in the logs)
            } else {
                len = wt_success(w, e, own, false);
                ult_slow_set(w, (Entity *)own, (s32)wt_p(w, e, "slow_rate"), len);
                ult_hit_record_contact((Entity *)o, h, (s8)entity_index(w, e));
                wtfx_start(w, e, own, len);
            }
            (void)ult_wk_set_float(x, WT_IW_FRAME, (f32)len);
            (void)ult_wk_set_float(x, WT_IW_CUR_FRAME, 0.0F);
            (void)ult_wk_set_flag(x, WT_IW_FLAG, len > 0);
            return;
        }
    }
}

// --- Mythra's Foresight (claim ult.elight.foresight) ---------------------------------------------------------------------------------------------------------------------------------------
// ref: main+0xA28DD0 (her frame), main+0xA294D0 (a status change), main+0xA2CBF0 (the success). A hit that meets her in a dodge (ESCAPE, ESCAPE_F, ESCAPE_B, ESCAPE_AIR) up to the dodge's
// frame foresight_escape[_f|_b|_air|_air_slide]_pre_frame (5, 5, 6, 4, 3: the frame before its intangibility) is not a damage (slowdodge_take: half of it as a bare hit,
// sp_elight_fs_spot4 351 and _spot5 352, Fox's jab 1.134): she restarts the dodge with instance flag FORESIGHT_SUCCESS on (her interpreted mains then play escape_foresight and its
// kin), intangible for the row's pre_xlu_frame (30) records (instance int FORESIGHT_FRAME counting down: records 351 .. 380), while the attacker creeps at
// 1/foresight_target_slow_rate (10) for foresight_target_pre_slow_frame (36) frames whatever its percent (352 .. 387 in both _spot4 and _spot4p, Fox at 0% and 100%). When her
// intangibility ends, FORESIGHT_REUSE counts foresight_disable_frame (30) frames in which a new dodge has no Foresight (FLAG_FORESIGHT_DISABLE). The post window
// (foresight_escape_*_post_frame 0) is shut in 13.0.2; a weapon's owner is slowed within foresight_target_slow_distance (60) of her (unrecorded); the air dodge's push is not modelled.
#define FS_FRAME 0x100000C2u     // FIGHTER_ELIGHT_INSTANCE_WORK_ID_INT_FORESIGHT_FRAME
#define FS_REUSE 0x100000C5u     // INT_FORESIGHT_REUSE
#define FS_SUCCESS 0x200000E3u   // FLAG_FORESIGHT_SUCCESS
#define FS_DISABLE 0x200000E4u   // FLAG_FORESIGHT_DISABLE

static bool is_elight(const World *w, const Entity *e) { return e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "elight"); }

// The dodge's row name in param_private (foresight_<row>_pre_frame ...), NULL outside a dodge
static const char *fs_row(const UltExt *x)
{
    switch (x->status) {
    case UST_ESCAPE: return "escape";
    case UST_ESCAPE_F: return "escape_f";
    case UST_ESCAPE_B: return "escape_b";
    case UST_ESCAPE_AIR: {
        bool ok, slide = false;
        const u32 id = ult_lua_cval("FIGHTER_STATUS_ESCAPE_AIR_FLAG_SLIDE", &ok);
        if (ok) (void)ult_wk_get_flag(x, id, &slide);
        return slide ? "escape_air_slide" : "escape_air";
    }
    default: return NULL;
    }
}

static f32 fs_p(const World *w, const Entity *e, const char *row, const char *what)
{
    char name[64];
    snprintf(name, sizeof name, "foresight_%s_%s", row, what);
    return ult_vl(w, e, "param_private", name);
}

bool ult_elight_foresight_xlu(const World *w, const Entity *e)
{
    s32 left = 0;
    return is_elight(w, e) && ult_wk_get_int(ult_cext(e), FS_FRAME, &left) && left > 0;
}

void ult_elight_foresight_frame(World *w, Entity *e)
{
    if (!is_elight(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 left = 0, reuse = 0;
    if (ult_wk_get_int(x, FS_FRAME, &left) && left > 0) {   // the intangibility counts down; at its end the reuse wait begins
        if (--left == 0) {
            e->hit.body.timed = SM_HURT_NORMAL;
            (void)ult_wk_set_int(x, FS_REUSE, (s32)ult_vl(w, e, "param_private", "foresight_disable_frame"));
        }
        (void)ult_wk_set_int(x, FS_FRAME, left);
    } else if (ult_wk_get_int(x, FS_REUSE, &reuse) && reuse > 0) {
        if (--reuse == 0) (void)ult_wk_set_flag(x, FS_DISABLE, false);
        (void)ult_wk_set_int(x, FS_REUSE, reuse);
    }
    if (!fs_row(x)) (void)ult_wk_set_flag(x, FS_SUCCESS, false);   // (out of the dodge the success is over)
}

bool ult_elight_foresight_hit(World *w, Entity *e, Entity *atk, f32 taken, s8 ev_atk)
{
    if (!is_elight(w, e)) return false;
    UltExt *x = ult_ext(e);
    const char *row = fs_row(x);
    bool on = false;
    s32 reuse = 0;
    if (!row || (ult_wk_get_flag(x, FS_SUCCESS, &on) && on) || (ult_wk_get_flag(x, FS_DISABLE, &on) && on) || (ult_wk_get_int(x, FS_REUSE, &reuse) && reuse > 0)) return false;
    if ((f32)x->status_frame > fs_p(w, e, row, "pre_frame")) return false;
    slowdodge_take(w, e, atk, taken, ev_atk);
    Entity *tgt = slow_target(w, e, atk, ult_vl(w, e, "param_private", "foresight_target_slow_distance"));
    if (tgt) ult_slow_set(w, tgt, (s32)ult_vl(w, e, "param_private", "foresight_target_slow_rate"), (s32)ult_vl(w, e, "param_private", "foresight_target_pre_slow_frame"));
    ult_slow_set(w, e, (s32)fs_p(w, e, row, "slow_rate"), (s32)fs_p(w, e, row, "pre_slow_frame"));   // (her own: rate 1 in every row, no slow)
    (void)ult_wk_set_int(x, FS_FRAME, (s32)fs_p(w, e, row, "pre_xlu_frame"));
    e->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);
    (void)ult_wk_set_flag(x, FS_SUCCESS, true);
    ult_change_status(w, e, (s32)x->status);
    return true;
}
