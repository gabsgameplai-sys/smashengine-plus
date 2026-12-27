// brawl_ft_pikachu.c — Pikachu's specials (brawl_uniq.h): Thunder Jolt (0x112; its articles in brawl_article.c),
// Skull Bash (0x113 start, 0x119 hold, 0x11A weak, 0x11B attack, 0x11C end), Quick Attack (0x114 start, 0x117 warp,
// 0x118 end), Thunder (0x115, 0x11D hit). The classes are ft_pikachu.rel's (module 98 in our dumps, named from the
// live vtables) but for Thunder Jolt's exit (sora_melee.rel). Quick Attack reads its own block, data header word 33
// (m98:9530 -> the fighter's +0x2AE44 work +0x7C -> +8; "qa(off)" below), the rest IC-Basic 4000+ (kPikachuParams,
// brawl_article.c). Read with tools/brawl_lift.py, checked against the Dolphin probe (tests/brawl/sp_pikachu_*).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum {
    PIKA_JOLT = 0x112, PIKA_SKULL = 0x113, PIKA_QA_START = 0x114, PIKA_THUNDER = 0x115, PIKA_QA_WARP = 0x117,
    PIKA_QA_END = 0x118, PIKA_SKULL_HOLD = 0x119, PIKA_SKULL_WEAK = 0x11A, PIKA_SKULL_ATTACK = 0x11B,
    PIKA_SKULL_END = 0x11C, PIKA_THUNDER_HIT = 0x11D,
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
static void la_on(BrawlExt *x, int n) { x->la_bit[n / 32] |= 1u << (n % 32); }
static void on(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }
static f32 vlen(f32 a, f32 b)
{
    f32 s = a * a + b * b;
    return s <= 1.17549435e-38F ? 0.0F : sm_sqrtf(s);
}
static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }
static f32 vangle(f32 ax, f32 ay, f32 bx, f32 by) { return atan2r(sm_absf(ax * by - ay * bx), ax * bx + ay * by); }

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// Quick Attack's block (data header word 33; claim brawl.pikachu.params): float or int at a byte offset
static f32 qa(World *w, Entity *e, u32 off) { return brawl_char_word_f(w, e, 33, off / 4); }
static s32 qai(World *w, Entity *e, u32 off) { return brawl_char_word_i(w, e, 33, off / 4); }

// --- Quick Attack ----------------------------------------------------------------------------------------------

// ref: ftPikachuStatusUniqProcessSpecialQuickAttackStart::initStatus (m98 0x810D48FC): every energy off, gravity's
// acceleration qa(8), RA-Basic 2 = qa(0) frames held still
static void qa_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    off(x, BRAWL_KE_MOTION), off(x, BRAWL_KE_GRAVITY), off(x, BRAWL_KE_CONTROL), off(x, BRAWL_KE_STOP);
    x->en[BRAWL_KE_GRAVITY].accel[1] = qa(w, e, 0x8);
    x->ra_int[2] = qai(w, e, 0x0);
}

// ref: ...QuickAttackStart::execStatus (m98 0x810D4A50): in the air held still for RA-Basic 2 frames, then falling at
// qa(8)
static void qa_start_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 n = x->ra_int[2];
    x->ra_int[2] = n - 1;
    if (!air(e)) return;
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    if (n - 1 >= 0) {
        off(x, BRAWL_KE_GRAVITY);
        g->speed[1] = 0.0F;
    } else {
        on(x, BRAWL_KE_GRAVITY);
        g->accel[1] = qa(w, e, 0x8);
    }
}

