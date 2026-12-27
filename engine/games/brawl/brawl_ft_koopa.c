// brawl_ft_koopa.c — Bowser's specials (brawl_uniq.h): Fire Breath (0x112), Flying Slam (0x113 start, the catches 0x11C / 0x11D, the
// jump 0x11E..0x121), Whirling Fortress (0x114 start, 0x117 / 0x118) and Bowser Bomb (0x115 start, 0x119 / 0x11A, the landing 0x11B).
// The classes are ft_koopa.rel's (module 102 in our dumps, ftKoopaStatusUniqProcess*) and sora_melee.rel's ftKoopaTransactor /
// wnKoopaBreath. Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/
// sp_bowser_*). The constants are IC-Basic 4000+ / 24000+ (kKoopaParams, brawl_article.c; claim brawl.koopa.params).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum {
    KP_N = 0x112, KP_S = 0x113, KP_HI = 0x114, KP_LW = 0x115, KP_FINAL = 0x116, KP_HI_G = 0x117, KP_HI_A = 0x118, KP_LW_G = 0x119,
    KP_LW_A = 0x11A, KP_LW_LAND = 0x11B, KP_S_CATCH = 0x11C, KP_S_AIR_CATCH = 0x11D, KP_S_SQUAT = 0x11E, KP_S_JUMP = 0x11F,
    KP_S_FALL = 0x120, KP_S_LAND = 0x121,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

// --- Fire Breath ----------------------------------------------------------------------------------------------------

// ref: ftKoopaTransactor::init (0x80A38CFC): the two fuels start full (LA-Float 20 the speed's, IC 4006; 19 the size's, IC 4008). A fighter
// we never made through it has both at 0 (neither fuel can fall under its floor, IC 4007 / 4009 > 0), so the first update fills them.
// ref: ftKoopaTransactor::processUpdateSpecialNTransact (0x80A38DAC), each frame out of hitlag: outside SpecialN both refill (IC 4010 / 4011 a
// frame); in its loop (RA-Basic 2 = 1) both drain (IC 4012 / 4013); between a floor (4007 / 4009) and the full value.
// Kirby's Fire Breath copy keeps the same two fuels (in his LA-Floats 19 / 20, the donor's constants in force): brawl_kcopy_update calls this each frame with
// `breath` whether he is in the copy's breath status, and his copy's statuses skip the call in kp_exec (claim brawl.kirby.copy-koopa)
void brawl_koopa_fuel(World *w, Entity *e, bool breath)
{
    BrawlExt *x = brawl_ext(e);
    if (x->la_float[19] == 0.0F && x->la_float[20] == 0.0F) {
        x->la_float[20] = icf(w, e, 4006);
        x->la_float[19] = icf(w, e, 4008);
    }
    f32 f29 = x->la_float[19], f30 = x->la_float[20];
    if (!breath) {
        f29 += icf(w, e, 4011);
        f30 += icf(w, e, 4010);
    } else if (x->ra_int[2] == 1) {
        f29 -= icf(w, e, 4013);
        f30 -= icf(w, e, 4012);
    }
    f32 e1 = f30 - icf(w, e, 4007) >= 0.0F ? f30 : icf(w, e, 4007);
    x->la_float[20] = e1 - icf(w, e, 4006) >= 0.0F ? icf(w, e, 4006) : e1;
    f32 e3 = f29 - icf(w, e, 4009) >= 0.0F ? f29 : icf(w, e, 4009);
    x->la_float[19] = e3 - icf(w, e, 4008) >= 0.0F ? icf(w, e, 4008) : e3;
}

static void fuel_update(World *w, Entity *e)
{
    if (brawl_char(w, e)->base.kind != 0x0B) return;   // (Kirby's copy: brawl_kcopy_update)
    brawl_koopa_fuel(w, e, brawl_cext(e)->status == KP_N);
}

// ref: ftKoopaStatusUniqProcessBreath::initStatus (0x80A39398): the sound and node variables (RA-Basic 3, 5, 8, 9 = -1; 10 the node of
// "HeadN", which the head's turn is applied to)
static s32 head_node(World *w, Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    if (c->base.kind == 0x05) return brawl_kirby_mouth_node(w, e);   // (Kirby's copy: his MouthN, where the game's flame leaves; claim brawl.kirby.copy-koopa)
    for (u32 j = 0; c->joint_name && j < c->skel.njoints; j++)
        if (!strcmp(c->joint_name[j], "HeadN")) return (s32)j;
    return -1;
}

