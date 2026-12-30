// brawl_ft_zss.c — Zero Suit Samus's specials (brawl_uniq.h). Most of them run on their PSA scripts alone (the game gives the Paralyzer,
// Plasma Whip and Plasma Wire statuses no uniq process: their articles and hitboxes are in the moveset, brawl_article.c); what is
// code is Flip Jump's (ftSZerosuitStatusUniqProcessSpecialLw / SpecialLwKick / SpecialLwStep / SpecialLwFlip in ft_samus.rel, module 94
// in our dumps, which holds Samus's and her classes). Read with tools/brawl_lift.py, checked against the Dolphin probe
// (tests/brawl/sp_zss_*). Claims brawl.zss.*.
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "brawl_tread.h"
#include "sm_hit.h"

// Her statuses (the data header's actions 0x112 up: the probe's status ids)
enum {
    ZSS_LW_START = 0x115,   // ground down B (SpecialLwStart)
    ZSS_LW_AIR = 0x11A,     // the air one (SpecialAirLwStart)
    ZSS_LW_KICK = 0x11B,    // SpecialAirLwKick
    ZSS_LW_STEP = 0x11C,    // SpecialAirLwStep: the footstool on a fighter's head
    ZSS_LW_FLIP = 0x11D,    // SpecialAirLwFlip: the bounce off it
    ZSS_LW_LAND = 0x11E,    // SpecialLwLanding
    ZSS_LW_KLAND = 0x11F,   // SpecialLwKickLanding
};

static bool ra(const BrawlExt *x, int n) { return (x->ra_bit[0] >> n) & 1u; }

// Posture.reverseLr then updateRotYLr (soPostureModuleSimple @8072fa7c, soPostureModuleImpl @8072e628): she turns round and the model
// with her
static void reverse_lr(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    e->posture.facing = -e->posture.facing;
    x->rot_lr_on = 0;
    brawl_special_lr_changed(w, e, x->status);
}

// ref: ftSZerosuitStatusUniqProcessSpecialLw::exitStatus (0x8108EDA8), SpecialLwKick's (0x8108F684, the same), SpecialLwStep's
// (0x8108F07C, the unlink first and the range of statuses 283..287), SpecialLwFlip's (0x8108F3B0, always): leaving the move for
// anything but its own statuses (0x11A..0x11F; Start 0x115 again keeps it) with RA-Bit 23 set (the script sets it at the kick's
// start) turns her round: the flip lands facing the way it came from. Claim brawl.zss.flip-turn.
static bool zss_exit(World *w, Entity *e, s32 status, s32 next)
{
    const BrawlExt *x = brawl_ext(e);
    switch (status) {
    case ZSS_LW_START: case ZSS_LW_AIR: case ZSS_LW_KICK: case ZSS_LW_LAND: case ZSS_LW_KLAND:
        if (next != ZSS_LW_START && (next < ZSS_LW_AIR || next > ZSS_LW_KLAND) && ra(x, 23)) reverse_lr(w, e);
        break;
    case ZSS_LW_STEP:
        if (next != ZSS_LW_START && (next < ZSS_LW_STEP || next > ZSS_LW_KLAND) && ra(x, 23)) reverse_lr(w, e);
        break;
    case ZSS_LW_FLIP:
        if (ra(x, 23)) reverse_lr(w, e);
        break;
    default:
        break;
    }
    return false;
}

// ref: ftSZerosuitStatusUniqProcessSpecialLwKick::execStatus (0x8108F4C4): the stick held past IC 4006 (0.5) toward the way she faces
// sets RA-Bit 28; the kick's script sets RA-Bit 27 at its frame 4, and the frame after it (27 clears) a set RA-Bit 28 turns her round
// (the kick goes the other way). Claim brawl.zss.kick-turn.
static bool zss_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == ZSS_LW_KICK) {
        f32 sx = x->pad.stick[0];
        if (sm_absf(sx) >= brawl_ic_basic_f(w, e, 4006) && (sx < 0.0F ? -1 : 1) == (e->posture.facing < 0 ? -1 : 1)) x->ra_bit[0] |= 1u << 28;
        if (ra(x, 27)) {
            x->ra_bit[0] &= ~(1u << 27);
            if (ra(x, 28)) reverse_lr(w, e);
        }
    }
    return true;
}

