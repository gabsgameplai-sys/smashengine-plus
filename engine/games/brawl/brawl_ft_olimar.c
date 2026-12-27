// brawl_ft_olimar.c — Olimar (ftKind 0x19, brawl.toml `olimar`): his own statuses and the Pikmin he commands (brawl_art_pikmin*.c). The classes are
// ft_pikmin.rel's (module 113 in our dumps, ftPikminStatusUniqProcess*) and sora_melee.rel's ftPikminTransactor; read with tools/brawl_lift.py, checked against
// the Dolphin probe (tests/brawl/sp_olimar_*). His statuses run on their action scripts; what the game's code adds is here. Claims brawl.pikmin.*.
//
// 0x112 SpecialN (the pluck: the scripts make the Pikmin, brawl_art_pikmin.c), 0x113 SpecialS (the throw), 0x114 SpecialHi (the Chain), 0x115 SpecialLw (the order).
#include "brawl_uniq.h"
#include "brawl_cliff.h"
#include "brawl_fxevent.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum { OL_N = 0x112, OL_S = 0x113, OL_HI = 0x114, OL_LW = 0x115 };

static bool ra(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1u; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

// ref: ftPikmin::processUpdate (m113:a2a4, vtable +0x14): out of hitlag, before the fighter's own update, the trail and the queue; for the order (0x115) the whistle's
// frame (RA-Bit 16, the subaction's frame 11) regroups the queue
static void ol_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    brawl_pikmin_owner_update(w, e);
    if (x->status == OL_LW && ra(x, 16)) {
        brawl_pikmin_whistle(w, e);
        ra_set(x, 16, false);
    }
}

// ref: ftPikminStatusUniqProcessSpecialS::initStatus (m113:115b0): he turns to the stick, takes the Pikmin at the front of the queue into his hand (status 20)
static void throw_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0];
    if (sx != 0.0F) e->posture.facing = sx < 0.0F ? -1 : 1;   // (Posture.setStickLR(0): to the side the stick is on)
    if (brawl_pikmin_take(w, e, 1) > 0) {
        Entity *p = brawl_pikmin_active(w, e, 0);
        brawl_pikmin_command(w, p, 20);
        p->posture.facing = e->posture.facing;
        ra_set(x, 18, true);
    }
}

// ref: ftPikmin::processUpdate (m113:c024) in SpecialS (m113:11b28): after the motion's update the Pikmin in his hand is asked to go to his hand node (RHaveN, node 41)
static void throw_hand(World *w, Entity *e)
{
    Entity *p = brawl_pikmin_active(w, e, 0);
    if (!p) return;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    if (nb <= 41) return;
    BrawlArtExt *x = brawl_art(p);
    x->la_float[4] = m[41].m[3][0];
    x->la_float[5] = m[41].m[3][1];
}

// ref: ftPikminStatusUniqProcessSpecialS::execFixPos (m113:116c0): at the subaction's frame 8 (RA-Bit 16) the Pikmin in his hand is thrown: put at IC 4002 ahead of
// his place and IC 4003 above it (turned to the floor's slope), turned to his facing, in status 21; held long enough (RA-Bit 17) it flies faster (its RA-Bit 0)
static void throw_go(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra(x, 16)) return;
    ra_set(x, 16, false);
    Entity *p = brawl_pikmin_active(w, e, 0);
    if (!p) return;
    BrawlArtExt *px = brawl_art(p);
    if (ra(x, 17)) px->ra_bit |= 1u;
    p->posture.facing = e->posture.facing;
    f32 lr = (f32)e->posture.facing;
    f32 ang = 0.0F;
    Vec2 n = { 0.0F, 1.0F };
    if (e->situation == SM_GROUND && e->coll.floor_normal.y != 0.0F) {
        n = e->coll.floor_normal;
        ang = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(n.x, n.y));
    }
    px->ra_float[0] = ang;   // (the game leaves the stuck check's sum there, which its own energy keeps at nothing)
    f32 ox = brawl_ic_basic_f(w, e, 4002), oy = brawl_ic_basic_f(w, e, 4003);
    if (lr < 0.0F) ox = -ox;
    if (ang != 0.0F) {
        f32 sn, cs;
        brawl_sincos_rad(-ang, &sn, &cs);
        f32 rx = ox * cs - oy * sn, ry = ox * sn + oy * cs;
        ox = rx;
        oy = ry;
    }
    f32 sc = e->posture.scale > 0.0F ? e->posture.scale : 1.0F;
    p->posture.pos = p->posture.pos_prev = v3(e->posture.pos.x + ox * sc, e->posture.pos.y + oy * sc, 0.0F);
    brawl_pikmin_command(w, p, 21);
    brawl_pikmin_send_out(w, e);
}

