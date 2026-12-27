// sm4sh_msc_sys_mii.c — natives and rules of the Mii fighters' specials (Brawler, Swordfighter, Gunner; task PT-S4-MIIS), bound from the Cemu
// systrace of their recordings (tests/sm4sh/mii_*.txt). Tried before the shared table, only for the three Miis. Each binding names the
// recording that showed it; the facts are in research/sm4sh/claims.toml (sm4sh.mii.*).
//
// Their MSC runs as every fighter's; what is here is what the game's own code holds beside it. The variants' status lines are the file's
// (sm4sh_msc.c mii_bind).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm_hit.h"
#include "sm_mii.h"

static f32 asf_m(u32 u) { f32 f; memcpy(&f, &u, sizeof f); return f; }

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_msc_mii_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return sm_mii_class(sm4sh_char(w, e)->base.name) >= 0;
}

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_mii(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    (void)ret;
    if (!sm4sh_msc_mii_fighter(c->w, c->e)) return false;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    switch (SYS(id, n ? a[0] : 0)) {
    // set_fighter_status_data (a status's pre): its log mask's bit 0x1000 starts a new use of the attack (the action's trigger); a status
    // without it goes on with the use the special started, so the hits of its follow-ups stay as fresh as the first. The Brawler's
    // Head-On Assault: 0x16B (0x1432) rises and hits for 4 x 1.05, its dive 0x16C (0x432 when the ground one leads to it) and its landing
    // 0x16D (0x432) hit for 8 x 1.05 each (mii_b_lw 437, 438: stale 1.05 on all three; the sim's change_status counts every special
    // status as a new use). Ultimate's FIGHTER_LOG_MASK_FLAG_ACTION_TRIGGER_ON; claim sm4sh.mii.attack-use.
    case SYS(0x18, 0x2713):
        if (n >= 7 && !(a[6] & 0x1000u) && x->attack_instance) x->attack_instance--;
        return false;
    // ArticleModule 0x2712 (article): the held Charge Blast (article 3) taken away as the charge is stored (SpecialN1Cancel's tick, mii_g_n_full
    // 491: `20: 2712 3`, no use of its answer, the shot gone that tick), as Villager's seed (sm4sh_msc_sys_s4v.c). A shot already let go is the
    // module's no more: it flies on past the status's end (mii_g_an 456 .. 467, the same call on the way to Wait); claim sm4sh.mii.charge-blast
    case SYS(0x20, 0x2712):
        if (n < 2 || a[1] != 3 || strcmp(sm4sh_char(c->w, e)->base.name, "miigunner")) return false;
        *ret = sm4sh_art_take_held(c->w, e, 3);
        return true;
    // KineticModule 0x11 7 (energy): its brake the fighter's air friction (param 23, the Gunner's 0.01): Charge Blast's air shot pushes him back with
    // the stop energy at -0.11 and it slows by 0.01 a tick to 0 (mii_g_an 410 .. 420: -0.1, -0.09 .. 0); and 0x10 0x14 (energy, x, y) is its limit
    // (0.8), as the exact bindings read it (claim sm4sh.s47.kin-params), not the approximate table's stable speed, which would stop the brake.
    // Claim sm4sh.mii.charge-blast.
    case SYS(0x11, 7):
        if (n >= 2) sm4sh_energy_param(e, (s32)a[1], 0, sm4sh_fp(c->w, e, SM4SH_FP_AIR_FRICTION), 0.0F, true);
        *ret = 0;
        return true;
    // (the gravity's keeps the shared table's reading: Head-On Assault's rise slows to its 0.4 there, mii_b_alw 418 .. 422)
    case SYS(0x10, 0x14):
        if (n >= 2 && a[1] == S4_KE_GRAVITY) return false;
        if (n >= 3) sm4sh_energy_param(e, (s32)a[1], 2, asf_m(a[2]), n >= 4 ? asf_m(a[3]) : 0.0F, n < 4);
        *ret = 0;
        return true;
    // KineticModule 0 (type): the air Lunar Launch's start (SpecialAirHi1's init, type 0xA) keeps 0.3 of the rise it was made in (his vl group 14
    // row 0, column 1; the game's own code: no native shows it), shown on the status's first tick (mii_g_ahi 395: the jump's 1.5338 -> 0.4601, then
    // its gravity, 396 0.3730). Claim sm4sh.mii.lunar-launch.
    case SYS(0x10, 0): {
        const Sm4shChar *ch = sm4sh_char(c->w, e);
        if (n < 2 || a[1] != 0xA || strcmp(ch->base.name, "miigunner") || x->status != ch->msc_first + 2) return false;   // (its motion comes after)
        sm4sh_change_kinetic(c->w, e, 0xA);
        x->en[S4_KE_GRAVITY].speed[1] *= sm4sh_vl(c->w, e, ch, 14, 1);
        *ret = 0;
        return true;
    }
    // KineticModule 0xF (energy, x, y) on the stop energy: its acceleration acts every tick of the status, to 0 and not past it, as Little Mac's
    // (sm4sh_msc_sys_s4m.c, claim sm4sh.s4m.stop-accel): the Swordfighter's Airborne Assault start, 0.04 less 0.02 a tick (mii_sw_as 395 .. 397)
    case SYS(0x10, 0xF):
        if (n >= 3 && a[1] == S4_KE_STOP) x->mw.stop_accel = asf_m(a[2]);
        return false;
    // Flashing Mach Punch's flurry (the Brawler's status 0x157) counts its loops by MotionModule 0xB, which reads 0 on the status's first tick
    // though the start's motion just ended (mii_b_n2 406, mii_b_an2 401), 1 at each wrap of SpecialN2Loop: answered as the motion's end too,
    // the start's end counted as the first loop and the flurry ended a loop early (506 against the game's 523); claim sm4sh.mii.mach-punch.
    case SYS(0x12, 0xB): {
        const Sm4shChar *ch = sm4sh_char(c->w, e);
        if (strcmp(ch->base.name, "miifighter") || x->status != ch->msc_first + 5) return false;
        *ret = x->motion_looped;
        return true;
    }
    // KineticModule 1 (x, y, z): every energy's speed multiplied once, as it stands. The Brawler's Exploding Side Kick in the air (SpecialAirN3, the
    // neutral special's third variant) slows its kick dash by 0.92 a call (mii_b_an3 444: the stop energy's 2.2 -> 2.024, the gravity's 0 -> 0
    // then its step; 445 1.8621, -0.192; 465 1.7131, -0.2766). Claim sm4sh.mii.side-kick.
    case SYS(0x10, 1):
        if (n < 3) return false;
        for (int i = 0; i < S4_KE_COUNT; i++) {
            x->en[i].speed[0] *= asf_m(a[1]);
            x->en[i].speed[1] *= asf_m(a[2]);
        }
        *ret = 0;
        return true;
    // GroundModule::is_touch(sides) in the game's bits: 8 the floor, 1 the ceiling, 2 / 4 the walls (the shared table's 1 / 8 swapped, as
    // Pac-Man's, sm4sh_msc_sys_s4q.c): the air Power Thrust's main lands into 0x16C on its touch of the floor (mii_sw_alw3 412: `1a: 2722 8 -> 1`).
    // Claim sm4sh.mii.power-thrust.
    case SYS(0x1A, 0x2722): {
        if (n < 2) return false;
        u32 t = (e->situation == SM_GROUND ? 8u : 0u) | (e->coll.rwall_line >= 0 ? 2u : 0u) | (e->coll.lwall_line >= 0 ? 4u : 0u) |
                (e->coll.ceil_line >= 0 ? 1u : 0u);
        *ret = (t & a[1]) != 0;
        return true;
    }
    // KineticModule 0xE (energy, reset type, x, y) on the stop energy in Gale Stab's hit (0x161) on the ground: the reset's brake is twice the
    // usual one (the ground friction), as Ike's Quick Draw end's (sm4sh_msc_sys_s4x.c): 2.48 -> 2.352 -> 2.224, 0.128 a tick for his 0.064
    // (mii_sw_s2 419 .. 444; fitted, the game's code). The air dash's end (0x162) landed the same: 1.336 -> 1.208 -> 1.08 .. 0 at 453 (mii_sw_as2
    // 443). Claim sm4sh.mii.gale-stab.
    case SYS(0x10, 0xE): {
        const Sm4shChar *ch = sm4sh_char(c->w, e);
        if (n < 5 || a[1] != S4_KE_STOP || e->situation != SM_GROUND || strcmp(ch->base.name, "miiswordsman") ||
            (x->status != ch->msc_first + 0xF && x->status != ch->msc_first + 0x10))
            return false;
        sm4sh_energy_reset(c->w, e, S4_KE_STOP, (s32)a[2], asf_m(a[3]), asf_m(a[4]));
        x->en[S4_KE_STOP].brake[0] *= 2.0F;
        *ret = 0;
        return true;
    }
    // GroundModule 0x2724 (no argument; its meaning not read): the Swordfighter's Gale Stab dash on the ground (0x160) goes to its end 0x162 when
    // it answers 1 (script_2370). It answers 0 through the dash across Final Destination (mii_sw_s2 411 .. 419, all 9 calls), as for Ike's
    // Quick Draw (sm4sh_msc_sys_s4x.c); the shared table's 1 ended the dash at once. Claim sm4sh.mii.gale-stab.
    case SYS(0x1A, 0x2724): {
        const Sm4shChar *ch = sm4sh_char(c->w, e);
        if (strcmp(ch->base.name, "miiswordsman") || x->status != ch->msc_first + 0xE) return false;
        *ret = 0;
        return true;
    }
    default: return false;
    }
}

