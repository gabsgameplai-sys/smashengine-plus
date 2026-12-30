// sm4sh_msc_sys_s4m.c — natives and rules of the specials of Little Mac, Jigglypuff and Peach (task S4-15), bound from the Cemu
// systrace of their recordings (tests/sm4sh/sp_{littlemac,purin,peach}_*.txt). They run after the sword fighters' file and before the
// shared table, only for these three fighters, so Fox's verified scripts and the sword fighters' do not see them. Each binding names the
// recording that showed it; the claims are in research/sm4sh/claims.toml (the S4-15 header).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm_inopts.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_msc_s4m_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const char *nm = sm4sh_char(w, e)->base.name;
    return !strcmp(nm, "littlemac") || !strcmp(nm, "purin") || !strcmp(nm, "peach") || sm4sh_msc_s4p_fighter(w, e);   // (S4-27: Lucario, Mewtwo, Meta Knight share the situation / stop / status-int rules)
}

// Jigglypuff's Rollout rolled at full charge (0x159 on the ground, 0x15A in the air, its stop energy at the row's column 8, 3.5, or more:
// the loop's charge reaches 1.7 at most, the full charge 4.5). Its roll has the motion's box (Special_Hitbox id 0, 7 damage) at twice the
// damage, 14, from the roll's first tick to its hit (sp_purin_n_full_hit 491 .. 492, the hit at 493 for 14 x 1.05; sp_purin_n_full_miss 530
// .. 555, the whole roll); the charged rolls of 1.7 have none (sp_purin_n_charge_hit). Claim sm4sh.purin.rollout-full-box.
bool sm4sh_msc_s4m_roll_full(World *w, Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || strcmp(sm4sh_char(w, e)->base.name, "purin")) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    s32 first = sm4sh_char(w, e)->msc_first;
    if (x->status != first + 7 && x->status != first + 8) return false;
    f32 v = x->en[S4_KE_STOP].speed[0], top = sm4sh_work_float(w, e, 0x08000008u);
    return top > 0.0F && (v < 0.0F ? -v : v) >= top;
}

// Its hit on a fighter bounces it off in the hit's own tick, by the game's code (no change_status native in the systrace): the status
// 0x15D in the air, up at the row's column 20 (1.6) on the gravity energy, back at column 19 (-0.13) of the roll's speed on the stop energy
// (sp_purin_n_full_hit 493: 0x15D, energy 1 [0, 1.6], energy 3 [-0.585, 0] with the stop's 10 ticks to run; claim sm4sh.purin.rollout-full-box)
void sm4sh_msc_s4m_roll_hit(World *w, Entity *e)
{
    if (!sm4sh_msc_s4m_roll_full(w, e)) return;
    Sm4shExt *x = sm4sh_ext(e);
    f32 v = x->en[S4_KE_STOP].speed[0];
    sm4sh_change_status(w, e, sm4sh_char(w, e)->msc_first + 0xB);
    if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
    sm4sh_energy_reset(w, e, S4_KE_STOP, 0, v * sm4sh_work_float(w, e, 0x08000013u), 0.0F);
    x->en[S4_KE_STOP].brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);   // (0.0375 a tick: 504 .. 517)
    x->en[S4_KE_STOP].stable[0] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(w, e, 0x08000014u));
    sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000015u));   // (column 21, 0.07 a tick, as the air roll's)
    sm4sh_energy_enable(e, S4_KE_STOP, true);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

