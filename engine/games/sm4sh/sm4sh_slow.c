// sm4sh_slow.c — a fighter's own time scale (core sm_slow.h) and Bayonetta's Witch Time, the slow's one user in Smash 4.
//
// The slow (claim sm4sh.bayonetta.witch-time-slow): a slowed fighter's tick still runs whole (its status's main, its inputs, the
// probe's status counter), but its motion steps by rate / 8, its motion scripts' clock with it, and the energies move it by 1/8 of
// what they show (the motion energy shows a whole frame's TransN step: Fox's forward smash creeps by -1.954 / 8 + the push while
// energy 0 reads -1.954, sp_bayonetta_wt_fsmash 404 .. 411); the push between fighters (energy 7) moves it in full. The tick's rate
// is taken at the start of its act (sm4sh_slow_begin) and read by motion_update, sm4sh_kinetics_update and the status frame.
//
// Witch Time (claims sm4sh.bayonetta.witch-time-duration, .witch-search): Bayonetta's SpecialLw (status 0x155) script raises flag
// 0x21000010 on frames 4 .. 20 and makes a search sphere (Search_Collision(0, 0, joint 0, 11.5, -2, 10, 0, ...)); an enemy fighter's
// live hitbox meeting the sphere while the flag is up is the success: from the next tick the attacker runs at 1/8 (vl group 15
// column 8) for 180 (column 9) less the penalty ticks and Bayonetta at 1/8 for 22 (column 2), and she is intangible for 42 of her
// frames (column 5) whatever her script says (sp_bayonetta_wt_fsmash: the success at 403, Fox slowed 404 .. 583, she 404 .. 425,
// intangible to 464 although Body_Collision(0) runs at frame 16). The penalty (columns 10, 11, 16): 75 for each stance and 20 for
// each success, decaying by 0.06 a frame of hers; a success's slow is 180 less the penalty the stances before it left.
#include <string.h>

#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_sound.h"
#include "sm4sh_weapon.h"
#include "sm_xhit.h"
#include "sm_article.h"

enum {
    WT_GROUP = 15u,          // Bayonetta's vl group of Witch Time's numbers (row 0)
    WT_SELF_FRAMES = 2,      // 22: her own slow
    WT_XLU_FRAMES = 5,       // 42: the success's intangibility, her frames
    WT_MAG = 8,              // 8: the slow's divisor
    WT_FRAMES = 9,           // 180: the attacker's slow
    WT_USE_COST = 10,        // 75: the penalty a stance adds
    WT_HIT_COST = 11,        // 20: ... and a success
    WT_DECAY = 16,           // 0.06: the penalty's decay a frame
    WT_FLOOR = 12,           // 20: the least a stance leaves of the slow (its MSC's floor)
    WT_BAT_DAMAGE = 19,      // 0.5: Bat Within's share of the hit's damage
    WT_BAT_SLOW = 15,        // 0.67: ... and of the attacker's slow (tier 4: 120 of 180 in sp_bayonetta_wt_mii)
    WT_BAT_XLU = 18,         // 38: ... her intangibility, ticks (tier 4: 407 .. 444 in sp_bayonetta_wt_mii)
};
#define WT_BAT_STATUS 7       // Bat Within: her status first + 7 (0x159, scripts 2324 .. 2329; motion 0x23F / 0x240)
#define WT_STATUS 0x155       // SpecialLw (bayonetta.mscsb status table: scripts 2432 .. 2438; ground and air)
#define WT_FLAG 0x21000010u   // the stance's window (its game script's ON_FLAG / OFF_FLAG)

static bool is_bayonetta(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "bayonetta");
}

static f32 wt_param(const World *w, const Entity *e, u32 col) { return sm4sh_vl(w, e, sm4sh_char(w, e), WT_GROUP, col); }