// The Gunner's Lunar Launch (his up special's first variant, status 0x154): the game's own code throws him up the tick after SpecialHi1's game
// script turns flag 0x2100000D on (its frame 11; no MSC native does it: mii_g_hi 411 has only the main's motion-end test): 3.2 up and 0.6 ahead
// (his vl group 14 row 0, columns 6 and 5), in the air from that tick, the gravity and the air friction braking it (412: (0.59, 3.1128), then
// -0.01 and -0.08715 a tick), the kinetic type left at 6; SpecialHi1's end (frame 53) goes to FallSpecial (453). In the air the same (SpecialAirHi1,
// mii_g_ahi 407). Claim sm4sh.mii.lunar-launch.
// Kinetic type 0x65, the Swordfighter's own (Gale Strike in the air, SpecialAirN1 0x152: its init's script_2265 picks it in the air, 0x10 on
// the ground): the gravity energy alone, rising at vl group 12 column 5 (0.5) and slowed by column 6 (0.002) a tick until the status's
// frame column 7 (24), then the fighter's gravity (mii_sw_an: 0.5 at 395, 0.454 at 418, 0.358 at 419; claim sm4sh.mii.gale-strike).
// Kinetic type 0x64 for the Swordfighter, Hero's Spin in the air (his up special's third variant, SpecialAirHi1's status 0x154 with row 2):
// the gravity energy alone from vl group 14 row 2 column 24 (2.35), column 25 (0.55) of his gravity a tick (mii_sw_ahi3: 2.35 at 395,
// -0.0528 a tick; claim sm4sh.mii.heros-spin).
// Kinetic type 0x64 for the Gunner, Cannon Jump Kick (his up special's second variant, status 0x165): the gravity energy alone from vl group
// 14 row 1 column 12 (6.0; column 13 (1.03) times that when the special began in the air), less column 14 (0.82) a tick, his own gravity
// from the status's frame column 15 (6); the air start (0x154) drops the jump's rise (mii_g_hi2: 6.0 at 414 .. 1.9 at 419, then -0.087 a
// tick; mii_g_ahi2: 0 at 395, 6.18 at 409; claim sm4sh.mii.cannon-jump-kick).
// Kinetic type 0x64, the Brawler's Helicopter Kick (his up special's second variant, status 0x16A, ground and air alike): the gravity energy
// from vl group 14 row 1 column 4 (1.49) at column 5 (0.4) of his gravity a tick, the stop energy at column 6 (0.7) forward braked by
// column 7 (0.01) a tick; the MSC's own 0x10 sets his whole gravity when SpecialHi2's script turns flag 0x2100000E on again (its frame 47)
// (mii_b_hi2: 1.49 at 407, -0.04 a tick to 447, -0.1 from 448 to -1.7; x 0.7 to 0 by 0.01; mii_b_ahi2 the same from 395; claim
// sm4sh.mii.helicopter-kick).
// Blade Counter in the air (SpecialAirLw1 0x155, kinetic type 0x32, its energies the game's code's): the gravity energy alone from rest,
// vl group 15 column 2 (0.04) a tick to column 3 (1.2), the jump's rise dropped (mii_sw_alw: -0.04 at 396, -1.16 at 424; claim
// sm4sh.mii.blade-counter).
bool sm4sh_msc_mii_kinetic(World *w, Entity *e, s32 type)
{
    if ((type != 0x64 && type != 0x65 && type != 0x66 && type != 0x67 && type != S4KT_UNIQ) || !sm4sh_msc_mii_fighter(w, e)) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (type == 0x66) {
        // The Gunner's Absorbing Vortex in the air (his down special's third variant: the start 0x155, the vortex 0x16B, its end 0x16D, each
        // main setting type 0x66): the gravity energy alone, its speed times vl group 15 row 2 column 10 (0.8; column 11, 0.8, from the vortex
        // on: which one each status reads is not seen) as each sets it, then less by column 12 (0.03) a tick (mii_g_alw3: 1.533 -> 1.227 at 395,
        // 1.047 -> 0.838 at 401, 0.538 -> 0.43 at 411, -0.03 a tick between). Claim sm4sh.mii.absorbing-vortex.
        const Sm4shExt *x = sm4sh_cext(e);
        if (strcmp(ch->base.name, "miigunner") || x->mw.variant != 2 || e->situation == SM_GROUND) return false;
        const u32 row = 2 * 23;
        const f32 k = sm4sh_vl(w, e, ch, 15, row + (x->status == ch->msc_first + 3 ? 10 : 11));
        sm4sh_kinetic_air_float(w, e, x->en[S4_KE_GRAVITY].speed[1] * k, sm4sh_vl(w, e, ch, 15, row + 12));
        return true;
    }
    if (type == 0x67) {
        // The Gunner's Stealth Burst in the air (his side special's second variant, 0x153 and its blast 0x15F; type 0x67 from the main): the rise
        // dropped, the gravity energy from rest at vl group 13 row 1 column 10 (0.019) a tick, the speed carried (the stick's) on the stop energy
        // braked by the air friction, no control (mii_g_as2: x 0.08 at 395, 0.07 .. 0 at 403; y -0.019 at 396, -0.019 a tick on to the landing,
        // 439). The blast's and the landing's statuses (0x15F, 0x160: their pre's type 0x32, then their main's 0x67) keep the fall going (416, 437).
        // Claim sm4sh.mii.stealth-burst.
        Sm4shExt *x = sm4sh_ext(e);
        if (strcmp(ch->base.name, "miigunner") || x->mw.variant != 1 || e->situation == SM_GROUND) return false;
        if (x->status != ch->msc_first + 1) return true;
        f32 c[2];
        sm4sh_sum_speed(e, c);
        sm4sh_kinetic_air_coast(w, e, c[0], sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION), 0.0F, sm4sh_vl(w, e, ch, 13, 16 + 10) / sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
        x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
        return true;
    }
    if (type == 0x64 && !strcmp(ch->base.name, "miiswordsman")) {   // (Hero's Spin in the air)
        if (sm4sh_cext(e)->status != ch->msc_first + 2 || sm4sh_cext(e)->mw.variant != 2) return false;
        sm4sh_kinetic_air_float(w, e, sm4sh_vl(w, e, ch, 14, 2 * 31 + 24), sm4sh_vl(w, e, ch, 14, 2 * 31 + 25) * sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
        return true;
    }
    if (type == 0x64 && !strcmp(ch->base.name, "miigunner")) {
        const Sm4shExt *x = sm4sh_cext(e);
        const u32 row = 32;
        f32 vy = sm4sh_vl(w, e, ch, 14, row + 12) * (x->mw.sit0 != 0 ? sm4sh_vl(w, e, ch, 14, row + 13) : 1.0F);
        sm4sh_kinetic_air_float(w, e, vy, sm4sh_vl(w, e, ch, 14, row + 14));
        return true;
    }
    if (type == 0x64) {
        if (strcmp(ch->base.name, "miifighter")) return false;
        sm4sh_kinetic_air_coast(w, e, sm4sh_vl(w, e, ch, 14, 21 + 6) * (f32)e->posture.facing, sm4sh_vl(w, e, ch, 14, 21 + 7),
                                sm4sh_vl(w, e, ch, 14, 21 + 4), sm4sh_vl(w, e, ch, 14, 21 + 5));
        return true;
    }
    if (type == S4KT_UNIQ && !strcmp(ch->base.name, "miifighter")) {
        // Suplex's leap (the Brawler's side special's third variant, status 0x162, type 0x32 from its pre): the gravity energy from vl group 13
        // row 2 column 27 (2.8; column 28 in the air) at column 34 (1.5) of his gravity a tick; its main reads the rise into a local it never
        // uses (script_2366): the game's code sets it (mii_b_s3 400: 2.8, then -0.15 a tick; claim sm4sh.mii.suplex)
        const Sm4shExt *x = sm4sh_cext(e);
        if (x->status != ch->msc_first + 0x10 || x->mw.variant != 2) return false;
        const u32 row = 2 * 36;
        sm4sh_kinetic_air_float(w, e, sm4sh_vl(w, e, ch, 13, row + (e->situation == SM_GROUND ? 27 : 28)),
                                sm4sh_vl(w, e, ch, 13, row + 34) * sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
        return true;
    }
    if (strcmp(ch->base.name, "miiswordsman")) return false;
    if (type == S4KT_UNIQ) {
        const Sm4shExt *x = sm4sh_cext(e);
        if (x->status != ch->msc_first + 3 || e->situation == SM_GROUND || x->mw.variant != 0) return false;
        sm4sh_kinetic_air_fall(w, e, sm4sh_vl(w, e, ch, 15, 2), sm4sh_vl(w, e, ch, 15, 3));
        return true;
    }
    sm4sh_kinetic_air_float(w, e, sm4sh_vl(w, e, ch, 12, 5), sm4sh_vl(w, e, ch, 12, 6));
    return true;
}

// The Brawler's Thrust Uppercut (his up special's third variant, SpecialHi1's status 0x154 with vl group 14 row 2): the common types 0x41
// (the air start), 0x42 (the rise) and 0xA (the fall) with his own energies. In the air 0x41 brakes the jump's rise by column 13 (0.5) a tick,
// no root motion; 0x42 runs the root motion alone at column 17 (0.89) on the ground, column 20 (0.8) in the air (no gravity, no control);
// 0xA's fall drops the root motion, its gravity going on from the rise's speed (mii_b_hi3: 2.192 against the animation's 2.463 at 410, the fall
// from 0.831 at 429; mii_b_ahi3: 1.596, 1.096, 0.596 from 395, 2.188 against 2.735 at 409, the fall from 0.747 at 424; claim
// sm4sh.mii.thrust-uppercut).
void sm4sh_msc_mii_kinetic_after(World *w, Entity *e, s32 type)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    if (!strcmp(ch->base.name, "miigunner") && type == 0xA && e->situation != SM_GROUND && x->status == ch->msc_first + 2 && x->mw.variant == 1) {
        x->en[S4_KE_GRAVITY].speed[1] = 0.0F;   // (Cannon Jump Kick's air start: the jump's rise dropped)
        return;
    }

    // The Swordfighter's dash exit (his file's status 3 slot 6, script_746: the next status 0x2B or 0x153, the side special's entry) zeroes the
    // control energy's x before the special's type 6 takes the summed speed onto the stop energy: the Chakram from a dash stands where it starts
    // (mii_sw_s3_tilt 400: 27.415 on, the sim's carried 1.5 before). The sim's dash is a C status, so the exit's rule is kept here.
    if (!strcmp(ch->base.name, "miiswordsman") && type == 6 && x->status == 0x153 && x->prev_status == 3) {
        x->en[S4_KE_STOP].speed[0] = 0.0F;
        return;
    }

    // Blurring Blade in the air (the Swordfighter's neutral special's third variant, its spin 0x158 with the fall type 0xA from its main): the game's
    // code throws him 1.2 up and 0.5 ahead, the gravity and the air friction braking it, no control (mii_sw_an3 406: (0.5, 1.2), 0.496 / 1.104 at
    // 407, the fall speed -1.6 at 436; the numbers are in no vl row nor fighter parameter read so far: Tier 4). Claim sm4sh.mii.blurring-blade.
    if (!strcmp(ch->base.name, "miiswordsman") && type == 0xA && e->situation != SM_GROUND && x->status == ch->msc_first + 6 && x->mw.variant == 2) {
        sm4sh_kinetic_air_coast(w, e, 0.5F * (f32)e->posture.facing, sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION), 1.2F, 1.0F);
        return;
    }
    // Burning Dropkick's rise (the Brawler's 0x161, its main's fall type 0xA, set inside the contact's stop): the rebound's x times vl group 13
    // row 1 column 21 (0.8) (mii_b_s2 422: 0.9833 -> 0.7867, then the fall's air friction); claim sm4sh.mii.burning-dropkick
    if (!strcmp(ch->base.name, "miifighter") && type == 0xA && x->status == ch->msc_first + 0xF) {
        x->en[S4_KE_STOP].speed[0] *= sm4sh_vl(w, e, ch, 13, 36 + 21);
        return;
    }
    // type 0xA in the air: the motion energy off, as the recordings' energy_enabled 0xFA shows (no root motion: the air Exploding Side Kick's
    // SpecialAirN3 moves its TransN 5.15 at frame 48, mii_b_an3 443, the game stays put; claim sm4sh.mii.side-kick)
    if (type == 0xA && e->situation != SM_GROUND) sm4sh_energy_enable(e, S4_KE_MOTION, false);
    // the Fall out of a special (type 0x13) that came down faster than the fall speed is held to it at its first step, not braked (the Brawler's
    // air Feint Jump, mii_b_alw2 441 .. 442: -1.8148 -> -1.7; LandingLight at 444, as the game's); claim sm4sh.mii.feint-jump
    if (type == S4KT_MOTION_FALL && x->en[S4_KE_GRAVITY].speed[1] < -sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED))
        x->en[S4_KE_GRAVITY].limit[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
    if (strcmp(ch->base.name, "miifighter") || x->status != ch->msc_first + 2 || x->mw.variant != 2) return;
    const u32 row = 2 * 21;
    const bool air = e->situation != SM_GROUND;
    if (type == 0x41 && air) {
        sm4sh_gravity_accel(e, sm4sh_vl(w, e, ch, 14, row + 13));
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        sm4sh_energy_enable(e, S4_KE_CONTROL, false);
    } else if (type == 0x40 || type == 0x42) {
        sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
        sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        x->en[S4_KE_MOTION].mul_x = x->en[S4_KE_MOTION].mul_y = sm4sh_vl(w, e, ch, 14, row + (air ? 20 : 17));
    } else if (type == 0xA) {
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
    }
}