// --- the footstool: Flip Jump's step on a fighter (claims brawl.zss.footstool, brawl.zss.tread-area) -----------------------------------
// In SpecialLwStart (0x115, the air one 0x11A) from the frame RA-Bit 20 is set, with RA-Bit 26 (the jump button pressed, set by the
// action's script) and not RA-Bit 25, her Area 9 (a rectangle as every area's, gfAreaRectangle::setShape: its center IC 4007, 4008 = (0, -2)
// from her position, its size IC 4009, 4010 = 14 x 10) meeting another fighter's area 2 (the one any footstool meets: brawl_tread.c) makes her go to SpecialAirLwStep (0x11C), which links her to him
// (Link.link, event 6: he takes Tread_Damage, 0x6E on the ground, 0x70 in the air); after 3 frames SpecialAirLwFlip (0x11D) puts her on his
// head and bounces her up (gravity energy IC 4005, control energy IC 4004 x the stick).
static bool zss_tread_target(World *w, Entity *e, s32 *out)
{
    f32 cx = e->posture.pos.x + (f32)e->posture.facing * brawl_ic_basic_f(w, e, 4007), cy = e->posture.pos.y + brawl_ic_basic_f(w, e, 4008);
    f32 hw = 0.5F * brawl_ic_basic_f(w, e, 4009), hh = 0.5F * brawl_ic_basic_f(w, e, 4010);
    f32 a[4] = { cx - hw, cy - hh, cx + hw, cy + hh };
    s32 t = brawl_tread_find(w, e, a);
    if (t < 0) return false;
    *out = t;
    return true;
}

// ref: ftSZerosuitStatusUniqProcessSpecialLw::execFixPos (0x8108EC5C)
static bool zss_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if ((status == ZSS_LW_START || status == ZSS_LW_AIR || status == ZSS_LW_LAND || status == ZSS_LW_KLAND) && ra(x, 26) && !ra(x, 25) && ra(x, 20)) {
        s32 t;
        if (zss_tread_target(w, e, &t)) {
            x->ra_int[3] = t;   // RA-Basic 3: the task it steps on
            x->pending_status = ZSS_LW_STEP;
        }
    }
    return false;
}

// ref: ftSZerosuitStatusUniqProcessSpecialLwStep::initStatus (0x8108EED0) (the link and its event 6: he is trodden on),
// SpecialLwFlip::initStatus (0x8108F274) (the bounce)
static bool zss_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == ZSS_LW_STEP) {
        s32 t = x->ra_int[3];
        Entity *v = t >= 0 && t < w->nentities ? &w->entities[t] : NULL;
        if (v && v->kind == SM_KIND_FIGHTER) {
            x->tread_target = (s8)(t + 1);   // (the target for the flip's placement)
            brawl_tread_link_event(w, v);
        }
    } else if (status == ZSS_LW_FLIP) {
        // on his head, as high as the step's link puts her (the probe: 9.14 over his feet, 0.44..1.14 in front of him), the control energy by
        // the stick and the gravity energy's speed up (IC 4005)
        Entity *v = x->tread_target > 0 && x->tread_target <= w->nentities ? &w->entities[x->tread_target - 1] : NULL;
        if (v) {
            e->posture.pos.x = v->posture.pos.x + 0.8F * -(f32)e->posture.facing;
            e->posture.pos.y = v->posture.pos.y + 9.14F;
        }
        brawl_change_kinetic(w, e, 1);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, brawl_ic_basic_f(w, e, 4004) * x->pad.stick[0], 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, brawl_ic_basic_f(w, e, 4005));
        x->tread_target = 0;
    }
    return true;
}