// --- Witch Time's effects and sounds (claim sm4sh.bayonetta.witch-time-fx) ---------------------------------------------------------------
// The game's code (not her scripts: the requests' return addresses are in her C++, 0x0276xxxx) asks, on the success's tick (the FX sweep's
// effect log, sp_bayonetta_wt_fsmash 403, _pct 403, _mii 407): on the attacker's joint 13 WitchTimeSlow (0x0338001E, size its fighter_param
// field 99: Fox 0.9, the Mii Brawler 1.1) and WitchTimeClock (0x0338001D, the clock model, size 1); on her joint 0 at (0, 12, 0) WitchTimeSlow,
// WitchTimeStart (0x0338001C) and WitchTimeClock. Her clock ends 30 ticks on (vl column 3, 433 / 437), her slow fades and WitchTimeEnd
// (0x0338001F) starts on her at (0, 12, 0) the tick after (434 / 438); the attacker's clock ends with its slow (583 / 527: the success + its
// length) and its slow fades then (593 / 537). The sounds are not in the recordings (no code-sound log on this probe): Ultimate's code plays,
// at the success, se_bayonetta_special_l01, _l02 and the voice vc_bayonetta_special_l04 (l03 against an attacker in the air), and _l04 as the
// attacker's slow ends (Eden sound logs, claim ult.bayonetta.witch-time-fx); Smash 4's bank has the same tones (Special_L01 .. L05, the voice's
// L01 .. L04), played here in the same places (tier 4). L02 is the clock's loop (191912 frames, looped): it stops as the attacker's slow ends.
// A fighter of another game has no joint 13 and no Smash 4 effect bank: its two effects are asked on Bayonetta at a world point (the middle
// of its hurtboxes, in her units) that each tick moves, under handles of another body's (S4CODE_H_OTHER: her own clock's end by its kind
// leaves them), its slow sized by its body's height against Smash 4 Fox's (field 99's 0.9 for 15.4 units of hurtboxes), the clock at 1 as
// every fighter's (divergence sm4sh.bayonetta.witch-time-fx-xgame). Each clock's hand turns once over the slow it shows: S4CODE_FL_SPAN with
// that slow's ticks (the attacker's, her 30; claim sm4sh.bayonetta.witch-time-clock-turn).
enum {
    WTFX_START = 0x0338001Cu, WTFX_CLOCK = 0x0338001Du, WTFX_SLOW = 0x0338001Eu, WTFX_END = 0x0338001Fu,
    WTSE_L01 = 0x0C910060u, WTSE_L02 = 0x0C910061u, WTSE_L04 = 0x0C910063u, WTVC_L03 = 0x0CA1003Du, WTVC_L04 = 0x0CA1003Eu,
    WTFX_JOINT = 13,          // the attacker's joint the code names (Fox's and the Mii's bust)
    WTFX_SCALE_FIELD = 99,    // fighter_param field: the fighter's effect size (Ultimate's effect_scale: Fox 0.9, the Mii Brawler 1.1)
    WT_CLOCK_FRAMES = 3,      // vl column 3, 30: her clock's ticks
    WTFX_DONE_SELF = 1, WTFX_DONE_VIC = 2,
};
#define WTFX_REF_SPAN 15.4F   // Smash 4 Fox standing: his hurtboxes' height (units) ...
#define WTFX_REF_SIZE 0.9F    // ... and his field 99
// the handles of a foreign attacker's two effects (asked on Bayonetta): apart from the status code's (sm4sh_code_fx_handle's 0x02......)
static u32 wtfx_handle(u32 t, u32 k) { return S4CODE_H_OTHER | (t & 0x7FFFFu) << 2 | k; }

// A clock's flags: its model's turn spread over `ticks` (S4CODE_FL_SPAN)
static u32 wtfx_span(s32 ticks) { return S4CODE_FL_SPAN | (u32)(ticks < 1 ? 1 : ticks > 0xFFFF ? 0xFFFF : ticks) << S4CODE_SPAN_SHIFT; }

static void wtfx_emit(World *w, Entity *e, u32 op, u32 id, s32 joint, Vec3 off, f32 size, u32 flags, u32 handle)
{
    u32 ev[12];
    memset(ev, 0, sizeof ev);
    ev[0] = op, ev[1] = id, ev[2] = (u32)joint;
    memcpy(&ev[3], &off.x, 4), memcpy(&ev[4], &off.y, 4), memcpy(&ev[5], &off.z, 4);
    memcpy(&ev[9], &size, 4);
    ev[10] = flags, ev[11] = handle;
    sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
}

