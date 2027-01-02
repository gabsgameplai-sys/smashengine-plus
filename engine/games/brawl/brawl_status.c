// brawl_status.c — Brawl's status table, the movement statuses' uniq processes, and the kinetic
// energies.
//
// There is no Brawl decomp; each rule below was read from the function named in its `// ref:`
// (RSBE01 rev 2, BrawlFuncMap.map names, disassembled on the running game) and checked against
// the Dolphin probe traces. Constants are IC-Basic values (brawl_psa.c): 3000+k the fighter's
// attribute floats, 23000+k its ints, 3117+ / 23030+ Fighter.pac's common parameters.
#include "brawl_status.h"
#include "brawl_fxevent.h"

#include "brawl_article.h"
#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_pshield.h"
#include "brawl_skel.h"
#include "brawl_uniq.h"
#include "brawl_wall.h"
#include "sm_be.h"

#include <stdio.h>
#include <string.h>

// --- helpers -----------------------------------------------------------------------------------------

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static f32 lr(const Entity *e) { return (f32)e->posture.facing; }

static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_on(BrawlExt *x, int n) { x->ra_bit[n / 32] |= 1u << (n % 32); }
static void ra_off(BrawlExt *x, int n) { x->ra_bit[n / 32] &= ~(1u << (n % 32)); }

static bool en_on(const BrawlExt *x, int id) { return (x->en_on >> id) & 1; }

// ref: soKineticModuleImpl::getSumSpeed (the enabled energies)
static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if (en_on(x, i)) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// The same without the ground movement energy: the fighter's own speed over its floor, which the walk's
// speed ratio and the run / turn brakes read (the probe's Fox starts walking on Smashville's moving
// platform at the rate his own motion gives; tests/brawl/stage_village).
// (getSumSpeed(&{1}) adds the energies of attribute 1: not the floor's carry, nor the jostle's push: the probe's Jigglypuff runs into a standing
// Fox, whose push of +0.35 on it leaves the run brake's pause condition |speed| > IC 3129 x IC 3008 true; claim brawl.ke.sum-speed)
static void sum_speed_own(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if (en_on(x, i) && i != BRAWL_KE_GROUND_MOVEMENT && i != BRAWL_KE_JOSTLE) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// ref: soKineticUtility::brakeSpeed — past ±stable, the acceleration becomes a brake of `brake`
// that stops at ±stable (stable < 0 or brake <= 0: unchanged).
static f32 brake_accel(f32 v, f32 a, f32 stable, f32 brake)
{
    if (!(stable >= 0.0F) || !(brake > 0.0F)) return a;
    f32 n = v + a;
    if (n > stable) {
        if (stable == 0.0F) a = -brake;
        else if (a > -brake) a = -brake;
        if (v + a < stable) a = stable - v;
    } else if (n < -stable) {
        if (stable == 0.0F) a = brake;
        else if (a < brake) a = brake;
        if (v + a > -stable) a = -stable - v;
    }
    return a;
}

// ref: soKineticUtility::limitSpeed
static f32 limit_speed(f32 v, f32 lim)
{
    if (v == 0.0F || !(lim >= 0.0F) || lim >= sm_absf(v)) return v;
    return v > 0.0F ? lim : -lim;
}

// ref: soKineticEnergyNormal::updateEnergy (its floor friction: energy_normal_update_floor; its slope projection: brawl_kinetics_update)
static void energy_normal_update(BrawlEnergy *en)
{
    if (en->accel[0] == 0.0F && en->accel[1] == 0.0F && en->speed[0] == 0.0F && en->speed[1] == 0.0F) return;
    for (int i = 0; i < 2; i++) {
        f32 a = brake_accel(en->speed[i], en->accel[i], en->stable[i], en->brake[i]);
        en->speed[i] += a;
        en->speed[i] = limit_speed(en->speed[i], en->limit[i]);
    }
}

f32 brawl_floor_friction(const World *w, const Entity *e)
{
    if (e->situation != SM_GROUND || e->coll.floor_line < 0) return 1.0F;
    const MatchAssets *as = world_assets(w);
    DataAddr at = as ? as->game_words[SM_GAME_BRAWL][BRAWL_WORD_MATFX] : 0;
    if (!at) return 1.0F;
    const u8 *p = data_ptr(world_data(w, SM_GAME_BRAWL), at);
    u32 cnt = be_u32(p);
    for (u32 i = 0; i < cnt; i++) {
        const u8 *m = p + 4 + 24 * i;
        if (be_u32(m) != e->coll.floor_material) continue;
        f32 f = be_f32(m + 20);
        return f > 0.0F ? f : 1.0F;
    }
    return 1.0F;
}

// soKineticEnergyNormal::updateEnergy with the floor's friction (its +0x31 considerGroundFriction, which Fighter::notifyEventChangeStatus
// sets from the status data's bit 17 clear): on the ground a friction over 1 scales the brake, one under 1 the brake and the
// acceleration, for this update only (Ground.getDownFriction: the touched floor material's SCLA friction, 1.5 for material 2, 0.1 /
// 0.2 / 0.1 for 12 / 14 / 16). The probe's Fox brakes 0.09 a frame on Green Hill's material-2 slope where 0.06 on its material-0
// lines (stage_greenhill_slope_run tick 309). Claim brawl.ke.floor-friction.
static void energy_normal_update_floor(World *w, Entity *e, BrawlEnergy *en)
{
    f32 f = brawl_floor_friction(w, e);
    if (f == 1.0F) {
        energy_normal_update(en);
        return;
    }
    f32 a[2] = { en->accel[0], en->accel[1] }, b[2] = { en->brake[0], en->brake[1] };
    for (int i = 0; i < 2; i++) {
        en->brake[i] *= f;
        if (f < 1.0F) en->accel[i] *= f;
    }
    energy_normal_update(en);
    for (int i = 0; i < 2; i++) en->accel[i] = a[i], en->brake[i] = b[i];
}

// The same step for the articles' energies (brawl_art_pk.c)
void brawl_energy_normal_update(BrawlEnergy *en) { energy_normal_update(en); }

static void energy_clear(BrawlEnergy *en, s32 mode, f32 sx, f32 sy)
{
    memset(en, 0, sizeof *en);
    en->speed[0] = sx;
    en->speed[1] = sy;
    en->limit[0] = en->limit[1] = -1.0F;
    en->mode = mode;
}

// --- energies ---------------------------------------------------------------------------------------

// ref: ftKineticEnergyController::resetEnergy
static void reset_control(World *w, Entity *e, s32 mode, f32 sx)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_CONTROL];
    energy_clear(en, mode, sx, 0.0F);
    x->ctrl_lr = lr(e);
    x->ctrl_mul = x->ctrl_add = x->ctrl_mul_y = 0.0F;
    switch (mode) {
    case 0: case 1: case 2: case 3:   // airborne drift
        en->speed[0] = limit_speed(sx, icf(w, e, 3029));
        en->stable[0] = mode == 2 ? icf(w, e, 3222) * icf(w, e, 3029) : icf(w, e, 3029);
        en->stable[1] = -1.0F;
        en->brake[0] = icf(w, e, 3030);
        en->limit[0] = icf(w, e, 3032);
        en->limit[1] = 0.0F;
        x->ctrl_mul = icf(w, e, 3027);
        x->ctrl_add = icf(w, e, 3028);
        break;
    case 4: {   // a multi-jump's drift (ref: resetEnergy 0x80866840 case 4): the air drift, its speed within the top
                // speed times the multi-jump block's +0x0C, its acceleration times +0x08 (claim brawl.jump.multi)
        const BrawlChar *c = brawl_char(w, e);
        if (c->mj_f[2] == 0.0F && c->mj_f[3] == 0.0F && c->mj_hop[0] == 0.0F) break;   // (no block: IC 43018 is 0)
        en->speed[0] = limit_speed(sx, icf(w, e, 3029) * c->mj_f[3]);
        en->stable[0] = icf(w, e, 3029);
        en->stable[1] = -1.0F;
        en->brake[0] = icf(w, e, 3030);
        en->limit[0] = icf(w, e, 3032);
        en->limit[1] = 0.0F;
        x->ctrl_mul = c->mj_f[2] * icf(w, e, 3027);
        x->ctrl_add = icf(w, e, 3028);
        break;
    }
    case 5: case 8:   // dash, turn-run: the dash's initial speed, forward
        en->speed[0] = sx * lr(e) >= 0.0F ? lr(e) * icf(w, e, 3005) : sx + lr(e) * icf(w, e, 3005);
        en->stable[0] = icf(w, e, 3008);
        en->stable[1] = -1.0F;
        en->limit[0] = icf(w, e, 3010);
        en->limit[1] = 0.0F;
        en->brake[0] = icf(w, e, 3004) * icf(w, e, 3128);
        x->ctrl_mul = icf(w, e, 3006);
        x->ctrl_add = icf(w, e, 3007);
        break;
    case 6: case 7:   // the dash with an item in hand, forward / back (ref: resetEnergy 0x80866840 case 6, 7: IC 3070 / 3071 along
                      // or against the facing, the speed it has added if it already goes that way; no stick acceleration)
        // (resetEnergy clears the speed first, so the speed it reads is 0: the dash always starts at +-IC 3070 / 3071)
        en->speed[0] = mode == 7 ? -lr(e) * icf(w, e, 3071) : lr(e) * icf(w, e, 3070);
        en->stable[0] = icf(w, e, 3008);
        en->stable[1] = -1.0F;
        en->limit[0] = icf(w, e, 3010);
        en->limit[1] = 0.0F;
        en->brake[0] = icf(w, e, 3004) * icf(w, e, 3128);
        break;
    case 11:   // drift on both axes (ref: resetEnergy 0x80866840 case 11: Marth's Dolphin Slash fall)
        en->speed[0] = en->speed[1] = 0.0F;
        en->stable[0] = en->stable[1] = icf(w, e, 3029);
        en->brake[0] = en->brake[1] = icf(w, e, 3030);
        en->limit[0] = en->limit[1] = icf(w, e, 3032);
        x->ctrl_mul = x->ctrl_mul_y = icf(w, e, 3027);
        x->ctrl_add = icf(w, e, 3028);
        break;
    case 10:   // turn
        en->stable[0] = icf(w, e, 3003);
        en->stable[1] = -1.0F;
        en->limit[0] = icf(w, e, 3010);
        en->limit[1] = 0.0F;
        en->brake[0] = icf(w, e, 3004) * icf(w, e, 3128);
        x->ctrl_mul = icf(w, e, 3001);
        x->ctrl_add = icf(w, e, 3002);
        break;
    case 13:   // the walk with a heavy item (ref: resetEnergy 0x80866840 case 13; kinetic type 53, Item_Lift_Walk): the stable speed IC 3061,
               // the stick's IC 3059 / 3060, the brake and limit the walk's; scaled by Posture's scale (1 here: no customized size). Claim brawl.item.heavy-walk
        en->stable[0] = icf(w, e, 3061);
        en->stable[1] = -1.0F;
        en->brake[0] = icf(w, e, 3004) * icf(w, e, 3128);
        en->limit[0] = icf(w, e, 3010);
        en->limit[1] = 0.0F;
        x->ctrl_mul = icf(w, e, 3059);
        x->ctrl_add = icf(w, e, 3060);
        break;
    case 17: case 18:   // (17: the speed projected on the floor, flat here; the rest as the base reset: no stable,
                        // brake or limit; ftKineticEnergyController::resetEnergy 0x80866840)
        break;
    default:
        if (sim_warn_once(w, BRAWL_WARN_STATUS | 0x800000u | (u32)mode))
            fprintf(stderr, "brawl: control energy mode %d not implemented\n", mode);
        break;
    }
}

// ref: ftKineticEnergyController::updateEnergy — acceleration from the stick; the stable speed
// scales with the stick for the duration of the update.
static void update_control(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_CONTROL];
    f32 sx = x->pad.stick[0];
    if (x->la_int[56] > 0) sx = 0.0F;
    f32 add = sx != 0.0F ? x->ctrl_add : 0.0F;
    f32 ax = sx * x->ctrl_mul + (sx > 0.0F ? add : -add);
    f32 stable0 = en->stable[0], stable1 = en->stable[1];
    bool scale = true;
    switch (en->mode) {
    case 5:
        if (!(sx * lr(e) > 0.0F)) {
            ax = 0.0F;
            en->stable[0] = en->stable[1] = 0.0F;
        }
        break;
    case 8:
        if (ax * x->ctrl_lr >= 0.0F) {
            ax = 0.0F;
            en->stable[0] = en->stable[1] = 0.0F;
            scale = false;
        }
        break;
    case 10: ax *= icf(w, e, 3040); break;
    case 13:   // (ref: updateEnergy 0x80867420 case 13) the heavy walk: RA-Bit 16 stops it (no stick); only a stick along the facing
               // accelerates, both the acceleration and the stable speed times RA-Float 4 (the walk's motion rate, Item_Lift_Walk's exec)
        if (ra_bit(x, 16)) {
            ax = 0.0F;
            sx = 0.0F;
        } else if (sx * lr(e) > 0.0F) {
            ax *= x->ra_float[4];
            en->stable[0] *= x->ra_float[4];
        } else {
            ax = 0.0F;
        }
        break;
    case 2: case 14: ax = 0.0F; break;
    case 3: if (x->ra_int[2] != 0) ax = 0.0F; break;   // (the wall jump's: no drift while RA-Basic 2, its IC 23072 frames, counts down)
    case 11: case 12: {   // (0x80867420) the stick's y drives y too: its stable speed scaled by |y|, x's add
        f32 sy = x->pad.stick[1];
        f32 addy = sy != 0.0F ? x->ctrl_add : 0.0F;
        en->accel[1] = sy * x->ctrl_mul_y + (sy > 0.0F ? addy : -addy);
        en->stable[1] *= sm_absf(sy);
        break;
    }
    default: break;
    }
    en->accel[0] = ax;
    if (scale) en->stable[0] *= sm_absf(sx);
    energy_normal_update(en);
    en->stable[0] = stable0;
    en->stable[1] = stable1;
}

// ref: ftKineticEnergyGravity::resetEnergy (mode 0)
static void reset_gravity(World *w, Entity *e, f32 sy)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_GRAVITY];
    energy_clear(en, 0, 0.0F, sy);
    x->grav_mul = 1.0F;   // ftOwner::getGravity: no items or effects
    en->accel[1] = -icf(w, e, 3023);
    en->stable[1] = icf(w, e, 3024);   // terminal speed
    en->brake[1] = icf(w, e, 3025);
    en->limit[1] = icf(w, e, 3026);
    x->grav_limit_mode = 0;
}

void brawl_gravity_params(World *w, Entity *e)
{
    BrawlEnergy *en = &brawl_ext(e)->en[BRAWL_KE_GRAVITY];
    f32 sx = en->speed[0], sy = en->speed[1];
    reset_gravity(w, e, sy);
    en->speed[0] = sx;
}

// ref: ftKineticEnergyGravity::updateEnergy — fast fall (RA-Bit 2) sets the fast-fall speed;
// else gravity, braking back to the terminal speed past it.
static void update_gravity(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_GRAVITY];
    f32 *v = &en->speed[1];
    if (ra_bit(x, 2)) {
        *v = x->grav_mul * -icf(w, e, 3031);
        return;
    }
    f32 a = en->accel[1] * x->grav_mul;
    // ref: ftKineticEnergyGravity::updateEnergy (0x80867EF8), RA-Bit 0 (a stall: Sonic's down air): gravity only works against the speed it has, so a rise
    // slows to the first step past zero and stays there (claim brawl.ke.gravity-stall)
    if (ra_bit(x, 0)) {
        if (*v * a < 0.0F) *v += a;
        return;
    }
    if ((*v + a) * a > 0.0F) a = brake_accel(*v, a, en->stable[1] * x->grav_mul, en->brake[1]);
    *v += a;
    if (x->grav_limit_mode != -1 && en->limit[1] > 0.0F) {
        if (x->grav_limit_mode == 2 || (x->grav_limit_mode == 0 && *v < 0.0F) || (x->grav_limit_mode == 1 && *v > 0.0F))
            *v = limit_speed(*v, en->limit[1]);
    }
}

// ref: ftKineticEnergyMotion::resetEnergy — mode 0: the animation's root motion; 2: the given
// speed braking to rest by IC 3004; 4: none (airborne).
static void reset_motion(World *w, Entity *e, s32 mode, f32 sx, f32 sy)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_MOTION];
    // ref: ftKineticEnergyMotion::resetEnergy (0x8086841C) modes 0..2: the speed taken with a y part goes along the touched floor
    // (soKineticUtility::projectionGroundSpeed 0x807944A4: the part along the floor's tangent, its length signed by its x, y 0). A
    // landing on a slope slides on at the fall's speed along it: the probe's Fox lands on Green Hill's 24 degree slope at (-0.485,
    // -1.831) and slides at -1.196 (stage_greenhill_slope_land tick 288). Away from the ground the y is dropped as before (the
    // game keeps it; no traced case). Only mode 2 (the landing's 15, Guard_On's 80): the root-motion mode 0 keeps the y it is given,
    // as the probes print it on a landing tick (sp_marth_counter_air 258, sp_dedede_inhale_jump 461). Claim brawl.ke.land-slope.
    if (mode == 2 && sy != 0.0F && e->situation == SM_GROUND && e->coll.floor_line >= 0) {
        f32 nx = e->coll.floor_normal.x, ny = e->coll.floor_normal.y, nl = sm_sqrtf(nx * nx + ny * ny);
        if (nl > 0.0F) {
            f32 tx = -ny / nl, ty = nx / nl;   // (the normal turned a quarter: Vec2f::rot(pi/2))
            f32 d = sx * tx + sy * ty, px = d * tx, py = d * ty;
            f32 l2 = px * px + py * py, len = l2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(l2);
            sx = px <= 0.0F ? -len : len;
        }
        sy = 0.0F;
    } else if (mode == 2) {
        sy = 0.0F;
    }
    energy_clear(en, mode, sx, sy);
    x->mo_lr = (s8)e->posture.facing;
    x->mo_xmul = 0.0F;   // (1.0)
    x->mo_ymul = 0.0F;
    if (mode == 2) {
        en->stable[0] = en->stable[1] = 0.0F;
        en->brake[0] = icf(w, e, 3004);
    }
    if (mode == 5) en->stable[0] = 0.0F, en->stable[1] = 1.0F;   // mode 5's angle and x scale (update_motion)
    // mode 7 (the steered root motion: Mario's and Luigi's Super Jump Punch): its angle starts at 0, its x scale is
    // RA-Float 9 when RA-Basic 1 is the motion in force (ref: ftKineticEnergyMotion::resetEnergy 0x8086841C case 7)
    if (mode == 7) {
        en->stable[0] = 0.0F;
        en->stable[1] = x->ra_int[1] == x->motion ? x->ra_float[9] : 1.0F;
    }
}