static void breath_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_int[3] = x->ra_int[5] = x->ra_int[8] = x->ra_int[9] = -1;
    x->ra_int[10] = head_node(w, e) + 1;   // (0: none)
}

// ref: ...Breath::execStatus (0x80A3954C), in the loop (RA-Basic 2 = 1): a flame is asked for every IC 24002 frames (RA-Basic 4 counts them;
// RA-Bit 19 makes the action's loop generate article 0), RA-Basic 0 counts the loop's frames, and the stick's y past 0.5 turns the head
// (RA-Float 4, degrees, by IC 4004 x the stick between -IC 4003 and IC 4002), which the node HeadN shows as a turn of -IC 4005 x that.
// Sounds, rumble and the sound volume are left out.
static void breath_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = x->ra_int[2];
    if (t1 != x->ra_int[3]) x->ra_int[3] = t1;
    if (t1 != 1) {
        x->nov[0].on = 0;   // (a motion change drops the node's turn: the End motion has the head as it animates)
        return;
    }
    if (x->ra_int[4] == 0) ra_set(x, 19, true);
    s32 n = x->ra_int[4] + 1;
    if (n >= ici(w, e, 24002)) n = 0;
    x->ra_int[4] = n;
    x->ra_int[0]++;
    f32 sy = x->pad.stick[1], rot = x->ra_float[4];
    if (sm_absf(sy) > 0.5F) {
        f32 e2 = rot + icf(w, e, 4004) * sy;
        f32 e3 = e2 - -icf(w, e, 4003) >= 0.0F ? e2 : -icf(w, e, 4003);
        f32 e4 = e3 - icf(w, e, 4002) >= 0.0F ? icf(w, e, 4002) : e3;
        x->ra_float[4] = rot = e4;
    }
    if (x->ra_int[10]) {
        static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
        brawl_node_override_full(e, (s16)(x->ra_int[10] - 1), -rot * icf(w, e, 4005), one);
    }
}

// --- shared helpers -------------------------------------------------------------------------------------------------

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// ref: m102:e124 (also c1dc, d694): the four main energies off
static void clear_main(BrawlExt *x)
{
    x->en_on &= ~((1u << BRAWL_KE_MOTION) | (1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_CONTROL) | (1u << BRAWL_KE_STOP));
}

static void la_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}
static bool la_bit(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }

static Entity *victim(World *w, Entity *e)
{
    s32 v = brawl_ext(e)->catch_victim;
    return v >= 0 && v < w->nentities && w->entities[v].kind == SM_KIND_FIGHTER && w->entities[v].game == SM_GAME_BRAWL ? &w->entities[v] : NULL;
}

// The held fighter of any game: the landing's throw is dealt to another game's too (brawl_throw_apply hands it over as an XHit, sm_xhit.h).
// Without it the Flying Slam held a Melee Luigi on through the bounce, carried off by ThrowN (fuzz xhold_bad "too far", FUZZ-HNH)
static Entity *held_any(World *w, Entity *e)
{
    s32 v = brawl_ext(e)->catch_victim;
    return v >= 0 && v < w->nentities && w->entities[v].kind == SM_KIND_FIGHTER ? &w->entities[v] : NULL;
}

// ref: m102:c2a4 (0x8108B5B0), run by the up special's statuses when LA-Bit 61 says it just started: the work variables cleared, RA-Bit 21 up (the
// action's first subaction change starts the motion over), and in the air the rise (gravity IC 4018, accelerating -IC 4019 to IC 4020) and the
// control energy (multiplier IC 4024, top speed IC 4022) at the speed the fighter had.
static void hi_start(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    memset(x->ra_int, 0, sizeof x->ra_int);
    memset(x->ra_float, 0, sizeof x->ra_float);
    memset(x->ra_bit, 0, sizeof x->ra_bit);
    ra_set(x, 21, true);
    la_set(x, 63, false);
    if (!air(e)) return;
    clear_main(x);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4018));
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    g->accel[1] = -icf(w, e, 4019);
    g->stable[1] = g->limit[1] = icf(w, e, 4020);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
    x->ctrl_mul = icf(w, e, 4024);
    x->en[BRAWL_KE_CONTROL].stable[0] = x->en[BRAWL_KE_CONTROL].limit[0] = icf(w, e, 4022);
}