static void wtfx_sound(World *w, Entity *e, u32 id)
{
    // (the loop outlives her leaving the specials, S4STOP_SPECIAL_END: it ends with the slow)
    u32 ev[4] = { id, id == WTSE_L02 ? S4SE_F_REMAIN : 0u, 0, (u32)sm4sh_char(w, e)->base.kind };
    sim_emit(w, e, S4_EV_SE, ev, 4);
}

// A foreign fighter's middle (its hurtboxes' bones, else its place 8 of its units up) in `to`'s units
static Vec3 wtfx_middle(const World *w, const Entity *v, const Entity *to)
{
    Vec3 c = v3(0.0F, 0.0F, 0.0F);
    u32 n = 0;
    for (u32 i = 0; i < v->hit.body.nhurt && i < SM_HURTBOXES; i++) {
        if (v->hit.hurt[i].state == SM_HURT_NONE) continue;
        c.x += v->hit.hurt[i].pos.x, c.y += v->hit.hurt[i].pos.y, c.z += v->hit.hurt[i].pos.z, n++;
    }
    if (n) c.x /= (f32)n, c.y /= (f32)n, c.z /= (f32)n;
    else c = v3(v->posture.pos.x, v->posture.pos.y + 8.0F, v->posture.pos.z);
    const f32 k = xg_unit_ratio(w, v, to);
    return v3(c.x * k, c.y * k, 0.0F);
}

// A foreign fighter's WitchTimeSlow size: its hurtboxes' height in `to`'s units against Smash 4 Fox's (as the trailer log measures it)
static f32 wtfx_size(const World *w, const Entity *v, const Entity *to)
{
    f32 lo = v->posture.pos.y, hi = lo;
    for (u32 i = 0; i < v->hit.body.nhurt && i < SM_HURTBOXES; i++) {
        const Hurtbox *h = &v->hit.hurt[i];
        if (h->state == SM_HURT_NONE) continue;
        const f32 r = h->radius > 0.0F ? h->radius : h->b.y;
        if (h->pos.y + r > hi) hi = h->pos.y + r;
        if (h->pos.y - r < lo) lo = h->pos.y - r;
    }
    f32 sz = WTFX_REF_SIZE * (hi - lo) * xg_unit_ratio(w, v, to) / WTFX_REF_SPAN;
    return sz < 0.6F ? 0.6F : sz > 1.3F ? 1.3F : sz;
}

static bool wtfx_foreign(const World *w, const Sm4shExt *x)
{
    return x->wt_fx_vic >= 0 && x->wt_fx_vic < w->nentities && w->entities[x->wt_fx_vic].game != SM_GAME_SM4SH;
}

// her two (clock off at once, slow faded) and the end burst
static void wtfx_end_self(World *w, Entity *e, Sm4shExt *x)
{
    const Vec3 top = v3(0.0F, 12.0F, 0.0F);
    wtfx_emit(w, e, S4CODE_OFF_KIND, WTFX_CLOCK, 0, top, 0.0F, S4CODE_FL_KILL, 0);
    wtfx_emit(w, e, S4CODE_OFF_KIND, WTFX_SLOW, 0, top, 0.0F, 0, 0);
    wtfx_emit(w, e, S4CODE_FOLLOW, WTFX_END, 0, top, 1.0F, S4CODE_FL_JOINT_FRAME, sm4sh_code_fx_handle((u32)w->tick, entity_index(w, e)));
    x->wt_fx_done |= WTFX_DONE_SELF;
}

