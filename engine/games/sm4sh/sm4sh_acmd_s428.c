// sm4sh_acmd_s428.c — the game script's momentum commands (task S4-28), read from the Smash 4 ACMD dictionary
// (claim sm4sh.fmt.acmd-dictionary) and checked against the recordings of Sonic's and Zero Suit Samus's down air
// (tests/sm4sh/nrm_{sonic,szerosuit}_air2.txt, claim sm4sh.acmd.momentum).
//
//   Add/Set_Momentum(horizontal, vertical, mode)   mode 1 sets the control energy's x (times the facing) and the
//                                                  gravity energy's y; mode 0 adds (unverified)
//   Disallow_Certain_Movements(2) / Enable_Certain_Movements(2)
//                                                  type 2 stops / resumes the air control energy's own update
//
//   Add_Momentum(horizontal, vertical)              adds, in any status: x to the stop energy, y to gravity in the air
//                                                  (PB-S-ART3: Dedede's Super Dedede Jump; PB-W-S4-MECH8: Lucas's PK Fire)
//
// Other types and the other momentum commands (Add/Subtract_Momentum, the SPEED family) are left to a later task: no
// recording uses them yet.
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

static f32 as_f32(u32 w)
{
    f32 f;
    memcpy(&f, &w, sizeof f);
    return f;
}

// Sets the control energy's x (axes bit 0) and / or the gravity energy's y (bit 1). A command in the motion's advance (before the
// kinetic step) takes effect after that step: the recordings show the set speed on the tick but the position still moved by the
// old one. A command from a status's start (the motion's frame 0, after the kinetic step) applies at once.
static void set_speeds(Sm4shExt *x, f32 h, f32 v, int axes)
{
    if (x->mom_defer) {
        if (axes & 1) x->mom[0] = h;
        if (axes & 2) x->mom[1] = v;
        x->mom_pending |= (u8)axes;
        return;
    }
    if (axes & 1) x->en[S4_KE_CONTROL].speed[0] = h;
    if (axes & 2) x->en[S4_KE_GRAVITY].speed[1] = v;
}

// Called at the end of the kinetic step.
void sm4sh_acmd_momentum_apply(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->mom_pending) return;
    if (x->mom_pending & 1) x->en[S4_KE_CONTROL].speed[0] = x->mom[0];
    if (x->mom_pending & 2) x->en[S4_KE_GRAVITY].speed[1] = x->mom[1];
    if (x->mom_pending & 4) sm4sh_energy_add_momentum(w, e, x->mom[0], x->mom[1]);   // (Add_Momentum's: sm4sh_acmd_kinetic)
    if (x->mom_pending & 8) sm4sh_change_kinetic(w, e, 0x6A);   // (Meta Knight's Set_Kinetic_Handler(106) and UNABLE_ENERGY(2): sm4sh_msc_s4p_acmd_kinetic)
    if (x->mom_pending & 32) {   // (Sheik's kick's and the air dodge's Set_Kinetic_Handler(0): sm4sh_acmd_kinetic)
        if (x->kinetic_type == 0x50) x->motion2_kind = 0;   // (out of the air jump's rise: its speed is handed on, as at the second motion's end)
        sm4sh_change_kinetic(w, e, 0);
    }
    if (x->mom_pending & 16) sm4sh_energy_enable(e, S4_KE_CONTROL, false), x->en[S4_KE_CONTROL].speed[0] = 0.0F;
    x->mom_pending = 0;
}