// ref: ftPikminStatusUniqProcessSpecialHi::initStatus (m113:132a0): every Pikmin that can be used (the whole queue) is taken, the Chain (his article 2) made with the
// number it carries, and each Pikmin put in status 46 (it makes for him)
static void chain_init(World *w, Entity *e)
{
    s32 n = brawl_pikmin_take(w, e, 99);
    if (n <= 0) return;
    Entity *c = brawl_art_make(w, e, 2, NULL);
    if (c) brawl_art(c)->la_int[0] = n;
    for (s32 i = 0; i < n; i++) {
        Entity *p = brawl_pikmin_active(w, e, i);
        if (p) {
            brawl_pikmin_command(w, p, 46);
        }
    }
}

// ref: ftPikminStatusUniqProcessSpecialHi::execFixPos (m113:134d8): RA-Bit 19 (the subaction's frame 11) sends the Chain out (its status 1) and the Pikmin along
// it (47, the hitbox); RA-Bit 20 (frame 50) lets them go (10 on the ground, 8 in the air) and the chain is gone
static void chain_go(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *c = brawl_owner_article(w, e, 2);
    if (c && brawl_art(c)->la_int[3]) {   // ref: Fighter::notifyEventLink 2109 (m113:b9..): the Pikmin on the chain (46 / 47) go to 48
        brawl_art(c)->la_int[3] = 0;
        for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
            Entity *p = brawl_pikmin_active(w, e, i);
            if (brawl_art(p)->status == 46 || brawl_art(p)->status == 47) brawl_pikmin_command(w, p, 48);
        }
    }
    if (ra(x, 19)) {
        ra_set(x, 19, false);
        if (!brawl_pikmin_active(w, e, 0)) return;
        if (c) {
            brawl_art_change_status(w, c, 1);
            brawl_chain_fixpos(w, c);   // (the chain's own fixpos follows his in that frame)
        }
        for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) brawl_pikmin_command(w, brawl_pikmin_active(w, e, i), 47);
    } else if (ra(x, 20)) {
        ra_set(x, 20, false);
        s32 st = e->situation == SM_GROUND ? 10 : 8;
        for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
            // ref: m113:19ba8: let go, a Pikmin stands where its node 5 is (all three on the same place at the end of the chain; the probe: 1.09 behind him and 2.24
            // above his feet, claim brawl.pikmin.chain-release)
            Entity *p = brawl_pikmin_active(w, e, i);
            p->posture.pos = p->posture.pos_prev = v3(e->posture.pos.x - (f32)e->posture.facing * 1.09F, e->posture.pos.y + 2.24F, 0.0F);
            brawl_pikmin_command(w, p, st);
        }
        brawl_pikmin_send_out(w, e);
        if (c) brawl_art_remove(w, c);
    }
}

// --- the smash attacks and the aerials: the Pikmin that does the hitting ------------------------------------------------------------------------------
// ref: ftPikminStatusUniqProcessAttackS4Start / SmashAttack / AttackHi4Start / AttackAir (m113:129f8.., 7ab9c..) and ftPikmin::notifyEventChangeStatus (m113:a42c)
enum {
    ST_S4_START = 0x2A, ST_S4_HOLD, ST_S4, ST_LW4_START, ST_LW4_HOLD, ST_LW4, ST_HI4_START, ST_HI4_HOLD, ST_HI4, ST_AIR, ST_CATCH, ST_CATCH_PULL, ST_CATCH_DASH,
    ST_CATCH_1F, ST_CATCH_TURN, ST_CATCH_WAIT, ST_CATCH_ATTACK, ST_CATCH_CUT, ST_THROW
};