// ref: ...QuickAttackWarp::initStatus (m98 0x810D4B8C): the zip along the stick. Past qa(0x30) it goes the stick's way
// (turning to it), else straight up; on the ground a stick more than 90 degrees from the floor's normal (not a
// drop-through floor) slides along the floor; speed |stick| (at most 0.999) x qa(0x34) + qa(0x38), x qa(0x3C) for the
// second zip, held in the control energy (speed, stable and limit the zip's vector, no acceleration); the jumps used
// up; SpecialAirHiStart held at frame 12.
static void qa_warp_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 mag = vlen(sx, sy);
    if (mag > 0.999F) mag = 0.999F;
    f32 thr = qa(w, e, 0x30);
    bool fly = true;
    if (mag >= thr && !air(e)) {
        Vec2 n = e->coll.floor_normal;
        fly = vangle(n.x, n.y, sx, sy) < BRAWL_PI * 0.5F || (e->coll.floor_flags & SM_SURF_PASS);
    }
    f32 dx, dy;
    if (fly) {
        x->la_int[1] = ici(w, e, 23003);
        f32 a = BRAWL_PI * 0.5F;
        if (mag > thr) {
            if (sm_absf(sx) > 0.001F) e->posture.facing = sx > 0.0F ? 1 : -1;   // Posture.setStickLR(0)
            a = atan2r(sy, sx);
        }
        f32 s, c;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(a), &s, &c);
        dx = c, dy = s;
    } else {   // along the (flat) floor: the stick's side
        dx = sx > 0.0F ? 1.0F : -1.0F;
        dy = 0.0F;
    }
    if (dx >= 1.1920929e-07F) e->posture.facing = 1;
    else if (dx <= -1.1920929e-07F) e->posture.facing = -1;
    x->ra_float[4] = dx;
    x->ra_float[5] = dy;
    f32 spd = mag * qa(w, e, 0x34) + qa(w, e, 0x38);
    if (x->ra_int[0] >= 1) spd *= qa(w, e, 0x3C);
    dx *= spd, dy *= spd;
    off(x, BRAWL_KE_MOTION), off(x, BRAWL_KE_GRAVITY), off(x, BRAWL_KE_STOP);
    BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL];
    ct->speed[0] = dx, ct->speed[1] = dy;
    ct->accel[0] = ct->accel[1] = 0.0F;
    ct->stable[0] = dx, ct->stable[1] = dy;
    ct->limit[0] = dx, ct->limit[1] = dy;
    x->ctrl_mul = x->ctrl_add = x->ctrl_mul_y = 0.0F;   // (the stick moves nothing: the control mode keeps its last)
    on(x, BRAWL_KE_CONTROL);
    brawl_change_motion(w, e, 0x1DB, 12.0F, 0.0F);
}

// ref: ...QuickAttackEnd::initStatus (m98 0x810D55FC): the zip's speed x qa(0x48) kept (on the ground; none in the
// air) in the stop energy (mode 7) and gravity (mode 0); the control energy cleared and off; RA-Basic 0 counts the zips
static void qa_end_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2] = { 0.0F, 0.0F };
    if (!air(e)) sum_speed(x, s);
    f32 k = qa(w, e, 0x48);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 7, s[0] * k, 0.0F);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1] * k);
    BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL];
    ct->speed[0] = ct->speed[1] = 0.0F;
    off(x, BRAWL_KE_CONTROL);
    x->ra_int[0]++;
    x->ra_int[4] = 0;
}

// ref: ...QuickAttackEnd::execStatus (m98 0x810D5A40): RA-Basic 4 (the script's) steps it: on the ground kinetic 6 once
// it is set; in the air at 0 the fall is held (gravity off, its speed losing a ninth, the control braking by IC 3030),
// at 1 a second zip when the stick (past qa(0x30)) turns more than qa(0x4C) degrees from the first (twice at most),
// else the fall: gravity IC 3023, the drift's top speed IC 3029 x qa(0x40)
static void qa_end_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 st = x->ra_int[4];
    s32 r = st;
    if (!air(e)) {
        if (st != 0) {
            brawl_change_kinetic(w, e, 6);
            r = 2;
        }
    } else if (st <= 0) {
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        g->accel[1] = 0.0F;
        g->speed[1] = g->speed[1] - g->speed[1] / 9.0F;
        on(x, BRAWL_KE_GRAVITY);
        BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL];
        ct->brake[0] = ct->brake[1] = icf(w, e, 3030);
        on(x, BRAWL_KE_CONTROL);
    } else {
        bool again = false;
        if (st == 1 && x->ra_int[0] < 2) {
            f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
            if (vlen(sx, sy) >= qa(w, e, 0x30) &&
                vangle(x->ra_float[4], x->ra_float[5], sx, sy) > 0.017453292F * (f32)qai(w, e, 0x4C))
                again = true;
        }
        if (again) {
            x->pending_status = PIKA_QA_WARP;
        } else {
            r = 2;
            x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 3023);
            on(x, BRAWL_KE_GRAVITY);
            x->en[BRAWL_KE_CONTROL].limit[0] = icf(w, e, 3029) * qa(w, e, 0x40);
            x->en[BRAWL_KE_CONTROL].limit[1] = 0.0F;
            on(x, BRAWL_KE_CONTROL);
        }
    }
    if (r != st) x->ra_int[4] = r;
}