static f32 s_gy;
static s32 s_ktype;
static bool s_was_ground;   // (likewise)
static bool s_keep_same;   // (between the pre and post forms of one call)

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4m(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4m_fighter(c->w, c->e)) return false;
    u32 sel = n ? a[0] : 0;
    Entity *e = c->e;
    const Sm4shExt *x = sm4sh_cext(e);
    switch (SYS(id, sel)) {
    // WorkModule::get_param_float with the plain id 0x31 (no kind byte): the fighter's gravity (0.08 for Little Mac; his Jolt Haymaker's
    // hop reads it to set its own gravity acceleration: sp_littlemac_s_*; claim sm4sh.s4m.param-gravity)
    case SYS(0x17, 0):
        if (n >= 2 && a[1] == 0x31) {
            f32 g = sm4sh_fp(c->w, c->e, SM4SH_FP_GRAVITY);
            memcpy(ret, &g, sizeof g);
            return true;
        }
        return false;
    // KineticModule 0x14 (energy, x, y) is the energy's limit for Little Mac, as the exact bindings read it (claim sm4sh.s47.kin-params), not
    // the approximate table's stable speed, which stopped the brake: Straight Lunge's early press (0x15B) sets its stop energy's speed and
    // limit to the charge's speed, then its brake (the N row's column 4, 0.1), and slows by 0.1 a tick (sp_littlemac_n_press80 470 ..: 3.63,
    // 3.53 .. 0.03, 64 forward; the stable speed held 3.63 and the lunge crossed the stage). Claim sm4sh.littlemac.lunge-press.
    case SYS(0x10, 0x14):
        if (strcmp(sm4sh_char(c->w, e)->base.name, "littlemac") || n < 3) return false;
        {
            f32 vx, vy = 0.0F;
            memcpy(&vx, &a[2], sizeof vx);
            if (n >= 4) memcpy(&vy, &a[3], sizeof vy);
            sm4sh_energy_param(e, (s32)a[1], 2, vx, vy, n < 4);
        }
        *ret = 0;
        return true;
    // MotionModule selector 0x25 (a special script's "keep this motion", called every tick by the common script that follows a change of
    // situation): 1 when the fighter is in that motion already, 0 when it changes the motion now (sp_littlemac_lw_air: 28d 22 ticks -> 1,
    // 285 at the landing -> 0 then 1; sp_littlemac_n_air_miss: the landing motion 22d -> 0); the change itself is the shared table's
    // (claim sm4sh.s4m.motion-keep). The pre form remembers whether the motion matched, the post form answers.
    case SYS(0x18, 5):
        s_gy = sm4sh_ext(e)->en[S4_KE_GRAVITY].speed[1];
        return false;
    // StatusModule::change_status asked by the Rollout's charge loop (status 0x157): the frames it ran are the roll's charge
    case SYS(0x18, 3):
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "purin") && x->status == sm4sh_char(c->w, e)->msc_first + 5)
            sm4sh_ext(e)->mw.rl_charge = (u8)(x->status_frame < 45 ? x->status_frame : 45);
        else if (!strcmp(sm4sh_char(c->w, e)->base.name, "purin") && x->status == sm4sh_char(c->w, e)->msc_first + 6)
            sm4sh_ext(e)->mw.rl_charge = 45;   // (the full charge)
        return false;
    case SYS(0x12, 0x25):
        s_keep_same = n >= 2 && x->motion == (s32)a[1];
        return false;
    // WorkModule selectors 0x19 and 0x1A on the transition term groups (0x1F000000 | n): stored, not applied; the game answers 0 in
    // every call of the three fighters (as the exact specials' groups: claim sm4sh.s47.term-groups)
    case SYS(0x16, 0x19): case SYS(0x16, 0x1A):
        *ret = 0;
        return true;
    // ArticleModule (0x20): Peach's Parasol article (kassar) is not simulated (claim sm4sh.peach.article-kassar: its item, kind 80, is
    // dropped from the scenarios' comparison); generate (0x2710) and is_exist (0x2712, the game's answer 1 while it is out) only track
    // that it exists, remove (0x2711) is the shared table's
    case SYS(0x20, 0x2710): case SYS(0x20, 0x2712):
        if (n >= 2 && a[1] < 32 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach") && a[1] == 0) {
            Sm4shExt *xm = sm4sh_ext(e);
            if (sel == 0x2710) xm->mw.articles |= 1u << a[1];
            *ret = sel == 0x2710 ? 1u : (xm->mw.articles >> a[1] & 1u);
            return true;
        }
        return false;
    // MotionModule::set_rate (selector 4) takes a rate of 0: Jigglypuff's Rollout charge freezes its animation on frame 0 (the status
    // float 0x1000016 is 0 in the loop and the common script passes it on every tick: sp_purin_n_charge_*: sys 0x13 selector 1 -> 0,
    // the probe's anim_rate 0); the shared table ignores a rate that is not above 0 (claim sm4sh.s4m.rate-zero)
    case SYS(0x12, 4):
        if (n >= 2) {
            f32 r;
            memcpy(&r, &a[1], sizeof r);
            if (r >= 0.0F) sm4sh_ext(e)->rate = r;
            // a motion frozen at rate 0 right after it started never runs its game script: the roll of Jigglypuff's Rollout shows no
            // hitbox in any recording (sp_purin_n_charge_hit rolls through a standing Fox with none), the sim's script had made one
            // on the motion's first tick (claim sm4sh.purin.rollout-no-hitbox)
            // The full-charge roll is the exception: rolled at 4.5 its box stands at twice the script's damage for the whole roll (claim
            // sm4sh.purin.rollout-full-box)
            if (r == 0.0F && sm4sh_ext(e)->frame == 0.0F && !sm4sh_msc_s4m_roll_full(c->w, e)) {
                memset(&e->scripts[0], 0, sizeof e->scripts[0]);
                sm4sh_hit_clear_attacks(e);
            }
        }
        *ret = 0;
        return true;
    // StatusModule sel 0x2713 (the status data, its attribute word is argument 6): the swords' rule "bit 0x20 starts an air status from
    // rest" (claim sm4sh.kinetic.status-attr-reset) does not hold for these three: the same words keep the jump's speed in Jigglypuff's
    // Sing and Rest (0x1422, 0x1432: sp_purin_hi_air_miss, lw_air_miss), Little Mac's Rising Uppercut (0x1422) and Peach's. Only Little
    // Mac's air Slip Counter, a counter, starts from rest (sp_littlemac_lw_air: gravity 0, then the counter's own acceleration)
    case SYS(0x18, 0x2713):
        sm4sh_ext(e)->mw.air_start = e->situation != SM_GROUND;
        if (n >= 7 && (a[6] & 0x20) && e->situation != SM_GROUND && sm4sh_msc_approx(c->w, e) && sm4sh_counter_status(c->w, e) >= 0 &&
            sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 3) {   // (Slip Counter)
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            sm4sh_energy_reset(c->w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            sm4sh_energy_reset(c->w, e, S4_KE_MOTION, 4, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_MOTION, true);
            // the air Slip Counter's gravity accelerates by the special's row, column 2 (0.04 against 0.08), as the swords' Counter
            // (claim sm4sh.counter.air-gravity)
            if (sm4sh_counter_status(c->w, e) >= 0 && sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 3) {
                f32 acc = sm4sh_work_float(c->w, e, 0x08000002u);
                if (acc > 0.0F) sm4sh_gravity_accel(e, acc);
            }
        }
        return false;
    // KineticModule::change_kinetic(0x40) asked on the ground by Little Mac's Rising Uppercut (its second status): the fighter is in
    // the air from that tick (the probe's ground flag drops on the status's first tick, the sim's env check saw it one tick later) and
    // the root motion runs x the special's row column 0 (1.5: 1.667 a tick against the ground animation's 1.111; claim
    // sm4sh.s4m.rising-uppercut-takeoff). The pre form remembers the ground, the post form takes off.
    case SYS(0x10, 0):
        s_ktype = n >= 2 ? (s32)a[1] : -1;
        s_was_ground = n >= 2 && e->situation == SM_GROUND && ((a[1] == 0x40 && !strcmp(sm4sh_char(c->w, e)->base.name, "littlemac")) || (a[1] == 0x65 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")));
        return false;
    // The same rules the sword fighters' recordings gave (sm4sh_msc_sys_s4l.c, claims sm4sh.msc.*), found again in these three's:
    // the first tick of a status sees its own press as spent (sys 0xE selector 0x2710 answers 0), the status-end call 0x18 0xD answers
    // -1, a script's own status change leaves 0xE 0xC at 0, and the hit stop of the attacker is the attack stop (sys 0x49 selectors 2
    // and 3) or, for the specials listed in kPlainStop of s4l, the plain stop (sys 0x30)
    // The float's length, the parameter int 0x14000000 its main reads into its countdown (status int 5): 150 (0x96, the game's answer in
    // sp_peach_float_hold 411; which table holds it is not known, so the recorded answer is bound; claim sm4sh.peach.float-length)
    case SYS(0x16, 6):
        if (n >= 2 && a[1] == 0x14000000u && !strcmp(sm4sh_char(c->w, e)->base.name, "peach") &&
            sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 0xC) {
            *ret = 150;
            return true;
        }
        return false;
    // ControlModule 0xE 0xA (2): the item commands with the turnip in hand pick her item throw's direction (common script_1180), as Link's bomb
    // (sm4sh_msc_sys_s4x.c); ItemModule 0x3E 4 / 5 whether she holds an item / one her attack throws, 0x11 its kind (0x74, the turnip's 116)
    case SYS(0x0E, 0xA):
        if (n >= 2 && a[1] == 2 && sm4sh_artp_turnip_held(c->w, e)) {
            *ret = sm4sh_cmd_cat(x, 2) | sm4sh_artl_item_cmd(e);
            return true;
        }
        return false;
    case SYS(0x3E, 4): case SYS(0x3E, 5): case SYS(0x3E, 0x11):
        if (strcmp(sm4sh_char(c->w, e)->base.name, "peach")) return false;
        *ret = sel == 0x11 ? (sm4sh_artp_turnip_held(c->w, e) ? 0x74u : 0u) : sm4sh_artp_turnip_held(c->w, e);
        return true;
    case SYS(0x0E, 0x2710):
        if (x->status_frame == 0) {
            *ret = 0;
            return true;
        }
        return false;
    case SYS(0x30, 1): *ret = x->stop_victim > 0 || (x->stop_attack > 0 && sm4sh_msc_s4l_plain_stop(c->w, e)); return true;
    case SYS(0x49, 2): sm4sh_ext(e)->mw.stop_q = x->stop_attack > 0; *ret = x->stop_attack > 0; return true;
    case SYS(0x49, 3): *ret = x->mw.stop_q; return true;
    case SYS(0x18, 0xD): *ret = 0xFFFFFFFFu; return true;
    default: return false;
    }
}

// The shared table ran the native and gave *ret; a binding here may change what is answered.
void sm4sh_msc_sys_s4m_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4m_fighter(c->w, c->e)) return;
    Entity *e = c->e;
    u32 sel = n ? a[0] : 0;
    switch (SYS(id, sel)) {
    case SYS(0x12, 0x25): *ret = s_keep_same; break;
    // The ground roll of Jigglypuff's Rollout (0x159) ends in its End status (0x15c) after 135 ticks (3 x the row's column 7: the tapped
    // roll of sp_purin_n_tap_miss, 405 to 540, the End from 540); read off the motion frame the status's main reads each tick (claim
    // sm4sh.purin.rollout-length)
    // A situation change to the ground asked by the air roll (0x15a: the common script's set_situation(0) on the landing tick) takes the
    // game to the ground roll 0x159 at once (sp_purin_n_air_miss 416: 0x15a -> 0x159 on the tick of the call); the status table's own
    // situation transition, which no native asks for (claim sm4sh.purin.roll-landing)
    case SYS(0x18, 2):
        if (n >= 2 && a[1] == 0 && !strcmp(sm4sh_char(c->w, e)->base.name, "purin") &&
            sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 8 && sm4sh_cext(e)->next_status < 0)
            sm4sh_ext(e)->next_status = sm4sh_char(c->w, e)->msc_first + 7;
        break;
    case SYS(0x13, 1):
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "purin") && sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 7 &&
            (f32)sm4sh_cext(e)->status_frame >= 3.0F * sm4sh_work_float(c->w, e, 0x08000007u) && sm4sh_cext(e)->next_status < 0)
            sm4sh_ext(e)->next_status = sm4sh_char(c->w, e)->msc_first + 10;
        break;
    // Jigglypuff's Rollout charge loop (0x157) goes on to the full-charge status 0x158 on its own after the row's column 7 (45) frames
    // of holding (46 ticks in sp_purin_n_full_miss: 405 to 450, the new status on 451): no native of the loop asks for it, the check
    // rides on the loop's own sys 0x18 selector 6 (claim sm4sh.s4m.rollout-full)
    case SYS(0x18, 6):
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "purin") && sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 5 &&
            (f32)sm4sh_cext(e)->status_frame > sm4sh_work_float(c->w, e, 0x08000007u) && sm4sh_cext(e)->next_status < 0)
            sm4sh_ext(e)->next_status = sm4sh_char(c->w, e)->msc_first + 6;
        break;
    // init_settings(situation, kinetic type 0x32, ...) of Jigglypuff's specials in the air: the game's kinetic type shows 10 (0xA, the
    // plain air fall with the control off, mask 250) and the gravity energy carries the jump's speed on (0.64 and falling by 0.053 a
    // tick: sp_purin_hi_air_miss, lw_air_miss); the sim's guessed type 0x32 started it from rest (claim sm4sh.s4m.purin-air-kinetic)
    case SYS(0x18, 5):
        // status float 6 reads 1.0 after init_settings in every status of these fighters (Rest's rate: sp_purin_lw_* read it 1.0 on the
        // first tick with nothing set it, while float 0x16 reads 0 there); claim sm4sh.s4m.status-float-6
        if (!sm4sh_msc_s4p_fighter(c->w, e)) sm4sh_ext(e)->sf[6] = 1.0F;   // (Meta Knight's Mach Tornado reads 0: sp_metaknight_n_tap_miss 417)
        // Peach Bomber's dash (init_settings kinetic 0x69, SpecialS's 0x157): the stop energy carries the S row's column 2 (3.3) forward, gravity starts at
        // column 3 (0.15) and falls by column 4 (0.04) a tick; no motion, no control (the probe's mask 250; sp_peach_s_miss 404: energy 1 [0, 0.11],
        // energy 3 [3.3, 0]); claim sm4sh.peach.bomber-dash
        if (n >= 3 && a[2] == 0x69 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            Sm4shExt *xm = sm4sh_ext(e);
            sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, sm4sh_work_float(c->w, e, 0x08000002u) * (f32)e->posture.facing, 0.0F);
            xm->en[S4_KE_STOP].stable[0] = 0.0F;
            xm->en[S4_KE_STOP].brake[0] = sm4sh_work_float(c->w, e, 0x08000006u);   // (column 6: 0.1 a tick, 3.3 down to 0 over 33 ticks, through the End's 0x6A as well)
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(c->w, e, 0x08000003u));
            sm4sh_gravity_accel(e, sm4sh_work_float(c->w, e, 0x08000004u));
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            break;
        }
        // The Vegetable (0x155): its game script pulls the turnip (GENERATE_ARTICLE(2)) only with status int 6 at 1, which no MSC sets: the game's code
        // does, with her hand empty (sp_peach_lw_item_pull 390: the turnip from the pull's first tick; claim sm4sh.peach.turnip-pull)
        if (n >= 3 && sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 3 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach"))
            sm4sh_ext(e)->mw.sint[6] = !sm4sh_item_held(c->w, e);
        // The float (0x15E, init_settings kinetic 0x6E): no gravity and no root motion, she holds her height (the tick's gravity step already
        // taken: 30.033 -> 29.980 on the float's first tick, then still); the control energy drifts as her air control (the probe's mask 244:
        // sp_peach_float_hold 411 .., sp_peach_float_drift); claim sm4sh.peach.float-kinetic
        if (n >= 3 && a[2] == 0x6E && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            Sm4shExt *xm = sm4sh_ext(e);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            xm->en[S4_KE_MOTION].speed[0] = xm->en[S4_KE_MOTION].speed[1] = 0.0F;
            xm->en[S4_KE_GRAVITY].speed[0] = xm->en[S4_KE_GRAVITY].speed[1] = 0.0F;
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            break;
        }
        // The open Parasol (SpecialHiFall's 0x15A, init_settings kinetic 0x66): gravity and the fall speed are her own x the Hi row's
        // column 6 (0.3: 0.068 -> 0.0204 a tick, 1.15 -> 0.345), from rest; the control energy carries the rise's last x speed and
        // drifts as her air control; no root motion (the probe's mask 246; sp_peach_hi_hold 429 .. 446: energy 1 [0, -0.0204 k] to
        // -0.345, energy 2 0.112 braked 0.01 a tick); claim sm4sh.peach.parasol-fall
        if (n >= 3 && a[2] == 0x66 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            Sm4shExt *xm = sm4sh_ext(e);
            const f32 k = sm4sh_work_float(c->w, e, 0x08000006u);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            xm->en[S4_KE_MOTION].speed[0] = xm->en[S4_KE_MOTION].speed[1] = 0.0F;
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            xm->en[S4_KE_GRAVITY].accel[1] = -sm4sh_fp(c->w, e, SM4SH_FP_GRAVITY) * k;
            xm->en[S4_KE_GRAVITY].stable[1] = sm4sh_fp(c->w, e, SM4SH_FP_FALL_SPEED) * k;
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_reset(c->w, e, S4_KE_CONTROL, 0, e->posture.pos.x - e->posture.pos_prev.x, 0.0F);   // (the rise's step of this tick)
            // the drift: the stick's acceleration and the top speed x the row's column 5 (1.2: 0.1 -> 0.12 a tick plus her 0.01, top 0.95 ->
            // 1.14; sp_peach_hi_drift 440 .. 448), her air friction as it is
            const f32 kc = sm4sh_work_float(c->w, e, 0x08000005u);
            if (kc > 0.0F) xm->en[S4_KE_CONTROL].mul_x *= kc, xm->en[S4_KE_CONTROL].stable[0] *= kc;
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            break;
        }
        // The Parasol's landing (LandingFallSpecial's 0x15C, kinetic 6): the drift's speed goes on in the stop energy, braked by twice her
        // ground friction (1.14, 1.004, 0.868 ..: 0.136 a tick, sp_peach_hi_drift 568 ..; mask 248); claim sm4sh.peach.parasol-landing
        if (n >= 3 && a[2] == 6 && sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 0xA && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            Sm4shExt *xm = sm4sh_ext(e);
            // (the shared type 6 has put the carried speed in the stop energy (sm4sh.kinetic.control-move-stop) or, at rest, in the motion's)
            const f32 v = (xm->en_on >> S4_KE_STOP & 1) ? xm->en[S4_KE_STOP].speed[0] : xm->en[S4_KE_MOTION].speed[0];
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            xm->en[S4_KE_MOTION].speed[0] = xm->en[S4_KE_MOTION].speed[1] = 0.0F;
            sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, v, 0.0F);
            xm->en[S4_KE_STOP].stable[0] = 0.0F;
            xm->en[S4_KE_STOP].brake[0] = 2.0F * sm4sh_fp(c->w, e, SM4SH_FP_GROUND_FRICTION);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            break;
        }
        // The Bomber's hit (0x158, init_settings kinetic 0x6B; its search found a body, sm4sh_hit.c search_detect): she bounces back off it.
        // Gravity starts at the S row's column 9 (1.4) up and falls by her gravity; the control energy starts at column 8 (-1.2) backward,
        // held to her air speed (0.95), and brakes by her air friction (0.01) a tick; the dash's stop energy and the motion are off (the
        // probe's energies, sp_peach_s_hit 425 ..: energy 1 [0, 1.4] then 0.068 less a tick, energy 2 [-0.95, 0] then 0.01 less); claim
        // sm4sh.peach.bomber-search
        if (n >= 3 && a[2] == 0x6B && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            Sm4shExt *xm = sm4sh_ext(e);
            const f32 cap = sm4sh_fp(c->w, e, SM4SH_FP_AIR_SPEED);
            f32 vx = sm4sh_work_float(c->w, e, 0x08000008u);
            if (vx < -cap) vx = -cap;
            if (vx > cap) vx = cap;
            sm4sh_energy_enable(e, S4_KE_STOP, false);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            xm->en[S4_KE_STOP].speed[0] = xm->en[S4_KE_STOP].speed[1] = 0.0F;
            xm->en[S4_KE_MOTION].speed[0] = xm->en[S4_KE_MOTION].speed[1] = 0.0F;
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(c->w, e, 0x08000009u));
            sm4sh_energy_reset(c->w, e, S4_KE_CONTROL, 0, vx * (f32)e->posture.facing, 0.0F);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            break;
        }
        // the Bomber's end (0x6A): the stop energy goes on braking, nothing else moves her
        if (n >= 3 && a[2] == 0x6A && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            break;
        }
        // The roll (Rollout's 0x159 on the ground, 0x15a in the air; kinetic type 0x32): the stop energy carries the roll's speed, the
        // row's column 1 (0.3) plus 0.0933 (= 1.4 / 15) a charge frame, the charge being the 15 frames of the loop at most (0.3 tapped,
        // 1.7 charged: sp_purin_n_*); in the air it brakes by the row's column 4 (0.05) a tick, on the ground it holds; the motion, the
        // control and (on the ground) gravity are off (the probe's masks 248 and 250); claim sm4sh.s4m.rollout-speed
        if (n >= 3 && a[2] == 0x32 && !strcmp(sm4sh_char(c->w, e)->base.name, "purin") &&
            (sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 7 || sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 8)) {
            Sm4shExt *xm = sm4sh_ext(e);
            f32 ch = (f32)xm->mw.rl_charge, top = sm4sh_work_float(c->w, e, 0x08000007u);
            xm->mw.rl_charge = 0;
            f32 lo = sm4sh_work_float(c->w, e, 0x08000001u), hi = sm4sh_work_float(c->w, e, 0x08000002u);
            f32 v = top > 0.0F ? lo + (hi - lo) * ch / top : lo;
            bool air = e->situation != SM_GROUND;
            // (a roll that goes on from the other roll, off the floor's end or landing, keeps the speed it had: sp_purin_n_charge_miss 507 ..,
            // 1.7 off Final Destination's edge braking by 0.05 a tick; the sim restarted it at the tap's 0.3. Claim sm4sh.purin.rollout-carry)
            // (landing, it rolls on at no less than the row's column 5: 0.517 -> 0.5, sp_purin_n_air_miss 416)
            const s32 pr = sm4sh_cext(e)->prev_status - sm4sh_char(c->w, e)->msc_first;
            if ((pr == 7 || pr == 8) && pr != sm4sh_cext(e)->status - sm4sh_char(c->w, e)->msc_first) {
                v = xm->en[S4_KE_STOP].speed[0] * (f32)e->posture.facing;
                if (v < 0.0F) v = -v;
                const f32 vmin = sm4sh_work_float(c->w, e, 0x08000005u);
                if (pr == 8 && !air && v < vmin) v = vmin;
            }
            sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, v * (f32)e->posture.facing, 0.0F);
            xm->en[S4_KE_STOP].stable[0] = air ? 0.0F : -1.0F;
            xm->en[S4_KE_STOP].brake[0] = air ? sm4sh_work_float(c->w, e, 0x08000004u) : 0.0F;
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, air);
            if (air) {   // the air roll falls from the speed it had by the row's column 21 (0.07) a tick: 0.758, 0.828, 0.898 (sp_purin_n_air_miss 410 ..)
                sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, s_gy);
                f32 ga = sm4sh_work_float(c->w, e, 0x08000015u), cap = sm4sh_work_float(c->w, e, 0x08000006u);
                if (ga > 0.0F) sm4sh_gravity_accel(e, ga);
                if (cap > 0.0F) xm->en[S4_KE_GRAVITY].stable[1] = cap;   // (its fall to the row's column 6, 1.2, past her 0.98: sp_purin_n_charge_miss 525 ..)
                sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            }
            break;
        }
        if (n >= 3 && a[2] == 0x32 && e->situation != SM_GROUND && !strcmp(sm4sh_char(c->w, e)->base.name, "purin")) {
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, s_gy);   // (the speed the jump had: saved by the pre form)
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            // (the Rollout's start and charge fall by the N row's column 21 (0.07) to its column 6 (1.2), as its air roll: sp_purin_n_air_miss
            // 390 .. 409, 0.642 -> 0.572 .. -0.688; claim sm4sh.purin.rollout-carry)
            const s32 rr = sm4sh_cext(e)->status - sm4sh_char(c->w, e)->msc_first;
            if (rr == 0 || rr == 5 || rr == 6) {
                const f32 ga = sm4sh_work_float(c->w, e, 0x08000015u), cap = sm4sh_work_float(c->w, e, 0x08000006u);
                if (ga > 0.0F) sm4sh_gravity_accel(e, ga);
                if (cap > 0.0F) sm4sh_ext(e)->en[S4_KE_GRAVITY].stable[1] = cap;
            }
            // (the air Pound keeps its air control through the start: the drift the press gave braking by the air friction, 0.13 -> 0.0925
            // .. 0 at 0.0375 a tick, the probe's mask 246 to frame 12: sp_purin_s_air_miss 390 .. 402; its lunge, sm4sh_msc_s4m_pound_air)
            sm4sh_energy_enable(e, S4_KE_CONTROL, sm4sh_cext(e)->status == sm4sh_char(c->w, e)->msc_first + 1);
        }
        break;
    // Jolt Haymaker (Little Mac's SpecialS): the hop. Its start sets the gravity energy's acceleration (-gravity, sys 0x10 selector 0xF
    // on energy 1); the game's gravity energy then holds the hop's vertical speed from the first tick (1.4 on the ground, 1.3 in the
    // air: the S row's columns 2 and 3, the speed the script reads into a local it never passes on) and the fighter is in the air
    // (sp_littlemac_s_miss / s_air_miss: energy 1 [0, 1.4] and the ground flag down on tick 390; claim sm4sh.s4m.haymaker-hop)
    case SYS(0x10, 0xF):
        // an acceleration set on the stop energy (energy 3, selector 0xF) goes on acting every tick in the game (Little Mac's Straight
        // Lunge: 3.4 less 0.018 a tick, sp_littlemac_n_*); the sim's stop energy dropped its acceleration each tick, so it is kept in the
        // status's work (claim sm4sh.s4m.stop-accel)
        if (n >= 3 && a[1] == S4_KE_STOP) {
            f32 ax;
            memcpy(&ax, &a[2], sizeof ax);
            sm4sh_ext(e)->mw.stop_accel = ax;
        }
        if (n >= 3 && a[1] == S4_KE_GRAVITY && sm4sh_ext(e)->mw.special == 1 && !strcmp(sm4sh_char(c->w, e)->base.name, "littlemac")) {
            bool ground = sm4sh_ext(e)->mw.sit0 == 0;   // (the situation the special started from: the script's own choice, G18)
            f32 vy = sm4sh_work_float(c->w, e, ground ? 0x08000002u : 0x08000003u);
            sm4sh_ext(e)->en[S4_KE_GRAVITY].speed[1] = vy;
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_set_situation(c->w, e, SM_AIR);
        }
        break;
    case SYS(0x10, 0):
        // types 0x40 and 0x42 (ground and air forms) run the root motion alone: no gravity, no control (the probe's enabled mask 241,
        // sp_littlemac_hi_*)
        // (Peach's Parasol runs type 0x65 the same way: mask 241, the rise is the root motion, 3.9 a tick at frame 6: sp_peach_hi_*)
        if (((s_ktype == 0x40 || s_ktype == 0x42) && !strcmp(sm4sh_char(c->w, e)->base.name, "littlemac")) ||
            (s_ktype == 0x65 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach"))) {
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            if (s_ktype == 0x65) {
                sm4sh_energy_reset(c->w, e, S4_KE_MOTION, 4, 0.0F, 0.0F);   // (the root motion's air form: x and y)
                sm4sh_energy_enable(e, S4_KE_MOTION, true);
            }
            f32 k = !strcmp(sm4sh_char(c->w, e)->base.name, "peach") ? 0.0F : sm4sh_work_float(c->w, e, 0x08000000u);
            if (k > 0.0F && e->situation != SM_GROUND && sm4sh_ext(e)->mw.sit0 == 0) sm4sh_ext(e)->en[S4_KE_MOTION].mul_x = k;   // (only the ground start: the air one runs the animation as it is)
            // Peach's rise is her animation x the Hi row's column 2 (0.95), x and y alike, every tick of it (sp_peach_hi_hold 396 .. 429: the
            // game's step / the animation's = 0.9500; claim sm4sh.peach.parasol-rise)
            if (s_ktype == 0x65 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
                const f32 kp = sm4sh_work_float(c->w, e, 0x08000002u);
                if (kp > 0.0F) sm4sh_ext(e)->en[S4_KE_MOTION].mul_x = kp;
            }
        }
        // The air Parasol's start (SpecialAirHiStart's 0x154 in the air: its main's change_kinetic 0x64 after init_settings' 0x11, before the rise's 0x65 at frame 5): the jump's speed is
        // dropped and she falls by the Hi row's column 4 (0.5) a tick to her fall speed: 0, -0.5, -1.0, -1.15 (sp_peach_hi_air_miss 390 .. 394,
        // mask 246); claim sm4sh.peach.parasol-air-start
        if (s_ktype == 0x64 && e->situation != SM_GROUND && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            Sm4shExt *xm = sm4sh_ext(e);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            xm->en[S4_KE_MOTION].speed[0] = xm->en[S4_KE_MOTION].speed[1] = 0.0F;
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            xm->en[S4_KE_GRAVITY].accel[1] = -sm4sh_work_float(c->w, e, 0x08000004u);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        }
        // Peach Bomber's start (kinetic type 0x67, SpecialSStart on the ground or in the air): she hangs in the air with no gravity (mask 245;
        // sp_peach_s_miss: ground flag down from 390, y 0.01 until the dash at 404; claim sm4sh.peach.bomber-start)
        if (s_ktype == 0x67 && !strcmp(sm4sh_char(c->w, e)->base.name, "peach")) {
            sm4sh_set_situation(c->w, e, SM_AIR);
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
        }
        // type 0xA after the rise (frame 30, the flag 0x2100000d off): the root motion stops, the control is off and the stop energy
        // is on (mask 250 in sp_littlemac_hi_*), gravity falls on from the carried speed
        if (s_ktype == 0xA && !strcmp(sm4sh_char(c->w, e)->base.name, "littlemac") && sm4sh_ext(e)->mw.special == 2) {
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_ext(e)->en[S4_KE_MOTION].speed[0] = sm4sh_ext(e)->en[S4_KE_MOTION].speed[1] = 0.0F;
        }
        if (s_was_ground) {
            s_was_ground = false;
            sm4sh_set_situation(c->w, e, SM_AIR);
            sm4sh_ext(e)->mw.air_start = 1;
            sm4sh_ext(e)->mw.takeoff_skip = 1;
            f32 k = !strcmp(sm4sh_char(c->w, e)->base.name, "peach") ? 0.0F : sm4sh_work_float(c->w, e, 0x08000000u);
            if (k > 0.0F) sm4sh_ext(e)->en[S4_KE_MOTION].mul_x = k;
        }
        break;
    default: break;
    }
}