// The facing a motion energy turns TransN's x by: modes 0, 1, 5 and 7 read Posture's lr now; every other mode the lr
// the energy was reset with ([this+0x38]; ref: ftKineticEnergyMotion::updateEnergy 0x80868628, the switch before
// 0x808687a4; claim brawl.ke.motion-lr). A roll (type 15, mode 2) turns round mid-roll and keeps its direction.
static f32 motion_lr(const Entity *e, const BrawlExt *x)
{
    return (f32)(x->mo_lr ? x->mo_lr : e->posture.facing);
}

// ref: ftKineticEnergyMotion::updateEnergy (getTransMoveSpeed: TransN's movement this frame,
// forward along the facing)
// TransN's x this frame, times the motion energy's multiplier (ftKineticEnergyMotion +0x40, 1.0 from the reset)
static f32 tdz(const BrawlExt *x) { return x->transn_delta.z * (x->mo_xmul != 0.0F ? x->mo_xmul : 1.0F); }

static void update_motion_now(World *w, Entity *e);
static f32 rule_friction(World *w, Entity *e, f32 v, f32 brake);
static void update_motion(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    // The Pokemon Trainer's Pokemon: the motion energy asks the motion module for the TransN movement since it last asked (Charizard's Fly in the air, whose
    // energy starts a few frames into the move, takes those frames' movement in its first; ref: ftKineticEnergyMotion::updateEnergy -> getTransMoveSpeed;
    // claim brawl.pokemon.fly-takeoff)
    Vec3 own = x->transn_delta;
    if (x->poke_on) {
        x->transn_delta = x->poke_acc;
        x->poke_acc = v3(0.0F, 0.0F, 0.0F);
    }
    update_motion_now(w, e);
    x->transn_delta = own;
}

static void update_motion_now(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_MOTION];
    (void)w;
    switch (en->mode) {
    case 0: case 1:
        if (x->moves) {
            en->speed[0] = tdz(x) * lr(e);
            en->speed[1] = e->situation == SM_GROUND ? 0.0F : x->transn_delta.y;
        } else {
            en->speed[0] = en->speed[1] = 0.0F;
        }
        break;
    case 3:   // (0x80868628 mode 3: as 0 on the ground, kept on a change of situation; and while the animation moves the
              // character neither along x now nor on the last update, the speed stays: the energy's acceleration is zero then,
              // the y of the animation unread; the previous x is kept in accel[0]. Claim brawl.ke.motion-still)
        if (x->moves) {
            f32 ax = tdz(x) * motion_lr(e, x);
            if (ax != 0.0F || en->accel[0] != 0.0F || !brawl_uniq_for(w, e)) {   // (the unported fighters keep the old rule)
                en->speed[0] = ax;
                en->speed[1] = e->situation == SM_GROUND ? 0.0F : x->transn_delta.y;
            }
            en->accel[0] = ax;
        } else {
            en->speed[0] = en->speed[1] = 0.0F;
        }
        break;
    case 5:   // (mode 5: TransN's x and y times the scale kept in stable[1] (the probe's Marth SpecialAirHi moves 1.1 x,
              // IC 4013), turned by the angle kept in stable[0])
        if (x->moves) {
            f32 mx = tdz(x) * en->stable[1] * lr(e), my = x->transn_delta.y * en->stable[1];
            f32 s, c;
            brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(en->stable[0]), &s, &c);
            en->speed[0] = mx * c - my * s;
            en->speed[1] = mx * s + my * c;
        }
        // (a motion that doesn't move the character leaves modes 4-11 at the speed they have: no acceleration;
        // the probe's Meta Knight SpecialAirHi keeps the jump's 2.0176 that kinetic 17 started it with)
        break;
    case 7: {   // (mode 7, the steered root motion: TransN's x and y, x times the scale kept in stable[1], turned by an angle that
                // the stick sets: past RA-Float 5 of its x the angle (RA-Float 6 degrees at full tilt, the sign opposite the
                // stick) if larger than the one held, which stays in stable[0]; a motion that doesn't move the character leaves
                // the speed. ref: 0x80868628 case 7; claim brawl.ke.motion-steer)
        if (x->moves) {
            f32 sx = x->pad.stick[0], th = x->ra_float[5];
            if (sm_absf(sx) > th) {
                f32 deg = (sm_absf(sx) - th) / (1.0F - th) * x->ra_float[6];
                f32 a = sx > 0.0F ? -(0.017453292F * deg) : 0.017453292F * deg;
                if (sm_absf(a) > sm_absf(en->stable[0])) en->stable[0] = a;
            }
            f32 mx = tdz(x) * en->stable[1] * lr(e), my = x->transn_delta.y * en->stable[1];
            f32 s, c;
            brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(en->stable[0]), &s, &c);
            en->speed[0] = mx * c - my * s;
            en->speed[1] = mx * s + my * c;
        }
        break;
    }
    case 4:   // (0x80868628 mode 4: TransN's x along the facing it was reset with ([this+0x38]: only modes 0, 1, 5 and
              // 7 read the facing now; claim brawl.ke.motion-lr) and its y, wherever it is)
        if (x->moves) {
            en->speed[0] = tdz(x) * motion_lr(e, x);
            en->speed[1] = x->transn_delta.y * (x->mo_ymul != 0.0F ? x->mo_ymul : 1.0F);
        }
        break;
    case 8:   // (0x80868628 mode 8: as 4, from the 2nd animation's TransN (Motion.get2ndTransMoveSpeed); claim brawl.yoshi.flutter-kinetic)
        if (x->motion2 >= 0 && x->flut_kin) {
            en->speed[0] = x->transn2_delta.z * (x->mo_xmul != 0.0F ? x->mo_xmul : 1.0F) * motion_lr(e, x);
            en->speed[1] = x->transn2_delta.y;
        }
        break;
    case 6:   // (0x80868628 mode 6 (0x80868A6C): TransN's y alone, the x speed zeroed: Bowser's Flying Slam jump; claim brawl.ke.motion-y)
        if (x->moves) {
            en->speed[0] = 0.0F;
            en->speed[1] = x->transn_delta.y;
        }
        break;
    case 9: case 10: case 11:
        // ref: ftKineticEnergyMotion::updateEnergy 0x80868628 (0x80868a80): on a ledge the fighter is
        // put at the ledge plus TransN's translation (x along the facing); Cliff_Catch_Move (9) gets
        // there in RA-Basic 0 + 1 equal steps. Only while the motion moves the character.
        if (x->moves) {
            Vec3 t = brawl_transn_now(w, e);
            f32 vx = x->cliff_pos.x + t.z * lr(e) - e->posture.pos.x;
            f32 vy = x->cliff_pos.y + t.y - e->posture.pos.y;
            if (en->mode == 9) {
                f32 k = (f32)(x->ra_int[0] + 1);
                vx /= k;
                vy /= k;
            }
            en->speed[0] = vx;
            en->speed[1] = vy;
        }
        break;
    case 2:
        // a motion that moves the character: its TransN movement projected on the ground (the
        // soKineticUtility::projectionGroundSpeed case, 0x808688CC; flat here); else the braking speed
        if (x->moves) {
            en->speed[0] = tdz(x) * motion_lr(e, x);
            en->speed[1] = 0.0F;
            en->limit[0] = -1.0F;
            en->limit[1] = 0.0F;
        } else {
            // ref: ftKineticEnergyMotion::updateEnergy (0x80868628, the branch for a motion that doesn't move the character): modes 0-3 limit the x speed
            // to IC 3010, the grounded top speed (the probe: Sonic's Jump_Squat out of a Run at 3.19 slides at 3.0, then brakes 0.07; claim brawl.ke.motion-limit)
            en->limit[0] = icf(w, e, 3010);
            en->limit[1] = 0.0F;
            const f32 keep = en->brake[0];
            if (en->mode == 2) en->brake[0] = rule_friction(w, e, en->speed[0], keep);   // (rule.friction.recheck)
            energy_normal_update_floor(w, e, en);   // (the Wait slide brakes 0.09 on Green Hill's material 2, stage_greenhill_slope_run tick 561)
            en->brake[0] = keep;
        }
        break;
    default:
        en->speed[0] = en->speed[1] = 0.0F;
        break;
    }
}

// rule.friction.recheck 1 (research/rules/knobs.md, PB-W-PML-DRAG): Melee's ground friction, the traction times
// friction_when_above_walk_speed (IC 3119, 2) while |speed| is over the walk's top speed (IC 3003), chosen each frame from the speed before
// the frame's brake (ref: melee src/melee/ft/ft_084E.c:ft_80084F3C, which Melee's Wait, Landing, KneeBend, Squat and most grounded
// attacks and specials run). Brawl's stop energy (mode 0) chooses once at its reset (claim brawl.ke.stop-reset) and its motion energy's
// braking (mode 2: Wait, Landing, Jump_Squat, Squat) is the traction alone. Only a brake still the one a reset gave (the traction, or
// that x IC 3119) is re-chosen: a uniq process's own (Fox's Illusion end, 0.15) stays. 0 / -1: the brake as it is.
static f32 rule_friction(World *w, Entity *e, f32 v, f32 brake)
{
    if (brawl_rule_i(w, SM_P_RULE_FRICTION_RECHECK, 0) != 1) return brake;
    const f32 t = icf(w, e, 3004), k = icf(w, e, 3119);
    if (brake != t && brake != t * k) return brake;
    return sm_absf(v) > icf(w, e, 3003) ? t * k : t;
}

// ref: soKineticEnergyNormal (stop energy: kinetic 7 resets it with mode 18)
// rule.dash.keep_speed 1 (research/rules/knobs.md, PB-W-PML-DRAG): the run brakes start from the run's speed, as Melee's RunBrake does
// (ref: melee src/melee/ft/kinds/ftCommon/ftCo_RunBrake.c: no cap on entry); Brawl caps it at the dash's start speed IC 3005 (2.2 -> 1.9 for
// PM-lite's Fox, whose run brake then slides 5 units shorter)
static void reset_stop(World *w, Entity *e, f32 sx)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_STOP];
    f32 m = icf(w, e, 3005);
    if ((x->status == BST_RUN_BRAKE || x->status == BST_TURN_RUN_BRAKE) && brawl_rule_i(w, SM_P_RULE_DASH_KEEP_SPEED, 0) == 1) m = sm_absf(sx);
    energy_clear(en, 18, sx > m ? m : sx < -m ? -m : sx, 0.0F);
    en->stable[0] = en->stable[1] = 0.0F;
    en->brake[0] = icf(w, e, 3004);
}

static void enable(BrawlExt *x, int id) { x->en_on |= 1u << id; }

// An energy's resetEnergy(mode, speed) as the uniq processes call it, then on (the "+5 |= 128" after it):
// ref: ftKineticEnergyStop::resetEnergy (0x808691E0) per mode: 0 (and 13-15) the traction (x IC 3119 past IC 3003,
// chosen now) at most IC 3010; 1, 11, 23 traction x IC 3293 at most IC 2011; 6, 7 IC 3030 at most IC 3032 (x);
// 8 IC 3150 at most 3032; 2-5, 9, 10, 12, 22 nothing. ftKineticEnergyGravity::resetEnergy: the fall from the
// speed. ftKineticEnergyMotion::resetEnergy: the mode (2: braking by traction).
// ftKineticEnergyController::mulXAccelMul / mulXSpeedMax (0x808679A4 / 0x80867970): x's stick acceleration and
// stable speed scaled
void brawl_control_mul_x(Entity *e, f32 accel_mul, f32 speed_mul)
{
    BrawlExt *x = brawl_ext(e);
    x->ctrl_mul *= accel_mul;
    x->en[BRAWL_KE_CONTROL].stable[0] *= speed_mul;
}

// --- Squat_F / Squat_B: the crawl ---------------------------------------------------------------------------------------------
// ref: ftStatusUniqProcessSquatWalk (initStatus 0x80873A30, execStatus 0x80873C78) and soModuleAccesser::SquatWalk_GetStickXRate
// (0x8087388C); claim brawl.crawl. The crawl's travel is its motion's TransN (the root motion); the status only sets the motion's
// rate: RA-Float 4 is the speed as a share of the block's crawl speed, which ramps to the stick's rate (0.5 .. 1) the way a walk's
// speed does; RA-Float 5 turns that share into a rate from the motion's own distance per frame.
static f32 squat_stick_rate(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0] * lr(e);
    f32 lo, hi;
    if (x->status == BST_SQUAT_F) {
        lo = icf(w, e, 3134), hi = icf(w, e, 3135);
        if (sx < lo) return 0.5F;
        if (sx > hi) return 1.0F;
    } else {
        lo = icf(w, e, 3136), hi = icf(w, e, 3137);   // (the back crawl's sensitivities are negative: from IC 3136 down to IC 3137)
        if (sx > lo) return 0.5F;
        if (sx < hi) return 1.0F;
    }
    if (sm_absf(hi - lo) > 1.1920929e-07F) return 0.5F + 0.5F * ((sx - lo) / (hi - lo));
    return 1.0F;
}

static void squat_walk_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    f32 f31 = x->status == BST_SQUAT_F ? c->crawl[0] : c->crawl[1];
    f32 sum[2];
    sum_speed(x, sum);
    x->ra_float[4] = sum[0] * lr(e) < 0.0F || f31 == 0.0F ? 0.0F : sum[0] / f31;
    s32 sub = x->status == BST_SQUAT_F ? 46 : 47;
    Vec3 t = brawl_motion_transn_end(w, e, sub);
    f32 d = sm_absf(t.z) > sm_absf(t.x) ? t.z : t.x;
    if (sm_absf(d) < 0.5F) d = 20.0F;
    f32 end = brawl_motion_end(w, e, sub);
    x->ra_float[5] = end > 0.0F && d != 0.0F ? sm_absf(f31 / (d / end)) : 0.0F;
}

static void squat_walk_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    f32 c0 = c->crawl[0];
    if (c0 == 0.0F) return;
    f32 t3 = x->ra_float[4];
    f32 t4 = squat_stick_rate(w, e);
    f32 e1 = icf(w, e, 3002) / c0;
    f32 f1 = t4 > 0.0F ? e1 : -e1;
    f32 e2 = t4 * (icf(w, e, 3001) / c0) + f1;
    f32 f27 = e2;
    f32 brake = icf(w, e, 3004) / c0;
    if (t4 != 0.0F && t3 / t4 > 0.0F && t3 / t4 < 1.0F) f27 = e2 * ((1.0F - t3 / t4) * icf(w, e, 3118));
    if (t4 == 0.0F) {
        if (sm_absf(brake) > sm_absf(t3)) f27 = -t3;
        else f27 = t3 > 0.0F ? -brake : brake;
    } else if (f27 > 0.0F) {
        f32 f0 = t3 + f27;
        if (f0 > t4) {
            f32 e3 = t3 + -brake;
            f27 = -brake;
            if (e3 < t4) f27 = t4 - t3;
        }
    } else {
        f32 f0 = t3 + f27;
        if (f0 < t4) {
            f32 e4 = t3 + brake;
            f27 = brake;
            if (e4 > t4) f27 = t4 - t3;
        }
    }
    x->ra_float[4] = t3 + f27;
    x->rate = sm_absf(x->ra_float[4]) * x->ra_float[5];
}

void brawl_ke_reset(World *w, Entity *e, int id, s32 mode, f32 sx, f32 sy)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[id];
    switch (id) {
    case BRAWL_KE_GRAVITY:
        reset_gravity(w, e, sy);
        break;
    case BRAWL_KE_CONTROL:
        reset_control(w, e, mode, sx);
        break;
    case BRAWL_KE_MOTION:
        reset_motion(w, e, mode, sx, sy);
        break;
    case BRAWL_KE_STOP:
        energy_clear(en, mode, sx, sy);
        switch (mode) {
        case 0: case 13: case 14: case 15: {
            f32 b = icf(w, e, 3004);
            if (mode == 13) b *= icf(w, e, 3268);
            if (mode == 14) b *= icf(w, e, 3446);
            if (mode == 15) b *= icf(w, e, 3444);
            if (sm_absf(sx) > icf(w, e, 3003)) b *= icf(w, e, 3119);
            en->speed[1] = 0.0F;
            en->brake[0] = b;
            en->limit[0] = icf(w, e, 3010);
            en->limit[1] = 0.0F;
            break;
        }
        case 1: case 11: case 23:
            if (mode != 23) en->speed[1] = 0.0F;
            en->brake[0] = icf(w, e, 3004) * icf(w, e, 3293);
            en->limit[0] = icf(w, e, 2011);
            en->limit[1] = 0.0F;
            break;
        case 6: case 7: case 8:
            en->brake[0] = icf(w, e, mode == 8 ? 3150 : 3030);
            en->limit[0] = icf(w, e, 3032);
            en->limit[1] = 0.0F;
            break;
        default: break;
        }
        break;
    default:
        energy_clear(en, mode, sx, sy);
        break;
    }
    enable(x, id);
}

// ref: ftKineticTransactor::changeKineticImpl and its changeKineticSub per type
// rule.physics.delay 0 (research/rules/knobs.md, research/brawl/physics_delay.md): no one-tick physics delay. A jump's kinetics are
// set in the transition check, after this tick's move (brawl-facts item 6), so in Brawl the jump's speed first moves the fighter on
// the next tick. With the rule at 0 the jump's first frame already has one frame of gravity in its speed and moves the fighter by it
// from where this tick began, replacing this tick's vertical move: the next tick's move, done now (Fox's ground jump 3.91 reads 3.68
// and y +3.68 on its first tick, the aerial one 4.186 from the tick's start). Project+'s "Jumps Calculate One Frame Earlier" does the
// same at the ground, aerial and multi-jump kinetics (changeKineticSub 0x8086BD34, 0x8086BE60, 0x8086C28C). Claim brawl.rule.no-delay-jump.
static bool no_physics_delay(const World *w) { return brawl_rule_i(w, SM_P_RULE_PHYSICS_DELAY, 1) == 0; }