// ref: ...QuickAttackEnd::exitStatus (m98 0x810D5EB0)
static void qa_end_exit(World *w, Entity *e)
{
    if (!air(e)) return;
    BrawlExt *x = brawl_ext(e);
    x->la_float[0] = qa(w, e, 0x54);
    x->la_float[1] = qa(w, e, 0x50);
    la_on(x, 3);
}

// ref: ...QuickAttackWarp::execFixPos (m98 0x810D5120): the body (node 3) pitched along the zip and stretched
// (ground: the floor's slope + qa(0xC), scale qa(0x10..0x18); air: the flight's angle + qa(0x1C) - 90 degrees, scale
// qa(0x20..0x28)); touching a floor, ceiling or wall more than 90 + qa(0x44) degrees from the zip ends it
static void qa_warp_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 deg;
    f32 sc[3];
    if (!air(e)) {
        Vec2 n = e->coll.floor_normal;
        deg = 57.29578F * atan2r(n.x, n.y) * (f32)e->posture.facing + 57.29578F * qa(w, e, 0xC);
        sc[0] = qa(w, e, 0x10), sc[1] = qa(w, e, 0x14), sc[2] = qa(w, e, 0x18);
    } else {
        f32 s[2];
        sum_speed(x, s);
        deg = 57.29578F * atan2r(sm_absf(s[0]), s[1]) + (57.29578F * qa(w, e, 0x1C) - 90.0F);
        sc[0] = qa(w, e, 0x20), sc[1] = qa(w, e, 0x24), sc[2] = qa(w, e, 0x28);
    }
    brawl_node_override(e, 3, deg, sc);
    f32 lim = 0.017453292F * (90.0F + (f32)qai(w, e, 0x44));
    f32 dx = x->en[BRAWL_KE_CONTROL].speed[0], dy = x->en[BRAWL_KE_CONTROL].speed[1];
    u32 m = e->coll.mask_curr;
    bool hit = (m & SM_COLL_FLOOR) && vangle(dx, dy, e->coll.floor_normal.x, e->coll.floor_normal.y) > lim;
    hit |= (m & SM_COLL_CEIL) && vangle(dx, dy, e->coll.ceil_normal.x, e->coll.ceil_normal.y) > lim;
    hit |= (m & SM_COLL_LWALL) && vangle(dx, dy, e->coll.lwall_normal.x, e->coll.lwall_normal.y) > lim;
    hit |= (m & SM_COLL_RWALL) && vangle(dx, dy, e->coll.rwall_normal.x, e->coll.rwall_normal.y) > lim;
    if (hit) x->pending_status = PIKA_QA_END;
}

// --- Skull Bash -------------------------------------------------------------------------------------------------

// ref: ftPikachuStatusUniqProcessSpecialSkullBash::initStatus (m98 0x810D6140): in the air gravity from rest at
// -IC 4011, the stop energy (mode 6) from the speed's x / IC 4009 with acceleration (IC 4010, 0); on the ground gravity
// and stop off; control and motion off. A quick flick (within IC 4004 frames) starts the charge at IC 4005 (RA-Basic 0,
// RA-Bit 16).
static void skull_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e)) {
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        g->speed[1] = 0.0F;
        g->accel[1] = -icf(w, e, 4011);
        on(x, BRAWL_KE_GRAVITY);
        f32 s[2];
        sum_speed(x, s);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] / icf(w, e, 4009), 0.0F);
        x->en[BRAWL_KE_STOP].accel[0] = icf(w, e, 4010);
        x->en[BRAWL_KE_STOP].accel[1] = 0.0F;
    } else {
        off(x, BRAWL_KE_GRAVITY);
        off(x, BRAWL_KE_STOP);
    }
    off(x, BRAWL_KE_CONTROL);
    off(x, BRAWL_KE_MOTION);
    if ((s32)(x->pad.flick[0] & 255) < (s32)icf(w, e, 4004)) {
        x->ra_int[0] = (s32)icf(w, e, 4005);
        ra_set(x, 16, true);
    }
}

