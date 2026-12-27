// brawl_ft_popo.c — the Ice Climbers (brawl_uniq.h): Popo (ftKind 0x0F) and Nana (0x10, Popo's files; the sub-fighter).
//
// Two bodies, one player (docs/porting/brawl.md "Ice Climbers"): Nana is a PARTNER body in the player's fixed slot
// (sm_player.c: SM_BODY_PARTNER, brawl_players.c brawl_bodies), her state lives in her own BrawlExt like any fighter's, and
// everything that links the two reads the other through player_partner / player_active. Her LA-Bit 62 is up from the start (the
// game's "this is the sub-fighter": the Entry action and ftPopoStatusUniqProcessEntry::initStatus branch on it).
// Both climbers run the same statuses; the sub's differences are role checks (is_nana).
//
// Statuses (ft_popo.rel = module 105; lifter listing: brawl_lift.py DUMP fighter popo): 0x112 SpecialN (Ice Shot), 0x113 SpecialS
// (Squall Hammer), 0x114 SpecialHi (Belay), 0x115 SpecialLw (Blizzard), 0x116 Final, 0x117 SpecialSPartner, 0x11A SpecialHiPartner,
// 0x11E SpecialHiCliffPullPartner, 0x120 FinalPartner.
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "sm_player.h"

enum { K_POPO = 0x0F, K_NANA = 0x10 };
enum { PO_ENTRY = 0x10E, PO_N = 0x112, PO_S = 0x113, PO_HI = 0x114, PO_LW = 0x115, PO_S_PARTNER = 0x117, PO_HI_THROW = 0x119, PO_HI_PARTNER = 0x11A, PO_HI_PARTNER_THROW = 0x11B,
       PO_HI_PULL = 0x11C };
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v) { if (v) x->ra_bit[n / 32] |= 1u << (n % 32); else x->ra_bit[n / 32] &= ~(1u << (n % 32)); }
#define CLOSE_AGE 4
static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// (by kind: the role is given after the spawn, and the Entry is the spawn's own status)
static bool is_nana(const World *w, const Entity *e) { return brawl_char(w, e)->base.kind == K_NANA; }

// ref: ftPopoStatusUniqProcessEntry::initStatus (0x8108CD70): the main climber runs the common Entry; the sub (LA-Bit 62) does not, and the Entry action
// (0x10E) gives her no motion: her entrance is the subaction EntryLNana / EntryRNana (491 / 490: Popo's 451 / 450 + 40), on the side Popo's script picks
static bool po_init_common(World *w, Entity *e, s32 status)
{
    if (status == PO_ENTRY && is_nana(w, e)) brawl_change_motion(w, e, e->posture.facing < 0 ? 491 : 490, 0.0F, 1.0F);
    return false;
}

// ref: ftPopoStatusUniqProcessEntry::exitStatus (0x8108CE7C), the sub's branch: the constraint to Popo's node goes (Link.removeModelConstraint) and she
// stands where the pose put her; the probe: 7.5988846 behind him (his facing), on his floor and depth. Claim brawl.popo.nana-entry.
static void po_exit_common(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (status != PO_ENTRY || !is_nana(w, e)) return;
    const Entity *lead = player_active_c(w, e->fighter.port);
    if (!lead || lead == e) return;
    e->posture.pos = lead->posture.pos;
    e->posture.pos.x -= (f32)lead->posture.facing * 7.5988846F;
}

// Nana's close-in is ftPopo::updatePosture (m105:c3d4, after the frame's kinetics): the game keeps a ring of five of Popo's places (x, y, lr; one per call) and, while her
// own status is one of the list below and the AI manager lets her move (chkNanaForceMove: her control is on), pulls her 5% of the way to the place four calls back:
// x' = 0.95 x + 0.05 T.x unless |x - T.x| < 0.25, y' likewise in every status of the list but the falls (0xE, 0xF, 0x10); her facing is the ring's lr unless her status
// is 0x8, 0x112 or 0x115 or Popo's is 56, 145 or 167. The distance test (the AI system's first parameter, 25) is between the two places on all three axes. Claim brawl.nana.close-in.
bool brawl_follow_idle(const World *w, const Entity *partner);
static bool nana_follows(s32 st)
{
    return (st >= 0 && st <= 0x10) || (st >= 0x16 && st <= 0x1C) || (st >= 0x24 && st <= 0x33) || st == 0x72 || st == 0x96 || (st >= 0x9E && st <= 0xAD) ||
           (st >= 0xAF && st <= 0xB1) || (st >= 0xB3 && st <= 0xBC) || (st >= 0xDF && st <= 0xE4) || st == 0x112 || st == 0x113 || st == PO_LW;
}

