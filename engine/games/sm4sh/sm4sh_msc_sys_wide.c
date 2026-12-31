// sm4sh_msc_sys_wide.c — the MSC natives bound for every fighter (task PB-S-MSC), tried last: only a call that no other
// bindings file answers reaches here, so nothing an exact or fighter-specific binding decides changes.
//
// The list came from the fuzzer's roster run (every fighter, three seeds: the `not bound` lines of sm4sh_msc_sys.c), ranked
// by how many fighters called each native. A native is bound here when its meaning is fixed by evidence that holds for any
// fighter:
//   - a binding another file verified on one fighter's recordings, for the same common-library call site (the s47 subset:
//     sm4sh_msc_sys_s47_wide; the sword fighters' add_float and friction, Little Mac's article flag, Lucario's sys 0x39);
//   - the game's own calls in the Cemu systraces of the trace scenarios (build-sim/sm4sh/**/*.sys: arguments and the result
//     per call, any fighter), read together with what the bytecode does with the result (tools/sm4sh_msc_dec.py).
// The ones neither settles stay unbound (they warn once and return 0): research/sm4sh/natives_runtime.md lists them with
// what is known. Claims sm4sh.msc.wide-* in research/sm4sh/claims.toml.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_msc.h"
#include "sm4sh_sound.h"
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