// --- Peach's float (claims sm4sh.peach.float-*) -------------------------------------------------------------------------------------------------
// Her status 0x15E (msc_first + 0xC, the Fuwafuwa motion, kinetic 0x6E) is entered from the common air jump check through the two hooks her MSC
// puts in its globals (ref: msc script_59 calls G43 before the air jumps and G44 after them; peach script_2311 / 2312): in the air, once an
// airtime (instance flag 0x20000079, set by the float's main), G43 with the jump button held and the stick past the squat line down (common
// 0x1A), G44 with the jump button held, or (tap jump) the stick past the jump line up (common 0x1F), while falling (the energies' sum y < 0:
// sp_peach_float_hold 411, the first tick of the fall after the full hop's apex).
#define PEACH_FLOAT_USED 0x20000079u
// No script of hers clears the flag (script_2292, the float's main, only sets it): the game's own code gives the float back on the ground. A status
// begun on the ground clears it (sp_peach_float_ground: she floats from the ground at 335, lands at 448, and floats again at 610 and 805; ours refused
// both, the flag still up from the first: playtest 2026-12-28 18:44 "float from the ground is missing"; claim sm4sh.peach.float-ground-reset)
void sm4sh_msc_s4m_float_reset(World *w, Entity *e)
{
    if (e->situation != SM_GROUND || strcmp(sm4sh_char(w, e)->base.name, "peach")) return;
    if (sm4sh_work_flag(w, e, PEACH_FLOAT_USED)) sm4sh_work_flag_set(w, e, PEACH_FLOAT_USED, false);
}