// --- the grab: the Plasma Whip's tip (claims brawl.zss.tether, brawl.zss.tether-pull) ----------------------------------------------
// Her Catch, CatchDash and CatchTurn carry the catch node ThrowN (bone 66) out with the whip, as Samus's grab carries it with the
// Grapple Beam (brawl_article.c brawl_art_tether_tip; divergence brawl.tether.hook-model): where catch sphere 0 is, in front of her and
// over her feet, by the frames it has been out (the probe's spheres at frames 15..28 of tests/brawl/tether_zss_far_{stand,dash,turn}),
// and, once it caught, the node's path back to her (the victim's place each frame of Catch_Pull, tether_zss_hit_*): the tip's row of the
// catch frame, then a short recoil and a retraction of about 3.5 a frame down to 12.3, and the node at rest (ThrowN's 2.72) when Catch_Wait
// begins. Catch_Pull lasts as many frames as the path has values. The observed catch frames are 15..22 and 24; the others take
// the nearest path.
typedef struct ZRow { f32 fwd, y, z; } ZRow;   // (z: the box is out of the plane, which its test reads)
static const ZRow kStand[14] = { { 8.990F, 10.689F, 0.777F }, { 15.100F, 10.831F, 3.183F }, { 19.231F, 11.712F, 3.960F }, { 21.329F, 12.850F, 4.392F }, { 24.165F, 12.439F, 3.308F }, { 26.692F, 10.047F, 1.564F }, { 28.525F, 7.901F, 0.883F }, { 30.682F, 6.220F, 1.035F }, { 31.671F, 6.447F, 1.168F }, { 31.351F, 8.061F, 1.556F }, { 30.997F, 8.826F, 1.676F }, { 31.494F, 9.857F, 1.761F }, { 32.337F, 9.622F, 1.481F }, { 32.807F, 8.927F, 1.433F } };
static const ZRow kDash[14] = { { 9.630F, 11.422F, 3.878F }, { 16.145F, 11.815F, 5.551F }, { 22.006F, 12.144F, 4.993F }, { 25.226F, 11.968F, 3.762F }, { 28.047F, 10.090F, 1.384F }, { 29.890F, 8.392F, 0.391F }, { 31.877F, 6.435F, 0.046F }, { 32.632F, 6.665F, 0.716F }, { 32.127F, 8.230F, 1.214F }, { 31.623F, 9.103F, 1.390F }, { 31.946F, 10.160F, 1.747F }, { 32.635F, 10.019F, 1.481F }, { 32.934F, 9.110F, 1.506F }, { 32.862F, 8.926F, 1.225F } };
static const ZRow kTurn[14] = { { 8.944F, 10.752F, -0.734F }, { 14.974F, 10.866F, -3.254F }, { 19.193F, 11.688F, -4.113F }, { 21.201F, 12.882F, -4.593F }, { 24.118F, 12.435F, -3.240F }, { 26.657F, 10.096F, -1.629F }, { 28.479F, 8.068F, -0.998F }, { 30.614F, 5.980F, -1.197F }, { 31.585F, 6.318F, -1.525F }, { 31.289F, 7.682F, -1.565F }, { 30.955F, 9.023F, -1.580F }, { 31.449F, 9.730F, -1.773F }, { 32.250F, 9.541F, -1.965F }, { 32.752F, 9.077F, -1.572F } };

// The node's distance in front of her at Catch_Pull's frame n (1..T) for a catch at age `a` (frames since the box appeared): n = 1 is the
// row of the age itself; the rest are the probe's (ages 0..7 and 9) or the retraction every late catch ends in
static const struct { u8 t; f32 p[7]; } kPull[14] = {
    { 2, { 8.990F, 10.60F } },
    { 3, { 15.100F, 18.74F, 15.13F } },
    { 4, { 19.231F, 19.98F, 16.15F, 12.20F } },
    { 4, { 21.329F, 21.46F, 17.53F, 13.63F } },
    { 5, { 24.165F, 23.05F, 19.16F, 15.42F, 11.83F } },
    { 6, { 26.692F, 26.47F, 22.72F, 19.15F, 15.63F, 12.14F } },
    { 7, { 28.525F, 29.68F, 26.12F, 22.60F, 19.12F, 15.66F, 12.22F } },
    { 7, { 30.682F, 29.64F, 26.12F, 22.64F, 19.17F, 15.74F, 12.30F } },
    { 7, { 31.671F, 29.66F, 26.17F, 22.70F, 19.25F, 15.80F, 12.38F } },
    { 7, { 31.351F, 29.67F, 26.21F, 22.79F, 19.34F, 15.90F, 12.47F } },
    { 7, { 30.997F, 29.67F, 26.21F, 22.79F, 19.34F, 15.90F, 12.47F } },
    { 7, { 31.494F, 29.67F, 26.21F, 22.79F, 19.34F, 15.90F, 12.47F } },
    { 7, { 32.337F, 29.67F, 26.21F, 22.79F, 19.34F, 15.90F, 12.47F } },
    { 7, { 32.807F, 29.67F, 26.21F, 22.79F, 19.34F, 15.90F, 12.47F } },
};

// Catch_Pull's length for the catch just made, and the frame her whip's pull animation (motion 10, 16 frames a frame to about 100) starts at
// (the probe: 83.3, 57.0, 50.7, 42.3, 33.1, 15.8 for ages 0..5, 0 from age 6 on)
// (a dash grab's pull, Catch_Dash_Pull 0x37, is one frame shorter: the probe's age-0 dash catch, tether_zss_dash_b; other ages
// assumed, divergence brawl.zss.dash-pull)
s32 brawl_zss_pull_frames(const Entity *g)
{
    s32 n = kPull[brawl_cext(g)->catch_age < 13 ? brawl_cext(g)->catch_age : 13].t;
    return brawl_cext(g)->status == 0x37 && n > 1 ? n - 1 : n;
}
f32 brawl_zss_whip_pull_frame(const Entity *g)
{
    static const f32 kB[14] = { 83.3F, 57.015F, 50.71F, 42.341F, 33.095F, 15.751F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F };
    f32 b = kB[brawl_cext(g)->catch_age < 13 ? brawl_cext(g)->catch_age : 13];
    return brawl_cext(g)->status == 0x37 && brawl_cext(g)->catch_age == 0 ? 91.96F : b;   // (the probe's dash catch at age 0: 91.96)
}