static void po_update(World *w, Entity *e)
{
    if (!is_nana(w, e)) return;
    brawl_ext(e)->nana_armed &= 1 | 4 | 8;   // (bit 1: armed, 2: the pull is on this frame, 4: Belay under way, 8: the walk to Popo after it)
    {
        const Entity *l = player_active_c(w, e->fighter.port);
        s32 ls = l && l != e && l->kind == SM_KIND_FIGHTER ? brawl_cext(l)->status : 0;
        bool fam = ls == PO_HI || (ls >= 0x118 && ls <= 0x11F);
        u8 *f = &brawl_ext(e)->nana_armed;
        if (fam && (*f & 4)) *f &= (u8)~8;
        else if (!fam && (*f & 4)) *f = (u8)((*f & ~4) | 8);
        else if (!fam && (*f & 8) && l && sm_absf(l->posture.pos.x - e->posture.pos.x) <= 0.1F && e->situation == SM_GROUND) *f &= (u8)~8;
        if (brawl_cext(e)->status >= PO_HI_PARTNER && brawl_cext(e)->status <= 0x11F) *f |= 4;
    }
    brawl_ext(e)->nana_armed &= (u8)~2;
    if (!brawl_cext(e)->input_enabled) return;
    if (!brawl_cext(e)->nana_armed) {   // (her CPU starts a frame after the control comes on: the probe's first close-in step is the frame after Popo's first pad row)
        brawl_ext(e)->nana_armed = 1;
        return;
    }
    brawl_ext(e)->nana_armed |= 2;   // (the pull itself is po_moved's, after her kinetics)
}

static void po_moved(World *w, Entity *e)
{
    if (!is_nana(w, e) || !(brawl_cext(e)->nana_armed & 2)) return;
    s32 st = brawl_cext(e)->status;
    if (!nana_follows(st)) return;
    const Entity *lead = player_active_c(w, e->fighter.port);
    if (!lead || lead == e || lead->kind != SM_KIND_FIGHTER) return;
    s32 ls = brawl_cext(lead)->status;
    if (ls == 0xBD || ls == 0x10B) return;   // (Rebirth and the entrance: the probe)
    if (brawl_cext(e)->nai_mode != 121) return;   // (aiMgr::chkNanaForceMove: only her copy mode lets the pull move her; the chase (122) and the acts walk her themselves)
    const FollowFrame *ff = player_follow_get(w, e->fighter.port, CLOSE_AGE - 1);
    f32 gx = ff->pos.x - e->posture.pos.x, gy = ff->pos.y - e->posture.pos.y;
    // (the reach is the distance to his place now, on all three axes, within the AI system's parameter: 25 -- the probe's sp_popo_hi 343 / 344 and hi_air 298 are the last pulls of her fall)
    f32 cx = lead->posture.pos.x - e->posture.pos.x, cy = lead->posture.pos.y - e->posture.pos.y, cz = lead->posture.pos.z - e->posture.pos.z;
    if (cx * cx + cy * cy + cz * cz > 625.0F) return;
    f32 nx = sm_absf(gx) >= 0.25F ? e->posture.pos.x + gx * 0.05F : e->posture.pos.x;
    f32 ny = (st >= 0xE && st <= 0x10) ? e->posture.pos.y : e->posture.pos.y + gy * 0.05F;
    e->posture.pos.x = nx;
    e->posture.pos.y = ny;
    if (st != 0x8 && st != 0x112 && st != PO_LW && ls != 56 && ls != 145 && ls != 167) {
        // (her facing is Popo's of the same entry: she never turns round on her own, the stick he turned with finds her already facing that way; the probe: follow_popo_far / sp_popo_n_away)
        s32 lf = (s32)player_follow_get(w, e->fighter.port, CLOSE_AGE)->facing;
        if (lf != 0 && lf != e->posture.facing) e->posture.facing = lf;
    }
}

// --- kinetic types ----------------------------------------------------------------------------------------------------

static Entity *other_body(World *w, Entity *e);

static bool la61(const BrawlExt *x) { return (x->la_bit[1] >> (61 - 32)) & 1; }
static void la61_set(BrawlExt *x, bool on) { if (on) x->la_bit[1] |= 1u << (61 - 32); else x->la_bit[1] &= ~(1u << (61 - 32)); }