// ref: m102:d75c (0x8108CA68), the down special's: the work variables cleared (RA-Bit 16, 17 down), the fighter into the air (the air correction 5)
// and, if it started on the ground, RA-Bit 18 up with the energies off
static void lw_start(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    memset(x->ra_int, 0, sizeof x->ra_int);
    memset(x->ra_float, 0, sizeof x->ra_float);
    memset(x->ra_bit, 0, sizeof x->ra_bit);
    // (Situation.setKind(2) is a request: the check after it still sees the ground a fighter started on, so a ground start raises RA-Bit 18 and
    // carries it to SpecialAirLw, whose motion then resumes at frame 30 and plunges at once)
    bool ground = !air(e);
    brawl_set_situation(w, e, SM_AIR);
    x->correct = 5;
    if (ground) {
        ra_set(x, 18, true);
        clear_main(x);
    }
}

// --- Whirling Fortress ----------------------------------------------------------------------------------------------

// ref: ftKoopaStatusUniqProcessSpecialHiG::initStatus (0x8108B8D4): the ground spin: the control energy alone at the speed it had (its
// multiplier IC 4023, top speed IC 4021), or, once RA-Bit 16 is up (the landing out of the air spin), the stop energy; the motion starts from
// its first frame, or (RA-Bit 22, the air spin landing after IC 24003 frames) from the frame it was at less IC 24005 (LA-Bit 63 first time only).
static void hi_g_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (la_bit(x, 61)) {
        hi_start(w, e);
        la_set(x, 61, false);
    }
    f32 s[2];
    sum_speed(x, s);
    x->ra_int[0] = 0;
    clear_main(x);
    if (!ra_bit(x, 16)) {
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
        x->ctrl_mul = icf(w, e, 4023);
        x->en[BRAWL_KE_CONTROL].stable[0] = x->en[BRAWL_KE_CONTROL].limit[0] = icf(w, e, 4021);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
    }
    if (ra_bit(x, 22)) {
        f32 f;
        if (!la_bit(x, 63)) {
            la_set(x, 63, true);
            f = x->frame - (f32)ici(w, e, 24005);
        } else {
            f = x->frame;
        }
        brawl_change_motion(w, e, 468, 1.0F, 1.0F);
        brawl_set_motion_frame(w, e, f);
        ra_set(x, 22, false);
    } else {
        brawl_change_motion(w, e, 468, 0.0F, 1.0F);
    }
}

// ref: ...SpecialHiG::execStatus (0x8108BEBC): once RA-Bit 16 is up (frame 50) every speed is cleared and the stop energy holds still
static void hi_g_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (ra_bit(x, 16) && !ra_bit(x, 17)) {
        for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        clear_main(x);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, 0.0F, 0.0F);
        ra_set(x, 17, true);
    }
    x->ra_int[0]++;
}

// ref: ...SpecialHiA::initStatus (0x8108C1C0): the air spin: gravity (rising at IC 4018, accelerating -IC 4019, top speed IC 4020) and the control
// energy (multiplier IC 4024, top speed IC 4022); with RA-Bit 16 (the end of the move) the plain air control.
static void hi_a_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (la_bit(x, 61)) {
        hi_start(w, e);
        la_set(x, 61, false);
    }
        x->ra_int[0] = 0;
    f32 s[2];
    sum_speed(x, s);
    if (!ra_bit(x, 16)) {
        clear_main(x);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4018));
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        g->accel[1] = -icf(w, e, 4019);
        g->stable[1] = g->limit[1] = icf(w, e, 4020);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
        x->ctrl_mul = icf(w, e, 4024);
        x->en[BRAWL_KE_CONTROL].stable[0] = x->en[BRAWL_KE_CONTROL].limit[0] = icf(w, e, 4022);
    } else {
        brawl_change_kinetic(w, e, 0);
    }
}

// ref: ...SpecialHiA::execStatus (0x8108C528): at RA-Bit 16 the air control comes back once
static void hi_a_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (ra_bit(x, 16) && !ra_bit(x, 17)) {
        brawl_change_kinetic(w, e, 0);
        ra_set(x, 17, true);
    }
    x->ra_int[0]++;
}

// ref: ...SpecialHiA::exitStatus (0x8108C6C0): the landing lag of Landing_Fall_Special is IC 24006 frames; going on to the ground spin (0x117) past
// frame IC 24003 sets RA-Bit 22 and, within IC 24004 of frame IC 24005, RA-Bit 19
static void hi_a_exit(World *w, Entity *e, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    x->la_float[0] = (f32)ici(w, e, 24006);
    if (next != KP_HI_G) return;
    f32 f = x->frame;
    if (f > (f32)ici(w, e, 24003)) {
        ra_set(x, 22, true);
        if (f - (f32)ici(w, e, 24005) < (f32)ici(w, e, 24004)) ra_set(x, 19, true);
    }
}

