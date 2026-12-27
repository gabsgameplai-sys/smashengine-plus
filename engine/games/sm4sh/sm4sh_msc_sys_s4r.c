// sm4sh_msc_sys_s4r.c — natives and rules of Ryu's specials (tasks PB-S4-RYU, PB-S4-RYU2), bound from the Cemu systrace of the recordings
// tests/sm4sh/sp_ryu_*.txt. Tried before the shared table, only for Ryu. Each binding names the recording that showed it; the claims
// are in research/sm4sh/claims.toml (sm4sh.ryu.*).
#include <math.h>
#include <string.h>

#include "sm_env.h"

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_msc_s4r_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return !strcmp(sm4sh_char(w, e)->base.name, "ryu");
}

bool sm4sh_msc_s4r_focus_status(const World *w, const Entity *e, s32 status)
{
    return sm4sh_msc_s4r_fighter(w, e) && status == sm4sh_char(w, e)->msc_first + 3;
}

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4r(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4r_fighter(c->w, c->e)) return false;
    Sm4shExt *x = sm4sh_ext(c->e);
    switch (SYS(id, n ? a[0] : 0)) {
    // StatusModule::change_status asked by a status's own script: the next status's first main sees sys 0xE selector 0xC (the commands were
    // cleared) as 0, the common group's start of a special as 1 (sp_ryu_hi_tap 320: 1, 328 after 0x154 -> 0x15c: 0; claim sm4sh.msc.changing-flag).
    // With it 1 the Shoryuken's main cleared the trigger buffer on its first tick and the special button's release (bit 8) was gone at once.
    case SYS(0x18, 3):
        x->mw.by_script = 1;
        return false;
    // ArticleModule is_exist (sp_ryu_n_tap 320: `20: 1 0 -> 0`, the Hadoken not out): the neutral special's start checks it before it makes one
    case SYS(0x20, 1):
        *ret = n >= 2 && sm4sh_art_alive(c->w, c->e, (s32)a[1]);
        return true;
    // ArticleModule generate: once in a status. The landing's motion switch (the air special's motion to the ground one) restarts the motion script from
    // its frame and it sets the generate flag again; the game makes no second Hadoken (sp_ryu_n_air 381: the flag reads 0 on the next tick)
    case SYS(0x20, 0x2710):
        if (x->mw.gen_wait & 0x80) {
            *ret = 0;
            return true;
        }
        x->mw.gen_wait = 0x80;
        return false;
    // KineticModule 0x15 (energy 3, 0, 0), the Tatsumaki's stop-energy setup after its speed (0xE), accel (0xF) and brake (0x10): leaves the speed alone
    // (sp_ryu_s_tap 332 .. 347: 1.5 every tick); the shared table reads it as a limit of 0 and stops the fighter at once
    case SYS(0x10, 0x15):
        *ret = 0;
        return true;
    case SYS(0x0E, 0xC):
        *ret = x->mw.changing && !x->mw.script_change;
        return true;
    default: return false;
    }
}

// The strength of the neutral, side and up specials (statuses +0, +1, +2; status int 2: 2 the light one, 1 the middle, 0 the strong, which the
// Hadoken takes as its instance int 8 and the Tatsumaki's and Shoryuken's scripts read). The MSC sets the int to 0 at the start and no native
// writes it again: the game's code sets it from how long the special button has been held, so a press that goes up early keeps the lower
// strength (sp_ryu_hi_tap: released after 2 ticks, 13 damage; sp_ryu_hi_hold: held 12, 15; sp_ryu_n_tap / _hold8 / _hold30: Hadoken W, M, S;
// sp_ryu_s_tap / _hold: W, M; claim sm4sh.ryu.strength-hold). The limits are fitted to 20 recordings of holds from 2 to 30 ticks: the count of
// ticks the button has been seen held since the status began (the press tick is not counted): above the first limit the strength is M, above the
// second S. The neutral and side specials' second limit is the same (a press still down on the tick the Hadoken or the Tatsumaki is made, 12 ticks
// after it began, is S; released on that tick, M).
static const u8 kHoldLimits[3][2] = { { 4, 11 }, { 5, 11 }, { 2, 4 } };