// Jigglypuff's air Pound (SpecialS in the air, kinetic type 0x32: the game's code, no native for it). The game script's status int 0x11000002
// phases it, read before this tick's script step: 0 the start (the jump's rise falling on, the air control braking), 1 from frame 12 the lunge
// (the stop energy at the S row's column 3 (2.6) ahead times column 4 (0.8) a tick, 2.08 on its first; the gravity energy held at 0, the control
// off: the probe's mask 250), 2 from frame 30 the end (the gravity back from 0, the stop's speed held, 0.0468). sp_purin_s_air_miss 403 .. 434:
// 2.08, 1.664 .. 0.0468 from x -59.70 to -48.84 at y 11.27, then the fall. The playtest of 2026-12-28 ("no sideways momentum"; the sim kept
// her in place and let her fall). Claim sm4sh.purin.pound-air-lunge.
void sm4sh_msc_s4m_pound_air(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (strcmp(ch->base.name, "purin")) return;
    if (e->situation != SM_AIR || x->kinetic_type != 0x32 || ch->msc_first <= 0 || x->status != ch->msc_first + 1 || !sm4sh_msc_approx(w, e)) {
        x->mw.pound_phase = 0;
        return;
    }
    const s32 ph = x->mw.pound_phase;
    x->mw.pound_phase = (u8)sm4sh_work_int(w, e, 0x11000002u);   // (the phase the script gives this tick: it acts from the next one)
    Sm4shEnergy *st = &x->en[S4_KE_STOP], *gr = &x->en[S4_KE_GRAVITY];
    if (ph == 1) {
        if (!((x->en_on >> S4_KE_STOP) & 1)) {   // the lunge's first tick
            sm4sh_energy_reset(w, e, S4_KE_STOP, 0, sm4sh_work_float(w, e, 0x08000003u) * (f32)e->posture.facing, 0.0F);
            st->stable[0] = 0.0F;
            st->brake[0] = 0.0F;
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
            gr->speed[0] = gr->speed[1] = 0.0F;
            gr->accel[1] = 0.0F;
        }
        st->speed[0] *= sm4sh_work_float(w, e, 0x08000004u);
    } else if (ph == 2 && gr->accel[1] == 0.0F) {
        gr->accel[1] = -sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
    }
}