// ref: ftPopoKineticTransactor::changeKineticSub (0x80A51AA8, case 9): after the stop energy's reset the Belay's air types clear its brake (energy +0x108 / +0x10c = 0)
// and its stable and limit speeds (-1): the x speed they keep is carried for the whole move (the probe's sp_popo_hi_ledge-style start: 0.1854 for 32 ticks).
// Claim brawl.popo.belay-stop
static void po_stop_free(BrawlExt *x)
{
    BrawlEnergy *en = &x->en[BRAWL_KE_STOP];
    en->brake[0] = en->brake[1] = 0.0F;
    en->stable[0] = en->stable[1] = -1.0F;
    en->limit[0] = en->limit[1] = -1.0F;
}

// ref: ftPopoKineticTransactor::changeKinetic (0x80A50C98): the Ice Climbers' own types are 100 and up, from the main energies' speed `sum`
static bool po_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    (void)prev;
    switch (type) {
    case 100:   // the Ice Shot in the air: the stop energy (mode 6) keeps the x speed; the first one of an air time lifts him (gravity from y IC 4000), the later ones start from rest
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
        {
            f32 y0 = 0.0F;
            if (!la61(x)) {
                la61_set(x, true);
                y0 = icf(w, e, 4000);
            }
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, y0);
        }
        return true;
    case 101: case 102: {   // Squall Hammer on the ground (102 with Nana in the swing): the controller (mode 17) at IC 4010 along the facing (or the speed it had), stick-driven
        // by RA-Float 4 (IC 4012), held between IC 4015 either way and braking by IC 3004; nothing else
        f32 sx = ra_bit(x, 17) ? sum[0] : icf(w, e, 4010) * (f32)e->posture.facing;
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 17, sx, 0.0F);
        BrawlEnergy *ctl = &x->en[BRAWL_KE_CONTROL];
        x->ra_float[4] = icf(w, e, 4012);
        ctl->stable[0] = ctl->limit[0] = icf(w, e, 4015);
        ctl->stable[1] = ctl->limit[1] = -1.0F;
        ctl->brake[0] = icf(w, e, 3004);
        ctl->brake[1] = -1.0F;
        ra_set(x, 17, true);
        return true;
    }
    case 103: case 104: {   // ... in the air: the controller (mode 18) at IC 4011 along the facing, RA-Float 4 = IC 4013, held at IC 4016, braking by IC 3030; gravity falling
        // by IC 4019 (IC 4020 for 104) to at most IC 4021 (4022)
        f32 sx = ra_bit(x, 17) ? sum[0] : icf(w, e, 4011) * (f32)e->posture.facing;
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 18, sx, 0.0F);
        BrawlEnergy *ctl = &x->en[BRAWL_KE_CONTROL];
        x->ra_float[4] = icf(w, e, 4013);
        ctl->stable[0] = ctl->limit[0] = icf(w, e, 4016);
        ctl->stable[1] = ctl->limit[1] = -1.0F;
        ctl->brake[0] = icf(w, e, 3030);
        ctl->brake[1] = -1.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, ra_bit(x, 17) ? sum[1] : icf(w, e, 4018));   // (the first one lifts him: gravity from IC 4018, the probe's 1.2; claim brawl.popo.hammer-lift)
        BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY];
        gr->accel[1] = -icf(w, e, type == 103 ? 4019 : 4020);
        gr->stable[1] = icf(w, e, type == 103 ? 4021 : 4022);
        ra_set(x, 17, true);
        return true;
    }
    case 105:   // the swing's end on the ground: the stop energy keeps the speed (braking by the ground's rule)
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
        ra_set(x, 19, true);
            return true;
    case 106:   // ... in the air: the stop energy with the x speed, gravity from the y speed
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        ra_set(x, 19, true);
        return true;
    case 107: {   // Belay on the ground (ftPopoKineticTransactor::changeKinetic case 7): the stop energy keeps the x speed, once cut by IC 4031
        f32 sx = sum[0];
        if (!ra_bit(x, 17)) {
            if (icf(w, e, 4031) > 0.0F) sx = sum[0] / icf(w, e, 4031);
            ra_set(x, 17, true);
        }
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sx, 0.0F);
        return true;
    }
    case 108: {   // ... in the air (changeKineticSub 0x80A51AA8): the stop energy (mode 6) keeps x, gravity starts from y, both cut once by IC 4031 / 4032; it falls at IC 4033 to IC 4034
        f32 sx = sum[0], sy = sum[1];
        if (!ra_bit(x, 17)) {
            if (icf(w, e, 4031) > 0.0F) sx = sum[0] / icf(w, e, 4031);
            if (icf(w, e, 4032) > 0.0F) sy = sum[1] / icf(w, e, 4032);
            ra_set(x, 17, true);
        }
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sx, 0.0F);
        po_stop_free(x);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sy);
        x->en[BRAWL_KE_GRAVITY].accel[1] = icf(w, e, 4033);
        x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4034);
        return true;
    }
    case 109:   // Belay alone, in the air (case 9): the stop energy keeps x, gravity from IC 4046, falling at IC 4047 to IC 4048
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
        po_stop_free(x);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4046));
        x->en[BRAWL_KE_GRAVITY].accel[1] = icf(w, e, 4047);
        x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4048);
        return true;
    case 110: {   // Nana thrown (case 10): the controller (mode 0) along the facing and gravity at IC 4052 / IC 4053 degrees, falling at IC 4054 to IC 4055
        f32 s, c;
        brawl_sincos_rad(0.017453292F * icf(w, e, 4053), &s, &c);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, (f32)e->posture.facing * (icf(w, e, 4052) * c), 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4052) * s);
        x->en[BRAWL_KE_GRAVITY].accel[1] = icf(w, e, 4054);
        x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4055);
        return true;
    }
    case 111: {   // Popo pulled to Nana (changeKineticSub 0x80A51C80): towards her place less (IC 4041 along her facing, IC 4042 up), at dist / IC 4036 + IC 4035: x on the controller, y on gravity
        const Entity *n = other_body(w, e);
        if (!n) return false;
        f32 dx = n->posture.pos.x - e->posture.pos.x, dy = n->posture.pos.y - e->posture.pos.y;
        f32 vx = 0.0F, vy = 1.0F, dist = sm_sqrtf(dx * dx + dy * dy);
        if (sm_absf(dx) >= 1e-5F || sm_absf(dy) >= 1e-5F) {
            f32 ox = dx + icf(w, e, 4041) * (f32)n->posture.facing, oy = dy + icf(w, e, 4042);
            f32 f2 = sm_sqrtf(ox * ox + oy * oy);
            vx = ox / f2, vy = oy / f2;
        } else {
            dist = 0.0F;
        }
        f32 sp = dist / icf(w, e, 4036) + icf(w, e, 4035);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, vx * sp, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy * sp);
        x->en[BRAWL_KE_GRAVITY].accel[1] = icf(w, e, 4037);
        x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4038);
        return true;
    }
    default:
        return false;
    }
}