// ref: ...SkullBashWeak::initStatus (m98 0x810D653C): RA-Float 4 = the charge's share (RA-Basic 0 / IC 4006, 0..1),
// RA-Basic 1 = IC 24001 x that
static void skull_weak_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 k = (f32)x->ra_int[0] / (f32)(s32)icf(w, e, 4006);
    if (!(k >= 0.0F)) k = 0.0F;
    if (k > 1.0F) k = 1.0F;
    x->ra_float[4] = k;
    x->ra_int[1] = (s32)((f32)ici(w, e, 24001) * k);
}

// ref: ...SkullBashAttack::initStatus (m98 0x810D668C): launched at (IC 4012 + IC 4013 x charge) x lr in the stop
// energy (mode 22), gravity from IC 4014 x (0.5 + 0.5 x charge / IC 4006); control and motion off
static void skull_attack_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 n = (f32)x->ra_int[0];
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, (icf(w, e, 4012) + icf(w, e, 4013) * n) * (f32)e->posture.facing, 0.0F);
    f32 vy = 0.5F * icf(w, e, 4014) + icf(w, e, 4014) * (0.5F * n / icf(w, e, 4006));
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy);
    off(x, BRAWL_KE_CONTROL);
    off(x, BRAWL_KE_MOTION);
}

// ref: ...SkullBashAttack::execStatus (m98 0x810D68F4): gravity -IC 4015 (after RA-Bit 18, the hit: -IC 4019, the
// stop energy braking IC 4018) with terminal speed IC 4016; once, the attack's power x (IC 4007 + charge x IC 4008) /
// IC 4007 (Attack.setPowerMulStatus)
static void skull_attack_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    if (ra_bit(x, 18)) {
        g->accel[1] = -icf(w, e, 4019);
        x->en[BRAWL_KE_STOP].accel[0] = -icf(w, e, 4018);
        x->en[BRAWL_KE_STOP].accel[1] = 0.0F;
    } else {
        g->accel[1] = -icf(w, e, 4015);
    }
    g->stable[1] = icf(w, e, 4016);
    if (!ra_bit(x, 19)) {
        x->atk_mul_status = (icf(w, e, 4007) + (f32)x->ra_int[0] * icf(w, e, 4008)) / icf(w, e, 4007);
        ra_set(x, 19, true);
    }
}

// ref: m98:10b10 (SpecialSkullBashAttack's response to its hit, traced by its write of RA-Bit 20 on the hit frame): the
// stop energy off, gravity's speed 0 if the main speed rises, RA-Bit 20 (the action's term into SpecialSkullBashEnd)
static void skull_attack_hit(World *w, Entity *e)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    off(x, BRAWL_KE_STOP);
    f32 s[2];
    sum_speed(x, s);
    if (s[1] > 0.0F) x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
    ra_set(x, 20, true);
}

static void pika_attack(World *w, Entity *e, s32 status)
{
    if (status == PIKA_SKULL_ATTACK) skull_attack_hit(w, e);
}

// ref: ...SkullBashEnd::initStatus / execStatus (m98 0x810D6C44 / 0x810D6D70): the speed's x / IC 4017 kept (stop
// mode 6), control off; in the air falling at -IC 4019
static void skull_end_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] / icf(w, e, 4017), 0.0F);
    off(x, BRAWL_KE_CONTROL);
}

// --- dispatch ---------------------------------------------------------------------------------------------------

// --- Thunder (0x115 SpecialThunder, 0x11D SpecialThunderHit; its cloud and bolts: brawl_article.c) -----------------

// Model.getNodeGlobalPosition(24, 1): the node the bolts meet
static Vec3 node24(World *w, Entity *e)
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    return nb > 24 ? v3(m[24].m[3][0], m[24].m[3][1], m[24].m[3][2]) : e->posture.pos;
}

// ref: ftPikachuStatusUniqProcessSpecialThunder::execFixPosCounter (m98, the SpecialThunder class): a bolt of its cloud
// meeting node 24 (brawl_art_thunder_catch, m98:17dec) puts Pikachu in SpecialThunderHit (claim brawl.pikachu.thunder)
static void thunder_fixpos(World *w, Entity *e)
{
    if (brawl_art_thunder_catch(w, e, node24(w, e))) brawl_ext(e)->pending_status = PIKA_THUNDER_HIT;
}