// Jigglypuff's Rollout spins the ball by the game's code, not its motions (they stand at frame 0, rate 0: claim sm4sh.s4m.rate-zero). The
// hurtboxes of the six recordings turn about RotN by, a tick: in the charge loop (0x157) the charge's roll speed at its status frame f
// (sm4sh_msc_s4m roll speed: 0.3 + 4.2 f / 45) / 5 radians (5.58 degrees at f 2 .. 51.57 at 45, sp_purin_n_full_miss 407 .. 450), held at the
// full charge's (0x158, 51.57); rolling (0x159 on the floor, 0x15A in the air, 0x15B the turn) the speed it had the tick before / 2.5 radians
// (0.3: 6.88, 1.7: 38.96, 4.5: 103.13; the air roll's braking speed a tick behind, sp_purin_n_air_miss 411 ..), forward. The end (0x15C) and the
// bounce (0x15D) stand up again in their own motions. The playtest of 2026-12-28 ("frozen in an animation instead of rotating"). Presentation and
// the boxes on the body's bones alike; claim sm4sh.purin.rollout-spin.
void sm4sh_msc_s4m_roll_spin(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (strcmp(ch->base.name, "purin")) return;
    Sm4shExt *x = sm4sh_ext(e);
    const s32 rel = ch->msc_first > 0 ? x->status - ch->msc_first : -1;
    if (!sm4sh_msc_approx(w, e) || !(rel == 0 || (rel >= 5 && rel <= 9))) {
        x->mw.rl_spin = x->mw.rl_rate = 0.0F;
        return;
    }
    const f32 deg = 57.29578F;
    const f32 lo = sm4sh_work_float(w, e, 0x08000001u), hi = sm4sh_work_float(w, e, 0x08000002u), top = sm4sh_work_float(w, e, 0x08000007u);
    if (rel == 0) {   // the start: no spin, but the charge's first turn (its speed at frame 0 / 5) comes with the next status's first (406: 7.94)
        x->mw.rl_spin = 0.0F;
        x->mw.rl_rate = lo * (deg / 5.0F);
        return;
    }
    // (run before the tick's energies move: the roll turns by the speed the tick starts with, the charge by its status frame)
    f32 turn;
    if (rel == 5 || rel == 6) {
        f32 f = rel == 6 ? top : (f32)x->status_frame;
        if (f > top) f = top;
        turn = (top > 0.0F ? lo + (hi - lo) * f / top : lo) * (deg / 5.0F);
    } else {
        f32 s[2];
        sm4sh_sum_speed(e, s);
        turn = (s[0] < 0.0F ? -s[0] : s[0]) * (deg / 2.5F);
    }
    x->mw.rl_spin += x->mw.rl_rate + turn;
    x->mw.rl_rate = 0.0F;
    while (x->mw.rl_spin >= 360.0F) x->mw.rl_spin -= 360.0F;
}

