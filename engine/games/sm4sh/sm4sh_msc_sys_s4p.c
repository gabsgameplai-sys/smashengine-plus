// sm4sh_msc_sys_s4p.c — natives and rules of the specials of Lucario, Mewtwo and Meta Knight (task S4-27), bound from the Cemu systrace
// of their recordings (tests/sm4sh/sp_{lucario,mewtwo,metaknight}_*.txt). Tried after the Little Mac / Jigglypuff / Peach file and
// before the shared table, only for these three fighters. Each binding names the recording that showed it; the claims are in
// research/sm4sh/claims.toml (the S4-27 header).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_status.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static bool mk_cape(const World *w, const Entity *e)
{
    return !strcmp(sm4sh_char(w, e)->base.name, "metaknight") && sm4sh_cext(e)->mw.special == 3;
}

// Dimensional Cape's travel (Meta Knight's down special, kinetic type 0x6A: its start's game script sets it at frame 12, Set_Kinetic_Handler(106),
// and its end status 0x15C's init again): the control energy on the floor from the stick, the Lw row's column 2 (0.5) a tick times the stick up
// to column 3 (3.0), the stop energy off; carried into the end status, whose script turns gravity on at frame 5 and the control energy off at
// frame 10 (UNABLE_ENERGY(2)). s4a_mk_cape_fwd (stick right from the start): energy 2 0.5, 1.0 .. 3.0 from 403, 3.0 to 0x15C frame 10 (428),
// 70.5 units in all (-60 -> 10.5). The brake with the stick let go (column 0, 0.5) and the air version are not recorded (research/sm4sh
// claims sm4sh.metaknight.cape-move).
void sm4sh_msc_s4p_cape_move(World *w, Entity *e, f32 carried_x)
{
    if (!mk_cape(w, e)) return;
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_energy_enable(e, S4_KE_MOTION, false);
    sm4sh_energy_enable(e, S4_KE_STOP, false);
    sm4sh_energy_reset(w, e, S4_KE_CONTROL, 11 /* CTRL_MOVE */, carried_x, 0.0F);
    sm4sh_control_move_param(e, false, sm4sh_work_float(w, e, 0x08000002u));
    sm4sh_control_move_param(e, true, 0.0F);
    sm4sh_energy_param(e, S4_KE_CONTROL, 1, sm4sh_work_float(w, e, 0x08000003u), 0.0F, true);
    sm4sh_energy_param(e, S4_KE_CONTROL, 0, sm4sh_work_float(w, e, 0x08000000u), 0.0F, true);
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    x->kinetic_type = 0x6A;
}

// Drill Rush's steering (Meta Knight's side special, the rush 0x159, kinetic type 0x68): the root motion's forward speed goes along an angle the
// stick's y turns by the S row's column 3 (3 degrees) a tick, up or down, from the rush's first moving tick, up to 102 degrees (s4a_mk_rush_up:
// 3, 6 .. 102 degrees from 436 to 469, then 102 to the end at 479; s4a_mk_rush_down: -3 .. -66 degrees from 436 till the floor at 458). The
// 102 is the recording's (no row column gives it: a cap, or a turn of 34 frames). With the stick at rest the rush keeps its angle. The angle
// is the engine's (int 0x10FF0030, thousandths of a degree).
static const u32 kRushAngle = 0x10FF0030u;
#define RUSH_TURN_MAX 102.0F
void sm4sh_msc_s4p_rush_turn(World *w, Entity *e, f32 *mx, f32 *my)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (strcmp(sm4sh_char(w, e)->base.name, "metaknight") || x->mw.special != 1 || x->status != sm4sh_char(w, e)->msc_first + 7) return;
    f32 a = (f32)sm4sh_work_int(w, e, kRushAngle) / 1000.0F;
    f32 fwd = *mx * (f32)e->posture.facing;
    if (fwd != 0.0F && !sm4sh_cext(e)->stopped) {
        a += sm4sh_work_float(w, e, 0x08000003u) * x->pad.stick[1];
        if (a > RUSH_TURN_MAX) a = RUSH_TURN_MAX;
        if (a < -RUSH_TURN_MAX) a = -RUSH_TURN_MAX;
        sm4sh_work_int_set(w, e, kRushAngle, (s32)(a * 1000.0F + (a < 0.0F ? -0.5F : 0.5F)));
    }
    if (a == 0.0F) return;
    f32 sn, cs;
    sm4sh_sincos(a * 0.017453292F, &sn, &cs);
    *mx = fwd * cs * (f32)e->posture.facing;
    *my = fwd * sn;
}