// --- Bowser Bomb ----------------------------------------------------------------------------------------------------

// ref: ...SpecialLwG::execStatus (0x8108CC04): the motion energy's x flips with the facing
static void lw_g_exec(World *w, Entity *e)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if ((s8)e->posture.facing != x->mo_lr) {
        x->mo_xmul = -x->mo_xmul;
        x->mo_lr = (s8)e->posture.facing;
    }
}

// ref: ...SpecialLwA::initStatus (0x8108CCA8): the hop: gravity at the fall speed times IC 4026 (accelerating +IC 4028 up to IC 4029) and the stop
// energy (mode 9) at the drift times IC 4025 braking by IC 4027; or, from the ground hop's end (RA-Bit 18), the plunge at IC 4030 at once
static void lw_a_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (la_bit(x, 61)) {
        lw_start(w, e);
        la_set(x, 61, false);
    }
    f32 s[2];
    sum_speed(x, s);
    clear_main(x);
    if (!ra_bit(x, 18)) {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1] * icf(w, e, 4026));
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        g->accel[1] = icf(w, e, 4028);
        g->stable[1] = g->limit[1] = icf(w, e, 4029);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 9, s[0] * icf(w, e, 4025), 0.0F);
        x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4027);
        x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4030));
        x->en[BRAWL_KE_GRAVITY].accel[1] = 0.0F;
        ra_set(x, 17, true);
    }
}

// ref: ...SpecialLwA::execStatus (0x8108CFCC): when the hop's motion ends the plunge begins (gravity at IC 4030, no acceleration, RA-Bit 17); the
// fall speed is held at IC 4030 from then, and before it is not allowed past it.
static void lw_a_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    if (!ra_bit(x, 17) && x->motion_ended) {
        clear_main(x);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4030));
        g->accel[1] = 0.0F;
        ra_set(x, 17, true);
    }
    f32 s[2];
    sum_speed(x, s);
    if (ra_bit(x, 17) || s[1] < icf(w, e, 4030)) g->speed[1] = icf(w, e, 4030);
}

// ref: ...SpecialLwA::execFixPos (0x8108D24C): on the ground the plunge ends in SpecialLwLanding once RA-Bit 16 is up (frame 31); before, the
// fighter stays in the air with the air ground correction (5)
static bool lw_a_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->situation == SM_AIR) return true;
    if (ra_bit(x, 16)) {
        clear_main(x);
        x->pending_status = KP_LW_LAND;
    } else {
        brawl_set_situation(w, e, SM_AIR);
        x->correct = 5;
    }
    return true;
}

// --- Flying Slam ----------------------------------------------------------------------------------------------------

// ref: ftKoopa::notifyEventLink (m102:846c) case 8: a catch into the victim's action 238 (Koopa_Dived) while in SpecialSCatch / SpecialSAirCatch
// is accepted: the grabber goes to SpecialSSquat (RA-Basic 2 the victim's task, RA-Bit 17 the link)
static s32 kp_catch_status(World *w, Entity *g, s32 action)
{
    (void)w;
    s32 st = brawl_ext(g)->status;
    return action == 0xEE && (st == KP_S_CATCH || st == KP_S_AIR_CATCH) ? KP_S_SQUAT : -1;
}

// The cut (ref: Catch.clingCut(0), LA-Bit 62, Link.sendEventNodes(0, event 38)): the held fighter is let go
static void s_cut(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 17)) return;
    Entity *v = victim(w, e);
    if (v && brawl_cext(v)->captured_by == entity_index(w, e) && brawl_cext(v)->status == 0xEE)
        brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
    x->catch_victim = -1;
    la_set(x, 62, true);
    ra_set(x, 17, false);
}

// ref: ...SpecialSJump::initStatus (0x8108D730): off the ground (the air correction 5), the four main energies off, the motion energy (mode 6) at
// rest and the stop energy (mode 22) at IC 4034 x the stick + IC 4033 x lr, its top speed IC 4042; no KO from below (LA-Bit 1)
static void s_jump_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    brawl_set_situation(w, e, SM_AIR);
    x->correct = 5;
    clear_main(x);
    brawl_ke_reset(w, e, BRAWL_KE_MOTION, 6, 0.0F, 0.0F);
    f32 sx = icf(w, e, 4034) * x->pad.stick[0] + icf(w, e, 4033) * (f32)e->posture.facing;
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, sx, 0.0F);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    st->stable[0] = st->limit[0] = icf(w, e, 4042);
    st->stable[1] = st->limit[1] = 0.0F;
    la_set(x, 1, true);
}