// ref: ftPikachuStatusUniqProcessSpecialThunderHit::execStatus (m98): on each situation change the kinetic type (6 on
// the ground, 10 in the air with gravity's speed IC 4040 up, falling by IC 4041, limits IC 4040), then its bolts stop at
// node 24's height (m98:1856c)
static void thunder_hit_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 sit = air(e) ? 2 : 0;
    if (sit != x->ra_int[2]) {
        x->ra_int[2] = sit;
        if (sit == 0) {
            brawl_change_kinetic(w, e, 6);
        } else {
            brawl_change_kinetic(w, e, 10);
            BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
            g->speed[1] = icf(w, e, 4040);
            g->accel[1] = -icf(w, e, 4041);
            g->stable[1] = icf(w, e, 4040);
            g->brake[1] = 0.0F;
            g->limit[1] = icf(w, e, 4040);
        }
    }
    brawl_art_thunder_stop(w, e, node24(w, e).y);
}

static bool pika_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case PIKA_QA_START: qa_start_init(w, e); break;
    case PIKA_QA_WARP: qa_warp_init(w, e); break;
    case PIKA_QA_END: qa_end_init(w, e); break;
    case PIKA_SKULL: skull_init(w, e); break;
    case PIKA_SKULL_WEAK: skull_weak_init(w, e); break;
    case PIKA_SKULL_ATTACK: skull_attack_init(w, e); break;
    case PIKA_SKULL_END: skull_end_init(w, e); break;
    case PIKA_THUNDER: brawl_ext(e)->ra_int[3] = -1; break;   // ref: SpecialThunder::initStatus
    case PIKA_THUNDER_HIT:   // ref: SpecialThunderHit::initStatus (the bolts' attack linked to Pikachu's: RA-Bit 18)
        brawl_ext(e)->ra_int[2] = -1;
        ra_set(brawl_ext(e), 18, true);
        // the strike on him: PtcPikachuKaminariHit (ef_pikachu 6) at his place, in the world (probe sp_pikachu_thunder: req by m98 0x81096068
        // at (60, 0.65) the tick 0x11D begins; _air at (60, 11.71)). claim brawl.pikachu.thunder-fx
        brawl_gfx_world(w, e, 0x80006u, e->posture.pos, v3(0.0F, 0.0F, 0.0F), 1.0F);
        break;
    default: return false;
    }
    return true;
}

static bool pika_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case PIKA_QA_START: qa_start_exec(w, e); break;
    case PIKA_QA_END: qa_end_exec(w, e); break;
    case PIKA_SKULL_ATTACK: skull_attack_exec(w, e); break;
    case PIKA_THUNDER_HIT: thunder_hit_exec(w, e); break;
    case PIKA_SKULL_END:
        if (air(e)) {
            brawl_ext(e)->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4019);
            on(brawl_ext(e), BRAWL_KE_GRAVITY);
        }
        break;
    default: return false;
    }
    return true;
}

static bool pika_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (status == PIKA_QA_END) qa_end_exit(w, e);
    else if (status == PIKA_JOLT && air(e)) brawl_ext(e)->la_float[0] = (f32)ici(w, e, 24000);   // ref: ...ThunderJolt::exitStatus
    else if (status == PIKA_THUNDER_HIT && ra_bit(brawl_ext(e), 18)) {   // ref: SpecialThunderHit::exitStatus
        brawl_art_thunder_end(w, e);
        ra_set(brawl_ext(e), 18, false);
    }
    else return false;
    return true;
}

static bool pika_fixpos(World *w, Entity *e, s32 status)
{
    if (status == PIKA_THUNDER) {
        thunder_fixpos(w, e);
        return true;
    }
    if (status != PIKA_QA_WARP) return false;
    qa_warp_fixpos(w, e);
    return true;
}

const BrawlUniq kBrawlUniqPikachu = { .kind = 0x07, .init = pika_init, .exec = pika_exec, .exit = pika_exit,
                                      .fixpos = pika_fixpos, .attack = pika_attack };