// The controller energy's update before the common one (ftPopoKineticTransactor::updateEnergySubSpecialSCommon 0x80A522C0): the stick pushes at RA-Float 4 per unit once
// it is past IC 4014, not before
static void po_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    // ref: ftPopoKineticTransactor::updateEnergySubSpecialSCommon (0x80A52670): the swing's script raises RA-Bit 18 at its frame 48; in the air the gravity energy is then
    // reset to the fighter's own (falling at its terminal speed, IC 3024) from the summed y speed, and RA-Bit 21 says the lift is spent (the probe's sp_popo_s_edge: the
    // Squall Hammer off the stage falls at -2.8 until the tick after the bit, then at -1.2; claim brawl.popo.hammer-gravity)
    if (id == BRAWL_KE_GRAVITY && !post && x->kinetic >= 103 && x->kinetic <= 106 && ra_bit(x, 18)) {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, x->en[BRAWL_KE_GRAVITY].speed[1]);
        BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY];
        if (gr->speed[1] < 0.0F && gr->speed[1] < -gr->stable[1]) gr->speed[1] = -gr->stable[1];   // (a fall faster than the terminal speed is cut to it)
        ra_set(x, 18, false);
        ra_set(x, 21, true);
        return;
    }
    if (id != BRAWL_KE_CONTROL || post) return;
    if (x->kinetic >= 101 && x->kinetic <= 104) x->ctrl_mul = sm_absf(x->pad.stick[0]) >= icf(w, e, 4014) ? x->ra_float[4] : 0.0F;
}

// --- Squall Hammer ----------------------------------------------------------------------------------------------------

// The other body of the player: Nana for Popo, Popo for Nana (NULL when out of play)
static Entity *other_body(World *w, Entity *e)
{
    if (is_nana(w, e)) {
        Entity *l = player_active(w, e->fighter.port);
        return l && l != e && l->kind == SM_KIND_FIGHTER ? l : NULL;
    }
    return player_partner(w, e->fighter.port);
}