void sm4sh_msc_mii_move(World *w, Entity *e)
{
    if (!sm4sh_msc_mii_fighter(w, e)) return;
    const Sm4shChar *ch = sm4sh_char(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    if (x->kinetic_type == 0x65 && !strcmp(ch->base.name, "miiswordsman") && x->status_frame == (u32)sm4sh_vl(w, e, ch, 12, 7))
        sm4sh_kinetic_float_end(w, e);
    if (!strcmp(ch->base.name, "miigunner") && x->status == ch->msc_first + 0x13 && x->kinetic_type == 0x64 &&
        x->status_frame == (u32)sm4sh_vl(w, e, ch, 14, 32 + 15))
        sm4sh_kinetic_float_end(w, e);
    const bool gunner = !strcmp(ch->base.name, "miigunner"), sword = !strcmp(ch->base.name, "miiswordsman");
    if ((gunner || sword) && x->status == ch->msc_first + 0x14 && x->kinetic_type == 0xD) {
        // Arm Rocket's rise (the Gunner's status 0x166): the stop energy alone, straight up at vl group 14 row 2 column 26 (2.7) for the
        // status's frames 0 to column 27 (5), then less by column 26 / column 31 (34) a tick (mii_g_hi3: 2.7 at 407 .. 412, 2.621 at 413, 0.079
        // at 445; mii_g_ahi3 from 402; the gravity off; claim sm4sh.mii.arm-rocket). Skyward Slash Dash's (the Swordfighter's 0x166): row 1
        // column 12 (2.9) to frame column 11 (6), then less by column 13 (0.075) a tick (mii_sw_hi2: 2.9 at 427 .. 433, 2.825 at 434; claim
        // sm4sh.mii.skyward-slash-dash). Straight up: the stick's aim is not read.
        const u32 row = gunner ? 2 * 32 : 31;
        f32 v = sm4sh_vl(w, e, ch, 14, row + (gunner ? 26 : 12)), hold = sm4sh_vl(w, e, ch, 14, row + (gunner ? 27 : 11));
        f32 step = gunner ? v / sm4sh_vl(w, e, ch, 14, row + 31) : sm4sh_vl(w, e, ch, 14, row + 13);
        f32 f = (f32)x->status_frame;
        if (f > hold) v -= (f - hold) * step;
        sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
        x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
        x->en[S4_KE_STOP].speed[0] = 0.0F;
        x->en[S4_KE_STOP].speed[1] = v > 0.0F ? v : 0.0F;
        x->en[S4_KE_STOP].brake[0] = x->en[S4_KE_STOP].brake[1] = 0.0F;
        sm4sh_energy_enable(e, S4_KE_STOP, true);
    }
    if (strcmp(ch->base.name, "miigunner") || x->status != ch->msc_first + 2 || (x->motion != 0x233 && x->motion != 0x234) ||
        x->status_frame < 12) return;
    if (!sm4sh_work_flag(w, e, 0x2100000Du)) return;
    sm4sh_work_flag_set(w, e, 0x2100000Du, false);
    sm4sh_set_situation(w, e, SM_AIR);
    sm4sh_kinetic_air_launch(w, e, sm4sh_vl(w, e, ch, 14, 5) * (f32)e->posture.facing, sm4sh_vl(w, e, ch, 14, 6));
}


// AttackModule 0x2728 (power): the Swordfighter's Airborne Assault hit (SpecialS1Hit, status 0x15D) deals its boxes' 9 times
// (column 5 + charge x (column 6 - column 5) / column 3) / 9, the charge its instance int 0x88 (the frames held, kept from the start's status int 2):
// its init's script_2330 (mii_sw_as 440: `2e: 2728 1.1778`, Fox 11.13 = 9 x 1.1778 x 1.05 at 441). Read here from the same state, as Marth's
// Shield Breaker charge (sm4sh_msc_sys_s4l.c); claim sm4sh.mii.airborne-assault.
// The Brawler's Burning Dropkick (his side special's second variant, the kick's status 0x160): its exec's script_2360 sets the power once to
// (column 5 + charge x (column 6 - column 5) / column 7) / 7, the charge being status int 2 (the frames held, kept from 0x15E): 10 to 18 over
// 54 frames on a box of 7 (mii_b_s2 410: `2e: 2728 1.873` for 21 frames, Fox 13.77 = 7 x 1.873 x 1.05 at 421). Claim sm4sh.mii.burning-dropkick.
f32 sm4sh_msc_mii_power(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    if (!strcmp(ch->base.name, "miifighter") && x->status == ch->msc_first + 0xE && x->mw.special == 1 && x->mw.variant == 1) {
        f32 lo = sm4sh_work_float(w, e, 0x08000005u), hi = sm4sh_work_float(w, e, 0x08000006u), n = sm4sh_work_float(w, e, 0x08000007u);
        if (n == 0.0F) return 1.0F;
        return (lo + (f32)sm4sh_work_int(w, e, 0x11000002u) * ((hi - lo) / n)) / 7.0F;
    }
    if (strcmp(ch->base.name, "miiswordsman") || x->status != ch->msc_first + 0xB || x->mw.special != 1 || x->mw.variant != 0) return 1.0F;
    f32 lo = sm4sh_work_float(w, e, 0x08000005u), hi = sm4sh_work_float(w, e, 0x08000006u), n = sm4sh_work_float(w, e, 0x08000003u);
    if (n == 0.0F) return 1.0F;
    return (lo + (f32)sm4sh_work_int(w, e, 0x10000088u) * ((hi - lo) / n)) / 9.0F;
}

static bool mii_counter_throw_dash(World *w, const Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    return !strcmp(ch->base.name, "miifighter") && x->status == ch->msc_first + 3 && x->mw.special == 3 && x->mw.variant == 2;
}

// A Mii's attack that met a fighter or a shield (sm4sh_damage.c resolve_attacker, the tick of the contact). The Brawler's Burning Dropkick
// (status 0x160): the game's own code raises the status flag 0x21000011 (no MSC native sets it: mii_b_s2 421 has none after the contact),
// which the main's script_2349 reads on the next tick and goes to the rise 0x161 (422). Claim sm4sh.mii.burning-dropkick.
void sm4sh_msc_mii_inflict(World *w, Entity *e)
{
    if (!sm4sh_msc_mii_fighter(w, e)) return;
    const Sm4shChar *ch = sm4sh_char(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    if (!strcmp(ch->base.name, "miifighter") && x->status == ch->msc_first + 0xE) {
        sm4sh_work_flag_set(w, e, 0x21000011u, true);
        // the rebound's speeds, set by the same code on the contact's tick: up at vl group 13 row 1 column 20 (1.8), the dash's x times
        // column 19 (0.5) (mii_b_s2 421: 1.8 and 1.9667 -> 0.9833)
        x->en[S4_KE_GRAVITY].speed[1] = sm4sh_vl(w, e, ch, 13, 36 + 20);
        x->en[S4_KE_STOP].speed[0] *= sm4sh_vl(w, e, ch, 13, 36 + 19);
    }
    // Counter Throw's dash (the Brawler's down special's third variant, 0x155 with row 2): each hit scales its root motion by vl group 15
    // row 2 column 23 (1.15; the rows 29 apart, claim sm4sh.mii.vl-stride) (mii_b_lw3: 1.2382 -> 1.424 at 420, 1.6385 at 424, 1.8855 at 428, 2.167 at 432; status float 6, 1 at the start,
    // which no MSC native scales: the game's code). Claim sm4sh.mii.counter-throw.
    // At most status int 3 times (its init's 0x18000018, 4: counted down by each, mii_b_lw3 418 .. 430; the hits after keep the speed).
    if (mii_counter_throw_dash(w, e) && sm4sh_work_int(w, e, 0x11000003u) > 0) {
        sm4sh_work_int_set(w, e, 0x11000003u, sm4sh_work_int(w, e, 0x11000003u) - 1);
        Sm4shEnergy *en = &x->en[S4_KE_MOTION];
        en->mul_x = (en->mul_x > 0.0F ? en->mul_x : 1.0F) * sm4sh_vl(w, e, ch, 15, 2 * 29 + 23);
    }
    // Power Thrust (the Swordfighter's down special's third variant, 0x155 with row 2): its hit sets its root motion to vl group 15 row 2
    // column 20 (0.66) of the animation's, through the stop and to the end (mii_sw_lw3 421: 2.782 -> 1.836; the game's code, no MSC native).
    // Claim sm4sh.mii.power-thrust.
    if (!strcmp(ch->base.name, "miiswordsman") && x->status == ch->msc_first + 3 && x->mw.special == 3 && x->mw.variant == 2) {
        Sm4shEnergy *en = &x->en[S4_KE_MOTION];
        en->mul_x = sm4sh_vl(w, e, ch, 15, 2 * 27 + 20);   // (the stop's creep too: 0.051 a tick, 1.836 / 36, 421 .. 428)
    }
}

// Counter Throw's dash stops plainly on its hits: no attack stop, no creep, its frame held (mii_b_lw3 419: sys 0x30 1 true, no 0x49 calls, the
// frame 18 held; claim sm4sh.mii.counter-throw)
bool sm4sh_msc_mii_plain_stop(World *w, Entity *e) { return sm4sh_msc_mii_fighter(w, e) && mii_counter_throw_dash(w, e); }

// The Mii air specials whose hit stop creeps as an aerial's on a kinetic type other than 0 (sm4sh_damage.c sm4sh_creep_move: the gravity steps
// once, the fighter moves 1 / (4 n) of the energies a tick): the Brawler's Burning Dropkick rise 0x161 on its fall type 0xA, entered inside the
// stop (mii_b_s2 423 .. 430, x 0.7717 / 40 a tick), and Suplex's dive 0x164 on 0x32 (mii_b_s3 432 .. 442: y -5.685 / 48 a tick). Claims
// sm4sh.mii.burning-dropkick, sm4sh.mii.suplex.
bool sm4sh_msc_mii_air_creep(World *w, Entity *e)
{
    if (!sm4sh_msc_mii_fighter(w, e)) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    if (strcmp(ch->base.name, "miifighter")) return false;
    return (x->status == ch->msc_first + 0xF && x->kinetic_type == 0xA) || (x->status == ch->msc_first + 0x12 && x->kinetic_type == S4KT_UNIQ);
}

// The Swordfighter's Gale Stab dash (0x160): its init's script_2367 makes a search with SearchModule 1 (`31: 1 0 0 2 8 0 2 9 ..`: a sphere of
// 8 on the position's joint, 2 up and 9 ahead; the dash's motion has no game script), and a body it touches changes the status to the hit 0x161
// at once, in the game's code (no MSC native reads it: mii_sw_s2 419, Fox 20.1 ahead, 0x161 that tick, its hit the next). Returns true when
// the search was this fighter's (whether it touched or not).
bool sm4sh_msc_mii_search(World *w, Entity *atk, Entity *vic)
{
    if (!sm4sh_msc_mii_fighter(w, atk)) return false;
    const Sm4shChar *ch = sm4sh_char(w, atk);
    Sm4shExt *x = sm4sh_ext(atk);
    if (strcmp(ch->base.name, "miiswordsman") || x->status != ch->msc_first + 0xE || x->mw.variant != 1) return false;
    f32 size = sm4sh_fp(w, atk, SM4SH_FP_SIZE);
    Vec3 c = atk->posture.pos;
    c.x += 9.0F * size * (f32)atk->posture.facing;
    c.y += 2.0F * size;
    for (u32 k = 0; k < vic->hit.body.nhurt; k++) {
        const Hurtbox *hu = &vic->hit.hurt[k];
        if (hu->state >= SM_HURT_INTANGIBLE) continue;
        if (hit_test_capsules(c, c, 8.0F * size, hu->wa, hu->wb, hu->radius * sm4sh_fp(w, vic, SM4SH_FP_SIZE))) {
            sm4sh_change_status(w, atk, ch->msc_first + 0xF);
            sm4sh_status_main(w, atk);   // (the new status set up that tick: its motion at frame 0, the dash's speed x 0.8, 419)
            break;
        }
    }
    return true;
}

// The Swordfighter's Gale Stab hit (0x161) on the ground creeps through its hit stop by 1 / (4 n) of its stop energy a tick (mii_sw_s2 421 .. 426:
// 0.0794 = 2.224 / 28, hitlag 7). Claim sm4sh.mii.gale-stab.
bool sm4sh_msc_mii_ground_creep(World *w, Entity *e)
{
    if (!sm4sh_msc_mii_fighter(w, e)) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    return !strcmp(ch->base.name, "miiswordsman") && sm4sh_cext(e)->status == ch->msc_first + 0xF;
}