bool sm4sh_msc_sys_wide(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    u32 sel = n ? a[0] : 0;
    *ret = 0;
    if (sm4sh_msc_sys_s47_wide(c, id, a, n, ret)) return true;   // (the Fox-verified subset, claim sm4sh.msc.wide-s47)
    // the SoundModule requests (claim sm4sh.audio.msc-sound): emitted for the presentation; 0x2710 answers its sound's id as the handle a
    // later 0x2715 stops (claim sm4sh.audio.msc-handle; no gameplay reads it)
    if (id == 0x1E && n >= 1 && sm4sh_sound_msc(w, e, (u32)sm4sh_char(w, e)->base.kind, sel, a, n, ret)) return true;
    switch (SYS(id, sel)) {
    // --- the runtime's random numbers (claim sm4sh.msc.wide-random): sys 9 selector 0 (n) an int in [0, n) (every weapon file's
    // chance helpers, Peach's pick; the systraces: sys9(0, 0x64) -> 0x18, 0x61, 0xd ... and sys9(0, 6) -> 4), sys 0xA selector 6
    // a float in [0, 1) compared with a percentage / 100 (Luigi's misfire, Greninja's, the Gordo's; the systraces: 0.17, 0.57,
    // 0.47 ...). From the sim's gameplay stream: the game's own generator is not modelled (no trace compares a draw) ---
    case SYS(0x09, 0):
        *ret = n >= 2 && (s32)a[1] > 0 ? rng_gameplay(w, entity_index(w, e), "msc_rand", a[1]) : 0;
        return true;
    case SYS(0x0A, 6):
        *ret = asu((f32)rng_gameplay(w, entity_index(w, e), "msc_randf", 1u << 24) * (1.0F / 16777216.0F));
        return true;
    // --- WorkModule (claim sm4sh.msc.wide-work): selector 2 add_float(value, id) (the sword fighters' Flare Blade, verified in
    // sm4sh_msc_sys_s4l.c; Donkey Kong's `sys16(2, -1f, 0x1000007)` counts a status float down), 0xB add_int(value, id) (Dedede's
    // `sys16(0xb, 1, 0x11000003)` then compares the int with a parameter), 0x13 set_flag(value, id) (Cloud's
    // `sys16(0x13, is_flag(0x2000007a), 0x2000007f)`), 0x1C is_enable_transition_term_group(group): the stored group state of
    // selectors 0x19 / 0x1A (the systraces: group 0xE answers 1 in 10715 calls and 0 in 4364) ---
    case SYS(0x16, 2):
        if (n >= 3) sm4sh_work_float_set(w, e, a[2], sm4sh_work_float(w, e, a[2]) + asf(a[1]));
        return true;
    case SYS(0x16, 0xB):
        if (n >= 3) sm4sh_work_int_set(w, e, a[2], sm4sh_work_int(w, e, a[2]) + (s32)a[1]);
        return true;
    case SYS(0x16, 0x13):
        if (n >= 3) sm4sh_work_flag_set(w, e, a[2], a[1] != 0);
        return true;
    case SYS(0x16, 0x1C):
        *ret = n >= 2 && (a[1] >> 24) == 0x1F && (a[1] & 0xFFFFFF) < 32 ? !((x->mw.tgroup >> (a[1] & 0xFFFFFF)) & 1) : 1;
        return true;
    // --- PostureModule's position x and y (selectors 1, 2; 0 is the facing): the systraces' results are the trace's own pos
    // (nrm_koopa_tilts tick 469: 85.8626, 0.01) -- Cloud's and Donkey Kong's specials measure distances from them; selector 7
    // the scale, 1.0 in all 4340 calls (claim sm4sh.msc.wide-posture) ---
    case SYS(0x15, 1): *ret = asu(e->posture.pos.x); return true;
    case SYS(0x15, 2): *ret = asu(e->posture.pos.y); return true;
    case SYS(0x15, 7): *ret = asu(1.0F); return true;
    // --- KineticModule (claim sm4sh.msc.wide-kinetic): selector 3 clears every energy's speed (Little Mac's air Slip Counter
    // reads its speed then calls it: sp_littlemac_lw_air tick 413, gravity -0.88 on the tick before, every energy 0 on the
    // tick of the call, the enabled mask kept), selector 7 (energy) clears that energy's speed (the jab's motion energy
    // -1.39 -> 0 on the call's tick, nrm_fox_pumN 521; Greninja's `sys10(7, k)` before unable_energy(k)) ---
    case SYS(0x10, 3):
        for (u32 k = 0; k < S4_KE_COUNT; k++) x->en[k].speed[0] = x->en[k].speed[1] = 0.0F;
        return true;
    case SYS(0x10, 7):
        if (n >= 2 && a[1] < S4_KE_COUNT) x->en[a[1]].speed[0] = x->en[a[1]].speed[1] = 0.0F;
        return true;
    // selector 8 (energy, x, y, z): mul_speed, the energy's speed times (x, y) at once (Captain Falcon's ground Raptor Boost strike, status 0x158's exec,
    // script_2281: his vl float 0x6000000, 0.18, on the control energy every tick on the ground: 2.208 -> 0.298 -> 0, sp_captain_s_ground_hit 358 .. 360;
    // claim sm4sh.captain.raptor-ground)
    case SYS(0x10, 8):
        if (n >= 4 && a[1] < S4_KE_COUNT) x->en[a[1]].speed[0] *= asf(a[2]), x->en[a[1]].speed[1] *= asf(a[3]);
        return true;
    // selector 0x12 (energy, k): the motion energy's root motion scaled by k (Pit's air Upperdash Arm start, script_2284: k = his vl float
    // 0x6000002 once flag 0x21000011 is up, 1 again at the end's set-up; the FX sweep's game trace pit/sp_s_air 397 .. 414, the dash's step
    // 1.2 x the animation's; claim sm4sh.kinetic.motion-air)
    case SYS(0x10, 0x12):
        if (n >= 3 && a[1] == S4_KE_MOTION) x->en[S4_KE_MOTION].mul_x = x->en[S4_KE_MOTION].mul_y = asf(a[2]);
        return true;
    // --- KineticUtility::clear_unable_energy (sys 0x35 1, energy): the energy off with its speed gone, as Fox's (claim
    // sm4sh.s47.kutil-clear). That the clear outlives the status's later kinetic type changes was seen for the motion and
    // control energies only (Fire Fox); Ike's Aether clears gravity in its rise and its fall status asks the air special type
    // each tick, which must turn gravity back on (the fuzzer's frozen Ike at the top of Aether), so only those two are kept ---
    case SYS(0x35, 1):
        if (n >= 2 && a[1] < S4_KE_COUNT) {
            sm4sh_energy_enable(e, (s32)a[1], false);
            x->en[a[1]].speed[0] = x->en[a[1]].speed[1] = 0.0F;
            if (a[1] == S4_KE_MOTION || a[1] == S4_KE_CONTROL) x->mw.kclear |= (u8)(1u << a[1]);
        }
        return true;
    // --- ArticleModule (claim sm4sh.msc.wide-article): 0x2712 is_exist(article), the flag generate sets (verified for Peach's
    // Parasol, sm4sh_msc_sys_s4m.c); 0x2727 (article) whether one can be generated now, asked before the generate (Dedede's
    // Gordo, Link's bombs): 1 in every systrace call; 0x2715 (article, motion, ?) and 0x271C (article, bool), the article's motion
    // and visibility, which the sim's articles don't take: 1, the game's answer in every call ---
    case SYS(0x20, 0x2712): *ret = n >= 2 && a[1] < 32 && ((x->mw.articles >> a[1]) & 1); return true;
    // (selector 0 (article) answers the same: 0 for Mario's FLUDD before its generate, sp_mario_lw_tap 390 `20: 0 2 -> 0`; Peach's own FallSpecial
    // reopens the Parasol only while it is out, claim sm4sh.peach.fall-special)
    case SYS(0x20, 0): *ret = n >= 2 && a[1] < 32 && ((x->mw.articles >> a[1]) & 1); return true;
    case SYS(0x20, 0x2727): case SYS(0x20, 0x2715): case SYS(0x20, 0x271C): *ret = 1; return true;
    // --- the sword fighters' verified readings, the same for any fighter (sm4sh_msc_sys_s4l.c): AttackModule's slot count (10)
    // and whether a slot is live (selector 0), the ground friction (sys 0x40 selector 0xB), sys 0x24 selector 0xB (0); Lucario's
    // MotionModule selector 0x2711 (0, no visible effect: sm4sh_msc_sys_s4p.c) and sys 0x39 selector 0x2710 (1, sm4sh_msc_sys_s4p.c; 325 systrace calls
    // over the roster's normals, all 1) and its siblings 0x2711, 0x2712 (1 in every call), claim sm4sh.msc.wide-verified ---
    case SYS(0x2E, 0x271C): *ret = 10; return true;
    case SYS(0x2E, 0): *ret = n >= 2 && a[1] < SM_HITBOXES && e->hit.hb[a[1]].state != SM_HB_OFF; return true;   // (slot live)
    case SYS(0x40, 0xB): *ret = asu(sm4sh_fp(w, e, SM4SH_FP_GROUND_FRICTION)); return true;
    case SYS(0x24, 0xB): case SYS(0x12, 0x2711): return true;   // (0 in every recording of s4l / s4p: no visible effect)
    case SYS(0x39, 0x2710): case SYS(0x39, 0x2711): case SYS(0x39, 0x2712): *ret = 1; return true;
    // --- constant answers: the game returned the same value in every systrace call across the recorded fighters, and the sim
    // keeps no state the native could read (claim sm4sh.msc.wide-constant). The bytecode branches on them, so 0 took the
    // other branch. sys 0x21 0x89 1 (32 calls), 0x29 0x2710 1 (2480), 0x14 0x2719 1 (134), 0x44 8 1 (10), 0x36 0x2710 / 0x2711
    // 1 (7 each), 0x2E 0x2722 1 (14060), 0x2E 0x2728 (a float, the smash charge's multiplier) 1 (55), 0x45 0x63 19.0 (10132 of
    // 10134 calls) ---
    case SYS(0x21, 0x89): case SYS(0x29, 0x2710): case SYS(0x14, 0x2719): case SYS(0x44, 8): case SYS(0x36, 0x2710):
    case SYS(0x36, 0x2711): case SYS(0x2E, 0x2722): case SYS(0x2E, 0x2728):
        *ret = 1;
        return true;
    case SYS(0x45, 0x63): *ret = asu(19.0F); return true;
    // --- PB-X-SM4BRAWL (claim sm4sh.msc.wide-statements): statements whose result nothing reads and the game answered 0 in
    // every systrace call: sys 0x21 0x17 (4) at a special's start after change_kinetic (195 calls, 187 traces), sys 0xE 0x271B ()
    // at a status's start (495 calls), sys 0x21 0x75 () (17 calls). Bound so they stop warning; the answer is the unbound 0 ---
    case SYS(0x21, 0x17): case SYS(0x0E, 0x271B): case SYS(0x21, 0x75): return true;
    // --- ControlModule selector 4: the frames since the stick's x crossed the flick threshold, reset by a crossing the other way
    // (pad.flick[0]; claim sm4sh.msc.wide-flick-frames): nrm_reflet_air 538 answers 9 with the stick at 0.5 since 529, nrm_reflet_air2
    // 668 answers 0 as the stick goes from -0.5 to 1, Link's and Toon Link's side specials 0 on the tick the stick and B come together ---
    case SYS(0x0E, 4): *ret = x->pad.flick[0]; return true;
    // --- MotionModule selector 0xB: the motion reached its end this tick, a looping one too (as is_end, sys 0x12 0x2712; claim
    // sm4sh.msc.wide-motion-end): 1 on Fox's rapid jab loop's wrap (nrm_hold_mario_fox_mashb 511) and on Lucario's counter
    // motion's last frame (sp_lucario_lw_jab_mid 459, _late 468), 0 in the other 93 calls ---
    // (0 on a status's first tick, though the motion the last status played just ended: Sheik's Needle Storm, SpecialAirNStart ending into the
    // charge 0x157 reads 0 at land_sheik_n 397 and counts its first needle a loop later, 415; ours read 1, a needle early, and the charge
    // was full a loop early (470 against 488); the Mii Brawler's flurry the same, sm4sh_msc_sys_mii.c; claim sm4sh.msc.wide-motion-end)
    case SYS(0x12, 0xB): *ret = x->status_frame != 0 && (x->motion_ended || x->motion_looped); return true;
    // --- R7-S4-UNBOUND (research/sm4sh/natives_runtime.md "R7-S4-UNBOUND"): KineticModule selector 6 (energy, k): mul_x_speed_max, the
    // energy's top x speed times k, kept to its next reset (claim sm4sh.msc.wide-mul-speed-max). Luigi's own fall after Super Jump Punch
    // reads an instance float and calls it only when it isn't 1 (`L2 = float(1); if L2 != 1: sys10(6, 2, L2)`), the shape of Ultimate's
    // FallSpecial (FALL_X_MAX_MUL, mul_x_speed_max on the control energy); Pac-Man's trampoline after reset_energy and the stick's
    // mul / add (10 0x16 / 0x17): his vl 1.4. Every call in the systraces is on the control energy (100 calls) ---
    case SYS(0x10, 6):
        if (n >= 3 && a[1] < S4_KE_COUNT && x->en[a[1]].stable[0] >= 0.0F) x->en[a[1]].stable[0] *= asf(a[2]);
        return true;
    // selector 5 (energy): read by the common fast-fall checks (script_565 / 566: no fast fall when the control energy is off or this is
    // 1). The game answered 1 only in Sonic's and Zero Suit Samus's aerials (50 of 41210 calls; the control energy held at 0 through Sonic's
    // down air's stall, sp_sonic_dair_low 373 .. 388), run by the sim's C AttackAir, never in a special: 0, the sim having no such state
    // (claim sm4sh.msc.wide-energy-stopped) ---
    case SYS(0x10, 5): return true;
    // --- HitModule selector 0x2710 (state): set_whole, the whole body's hit status, 0 normal, 1 invincible, 2 intangible, 3 off, until the
    // status changes (sm4sh_game.c resets it) or the next call. Palutena's Warp calls (2) on its first tick and the body reads intangible
    // from there (sp_palutena_hi_ground 395); Zelda's Farore's Wind and Greninja's Shadow Sneak call (2) and (0) the same way. The game
    // answered 1 in all 727 calls (claim sm4sh.msc.wide-hit-whole) ---
    case SYS(0x2D, 0x2710):
        if (n >= 2 && a[1] <= 3) e->hit.body.state = (u8)(SM_HURT_NORMAL + a[1]);
        // (Witch Time's intangibility holds over a set_whole(0): Bat Within's script_2321 asks it at the bats' 30th tick, the body stays
        // intangible to the success's 42nd, sp_bayonetta_wt_mii 438 .. 449; sm4sh_slow.c)
        if (e->hit.body.state == SM_HURT_NORMAL && sm4sh_cext(e)->wt_xlu > 0.0F) e->hit.body.state = SM_HURT_INTANGIBLE;
        *ret = 1;
        return true;
    default:
        return sm4sh_msc_sys_presentation(id, a, n, ret);
    }
}