// ref: ftPopo::notifyEventLink (m105:b138) events 1109 .. 1112, which Popo sends down his link (Link.sendEventNodes(6, ...)); each acts on the sub-fighter only
// (LA-Bit 62). 1109 changes her status (the second word), 1110 changes her motion (the keep-frame flag in the third), 1111 her situation / hammer motion,
// 1112 ends the hammer.
static void link_status(World *w, Entity *from, s32 status)
{
    Entity *n = other_body(w, from);
    if (n && is_nana(w, n)) brawl_change_status(w, n, status);
}

static void link_motion(World *w, Entity *from, s32 motion, bool keep)
{
    Entity *n = other_body(w, from);
    if (n && is_nana(w, n)) brawl_change_motion(w, n, motion, keep ? brawl_cext(n)->frame : 0.0F, 1.0F);
}

// Fall_Special / Wait from where a body is: attachGround, else the air (Situation.setKind(2))
static void to_rest(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) brawl_change_status(w, e, 0);
    else brawl_change_status(w, e, 0x10);
}

// ref: ftPopoStatusUniqProcessSpecialS::initStatus (0x8108A278): Popo (not the sub) looks for his partner: within IC 4007 she is in the swing (RA-Bit 16): her
// status becomes SpecialSPartner (1109 with 0x117) and her motion the one of his situation (1110 with 470 / 471)
static void s_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    ra_set(x, 16, false);
    if (is_nana(w, e)) return;
    Entity *n = player_partner(w, e->fighter.port);
    if (!n || n->kind != SM_KIND_FIGHTER) return;
    f32 dx = n->posture.pos.x - e->posture.pos.x, dy = n->posture.pos.y - e->posture.pos.y;
    if (sm_sqrtf(dx * dx + dy * dy) >= icf(w, e, 4007)) return;
    ra_set(x, 16, true);
    link_status(w, e, PO_S_PARTNER);
    link_motion(w, e, e->situation == SM_GROUND ? 470 : 471, false);
}

// ref: ...SpecialS::exitStatus (0x8108A75C): leaving into anything but Wait / Fall_Special ends her part (1112)
static void s_exit(World *w, Entity *e, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 16)) return;
    if (next != 0 && next != 0x10) {
        Entity *n = other_body(w, e);
        if (n && is_nana(w, n) && brawl_cext(n)->status == PO_S_PARTNER) to_rest(w, n);
    }
}

// ref: ...SpecialSPartner::initStatus (0x8108A8DC): she faces against Popo
static void sp_init(World *w, Entity *e)
{
    Entity *l = other_body(w, e);
    BrawlExt *x = brawl_ext(e);
    if (l) {
        // (Posture.setLr without updateRotYLr: her model stays turned the way it was, with Popo's, the whole swing; claim brawl.posture.rot-ylr)
        x->rot_lr_on = 1;
        x->rot_lr = (s8)e->posture.facing;
        e->posture.facing = -l->posture.facing;
    }
    x->sit_special = 2;   // (the trace's situation while the model is constrained to his node)
    x->la_int[1] = 1;
}

// ref: m105:13cc4 (SpecialSPartner's release, from its exit and its motion's end): Link.removeModelConstraint, and she stands where her own model's node 2 is
// (Model.getNodeGlobalPosition(2)) at the depth of the floor -- the probe: 3.09 behind Popo at the end of the swing
static void release(World *w, Entity *e)
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    s16 nd = brawl_node(brawl_char(w, e), 2);
    if (nd >= 0 && (u32)nd < nb) {
        // (her node stands |offset| behind Popo: her facing at this point is against the swing's, ours flips the sign)
        const Entity *l = other_body(w, e);
        f32 off = sm_absf(m[nd].m[3][0] - e->posture.pos.x);
        e->posture.pos.x = (l ? l->posture.pos.x : e->posture.pos.x) - (l ? (f32)l->posture.facing : 1.0F) * off;
        e->posture.pos.y = m[nd].m[3][1];
        e->posture.pos.z = 0.0F;
    }
}

// ref: ...SpecialSPartner::exitStatus (0x8108AD6C)
static void sp_exit(World *w, Entity *e, s32 next)
{
    (void)next;
    release(w, e);
    brawl_ext(e)->sit_special = 0;
}