static void jump_early(World *w, Entity *e)
{
    if (!no_physics_delay(w)) return;
    BrawlEnergy *en = &brawl_ext(e)->en[BRAWL_KE_GRAVITY];
    en->speed[1] += en->accel[1];
    e->posture.pos.y = e->posture.pos_prev.y + en->speed[1];
}

// rule.physics.takeoff_gravity 0 (research/rules/knobs.md, PB-M-PMLRULES): a ground jump's first rising tick rises by the full jump speed, as
// Melee's Jump does (ref: melee src/melee/ft/kinds/ftCommon/ftCo_Jump.c:ftCo_Jump_Phys_Inner skips gravity on the jump's first physics
// frame), so Melee's jump attributes give Melee's hop heights and air times (Fox's full hop 31.28 over 35 ticks; Brawl's order, a frame of
// gravity on the first rise too, gives 27.6 over 31 with the same attributes). With rule.physics.delay 0 the takeoff tick moves by the full
// speed and the next update takes the first frame of gravity; with Brawl's delay the takeoff tick does not move, so the speed is set a
// frame of gravity above the jump's and the next tick's update brings it to the full speed it rises by. Ground jumps only: Melee's aerial
// jumps take gravity on their first frame as Brawl's do (ftCo_JumpAerial_Phys).
static void jump_takeoff(World *w, Entity *e)
{
    if (brawl_rule_i(w, SM_P_RULE_TAKEOFF_GRAVITY, 1) != 0) {
        jump_early(w, e);
        return;
    }
    BrawlEnergy *en = &brawl_ext(e)->en[BRAWL_KE_GRAVITY];
    if (no_physics_delay(w)) e->posture.pos.y = e->posture.pos_prev.y + en->speed[1];
    else en->speed[1] -= en->accel[1] * brawl_ext(e)->grav_mul;
}

static void change_kinetic(World *w, Entity *e, s32 type, bool status_change);

void brawl_change_kinetic(World *w, Entity *e, s32 type) { change_kinetic(w, e, type, false); }

void brawl_inherit_jump_aerial_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    x->flut_kin = 0;
    if (status != 0x21 && status != 0x33) return;
    s32 old = x->motion;
    bool jump = old == 25 || old == 26;   // (Motion.getKind() - 25 <= 1: JumpAerialF / JumpAerialB)
    x->force2nd = jump;                   // (Motion.add2ndAnimChr(frame, 1.0, old kind) + setWeight(1.0), at the next motion change)
    // Escape_Air's init asks motion 70 itself; Attack_Air's choice of 98..102 by the stick is the common script's too, which makes it
    if (status == 0x21) brawl_change_motion(w, e, 70, 0.0F, 1.0F);
    if (jump) brawl_change_kinetic(w, e, 79);
    x->flut_kin = jump;
}

void brawl_inherit_jump_aerial_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if ((status == 0x21 || status == 0x33) && x->flut_kin && (x->motion2 < 0 || x->frame2 >= x->end2)) {   // (Motion.is2ndEnd())
        x->flut_kin = 0;
        x->motion2 = -1;   // (Motion.remove2ndAnimChr())
        brawl_change_kinetic(w, e, 19);
    }
}

// status_change: the change of a status change (the status data's type), made before the new status's work is set up, so the RA
// variables are still the old status's
// ref: the fighter's kinetic mediator's changeKinetic (soKineticMediatorImpl, its copy in each ft_<name>.rel: m97:d8ac in Fox's):
// after ftKineticTransactor::changeKinetic, soKineticTransactHelper::checkClearSpeed on each of the eight energies clears the speed
// of every one left off (the probe: the damage energy that type 50 turns off is 0 at once in a ceiling tech, Passive_Ceil in
// tests/brawl/wall_mario_tech_ceil; claim brawl.ke.clear-unabled)
static void clear_unabled(BrawlExt *x)
{
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if (!en_on(x, i)) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
}

