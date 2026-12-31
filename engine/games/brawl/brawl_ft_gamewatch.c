// brawl_ft_gamewatch.c — Mr. Game & Watch's specials (brawl_uniq.h): Chef (0x112 SpecialN: all its script and the food article, brawl_art_gnw.c), Judge (0x113 SpecialS),
// Fire (0x114 SpecialHi start, 0x117 the parachute fall, 0x118 its close), Oil Panic (0x115 the entry, 0x119 the bucket, 0x11A a catch, 0x11B the spill, 0x11C the end) and
// the Final Smash's statuses (not ported). The code is ft_gamewatch.rel's (module 107 in our dumps; ftGamewatchStatusUniqProcess*, ftGameWatchStatusUniqProcessFinal*; read
// with tools/brawl_lift.py, docs/porting/brawl.md step 4; checked against the Dolphin probe: tests/brawl/sp_gnw_*). The constants are IC-Basic 4000+ / 24000+
// (kGnwParams, brawl_article.c; claim brawl.gnw.params). Claims brawl.gnw.*.
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum {
    GW_N = 0x112, GW_S = 0x113, GW_HI = 0x114, GW_LW = 0x115, GW_FINAL = 0x116, GW_HI_FALL = 0x117, GW_HI_CLOSE = 0x118, GW_LW_BUCKET = 0x119, GW_LW_CATCH = 0x11A,
    GW_LW_SHOOT = 0x11B, GW_LW_END = 0x11C,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// ref: ftGamewatchStatusUniqProcessSpecialS::initStatus (0x810855CC): the number of the Judge. The candidates are the nine numbers but the last two shown (LA-Basic 67, 68:
// 0 until the first), each with its weight (the common data's table at +0xB0, nine ones: claim brawl.gnw.judge-weights), a draw over their sum picks the number; the
// action's subaction is 464 + n (ground) / 473 + n (air). The air start halves the horizontal speed (the sum / IC 4001, in the stop energy).
static void gw_judge_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 last = x->la_int[67], last2 = x->la_int[68];
    s32 nums[9], cum[9], n = 0, total = 0;
    for (s32 k = 0; k < 9; k++) {
        if (k == last || k == last2) continue;
        nums[n] = k;
        total += 1;   // (every weight is 1)
        cum[n++] = total;
    }
    s32 t = (s32)rng_gameplay(w, entity_index(w, e), "gnw_judge", (u32)total);
    s32 pick = nums[n - 1];
    for (s32 k = 0; k < n; k++)
        if (t < cum[k]) {
            pick = nums[k];
            break;
        }
    x->la_int[67] = pick;
    x->la_int[68] = last;
    x->ra_int[0] = pick + 464;
    x->ra_int[1] = pick + 473;
}

// The main energies' summed speed (Kinetic.getSumSpeed(&{1}): the motion, gravity, control and stop energies that are on)
static void sum_main(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// The air start of Judge and Oil Panic: the stop energy takes the summed speed over a divisor (x) and the summed y; the kinetic type of the scripts that follows
// reads it back (gw_kinetic)
static void gw_store_stop(World *w, Entity *e, s32 ic)
{
    BrawlExt *x = brawl_ext(e);
    f32 sum[2];
    sum_main(x, sum);
    x->gw_stop[0] = sum[0] / icf(w, e, ic);
    x->gw_stop[1] = sum[1];
    x->gw_stop_on = 1;
}

static bool gw_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    x->gw_stop_on = 0;
    switch (status) {
    case GW_S:   // ref: SpecialS::initStatus (0x810855CC)
        x->la_bit[63 / 32] &= ~(1u << (63 % 32));
        gw_judge_init(w, e);
        if (e->situation == SM_AIR) gw_store_stop(w, e, 4001);
        break;
    case GW_LW_BUCKET:   // ref: SpecialLw::initStatus (0x81085E2C): in the air (but not back from a catch) the same with IC 4010
        if (e->situation == SM_AIR && x->prev_status != GW_LW_CATCH) gw_store_stop(w, e, 4010);
        break;
    case GW_HI_FALL: {   // ref: SpecialHiFall::initStatus (0x81085CA4): the air control, the parachute's slow fall: the terminal speed and its cap IC 3024 x IC 4009
        brawl_change_kinetic(w, e, 0);
        BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY];
        f32 v = icf(w, e, 3024) * icf(w, e, 4009);
        gr->stable[1] = v;
        gr->limit[1] = v;
        break;
    }
    case GW_LW_SHOOT: {   // ref: SpecialLwShoot::initStatus (0x81086210): the spill's power, the oil taken in, at least IC 4014
        f32 p = x->la_float[20];
        x->ra_float[6] = p < icf(w, e, 4014) ? icf(w, e, 4014) : p;
        // the full bucket's pulse (common script 26) is gone with the spill: the game's frames of sp_gnw_oil_shoot pulse every 6 ticks through his Wait and stop
        // on the spill's first tick, and no request brings it back (where the game removes it was not found; claim brawl.gnw.oil-full-flash)
        brawl_gfx_common_remove(w, e, 26);
        break;
    }
    default: break;
    }
    return true;
}