// Where her catch node is, as brawl_art_tether_tip asks: the catch statuses (Catch 0x34, CatchDash 0x36, CatchTurn 0x38) by the age of the
// box (-1: none, the pose's node stands), Catch_Pull (0x35, Dash's 0x37) the place the victim's next move goes to.
bool brawl_zss_tip(const World *w, const Entity *g, s32 age, Vec3 *tip)
{
    const BrawlExt *x = brawl_cext(g);
    f32 lr = (f32)g->posture.facing;
    s32 st = x->status;
    if (st == 0x34 || st == 0x36 || st == 0x38) {
        // (Place, asking for the node, runs before the frame's Grab: the box's age is the one a catch on this frame would take; the
        // victim's first pulled frame goes to the row of that age)
        if (age < 0 && x->catch_box[0].on > 0 && x->catch_box[0].on < 255) age = (s32)x->catch_box[0].on - 1;
        if (age < 0) return false;
        const ZRow *r = (st == 0x34 ? kStand : st == 0x36 ? kDash : kTurn) + (age < 13 ? age : 13);
        *tip = v3(g->posture.pos.x + lr * r->fwd, g->posture.pos.y + r->y, r->z);
        return true;
    }
    if (st == 0x35 || st == 0x37) {
        s32 a = x->catch_age < 13 ? x->catch_age : 13;
        s32 n = (s32)g->sm.frame + 1;   // (Place runs before the frame's Grab: the frame it stands in is the one before the victim's move)
        if (n < 2 || n > brawl_zss_pull_frames(g)) return false;
        (void)w;
        // (low: the victim's Capture_Pulled picks its low pose (129) from the second frame on, whatever the age; the probe's pattern for
        // ages 0..9, whose tips over 10.3 high give the first frames the high one)
        *tip = v3(g->posture.pos.x + lr * kPull[a].p[n - 1], g->posture.pos.y + 8.0F, g->posture.pos.z);
        return true;
    }
    return false;
}

// Slash Dive (AttackAirLw, motion 102): the script sets the momentum and suspends the control energy (brawl.ke.suspend); the gravity
// energy's last update is its motion frame 6's (the probe: -0.0304 held to the dive at frame 13, which sets -4.3 and keeps it, neither
// braked nor accelerated, to the landing). Claim brawl.zss.dair-stall
static void zss_exec_common(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (status == BST_ATTACK_AIR && x->motion == 102 && e->sm.frame >= 7.0F) x->ke_susp |= (u8)(1u << BRAWL_KE_GRAVITY);
}

// Her Paralyzer (article 0, wnSZerosuitParalyzer, kind 98) is in her hand from the start; its motions follow hers (Set Anchored Article SubAction).
// The sim never reads it (the suite leaves item kind 98 out); it is the model in her hand. Claim brawl.zss.gun.
static void zss_update(World *w, Entity *e)
{
    Entity *g = brawl_owner_article(w, e, 0);
    s32 st = brawl_cext(e)->status;
    if (st == BST_DEAD || st == BST_STANDBY) {   // (a KO takes the gun out of her hand; the rebirth makes it again)
        if (g) brawl_art_remove(w, g);
    } else if (!g) {
        brawl_art_make(w, e, 0, NULL);
    }
}

// Flip Jump once a flight: the start action (0x115, ground and air alike) raises LA-Bit 61, and ftSZerosuit's notifyEventChangeSituation (m94:17e30,
// 0x8108CC7C) takes it down on any situation but the air. While it is up a down special in the air starts nothing (the probe's
// sp_zss_flip_air_again: the second and third presses in the Fall after an air flip leave her falling, a neutral special there comes out). The
// code that reads the bit for the term isn't found; the bit and the probe agree. Claim brawl.zss.flip-once.
static bool la61(const BrawlExt *x) { return (x->la_bit[1] >> (61 - 32)) & 1u; }

static bool zss_refuse(World *w, Entity *e, s32 action)
{
    (void)w;
    return action == ZSS_LW_START && e->situation == SM_AIR && la61(brawl_ext(e));
}

static void zss_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) brawl_ext(e)->la_bit[1] &= ~(1u << (61 - 32));
}

const BrawlUniq kBrawlUniqZss = { .kind = 0x18, .init = zss_init, .exec = zss_exec, .exit = zss_exit, .fixpos = zss_fixpos, .exec_common = zss_exec_common,
                                  .update = zss_update, .refuse = zss_refuse, .situation = zss_situation };