static void change_kinetic(World *w, Entity *e, s32 type, bool status_change)
{
    BrawlExt *x = brawl_ext(e);
    if (type < 0) return;
    // the type asked last, which a script's 0E 00 is compared with: a status's 49 (keep the energies) counts, so a
    // status that keeps them and whose script asks the type in force again resets them (Jump_Aerial_Multi into itself:
    // Fly's status data says 49, its script 0E 00 3; ref: soKineticModuleGenericImpl::notifyEventChangeStatus
    // 0x807C1A38 changes the kinetic to the status data's type unless it is -1; claim brawl.ke.same-type)
    x->kinetic_asked = type;
    if (type == 49) return;   // 49: keep the current energies
    x->sp_kin = 0;
    // the main energies' speed (ref: getSumSpeed with Attribute_Main, 0x8086F524 preHelpProcess: the
    // damage push and the outside energies don't carry over)
    f32 sum[2] = { 0.0F, 0.0F };
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if (en_on(x, i) && !(i == BRAWL_KE_MOTION && ((x->en[i].mode >= 9 && x->en[i].mode <= 11) || (status_change && ra_bit(x, 21))))) {
            // (the ledge's motion energy doesn't carry over, nor does it once a getup has switched it
            // to the ground (RA-Bit 21): the probe's Cliff_Jump1 -> 2 and getup -> Wait sums are 0. Only the left
            // cliff status's bit: a script's change later reads the new status's RA-Bit 21, which means other things (Diddy
            // Kong's Banana Peel sets it in its init, and the special out of a sliding Squat keeps the slide: probe sp_diddy_lw_left))
            sum[0] += x->en[i].speed[0];
            sum[1] += x->en[i].speed[1];
        }
    // every energy off (their speeds with them), then damage and ground movement on
    for (int i = 0; i < BRAWL_KE_COUNT; i++) {
        if (i == BRAWL_KE_DAMAGE || i == BRAWL_KE_GROUND_MOVEMENT || i == BRAWL_KE_WIND || i == BRAWL_KE_JOSTLE) continue;
        energy_clear(&x->en[i], 0, 0.0F, 0.0F);
    }
    x->en_on = 1u << BRAWL_KE_DAMAGE | 1u << BRAWL_KE_GROUND_MOVEMENT;
    // a fighter's own types (ftMetaknightKineticTransactor::changeKinetic 0x80A63A28: 100 and up, the rest its base's)
    if (type >= 100 && brawl_special_kinetic(w, e, type, sum, x->kinetic)) {
        if (!ra_bit(x, 13) && !brawl_special_kinetic_no_env(w, e, type)) {
            enable(x, BRAWL_KE_WIND);
            enable(x, BRAWL_KE_JOSTLE);
        }
        x->la_float[15] = x->la_float[16] = 0.0F;
        x->kinetic = type;
        clear_unabled(x);
        return;
    }
    switch (type) {
    case 1: {   // Jump (ref: changeKineticSub 0x8086B6FC, the default path and RA-Bit 6 short hop)
        if (ra_bit(x, 12) && !ra_bit(x, 7) && !ra_bit(x, 8) && !ra_bit(x, 11)) {
            // RA-Bit 12 (a gimmick's launch, Gimmick_Spring_Jump): the vector (0, RA-Float 4 + IC 3197 x (IC 3023 - IC 3288)) turned by RA-Float 5 degrees; the
            // control energy in mode 1 (claim brawl.sonic.spring-launch)
            f32 e3 = x->ra_float[4] + icf(w, e, 3197) * (icf(w, e, 3023) - icf(w, e, 3288));
            f32 s, c;
            brawl_sincos_rad(0.017453292F * x->ra_float[5], &s, &c);
            reset_gravity(w, e, e3 * c);
            reset_control(w, e, 1, -e3 * s);
            enable(x, BRAWL_KE_GRAVITY);
            enable(x, BRAWL_KE_CONTROL);
            jump_early(w, e);
            break;
        }
        f32 vx = sum[0] * icf(w, e, 3014) + x->pad.stick[0] * icf(w, e, 3012);
        f32 m = icf(w, e, 3015);
        if (sm_absf(vx) > m) vx = vx < 0.0F ? -m : m;
        f32 vy = (ra_bit(x, 6) ? icf(w, e, 3016) : icf(w, e, 3013)) + sum[1] * icf(w, e, 3142);
        if (ra_bit(x, 7)) {
            // RA-Bit 7, out of Tread_Jump (its script sets it; the footstool): the speed IC 3019 (IC 3020 with RA-Bit 6, the short one,
            // jump released) x RA-Float 4 (the link's reply, 1.0), x IC 3226 for each footstool past the first since the fighter left the
            // ground (LA-Basic 5; the game's pow is libm's, here f32 products: divergence brawl.tread.pow); no summed speed in it, the x as
            // a ground jump's (claim brawl.tread.jump)
            vy = (ra_bit(x, 6) ? icf(w, e, 3020) : icf(w, e, 3019)) * x->ra_float[4];
            for (s32 i = 1; i < x->la_int[5]; i++) vy *= icf(w, e, 3226);
            reset_gravity(w, e, vy);
            reset_control(w, e, 0, vx);
            enable(x, BRAWL_KE_GRAVITY);
            enable(x, BRAWL_KE_CONTROL);
            jump_early(w, e);   // (rule.physics.delay 0: Project+'s hook at 0x8086BD34 is the tail every path of this type ends in)
            break;
        }
        reset_gravity(w, e, vy);
        reset_control(w, e, ra_bit(x, 12) ? 1 : 0, vx);
        // rule.jump.keep_speed 1 (research/rules/knobs.md, PB-W-PML-DRAG): the jump keeps its x speed up to IC 3015 (jump_h_max_velocity), as
        // Melee's does (ref: melee src/melee/ft/kinds/ftCommon/ftCo_Jump.c:ftCo_800CB110: no clamp to the air top speed); the air friction
        // (the control energy's brake IC 3030 toward IC 3029) then wears the excess down as Melee's aerial_friction does. Brawl's reset
        // clamps it to IC 3029 (0.83 for PM-lite's Fox: a dashing short hop leaves at 0.83, Melee's at 1.43). Ground jumps only (Melee has no
        // footstool; aerial jumps and Fall keep Brawl's clamp: a walk off a ledge at speed is clamped the same way)
        if (!ra_bit(x, 12) && brawl_rule_i(w, SM_P_RULE_JUMP_KEEP_SPEED, 0) == 1) x->en[BRAWL_KE_CONTROL].speed[0] = vx;
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        jump_takeoff(w, e);   // (rule.physics.takeoff_gravity, rule.physics.delay)
        break;
    }
    case 2:   // JumpAerial (ref: 0x8086BDD4)
        reset_gravity(w, e, icf(w, e, 3017) * icf(w, e, 3013));
        reset_control(w, e, 0, icf(w, e, 3018) * x->pad.stick[0]);
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        jump_early(w, e);
        break;
    case 79:   // Yoshi's Attack_Air / Escape_Air out of the flutter (ref: changeKineticSub 0x8086C004): the control energy from the summed x speed, the motion
               // energy in mode 8 at rest, no gravity until the second animation ends (claim brawl.yoshi.flutter-kinetic)
        reset_control(w, e, 0, sum[0]);
        reset_motion(w, e, 8, 0.0F, 0.0F);
        enable(x, BRAWL_KE_CONTROL);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 78:   // Yoshi's Jump_Aerial (ref: changeKineticSub 0x8086BEEC): no gravity (the animation flies it); the control energy from the stick's x
               // times IC 3018, the motion energy in mode 5 at rest (claim brawl.yoshi.flutter-kinetic)
        reset_control(w, e, 0, icf(w, e, 3018) * x->pad.stick[0]);
        reset_motion(w, e, 5, 0.0F, 0.0F);
        enable(x, BRAWL_KE_CONTROL);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 3: {   // Jump_Aerial_Multi (ref: changeKineticSub 0x8086C09C): gravity from the multi-jump block's y speed for
                // this jump (+0x10 -> [LA-Basic 1 - 2]), the control energy in mode 4 from the stick's x times its +0x08
                // (the parameter customizations' scaling is 1 without them; claim brawl.jump.multi)
        const BrawlChar *c = brawl_char(w, e);
        s32 k = x->la_int[1] - 2;
        f32 vy = k >= 0 && k < (s32)SM_ARRAY_COUNT(c->mj_hop) ? c->mj_hop[k] : 0.0F;
        reset_gravity(w, e, vy);
        reset_control(w, e, 4, c->mj_f[2] * x->pad.stick[0]);
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        jump_early(w, e);   // (rule.physics.delay 0; Project+'s multi-jump hook, 0x8086C28C)
        break;
    }
    case 8: {   // Glide_Start (ref: changeKineticSub 0x8086CA6C): gravity (mode 7: the speed's y plus the glide block's +0x08, the
                // acceleration x its +0x0C) and the stop energy (mode 19: the speed's x x the block's +0x10, braking IC 3030, at most IC 3032)
        const BrawlChar *gc = brawl_char(w, e);
        reset_gravity(w, e, sum[1] + gc->glide[0x08 / 4]);
        x->en[BRAWL_KE_GRAVITY].accel[1] = gc->glide[0x0C / 4] * -icf(w, e, 3023);
        BrawlEnergy *en = &x->en[BRAWL_KE_STOP];
        energy_clear(en, 19, sum[0] * gc->glide[0x10 / 4], 0.0F);
        en->stable[0] = en->stable[1] = 0.0F;
        en->brake[0] = icf(w, e, 3030);
        en->limit[0] = icf(w, e, 3032);
        en->limit[1] = 0.0F;
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_STOP);
        break;
    }
    case 12:   // the stop energy alone, mode 8, at rest (ref: changeKineticSub 0x8086CD9C: Kirby's air Stone start; claim brawl.kirby.stone-start)
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 8, 0.0F, 0.0F);
        enable(x, BRAWL_KE_STOP);
        break;
    case 19:   // Fall (ref: 0x8086D300; also the aerials' Attack_Air)
        reset_gravity(w, e, sum[1]);
        reset_control(w, e, 0, sum[0]);
        // rule.jump.keep_speed 1: no clamp to the air top speed IC 3029 here either, as Melee's Fall and aerials keep self_vel (ref: melee
        // src/melee/ft/kinds/ftCommon/ftCo_Fall.c, ftCo_AttackAir.c), else a short hop's speed is clamped again the tick its aerial starts
        if (brawl_rule_i(w, SM_P_RULE_JUMP_KEEP_SPEED, 0) == 1) x->en[BRAWL_KE_CONTROL].speed[0] = limit_speed(sum[0], icf(w, e, 3032));
        reset_motion(w, e, 4, 0.0F, 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 20: case 21: case 22:   // the ledge (ref: changeKineticSub 0x8086d3d8 / d420 / d468): the motion
        // energy in mode 9 (Cliff_Catch_Move), 10 (Cliff_Catch, Wait, Jump1) or 11 (Attack, Climb, Escape)
        reset_motion(w, e, type == 20 ? 9 : type == 21 ? 10 : 11, sum[0], sum[1]);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 4: case 5:   // Cliff_Jump2 / 3 (ref: changeKineticSub 0x8086c308 / 0x8086c414): gravity from the
        // ledge-jump speed (attribute IC 3058; Jump3: times RA-Float 4), the control energy from IC 3057
        // forward (Jump3: at rest)
        reset_gravity(w, e, type == 4 ? icf(w, e, 3058) : x->ra_float[4] * icf(w, e, 3058));
        reset_control(w, e, 0, type == 4 ? sum[0] + icf(w, e, 3057) * lr(e) : 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 14: case 16: case 69:   // root motion (16: Catch; 69: the same while holding a curry)
        reset_motion(w, e, 0, sum[0], sum[1]);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 15:   // keep sliding, braking to rest (the summed speed along the floor: reset_motion)
        reset_motion(w, e, 2, sum[0], sum[1]);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 6: {   // grounded specials (PSA 0E 00 6: Fox's SpecialN, SpecialLw; ref: changeKineticSub 0x8086C994):
                // the stop energy in mode 0 (ftKineticEnergyStop::resetEnergy 0x808691E0: the speed as it
                // was, braking by traction, twice that past IC 3003, at most IC 3010)
        BrawlEnergy *en = &x->en[BRAWL_KE_STOP];
        energy_clear(en, 0, sum[0], 0.0F);
        en->stable[0] = en->stable[1] = 0.0F;
        // (the brake is chosen once, at the reset: a uniq process may set its own after; claim brawl.ke.stop-reset)
        en->brake[0] = icf(w, e, 3004) * (sm_absf(sum[0]) > icf(w, e, 3003) ? icf(w, e, 3119) : 1.0F);
        en->limit[0] = icf(w, e, 3010);
        enable(x, BRAWL_KE_STOP);
        break;
    }
    case 10: {   // airborne specials (PSA 0E 00 10: Fox's SpecialAirN, SpecialAirLw; ref: changeKineticSub
                 // 0x8086CC4C): gravity from the vertical speed (mode 0), the stop energy in mode 6 with the
                 // horizontal (ftKineticEnergyStop::resetEnergy 0x808696F8: braking by IC 3030, at most IC 3032)
        reset_gravity(w, e, sum[1]);
        BrawlEnergy *en = &x->en[BRAWL_KE_STOP];
        energy_clear(en, 6, sum[0], 0.0F);
        en->stable[0] = en->stable[1] = 0.0F;
        en->brake[0] = icf(w, e, 3030);
        en->limit[0] = icf(w, e, 3032);
        en->limit[1] = 0.0F;
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_STOP);
        break;
    }
    case 18:   // root motion turned by an angle (PSA 0E 00 18: Marth's Dolphin Slash; ref: changeKineticSub
               // 0x8086D2B8): the motion energy alone, mode 5 (its angle set by the uniq process)
        {
            // (the angle and scale the uniq process gave the energy stay: the probe's first frame after is scaled)
            BrawlEnergy *mo = &x->en[BRAWL_KE_MOTION];
            f32 a = mo->mode == 5 ? mo->stable[0] : 0.0F, k = mo->mode == 5 ? mo->stable[1] : 1.0F;
            reset_motion(w, e, 5, sum[0], sum[1]);
            mo->stable[0] = a, mo->stable[1] = k;
        }
        enable(x, BRAWL_KE_MOTION);
        break;
    case 17:   // root motion in the air, both axes (PSA 0E 00 17: Fox's SpecialAirS dash; ref: changeKineticSub
               // 0x8086D270): the motion energy alone, mode 4
        reset_motion(w, e, 4, sum[0], sum[1]);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 13:   // a flight along its stop energy (PSA 0E 00 13: Fox's SpecialHi; ref: changeKineticSub 0x8086CDEC): the
               // stop energy alone, mode 9 (ftKineticEnergyStop::resetEnergy: no brake or limit), the speed as it was
        energy_clear(&x->en[BRAWL_KE_STOP], 9, sum[0], sum[1]);
        enable(x, BRAWL_KE_STOP);
        break;
    case 7:   // stop
        reset_stop(w, e, sum[0]);
        enable(x, BRAWL_KE_STOP);
        break;
    case 9: {   // a landing slide (GlideLanding; ref: changeKineticSub 0x8086CB14): the stop energy (mode 18, braking
                // by traction) at x plus a third of the fall turned along it, the damage energy off
        f32 f2 = 0.33F * (sum[0] > 0.0F ? -sum[1] : sum[1]);
        brawl_energy_reset(e, BRAWL_KE_STOP, 18, sum[0] + f2, 0.0F, icf(w, e, 3004));
        x->en_on &= ~(1u << BRAWL_KE_DAMAGE);
        break;
    }
    case 28: {   // Slip_Dash (0x8C; ref: changeKineticSub 0x8086D728): the stop energy (mode 18, braking by traction) at the dash's top speed IC 3005 along the facing
                 // when the fighter moves that way (or stands), else at that speed added to its own (the probe: Ivysaur's first dash tick, a trip: -1.4)
        f32 lr = (f32)e->posture.facing;
        f32 f3 = lr * icf(w, e, 3005);
        if (sum[0] * lr >= 0.0F) f3 = lr * icf(w, e, 3005) - sum[0];
        brawl_energy_reset(e, BRAWL_KE_STOP, 18, sum[0] + f3, 0.0F, icf(w, e, 3004));
        break;
    }
    case 25:   // dash
        reset_control(w, e, 5, sum[0]);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 26: case 27:   // the item dash, forward / back (ref: changeKineticSub 0x8086d688 / 0x8086d6d8: the control energy, mode 6 / 7, at rest)
        reset_control(w, e, type - 20, sum[0]);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 29:   // turn-run
        reset_control(w, e, 8, sum[0]);
        reset_motion(w, e, 2, 0.0F, 0.0F);
        enable(x, BRAWL_KE_CONTROL);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 34: case 35: {   // the wall / ceiling bounce (Damage_Fly_Reflect_Lr / _U; ref: changeKineticSub 0x8086DCD4 / 0x8086DF20): gravity
                          // from rest; the damage energy's speed (getSumSpeed attribute 2) turned back about the touched wall's normal
                          // (kind 4's, else kind 2's; straight up if none) or the ceiling's (straight down unless it faces down), times IC 3285
                          // (claim brawl.wall.bounce-kinetic)
        reset_gravity(w, e, 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        f32 vx = x->en[BRAWL_KE_DAMAGE].speed[0], vy = x->en[BRAWL_KE_DAMAGE].speed[1];
        Vec2 n = { 0.0F, type == 34 ? 1.0F : -1.0F };
        if (type == 34) {
            u32 k = brawl_ground_touch(w, e, 4) ? 4 : brawl_ground_touch(w, e, 2) ? 2 : 0;
            if (k) n = brawl_ground_touch_normal(w, e, k);
        } else if (brawl_ground_touch(w, e, 1)) {
            Vec2 c = brawl_ground_touch_normal(w, e, 1);
            if (0.0F * c.x + -1.0F * c.y > 1.1920929e-07F) n = c;
        }
        f32 d = n.x * vx + n.y * vy, m = icf(w, e, 3285);
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 2, (vx - n.x * 2.0F * d) * m, (vy - n.y * 2.0F * d) * m, icf(w, e, 3004) * icf(w, e, 3293));
        break;
    }
    case 36:   // Passive_Ceil's fall (ref: changeKineticSub 0x8086E14C): the stop energy (mode 6) at IC 3084 x the stick's x, gravity
               // from rest
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, icf(w, e, 3084) * x->pad.stick[0], 0.0F);
        reset_gravity(w, e, 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        break;
    case 37:   // Passive_Wall once its hold is out (ref: changeKineticSub 0x8086E224): the stop energy (mode 6) at IC 3081 along the facing,
               // gravity from rest
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, icf(w, e, 3081) * lr(e), 0.0F);
        reset_gravity(w, e, 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        break;
    case 38:   // Passive_Wall_Jump (ref: changeKineticSub 0x8086E2FC): the stop energy (mode 6) at IC 3082 along the facing, gravity
               // from IC 3083 up
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, icf(w, e, 3082) * lr(e), 0.0F);
        reset_gravity(w, e, icf(w, e, 3083));
        enable(x, BRAWL_KE_GRAVITY);
        break;
    case 39: {   // Wall_Jump once its startup is out (ref: changeKineticSub 0x8086E3E8): the control energy (mode 3: no drift while
                 // RA-Basic 2 counts) at IC 3225 x IC 3082 along the facing, gravity from IC 3083 x IC 3224^(LA-Basic 3 - 1) up (each
                 // wall jump of the airtime lower; claim brawl.wall.jump-kinetic)
        f32 vy = icf(w, e, 3083);
        for (s32 i = 1; i < x->la_int[3]; i++) vy *= icf(w, e, 3224);
        reset_control(w, e, 3, icf(w, e, 3225) * (icf(w, e, 3082) * lr(e)));
        reset_gravity(w, e, vy);
        enable(x, BRAWL_KE_CONTROL);
        enable(x, BRAWL_KE_GRAVITY);
        break;
    }
    case 40: case 42:   // Detach_Wall / Detach_Wall_Fall (ref: changeKineticSub 0x8086E6C4 / 0x8086E7B8): gravity from the summed speed's y,
                        // the control energy at IC 3029 (40) or IC 3081 (42) along the facing
        reset_gravity(w, e, sum[1]);
        reset_control(w, e, 0, icf(w, e, type == 40 ? 3029 : 3081) * lr(e));
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 41:   // Detach_Wall_Jump (ref: changeKineticSub 0x8086E584): gravity from IC 3013 x IC 3017 (an aerial jump's) up, the control
               // energy at IC 3029 x IC 3231 along the facing
        reset_gravity(w, e, icf(w, e, 3013) * icf(w, e, 3017));
        reset_control(w, e, 0, icf(w, e, 3029) * icf(w, e, 3231) * lr(e));
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 43:   // Stop_Ceil (ref: changeKineticSub 0x8086E8AC): gravity from the summed speed's y x IC 3221, the control energy (mode 2:
               // no drift) at its x x IC 3220
        reset_gravity(w, e, sum[1] * icf(w, e, 3221));
        reset_control(w, e, 2, sum[0] * icf(w, e, 3220));
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 52:   // turn
        reset_control(w, e, 10, sum[0]);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 53:   // the walk with a heavy item (Item_Lift_Walk; ref: changeKineticSub 0x8086EC50): the control energy alone, mode 13, from rest.
               // The action script enters the status again at each step's end, so the speed starts from 0 each step (claim brawl.item.heavy-walk)
        reset_control(w, e, 13, 0.0F);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 50:   // entry, Dead, Standby: nothing moves the fighter, no damage push, no wind or jostle
        x->en_on &= ~(1u << BRAWL_KE_DAMAGE);
        ra_on(x, 13);
        break;
    case 0:   // airborne with control (ref: changeKineticSub 0x8086B604; PSA 0E 00 00 at the end of hitstun)
        reset_gravity(w, e, sum[1]);
        reset_control(w, e, 0, sum[0]);
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        break;
    case 30:   // Damage (ref: changeKineticSub 0x8086D8E8): the damage energy (type 1) takes the launch
        // plus LA-Float 15/16 (0 here)
        // (a hit that leaves him on the ground sends him along it: a downward launch's y is dropped, the probe's forward tilt at 275 degrees)
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 1, x->dmg.launch.x + x->la_float[15], (x->dmg.launch.y < 0.0F ? 0.0F : x->dmg.launch.y) + x->la_float[16],
                           icf(w, e, 3004) * icf(w, e, 3293));
        if (x->dmg.flags & BRAWL_DMG_365) x->dmg_half = 1;   // (0x8086D9B0, 0x8086DADC, 0x8086DC18)
        break;
    case 31:   // Damage_Air (ref: changeKineticSub 0x8086D9EC): gravity from rest; the launch (type 2)
        reset_gravity(w, e, 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 2, x->dmg.launch.x + x->la_float[15], x->dmg.launch.y + x->la_float[16],
                           icf(w, e, 3004) * icf(w, e, 3293));
        if (x->dmg.flags & BRAWL_DMG_365) x->dmg_half = 1;   // (0x8086D9B0, 0x8086DADC, 0x8086DC18)
        break;
    case 32: {   // Damage_Fly (ref: changeKineticSub 0x8086DB10): gravity from rest; the launch with
        // IC 3289 * (gravity - IC 3288) added to its y (+0.49999997 for Fox, -0.039 for Marth)
        reset_gravity(w, e, 0.0F);
        enable(x, BRAWL_KE_GRAVITY);
        f32 d = icf(w, e, 3023) - icf(w, e, 3288);
        d = icf(w, e, 3289) * d;
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 2, x->dmg.launch.x, x->dmg.launch.y + d, icf(w, e, 3004) * icf(w, e, 3293));
        if (x->dmg.flags & BRAWL_DMG_365) x->dmg_half = 1;   // (0x8086D9B0, 0x8086DADC, 0x8086DC18)
        break;
    }
    case 44:   // captured (ref: ftStatusUniqProcessCapturePulled::initStatus: the stop energy, type 22, at
        // rest; the damage energy off, as the probe shows)
        x->en_on &= ~(1u << BRAWL_KE_DAMAGE);
        brawl_energy_reset(e, BRAWL_KE_STOP, 22, 0.0F, 0.0F, 0.0F);
        break;
    case 45:   // the grounded hold / cut (Capture_Cut, Catch_Cut's script asks it on the ground): the stop energy alone, the summed speed braking by the
               // traction (the probe: Donkey Kong's cargo victim landing out of its Capture_Cut keeps its -0.71 as the stop energy, 0.06 a frame less;
               // claim brawl.donkey.cargo-victim)
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
        break;
    case 76:   // the ground techs, Passive / Passive_Stand (ref: changeKineticSub 0x8086D02C): the stop energy (mode 0) from the summed speed. The game
               // also keeps the traction times IC 3199 (the tech's speed multiplier) in the transactor; the probe's tech (misc_tech_ground_fall) lands
               // straight down, so only the energy's enabling is checked (claim brawl.tech.escape-air)
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
        break;
    case 63:   // Mario's and Luigi's Super Jump Punch on the ground (ref: changeKineticSub 0x8086F164): the motion energy,
        if (!brawl_uniq_for(w, e)) goto stand_in;   // (the unported fighters' types keep the stand-in)
        // mode 3, at rest
        reset_motion(w, e, 3, 0.0F, 0.0F);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 64:    // ... starting in the air (0x8086F1B4): the stop energy (mode 7) at the horizontal speed times RA-Float 7, gravity
        if (!brawl_uniq_for(w, e)) goto stand_in;   // (the unported fighters' types keep the stand-in)
        // (mode 5: its acceleration -RA-Float 8) from the vertical speed
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 7, sum[0] * x->ra_float[7], 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        x->en[BRAWL_KE_GRAVITY].accel[1] = -x->ra_float[8];
        break;
    case 65:   // ... and on rising (0x8086F280): the motion energy, mode 7, at the summed speed
        if (!brawl_uniq_for(w, e)) goto stand_in;   // (the unported fighters' types keep the stand-in)
        reset_motion(w, e, 7, sum[0], sum[1]);
        enable(x, BRAWL_KE_MOTION);
        break;
    case 74: {   // rebound (ref: changeKineticSub 0x8086F374): the stop energy pushes back by RA-Float 1
        // (the clank's power * IC 2038 + IC 2039) * IC 2040 + IC 2041, away from the opponent (RA-Float 2)
        f32 v = x->ra_float[1] * icf(w, e, 2040) + icf(w, e, 2041);
        brawl_energy_reset(e, BRAWL_KE_STOP, 0, -x->ra_float[2] * v, 0.0F, icf(w, e, 3004));
        break;
    }
    case 67: {   // Ice in the air (the Ice action's air loop; ref: changeKineticSub 0x8086B6AC): the gravity energy alone in its mode 6, falling by
                 // IC 3337 x the fighter's gravity (claim brawl.freeze.kinetic)
        reset_gravity(w, e, 0.0F);
        x->en[BRAWL_KE_GRAVITY].accel[1] *= icf(w, e, 3337);
        enable(x, BRAWL_KE_GRAVITY);
        break;
    }
    case 68: {   // Ice_Jump (0x8086C864): gravity from the jump speed (the fighter's customize float 0x1F0, "IC 3111"), the control energy from the stick's x times
                 // the other (0x1F4, "IC 3112"), the damage energy off
        reset_gravity(w, e, brawl_ice_jump_y(w, e));
        reset_control(w, e, 0, brawl_ice_jump_x(w, e) * x->pad.stick[0]);
        enable(x, BRAWL_KE_GRAVITY);
        enable(x, BRAWL_KE_CONTROL);
        x->en_on &= ~(1u << BRAWL_KE_DAMAGE);
        x->en[BRAWL_KE_DAMAGE].speed[0] = x->en[BRAWL_KE_DAMAGE].speed[1] = 0.0F;   // (a status the same frame's interrupt goes on to, Attack_Air out of a mashed freeze, turns the energy back on: at rest, as the probe)
        break;
    }
    case 33:   // Shield_Break_Fly (ref: changeKineticSub 0x8086DC5C: resetEnableEnergy(KE_Gravity, mode 0, speed (0, IC 3047))):
               // the gravity energy alone, launched straight up (claim brawl.guard.break-fly)
        reset_gravity(w, e, icf(w, e, 3047));
        enable(x, BRAWL_KE_GRAVITY);
        break;
    case 46:   // Capture_Jump (0x41; ref: changeKineticSub 0x8086EA58): the grab broken by a jump: the stop energy (mode 6) at IC 3270 away from the way the fighter faces,
               // the gravity energy launched up at IC 3271
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, icf(w, e, 3270) * -(f32)e->posture.facing, 0.0F);
        enable(x, BRAWL_KE_STOP);
        reset_gravity(w, e, icf(w, e, 3271));
        enable(x, BRAWL_KE_GRAVITY);
        break;
    case 81: {   // Slip (0x89; ref: changeKineticSub 0x8086CF9C): the motion energy (mode 2, braking to rest) at the summed speed's x clamped to +-IC 3008
        f32 lim = icf(w, e, 3008), sx = sum[0] > lim ? lim : sum[0] < -lim ? -lim : sum[0];
        reset_motion(w, e, 2, sx, 0.0F);
        enable(x, BRAWL_KE_MOTION);
        break;
    }
    case 80:   // Guard_On: as 15 (the motion energy braking the entry speed)
        reset_motion(w, e, 2, sum[0], sum[1]);
        enable(x, BRAWL_KE_MOTION);
        break;
    default:
    stand_in:
        if (x->status >= 0x112) {   // a fighter's own kinetic type: the approximate specials' stand-in
            // (brawl_special.c): on the ground the motion's root motion, else braking to rest; in the
            // air gravity, drift and the root motion (which holds gravity while it moves up or down)
            if (e->situation == SM_GROUND) {
                reset_motion(w, e, 2, sum[0], 0.0F);
                enable(x, BRAWL_KE_MOTION);
            } else {
                reset_gravity(w, e, sum[1]);
                reset_control(w, e, 0, sum[0] * 0.5F);
                reset_motion(w, e, 0, 0.0F, 0.0F);
                enable(x, BRAWL_KE_GRAVITY);
                enable(x, BRAWL_KE_CONTROL);
                enable(x, BRAWL_KE_MOTION);
            }
            x->sp_kin = e->situation == SM_GROUND ? 1 : 2;
            break;
        }
        if (sim_warn_once(w, BRAWL_WARN_STATUS | 0x400000u | (u32)type))
            fprintf(stderr, "brawl: kinetic type %d not implemented\n", type);
        break;
    }
    if (!ra_bit(x, 13)) {
        enable(x, BRAWL_KE_WIND);
        enable(x, BRAWL_KE_JOSTLE);
    }
    x->la_float[15] = x->la_float[16] = 0.0F;
    x->kinetic = type;
    clear_unabled(x);
}

// A stop or damage energy set to `speed`, braking by `brake` per frame toward rest (mode 2: the
// airborne damage decay instead), and switched on.
void brawl_energy_reset(Entity *e, int id, s32 mode, f32 sx, f32 sy, f32 brake)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[id];
    energy_clear(en, mode, sx, sy);
    en->stable[0] = en->stable[1] = 0.0F;
    en->brake[0] = brake;
    x->en_on |= 1u << id;
}