// ref: ftGameWatchKineticTransactor::changeKinetic (m107:100fc = 0x81083BE8, types 100..114; 100, 101, 102 read here): a flight along the stop energy (mode 9) with the
// gravity from the summed y: 100 the fighter's own gravity, 101 slowed (IC 4004 accelerating to IC 4005) and 102 (Oil Panic) the Oil block's (IC 4012, 4013); the
// stop energy brakes by IC 4002 (101, 100) / IC 4011 (102). The x speed is the one the air start stored (gw_store_stop), else the summed one. Claim brawl.gnw.kinetic.
static bool gw_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    if (type < 100 || type > 102) return false;
    BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY], *st = &x->en[BRAWL_KE_STOP];
    f32 sx = x->gw_stop_on ? x->gw_stop[0] : sum[0];
    x->gw_stop_on = 0;
    // (102 reads the summed speed itself after the helper has switched the energies off: its gravity starts from rest, the Oil Panic's bucket brake; 100 and 101 use the
    // helper's sum)
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, type == 102 ? 0.0F : sum[1]);
    if (type == 101) {
        gr->accel[1] = -icf(w, e, 4004);
        gr->limit[1] = icf(w, e, 4005);
    } else if (type == 102) {
        gr->accel[1] = -icf(w, e, 4012);
        gr->limit[1] = icf(w, e, 4013);
    }
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 9, sx, 0.0F);
    st->brake[0] = type == 102 ? icf(w, e, 4011) : icf(w, e, 4002);
    st->brake[1] = 0.0F;
    // (102 only: no damage and ground movement energies; the wind and jostle follow in the caller)
    if (type == 102) x->en_on &= ~(1u << BRAWL_KE_DAMAGE | 1u << BRAWL_KE_GROUND_MOVEMENT);
    return true;
}

// ref: ftGamewatchStatusUniqProcessSpecialS::execStatus (0x81085808): the damage the number asks of him (RA-Float 4, set by the hammer's script) is taken once;
// SpecialLw::execStatus (0x81085F90): the bucket's absorber goes up when the script says so (RA-Bit 18; it stays up through the catches: RA-Bit 19)
static bool gw_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == GW_S && x->ra_float[4] != 0.0F) {
        e->fighter.percent += x->ra_float[4];
        x->ra_float[4] = 0.0F;
    }
    // ref: ftGamewatchStatusUniqProcessSpecialHiStart::execStatus (0x81085980): once (RA-Bit 17), the stick's x past IC 4006 tilts the jump by
    // (|x| - IC 4006) x IC 4007 degrees away from the stick's side (Posture rot x, and the motion energy's angle, which turns the rise) and turns him
    // to the stick (Posture.setStickLR(0), updateRotYLr): facing left with the stick up and right he goes up and to the right. Claim brawl.gnw.fire-tilt
    if (status == GW_HI && !(x->ra_bit[0] >> 17 & 1)) {
        f32 sx = x->pad.stick[0];
        if (sm_absf(sx) >= icf(w, e, 4006)) {
            f32 deg = (sm_absf(sx) - icf(w, e, 4006)) * (sx > 0.0F ? -1.0F : 1.0F) * icf(w, e, 4007);
            x->rot_x = deg;
            e->posture.facing = sx < 0.0F ? -1 : 1;
            x->en[BRAWL_KE_MOTION].stable[0] = 0.017453292F * deg;
            x->ra_bit[0] |= 1u << 17;
        }
    }
    if (status == GW_LW_BUCKET && (x->ra_bit[0] >> 18 & 1)) {
        x->ra_bit[0] |= 1u << 19;
        x->ra_bit[0] &= ~(1u << 18);
        // Absorber.setStatus(0, 1) is immediate: the projectiles of this tick meet the sphere (placed on the pose the last update left)
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, e, m);
        brawl_reflector_place(w, e, m, nb);
    }
    return false;
}

// ref: SpecialLwShoot::execFixPosCounter (0x810862A0): every attack part of the spill has the power the oil gave (an int)
static bool gw_fixpos_pre(World *w, Entity *e, s32 status)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (status != GW_LW_SHOOT) return false;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = (f32)(s32)x->ra_float[6];
    return false;
}

