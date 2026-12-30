// sm4sh_msc_sys_s47.c — natives of the MSC bound and checked against the game's systrace on Fox's specials (task S4-7).
//
// Every selector here was called by Fox's Up B (Fire Fox), Side B (Illusion), Down B or Neutral B in a Cemu recording
// (tests/sm4sh/natives/sp_fox_*.txt and the proj_* scripts, probes/cemu/run_probe.py --systrace), and the sim's
// native-call log (sm4shsim --msc-trace) equals the game's for it (tools/sm4/smsysdiff). The meaning of a selector is what
// the bytecode does with the result (tools/sm4sh_msc_dec.py) and what the game returned; the module name is Ultimate's
// where the shape matches. A `stub` returns what the game returned and does nothing: the comment says why that is safe.
// Claim ids are in research/sm4sh/claims.toml (sm4sh.s47.*).
#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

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

// Every transition term of Fox's specials reads enabled until a script makes it unable, but 0x1B and 0x1C (the landing and light
// landing terms the air group's script_50 reads): they read off in every sample, ground and air, with the term group 9 (which the
// statuses' script_101 enables on the ground and makes unable in the air) either way. The group natives (sys 0x16 selectors 0x19 /
// 0x1A) are stored, not applied: the game makes groups 0..7 unable at spawn, which no term read in a special tells apart from the
// terms' own state. Claim sm4sh.s47.term-groups.
void sm4sh_msc_terms_default(u32 terms[8], u32 *groups)
{
    memset(terms, 0xFF, 8 * sizeof terms[0]);
    terms[0x1B >> 5] &= ~(1u << (0x1B & 31));
    terms[0x1C >> 5] &= ~(1u << (0x1C & 31));
    *groups = 0;
}

static bool s47_bind(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret, bool exact);

// The native `id` / selector a[0] with its arguments; true when bound here, with the result in *ret.
// (sm4sh_msc_sys_s47 and s47_bind are the names tools/sm4sh_native_census.py reads the verified bindings of this file under.)
bool sm4sh_msc_sys_s47(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    // An approximate special (research/sm4sh/divergences.toml) gets only the natives that moved here from its table (the math, the
    // energy resets, the flags, the floor normal); everything else is for the exact ones, whose behaviour the recordings checked.
    // (The roster-wide fallback, sm4sh_msc_sys_wide.c, reaches a further subset through sm4sh_msc_sys_s47_wide when nothing else binds.)
    const bool exact = !sm4sh_msc_approx(c->w, c->e);
    if (!exact) {
        bool moved = (id == 0x0A && (sel == 1 || sel == 4 || sel == 5 || sel == 7)) || (id == 0x10 && (sel == 0xE || sel == 0x10 || sel == 0x14)) ||
                     (id == 0x16 && (sel == 0x11 || sel == 0x12)) || (id == 0x1B && (sel == 5 || sel == 6));
        if (!moved) return false;
    }
    return s47_bind(c, id, a, n, ret, exact);
}

// The roster-wide subset (PB-S-MSC, claim sm4sh.msc.wide-s47): the bindings above whose meaning the Fox recordings fixed and that
// hold for any fighter (the same common-library call sites in every fighter file), for a special this file otherwise leaves out.
bool sm4sh_msc_sys_s47_wide(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    switch (SYS(id, sel)) {
    case SYS(0x16, 0x19): case SYS(0x16, 0x1A):                          // the term groups (stored)
    case SYS(0x1A, 0x2711): case SYS(0x1A, 0x2712): case SYS(0x1A, 0x2713): case SYS(0x1A, 0x2724): case SYS(0x1A, 0x2726):
    case SYS(0x14, 5):                                                   // the facing from the stick
    case SYS(0x10, 0x2712):                                              // is_enable_energy
    case SYS(0x19, 0x2710): case SYS(0x0C, 6): case SYS(0x0C, 0x23):
    case SYS(0x21, 0x86): case SYS(0x21, 0x18): case SYS(0x21, 0x09): case SYS(0x21, 0x0A): case SYS(0x21, 0x0C):
    case SYS(0x3E, 0): case SYS(0x3E, 1): case SYS(0x3E, 4): case SYS(0x3E, 5): case SYS(0x3E, 0x0F): case SYS(0x3E, 0x10): case SYS(0x3E, 0x16):
    case SYS(0x3E, 0x11): case SYS(0x3E, 0x25):
        return s47_bind(c, id, a, n, ret, !sm4sh_msc_approx(c->w, c->e));
    case SYS(0x12, 0):   // the form without a kind only: the approximate table answers the one with a kind
        return n < 2 && s47_bind(c, id, a, n, ret, !sm4sh_msc_approx(c->w, c->e));
    default:
        return false;
    }
}