// the attacker's two, and the end's sound on her
static void wtfx_end_victim(World *w, Entity *e, Sm4shExt *x)
{
    const s32 vi = x->wt_fx_vic;
    if (vi >= 0 && vi < w->nentities) {
        Entity *v = &w->entities[vi];
        const Vec3 z = v3(0.0F, 0.0F, 0.0F);
        if (wtfx_foreign(w, x)) {
            wtfx_emit(w, e, S4CODE_HANDLE_OFF, wtfx_handle(x->wt_fx_t - 1u, 1), 0, z, 0.0F, S4CODE_FL_KILL, 0);
            wtfx_emit(w, e, S4CODE_HANDLE_OFF, wtfx_handle(x->wt_fx_t - 1u, 2), 0, z, 0.0F, 0, 0);
        } else if (v->kind == SM_KIND_FIGHTER) {
            wtfx_emit(w, v, S4CODE_OFF_KIND, WTFX_CLOCK, 0, z, 0.0F, S4CODE_FL_KILL, 0);
            wtfx_emit(w, v, S4CODE_OFF_KIND, WTFX_SLOW, 0, z, 0.0F, 0, 0);
        }
        u32 st[2] = { WTSE_L02, 0 };   // (the clock's loop, L02, ends with the slow: nothing in the logs stops it, and the probe sees no handle stops)
        sim_emit(w, e, S4_EV_SE_STOP, st, 2);
        wtfx_sound(w, e, WTSE_L04);
    }
    x->wt_fx_done |= WTFX_DONE_VIC;
}

static void wtfx_start(World *w, Entity *e, Entity *atk, s32 len)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->wt_fx_t && !(x->wt_fx_done & WTFX_DONE_VIC)) wtfx_end_victim(w, e, x);   // (a new success while the last one's run)
    if (x->wt_fx_t && !(x->wt_fx_done & WTFX_DONE_SELF)) wtfx_end_self(w, e, x);
    x->wt_fx_t = (u32)w->tick + 1u;
    x->wt_fx_vic = (s8)entity_index(w, atk);
    x->wt_fx_len = len;
    x->wt_fx_done = 0;
    const bool foreign = atk->game != SM_GAME_SM4SH;
    const Vec3 z = v3(0.0F, 0.0F, 0.0F), top = v3(0.0F, 12.0F, 0.0F);
    if (foreign) {
        const Vec3 m = wtfx_middle(w, atk, e);
        wtfx_emit(w, e, S4CODE_PLACE, WTFX_SLOW, S4CODE_JOINT_WORLD, m, wtfx_size(w, atk, e), 0, wtfx_handle((u32)w->tick, 2));
        wtfx_emit(w, e, S4CODE_PLACE, WTFX_CLOCK, S4CODE_JOINT_WORLD, m, 1.0F, S4CODE_FL_LOOP | wtfx_span(len), wtfx_handle((u32)w->tick, 1));
    } else {
        const Sm4shChar *vc = sm4sh_char(w, atk);
        const f32 sz = vc && vc->nfp > WTFX_SCALE_FIELD && vc->fp[WTFX_SCALE_FIELD] > 0.0F ? vc->fp[WTFX_SCALE_FIELD] : 1.0F;
        const u32 h = sm4sh_code_fx_handle((u32)w->tick, entity_index(w, atk));
        wtfx_emit(w, atk, S4CODE_FOLLOW, WTFX_SLOW, WTFX_JOINT, z, sz, S4CODE_FL_BANK_ID | S4CODE_FL_JOINT_FRAME, h);
        wtfx_emit(w, atk, S4CODE_FOLLOW, WTFX_CLOCK, WTFX_JOINT, z, 1.0F, S4CODE_FL_BANK_ID | S4CODE_FL_WORLD_AXES | S4CODE_FL_LOOP | wtfx_span(len), h);
    }
    const u32 h = sm4sh_code_fx_handle((u32)w->tick, entity_index(w, e));
    wtfx_emit(w, e, S4CODE_FOLLOW, WTFX_SLOW, 0, top, 1.0F, S4CODE_FL_JOINT_FRAME, h);
    wtfx_emit(w, e, S4CODE_FOLLOW, WTFX_START, 0, top, 1.0F, S4CODE_FL_JOINT_FRAME, h);
    wtfx_emit(w, e, S4CODE_FOLLOW, WTFX_CLOCK, 0, top, 1.0F, S4CODE_FL_WORLD_AXES | S4CODE_FL_LOOP | wtfx_span((s32)wt_param(w, e, WT_CLOCK_FRAMES)), h);
    wtfx_sound(w, e, atk->situation == SM_AIR ? WTVC_L03 : WTVC_L04);
    wtfx_sound(w, e, WTSE_L01);
    wtfx_sound(w, e, WTSE_L02);
}