// ref: ...SpecialSPartner::execFixPos (0x8108AA1C): the motion's end puts her on the ground (Wait) or in the air (Fall_Special); ftPopo's processUpdate keeps her at his
// node (m105:a190)
// Nana's blows in the swing (the probe, sp_popo_s: her parts are up on the very frames Popo's are, on the other side: two spheres 2.88 / 3.84 at 4.8 / 8.0 along
// his swing and 6.0 up, 2 damage at 30 with growth 130 (his three: 3 / 3 / 5 at 4 / 7 / 10, 7 up, growth 80); the last blow 4 damage to his 3, the rest alike). Her
// own scripts for the motion are empty and the game's source of them wasn't found: made here from his live parts (divergence brawl.popo.nana-hammer)
static void sp_hits(World *w, Entity *n, const Entity *pop)
{
    (void)w;
    const Hitbox *p0 = &pop->hit.hb[0];
    Hits *h = &n->hit;
    if (p0->state == SM_HB_OFF) {
        for (u32 k = 0; k < 3; k++) h->hb[k].state = SM_HB_OFF;
        return;
    }
    u32 count = p0->damage == 2.0F ? 2u : 1u;
    f32 sgn = p0->offset.z < 0.0F ? 1.0F : -1.0F;   // (her model stays turned as his: the part sits on the other side of the same local axis)
    for (u32 k = 0; k < count; k++) {
        bool was = h->hb[k].state != SM_HB_OFF;
        if (!was) hitbox_activate(h, k, p0->group);
        Hitbox *b = &h->hb[k];
        u8 st = b->state;
        HitRecord keep[SM_HIT_RECORDS];
        memcpy(keep, b->rec, sizeof keep);
        Vec3 pos = b->pos, prev = b->pos_prev;
        *b = *p0;
        b->state = st;
        memcpy(b->rec, keep, sizeof keep);
        b->pos = pos, b->pos_prev = prev;
        b->bone = p0->bone;
        if (count == 2) {
            b->kbg = 130.0F;
            b->radius = k ? 3.84F : 2.88F;
            b->offset = v3(0.0F, 6.0F, sgn * (k ? 8.0F : 4.8F));
        } else {
            b->damage = p0->damage + 1.0F;
            b->offset.z = -p0->offset.z;
        }
    }
    if (count == 1) {
        for (u32 k = 1; k < 3; k++) h->hb[k].state = SM_HB_OFF;
    }
}

static void sp_fixpos(World *w, Entity *e)
{
    Entity *l = other_body(w, e);
    if (l && e->sm.frame > 0) e->posture.pos = l->posture.pos;
    if (l && brawl_cext(l)->kinetic >= 105) brawl_ext(e)->en_on = (brawl_ext(e)->en_on & ~0xFu) | (brawl_cext(l)->en_on & 0xFu);   // (her four main energies are as his: the probe's flags change with his kinetic type)
    if (l && brawl_cext(l)->kinetic >= 105)
        for (int k = 0; k < 4; k++)
            if (!((brawl_cext(e)->en_on >> k) & 1)) brawl_ext(e)->en[k].speed[0] = brawl_ext(e)->en[k].speed[1] = 0.0F;
    if (l) sp_hits(w, e, l);
    if (brawl_cext(e)->motion_ended) {
        brawl_ext(e)->sit_special = 0;
        if (l && l->situation == SM_GROUND && brawl_cext(l)->status != 0xBD) {
            brawl_set_situation(w, e, SM_GROUND);
            brawl_change_status(w, e, 0);
        } else {
            brawl_set_situation(w, e, SM_AIR);
            brawl_change_status(w, e, 0x10);
        }
    }
}

// ref: ftPopoStatusUniqProcessSpecialLw::initStatus (0x8108C958): Nana starting Blizzard while Popo is in his, within IC 4006, turns against him (RA-Bit 16); and its onChangeLr
// (0x8108CBA0) keeps her so
static void lw_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    ra_set(x, 16, false);
    if (!is_nana(w, e)) return;
    Entity *l = other_body(w, e);
    if (!l || e->situation != SM_GROUND || l->situation != SM_GROUND || brawl_cext(l)->status != PO_LW) return;
    f32 dx = l->posture.pos.x - e->posture.pos.x, dy = l->posture.pos.y - e->posture.pos.y;
    if (sm_sqrtf(dx * dx + dy * dy) >= icf(w, e, 4006)) return;
    ra_set(x, 16, true);
    // (her model is drawn turned the old way on the tick she starts: the probe's pose at that tick; po_fixpos lets it follow; claim brawl.nana.lw-turn)
    x->rot_lr_on = 1;
    x->rot_lr = (s8)e->posture.facing;
    e->posture.facing = -l->posture.facing;
}

// --- Belay (SpecialHi) ---------------------------------------------------------------------------------------------------