// ref: ...SpecialSJump::execStatus (0x8108D980): the drift: the held fighter's stick x times (IC 4038 - IC 4039 x its percent, at least IC 4040) plus
// Bowser's own times (IC 4035 - IC 4036 x his percent, at least IC 4037), at most IC 4041, added to the stop energy's x speed (top speed IC 4042)
static void s_jump_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 f30 = 0.0F;
    Entity *v = victim(w, e);
    if (v) {
        f32 f1 = icf(w, e, 4038) - icf(w, e, 4039) * v->fighter.percent;
        if (f1 < icf(w, e, 4040)) f1 = icf(w, e, 4040);
        f30 = 0.0F + brawl_ext(v)->pad.stick[0] * f1;
    }
    f32 f1 = icf(w, e, 4035) - icf(w, e, 4036) * e->fighter.percent;
    if (f1 < icf(w, e, 4037)) f1 = icf(w, e, 4037);
    f32 e1 = f30 + x->pad.stick[0] * f1, lim = icf(w, e, 4041);
    f30 = e1 > lim ? lim : e1 < -lim ? -lim : e1;
    f32 sp = st->speed[0] + f30, top = icf(w, e, 4042);
    st->speed[0] = sp > top ? top : sp < -top ? -top : sp;
}

// ref: ...SpecialSFall::initStatus (0x8108DDA4): the fall: gravity at -IC 4043 (no acceleration), the main energies off
static void s_fall_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    clear_main(x);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, -icf(w, e, 4043));
    x->en[BRAWL_KE_GRAVITY].accel[1] = 0.0F;
    la_set(x, 1, true);
}

// ref: ...SpecialSLanding::initStatus (0x8108E02C): the energies off, RA-Bit 16 down
static void s_land_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    clear_main(x);
    // (the landing from the fall takes the stop energy's drift with it: the probe's stop speed is 0 from the status's first frame)
    x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
    ra_set(x, 16, false);
}

// ref: ...SpecialSLanding::execStatus (0x8108E160): once the script raises RA-Bit 16 (frame 13) the held fighter is hit by the throw (Attack.hitAbsolute
// of the throw specifier 0) and let go, and Bowser bounces: gravity at IC 4045 up, the stop energy (mode 6) at IC 4044 x lr
static void s_land_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (ra_bit(x, 16)) {
        if (ra_bit(x, 17) && held_any(w, e)) ra_set(x, 30, true);   // (the hit is dealt in the fix position, after the fighters' updates: kp_fixpos)
        clear_main(x);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4045));
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, icf(w, e, 4044) * (f32)e->posture.facing, 0.0F);
        ra_set(x, 16, false);
    }
    if (e->situation == SM_GROUND) x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
}

// --- dispatch -------------------------------------------------------------------------------------------------------

static bool kp_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case KP_N: breath_init(w, e); return true;
    // the start statuses (no script of their own; their transition picks the situation's status at once)
    // (they raise LA-Bit 61, "a special just began", which the next status's init takes down after clearing its work variables)
    case KP_S: la_set(x, 61, true); brawl_change_status(w, e, air(e) ? KP_S_AIR_CATCH : KP_S_CATCH); return true;
    case KP_HI: la_set(x, 61, true); brawl_change_status(w, e, air(e) ? KP_HI_A : KP_HI_G); return true;
    case KP_LW: la_set(x, 61, true); brawl_change_status(w, e, air(e) ? KP_LW_A : KP_LW_G); return true;
    case KP_LW_G: if (la_bit(x, 61)) { lw_start(w, e); la_set(x, 61, false); } return true;
    case KP_S_CATCH: case KP_S_AIR_CATCH:
        // ref: ...SpecialS::initStatus (0x8108D4F8)
        if (la_bit(x, 61)) {
            memset(x->ra_int, 0, sizeof x->ra_int);
            memset(x->ra_float, 0, sizeof x->ra_float);
            memset(x->ra_bit, 0, sizeof x->ra_bit);
            la_set(x, 61, false);
        }
        return true;
    case KP_HI_G: hi_g_init(w, e); return true;
    case KP_HI_A: hi_a_init(w, e); return true;
    case KP_LW_A: lw_a_init(w, e); return true;
    case KP_S_SQUAT: ra_set(x, 17, x->catch_victim >= 0); return true;
    case KP_S_JUMP: s_jump_init(w, e); return true;
    case KP_S_FALL: s_fall_init(w, e); return true;
    case KP_S_LAND: s_land_init(w, e); return true;
    default: break;
    }
    return false;
}