// Each tick of hers (sm4sh_slow_begin): her ends at the clock's 30 + 1, the attacker's with its slow (the earlier first: Ultimate's
// sp_bayonetta_wtx_stale 542, a 23-tick slow ending hers too), a foreign attacker's two moved to it.
static void wtfx_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->wt_fx_t || (x->wt_fx_done & (WTFX_DONE_SELF | WTFX_DONE_VIC)) == (WTFX_DONE_SELF | WTFX_DONE_VIC)) return;
    const s32 age = (s32)(w->tick - (x->wt_fx_t - 1u));
    const bool vic_end = age >= x->wt_fx_len;
    if (!(x->wt_fx_done & WTFX_DONE_SELF) && (age >= (s32)wt_param(w, e, WT_CLOCK_FRAMES) + 1 || vic_end)) wtfx_end_self(w, e, x);
    if (!(x->wt_fx_done & WTFX_DONE_VIC) && vic_end) {
        wtfx_end_victim(w, e, x);
        return;
    }
    if (!(x->wt_fx_done & WTFX_DONE_VIC) && wtfx_foreign(w, x)) {
        const Vec3 m = wtfx_middle(w, &w->entities[x->wt_fx_vic], e);
        for (u32 k = 1; k <= 2; k++) {
            u32 ev[12];
            memset(ev, 0, sizeof ev);
            ev[0] = S4CODE_HANDLE_SET, ev[1] = wtfx_handle(x->wt_fx_t - 1u, k), ev[10] = S4CODE_SET_POS;
            memcpy(&ev[3], &m.x, 4), memcpy(&ev[4], &m.y, 4), memcpy(&ev[5], &m.z, 4);
            sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
        }
    }
}

f32 sm4sh_slow_now(const Entity *e) { return sm_slow_rate(&sm4sh_cext(e)->slow); }

void sm4sh_slow_begin(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 r = sm_slow_begin(&x->slow);
    if (!is_bayonetta(w, e)) return;
    wtfx_tick(w, e);
    // (her penalty decays by her own frames; the success's intangibility runs on them too)
    if (x->wt_penalty > 0.0F) {
        x->wt_penalty -= wt_param(w, e, WT_DECAY) * r;
        if (x->wt_penalty < 0.0F) x->wt_penalty = 0.0F;
    }
    if (x->wt_xlu > 0.0F) {
        x->wt_xlu -= r;
        if (x->wt_xlu <= 0.0F) {
            x->wt_xlu = 0.0F;
            if (e->hit.body.state == SM_HURT_INTANGIBLE) e->hit.body.state = SM_HURT_NORMAL;
        }
    }
}

// After the tick's motion scripts: the success's intangibility holds over the script's Body_Collision(0).
void sm4sh_slow_after_scripts(World *w, Entity *e)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    if (x->wt_xlu > 0.0F) e->hit.body.state = SM_HURT_INTANGIBLE;
}

// The status change: the search sphere and the success's window go with the stance. (Its use's cost is its MSC's, at its start: below.)
void sm4sh_slow_status_change(World *w, Entity *e, s32 old)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->search_on = 0;
    if (!is_bayonetta(w, e) || old != WT_STATUS) return;
    x->wt_hit = 0;
    x->wt_xlu = 0.0F;
}