static bool gw_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (status == GW_HI) {   // ref: SpecialHiStart::exitStatus (0x81085B34)
        if (next == 0x19) x->la_float[0] = icf(w, e, 4008);   // Landing_Fall_Special: the landing lag IC 4008 (40)
        if (next != GW_HI_FALL) brawl_art_remove_index(w, e, 2);
        x->rot_x = 0.0F;   // (Posture.setRot(0, 0, 0): the tilt ends with the rise)
    } else if (status == GW_HI_FALL) {   // ref: SpecialHiFall::exitStatus (0x81085D68)
        if (next != GW_HI_CLOSE) brawl_art_remove_index(w, e, 2);
    }
    return false;
}

// ref: m107:b4f8 (0x8107EFE4, ftGameWatch's Fighter::notifyEventCollisionAttackFighter): in Judge 7 (motion 0x1D6), the first time his attack meets a fighter
// (LA-Bit 63, cleared by SpecialS's initStatus) an apple falls: itManager::createItem(kind 64 food, variation 0) at his node 29 + (0, 5, 0), his lr. The probe's
// sp_gnw_judge_apple: on the tick of the hit, at (-62.87, 11.14) for him at -53.75. Claim brawl.gnw.judge-apple. (Its collision log's kind 10 is the target's
// category; a hit on a shield is not recorded, and the status's attack hook here runs on hits only.)
static void gw_attack(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status != GW_S || x->motion != 0x1D6 || (x->la_bit[63 / 32] >> (63 % 32) & 1)) return;
    x->la_bit[63 / 32] |= 1u << (63 % 32);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    Vec3 p = nb > 29 ? mat43_apply(&m[29], v3(0.0F, 5.0F, 0.0F)) : e->posture.pos;
    brawl_food_make(w, e, p, 0, (s8)e->posture.facing);
}

// The absorber took a projectile of `damage` (as dealt): one more of the three, its damage x IC 4015 into the oil, and the catch
void brawl_gnw_absorbed(World *w, Entity *vic, f32 damage, Vec3 at)
{
    BrawlExt *x = brawl_ext(vic);
    // ref: m107:b198 (0x8107EC84, the absorber's callback; claim brawl.gnw.absorb-fx): the first three catches (LA-Float 19 < 3) ask for ef_common 122 (PtcCommonAbsorption)
    // at the contact point, turned about z toward his node 29 (offset 0, 2, -1) and scaled by that distance over 10 (the probe: 1.95 for 19.5 units); the third also runs common
    // script 26 (once: LA-Bit 61)
    if (x->la_float[19] < 3.0F) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, vic, m);
        if (nb > 29) {
            Vec3 t = mat43_apply(&m[29], v3(0.0F, 2.0F, -1.0F));
            f32 dx = t.x - at.x, dy = t.y - at.y, dz = t.z - at.z;
            f32 deg = brawl_atan2_fidx(dy, dx) * (360.0F / 256.0F);
            brawl_gfx_world(w, vic, 122u, at, v3(0.0F, 0.0F, deg), sm_sqrtf(dx * dx + dy * dy + dz * dz) / 10.0F);
        }
        if (x->la_float[19] + 1.0F >= 3.0F && !(x->la_bit[61 / 32] >> (61 % 32) & 1)) {
            x->la_bit[61 / 32] |= 1u << (61 % 32);
            brawl_gfx_common_flash_keep(w, vic, 26);   // (kept: it pulses through his statuses while the bucket is full; claim brawl.gnw.oil-full-flash)
        }
    }
    x->la_float[19] += 1.0F;
    x->la_float[20] += damage * icf(w, vic, 4015);
    brawl_change_status(w, vic, GW_LW_CATCH);
    x->gw_hold_pose = 1;   // (the hurt parts of the same tick are placed before the status change in the game: the probe's first Catch tick shows the bucket's last pose)
}

// One Fire an air time: SpecialHiStart's action script raises LA-Bit 62 and its exit script takes it down only into Landing (0x16) or
// Landing_Fall_Special (0x19), so it stays up through the parachute and the Fall after it. While it is up an up special in the air starts
// nothing (the probe sp_gnw_fire_again: B up at 340 in the Fall leaves him falling; B at 360 is the Chef). The code that reads the bit for
// the term isn't found (as Sonic's LA-Bit 61, claim brawl.sonic.spring-once); here it goes down with any situation but the air.
// Claim brawl.gnw.fire-once.
static bool gw_refuse(World *w, Entity *e, s32 action)
{
    (void)w;
    return action == GW_HI && e->situation == SM_AIR && ((brawl_ext(e)->la_bit[62 / 32] >> (62 % 32)) & 1u);
}

static void gw_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) brawl_ext(e)->la_bit[62 / 32] &= ~(1u << (62 % 32));
}

const BrawlUniq kBrawlUniqGnw = { .kind = 0x12, .init = gw_init, .exec = gw_exec, .exit = gw_exit, .fixpos = gw_fixpos_pre, .kinetic = gw_kinetic, .attack = gw_attack,
                                  .refuse = gw_refuse, .situation = gw_situation };