// a Pikmin of the queue is taken out to do the move: n of them, each put in status st, turned to his facing (or against it)
static void pk_take(World *w, Entity *e, s32 n, s32 st, bool against)
{
    brawl_pikmin_take(w, e, n);
    for (s32 i = 0; i < n; i++) {
        Entity *p = brawl_pikmin_active(w, e, i);
        if (!p) break;
        p->posture.facing = (i == 1 && against) ? (s8)-e->posture.facing : e->posture.facing;
        brawl_pikmin_command(w, p, st);
    }
}

// the power of the smash (Attack.setPowerMulStatus: 1 + (IC 3162 - 1) x the charge, claim brawl.smash.charge) to the Pikmin that hit with it
static void pk_power(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 mul = ((x->ra_bit[0] >> 3) & 1u) ? 1.0F + (brawl_ic_basic_f(w, e, 3162) - 1.0F) * x->ra_float[0] : 1.0F;
    for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
        BrawlArtExt *px = brawl_art(brawl_pikmin_active(w, e, i));
        px->atk_mul = mul;
        px->pow_mul = x->pow_mul;   // (the staleness of the move he is in, read when it began: the Pikmin's hit is that move's)
    }
}

// ref: m113:1b19c / vf1bc(10): the Pikmin let go. One that is striking (16, 19, 28: the probe's smashes leave it to finish its own motion, the dummy's hit even throws
// it back off the stage) is not asked: claim brawl.pikmin.release-request
static void pk_release(World *w, Entity *e)
{
    for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
        Entity *p = brawl_pikmin_active(w, e, i);
        s32 st = brawl_art(p)->status;
        if (st == 16 || st == 17 || st == 19 || st == 28) continue;
        brawl_pikmin_command(w, p, 10);
    }
    brawl_pikmin_send_out(w, e);
}

// ref: ftPikmin::processUpdate (m113:c024 for the dsmash, m113:12c9c for the others): the places the Pikmin make for each frame, from his feet (node 0): one IC 4004 / 4005 ahead
// (scaled, turned to his facing) for the side smash, two IC 4008 / 4009 to both sides for the down smash, his hand (node 41) for the aerials
static void pk_targets(World *w, Entity *e, s32 st)
{
    f32 sc = e->posture.scale > 0.0F ? e->posture.scale : 1.0F;
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    f32 ox = 0.0F, oy = 0.0F;
    s32 two = 0;
    if (st >= ST_S4_START && st <= ST_S4) {
        ox = brawl_ic_basic_f(w, e, 4004) * sc * lr;
        oy = brawl_ic_basic_f(w, e, 4005) * sc;
    } else if (st == ST_CATCH || st == ST_CATCH_PULL || st == ST_CATCH_DASH || st == ST_CATCH_TURN) {   // ref: m113:13c7c: IC 4010 / 4011 from his feet (the grab's reach)
        Entity *p = brawl_pikmin_active(w, e, 0);
        if (!p) return;
        brawl_art(p)->la_float[4] = e->posture.pos.x + brawl_ic_basic_f(w, e, 4010) * sc * lr;
        brawl_art(p)->la_float[5] = e->posture.pos.y + brawl_ic_basic_f(w, e, 4011) * sc;
        return;
    } else if (st >= ST_HI4_START && st <= ST_HI4) {   // (the probe: the up smash's Pikmin goes to 5.0 over his feet, straight up; its constant was not found: claim brawl.pikmin.usmash-place)
        oy = 5.0F * sc;
    } else if (st >= ST_LW4_START && st <= ST_LW4) {
        ox = brawl_ic_basic_f(w, e, 4008) * sc * lr;
        oy = brawl_ic_basic_f(w, e, 4009) * sc;
        two = 1;
    } else if (st == ST_AIR) {   // his hand node (RHaveN, 41): m113:12874
        Entity *p = brawl_pikmin_active(w, e, 0);
        if (!p) return;
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, e, m);
        if (nb <= 41) return;
        brawl_art(p)->la_float[4] = m[41].m[3][0];
        brawl_art(p)->la_float[5] = m[41].m[3][1];
        return;
    } else {
        return;
    }
    for (s32 i = 0; i < 2; i++) {
        Entity *p = brawl_pikmin_active(w, e, i);
        if (!p) break;
        f32 sg = (two && i == 1) ? -1.0F : 1.0F;
        BrawlArtExt *x = brawl_art(p);
        x->la_float[4] = e->posture.pos.x + ox * sg;
        x->la_float[5] = e->posture.pos.y + oy * sg;
        if (!two) break;
    }
}