bool sm4sh_acmd_kinetic(World *w, Entity *e, u32 opcode, const u32 *args, u32 nargs)
{
    Sm4shExt *x = sm4sh_ext(e);
    // Add_Momentum(horizontal, vertical) adds to the stop energy's x (times the facing) and, in the air, the gravity energy's y (on the
    // ground the stop energy's) after the kinetic step, in a special's status too: Dedede's SpecialHiJump frame 51 (-4: the recorded
    // gravity energy -1.338 -> -5.338 on the tick, the position still moved by the old speed, then braked toward the fall speed,
    // sp_dedede_hi_star 452), Lucas's PK Fire's recoil (sp_lucas_s_far 330, sp_lucas_s_air_far 332; sm4sh_energy_add_momentum and
    // claim sm4sh.acmd.add-momentum). Not
    // for the fighters whose specials' speeds are bound by hand (the sword fighters, s4m, s4n, s4p): their bindings carry these speeds
    // already (sp_lucario_lw_air, sp_marth_n_air_*, sp_metaknight_hi_air would take them twice, the last in the FallSpecial after it).
    // Set_Kinetic_Handler(0) in Sheik's Bouncing Fish kick (frame 8): the plain air fall from the kick's speed, after the kinetic step as the
    // momentum commands (sp_sheik_lw_air 425: the stop energy's 0.7174 x 0.9 = 0.6457 now the control energy's, braked by her air friction
    // from 426; claim sm4sh.sheik.fish-leap). The other fighters' uses of the command are not bound (their statuses' types stand).
    if (opcode == 0xE74D94EEu && nargs >= 3 && args[2] == 0u && x->kinetic_type == 0x6B && sm4sh_msc_approx(w, e) &&
        !strcmp(sm4sh_char(w, e)->base.name, "sheik")) {
        if (x->mom_defer) x->mom_pending |= 32;
        else sm4sh_change_kinetic(w, e, 0);
        return true;
    }
    // Set_Kinetic_Handler(0) / _Aerial(0) in the air dodge's game script (Ness's and Lucas's at frame 18, Mewtwo's 19, Yoshi's 17): the plain air
    // fall from the dodge's speed, after the kinetic step (jump_aerial_ness_dodge 370: the air jump's rise the dodge went on with, energy 0
    // (-0.027, 1.328) on that tick, is the control's and the gravity's from it; jump_aerial_yoshi_nair 549: 19 -> 0; claim sm4sh.jump.aerial-inherit)
    if ((opcode == 0xE74D94EEu || opcode == 0xAA02262Fu) && nargs >= 3 && args[2] == 0u && x->status == S4ST_ESCAPE_AIR && e->situation != SM_GROUND) {
        if (x->mom_defer) x->mom_pending |= 32;
        else {
            if (x->kinetic_type == 0x50) x->motion2_kind = 0;
            sm4sh_change_kinetic(w, e, 0);
        }
        return true;
    }
    if (opcode == 0xF1FBEFEEu) {
        if (nargs < 4) return false;
        if (sm4sh_msc_s4l_fighter(w, e) || sm4sh_msc_s4m_fighter(w, e) || sm4sh_msc_s4n_fighter(w, e) || sm4sh_msc_s4p_fighter(w, e))
            return false;
        x->mom[0] = as_f32(args[2]) * (f32)e->posture.facing, x->mom[1] = as_f32(args[3]);
        if (x->mom_defer) x->mom_pending |= 4;
        else sm4sh_energy_add_momentum(w, e, x->mom[0], x->mom[1]);
        return true;
    }
    // ADD_SPEED_NO_LIMIT(x, y): only Ike's Aether dive uses it (SpecialHi3 and its _C2 / _C3 variants, frame 0, right after CLR_SPEED_ALL; x is 0
    // in all three), so it is taken as that pair: every energy's speed cleared and the gravity energy's y set to it, past the fall speed's limit (the
    // gravity energy then brakes back toward the fall speed by the air brake, 0.009 a tick). sp_ike_hi_ground 443 .. 452, sp_ike_hi_air: -6.0 on the
    // dive's first tick (the place not yet moved), -5.991, -5.982 .. to the floor. Playtest 2026-12-23 ("gravity too weak": the dive fell from rest
    // by his gravity). Claim sm4sh.ike.aether-dive. The motion's loops don't run it again (the recordings brake on through 448's loop).
    if (opcode == 0x663DE182u) {
        if (nargs < 4) return false;
        for (int i = S4_KE_MOTION; i <= S4_KE_STOP; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        x->en[S4_KE_STOP].speed[0] = as_f32(args[2]) * (f32)e->posture.facing;
        x->en[S4_KE_GRAVITY].speed[1] = as_f32(args[3]);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);   // (the status's main changes to type 0xA next, which carries the speed the energies sum)
        return true;
    }
    if (sm4sh_msc_s4p_fighter(w, e) && sm4sh_msc_s4p_acmd_kinetic(w, e, opcode, args, nargs)) return true;
    // only the common attack statuses (jab .. aerial): a special's speeds belong to its MSC status script (and the approximate
    // specials' own tables), which these commands would fight
    // (and Greninja's air Shadow Sneak strike, 0x15B with SpecialAirSAttackF / B: its frame-0 Add/Set_Momentum(0, 2, 1) gives the rise from where
    // he appears, 2 then less his gravity's 0.18 a tick, gk_s_air_tap 417 .. 444 (R10-S4-FIGHTLEFT); claim sm4sh.gekkouga.shadow-sneak)
    const bool gk_strike = opcode == 0xA4DE708Du && x->status == sm4sh_char(w, e)->msc_first + 9 && !strcmp(sm4sh_char(w, e)->base.name, "gekkouga");
    if (!gk_strike && (x->status < S4ST_ATTACK || x->status > S4ST_ATTACK_AIR)) return false;
    switch (opcode) {
    case 0xA4DE708Du: {   // Add/Set_Momentum(horizontal, vertical, mode)
        if (nargs < 5) return false;
        const f32 h = as_f32(args[2]) * (f32)e->posture.facing, v = as_f32(args[3]);
        if (args[4] == 1u) {
            set_speeds(x, h, v, 3);
        } else if (args[4] == 0u) {
            x->en[S4_KE_CONTROL].speed[0] += h;
            x->en[S4_KE_GRAVITY].speed[1] += v;
        }
        return true;
    }
    case 0x26E9C6BEu: {   // Add/Set_Momentum2(horizontal, vertical, horizontal mode, vertical mode): the recordings show
        // horizontal mode 0 and vertical mode 1 only, both of which set the energy's speed
        if (nargs < 6) return false;
        const f32 h = as_f32(args[2]) * (f32)e->posture.facing, v = as_f32(args[3]);
        set_speeds(x, h, v, (args[4] == 0u ? 1 : 0) | (args[5] == 1u ? 2 : 0));
        return true;
    }
    case 0x6D8D18B7u:   // Disallow_Certain_Movements(type)
        if (nargs >= 3 && args[2] == 2u) x->air_ctrl_off = 1;
        return true;
    case 0x3D155C42u:   // Enable_Certain_Movements(type)
        if (nargs >= 3 && args[2] == 2u) x->air_ctrl_off = 0;
        return true;
    default:
        return false;
    }
}