static bool kp_exec(World *w, Entity *e, s32 status)
{
    fuel_update(w, e);
    switch (status) {
    case KP_N: breath_exec(w, e); return true;
    case KP_HI_G: hi_g_exec(w, e); return true;
    case KP_HI_A: hi_a_exec(w, e); return true;
    case KP_LW_G: lw_g_exec(w, e); return true;
    case KP_LW_A: lw_a_exec(w, e); return true;
    case KP_S_JUMP: s_jump_exec(w, e); return true;
    case KP_S_LAND: s_land_exec(w, e); return true;
    default: break;
    }
    return false;
}

static bool kp_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case KP_HI_A: hi_a_exit(w, e, next); return true;
    // ref: SpecialSSquat / SpecialSJump / SpecialSFall::exitStatus: out of the chain (not into the next link of it) the hold is cut
    case KP_S_SQUAT:
        if (next != KP_S_JUMP) s_cut(w, e);
        return true;
    case KP_S_JUMP:
        if (next != KP_S_FALL && ra_bit(x, 17)) {
            s_cut(w, e);
            la_set(x, 1, false);
        }
        return true;
    case KP_S_FALL:
        if (next != KP_S_LAND) s_cut(w, e);
        la_set(x, 1, false);
        return true;
    case KP_S_LAND: s_cut(w, e); return true;
    default: break;
    }
    return false;
}

static bool kp_fixpos(World *w, Entity *e, s32 status)
{
    if (status == KP_LW_A) return lw_a_fixpos(w, e);
    return false;
}

// The Flying Slam's hit (Attack.hitAbsolute of the throw specifier 0) is dealt with the frame's other hits, after the fighters' updates and scripts
// (the probe: the held fighter's damage status begins at frame 0, its body hitbox powers up a frame later than a script-applied throw's)
static void kp_late(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == KP_S_LAND && ra_bit(x, 30)) {
        ra_set(x, 30, false);
        Entity *v = held_any(w, e);
        if (v) {
            brawl_throw_apply(w, e);
            if (v->game == SM_GAME_BRAWL) brawl_env_update(w, v);   // (the released fighter is put on the floor it hangs under: the probe's y 0.65 on the hit tick)
        }
    }
}

static void kp_exec_common(World *w, Entity *e, s32 status)
{
    (void)status;
    fuel_update(w, e);
}

const BrawlUniq kBrawlUniqKoopa = { .kind = 0x0B, .init = kp_init, .exec = kp_exec, .exit = kp_exit, .fixpos = kp_fixpos, .late = kp_late,
                                    .exec_common = kp_exec_common, .catch_status = kp_catch_status };

// Whirling Fortress as drawn: from the subaction's frame 6 to 50 (RA-Bit 19, which its script sets and clears there, and the air spin's exit sets again
// for a landing inside IC 24004 frames of IC 24005, hi_a_exit) the game shows his shell alone, his head, arms and legs hidden: the frames of
// sp_bowser_whirl (shell only from tick 226, his body back at 270 .. 276 = frame 50 .. 56) and sp_bowser_whirl_air. Visibility switch 1, group 1 is
// the shell model (ShellBodyM, ShellM; Fall_Special's Model Changer 1 1 shows the same). In the air he stays in it to the end (RA-Bit 18, frames 7 .. 81:
// the frames of sp_bowser_whirl_air show the shell at frame 60, then Fall_Special's). The game's own call is not lifted: its timing is the bits' by the frames (claim brawl.bowser.whirl-shell; the playtests of 2026-10-20 and 2026-12-03: "his head and arms don't hide in up B")
bool brawl_koopa_shell(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_BRAWL || brawl_char(w, e)->base.kind != 0x0B) return false;
    const BrawlExt *x = brawl_cext(e);
    return (x->status == KP_HI_G && ra_bit(x, 19)) || (x->status == KP_HI_A && (ra_bit(x, 19) || ra_bit(x, 18)));
}