// ref: m113:12954: the Pikmin of the aerial is put in the air follow (8) and let go
static void air_release(World *w, Entity *e)
{
    Entity *p = brawl_pikmin_active(w, e, 0);
    if (!p) return;
    brawl_pikmin_command(w, p, 8);
    brawl_pikmin_send_out(w, e);
}

static void smash_init(World *w, Entity *e, s32 st)
{
    switch (st) {
    case ST_S4_START: pk_take(w, e, 1, 15, false); break;
    case ST_HI4_START: pk_take(w, e, 1, 27, false); break;
    case ST_LW4_START: pk_take(w, e, 2, 18, true); break;
    case ST_S4: case ST_LW4: case ST_HI4: pk_power(w, e); break;
    case ST_CATCH: case ST_CATCH_DASH: case ST_CATCH_TURN:   // ref: ftPikminStatusUniqProcessCatch::initStatus (m113:7c748): a Pikmin (32) to reach out, turned the way he faces (the turn grab the other way); none: RA-Bit 16
        if (brawl_pikmin_take(w, e, 1) > 0) {
            Entity *p = brawl_pikmin_active(w, e, 0);
            p->posture.facing = st == ST_CATCH_TURN ? (s8)-e->posture.facing : e->posture.facing;
            brawl_pikmin_command(w, p, 32);
        } else {
            ra_set(brawl_ext(e), 16, true);
        }
        break;
    case ST_CATCH_ATTACK: {   // ref: ftPikmin::notifyEventChangeStatus (m113:a42c) for 58: the Pikmin that holds pummels (37)
        Entity *p = brawl_pikmin_active(w, e, 0);
        if (p) brawl_pikmin_command(w, p, 37);
        break;
    }
    case ST_CATCH_CUT: {   // the victim broke free: the Pikmin lets go too (36)
        Entity *p = brawl_pikmin_active(w, e, 0);
        if (p && brawl_art(p)->status >= 34 && brawl_art(p)->status <= 37) brawl_pikmin_command(w, p, 36);
        break;
    }
    case ST_THROW: {   // ref: ftPikminStatusUniqProcessThrow::initStatus (m113:79aec): RA-Basic 0, the throw's motion kind 114 .. 117 (forward, back, up, down), sets the Pikmin's RA-Bit 0 .. 3, which
                       // its hold (35) answers by the throw that matches (38 .. 41: the scripts of the throw hits)
        Entity *p = brawl_pikmin_active(w, e, 0);
        s32 k = brawl_ext(e)->ra_int[0];
        if (k < 114 || k > 117) k = brawl_ext(e)->motion;
        if (p && k >= 114 && k <= 117) {
            brawl_art(p)->ra_bit |= 1u << (k - 114);
            brawl_ext(e)->ra_float[4] = 1.0F;
        }
        break;
    }
    default: break;
    }
}