// Bayonetta's instance float 0x31, the slow a stance would give (180 less the penalty). Her SpecialLw's init (bayonetta.mscsb script_2438)
// keeps its value as the stance's slow in status float 0x1000009, takes column 10 (75) off it and raises it to column 12 (20) if below:
// sp_bayonetta_wt_floor reads 180 at 390, 109.2 at 460 (105 + 70 x 0.06), 38.4 at 530 (-> -36.6, set to 20), 24.2 at 600 (20 + 70 x 0.06),
// and Fox's slow is 24 ticks (614 .. 637); claim sm4sh.bayonetta.wt-budget. The game's code refills it by column 16 a frame (the decay
// of the penalty here) and takes column 11 (20) off a success.
bool sm4sh_wt_budget(World *w, Entity *e, u32 id, const f32 *set, f32 *get)
{
    if (id != 0x31u || !is_bayonetta(w, e)) return false;
    Sm4shExt *x = sm4sh_ext(e);
    f32 full = wt_param(w, e, WT_FRAMES);
    if (set) {
        x->wt_penalty = full - *set;
        if (x->wt_penalty < 0.0F) x->wt_penalty = 0.0F;
    }
    if (get) *get = full - x->wt_penalty;
    return true;
}

// ref: ACMD Search_Collision (0x44081C21) and SEARCH_CLR_ALL (0xB39C1A7C): one sphere on its joint (Bayonetta's 0, the model's
// placement; Peach's Bomber 3), placed as a hitbox's offset (sm4sh_hit.c sm4sh_hit_place).
void sm4sh_search_script(World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    if (opcode == 0xB39C1A7Cu) {
        x->search_on = 0;
        return;
    }
    if (opcode != 0x44081C21u || n < 2 + 7) return;
    f32 v[4];
    memcpy(v, &a[2 + 3], sizeof v);   // Size, X, Y, Z
    x->search_on = 1;
    x->search_joint = (u8)(a[2 + 2] < 256u ? a[2 + 2] : 0u);
    x->search_r = v[0];
    x->search_off = v3(v[1], v[2], v[3]);
}

// The detect phase, Bayonetta as the one searching: the first enemy fighter whose live hitbox meets her sphere in the window.
void sm4sh_witch_detect(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->search_on || x->wt_hit || x->status != WT_STATUS || !is_bayonetta(w, e) || !sm4sh_work_flag(w, e, WT_FLAG)) return;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *src = &w->entities[i], *atk = src;
        if (src == e) continue;
        // A weapon of hers to meet the sphere slows the fighter that shot it (sp_bayonetta_wt_laser 398: Fox's Blaster bolt, Fox slowed
        // 180 ticks, his effects on his joint 13; claim sm4sh.bayonetta.witch-time-weapon). The weapon itself keeps its speed here (its
        // slow, if any, is not in the recordings: divergence sm4sh.bayonetta.witch-time-weapon-speed).
        if (src->kind == SM_KIND_ARTICLE && src->game == SM_GAME_SM4SH && sm4sh_is_weapon(src)) {
            if (sm4sh_wext(src)->removed) continue;
            s32 f = article_credit(w, i);
            if (f < 0 || f >= w->nentities || &w->entities[f] == e || w->entities[f].kind != SM_KIND_FIGHTER) continue;
            atk = &w->entities[f];
        } else if (src->kind != SM_KIND_FIGHTER) continue;
        bool foreign = atk->game != SM_GAME_SM4SH;   // (another game's fighter: its hitboxes as the boundary describes them)
        if (foreign ? !entity_live(atk) : atk == src && sm4sh_is_weapon(atk)) continue;
        for (u32 k = 0; k < SM_HITBOXES; k++) {
            const Hitbox *hb = &src->hit.hb[k];
            if (foreign && src == atk) {
                if (k > 0 || !xg_meets_sphere(w, atk, e, x->search_pos, x->search_r)) break;
            } else {
                if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
                if (!sm4sh_box_meets_sphere(w, src, hb, x->search_pos, x->search_r)) continue;
            }
            // (the stance's slow: what its init kept of float 0x31, status float 0x1000009; the sim's own count where no MSC ran it)
            f32 dur = sm4sh_msc_status(w, e, x->status) ? sm4sh_work_float(w, e, 0x01000009u) : wt_param(w, e, WT_FRAMES) - x->wt_penalty;
            u8 mag = (u8)wt_param(w, e, WT_MAG);
            // Bat Within (S4P-G4; playtest 2026-12-20 miibrawler-bayonetta note 2: a late Witch Time slowed her and she took the whole hit):
            // a success once her script has made her body hittable again (Body_Collision(0) at frame 16, the window's flag up to 20) still
            // slows the attacker, but the hit that meets her lands at her column 19 (0.5) of its damage with no stop and no launch, and she
            // turns to bats (0x159), intangible for the success's 42 frames and with no 1/8 slow of her own (sp_bayonetta_wt_mii 407: frame 17,
            // the Mii's forward smash 18.9 -> 9.45, status 345 at 0.67 for 30 ticks (its MSC), the Mii stepping 1/8 from 408, she intangible
            // 407 .. 449; claim sm4sh.bayonetta.bat-within)
            // (the attacker's slow then lasts column 15 of the usual, 120 ticks of 180 there, and her intangibility column 18's 38 ticks)
            bool bat = e->hit.body.state != SM_HURT_INTANGIBLE;
            if (bat) x->armor = S4_ARMOR_BAT, dur *= wt_param(w, e, WT_BAT_SLOW);
            if (dur < 0.0F) dur = 0.0F;
            // (another game's fighter takes it as the World's wait between its frames: Fighter.xslow, world_step; claim
            // sm4sh.bayonetta.witch-time-xgame)
            sm_slow_set(foreign ? &atk->fighter.xslow : &sm4sh_ext(atk)->slow, mag, (s32)dur);
            if (!bat) sm_slow_set(&x->slow, mag, (s32)wt_param(w, e, WT_SELF_FRAMES));
            x->wt_hit = 1;
            wtfx_start(w, e, atk, (s32)dur);
            x->wt_xlu = wt_param(w, e, bat ? WT_BAT_XLU : WT_XLU_FRAMES);
            x->wt_penalty += wt_param(w, e, WT_HIT_COST);
            return;
        }
    }
}