// ref: m105:c29c (0x81083448): the statuses of the other climber Belay and the Squall Hammer take along: the ground and air actions a body can be taken out of, her own
// Ice Shot (0x114 = 276), Squall Hammer's partner (279) and the Final's (288)
static bool takes_along(s32 st)
{
    static const u8 kYes[] = { 0, 1, 3, 4, 5, 6, 7, 8, 10, 11, 12, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 30, 31, 32, 33 };
    for (u32 i = 0; i < sizeof kYes; i++)
        if (st == kYes[i]) return true;
    return (st >= 36 && st <= 51) || (st >= 101 && st <= 109) || st == 113 || st == 114 || (st >= 124 && st <= 126) || (st >= 142 && st <= 145) || st == 149 || st == 201 ||
           st == 203 || st == 221 || st == 246 || st == 276 || st == 279 || st == 288;
}

// ref: ftPopoStatusUniqProcessSpecialHi::execFixPos (0x8108B028), Popo only: the motion's frame 4 (RA-Bit 18) looks for his partner within IC 4027 -- she is then taken
// along (RA-Bit 16: the action goes on to HiThrow; her status becomes HiPartner, her motion HiStartNana / AirHiStartNana by his situation); frame 15 (RA-Bit 19) throws
// her: HiPartnerThrow (on a ledge, the cliff pull). Claims brawl.popo.belay.*
static void hi_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (is_nana(w, e)) return;
    Entity *n = other_body(w, e);
    if (ra_bit(x, 18)) {
        ra_set(x, 18, false);
        if (n && n->kind == SM_KIND_FIGHTER && takes_along(brawl_cext(n)->status)) {
            f32 dx = n->posture.pos.x - e->posture.pos.x, dy = n->posture.pos.y - e->posture.pos.y;
            if (sm_sqrtf(dx * dx + dy * dy) < icf(w, e, 4027)) {
                ra_set(x, 16, true);
                link_status(w, e, PO_HI_PARTNER);
                link_motion(w, e, e->situation == SM_GROUND ? 478 : 479, false);
            }
        }
    }
    if (ra_bit(x, 19)) {
        ra_set(x, 19, false);
        if (n && n->kind == SM_KIND_FIGHTER && brawl_cext(n)->status == PO_HI_PARTNER) link_status(w, e, PO_HI_PARTNER_THROW);
    }
}

static bool po_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case PO_HI: ra_set(brawl_ext(e), 16, false); return true;
    case PO_HI_PARTNER_THROW: brawl_change_kinetic(w, e, 110); return true;
    case PO_HI_PULL: brawl_change_kinetic(w, e, 111); return true;
    case PO_S: s_init(w, e); return true;
    case PO_S_PARTNER: sp_init(w, e); return true;
    case PO_LW: lw_init(w, e); return true;
    default: return true;
    }
}

// ref: ftPopoStatusUniqProcessSpecialHiPartner::exitStatus (0x8108B87C): her model is held to Popo's hand (node 45) by the link (the action's 0F 00: link 6, node 3, node 45):
// her top node stands where her node 3 would meet the hand (Model.getTopNodeGlobalPosFromNode) -- her model's place every frame of the start, and her position (at the
// floor's depth, Ground.getZ()) when the constraint is removed on leaving. Claim brawl.popo.belay.constraint.
bool brawl_popo_held_place(const World *w, const Entity *e, Vec3 *out)
{
    if (brawl_char(w, e)->base.kind != K_NANA) return false;
    const Entity *l = player_active_c(w, e->fighter.port);
    if (!l || l == e || l->kind != SM_KIND_FIGHTER) return false;
    Mat43 ml[SM_MAX_BONES], mn[SM_MAX_BONES];
    Entity tmp = *e;
    brawl_ext(&tmp)->held_skip = 1;
    u32 nl = brawl_skel_pose(w, l, ml), nn = brawl_skel_pose(w, &tmp, mn);
    s16 pn = brawl_node(brawl_char(w, l), 45), cn = brawl_node(brawl_char(w, e), 3);
    if (pn < 0 || (u32)pn >= nl || cn < 0 || (u32)cn >= nn) return false;
    Vec3 hand = mat43_apply(&ml[pn], v3(0.0F, 0.0F, 0.0F));
    Vec3 mine = mat43_apply(&mn[cn], v3(0.0F, 0.0F, 0.0F));
    *out = v3(hand.x - (mine.x - e->posture.pos.x), hand.y - (mine.y - e->posture.pos.y), hand.z - (mine.z - e->posture.pos.z));
    return true;
}