static bool s47_bind(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret, bool exact)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    switch (SYS(id, sel)) {
    // --- math (Fire Fox aims with it): 1 atan2(y, x), 4 cos, 5 sin, 7 the angle between two vectors. The game's atan2 is one ulp above
    // ours on 0.7, 0.7 and its cos(pi / 2) is -0 where ours is -4e-8: smsysdiff --ulp 2 treats both as equal, claim sm4sh.s47.trig ---
    case SYS(0x0A, 1):
        *ret = n >= 3 ? asu(sm4sh_atan2(asf(a[1]), asf(a[2]))) : 0;
        return true;
    case SYS(0x0A, 4): case SYS(0x0A, 5): {
        f32 sn = 0.0F, cs = 1.0F;
        if (n >= 2) sm4sh_sincos(asf(a[1]), &sn, &cs);
        *ret = asu(sel == 4 ? cs : sn);
        return true;
    }
    case SYS(0x0A, 7):
        if (n >= 5) {
            f32 ax = asf(a[1]), ay = asf(a[2]), bx = asf(a[3]), by = asf(a[4]);
            f32 cr = ax * by - ay * bx;
            *ret = asu(sm4sh_atan2(cr < 0.0F ? -cr : cr, ax * bx + ay * by));
        }
        return true;
    // --- KineticModule: reset an energy (energy, reset type, speed x, y, ...), its brake (0x10) and its limit (0x14): Fire Fox and
    // Illusion set the stop energy with them; 0x14 is a limit, not the stable speed the approximate table had it as (a stable speed above the
    // speed would stop the brake), claim sm4sh.s47.kin-params ---
    case SYS(0x10, 0xE):
        if (n >= 5) {
            sm4sh_energy_reset(w, e, (s32)a[1], (s32)a[2], asf(a[3]), asf(a[4]));
            // (the script's reset of the motion energy mid-motion: its next step is from TransN 0, claim sm4sh.kinetic.motion-code-reset;
            // the natives' own resets (the approximate specials') keep the step from the frame before, as they were fitted)
            if ((s32)a[1] == S4_KE_MOTION) sm4sh_ext(e)->en[S4_KE_MOTION].mflags = S4_MOTF_FROM_ZERO;
        }
        return true;
    case SYS(0x10, 0x10): case SYS(0x10, 0x14):
        if (n >= 3) sm4sh_energy_param(e, (s32)a[1], sel == 0x10 ? 0 : exact ? 2 : 1, asf(a[2]), n >= 4 ? asf(a[3]) : 0.0F, n < 4);
        return true;
    // --- WorkModule: on_flag, off_flag ---
    case SYS(0x16, 0x11):
        if (n >= 2) sm4sh_work_flag_set(w, e, a[1], true);
        return true;
    case SYS(0x16, 0x12):
        if (n >= 2) sm4sh_work_flag_set(w, e, a[1], false);
        return true;
    // --- GroundModule's floor normal (x, y): Fire Fox's flight angle reads it on the ground ---
    case SYS(0x1B, 5):
        *ret = asu(e->situation == SM_GROUND ? e->coll.floor_normal.x : 0.0F);
        return true;
    case SYS(0x1B, 6):
        *ret = asu(e->situation == SM_GROUND ? e->coll.floor_normal.y : 1.0F);
        return true;
    // --- MotionModule: the current motion's end frame (an int: the probe's sm4sh.motion_end_frame), claim sm4sh.s47.motion-end ---
    case SYS(0x12, 0): {
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        f32 end = m && m->end_fixed > 0.0F ? m->end_fixed : m && m->clip ? m->end : x->end_override;
        *ret = x->motion >= 0 ? (u32)(s32)end : 0;
        return true;
    }
    // --- PostureModule: the facing from the stick (the sign of its x, unchanged when it is 0), claim sm4sh.s47.stick-lr ---
    // A stick inside +-0.125 (the 2026-12-28 playtest's resting values, 1/80 .. 9/80, turned Mr. Game & Watch round in his bucket's main, which calls
    // this every tick for any stick and leaves the facing to its cooldown) is no direction: claim sm4sh.s47.stick-lr-zone
    case SYS(0x14, 5):
        if (x->pad.stick[0] >= 0.125F) e->posture.facing = 1;
        else if (x->pad.stick[0] <= -0.125F) e->posture.facing = -1;
        return true;
    // --- sys 0x19 selector 0x2710 (arg 0): called once a tick by Fire Fox's start after it stores the turn so far; the game returns 1.
    // Fox's and Falco's hold (their status 0x154's line 8, falco.mscsb script 2309) stores the lean so far in float 0x1000008 before the call:
    // the body shows it the tick after (sp_falco_hi_air_down 367 .. 371: 12.5, 25.1 .. 62.7 degrees, the values of 366 .. 370), claim
    // sm4sh.fox.hi-lean. The other callers (Samus, Wario, Duck Hunt, Bowser Jr.) are not read: only the return value for them.
    case SYS(0x19, 0x2710): {
        *ret = 1;
        const char *nm = sm4sh_char(w, e)->base.name;
        if (!strcmp(nm, "fox") || !strcmp(nm, "falco")) {
            x->body_rot = x->body_rot_next;
            x->body_rot_next = sm4sh_work_float(w, e, 0x1000008u);
            x->body_rot_end = 0;
        }
        return true;
    }
    // --- ModelModule-side: sys 0xC selector 6, the body's turn in degrees about the model's x (RotN; nose down positive): Fire Fox's and
    // Fire Bird's rush call it with 360 - the flight angle, the boxes and hurtboxes on the turned body (claim sm4sh.fox.hi-lean); returns 0 ---
    case SYS(0x0C, 6):
        if (n >= 2) x->body_rot = x->body_rot_next = asf(a[1]), x->body_rot_tick = w->tick + 1u, x->body_rot_status = x->status, x->body_rot_end = 0;
        return true;
    // --- StatusModule::status_kind_interrupt: the status the system asks for this frame (-1: none; the damage statuses are the C
    // side's), claim sm4sh.s47.interrupt ---
    case SYS(0x18, 0x0D):
        *ret = (u32)-1;
        return true;
    // --- KineticUtility::clear_unable_energy(energy): the energy is turned off, its speed gone and the status's type changes leave it off (Fire Fox's start clears the control
    // and motion energies the air status before it left on), claim sm4sh.s47.kutil-clear ---
    case SYS(0x35, 1):
        if (n >= 2 && a[1] < S4_KE_COUNT) {
            sm4sh_energy_enable(e, (s32)a[1], false);
            x->en[a[1]].speed[0] = x->en[a[1]].speed[1] = 0.0F;
            x->mw.kclear |= (u8)(1u << a[1]);
        }
        return true;
    // --- WorkModule::unable / enable_transition_term_group(group): stored (Sm4shMscWork.tgroup), not applied to the terms, claim
    // sm4sh.s47.term-groups ---
    case SYS(0x16, 0x19):
    case SYS(0x16, 0x1A):
        if (n >= 2 && (a[1] >> 24) == 0x1F && (a[1] & 0xFFFFFF) < 32) {
            if (sel == 0x19) x->mw.tgroup |= 1u << (a[1] & 0xFFFFFF);
            else x->mw.tgroup &= ~(1u << (a[1] & 0xFFFFFF));
        }
        return true;
    // --- GroundModule: set_cliff_check(kind) and two more setters (0x2712, 0x2713) the statuses' init and mains call; nothing in the
    // sim reads them (the ledge catch is sm4sh_cliff.c's, below), claim sm4sh.s47.stubs ---
    case SYS(0x1A, 0x2711): case SYS(0x1A, 0x2712): case SYS(0x1A, 0x2713):
        return true;
    // --- GroundModule's ledge test (the air group's script_51 asks it): a ledge the fighter can catch is in reach. The C test
    // (sm4sh_cliff_check, claim sm4sh.cliff.catch-box) makes the catch too: the script's remaining conditions then only agree with it.
    // No recording has a catch yet (always 0 there), claim sm4sh.s47.cliff-test ---
    case SYS(0x1A, 0x2725):
        *ret = e->situation != SM_GROUND && sm4sh_cliff_check_script(w, e);
        return true;
    case SYS(0x1A, 0x2724):   // (never reached so far: the AND chain after the test; 1 = the ledge is catchable)
        *ret = 1;
        return true;
    case SYS(0x1A, 0x2726):   // GroundModule (arg a float, the stage's 0.86): 0 in every sample
        return true;
    // --- KineticModule::is_enable_energy(energy) in its second form (the selector 4 one takes the same id): Illusion asks for the
    // motion energy right after it changes the kinetic type, claim sm4sh.s47.kin-enabled ---
    case SYS(0x10, 0x2712):
        *ret = n >= 2 && a[1] < S4_KE_COUNT && ((x->en_on >> a[1]) & 1);
        return true;
    // --- ControlModule (sys 0xE) selectors 0x14 / 0x15, read by the stick-jump check (script_46) in the tick of an up flick: 0x14 (axis 0, limit
    // 0x14) answered 11 and 0x15 12 in both samples (the pad sweeps' up flicks from Wait, from rest and diagonal); the script stores their difference
    // (1) in work 0x1000007b. Constants until a sample says what the pair counts, claim sm4sh.s414.jump-flick-frames ---
    case SYS(0x0E, 0x14):
        *ret = 11;
        return true;
    case SYS(0x0E, 0x15):
        *ret = 12;
        return true;
    // --- sys 0x3E, called by the common status library on every fighter (module unknown; with items off the game returned a
    // constant for each selector in every sample: the item queries of a fighter holding nothing), claim sm4sh.s47.stubs ---
    case SYS(0x3E, 0): case SYS(0x3E, 1): case SYS(0x3E, 4): case SYS(0x3E, 5):
        return true;
    // (selector 0x16 the same: Yoshi's Egg Roll start asks it and gets 1, sp_yoshi_s_roll 380 / 399 / 410, items off)
    case SYS(0x3E, 0x0F): case SYS(0x3E, 0x10): case SYS(0x3E, 0x16):
        *ret = 1;
        return true;
    case SYS(0x3E, 0x11): case SYS(0x3E, 0x25):
        *ret = (u32)-1;
        return true;
    // --- sys 0x21 (the object's own natives) selector 0x86 (one argument): 0 in every sample (161 calls), selector 0x18, 9, 0xA, 0xC the same ---
    case SYS(0x21, 0x86): case SYS(0x21, 0x18): case SYS(0x21, 0x09): case SYS(0x21, 0x0A): case SYS(0x21, 0x0C):
        return true;
    // --- sys 0x0C selector 0x23 (a pose: the shine's body angle), 0 ---
    case SYS(0x0C, 0x23):
        return true;
    default:
        return false;
    }
}