// ref: ftKineticEnergyStop::updateEnergy — the ground stop energy brakes (type 0: by twice the
// traction while faster than IC 3003, ftKineticEnergyStop::resetEnergy 0x808691E0; the others by the
// brake they were reset with)
static void update_stop(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_STOP];
    f32 keep = en->brake[0];
    // (0x80869938) modes 9 and 10 first take the brake's length off the speed along its own direction (the
    // acceleration, replaced), then soKineticEnergyNormal brakes per axis as usual: with brake (b, 0) x loses b
    // and y loses b * y / |v| (the probe: Fox's SpecialHi, kinetic type 13's mode 9, after RA-Basic 1 passes
    // IC 24007, brake IC 4021 = 0.1: x -2.687 -> -2.587, y 2.687 -> 2.6163; claim brawl.ke.stop-brake). (Modes
    // 1-3 and 21 are the damage reactions' own: update_damage.)
    s32 m = en->mode;
    if (m == 9 || m == 10) {
        f32 vx = en->speed[0], vy = en->speed[1];
        f32 s2 = vx * vx + vy * vy;
        f32 len = s2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(s2);
        if (len <= 1e-5F) {
            en->accel[0] = en->accel[1] = 0.0F;
        } else {
            f32 b2 = en->brake[0] * en->brake[0] + en->brake[1] * en->brake[1];
            f32 b = b2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(b2);
            if (len - b < 0.0F) {
                if (m == 10) {
                    f32 ax = -vx, ay = -vy;   // toward 0, by stable less
                    if (ax > 0.0F) ax -= en->stable[0];
                    if (ax < 0.0F) ax += en->stable[0];
                    if (ay > 0.0F) ay -= en->stable[1];
                    if (ay < 0.0F) ay += en->stable[1];
                    en->accel[0] = ax, en->accel[1] = ay;
                } else {
                    en->accel[0] = en->accel[1] = 0.0F;
                    en->speed[0] = en->speed[1] = 0.0F;
                }
            } else {
                f32 k = (len - b) / len - 1.0F;
                en->accel[0] = vx * k;
                en->accel[1] = vy * k;
            }
        }
    }
    if (m == 0) en->brake[0] = rule_friction(w, e, en->speed[0], keep);   // (rule.friction.recheck; mode 0's brake, kept below)
    energy_normal_update_floor(w, e, en);
    // soKineticEnergyNormal::updateEnergy on the ground follows the floor (projectionNormalFollow): a stop speed with a y part
    // (Lucas's PK Fire recoil adds 0.1 up) goes along a flat floor at once (claim brawl.ke.stop-ground-follow)
    // (Zelda's Farore's Wind keeps its y along the floor it meets, claim brawl.zelda.teleport-floor; a grab's pull (mode 22) keeps its y, the grabber's
    // catch node less the victim's XRotN: Kirby's -0.312 through his hold, Squirtle's and Ivysaur's 3.66 and more, Bowser's -0.6 on Captain Falcon and
    // 1.88 on Zelda; claim brawl.grab.pull-y)
    bool pull = m == 22 && x->captured_by >= 0;
    if (e->situation == SM_GROUND && m != 9 && m != 10 && !(m == 22 && x->status == 0xEB) && !(m == 22 && x->status == 0x119 && brawl_char(w, e)->base.kind == 0x0D) && !pull && e->coll.floor_normal.y > 0.9999F)
        en->speed[1] = 0.0F;
    en->brake[0] = keep;
}

// The damage energy (ref: ftKineticEnergyStop::updateEnergy 0x80869938, the reaction types 1 and
// 2): by the situation each frame, on the ground it brakes by traction * IC 3293 with its y held at 0
// and |x| at most IC 2011; airborne it loses IC 3294 (0.051) of speed along its own direction
// (claim brawl.kb.launch-speed). Other reset types brake as a stop energy.
static void update_damage(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_DAMAGE];
    if (en->mode != 1 && en->mode != 2 && en->mode != 3) {
        energy_normal_update(en);
        return;
    }
    f32 vx = en->speed[0], vy = en->speed[1];
    f32 s2 = vx * vx + vy * vy;
    f32 len = s2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(s2);
    if (len <= 1e-5F) return;
    // ref: ftKineticEnergyStop::updateEnergy (0x80869938), modes 1 and 2: an autolink 365 hit's speed (the damage log's
    // +0x45 bit 1, flagged by the damage kinetics 30-32) is multiplied by IC 2012 on the second update after the reset,
    // the brake's ratio still from the speed before (the probe: Drill Rush's second and third hits halve Fox's carry
    // on the second frame out of hitlag; claim brawl.hit.autolink-half)
    if (x->dmg_half == 2) {
        f32 m = icf(w, e, 2012);
        vx = en->speed[0] = vx * m;
        vy = en->speed[1] = vy * m;
        x->dmg_half = 0;
    }
    if (x->dmg_half == 1) x->dmg_half = 2;
    if (e->situation == SM_GROUND) {
        en->brake[0] = icf(w, e, 3004) * icf(w, e, 3293);
        en->brake[1] = 0.0F;
        en->stable[0] = en->stable[1] = 0.0F;
        en->limit[0] = icf(w, e, 2011);
        en->limit[1] = 0.0F;
        en->accel[0] = en->accel[1] = 0.0F;
        energy_normal_update(en);
        return;
    }
    // (mode 3, the frozen fighter's launch (brawl_ice.c): the same, losing IC 3342 a frame in the air instead)
    f32 d = icf(w, e, en->mode == 3 ? 3342 : 3294);
    if (len - d < 0.0F) {
        en->speed[0] = en->speed[1] = 0.0F;
        return;
    }
    f32 k = (len - d) / len;
    k = k - 1.0F;
    en->speed[0] = vx + vx * k;
    en->speed[1] = vy + vy * k;
}

// The ground movement energy (kinetic energy 6; its speed is the probe's vel.ground_movement): a fighter
// that stood on a floor after the last map correction (its floor line, even when this frame's status has
// just left the ground: Jump's first frame, running off an end; the energy's mode holds that, set by
// brawl_ground_movement_note) moves with that floor's displacement this frame; otherwise the energy brakes
// toward 0 by the fighter's attribute 0x090 a frame (Fox 0.045, three times 0x080), and stops at 0. On a
// ledge it holds nothing. Moving floors: brawl_ground_step (Smashville's platform); every other floor has
// no displacement, so this is 0 there. Claim brawl.kinetic.ground-movement.
static void update_ground_movement(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[BRAWL_KE_GROUND_MOVEMENT];
    s32 line = en->mode ? e->coll.floor_line : -1;
    if (line >= 0 && e->situation != SM_LEDGE && world_stage(w)) {
        Stage v = world_stage_view(w);
        if (line < v.nlines) {
            // (another game's moving floor by that game's rule: env_floor_carry)
            Vec2 d;
            if (!env_floor_carry(w, line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &d)) d = v.objects[v.lines[line].object].vel;
            en->speed[0] = d.x;
            en->speed[1] = d.y;
            return;
        }
    }
    if (e->situation == SM_LEDGE) {
        en->speed[0] = en->speed[1] = 0.0F;
        return;
    }
    f32 b = be_f32(data_ptr(world_data(w, SM_GAME_BRAWL), brawl_char(w, e)->attr) + 0x90);
    for (int k = 0; k < 2; k++) {
        f32 s = en->speed[k];
        if (s > 0.0F) s = s - b > 0.0F ? s - b : 0.0F;
        else if (s < 0.0F) s = s + b < 0.0F ? s + b : 0.0F;
        en->speed[k] = s;
    }
}

void brawl_ground_movement_note(Entity *e)
{
    brawl_ext(e)->en[BRAWL_KE_GROUND_MOVEMENT].mode = e->situation == SM_GROUND;
}

// ref: soKineticModuleGenericImpl::updateEnergy — each enabled energy updates; the position
// moves by their sum.
void brawl_kinetics_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (en_on(x, BRAWL_KE_GROUND_MOVEMENT)) update_ground_movement(w, e);
    // the approximate specials' air stand-in (brawl_special.c): root motion (an up special's even when
    // its motion doesn't move the character), and a motion moving the fighter up or down holds gravity
    bool rm = x->sp_kin == 2 && (x->moves || (x->sp_family & 0x7F) == 3);
    u8 moves = x->moves;
    if (rm) x->moves = 1;
    if (en_on(x, BRAWL_KE_MOTION)) {
        brawl_special_energy(w, e, BRAWL_KE_MOTION, 0);
        update_motion(w, e);
    }
    x->moves = moves;
    if (x->sp_kin == 2) {   // ... carrying the fighter sideways at most 30 units per special
        f32 *vx = &x->en[BRAWL_KE_MOTION].speed[0];
        if (x->sp_dist >= 30) *vx = 0.0F;
        else x->sp_dist = (u16)(x->sp_dist + (u16)(sm_absf(*vx) + 0.5F));
    }
    if (rm && sm_absf(x->transn_delta.y) > 0.001F) x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
    else if (en_on(x, BRAWL_KE_GRAVITY) && e->situation == SM_GROUND && brawl_char(w, e)->base.kind == 0x0D) {
        // Zelda's Din's Fire turns gravity on while she stands (RA-Basic 2 counted down): the probe's gravity speed stays 0 (claim brawl.zelda.ground-gravity)
        x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
    } else if (en_on(x, BRAWL_KE_GRAVITY) && !((x->ke_susp >> BRAWL_KE_GRAVITY) & 1)) {
        brawl_special_energy(w, e, BRAWL_KE_GRAVITY, 0);
        update_gravity(w, e);
    }
    if (en_on(x, BRAWL_KE_CONTROL) && !((x->ke_susp >> BRAWL_KE_CONTROL) & 1)) {
        brawl_special_energy(w, e, BRAWL_KE_CONTROL, 0);
        update_control(w, e);
        brawl_special_energy(w, e, BRAWL_KE_CONTROL, 1);
    }
    if (en_on(x, BRAWL_KE_STOP)) {
        brawl_special_energy(w, e, BRAWL_KE_STOP, 0);
        update_stop(w, e);
        brawl_special_energy(w, e, BRAWL_KE_STOP, 1);
    }
    if (en_on(x, BRAWL_KE_DAMAGE)) update_damage(w, e);
    if (en_on(x, BRAWL_KE_JOSTLE)) brawl_jostle_energy(w, e);
    f32 s[2];
    sum_speed(x, s);
    // ref: soKineticEnergyNormal::updateEnergy (projectionNormalFollow): on the ground the stop energy's speed follows the floor, turned along its
    // tangent with its length kept (a 30 degree slope moves Squirtle's Withdraw 0.866 of its speed in x and 0.5 in y; vel.stop still prints the
    // unturned speed). A flat floor is the identity and takes the 0.9999 test above; the other energies are not read (claim brawl.ke.stop-slope)
    // The motion and control energies follow the floor the same way (the probe's Diddy Kong walking and sliding down Yoshi's Island's 0.103 slope
    // moves 0.8235 in x and 0.0848 in y for a motion speed of 0.8279, and his dash 1.7119 in x for a control speed of 1.721; claim
    // brawl.ke.ground-slope)
    static const int kFollow[3] = { BRAWL_KE_STOP, BRAWL_KE_MOTION, BRAWL_KE_CONTROL };
    for (int k = 0; k < 3; k++) {
        if (!en_on(x, kFollow[k]) || e->situation != SM_GROUND || e->coll.floor_line < 0 || e->coll.floor_normal.y > 0.9999F) continue;
        const f32 *v = x->en[kFollow[k]].speed;
        f32 n2 = e->coll.floor_normal.x * e->coll.floor_normal.x + e->coll.floor_normal.y * e->coll.floor_normal.y;
        f32 nl = n2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(n2);
        f32 l2 = v[0] * v[0] + v[1] * v[1];
        f32 vl = l2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(l2);
        if (nl > 0.0F && vl > 0.0F) {
            f32 len = v[0] < 0.0F ? -vl : vl;
            s[0] += len * (e->coll.floor_normal.y / nl) - v[0];
            s[1] += len * (-e->coll.floor_normal.x / nl) - v[1];
        }
    }
    e->posture.pos.x += s[0];
    e->posture.pos.y += s[1];
    e->kin.ch[0] = v3(s[0], s[1], 0.0F);
    brawl_special_moved(w, e);
}

// ref: Fighter::processHit — LA-Basic 13 counts the consecutive frames the fighter has moved down
// at the terminal speed or faster (CHK_AIR_LANDING's hard-landing test against IC 23007).
void brawl_status_post(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (s[1] <= -icf(w, e, 3024)) x->la_int[13]++;
    else x->la_int[13] = 0;
}

// Requirement 0x2716 (ref: ftGeneralTermDisideModuleImpl::checkEstablishSub, case 10006): not
// already fast-falling, the control energy on, the stick down past IC 3167 within IC 23039
// frames of crossing, and moving down.
// rule.physics.delay 0 (research/brawl/physics_delay.md): an instant fast fall. Brawl's fast fall (RA-Bit 2) is set by the transition
// check, after this tick's move, so its speed first moves the fighter on the next tick. With the rule at 0, late in the tick with the
// fast-fall bit on, the gravity energy updates again; when that changed its speed (the fast fall's first tick) the position becomes
// this tick's start plus the gravity energy's speed, x and y, so the fast fall acts on the tick it starts and that tick's horizontal
// move is dropped (Fox at 440 of the movement scenario keeps x and drops 3.4). Project+'s "Instant Fastfalls" (HOOK 0x8083A328 =
// Fighter::processFixPosition+0x114C) does the same. Claim brawl.rule.no-delay-fastfall.
void brawl_rule_instant_fastfall(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 2) || !no_physics_delay(w)) return;
    BrawlEnergy *en = &x->en[BRAWL_KE_GRAVITY];
    f32 before = en->speed[1];
    update_gravity(w, e);
    if (en->speed[1] == before) return;
    e->posture.pos.x = e->posture.pos_prev.x + en->speed[0];
    e->posture.pos.y = e->posture.pos_prev.y + en->speed[1];
}

bool brawl_can_fastfall(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (ra_bit(x, 2) || !en_on(x, BRAWL_KE_CONTROL)) return false;
    const BrawlPad *p = brawl_pad(e);
    if (!(p->stick[1] <= icf(w, e, 3167))) return false;
    if (!(p->flick[1] < ici(w, e, 23039))) return false;
    f32 s[2];
    sum_speed(x, s);
    return s[1] < 0.0F;
}

// --- situation ------------------------------------------------------------------------------------------

void brawl_set_situation(World *w, Entity *e, Situation s)
{
    if (s == SM_GROUND && brawl_ext(e)->rule_cliff_catches) brawl_ext(e)->rule_cliff_catches = 0;   // (rule.ledge.regrab_limit's count: brawl_cliff.c)
    BrawlExt *x = brawl_ext(e);
    if (e->situation == s) return;
    e->situation = s;
    x->sit_changed = 1;   // soSituationModuleImpl::setKind + isSituationChanged (requirement 0x1B)
    brawl_special_situation(w, e, s);
    // ref: Fighter::notifyEventChangeSituation (0x8083C6E4): any situation but the air ends a Paralyzer's paralysis (LA-Bit 17: brawl_hit.c;
    // claim brawl.zss.paralyze-again)
    if (s != SM_AIR) x->la_bit[0] &= ~(1u << BRAWL_LA_BIT_PARALYZE);
    brawl_wall_situation(e, s);   // (... and the wall jump and cling counts)
    // ... and any situation but the air ends the footstool chain (LA-Basic 5 Tread_Jump_Count: brawl_tread.c; claim brawl.tread.chain)
    if (s != SM_AIR) x->la_int[5] = 0;
    if (brawl_special_keep_jumps(w, e)) return;   // (Sonic's override of notifyEventChangeSituation puts the count back)
    if (s == SM_GROUND || s == SM_LEDGE) {
        // landing or catching a ledge: the jumps come back (claim brawl.jumps.count; ref:
        // Fighter::notifyEventChangeSituation 0x8083c6e4: LA-Basic 1 = the new situation is air)
        x->la_int[1] = 0;
    } else if (s == SM_AIR) {
        if (x->la_int[1] < 1) x->la_int[1] = 1;   // leaving the ground uses the first jump
    }
}

// --- walking (ref: ftStatusUniqProcessWalkUtil) ------------------------------------------------------------

static const s32 kWalkMotions[3] = { 12, 11, 10 };   // fast, middle, slow (0x80AD8D98)

static f32 walk_rate_div(const s32 *tab, s32 motion, f32 mul)
{
    // the speed (in units of the full walk speed) each walk motion's animation is made for
    if (motion == tab[2]) return 0.25F * mul;
    if (motion == tab[1]) return 0.5F * (0.5F * mul + 0.75F * mul);
    return mul;
}

// ref: initWalkSpeed — the current forward speed as a fraction of `max`, and the animation rate
// that makes `motion`'s root motion match `max`.
static void init_walk_speed(World *w, Entity *e, s32 motion, int speed_var, int rate_var, f32 max, f32 mul)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed_own(x, s);
    f32 ratio = s[0] * lr(e) > 0.0F ? s[0] / max : 0.0F;
    x->ra_float[speed_var] = ratio;
    f32 end = brawl_motion_end(w, e, motion);
    f32 dz = sm_absf(brawl_motion_transn_end(w, e, motion).z);
    f32 per_frame = end > 0.0F ? dz / end : 0.0F;
    x->ra_float[rate_var] = per_frame > 0.0F ? max * mul / per_frame : 0.0F;
}

// ref: calcWalkSpeed — accelerate the speed fraction toward the stick
static void calc_walk_speed(World *w, Entity *e, int var, f32 max, f32 init, f32 accel, f32 k, f32 mul)
{
    BrawlExt *x = brawl_ext(e);
    f32 cur = x->ra_float[var];
    f32 sx = x->pad.stick[0];
    f32 a = mul * sx * (init / max) + (sx > 0.0F ? accel / max * mul : -(accel / max) * mul);
    f32 target = sx * mul;
    if (target < 1e-5F && target > -1e-5F) {
        a = 0.0F;
    } else {
        f32 r = cur / target;
        if (r > 0.0F && r < 1.0F) a *= (1.0F - r) * k;
    }
    f32 brake = icf(w, e, 3004) / max;
    if (target == 0.0F) {
        if (sm_absf(brake) > sm_absf(cur)) a = -cur;
        else a = cur > 0.0F ? -brake : brake;
    } else if (a > 0.0F) {
        if (cur + a > target) {
            a = -brake;
            if (cur + a < target) a = target - cur;
        }
    } else {
        if (cur + a < target) {
            a = brake;
            if (cur + a > target) a = target - cur;
        }
    }
    x->ra_float[var] = cur + a;
}

static s32 walk_motion_for(const s32 *tab, f32 s, f32 mul)
{
    if (s >= 0.75F * mul) return tab[0];
    if (s >= 0.5F * mul) return tab[1];
    return tab[2];
}

static f32 walk_rate(World *w, Entity *e, const s32 *tab, s32 motion, f32 s, f32 mul)
{
    BrawlExt *x = brawl_ext(e);
    f32 r = s / walk_rate_div(tab, motion, mul) * x->ra_float[5];
    f32 m = icf(w, e, 3120);
    return r > m ? m : r;
}