// Drill Rush's lean: the model turns with the rush's angle, about the fighter's position (up for a positive angle on the side it faces). The
// game's boxes and joints stand where the unturned ones would, turned by the angle: sp_metaknight_s_air_up 444, the drill's box 14.13 from his
// position at 47.6 degrees where the unturned one is at 20.7 (the angle 27); 460, 102.0 against 27.3 (75). Claim sm4sh.metaknight.rush-lean.
f32 sm4sh_msc_s4p_rush_lean(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (strcmp(sm4sh_char(w, e)->base.name, "metaknight") || x->mw.special != 1 || x->status != sm4sh_char(w, e)->msc_first + 7) return 0.0F;
    return (f32)sm4sh_work_int((World *)w, (Entity *)e, kRushAngle) / 1000.0F;
}

// Mach Tornado's travel (Meta Knight's N, kinetic types 0x65 in the air and 0x64 on the floor): the control energy at the speed it had, the
// stick's acceleration and top speed from the N row (columns 5 / 6 in the air, 3 / 4 on the floor); no root motion, and no gravity on the
// floor. Claim sm4sh.metaknight.tornado-travel.
static void mk_tornado_control(World *w, Entity *e, f32 vx, u32 accel, u32 top, bool ground)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0 /* CTRL_FALL_ADJUST */, 0.0F, 0.0F);
    Sm4shEnergy *en = &x->en[S4_KE_CONTROL];
    en->speed[0] = vx;
    en->mul_x = sm4sh_work_float(w, e, accel);
    if (ground) en->add_x = 0.0F;
    en->stable[0] = sm4sh_work_float(w, e, top);
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    sm4sh_energy_enable(e, S4_KE_MOTION, false);
    x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
    if (ground) {
        sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
        x->en[S4_KE_GRAVITY].speed[0] = x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
    }
}

// Mach Tornado's mash: the presses of B are taken every 10 frames of the loop (the row's column 13): a press since the last take lifts the
// spin, the gravity energy's speed plus column 10 (1.0) before that tick's gravity (at most column 12, 1.4), and adds column 11 (10) to its
// spin rate, so the loop lasts longer (sp_metaknight_n_mash_drift, presses every 4 ticks from 394: taken at the loop's frames 10, 20, 30, 40,
// 411 -0.5 -> 0.42 after the 0.08 of gravity, the rate 63.0 -> 73.0; the loop ends at 453 against 431 unmashed; claim
// sm4sh.metaknight.tornado-mash). The game reads a press a tick late (the pad's trig_prev). Status work: sf[7] 1 a press waits, 2 taken on
// this tick; sf[5] the rate added so far. Called by the kinetic step before the gravity.
#define MK_MASH_WAIT 1.0F
#define MK_MASH_TAKEN 2.0F
static bool mk_tornado_loop(World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return x->mw.special == 0 && x->status == sm4sh_char(w, e)->msc_first + 5 && !strcmp(sm4sh_char(w, e)->base.name, "metaknight");
}

void sm4sh_msc_s4p_tornado_rise(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!mk_tornado_loop(w, e)) return;
    if (x->sf[7] == MK_MASH_TAKEN) x->sf[7] = 0.0F;
    if (x->pad.trig_prev & 0x2u) x->sf[7] = MK_MASH_WAIT;
    const s32 every = (s32)sm4sh_work_float(w, e, 0x0800000Du);
    if (x->sf[7] != MK_MASH_WAIT || every <= 0 || x->status_frame <= 0 || x->status_frame % every) return;
    x->sf[7] = MK_MASH_TAKEN;
    const f32 add = sm4sh_work_float(w, e, 0x0800000Bu);
    x->sf[5] += add;
    // (the take comes before the game's motion step: this tick's step is already the faster one, 411 frame 356.5 against 346.5)
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    x->frame += add;
    if (m && m->loops && m->end > 0.0F)
        while (x->frame >= m->end) x->frame -= m->end;
    if (!((x->en_on >> S4_KE_GRAVITY) & 1u)) return;
    f32 *vy = &x->en[S4_KE_GRAVITY].speed[1], cap = sm4sh_work_float(w, e, 0x0800000Cu);
    *vy += sm4sh_work_float(w, e, 0x0800000Au);
    if (*vy > cap) *vy = cap;
}