void sm4sh_msc_s4r_exec(World *w, Entity *e)
{
    if (!sm4sh_msc_s4r_fighter(w, e)) return;
    Sm4shExt *x = sm4sh_ext(e);
    s32 k = x->status - sm4sh_char(w, e)->msc_first;
    if (k < 0 || k > 2) {
        x->mw.hold = 0;
        return;
    }
    if (x->mw.hold == 0) x->mw.ryu_air = e->situation != SM_GROUND;   // (the Shoryuken's rise scale depends on where the move began)
    if (!(x->pad.button & 0x2)) return;   // (released: the strength stays)
    if (x->mw.hold < 255) x->mw.hold++;
    x->mw.sint[2] = x->mw.hold > kHoldLimits[k][1] ? 0 : x->mw.hold > kHoldLimits[k][0] ? 1 : 2;
}

// The Shoryuken's rise is its motion's root translation times the strength's scale: the Up special's row columns 6 .. 8 (0.5, 0.75, 1.0) for
// the light, middle and strong one (sp_ryu_hi_tap: half of sp_ryu_hi_hold's 1.3904 / 4.951 on every tick; claim sm4sh.ryu.shoryuken-rise).
f32 sm4sh_msc_s4r_rise_scale(World *w, Entity *e)
{
    s32 lvl = sm4sh_ext(e)->mw.sint[2];
    return sm4sh_work_float(w, e, 0x08000000u | (u32)(6 + (lvl < 0 ? 0 : lvl > 2 ? 2 : 2 - lvl)));
}

// The rise's vertical scale: the strength's from the start of the status until the motion's frame 26, the root motion's own after it (sp_ryu_hi_tap:
// y 0.5 x its animation to tick 346 (frame 26), its raw -0.3405 from 347; the horizontal part keeps the strength's scale throughout). In the air the
// vertical scale is the Up special's row column 12 .. 14 times column 18 (sp_ryu_hi_air: 1.05 = 0.75 x 1.4 for the light one).
void sm4sh_msc_s4r_kinetics(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status != sm4sh_char(w, e)->msc_first + 10 || x->en[S4_KE_MOTION].mul_x <= 0.0F) return;
    s32 lvl = x->mw.sint[2];
    u32 k = (u32)(lvl < 0 ? 0 : lvl > 2 ? 2 : 2 - lvl);
    f32 y = x->mw.ryu_air ? sm4sh_work_float(w, e, 0x08000000u | (12 + k)) * sm4sh_work_float(w, e, 0x08000012u) : x->en[S4_KE_MOTION].mul_x;
    x->en[S4_KE_MOTION].mul_y = x->frame >= 27.0F ? 1.0F : y;
}

// Which energies a status's kinetic type leaves on, after the shared switch (the energy mask the trace shows, claim sm4sh.ryu.shoryuken-kinetics):
// the fall after the rise (0x15d, type 0x32) has gravity and control but no root motion, the landing (0x15e, type 6) only the stop energy
// (sp_ryu_hi_tap 354: mask 246, 362: 248).
void sm4sh_msc_s4r_kinetic_type(World *w, Entity *e, s32 type)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 first = sm4sh_char(w, e)->msc_first;
    if (x->status == first + 11 && type == 0) sm4sh_energy_enable(e, S4_KE_MOTION, false);
    // the Tatsumaki's end (0x15a, type 6) that begins in the air and lands: the carried speed stays in the stop energy, which the status's script brakes
    // (sys 0x10 selector 0x10: 0.0444 a tick), not in a motion energy braked by the ground friction (sp_ryu_s_air 397: e3 0.595, 0.55, 0.505 ..)
    if (x->status == first + 8 && type == 6) {
        f32 sx = x->en[S4_KE_MOTION].speed[0];
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        sm4sh_energy_reset(w, e, S4_KE_STOP, 0, sx, 0.0F);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
    }
    if (x->status == first + 12 && type == 6) {
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
    }
}