// ref: initWalkMotion
static void init_walk_motion(World *w, Entity *e, const s32 *tab, f32 mul)
{
    BrawlExt *x = brawl_ext(e);
    f32 s = sm_absf(x->ra_float[4]);
    s32 m = walk_motion_for(tab, s, mul);
    brawl_change_motion(w, e, m, 0.0F, walk_rate(w, e, tab, m, s, mul));
}

// ref: setWalkMotion — the motion for the speed; switching keeps the phase of the walk cycle
// (the blend of the game's second animation is not simulated)
static void set_walk_motion(World *w, Entity *e, const s32 *tab, f32 mul)
{
    BrawlExt *x = brawl_ext(e);
    f32 s = sm_absf(x->ra_float[4]);
    // ref: ftStatusUniqProcessWalkUtil::setWalkMotion (0x8086f85c): while a blend runs (isBlend) neither motion changes, both
    // animations get the rate their own motion calls for (Motion.setRate, set2ndRate); else the motion for the speed, entered at
    // the same share of its length, and the animation it replaces (now the 2nd) gets its rate
    if (x->blend_left) {
        x->rate = walk_rate(w, e, tab, x->motion, s, mul);
        if (x->motion2 >= 0) x->rate2 = walk_rate(w, e, tab, x->motion2, s, mul);
        return;
    }
    s32 m = walk_motion_for(tab, s, mul);
    f32 rate = walk_rate(w, e, tab, m, s, mul);
    if (m != x->motion) {
        f32 cur_end = x->end;
        f32 frame = brawl_motion_end(w, e, m) * (cur_end > 0.0F ? x->frame / cur_end : 0.0F);
        brawl_change_motion(w, e, m, frame, rate);
        if (x->motion2 >= 0) x->rate2 = walk_rate(w, e, tab, x->motion2, s, mul);
    } else {
        x->rate = rate;
    }
}

// --- walking and dashing with an item in hand (ref: ftStatusUniqProcessShoot::initShoot_Common 0x80888864 / execShoot_Common
// 0x8088931c; Snake's Hand Grenade, brawl_ft_snake.c; claim brawl.snake.hold-walk) -------------------------------------------
// The walk of the hold statuses is the ordinary walk's (RA-Float 4 the speed as a share of the maximum, 5 the animation rate)
// with IC 3069 for the maximum (times IC 3453 in the second), IC 3067 / 3068 for its start and acceleration, and the
// ItemLegs motions {fast, middle, slow}: forward {339, 338, 337}, back {344, 343, 342} (data 0x80ad9130 / 0x80ad913c).
static const s32 kShootWalkF[3] = { 339, 338, 337 }, kShootWalkB[3] = { 344, 343, 342 };

// RA-Basic 2 (0x123) the forward walk, 3 (0x125) the back; false: not a walk of the set
bool brawl_shoot_walk_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    bool fwd = status == x->ra_int[2], back = status == x->ra_int[3];
    if (!fwd && !back) return false;
    f32 max = icf(w, e, 3069) * (back ? icf(w, e, 3453) : 1.0F);
    init_walk_speed(w, e, kWalkMotions[0], 4, 5, max, 1.0F);
    init_walk_motion(w, e, back ? kShootWalkB : kShootWalkF, 1.0F);
    return true;
}

bool brawl_shoot_walk_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    bool fwd = status == x->ra_int[2], back = status == x->ra_int[3];
    if (!fwd && !back) return false;
    f32 max = icf(w, e, 3069) * (back ? icf(w, e, 3453) : 1.0F);
    calc_walk_speed(w, e, 4, max, icf(w, e, 3067), icf(w, e, 3068), icf(w, e, 3118), 1.0F);
    set_walk_motion(w, e, back ? kShootWalkB : kShootWalkF, 1.0F);
    return true;
}

// --- Donkey Kong's cargo walk (ref: ftDonkeyStatusUniqProcessShoulderWalk::initStatus 0x81097388 / execStatus 0x81097418) ------------
// The ordinary walk's speed and motion pick (RA-Float 4 / 5, IC 3003 / 3001 / 3002 / 3118), initWalkSpeed on his motion 474 and the
// ItemLegs-like table {474, 473, 472} (data 0x8109cac8: fast, middle, slow).
static const s32 kCargoWalk[3] = { 474, 473, 472 };

static const s32 kLiftWalk[3] = { 465, 464, 463 };   // the heavy-item carry's (SuperLiftWalk, data 0x8109cab0)

// The same walk util for a fighter's own walk (Kirby's mouthful: the motions {485, 484, 483} at data 0x81090ce8, the maximum IC 3003, the speed
// scale IC 4002 x his scale): initWalkSpeed + initWalkMotion, and each frame calcWalkSpeed + setWalkMotion
void brawl_walk_util_init(World *w, Entity *e, const s32 tab[3], f32 mul)
{
    init_walk_speed(w, e, tab[0], 4, 5, icf(w, e, 3003), mul);
    init_walk_motion(w, e, tab, mul);
}

void brawl_walk_util_exec(World *w, Entity *e, const s32 tab[3], f32 mul)
{
    calc_walk_speed(w, e, 4, icf(w, e, 3003), icf(w, e, 3001), icf(w, e, 3002), icf(w, e, 3118), mul);
    set_walk_motion(w, e, tab, mul);
}

void brawl_cargo_walk_init(World *w, Entity *e, bool heavy_item)
{
    const s32 *tab = heavy_item ? kLiftWalk : kCargoWalk;
    init_walk_speed(w, e, tab[0], 4, 5, icf(w, e, 3003), 1.0F);
    init_walk_motion(w, e, tab, 1.0F);
}

void brawl_cargo_walk_exec(World *w, Entity *e, bool heavy_item)
{
    calc_walk_speed(w, e, 4, icf(w, e, 3003), icf(w, e, 3001), icf(w, e, 3002), icf(w, e, 3118), 1.0F);
    set_walk_motion(w, e, heavy_item ? kLiftWalk : kCargoWalk, 1.0F);
}

// A fighter's own walk on a table of three walk motions (fast, middle, slow) at a speed scale: King Dedede's walk with a swallowed fighter in his mouth
// (initWalkSpeed(485, ..., IC 3003, posture scale x IC 4002) and initWalkMotion(table {485, 484, 483}, ...))
void brawl_walk_init_tab(World *w, Entity *e, const s32 tab[3], f32 mul)
{
    init_walk_speed(w, e, tab[0], 4, 5, icf(w, e, 3003), mul);
    init_walk_motion(w, e, tab, mul);
}

void brawl_walk_exec_tab(World *w, Entity *e, const s32 tab[3], f32 mul)
{
    calc_walk_speed(w, e, 4, icf(w, e, 3003), icf(w, e, 3001), icf(w, e, 3002), icf(w, e, 3118), mul);
    set_walk_motion(w, e, tab, mul);
}

// --- the uniq processes --------------------------------------------------------------------------------------

static void run_set_rate(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 r = sm_absf(x->ra_float[5]) * x->ra_float[7];
    f32 m = icf(w, e, 3132);
    x->rate = r > m ? m : r;
}

// --- the glide (ref: ftStatusUniqProcessGlide, 0x80872908..0x80873438; Meta Knight's after Shuttle Loop) ----------

#define BST_GLIDE 0x85
static f32 gl(const World *w, const Entity *e, u32 off) { return brawl_char(w, e)->glide[off / 4]; }
static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// initStatus: the stop energy (mode 22) at the start speed (+0x14) along the facing, RA-Float 5 that speed, RA-Float 6
// the fall (minus the summed speed's y), the rest off; the Glide_Direction motion held at frame 90 (its frame is the
// angle: 90 - angle). The wings' partial animation (+0x50, Motion.addPartialAnimChr) isn't played: Meta Knight's hurt
// parts match without it (tests/brawl/sp_metaknight_shuttle). Claim brawl.glide.
static void glide_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2] = { 0.0F, 0.0F };   // the main energies' speed (getSumSpeed(1))
    for (int i = 0; i <= BRAWL_KE_STOP; i++)
        if (en_on(x, i)) s[0] += x->en[i].speed[0], s[1] += x->en[i].speed[1];
    x->ra_float[5] = gl(w, e, 0x14);
    x->ra_float[6] = -s[1];
    brawl_energy_reset(e, BRAWL_KE_STOP, 22, gl(w, e, 0x14) * lr(e), 0.0F, 0.0F);
    static const int kOff[3] = { BRAWL_KE_CONTROL, BRAWL_KE_MOTION, BRAWL_KE_GRAVITY };
    for (int i = 0; i < 3; i++) {
        BrawlEnergy *en = &x->en[kOff[i]];
        en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
        x->en_on &= ~(1u << kOff[i]);
    }
    brawl_change_motion(w, e, 0x3A, 90.0F, 0.0F);
}

// execStatus: the stick turns the glide's angle (RA-Float 4, within +4..+0; its turn speed RA-Float 7 within +0x48)
// toward the nose's side (up from +0x40, down -+0x44 past the dead zone +0x3C); gliding (RA-Bit 16 off) the speed
// (RA-Float 5) loses +0x18 per 90 degrees of climb (0.01 more against a wall, RA-Bit 19), gains +0x34 diving past
// +0x30; the way is the angle, less the fall (RA-Float 6, +0x24 a frame up to +0x28), at most +0x1C; below +0x20 (or
// no speed) it stalls (RA-Bit 16): falling with the air's gravity and drift until the nose is down past +0x2C and
// the speed is back over +0x20
static void glide_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 ang = x->ra_float[4], turn = x->ra_float[7];
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 sdeg = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sy, sx)) * 57.29578F;
    f32 f28 = lr(e) > 0.0F ? sdeg : (sdeg > 0.0F ? 180.0F : -180.0F) - sdeg;
    f32 m2 = sx * sx + sy * sy, mag = m2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(m2);
    f32 na = ang, lim = gl(w, e, 0x48);
    if (mag > gl(w, e, 0x3C)) {
        f32 f4 = f28 >= 0.0F ? (f28 < 45.0F ? -gl(w, e, 0x44) : gl(w, e, 0x40)) : (f28 < -135.0F ? gl(w, e, 0x40) : -gl(w, e, 0x44));
        f32 d = f4 * ((mag - gl(w, e, 0x3C)) / (1.0F - gl(w, e, 0x3C)));
        f32 base = turn * d < 0.0F ? 0.0F : turn;
        x->ra_float[7] = clampf(base + d, -lim, lim);
        na = ang + x->ra_float[7];
    } else if (ra_bit(x, 16)) {
        f32 base = turn < 0.0F ? 0.0F : turn;
        x->ra_float[7] = clampf(base + gl(w, e, 0x4C), -lim, lim);
        na = ang + x->ra_float[7];
    }
    na = clampf(na, gl(w, e, 0x04), gl(w, e, 0x00));
    if (!ra_bit(x, 16)) {
        f32 spd = x->ra_float[5] - gl(w, e, 0x18) * (na / 90.0F);
        if (ra_bit(x, 19)) spd -= 0.01F;
        if (spd < 0.0F) spd = 0.0F;
        if (ra_bit(x, 18)) {
            if (na > 0.0F) ra_off(x, 18);
        } else if (na < gl(w, e, 0x30)) {
            spd += gl(w, e, 0x34) * ((gl(w, e, 0x30) - na) / (gl(w, e, 0x30) - gl(w, e, 0x04)));
        }
        f32 s, c;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(0.017453292F * (na * lr(e))), &s, &c);
        f32 vx0 = lr(e) * spd;
        f32 vx = vx0 * c, vy = vx0 * s;
        x->ra_float[6] = clampf(x->ra_float[6] + gl(w, e, 0x24), -gl(w, e, 0x28), gl(w, e, 0x28));
        vy -= x->ra_float[6];
        f32 q = vx * vx + vy * vy, n = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
        if (n > gl(w, e, 0x1C)) {
            f32 k = gl(w, e, 0x1C) / n;
            vx *= k, vy *= k;
        }
        if (!(n >= gl(w, e, 0x20)) || spd <= 0.0F) {
            ra_on(x, 16);
            x->ra_float[7] = 0.0F;
        }
        st->speed[0] = vx, st->speed[1] = vy;
        x->ra_float[5] = spd;
    } else {
        // stalled: the air's drift brake on x, gravity on y (soKineticUtility::brakeSpeed with (0, -IC 3023),
        // stable (IC 3029, none), brake (IC 3030, 0)), the fall at most the terminal speed
        st->speed[0] += brake_accel(st->speed[0], 0.0F, icf(w, e, 3029), icf(w, e, 3030));
        st->speed[1] -= icf(w, e, 3023);
        if (st->speed[1] < -icf(w, e, 3024)) st->speed[1] = -icf(w, e, 3024);
        if (na < gl(w, e, 0x2C)) {
            f32 q = st->speed[0] * st->speed[0] + st->speed[1] * st->speed[1], n = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
            if (n > gl(w, e, 0x20)) {
                x->ra_float[5] = n;
                ra_off(x, 16);
            }
        }
    }
    brawl_set_motion_frame(w, e, 90.0F - na);
    x->rate = 0.0F;
    x->ra_float[4] = na;
}

// --- mechanic rules (research/rules/knobs.md): Brawl's hooks for rule.* knobs that change control flow ---------------------------

// An aerial's landing lag (frames) after rule.landing.lag_mul and the L-cancel. Brawl has no L-cancel; with rule.lcancel.window set
// it gains Melee's: a press of the guard button (L, R or Z: button slot 3) fewer than `window` frames before the landing divides
// the lag, truncated, never below 1 frame (ref: melee src/melee/ft/kinds/ftCommon/ftCo_LandingAir.c:ftCo_LandingAir_EnterWithLag:
// frames since the L/R press < p_ftCommonData->xE4 (7) -> lag / xE8 (2); claim brawl.rule.lcancel). The press counter is the
// controller's own (BrawlPad.count[3][1], frames since the guard button was pressed), so the rule keeps no state.
static f32 rule_landing_lag(World *w, Entity *e, f32 total)
{
    f32 mul = brawl_rule_f(w, SM_P_RULE_LANDING_LAG_MUL);
    if (mul != 1.0F) total = total * mul;
    s32 win = brawl_rule_i(w, SM_P_RULE_LCANCEL_WINDOW, 0);
    if (win > 0 && (s32)brawl_ext(e)->pad.count[3][1] < win) {
        f32 lm = brawl_rule_f(w, SM_P_RULE_LCANCEL_LAG_MUL);
        if (lm < 0.0F) lm = 0.5F;   // (the game's own: Brawl has none, so Melee's 1/2)
        s32 il = (s32)(total * lm);
        total = (f32)(il < 1 ? 1 : il);
    }
    return total > 0.0F ? total : 1.0F;
}

// rule.airdodge.mode 2 (research/rules/knobs.md): Melee's directional air dodge in Brawl. Brawl's Escape_Air keeps the fighter's
// momentum and its fall; Melee's replaces the speed by escapeair_force (3.1) along the stick's angle (none inside the dead zone),
// decayed by escapeair_decay (0.9) each frame while the dodge slides, then falls helpless (FallSpecial) and lands in
// LandingFallSpecial with x344 (10) frames of lag: a dodge into the floor is a wavedash (ref: melee src/melee/ft/kinds/ftCommon/
// ftCo_EscapeAir.c: ftCo_80099A9C, ftCo_EscapeAir_Phys, ftCo_EscapeAir_Coll; the numbers are PlCo's, claim brawl.rule.airdodge-melee).
// Melee ends the slide when the fighter's script says (cmd_var 0); with no Melee script here it lasts RULE_AD_SLIDE frames, the
// length Project M fixes for every fighter (Project+/AirDodge.asm, RA-Basic 1 = 28). The dodge's speed rides the stop energy
// (mode 0: no brake of its own); gravity and drift are off while it slides and take the speed that is left when it ends.
enum { RULE_AD_SLIDE = 28 };
#define RULE_AD_FORCE 3.1F
#define RULE_AD_DECAY 0.9F
#define RULE_AD_DEADZONE 0.2875F   // (Brawl's own stick dead zone, raw 23: Melee's escapeair_deadzone is its data's)

static s32 rule_airdodge_lag(World *w) { return brawl_rule_i(w, SM_P_RULE_AIRDODGE_LAND_LAG, 10); }

static void airdodge_early(World *w, Entity *e);

void brawl_rule_airdodge_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1], vx = 0.0F, vy = 0.0F;
    if (!(sm_absf(sx) < RULE_AD_DEADZONE && sm_absf(sy) < RULE_AD_DEADZONE)) {
        f32 sn, cs;
        brawl_sincos_fidx(brawl_atan2_fidx(sy, sx), &sn, &cs);
        vx = RULE_AD_FORCE * cs;
        vy = RULE_AD_FORCE * sn;
    }
    for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    energy_clear(&x->en[BRAWL_KE_STOP], 0, vx, vy);
    x->en_on &= ~((1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_CONTROL));
    enable(x, BRAWL_KE_STOP);
    x->rule_airdodge = 1;
    x->la_float[0] = (f32)rule_airdodge_lag(w);   // (its landing: brawl_rule_status_redirect)
    if (no_physics_delay(w)) airdodge_early(w, e);
}

// The slide's end: what speed is left goes to the drift (x) and the fall (y), which come back on.
static void rule_airdodge_end(BrawlExt *x)
{
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    x->en[BRAWL_KE_CONTROL].speed[0] = st->speed[0];
    x->en[BRAWL_KE_GRAVITY].speed[1] = st->speed[1];
    st->speed[0] = st->speed[1] = 0.0F;
    x->en_on |= (1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_CONTROL);
    x->en_on &= ~(1u << BRAWL_KE_STOP);
    x->rule_airdodge = 255;
}

void brawl_rule_airdodge_exec(World *w, Entity *e)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (x->rule_airdodge == 0 || x->rule_airdodge == 255) return;
    if (x->rule_airdodge++ >= RULE_AD_SLIDE) {
        rule_airdodge_end(x);
        return;
    }
    x->en[BRAWL_KE_STOP].speed[0] *= RULE_AD_DECAY;
    x->en[BRAWL_KE_STOP].speed[1] *= RULE_AD_DECAY;
}