// ref: ftStatusUniqProcessSmashAttack::execFixPos (m113:79e1c): RA-Bit 16 (the strike's frame) puts the Pikmin to the hit: 16 (side), 19 (down, both), 28 (up)
static void smash_go(World *w, Entity *e, s32 st)
{
    BrawlExt *x = brawl_ext(e);
    if (st == ST_AIR) {   // ref: ftPikminStatusUniqProcessAttackAir::execFixPos (m113:7b250): RA-Bit 16 takes a Pikmin for the aerial (its motion 30 .. 33 by the aerial, status 14), RA-Bit 17 lets it go
        if (ra(x, 16)) {
            ra_set(x, 16, false);
            if (brawl_pikmin_take(w, e, 1) > 0) {
                Entity *p = brawl_pikmin_active(w, e, 0);
                s32 kind = x->motion == 0x64 ? 31 : x->motion == 0x65 ? 32 : x->motion == 0x66 ? 33 : 30;
                brawl_art_change_motion(w, p, kind);
                brawl_pikmin_command(w, p, 14);
                p->posture.facing = e->posture.facing;
            }
        } else if (ra(x, 17)) {
            ra_set(x, 17, false);
            air_release(w, e);
        }
        return;
    }
    if (st == ST_S4_START) {
        Entity *p = brawl_pikmin_active(w, e, 0);
        if (p) p->posture.facing = e->posture.facing;
        return;
    }
    if ((st != ST_S4 && st != ST_LW4 && st != ST_HI4) || !ra(x, 16)) return;
    ra_set(x, 16, false);
    if (!brawl_pikmin_active(w, e, 0)) return;
    for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
        Entity *p = brawl_pikmin_active(w, e, i);
        if (st == ST_S4) {
            p->posture.facing = e->posture.facing;
            brawl_pikmin_command(w, p, 16);
        } else if (st == ST_LW4) {
            brawl_pikmin_command(w, p, 19);
        } else {
            brawl_pikmin_command(w, p, 28);
        }
        if (st != ST_LW4 || i == 1) break;
    }
    pk_power(w, e);
}

// the Pikmin let go when the move ends
static void smash_exit(World *w, Entity *e, s32 st, s32 next)
{
    bool go = false;
    if (st == ST_AIR) air_release(w, e);
    switch (st) {
    case ST_S4_START: go = next != ST_S4_HOLD && next != ST_S4; break;
    case ST_S4_HOLD: go = next != ST_S4; break;
    case ST_S4: case ST_LW4: case ST_HI4: go = true; break;
    case ST_HI4_START: go = next != ST_HI4_HOLD && next != ST_HI4; break;
    case ST_HI4_HOLD: go = next != ST_HI4; break;
    case ST_LW4_START: case ST_LW4_HOLD: go = next != ST_LW4_HOLD && next != ST_LW4; break;
    case ST_CATCH_WAIT: case ST_CATCH_ATTACK:   // ref: ftPikminStatusUniqProcessCatchWait::exitStatus (m113:7cb1c): out of the hold for anything but the hold, a pummel, the cut or the throw the Pikmin
                                                // is told (1111) to let go: in the air it falls (10), on the ground it is done (36)
        if (next != ST_CATCH_WAIT && next != ST_CATCH_ATTACK && next != ST_CATCH_CUT && next != ST_THROW && next != 0xF1 && brawl_pikmin_active(w, e, 0)) {
            Entity *p = brawl_pikmin_active(w, e, 0);
            brawl_pikmin_command(w, p, p->situation == SM_GROUND ? 36 : 10);
            brawl_pikmin_send_out(w, e);
        }
        break;
    case ST_CATCH_CUT: case ST_THROW:   // ref: ftPikmin::notifyEventChangeStatus (m113:a42c) for 59 / 60 out: the Pikmin goes back to the queue
        if (brawl_pikmin_active(w, e, 0)) brawl_pikmin_send_out(w, e);
        break;
    case ST_CATCH: case ST_CATCH_DASH: case ST_CATCH_TURN:   // ref: ftPikminStatusUniqProcessCatch::exitStatus (m113:7c84c): unless it goes on to the hold, the Pikmin is let go (10) if it has not come back already (RA-Bit 17)
        if (next != ST_CATCH_WAIT && brawl_pikmin_active(w, e, 0)) {
            if (!ra(brawl_ext(e), 17)) brawl_pikmin_command(w, brawl_pikmin_active(w, e, 0), 10);
            brawl_pikmin_send_out(w, e);
        }
        ra_set(brawl_ext(e), 16, false);
        ra_set(brawl_ext(e), 17, false);
        break;
    default: break;
    }
    if (go && brawl_pikmin_active(w, e, 0)) pk_release(w, e);
}