// Drill Rush meeting the floor (the rush, situation air at most: its game code sets status flag 0x2100000E and goes to its end 0x15A, whose init
// then bounces: control energy at the S row's column 7 (-1, back), gravity's at column 8 (2.5) up, motion 0x239; s4a_mk_rush_down 458, the
// rush steered down into the floor). The rush begun on the floor runs along it and doesn't end there (sp_metaknight_s_miss).
// Mach Tornado's wind: the game's own status code (not a script) asks for EffMetaknightMachTornado, id 0x03170013, following his joint 1 with
// the flag 0x8000, one tick into the spin (0x157: sp_n 388 the status, 389 the request; sp_n_air 400 / 401), and the slot frees 20 ticks into
// the end (0x158: sp_n 422 -> 442, sp_n_air 430 -> 450), so the spin's length (the mash's) does not matter. Presentation only; a hit out of
// the spin or the end takes it away at once. Claim sm4sh.metaknight.tornado-wind.
enum { MK_WIND_END_FRAME = 19 };
static void mk_tornado_wind(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->mw.special != 0 || strcmp(sm4sh_char(w, e)->base.name, "metaknight")) return;
    const s32 spin = sm4sh_char(w, e)->msc_first + 5;
    u32 ev[12] = { 0 };
    if (x->status == spin && x->status_frame == 1) {
        const f32 one = 1.0F;
        ev[0] = S4CODE_FOLLOW, ev[1] = 0x03170013u, ev[2] = 1;
        memcpy(&ev[9], &one, 4);
        ev[10] = S4CODE_FL_JOINT_FRAME, ev[11] = sm4sh_code_fx_handle((u32)w->tick, (s32)(e - w->entities));
        sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
        return;
    }
    const bool away = x->status_frame == 0 && (x->prev_status == spin || x->prev_status == spin + 1) && x->status != spin && x->status != spin + 1;
    if (away || (x->status == spin + 1 && x->status_frame == MK_WIND_END_FRAME)) {
        ev[0] = S4CODE_OFF_KIND, ev[1] = 0x03170013u, ev[10] = away ? S4CODE_FL_KILL : 0;
        sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
    }
}

s32 sm4sh_msc_s4p_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    mk_tornado_wind(w, e);
    if (strcmp(sm4sh_char(w, e)->base.name, "metaknight") || x->mw.special != 1 || x->status != sm4sh_char(w, e)->msc_first + 7) return -1;
    if (e->situation != SM_GROUND || sm4sh_work_int(w, e, kRushAngle) >= 0) return -1;
    sm4sh_work_flag_set(w, e, 0x2100000Eu, true);
    sm4sh_set_situation(w, e, SM_AIR);   // (the end's init sets the air kinetic type: the bounce's motion 0x239 doesn't move it along the floor)
    return x->status + 1;
}

// The cape's game-script kinetic commands (above): Set_Kinetic_Handler(106) in the start, UNABLE_ENERGY(2) in the end.
bool sm4sh_msc_s4p_acmd_kinetic(World *w, Entity *e, u32 opcode, const u32 *args, u32 nargs)
{
    if (nargs < 3 || !mk_cape(w, e)) return false;
    if (opcode == 0xE74D94EEu && args[2] == 0x6Au) {   // (after the kinetic step, as the momentum commands: the speed shows from the next tick, 403)
        Sm4shExt *x = sm4sh_ext(e);
        if (x->mom_defer) x->mom_pending |= 8;
        else sm4sh_change_kinetic(w, e, 0x6A);
        return true;
    }
    if (opcode == 0x15670DCCu && args[2] == 2u) {   // (likewise: the position stops on 428, the tick after)
        Sm4shExt *x = sm4sh_ext(e);
        if (x->mom_defer) x->mom_pending |= 16;
        else sm4sh_energy_enable(e, S4_KE_CONTROL, false), x->en[S4_KE_CONTROL].speed[0] = 0.0F;
        return true;
    }
    return false;
}

bool sm4sh_msc_s4p_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const char *nm = sm4sh_char(w, e)->base.name;
    return !strcmp(nm, "lucario") || !strcmp(nm, "mewtwo") || !strcmp(nm, "metaknight");
}

bool sm4sh_s4p_double_team(const World *w, const Entity *e)
{
    return e && sm4sh_msc_s4p_fighter(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "lucario");
}

// Shuttle Loop's root motion scale: the Hi row's column 7 (1.1) in the start status (+2), column 10 (1.08) in the air status (+12), from
// the third tick of a status (sp_metaknight_hi_miss 391 .. 396, sp_metaknight_hi_air 411: energy 0 x1.1 and x1.08 of the animation's;
// claim sm4sh.s4p.shuttle-scale)
static void mk_shuttle_scale(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->mw.special != 2) return;
    s32 rel = x->status - sm4sh_char(w, e)->msc_first;
    if (rel == 2 && x->status_frame >= 2) sm4sh_ext(e)->en[S4_KE_MOTION].mul_x = sm4sh_work_float(w, e, 0x08000007u);
    else if (rel == 12) sm4sh_ext(e)->en[S4_KE_MOTION].mul_x = sm4sh_work_float(w, e, 0x0800000Au);
}