// rule.physics.delay 0 with the directional air dodge (research/brawl/physics_delay.md): the dodge starts in the transition check,
// after this tick's move, so in Brawl's order its speed first moves the fighter on the next tick. With the rule at 0 the fighter
// moves by the speed the dodge set from where this tick began, replacing this tick's move, and then the slide's frame runs (its
// decay and its count), as Project+'s "Air Dodges Calculate One Frame Earlier" (ftStatusUniqProcessEscape::initStatus+0xD8, which
// ends by calling execStatus) does. A move that would cross a floor (a dodge down into the stage: the wavedash) stops on it and the
// next tick's map correction lands the fighter, so no frame is drawn inside the stage (Project+ tests the move with rays of its own;
// its widened item-catch box for the first frame is not taken). Claim brawl.rule.no-delay-airdodge.
static void airdodge_early(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    const Vec3 from = e->posture.pos_prev;
    e->posture.pos.x = from.x + st->speed[0];
    e->posture.pos.y = from.y + st->speed[1];
    if (st->speed[1] < 0.0F && world_stage(w)) {
        const f32 bot = e->coll.diamond.bottom;
        f32 d, up;
        s32 line = env_floor_below(w, (Vec2){ from.x, from.y + bot }, &d);
        if (line >= 0 && env_floor_project(w, line, (Vec2){ e->posture.pos.x, e->posture.pos.y + bot }, &up, NULL, NULL) && up > 0.0F)
            e->posture.pos.y += up;
    }
    brawl_rule_airdodge_exec(w, e);
}

// Called by brawl_change_status for every common status change (a rule that turns one status into another; the sentinels: none).
s32 brawl_rule_status_redirect(World *w, Entity *e, s32 from, s32 to)
{
    BrawlExt *x = brawl_ext(e);
    if (from != BST_ESCAPE_AIR || !x->rule_airdodge) return to;
    if (x->rule_airdodge != 255) rule_airdodge_end(x);   // (a landing mid-slide keeps the slide's speed: the wavedash)
    x->rule_airdodge = 0;
    if (to == BST_FALL || to == BST_FALL_AERIAL) {
        x->la_float[0] = (f32)rule_airdodge_lag(w);
        return BST_FALL_SPECIAL;   // (Melee: FallSpecial, helpless)
    }
    if (to == BST_LANDING || to == BST_LANDING_LIGHT) {
        x->la_float[0] = (f32)rule_airdodge_lag(w);
        return BST_LANDING_FALL_SPECIAL;   // (Melee: LandingFallSpecial with x344 frames)
    }
    return to;
}

static void uniq_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == BST_ESCAPE_AIR && brawl_rule_i(w, SM_P_RULE_AIRDODGE_MODE, 0) == 2) brawl_rule_airdodge_init(w, e);
    if (status >= BST_PASSIVE && status <= BST_DETACH_WALL_JUMP) brawl_wall_init(w, e, status);   // (ftStatusUniqProcessPassive)
    switch (status) {
    case 0x97:   // Item_Pickup_Heavy: its action script changes no subaction (HeavyGet 251 plays: the probe's sp_items_bike_pick, Mario's motion kind 251 from the first frame; claim brawl.item.heavy)
        brawl_change_motion(w, e, 251, 0.0F, 1.0F);
        break;
    case BST_ESCAPE_AIR:   // ref: ftStatusUniqProcessEscape::initStatus (0x80884F00): out of a launch (Damage_Fly .. Damage_Fly_Reflect_U, the
        // barrel) RA-Bits 18 and 19, out of Damage_Fall 18: the air dodge's script then takes a landing inside the tech window as Passive /
        // Passive_Stand (and a wall as the wall techs). The probe: misc_tech_ground_fall, Fox's dodge out of a tumble lands in Passive. Claim brawl.tech.escape-air
        if ((x->prev_status >= 0x45 && x->prev_status <= 0x48) || x->prev_status == 0xC0) { ra_on(x, 18); ra_on(x, 19); }
        else if (x->prev_status == 0x49) ra_on(x, 18);
        break;
    case 0x7C:   // Ottoto (ref: ftStatusUniqProcessOttotto::initStatus): put back from the edge (brawl_env.c)
        brawl_ottotto_recover(w, e);
        break;
    case BST_WALK:   // ref: ftStatusUniqProcessWalk::initStatus
        init_walk_speed(w, e, kWalkMotions[0], 4, 5, icf(w, e, 3003), 1.0F);
        init_walk_motion(w, e, kWalkMotions, 1.0F);
        break;
    case BST_RUN:   // ref: ftStatusUniqProcessRun::initStatus
        brawl_change_kinetic(w, e, 14);
        init_walk_speed(w, e, 15, 5, 7, icf(w, e, 3008), 1.0F);
        run_set_rate(w, e);
        break;
    case BST_RUN_BRAKE: case BST_TURN_RUN_BRAKE:   // ref: ftStatusUniqProcessRunBrake::initStatus
        x->ra_float[6] = icf(w, e, 3009);
        ra_on(x, 18);
        break;
    case BST_TURN: case BST_TURN_DASH:   // ref: ftStatusUniqProcessTurn::initStatus
        if (status == BST_TURN_DASH) {
            x->ra_float[5] = 0.0F;
            ra_on(x, 16);
        } else {
            x->ra_float[5] = icf(w, e, 3039);
            ra_off(x, 16);
        }
        ra_off(x, 18);
        x->ra_float[4] = lr(e);
        e->posture.facing = -e->posture.facing;
        break;
    case BST_TURN_RUN:   // ref: ftStatusUniqProcessTurnRun::initStatus
        x->ra_float[5] = lr(e);
        ra_off(x, 17);
        x->ra_float[4] = icf(w, e, 3131);
        ra_off(x, 16);
        break;
    case BST_JUMP_SQUAT: {   // ref: ftStatusUniqProcessJumpSquat::initStatus
        f32 frames = (f32)ici(w, e, 23002);
        f32 rate = frames > 0.0F ? brawl_motion_end(w, e, 20) / frames : 1.0F;
        if (rate < 1.0F) rate += 0.001F;
        brawl_change_motion(w, e, 20, 0.0F, rate);
        break;
    }
    case BST_FALL: case BST_FALL_AERIAL: case 0x10:   // ref: ftStatusUniqProcessFall::initStatus
        // the lean motions: forward in RA-Basic 0, back in RA-Basic 1 (FallF/B, FallAerialF/B,
        // FallSpecialF/B), the one playing in RA-Basic 2
        if (status == 0x10) brawl_gfx_common_flash(w, e, 24);   // the helpless start's flash (the probe: reqCommon 24 from this initStatus)
        x->ra_int[0] = status == BST_FALL ? 33 : status == BST_FALL_AERIAL ? 36 : 39;
        x->ra_int[1] = x->ra_int[0] + 1;
        x->ra_int[2] = -1;
        x->ra_float[4] = 0.0F;
        if (x->prev_status == BST_WALK || x->prev_status == BST_DASH || x->prev_status == BST_RUN) ra_on(x, 16);
        // LA-Float 1 (Fall_X_Accel_Mul, an up special's exit sets it) scales the drift's top speed
        // (ref: ftStatusUniqProcessFall::initStatus 0x80871AD4: mulXSpeedMax; claim brawl.fall.x-mul)
        if (x->la_float[1] != 1.0F) x->en[BRAWL_KE_CONTROL].stable[0] *= x->la_float[1];
        break;
    case 0x2B: case 0x2E: case 0x31: case 0xA2:   // the smash attacks' Hold (ref: ftStatusUniqProcessSmashAttack::initStatus: reqCommon 25, the
        // charging body pulse; probe hits_*_fsmash holds; claim brawl.fx.smash-hold-flash)
        brawl_gfx_common_flash(w, e, 25);
        break;
    case 0x0D:   // Jump_Aerial_Multi (ref: ftStatusUniqProcessFly::initStatus 0x80872774): the stick back past IC 3121
                 // turns the fighter round on the multi-jump block's table (claim brawl.jump.multi)
        if (x->pad.stick[0] * lr(e) < icf(w, e, 3121) && brawl_char(w, e)->mj_nturn) brawl_turn_set(e, 1);
        break;
    case 0x4A: {   // Down (ref: ftStatusUniqProcessDown::initStatus 0x80878C08): face up (ftUtil::isBodyUp 0x8089E17C:
                   // the middle of nodes 306 and 307 behind node 301 along the facing, as the last pose had them) plays
                   // DownBoundU (170) with RA-Bit 25, else DownBoundD (179); the script plays RA-Basic 8 (claim
                   // brawl.down.body-up)
        bool up = brawl_body_up(w, e);
        if (up) ra_on(x, 25);
        else x->ra_bit[0] &= ~(1u << 25);
        x->ra_int[8] = up ? 170 : 179;
        break;
    }
    case BST_SQUAT:   // ref: ftStatusUniqProcessSquat::initStatus
        x->ra_int[0] = -1;
        break;
    case BST_SQUAT_F: case BST_SQUAT_B:
        squat_walk_init(w, e);
        break;
    case BST_GLIDE:
        glide_init(w, e);
        break;
    case BST_LANDING: {   // ref: ftStatusUniqProcessLanding::initStatus (landing lag override LA-Float 0)
        f32 lag = x->la_float[0];
        f32 rate = lag != 0.0F ? brawl_motion_end(w, e, 50) / lag : 1.0F;
        brawl_change_motion(w, e, 50, 0.0F, rate);
        break;
    }
    case BST_LANDING_ATTACK_AIR: {   // ref: ftStatusUniqProcessLanding::initStatus (0x80874418)
        // the aerial's motion kind is RA-Basic 0 (AttackAir's script sets it; the status data keeps it), its
        // landing motion 5 after it (LandingAirN..Lw), played over the aerial's landing lag (IC 2977 + the
        // aerial's motion kind: Landing_Attack_Air_Frame_N..Lw, IC 3075..3079) scaled by 1 + IC 3232 (claim
        // brawl.landing.attack-air)
        s32 k = x->ra_int[0];
        f32 lag = icf(w, e, 2977 + k), rate = 1.0F;
        if (lag != 0.0F) {
            f32 total = lag + lag * icf(w, e, 3232);
            total = rule_landing_lag(w, e, total);   // (rule.landing.lag_mul / rule.lcancel.*: Brawl's own total unless a pack moves them)
            rate = brawl_motion_end(w, e, k + 5) / total;
        }
        brawl_change_motion(w, e, k + 5, 0.0F, rate);
        break;
    }
    case BST_LANDING_FALL_SPECIAL: {   // Landing_Fall_Special: its motion at the landing lag's rate (LA-Float 0, else the
        // motion's own length), as Landing (approximate specials; brawl_special.c)
        f32 lag = x->la_float[0];
        brawl_change_motion(w, e, 51, 0.0F, lag > 0.0F ? brawl_motion_end(w, e, 51) / lag : 1.0F);
        break;
    }
    default:
        if (!brawl_damage_init(w, e, status) && !brawl_guard_init(w, e, status) && !brawl_cliff_init(w, e, status))
            brawl_grab_init(w, e, status);
        break;
    }
}

void brawl_status_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    // ref: ftStatusUniqProcessSmashAttack::exitStatus (0x808740E4): leaving a smash's Hold into the smash itself keeps the charge
    // (the motion's frame over its end) in RA-Float 0 with RA-Bit 3; any other way into it clears them
    if (next == 0x2C || next == 0x2F || next == 0x32 || next == 0xA1) {
        bool from_hold = status == 0x2B || status == 0x2E || status == 0x31 || status == 0xA2;
        x->ra_float[0] = from_hold && x->end > 0.0F ? x->frame / x->end : 0.0F;
        if (from_hold) ra_on(x, 3); else ra_off(x, 3);
    }
    switch (status) {
    case BST_ATTACK_AIR:   // ref: ftStatusUniqProcessAttackAir::exitStatus (0x80874328): with RA-Bit 31, landing
        // (Landing, Landing_Light, Landing_Attack_Air) clears every energy's speed (soKineticModuleImpl::clearSpeedAll)
        if (ra_bit(x, 31) && next >= BST_LANDING && next <= BST_LANDING_ATTACK_AIR)
            for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        break;
    case BST_LANDING: case BST_LANDING_LIGHT: case BST_LANDING_ATTACK_AIR: case BST_LANDING_FALL_SPECIAL:
        // ref: ftStatusUniqProcessLanding::exitStatus (0x808748E0): the special landing lag and the no-cancel bit go
        x->la_float[0] = 0.0F;
        x->la_bit[0] &= ~(1u << 3);
        break;
    case BST_DASH: {   // ref: ftStatusUniqProcessDash::exitStatus (the next status is already set)
        if (next == BST_RUN || next == BST_JUMP_SQUAT || next == 38 || next == 137 || next == 140) break;
        if (e->situation != SM_GROUND) break;
        // rule.dash.keep_speed 1 (research/rules/knobs.md, PB-W-PML-DRAG): the dash's speed carries into the next status, as Melee's does
        // (ref: melee src/melee/ft/kinds/ftCommon/ftCo_Dash.c: no cut on leaving it); Brawl keeps IC 3125 (0.3) of it
        if (brawl_rule_i(w, SM_P_RULE_DASH_KEEP_SPEED, 0) == 1) break;
        x->en[BRAWL_KE_CONTROL].speed[0] *= icf(w, e, 3125);
        break;
    }
    case BST_TURN_RUN:   // ref: ftStatusUniqProcessTurnRun::exitStatus
        if (next == 56) e->posture.facing = x->ra_float[5] < 0.0F ? -1 : 1;
        break;
    case BST_ENTRY:
        ra_off(x, 13);
        brawl_special_exit_common(w, e, status, next);   // (the Ice Climbers' Nana: the sub's branch of ftPopoStatusUniqProcessEntry::exitStatus)
        break;
    case BST_FALL: case BST_FALL_AERIAL: case 0x10:   // ref: ftStatusUniqProcessFall::exitStatus (0x808720E8)
        x->la_float[1] = 1.0F;
        break;
    default:
        brawl_special_exit_common(w, e, status, next);
        if (status >= BST_PASSIVE && status <= BST_DETACH_WALL_JUMP) brawl_wall_exit(w, e, status, next);
        if (!brawl_damage_exit(w, e, status, next) && !brawl_guard_exit(w, e, status, next) &&
            !brawl_cliff_exit(w, e, status, next) && !brawl_special_exit(w, e, status, next))
            brawl_grab_exit(w, e, status, next);
        break;
    }
}

// ref: ftStatusUniqProcessDamageFall::setEnableTransition (0x808721F4), called by its initStatus and every execFixPos: once the no-action time
// (RA-Basic 0, the Flame Choke drop's IC 23170) is out, and unless knocked out (LA-Bit 24) or already done (RA-Bit 16), the air groups
// special (11), item throw (12), escape (14), attack (15), wall jump (17) and aerial jump (18) come on: a tumbling fighter can act (the probe:
// Nana jumps out of Damage_Fall, sp_popo_nana_stray tick 366; claim brawl.damage.fall-actions). Nothing turned them on before.
void brawl_damage_fall_enable(BrawlExt *x)
{
    if (ra_bit(x, 16) || ((x->la_bit[0] >> 24) & 1) || x->ra_int[0] > 0) return;
    x->groups |= (1u << 11) | (1u << 12) | (1u << 14) | (1u << 15) | (1u << 17) | (1u << 18);
    ra_on(x, 16);
}