static void hip_exit(World *w, Entity *e)
{
    Entity *l = other_body(w, e);
    Vec3 t;
    if (!l || !brawl_popo_held_place(w, e, &t)) return;
    e->posture.pos = v3(t.x, t.y, 0.0F);   // (on the floor's depth, Ground.getZ())
    e->posture.facing = l->posture.facing;
}

// The generic follow's stand-in is Nana's CPU: it leaves her alone while Belay carries the climbers (the probe's sp_popo_hi: her stick stays 0 from the throw until Popo's
// fall begins; claim brawl.nana.cpu-belay)
bool brawl_follow_idle(const World *w, const Entity *b)
{
    if (b->kind != SM_KIND_FIGHTER || brawl_char(w, b)->base.kind != K_NANA) return false;
    s32 own = brawl_cext(b)->status;
    if (own >= PO_HI_PARTNER && own <= 0x11F) return true;
    const Entity *l = player_active_c(w, b->fighter.port);
    s32 ls = l && l != b && l->kind == SM_KIND_FIGHTER ? brawl_cext(l)->status : 0;
    return (brawl_cext(b)->nana_armed & 4) && (ls == PO_HI || (ls >= 0x118 && ls <= 0x11F));
}

// ... and after it Nana's own AI walks or drifts her to Popo (brawl_ai_nana.c: the chase mode)
bool brawl_follow_input(const World *w, const Entity *b, const Entity *lead, InputRaw *out)
{
    (void)lead;
    if (b->kind != SM_KIND_FIGHTER || brawl_char(w, b)->base.kind != K_NANA) return false;
    memset(out, 0, sizeof *out);
    return brawl_follow_idle(w, b);
}

static bool po_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status == PO_HI_PARTNER && next != PO_HI_PARTNER) hip_exit(w, e);
    // Popo knocked out of Belay before he throws her (a hit between the take-along frame 4 and the throw frame 15) lets go of Nana: she falls from his hand.
    // Without it she hung in HiPartner, which only his throw ends, for good (fuzz, frozen / frozen_air nana 282). The game's handling of the break is not
    // recorded: Tier 3, claim brawl.popo.belay.break
    if (status == PO_HI && next != PO_HI_THROW && !is_nana(w, e)) {
        Entity *n = other_body(w, e);
        if (n && n->kind == SM_KIND_FIGHTER && brawl_cext(n)->status == PO_HI_PARTNER) brawl_change_status(w, n, BST_FALL);
    }
    // ref: ftPopo::notifyEventChangeStatus (m105:a240): Nana leaving her throw for Fall_Special tells Popo (link event 1117), who sets the rope's status 3
    if (status == PO_HI_PARTNER_THROW && next == 0x10) {
        Entity *l = other_body(w, e);
        Entity *rope = l ? brawl_owner_article(w, l, 3) : NULL;
        if (rope) brawl_art_change_status(w, rope, 3);
    }
    if (status == PO_S) s_exit(w, e, next);
    else if (status == PO_S_PARTNER) sp_exit(w, e, next);
    return true;
}

static bool po_fixpos(World *w, Entity *e, s32 status)
{
    if (status == PO_S_PARTNER) sp_fixpos(w, e);
    if (status == PO_HI) hi_fixpos(w, e);
    if (status == PO_LW && brawl_cext(e)->rot_lr_on && e->sm.frame > 0) brawl_ext(e)->rot_lr_on = 0;
    return true;
}

// ref: ftPopoTransactor::notifyEventChangeSituation (0x80A50610): off the air, LA-Bit 61 (the air Ice Shot's lift is used) goes
static void po_situation(World *w, Entity *e, Situation s)
{
    if (s != SM_AIR) la61_set(brawl_ext(e), false);
    // a landing or a take-off in the swing tells her (event 1111: her motion to the ground's or the air's, from the frame she is at)
    BrawlExt *x = brawl_ext(e);
    if (x->status == PO_S && ra_bit(x, 16) && !is_nana(w, e)) link_motion(w, e, s == SM_AIR ? 471 : 470, true);
}

const BrawlUniq kBrawlUniqPopo = { .kind = K_POPO, .init_common = po_init_common, .exit_common = po_exit_common, .update = po_update, .moved = po_moved, .kinetic = po_kinetic, .situation = po_situation, .energy = po_energy, .init = po_init, .exit = po_exit, .fixpos = po_fixpos };
const BrawlUniq kBrawlUniqNana = { .kind = K_NANA, .init_common = po_init_common, .exit_common = po_exit_common, .update = po_update, .moved = po_moved, .kinetic = po_kinetic, .situation = po_situation, .energy = po_energy, .init = po_init, .exit = po_exit, .fixpos = po_fixpos };