// The presentation-only natives (R7-S4-UNBOUND, claim sm4sh.msc.presentation): requests the sim draws or plays elsewhere or not at all,
// whose answers no gameplay branch reads. They warned as unbound; their answer is the game's. EffectModule (0x1C) every selector a
// fighter's or an article's own file left (its requests are already emitted by sm4sh_msc_fx.c before the dispatch; the handle a request
// answers comes from there): 0x2723 and 0x2726 answered 1 in every systrace call (123 and 5), the rest 0 or a handle. SoundModule (0x1E)
// the selectors sm4sh_sound_msc leaves (0x2715, 0x2719, 0x271D .. 0x271F, 0x2722, 0x272F: stop, pitch and volume changes, and Kirby's
// "is it playing" tests, which only skip a sound). A joint's rotation (0x27 selector 1: Bowser's head in Fire Breath, Greninja's body in
// Hydro Pump, (joint, angle in degrees, ...), 863 calls answering 0: the sim's hitboxes don't follow the override; divergence
// sm4sh.msc.joint-rotation) and the body's (PostureModule selector 4 (x, y, z): 180 on a turn, a statement in every call site).
bool sm4sh_msc_sys_presentation(u32 id, const u32 *a, u32 n, u32 *ret)
{
    const u32 sel = n ? a[0] : 0;
    *ret = 0;
    if (id == 0x1C) {
        *ret = sel == 0x2723 || sel == 0x2726;
        return true;
    }
    if (id == 0x1E) return true;
    return SYS(id, sel) == SYS(0x27, 1) || SYS(id, sel) == SYS(0x14, 4);
}