void brawl_status_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    if (x->status == BST_DAMAGE_FALL) brawl_damage_fall_enable(x);
    if (x->status < 0x112) brawl_special_exec_common(w, e, x->status);   // (a ported fighter's override of a common status's execStatus)
    // The air Item_Throw is not left by a landing for any fighter (the probe: Mario throws a banana in a jump and lands at state frame 26 of it, still in 0x9B; Peach's
    // turnip likewise, brawl.peach.throw-landing): the landing group (9) does not take it. Claim brawl.item.throw-landing
    if (x->status == 0x9B) x->groups &= ~(1u << 9);
    if (x->rule_airdodge) brawl_rule_airdodge_exec(w, e);   // (rule.airdodge.mode 2's slide; 0 without the rule)
    switch (x->status) {
    case BST_GLIDE:
        glide_exec(w, e);
        break;
    case 0x7C: case 0x7D:   // ref: ftStatusUniqProcessOttotto::execStatus: RA-Basic 0 counts the frames
        x->ra_int[0]++;
        break;
    case BST_WALK:   // ref: ftStatusUniqProcessWalk::execStatus
        calc_walk_speed(w, e, 4, icf(w, e, 3003), icf(w, e, 3001), icf(w, e, 3002), icf(w, e, 3118), 1.0F);
        set_walk_motion(w, e, kWalkMotions, 1.0F);
        break;
    case 0x9A: {   // Item_Lift_Walk (ref: ftStatusUniqProcessItemLift::execStatus 0x808855EC; ftUtil::getStickXRate 0x8089EDA4): the stick's x past
                   // IC 3447, as a share of the rest of its range (1 at a still stick, at least 0.1), is RA-Float 4 (the control energy's mode 13 reads it)
                   // and the motion rate, times getItemLiftMotionRateMul (1 for a fighter of its own size). Claim brawl.item.heavy-walk
        f32 th = icf(w, e, 3447), ax = sm_absf(x->pad.stick[0]);
        f32 r = ax < th ? 0.0F : (ax - th) / (1.0F - th);
        if (r <= 0.0F) r = 1.0F;
        if (r < 0.1F) r = 0.1F;
        x->ra_float[4] = r;
        x->rate = r;
        break;
    }
    case BST_DASH: {   // ref: ftStatusUniqProcessDash::execStatus
        s32 n = ++x->ra_int[0];
        if (!ra_bit(x, 16) && (f32)n > icf(w, e, 3123)) ra_on(x, 16);
        if (!ra_bit(x, 17) && (f32)n > icf(w, e, 3124)) ra_on(x, 17);
        ra_on(x, 19);
        break;
    }
    case BST_RUN:   // ref: ftStatusUniqProcessRun::execStatus
        calc_walk_speed(w, e, 5, icf(w, e, 3008), icf(w, e, 3006), icf(w, e, 3007), icf(w, e, 3127), 1.0F);
        run_set_rate(w, e);
        if (x->ra_float[4] > 0.0F) x->ra_float[4] -= 1.0F;
        break;
    case BST_RUN_BRAKE: case BST_TURN_RUN_BRAKE:   // ref: ftStatusUniqProcessRunBrake::execStatus
        if (ra_bit(x, 16)) {
            f32 lim = icf(w, e, 3129) * icf(w, e, 3008);
            sum_speed_own(x, s);
            if (!ra_bit(x, 17)) {
                if (sm_absf(s[0]) > lim) {
                    x->rate = 0.0F;
                    ra_on(x, 17);
                }
            } else if (sm_absf(s[0]) <= lim) {
                x->rate = 1.0F;
                ra_off(x, 16);
            }
        }
        if (!ra_bit(x, 19) && x->ra_int[0] > ici(w, e, 23034)) ra_on(x, 19);
        if (x->ra_float[6] > 0.0F) x->ra_float[6] -= 1.0F;
        break;
    case BST_TURN: case BST_TURN_DASH:   // ref: ftStatusUniqProcessTurn::execStatus
        ra_off(x, 17);
        if (x->ra_float[5] > 0.0F) {
            x->ra_float[5] -= 1.0F;
        } else if (!ra_bit(x, 18)) {
            ra_on(x, 18);
            ra_on(x, 17);
        }
        if (x->pad.stick[0] * -x->ra_float[4] >= icf(w, e, 3122) && (s32)x->pad.flick[0] < ici(w, e, 23031)) ra_on(x, 16);
        break;
    case BST_TURN_RUN:   // ref: ftStatusUniqProcessTurnRun::execStatus
        if (ra_bit(x, 16)) {
            if (!ra_bit(x, 17)) {
                x->rate = 0.0F;
                ra_on(x, 17);
            } else {
                sum_speed_own(x, s);
                if (x->ra_float[5] * s[0] <= 0.0F) {
                    x->rate = 1.0F;
                    ra_off(x, 16);
                }
            }
        }
        break;
    case BST_FALL: case BST_FALL_AERIAL: case 0x10: {   // ref: ftStatusUniqProcessFall::execStatus (0x80871db8)
        // the lean toward the stick: RA-Float 4 follows it by IC 3146, and past IC 3147 the forward or
        // back lean motion plays as the 2nd animation (soMotionModuleImpl::add2ndAnimChr at the fall's
        // frame, looping) with weight |RA-Float 4|, the fall 1 - |RA-Float 4| (setWeightRate)
        f32 r = x->ra_float[4] + (x->pad.stick[0] - x->ra_float[4]) * icf(w, e, 3146);
        x->ra_float[4] = r;
        f32 a = sm_absf(r);
        if (a < icf(w, e, 3147)) {
            x->motion2 = -1;
            x->weight_rate = 1.0F - x->weight;
            x->ra_int[2] = -1;
        } else {
            s32 m = r * lr(e) > 0.0F ? x->ra_int[0] : x->ra_int[1];
            if (m != x->ra_int[2]) {
                x->motion2 = m;
                x->frame2 = x->frame;
                x->rate2 = 1.0F;
                x->end2 = brawl_motion_end(w, e, m);
                x->loop2 = 1;
                x->ra_int[2] = m;
            }
            x->weight_rate = 1.0F - a - x->weight;
        }
        if (ra_bit(x, 16)) x->ra_int[3]++;
        break;
    }
    case BST_SQUAT_F: case BST_SQUAT_B:
        squat_walk_exec(w, e);
        break;
    case BST_SQUAT: {   // ref: ftStatusUniqProcessSquat::execStatus (0x8087369c)
        // the drop through a platform: RA-Basic 0 (-1 from initStatus) counts down to 0, where the action's
        // term (02 01 Pass if RA-Basic 0 == 0 and on the ground) takes it; it is armed once, with IC 3189,
        // when the stick is down past IC 3187 within IC 23046 frames of its flick and the floor is a
        // drop-through one (soGroundModuleImpl::isPassableGround). Claim brawl.pass.squat.
        s32 v = x->ra_int[0];
        if (v > 0) x->ra_int[0] = v - 1;
        if (v == -1 && x->pad.stick[1] <= icf(w, e, 3187) && (s32)x->pad.flick[1] < ici(w, e, 23046) &&
            e->situation == SM_GROUND && (e->coll.floor_flags & SM_SURF_PASS))
            x->ra_int[0] = (s32)icf(w, e, 3189);
        break;
    }
    case BST_LANDING: case BST_LANDING_LIGHT: case BST_LANDING_ATTACK_AIR:
        // ref: ftStatusUniqProcessLanding::execStatus (0x808746B8): unless LA-Bit 3 (Disable_Landing_Cancel),
        // Landing and Landing_Light allow their interrupts (RA-Bit 16) from frame IC 3074 / 3073; Landing_Attack_Air
        // counts RA-Basic 2 up to the landing lag of its motion (IC 2972 + LandingAir's kind, truncated)
        if (x->la_bit[0] & (1u << 3)) break;
        if (x->status == BST_LANDING_ATTACK_AIR) {
            s32 n = ++x->ra_int[2];
            if (n >= (s32)icf(w, e, 2972 + x->motion)) ra_on(x, 16);
        } else {
            f32 f = icf(w, e, x->status == BST_LANDING ? 3074 : 3073);
            if (f != -1.0F && f <= x->frame) ra_on(x, 16);
        }
        break;
    default:
        if (!brawl_damage_exec(w, e, x->status) && !brawl_guard_exec(w, e, x->status) && !brawl_cliff_exec(w, e, x->status) &&
            !brawl_grab_exec(w, e, x->status))
            if (!brawl_special_exec(w, e, x->status)) brawl_sp_exec(w, e);
        break;
    }
}

// ref: ftUtil::isBodyUp (0x8089E17C, from the disassembly): the middle of nodes 306 and 307 behind node 301 along
// the facing, on the pose as the frame left it (claim brawl.down.body-up)
bool brawl_body_up(const World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    static Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    s16 a = brawl_node(c, 301), b = brawl_node(c, 306), d = brawl_node(c, 307);
    if (a < 0 || b < 0 || d < 0 || (u32)a >= nb || (u32)b >= nb || (u32)d >= nb) return true;
    return ((m[b].m[3][0] + m[d].m[3][0]) * 0.5F - m[a].m[3][0]) * (f32)e->posture.facing < 0.0F;
}

// --- the turn module ---------------------------------------------------------------------------------------
// ref: soTurnModuleImpl::set (0x8077416C), update (0x8077421C), isTurn, end (0x8077419C). A turn runs a table
// ({angles, count}) of y rotations, one per update: the reflector's (fighter +0x1CD30 -> +0x94: Fox's data, 4
// entries, 45, 90, 135, 180; claim brawl.turn.table) or a multi-jumper's (its block +0x14: Meta Knight's 8, 15 to
// 120; Fly's initStatus, claim brawl.jump.multi). The update that reads an angle of 90 or more turns the fighter's
// lr round (set's flag 1: both do), the model still drawn on the old facing (Posture's rotYLr) turned by the angle;
// the update that uses the last entry ends it: rotation 0, the model drawn on the new facing (updateRotYLr).
static const f32 kTurnTable[4] = { 45.0F, 90.0F, 135.0F, 180.0F };
// the Cape hit's (table 2): 8 steps in the common data (three copies at 0x80F9FC20.., fighter-independent; claim
// brawl.mario.cape-hit)
static const f32 kCapeTurnTable[8] = { 34.6F, 76.4F, 113.4F, 137.3F, 152.8F, 164.0F, 173.7F, 180.0F };

static const f32 *turn_table(const World *w, const Entity *e, u32 *n)
{
    const BrawlExt *x = brawl_cext(e);
    if (x->turn_tab == 2) {
        *n = SM_ARRAY_COUNT(kCapeTurnTable);
        return kCapeTurnTable;
    }
    if (x->turn_tab == 1) {
        const BrawlChar *c = brawl_char(w, e);
        *n = c->mj_nturn;
        return c->mj_turn;
    }
    *n = SM_ARRAY_COUNT(kTurnTable);
    return kTurnTable;
}

void brawl_turn_set(Entity *e, u8 table)
{
    BrawlExt *x = brawl_ext(e);
    x->turn_lr = (s8)e->posture.facing;
    x->turn_step = 1;   // set, no update yet
    x->turn_tab = table;
}

void brawl_turn_end(Entity *e) { brawl_ext(e)->turn_step = 0; }

void brawl_turn_update(const World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->turn_step) return;
    u32 n;
    const f32 *tab = turn_table(w, e, &n);
    u32 i = x->turn_step - 1u;   // the entry this update reads
    if (i < n && sm_absf(tab[i]) >= 90.0F && e->posture.facing == x->turn_lr)
        e->posture.facing = -e->posture.facing;   // (isRotYLrDifferentInnerLr: only once)
    x->turn_step++;
    if (x->turn_step - 1u >= n) {
        x->turn_step = 0;   // the end: rotation 0, rotYLr from lr
        x->turn_lr = (s8)e->posture.facing;
    }
}

f32 brawl_turn_angle(const World *w, const Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    if (x->turn_step < 2) return 0.0F;
    u32 n;
    const f32 *tab = turn_table(w, e, &n);
    return x->turn_step - 2u < n ? tab[x->turn_step - 2u] : 0.0F;
}

// The fix-position part of a uniq process, before the scripts run.
void brawl_status_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);

    // ref: ftStatusUniqProcessEntry::execFixPos — the entrance ends with its animation
    if (x->status == BST_ENTRY && x->motion_ended) x->pending_status = BST_WAIT;
    // ref: ftStatusUniqProcessOttotto::execFixPos (0x808990A4): Ottoto_Wait on the ground goes back to Wait once the edge is past 1.61
    // away, or within 3.5 after 120 frames (claim brawl.env.ottotto)
    if (x->status == 0x7D && e->situation == SM_GROUND && !brawl_ottotto(w, e, 1.61F) && (!brawl_ottotto(w, e, 3.5F) || x->ra_int[0] > 120))
        x->pending_status = BST_WAIT;
    // ref: ftStatusUniqProcessGlide::execFixPos (0x808733B4): RA-Bit 19 while the body touches a wall
    // (ftUtil::getAirGroundTouchInfo & 6)
    if (x->status == BST_GLIDE) {
        if (e->coll.lwall_line >= 0 || e->coll.rwall_line >= 0) ra_on(x, 19);
        else ra_off(x, 19);
    }
}

// --- entering a status -------------------------------------------------------------------------------------

// ref: soStatusModuleImpl::changeStatus — the observers' notifications (situation, kinetics from
// the status data), succeedStatusWork (the per-action work not kept by the status data's masks
// is cleared), then the uniq process's init.
void brawl_status_enter(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    u32 d[4] = { 0, 0, 0, 0 };
    if (status >= 0 && (u32)status < c->nactions && c->status_data) memcpy(d, c->status_data[status], sizeof d);
    u32 sit = d[3] >> 28;
    if (sit == 0) brawl_set_situation(w, e, SM_GROUND);
    else if (sit == 1) brawl_set_situation(w, e, SM_LEDGE);
    else if (sit == 2) brawl_set_situation(w, e, SM_AIR);
    x->sit_special = sit == 5 ? 5 : 0;   // 5: out of play (Dead, Standby)
    // ref: ftStatusUniqProcessSmashAttack::initStatus (0x80873F68): a charged smash's attacks hit with 1 + (IC 3162 - 1) x charge
    if ((status == 0x2C || status == 0x2F || status == 0x32 || status == 0xA1) && ra_bit(x, 3))
        x->atk_mul_status = 1.0F + (icf(w, e, 3162) - 1.0F) * x->ra_float[0];
    x->pin_on = 0;
    x->cling = 0;                       // (the Dive's cling is a status of its own, brawl_ft_captain.c)
    u32 ck = d[3] >> 24 & 0xF;
    if (ck != 7) x->correct = (u8)ck;    // Correct_Keep (7) keeps the last kind
    // ref: ftKineticTransactor::notifyEventChangeStatus (0x8086AD70): leaving a status whose ftStatusData word 1 has
    // bit 22 (AttackAir) clears the motion energy's speed before the kinetic change sums the energies (the probe: an
    // aerial's root motion, Mario's and Pikachu's bair, doesn't carry into Landing_Light / Landing_Attack_Air, which
    // lack the bit; claim brawl.ke.status-clear-motion)
    s32 ps = x->prev_status;
    if (ps >= 0 && (u32)ps < c->nactions && c->ft_status && (c->ft_status[ps][1] & (1u << 22)))
        x->en[BRAWL_KE_MOTION].speed[0] = x->en[BRAWL_KE_MOTION].speed[1] = 0.0F;
    change_kinetic(w, e, (s8)((d[3] >> 13) & 0xFF), true);
    // ref: soJostleModuleImpl::notifyEventChangeStatus (0x807CCFD0): the status takes part in the jostle (claim
    // brawl.jostle.status)
    x->j_status = (u8)((d[3] >> 1) & 1);
    // ref: Fighter::notifyEventChangeStatus (0x8083BDA0): LA-Bit 41 No_Dead_Up goes at every status change (the
    // uniq process's init may set it again: Throw_Kirby; claim brawl.ko.top)
    x->la_bit[1] &= ~(1u << (41 - 32));
    brawl_pshield_status_change(w, e);   // (Link's and Toon Link's LA-Bit 65: brawl_pshield.c)
    // ref: succeedStatusWork
    x->ra_bit[0] &= d[0];
    for (int i = 1; i < SM_ARRAY_COUNT(x->ra_bit); i++) x->ra_bit[i] = 0;
    for (int i = 0; i < SM_ARRAY_COUNT(x->ra_int); i++)
        if (i >= 32 || !((d[1] >> i) & 1)) x->ra_int[i] = 0;
    for (int i = 0; i < SM_ARRAY_COUNT(x->ra_float); i++)
        if (i >= 32 || !((d[2] >> i) & 1)) x->ra_float[i] = 0.0F;
    brawl_pow_mul_reset(w, e);
    uniq_init(w, e, status);
    brawl_sp_enter(w, e, status);
}

static const char *const kNames[0x1A] = {
    "Wait", "Walk", "Walk_Brake", "Dash", "Run", "Run_Brake", "Turn", "Turn_Dash", "Turn_Run", "Turn_Run_Brake",
    "Jump_Squat", "Jump", "Jump_Aerial", "Jump_Aerial_Multi", "Fall", "Fall_Aerial", "Fall_Special", "Squat",
    "Squat_Wait", "Squat_F", "Squat_B", "Squat_Rv", "Landing", "Landing_Light", "Landing_Attack_Air",
    "Landing_Fall_Special",
};

// The hit aspect's statuses (Fighter::Status::Kind, BrawlHeaders ft/fighter.h)
static const struct { s32 id; const char *name; } kHitNames[] = {
    { 0x1A, "Guard_On" }, { 0x1B, "Guard" }, { 0x1C, "Guard_Off" }, { 0x1D, "Guard_Damage" }, { 0x1E, "Escape" },
    { 0x22, "Rebound_Stop" }, { 0x23, "Rebound" }, { 0x24, "Attack" }, { 0x2A, "Attack_S4_Start" },
    { 0x2B, "Attack_S4_Hold" }, { 0x2C, "Attack_S4" }, { 0x34, "Catch" }, { 0x35, "Catch_Pull" },
    { 0x39, "Catch_Wait" }, { 0x3C, "Throw" }, { 0x3D, "Capture_Pulled" }, { 0x3E, "Capture_Wait" },
    { 0x42, "Capture_Thrown" }, { 0x43, "Damage" }, { 0x44, "Damage_Air" }, { 0x45, "Damage_Fly" },
    { 0x46, "Damage_Fly_Roll" }, { 0x49, "Damage_Fall" }, { 0xBD, "Dead" }, { 0x10B, "Standby" },
    // the ledge and revival statuses (brawl_cliff.c)
    { 0x73, "Cliff_Catch_Move" }, { 0x74, "Cliff_Catch" }, { 0x75, "Cliff_Wait" }, { 0x76, "Cliff_Attack" },
    { 0x77, "Cliff_Climb" }, { 0x78, "Cliff_Escape" }, { 0x79, "Cliff_Jump1" }, { 0x7A, "Cliff_Jump2" },
    { 0x7B, "Cliff_Jump3" }, { 0x7C, "Ottoto" }, { 0x7D, "Ottoto_Wait" }, { 0xBE, "Rebirth" },
    // the walls and ceilings (brawl_wall.c: ftStatusUniqProcessPassive's statuses)
    { 0x47, "Damage_Fly_Reflect_Lr" }, { 0x48, "Damage_Fly_Reflect_U" }, { 0x62, "Passive_Wall" }, { 0x63, "Passive_Wall_Jump" }, { 0x64, "Passive_Ceil" }, { 0x65, "Stop_Wall" }, { 0x66, "Stop_Ceil" },
    { 0x67, "Wall_Jump" }, { 0x68, "Attach_Wall" }, { 0x69, "Attach_Wall_Wait" }, { 0x6A, "Detach_Wall" }, { 0x6B, "Detach_Wall_Fall" },
    { 0x6C, "Detach_Wall_Jump" },
    // dropping through a platform (Squat's exec arms it; its status data passes drop-through floors)
    { 0x72, "Pass" },
    // the frozen fighter (brawl_ice.c)
    { 0xCA, "Ice" }, { 0xCB, "Ice_Jump" },
    // the taunt: its action script alone (it picks the subaction by the D-pad slot and the facing)
    { 0x10C, "Appeal" },
};

const char *brawl_status_name(s32 status)
{
    if (status >= 0 && status < (s32)SM_ARRAY_COUNT(kNames)) return kNames[status];
    if (status == BST_ENTRY) return "Entry";
    for (u32 i = 0; i < SM_ARRAY_COUNT(kHitNames); i++)
        if (kHitNames[i].id == status) return kHitNames[i].name;
    return NULL;
}

// The status's execStop: what runs on a hitlag frame (ref: soStatusModuleImpl::execStop -> the uniq
// process's execStop).
void brawl_status_exec_stop(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    brawl_ice_collide(w, e);
    if (!brawl_damage_exec_stop(w, e, x->status) && !brawl_ice_exec_stop(w, e, x->status) && !brawl_special_exec_stop(w, e, x->status)) brawl_guard_exec_stop(w, e, x->status);
    brawl_wall_exec_stop(w, e, x->status);
    // the uniq execFixPos parts that run on hitlag frames too (the flying body hitbox)
    brawl_damage_fixpos(w, e, x->status);
}