// ref: Fighter::notifyEventLink case 8 (a catch box of his caught): he stays in his Catch while the Pikmin that caught it (34) pulls
static s32 ol_catch_status(World *w, Entity *g, s32 action)
{
    (void)action;
    Entity *p = brawl_pikmin_active(w, g, 0);
    if (p) brawl_pikmin_command(w, p, 34);
    return BRAWL_CATCH_STAY;
}

static bool ol_init(World *w, Entity *e, s32 status)
{
    if (status == OL_S) throw_init(w, e);
    else if (status == OL_HI) chain_init(w, e);
    return true;
}

// the common statuses he overrides: the smashes and aerials make a Pikmin do the hitting, the grab uses one to catch
static bool ol_init_common(World *w, Entity *e, s32 status)
{
    if (status == 270) brawl_olimar_antenna(w, e);
    smash_init(w, e, status);
    return true;
}

static bool ol_fixpos_common(World *w, Entity *e, s32 status)
{
    smash_go(w, e, status);
    // (the Swallowed statuses, 0xD0..0xD4, go on to the common execFixPos: Kirby's Inhale pulled Olimar to his mouth and never took him in, the victim's arrival,
    // RA-Bit 18, being read there; tests/brawl/sp_kirby_copy_pikmin)
    return status < 0xD0 || status > 0xD4;
}

static void ol_exit_common(World *w, Entity *e, s32 status, s32 next)
{
    smash_exit(w, e, status, next);
}

static void ol_act_end(World *w, Entity *e)
{
    s32 st = brawl_ext(e)->status;
    if (st == OL_S) throw_hand(w, e);
    else if (st == OL_HI) brawl_chain_hand(w, e);
    else if (st < 0x112) pk_targets(w, e, st);
}

static bool ol_fixpos(World *w, Entity *e, s32 status)
{
    if (status == OL_S) throw_go(w, e);
    else if (status == OL_HI) chain_go(w, e);
    return true;
}

// ref: ftPikminStatusUniqProcessSpecialS::exitStatus (m113:11a40): a throw cut off with the Pikmin still in his hand lets it go (status 10) unless the move ends
// in Wait or Fall
static bool ol_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status == OL_S) {
        Entity *p = brawl_pikmin_active(w, e, 0);
        if (p) {
            if (next != BST_WAIT && next != BST_FALL) brawl_pikmin_command(w, p, 10);
            brawl_pikmin_send_out(w, e);
        }
        ra_set(brawl_ext(e), 18, false);
    }
    // ref: ftPikminStatusUniqProcessSpecialHi::exitStatus (m113:13714): cut off, the ones still on the chain are let go (10) unless the move ends in Wait, Fall or the Chain's hang
    if (status == OL_HI) {
        if (brawl_pikmin_active(w, e, 0) && next != 0x7F && next != 0x80) {   // (the air tether keeps them: brawl_olimar_tether)
            if (next != BST_FALL && next != BST_WAIT && next != 0x7F && next != 0x80)
                for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) brawl_pikmin_command(w, brawl_pikmin_active(w, e, i), 10);
            brawl_pikmin_send_out(w, e);
        }
        Entity *c = brawl_owner_article(w, e, 2);
        if (c && next != 0x7F && next != 0x80) brawl_art_remove(w, c);   // (the exit script: the Chain stays for the air tether)
        ra_set(brawl_ext(e), 19, false);
        ra_set(brawl_ext(e), 20, false);
    }
    return true;
}

// ref: ftPikmin::notifyEventChangeStatus (m113:a42c), its ledge cases: the Pikmin hidden at the ledge (51: those Cliff_Wait hid at his place, and those
// whose own action 8 hid them near him while he was in a ledge status) come out (m113:b91c, brawl_pikmin_unhide) when he leaves the ledge for good, not
// into another of the ledge statuses (m113:10e18: 0x73..0x75, 0x80, 0x81, 0x92..0x94, 0xC0, 0xC2):
//   from Cliff_Wait (0x75) other than to the getups 0x76..0x79, from 0x79, from the tether's 0x80 (other than to its Hang 0x81), 0x81 (other than to 0x82),
//   0x82, 0x94 (other than to 0x95), 0xC0 and 0xC2: the air follow (8);
//   from the getups 0x76, 0x77, 0x78 and 0x95, as they end: 0 (on a floor) or 10.
// (Before this they came out as Cliff_Wait ended, into a getup still of the ledge class, and their own action 8 hid them again in the same frame for
// the rest of the match: the fuzzer's obj_stuck article kind 67, 2026-11-20.)
static bool olimar_ledge_status(s32 s)
{
    return s == 0x73 || s == 0x74 || s == 0x75 || s == 0x80 || s == 0x81 || s == 0x92 || s == 0x93 || s == 0x94 || s == 0xC0 || s == 0xC2;
}