// ref: bayonetta.mscsb script_2258 (her Wait's setup, over the common script_672) and script_2256: Wait out of her attacks, some
// specials and damage statuses (the previous status 0x24 .. 0x29, 0x2D, 0x30, 0x33, 0x3E, 0x8C, 0x8D, 0x91, 0x153, 0x15C, 0x15D, 0x161),
// or with her motion SpecialLw (0x23D) or kinds 0x71 / 0x23F still on, plays Wait4 (kind 3) instead of Wait1 (sp_bayonetta_wt_fsmash 476:
// Wait4 after the stance, its end 112, then Wait1). Her held-item branch (script_2259) is the common one's.
bool sm4sh_bayonetta_wait4(const World *w, const Entity *e, s32 prev, s32 motion)
{
    if (!is_bayonetta(w, e)) return false;
    static const s32 st[] = { 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2D, 0x33, 0x30, 0x15C, 0x153, 0x15D, 0x161, 0x3E, 0x8C, 0x91, 0x8D };
    for (u32 i = 0; i < sizeof st / sizeof st[0]; i++)
        if (prev == st[i]) return true;
    return motion == 0x71 || motion == 0x23D || motion == 0x23F;
}

// Bat Within's share of a hit's damage (sm4sh_damage.c's armour branch, S4_ARMOR_BAT).
f32 sm4sh_bat_damage_mul(World *w, const Entity *e) { return wt_param(w, e, WT_BAT_DAMAGE); }

// ... and the hit taken: she turns to bats (the status's MSC picks the motion and its rate).
void sm4sh_bat_within(World *w, Entity *e)
{
    if (!is_bayonetta(w, e) || sm4sh_cext(e)->status != WT_STATUS) return;
    Sm4shExt *x = sm4sh_ext(e);
    f32 xlu = x->wt_xlu;   // (the success's intangibility goes on through the bats, from this tick: 407 .. 449)
    sm4sh_change_status(w, e, sm4sh_char(w, e)->msc_first + WT_BAT_STATUS);
    // (its main's first run on the hit's tick: the motion SpecialLwBatWithin from the stance's frame, at (37 - frame) / 30, 0.667 from 17,
    // sp_bayonetta_wt_mii 407; the sim's damage comes after the tick's mains, which put it a tick late at 18 and 0.633)
    sm4sh_msc_main(w, e);
    x->wt_xlu = xlu;
    if (xlu > 0.0F) e->hit.body.state = SM_HURT_INTANGIBLE;
}