s32 sm4sh_msc_s4m_float(World *w, Entity *e, bool after_jumps)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (strcmp(ch->base.name, "peach") || e->situation != SM_AIR || ch->msc_first <= 0) return -1;
    if (sm4sh_work_flag(w, e, PEACH_FLOAT_USED)) return -1;
    const Sm4shExt *x = sm4sh_cext(e);
    // from an MSC status the hooks read its transition terms (0x1E00003F the button's jump, 0x1E00003E the stick's); the common C statuses
    // that run this check have both on
    const bool msc = sm4sh_msc_status(w, e, x->status);
    const bool t_button = !msc || sm4sh_work_flag(w, e, 0x1E00003Fu), t_stick = !msc || sm4sh_work_flag(w, e, 0x1E00003Eu);
    const bool held = (x->pad.button >> 2) & 1;
    bool go;
    if (!after_jumps) {
        go = t_button && held && x->pad.stick[1] <= sm4sh_cp(w, e, 0x1A);
    } else {
        f32 s[2];
        sm4sh_sum_speed(e, s);
        const bool tap = sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_TAP_JUMP, true);
        go = s[1] < 0.0F && ((t_button && held) || (t_stick && tap && x->pad.stick[1] >= sm4sh_cp(w, e, 0x1F)));
    }
    if (!go) return -1;
    sm4sh_ext(e)->mw.special = 3;   // (an MSC status past the four specials runs with the special it names: none of the float's reads is a row's)
    return ch->msc_first + 0xC;
}