void brawl_olimar_status_change(World *w, Entity *e, s32 old, s32 next)
{
    if (olimar_ledge_status(next)) return;
    s32 to = -1;
    switch (old) {
    case 0x75: if (next < 0x76 || next > 0x79) to = 8; break;
    case 0x76: case 0x77: case 0x78: case 0x95: to = 0; break;
    case 0x79: case 0x82: case 0xC0: case 0xC2: to = 8; break;
    case 0x80: if (next != 0x81) to = 8; break;
    case 0x81: if (next != 0x82) to = 8; break;
    case 0x94: if (next != 0x95) to = 8; break;
    default: break;
    }
    if (to >= 0) brawl_pikmin_unhide(w, e, to);
}

// The air tether's part of the Pikmin (ref: ftPikmin::notifyEventLink 2107 / 2108 / 2109 and Fighter::notifyEventChangeStatus, m113:b9..): Reach sends the Pikmin
// on the Chain out as hitboxes (47), the Hang's start calls them to 48 (event 2109), Cliff_Wait hides them at his place (51, invisible, until he leaves it) and the
// Chain is gone. Called by the ledge code (brawl_cliff.c) as the statuses begin.
void brawl_olimar_tether(World *w, Entity *e, s32 status)
{
    if (status == BST_LASSO_REACH) {
        for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) brawl_pikmin_command(w, brawl_pikmin_active(w, e, i), 47);
    } else if (status == BST_LASSO_HANG) {
        for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
            Entity *p = brawl_pikmin_active(w, e, i);
            if (brawl_art(p)->status == 46 || brawl_art(p)->status == 47) brawl_pikmin_command(w, p, 48);
        }
    } else if (status == BST_CLIFF_WAIT) {
        Entity *c = brawl_owner_article(w, e, 2);
        if (c) brawl_art_remove(w, c);
        for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
            Entity *p = brawl_pikmin_active(w, e, i);
            p->posture.pos = p->posture.pos_prev = v3(e->posture.pos.x, e->posture.pos.y, 0.0F);
            brawl_pikmin_command(w, p, 51);
        }
    }
}

// The glow on his antenna (ef_pikmin 14, PtcPikminAntenna, a follow effect on node 30 the module code requests at the start of his Entry and of every Rebirth and
// keeps until the next KO ends it: the probe's reqFollow at tick 89 and 464 of sp_olimar_chain_left_hit; claim brawl.pikmin.antenna)
void brawl_olimar_antenna(World *w, Entity *e)
{
    brawl_gfx_follow(w, e, 0x1A000Eu, 30, v3(0.0F, 0.0F, 0.0F), 1.0F);
}

// The tether cut off (hit, KO): the Chain goes and the Pikmin on it fall back to follow him (air follow, 8)
void brawl_olimar_tether_cut(World *w, Entity *e)
{
    Entity *c = brawl_owner_article(w, e, 2);
    if (c) brawl_art_remove(w, c);
    bool any = false;
    for (s32 i = 0; brawl_pikmin_active(w, e, i); i++) {
        brawl_pikmin_command(w, brawl_pikmin_active(w, e, i), 8);
        any = true;
    }
    if (any) brawl_pikmin_send_out(w, e);
}

const BrawlUniq kBrawlUniqOlimar = { .kind = 0x19, .init = ol_init, .exit = ol_exit, .fixpos = ol_fixpos, .update = ol_update, .act_end = ol_act_end,
                                    .catch_status = ol_catch_status, .init_common = ol_init_common, .fixpos_common = ol_fixpos_common, .exit_common = ol_exit_common };