// Teleport's move (Mewtwo, first status + 9) is intangible (the hurt body's status 2) for its 9 ticks (sp_mewtwo_hi_miss 398 .. 406: body
// state 'intangible'; claim sm4sh.s4p.teleport-xlu). Asked by the end of the MSC main (sm4sh_msc_main).
bool sm4sh_s4p_intangible(const World *w, const Entity *e)
{
    if (!sm4sh_msc_s4p_fighter(w, e) || strcmp(sm4sh_char(w, e)->base.name, "mewtwo")) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->mw.special == 2 && x->status == sm4sh_char(w, e)->msc_first + 9;
}

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4p(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4p_fighter(c->w, c->e)) return false;
    Entity *e = c->e;
    const Sm4shExt *x = sm4sh_cext(e);
    switch (SYS(id, n ? a[0] : 0)) {
    // MotionModule selector 0 (no argument): the motion's last frame as an integer (84 for Aura Sphere's hold, whose script divides it by
    // its charge time to set the rate: sp_lucario_n_charge_miss tick 403, 12:4 -> 3f6eeeef = 84 / 90; claim sm4sh.s4p.motion-end-frame)
    case SYS(0x12, 0): {
        const Sm4shMotionDef *m = sm4sh_motion_def(c->w, e, x->motion);
        *ret = m ? (u32)(s32)m->end : 0;
        return true;
    }
    // MotionModule selector 0x2711 (one float argument 0.0, called right after the motion change of a hold): no visible effect
    // (sp_lucario_n_charge_miss: the frame stays 0)
    case SYS(0x12, 0x2711):
        *ret = 0;
        return true;
    // KineticModule selectors 0 / 1 (x / y) with an energy id as the argument: that energy's speed (-1: the sum of them all, the shared table's);
    // Teleport's End reads energy 1 and gets 0 where the sum was 5.0 (sp_mewtwo_hi_miss 408: energy 1 [0, 0]; claim sm4sh.s4p.kinetic-energy-speed)
    case SYS(0x11, 0): case SYS(0x11, 1):
        if (n >= 2 && a[1] < S4_KE_COUNT) {
            f32 v = sm4sh_cext(e)->en[a[1]].speed[(n ? a[0] : 0) & 1];
            memcpy(ret, &v, sizeof v);
            return true;
        }
        return false;
    // MotionModule::set_rate of Mach Tornado's loop with a rate of 0 (its end: the script sets 0 once the rate has run down to the row's column 4's
    // threshold, sp_metaknight_n_tap_miss 431): kept, as the shared table ignores a rate that is not above 0
    case SYS(0x12, 4):
        if (n >= 2 && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 0 && x->status == sm4sh_char(c->w, e)->msc_first + 5) {
            f32 r;
            memcpy(&r, &a[1], sizeof r);
            if (r <= 0.0F) {
                sm4sh_ext(e)->rate = 0.0F;
                *ret = 0;
                return true;
            }
        }
        return false;
    // MotionModule selector 9: the motion's current rate (Mach Tornado's loop starts at 80, set from the row's column 2, and its main sets it
    // 1.7 lower each tick: sp_metaknight_n_air 415 .. reads 80.0, 78.3, 76.6; the trace's anim_rate is the same number; claim sm4sh.s4p.motion-rate)
    case SYS(0x13, 9): {
        // (the loop's spin-down is the engine's: the rate is the row's column 2 less 1.7 a tick of the status; without it the loop never ends)
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 0 && x->status == sm4sh_char(c->w, e)->msc_first + 5)
            if (x->rate > 0.0F) {
                // (what the main reads on this tick, with the mash's additions: sm4sh_msc_s4p_tornado_rise)
                f32 rd = sm4sh_work_float(c->w, e, 0x08000002u) - 1.7F * (f32)x->status_frame + x->sf[5];
                sm4sh_ext(e)->rate = rd - 1.7F;   // (and what the next tick's advance uses: the game takes it off before the motion steps)
                memcpy(ret, &rd, sizeof rd);
                return true;
            }
        f32 r = x->rate;
        memcpy(ret, &r, sizeof r);
        return true;
    }
    // MotionModule frame (selector 1) on the tick a looping motion wraps: the game's frame still stands at the end (16.0 for
    // SpecialHiMove, whose status leaves at frame >= 16: sp_lucario_hi_miss tick 435) and wraps after the scripts ran; ours has
    // wrapped already, so the end is added back (claim sm4sh.s4p.loop-frame)
    case SYS(0x13, 1):
        // Shuttle Loop's scale (see the kinetic type's hook below) from the status's second tick on
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && (x->kinetic_type == 0x40 || x->kinetic_type == 0x42))
            mk_shuttle_scale(c->w, e);
        if (x->motion_looped && !strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->status == sm4sh_char(c->w, e)->msc_first + 9) {   // (not Aura Sphere's Max loop, which the game reads wrapped: sp_lucario_n_tap_miss tick 573)
            const Sm4shMotionDef *m = sm4sh_motion_def(c->w, e, x->motion);
            f32 f = x->frame + (m ? m->end : 0.0F);
            memcpy(ret, &f, sizeof f);
            return true;
        }
        // and in the End status's first tick (its pre reads the frame before the motion changes: still 16.0)
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->status == sm4sh_char(c->w, e)->msc_first + 10 &&
            x->prev_status == sm4sh_char(c->w, e)->msc_first + 9 && x->status_frame == 0) {
            const Sm4shMotionDef *m = sm4sh_motion_def(c->w, e, 0x245);   // (SpecialHiMove)
            f32 f = m ? m->end : 0.0F;
            memcpy(ret, &f, sizeof f);
            return true;
        }
        return false;
    // StatusModule init_settings (selector 5) of Extreme Speed's rush (SpecialHiMove, from the ground too): situation kept (-1), ground
    // correct kind 7, cliff check kind 2: the fighter is in the air from that tick (sys 0x18 selector 1 reads 2 on the first tick and the
    // fighter rises at once; the start status, the same words with cliff check 0, stays on the floor) (sp_lucario_hi_miss tick 419; claim
    // sm4sh.s4p.rush-air). The shared table does the rest of the call.
    case SYS(0x18, 5):
        if (n >= 9 && a[1] == 0xFFFFFFFFu && a[3] == 7 && a[4] == 2 && e->situation == SM_GROUND) sm4sh_set_situation(c->w, e, SM_AIR);
        // Teleport's move (Mewtwo, first status + 9, the same words with the 2 in the last place): in the air from its first tick too
        // (sp_mewtwo_hi_miss 398: ground flag down, energy 3 [0, 5.0] at once; claim sm4sh.s4p.teleport-air)
        if (n >= 10 && a[1] == 0xFFFFFFFFu && a[3] == 7 && a[9] == 2 && e->situation == SM_GROUND &&
            !strcmp(sm4sh_char(c->w, e)->base.name, "mewtwo") && x->status == sm4sh_char(c->w, e)->msc_first + 9)
            sm4sh_set_situation(c->w, e, SM_AIR);
        // Teleport's move: the stop energy alone carries the aimed speed, 5.0 (the Hi row's column 4 over column 1) along the stick's direction
        // (straight up without one), constant for its 9 ticks; the End status (+ 10)'s script scales and brakes it by its own natives (sp_mewtwo_hi_miss 398 .. 416, sp_mewtwo_hi_dir 398 .. 410; claim sm4sh.s4p.teleport-speed)
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "mewtwo") && x->mw.special == 2 && n >= 10 &&
            x->status == sm4sh_char(c->w, e)->msc_first + 9) {
            f32 vx, vy;
            f32 mag = sm4sh_work_float(c->w, e, 0x08000004u) / sm4sh_work_float(c->w, e, 0x08000001u);
            f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
            f32 len = sm_sqrtf(sx * sx + sy * sy);
            if (len > 0.3F) vx = mag * sx / len, vy = mag * sy / len;
            else vx = 0.0F, vy = mag;
            sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, vx, vy);
            sm4sh_energy_param(e, S4_KE_STOP, 0, 0.0F, 0.0F, false);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        }
        // The End of Extreme Speed (first status + 10): the landing after its fall plays the animation at the Hi row's column 4 (0.5: 60
        // ticks for the 30 frames of LandingFallSpecial; Meta Knight's row has 1) -- the landing's lag is the animation's length over it,
        // in the instance float 0 that status.c reads (sp_lucario_hi_miss 517; claim sm4sh.s4p.hi-landing-rate)
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->status == sm4sh_char(c->w, e)->msc_first + 10 && x->mw.special == 2) {
            f32 r = sm4sh_work_float(c->w, e, 0x08000004u);
            const Sm4shMotionDef *lm = sm4sh_motion_def(c->w, e, S4M_LANDING_FALL_SPECIAL);
            f32 len = lm && lm->end > 1.0F ? lm->end : 30.0F;
            if (r > 0.0F) sm4sh_work_float_set(c->w, e, 0x00000000u, len / r);
        }
        return false;
    // CancelModule is_enable_cancel (0x23 selector 0x2713), the last native of the rush's main: the call after which the game switches
    // Extreme Speed's rush (SpecialHiMove, first status + 9) to its End (+ 10) once its looping motion has reached the end, 16 ticks
    // after it starts. The game's MSC makes no change_status call there (the change is the engine's side; the call log has none in
    // sp_lucario_hi_miss tick 435); claim sm4sh.s4p.rush-end
    case SYS(0x23, 0x2713):
        // the air Extreme Speed's start (SpecialAirHi, first status + 2): no gravity until the status flag 0x2100000E (its script sets it
        // at motion frame 12), then the fall accelerates by the Hi row's column 2 (0.015) from rest (sp_lucario_hi_air: energy 1 absent for
        // 13 ticks, -0.015, -0.03 .. after; claim sm4sh.s4p.hi-air-gravity)
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->status == sm4sh_char(c->w, e)->msc_first + 2 && e->situation != SM_GROUND) {
            if (!sm4sh_work_flag(c->w, e, 0x2100000Eu)) {
                sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
                sm4sh_gravity_accel(e, 0.0F);
                sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            } else {
                sm4sh_gravity_accel(e, sm4sh_work_float(c->w, e, 0x08000002u));
            }
        }
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->status == sm4sh_char(c->w, e)->msc_first + 9) {
            // the rush's speed (the stop energy alone; vertical up for a rush without a stick direction): 5.03 for the first 6 ticks,
            // then the energy brakes by 0.2828 a tick until the End status takes the speed into its gravity energy (sp_lucario_hi_miss
            // ticks 419 .. 434; fitted; claim sm4sh.s4p.rush-speed)
            if (x->status_frame == 0) sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, 0.0F, 5.03F);
            if (x->status_frame >= 5) sm4sh_energy_param(e, S4_KE_STOP, 0, 0.0F, 0.2828F, false);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            if (x->status_frame == 0) sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);   // (the start's fall is dropped)
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        }
        // (SpecialHiMove stands on its end frame since claim sm4sh.motion.hold-end: its end, not a wrap, ends the travel)
        if ((x->motion_looped || x->motion_ended) && !strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->status == sm4sh_char(c->w, e)->msc_first + 9)
            sm4sh_ext(e)->next_status = x->status + 1;
        return false;
    // StatusModule sel 0x2713 (the status's data) of the air Double Team: the vertical speed starts at the Lw row's column 0 (0.5) and falls
    // by its column 1 (0.03) a tick, instead of the jump's speed and the fighter's gravity (sp_lucario_lw_air: energy 1 0.5, 0.47, 0.44 ..
    // from the first tick; claim sm4sh.s4p.lw-air-gravity). The shared table does the rest of the call.
    case SYS(0x18, 0x2713):
        // Drill Rush's rush (Meta Knight, first status + 7: init_settings with situation 2, kinetic type 0x68, ground correct 5): in the air at the
        // floor's height with no gravity and no control, the motion energy alone (sp_metaknight_s_miss 415: energies 1 and 2 [0, 0])
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 1 && x->status == sm4sh_char(c->w, e)->msc_first + 7) {
            sm4sh_work_int_set(c->w, e, kRushAngle, 0);
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            sm4sh_energy_reset(c->w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        }
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "lucario") && x->mw.special == 3 && e->situation != SM_GROUND &&
            x->status == sm4sh_char(c->w, e)->msc_first + 3) {
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(c->w, e, 0x08000000u));
            sm4sh_gravity_accel(e, sm4sh_work_float(c->w, e, 0x08000001u));
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        }
        // Dimensional Cape's counter attack (Meta Knight, first status + 10) turns him round on its first tick, hit or miss
        // (sp_metaknight_lw_hit 427, sp_metaknight_lw_miss 418: facing 1 -> -1; claim sm4sh.s4p.cape-turn)
        if (!strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->status == sm4sh_char(c->w, e)->msc_first + 10 && x->mw.special == 3)
            e->posture.facing = -e->posture.facing;
        return false;
    // KineticModule::change_kinetic(0xA) of Lucario's air specials (N / S from a jump): the carried horizontal speed goes into the stop
    // energy (energy 3, braking by the air friction) and the control energy stays off, as after a kinetic-util clear: sp_lucario_s_air
    // (energy 3 [0.07, 0] on the first tick, energy 2 none; claim sm4sh.s4p.air-carry)
    case SYS(0x10, 0):
        if (n >= 2 && a[1] == 0xA && e->situation != SM_GROUND && !strcmp(sm4sh_char(c->w, e)->base.name, "lucario"))
            sm4sh_ext(e)->mw.kclear |= (u8)(1u << S4_KE_CONTROL);
        // Mach Tornado's end on the floor (0x158, script_107's change_kinetic(6)): the spin's speed slides on in the stop energy, braked by twice
        // his ground friction (sp_metaknight_n_drift 431 .. 448: 2.0, 1.89, 1.78 .. 0.13; claim sm4sh.metaknight.tornado-travel). An end begun
        // in the air that lands keeps the plain friction (sp_metaknight_n_mash_drift 473 ..: 0.899, 0.844, 0.789)
        if (n >= 2 && a[1] == 6 && e->situation == SM_GROUND && x->mw.special == 0 && x->status == sm4sh_char(c->w, e)->msc_first + 6 && x->status_frame == 0 &&
            !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight")) {
            sm4sh_change_kinetic(c->w, e, 6);
            sm4sh_ext(e)->en[S4_KE_STOP].brake[0] = 2.0F * sm4sh_fp(c->w, e, SM4SH_FP_GROUND_FRICTION);
            *ret = 0;
            return true;
        }
        // Shuttle Loop (Meta Knight's Hi, change_kinetic(0x40) in both situations): the root motion runs x the Hi row's column 7 (1.1) in x
        // and y (sp_metaknight_hi_miss: energy 0 [2.57, 2.833] at 397 where the animation gives 2.336, 2.575; claim sm4sh.s4p.shuttle-scale)
        if (n >= 2 && (a[1] == 0x40 || a[1] == 0x42) && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 2) {
            f32 carried[2];
            sm4sh_sum_speed(e, carried);
            sm4sh_change_kinetic(c->w, e, (s32)a[1]);   // (the scale starts after the first ticks: the frame read below)
            mk_shuttle_scale(c->w, e);
            if (e->situation != SM_GROUND) {   // in the air only the motion energy runs, holding the carried speed on the first tick (sp_metaknight_hi_air 410)
                sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
                sm4sh_energy_enable(e, S4_KE_CONTROL, false);
                sm4sh_ext(e)->en[S4_KE_GRAVITY].speed[0] = sm4sh_ext(e)->en[S4_KE_GRAVITY].speed[1] = 0.0F;
                sm4sh_ext(e)->en[S4_KE_CONTROL].speed[0] = sm4sh_ext(e)->en[S4_KE_CONTROL].speed[1] = 0.0F;
                sm4sh_ext(e)->en[S4_KE_MOTION].speed[0] = carried[0];
                sm4sh_ext(e)->en[S4_KE_MOTION].speed[1] = carried[1];
            }
            *ret = 0;
            return true;
        }
        // Drill Rush's start (Meta Knight's S, change_kinetic(0x66)): the root motion runs x the S row's column 0 (0.5: energy 0 -0.55 where the
        // animation gives -1.10; sp_metaknight_s_hit 373 ..; claim sm4sh.s4p.drill-scale)
        if (n >= 2 && a[1] == 0x66 && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 1) {
            sm4sh_change_kinetic(c->w, e, 0x66);
            sm4sh_ext(e)->en[S4_KE_MOTION].mul_x = sm4sh_work_float(c->w, e, 0x08000000u);
            *ret = 0;
            return true;
        }
        // Drill Rush's start in the air (change_kinetic(0x67)): no root motion and no control; the gravity energy starts at the S row's column 1
        // (1.0) and falls by column 2 (0.08) a tick, the carried x goes on, times column 0 (0.5), in the stop energy unbraked (s4a_mk_rush_down
        // / _up 410 .. 434: energy 1 1.0, 0.92 .. -0.92; energy 3 0.037 from the jump's 0.075). The fall's floor (column 7, -1) is not reached there.
        if (n >= 2 && a[1] == 0x67 && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 1 && e->situation != SM_GROUND) {
            f32 carried[2];
            sm4sh_sum_speed(e, carried);
            sm4sh_change_kinetic(c->w, e, 0x67);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            sm4sh_ext(e)->en[S4_KE_CONTROL].speed[0] = sm4sh_ext(e)->en[S4_KE_CONTROL].speed[1] = 0.0F;
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(c->w, e, 0x08000001u));
            sm4sh_gravity_accel(e, -sm4sh_work_float(c->w, e, 0x08000002u));
            sm4sh_ext(e)->en[S4_KE_GRAVITY].stable[1] = -sm4sh_work_float(c->w, e, 0x08000007u);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0x16, carried[0] * sm4sh_work_float(c->w, e, 0x08000000u), 0.0F);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            *ret = 0;
            return true;
        }
        // Mach Tornado (Meta Knight's N, change_kinetic(0x65) in each of its statuses, the first from the floor too): the gravity energy gets
        // the row's column 0 (1.0, a hop) added to the carried speed at the start and falls on from there by column 8 (0.08 a tick) to column 9 (0.5), whatever
        // situation it began in (sp_metaknight_n_hit 390 .. 420: energy 1 [0, 1], 0.92 .. -0.5; claim sm4sh.s4p.mach-tornado-gravity)
        if (n >= 2 && a[1] == 0x65 && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 0) {
            f32 carried[2];
            sm4sh_sum_speed(e, carried);
            bool first = x->status == sm4sh_char(c->w, e)->msc_first;
            sm4sh_change_kinetic(c->w, e, 0x65);
            if (e->situation == SM_GROUND) sm4sh_set_situation(c->w, e, SM_AIR);
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, (first ? sm4sh_work_float(c->w, e, 0x08000000u) : 0.0F) + carried[1]);
            sm4sh_gravity_accel(e, -sm4sh_work_float(c->w, e, 0x08000008u));
            sm4sh_ext(e)->en[S4_KE_GRAVITY].stable[1] = sm4sh_work_float(c->w, e, 0x08000009u);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            // its travel: the control energy from the speed it has, the stick's acceleration the row's column 5 (0.1, with his air
            // acceleration's add 0.01) to column 6 (1.7); no root motion (sp_metaknight_n_drift 393 .. 408: energy 2 0.11, 0.22 .. 1.7, the
            // probe's mask 246; claim sm4sh.metaknight.tornado-travel)
            mk_tornado_control(c->w, e, carried[0], 0x08000005u, 0x08000006u, false);
            *ret = 0;
            return true;
        }
        // and on the floor (change_kinetic(0x64), the loop landed): the control energy alone, column 3 (0.12) a tick to column 4 (2.0), no
        // gravity (sp_metaknight_n_drift 417 .. 420: 1.7, 1.82, 1.94, 2.0, the mask 244)
        if (n >= 2 && a[1] == 0x64 && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 0) {
            f32 carried[2];
            sm4sh_sum_speed(e, carried);
            sm4sh_change_kinetic(c->w, e, 0x64);
            mk_tornado_control(c->w, e, carried[0], 0x08000003u, 0x08000004u, true);
            *ret = 0;
            return true;
        }
        return false;
    // KineticModule selector 0x2710 (x, y) in Drill Rush's end after the floor (0x15A's init with flag 0x2100000E: the S row's columns 7 and
    // 8): the bounce, the control energy's x (times the facing) and the gravity energy's y, off the floor (s4a_mk_rush_down 458: energy 2 -1,
    // energy 1 2.5, then gravity 0.11 a tick and the air friction)
    case SYS(0x10, 0x2710):
        if (n >= 3 && !strcmp(sm4sh_char(c->w, e)->base.name, "metaknight") && x->mw.special == 1) {
            f32 vx, vy;
            memcpy(&vx, &a[1], sizeof vx);
            memcpy(&vy, &a[2], sizeof vy);
            if (e->situation == SM_GROUND) sm4sh_set_situation(c->w, e, SM_AIR);
            sm4sh_energy_reset(c->w, e, S4_KE_CONTROL, 0 /* CTRL_FALL_ADJUST */, vx * (f32)e->posture.facing, 0.0F);
            sm4sh_energy_reset(c->w, e, S4_KE_GRAVITY, 0, 0.0F, vy);
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);   // (the init's KineticModule 3 just before: no motion energy in the bounce, 459 ..)
            *ret = 0;
            return true;
        }
        return false;
    // Module 0x2d selector 0x2710 with 2 (the first tick of Double Team's counter attack): the fighter passes through its opponent, 28
    // units forward (the Lw row's column 4, 28) and turns round: sp_lucario_lw_jab_mid tick 430, x 47.31 -> 75.31, facing 1 -> -1 while
    // Fox stands at 58.74 (claim sm4sh.s4p.double-team-warp). Answers 1.
    case SYS(0x2d, 0x2710):
        if (n >= 2 && a[1] == 2 && !strcmp(sm4sh_char(c->w, e)->base.name, "lucario")) {
            e->posture.pos.x += (f32)e->posture.facing * sm4sh_work_float(c->w, e, 0x08000004u);
            e->posture.facing = -e->posture.facing;
            // and runs back through it at 3.5 a tick (the stop energy alone: energy 3 holds [-3.5, 0] from this tick to the End status;
            // fitted, claim sm4sh.s4p.double-team-run)
            sm4sh_energy_reset(c->w, e, S4_KE_STOP, 0, 3.5F * (f32)e->posture.facing, 0.0F);
            sm4sh_energy_param(e, S4_KE_STOP, 0, 0.0F, 0.0F, false);   // (no brake)
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        }
        *ret = 1;
        return true;
    // Module 0x39 selector 0x2710 (one argument 0 or 1; called by the Split status's end callback when the motion has ended): 1 in all
    // 22 calls of the recordings, effects not modelled (claim sm4sh.s4p.sys39)
    case SYS(0x39, 0x2710):
        *ret = 1;
        return true;
    // ControlModule selector 0xC (the command buffer was cleared since the globals were read): the exact rule (the clears only), not
    // the approximate specials' "a change is in flight": the rush's end (a change the engine makes, no change_status call) reads 0
    // (sp_lucario_hi_miss tick 435; claim sm4sh.s4p.cmd-clear)
    case SYS(0x0E, 0xC):
        *ret = x->mw.cmd_clear;
        return true;
    default: break;
    }
    return false;
}
